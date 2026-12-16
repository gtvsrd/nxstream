#include "conexao.h"
#include "rtc_comum.h"
#include "../core/log.h"
#include "../media/decodificador.h"
#include "../media/audio.h"
#include "../input/vibracao.h"
#include "montador.h"
#include "cJSON.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <rtc/rtc.h>
#include <switch.h>

// ---------------------------------------------------------------------------
// Estado compartilhado com as threads da libdatachannel
// ---------------------------------------------------------------------------
static int g_res_l = 1280, g_res_a = 720; // v0.16.0: conexao_definir_resolucao
void conexao_definir_resolucao(int largura, int altura) {
    g_res_l = largura;
    g_res_a = altura;
}

static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static ConexaoEstado g_estado;
static char *g_oferta = NULL;
static u64 g_inicio;

static int g_pc = -1;
static int g_canais[NUM_CANAIS] = {-1, -1, -1, -1};
static int g_trilha_video = -1, g_trilha_audio = -1;
// v0.12.1: quadros montados por nós (montador.c), com NACK e espera de
// pacotes atrasados. Trava própria: a saída do montador chama ao_quadro, que
// usa g_trava.
static pthread_mutex_t g_trava_video = PTHREAD_MUTEX_INITIALIZER;
static Montador *g_montador;

// Identificadores passados como "ponteiro de usuário" nos callbacks
#define ID_TRILHA_VIDEO 100
#define ID_TRILHA_AUDIO 101

static const struct { const char *nome, *protocolo; } CANAIS[NUM_CANAIS] = {
    [CANAL_CHAT]    = {"chat", "chatV1"},
    [CANAL_CONTROL] = {"control", "controlV1"},
    [CANAL_INPUT]   = {"input", "1.0"},
    [CANAL_MESSAGE] = {"message", "messageV1"},
};

// Mídias da oferta (docs/PROTOCOLO.md 3.1). O mid 0 é o áudio, 1 o vídeo; a
// libdatachannel dá ao canal de dados o próximo número livre (2).
static const char *MIDIA_AUDIO =
    "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\n"
    "a=sendrecv\r\n"
    "a=rtpmap:111 opus/48000/2\r\n"
    "a=fmtp:111 minptime=10;useinbandfec=1;stereo=1\r\n"
    "a=rtcp-fb:111 transport-cc\r\n";

static const char *MIDIA_VIDEO =
    "m=video 9 UDP/TLS/RTP/SAVPF 102 104\r\n"
    "c=IN IP4 0.0.0.0\r\n"
    "a=mid:1\r\n"
    "a=recvonly\r\n"
    "a=rtpmap:102 H264/90000\r\n"
    "a=rtcp-fb:102 goog-remb\r\n"
    "a=rtcp-fb:102 transport-cc\r\n"
    "a=rtcp-fb:102 ccm fir\r\n"
    "a=rtcp-fb:102 nack\r\n"
    "a=rtcp-fb:102 nack pli\r\n"
    "a=fmtp:102 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=4d001f\r\n"
    "a=rtpmap:104 H264/90000\r\n"
    "a=rtcp-fb:104 goog-remb\r\n"
    "a=rtcp-fb:104 transport-cc\r\n"
    "a=rtcp-fb:104 ccm fir\r\n"
    "a=rtcp-fb:104 nack\r\n"
    "a=rtcp-fb:104 nack pli\r\n"
    "a=fmtp:104 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n";

static double agora_s(void) {
    return armTicksToNs(armGetSystemTick() - g_inicio) / 1e9;
}

const char *conexao_nome_canal(Canal c) {
    return (c >= 0 && c < NUM_CANAIS) ? CANAIS[c].nome : "?";
}

const char *conexao_nome_estado(int e) {
    switch (e) {
        case RTC_NEW:          return "nova";
        case RTC_CONNECTING:   return "conectando";
        case RTC_CONNECTED:    return "CONECTADO";
        case RTC_DISCONNECTED: return "desconectado";
        case RTC_FAILED:       return "falhou";
        case RTC_CLOSED:       return "fechada";
        default:               return "?";
    }
}

static void definir_erro(const char *texto, int codigo) {
    pthread_mutex_lock(&g_trava);
    snprintf(g_estado.erro, sizeof g_estado.erro, "%s (codigo %d)", texto, codigo);
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: %s (codigo %d)", texto, codigo);
}

// ---------------------------------------------------------------------------
// Envio nos canais (texto vai como binário UTF-8, como o cliente oficial)
// ---------------------------------------------------------------------------
static void enviar(Canal c, const void *dados, int tamanho) {
    int dc = g_canais[c];
    if (dc < 0)
        return;
    int rc = rtcSendMessage(dc, (const char *)dados, tamanho);
    if (rc < 0)
        LOG("conexao: falha ao enviar no canal %s (%d)", CANAIS[c].nome, rc);
}

static void enviar_texto(Canal c, const char *texto) {
    LOG("conexao: -> %s: %.200s", CANAIS[c].nome, texto);
    enviar(c, texto, (int)strlen(texto));
}

static void gerar_uuid(char saida[37]) {
    uint8_t b[16];
    randomGet(b, sizeof b);
    b[6] = (b[6] & 0x0F) | 0x40; // versão 4
    b[8] = (b[8] & 0x3F) | 0x80; // variante RFC 4122
    snprintf(saida, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12],
             b[13], b[14], b[15]);
}

// {"type":"Message","content":"<JSON>","id":"<uuid>","target":"<caminho>","cv":""}
static void enviar_mensagem(const char *alvo, cJSON *conteudo) {
    char *texto_conteudo = cJSON_PrintUnformatted(conteudo);
    cJSON_Delete(conteudo);
    char id[37];
    gerar_uuid(id);
    cJSON *msg = cJSON_CreateObject();
    cJSON_AddStringToObject(msg, "type", "Message");
    cJSON_AddStringToObject(msg, "content", texto_conteudo ? texto_conteudo : "{}");
    cJSON_AddStringToObject(msg, "id", id);
    cJSON_AddStringToObject(msg, "target", alvo);
    cJSON_AddStringToObject(msg, "cv", "");
    char *texto = cJSON_PrintUnformatted(msg);
    cJSON_Delete(msg);
    free(texto_conteudo);
    if (texto)
        enviar_texto(CANAL_MESSAGE, texto);
    free(texto);
}

static void enviar_handshake(void) {
    char id[37];
    gerar_uuid(id);
    char texto[160];
    snprintf(texto, sizeof texto,
             "{\"type\":\"Handshake\",\"version\":\"messageV1\",\"id\":\"%s\",\"cv\":\"0\"}", id);
    enviar_texto(CANAL_MESSAGE, texto);
}

// Depois do HandshakeAck (docs/PROTOCOLO.md 3.4)
static void apos_handshake(void) {
    // 1. control: autorização e o controle 0 conectado (fase 3: fica conectado;
    //    até a v0.7 o app também mandava "removido", como o cliente oficial sem controle)
    enviar_texto(CANAL_CONTROL,
                 "{\"message\":\"authorizationRequest\",\"accessKey\":\"4BDB3609-C1F1-4195-9B37-FEFF45DA8B8E\"}");
    enviar_texto(CANAL_CONTROL, "{\"message\":\"gamepadChanged\",\"gamepadIndex\":0,\"wasAdded\":true}");

    // 2. input: metadados do cliente (15 bytes, little-endian)
    uint8_t pacote[15];
    uint16_t tipo = 8;          // ClientMetadata
    uint32_t sequencia = 0;
    double tempo_ms = armTicksToNs(armGetSystemTick()) / 1e6;
    memcpy(pacote + 0, &tipo, 2);
    memcpy(pacote + 2, &sequencia, 4);
    memcpy(pacote + 6, &tempo_ms, 8);
    pacote[14] = 1;             // máximo de toques
    LOG("conexao: -> input: metadados do cliente (15 bytes)");
    enviar(CANAL_INPUT, pacote, sizeof pacote);

    // 3. message: configurações
    cJSON *c = cJSON_CreateObject();
    cJSON *versao = cJSON_AddArrayToObject(c, "version");
    cJSON_AddItemToArray(versao, cJSON_CreateNumber(0));
    cJSON_AddItemToArray(versao, cJSON_CreateNumber(2));
    cJSON_AddItemToArray(versao, cJSON_CreateNumber(0));
    cJSON_AddArrayToObject(c, "systemUis");
    enviar_mensagem("/streaming/systemUi/configuration", c);

    char id_instalacao[37];
    gerar_uuid(id_instalacao);
    c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "clientAppInstallId", id_instalacao);
    enviar_mensagem("/streaming/properties/clientappinstallidchanged", c);

    c = cJSON_CreateObject();
    cJSON_AddNumberToObject(c, "orientation", 0);
    enviar_mensagem("/streaming/characteristics/orientationchanged", c);

    c = cJSON_CreateObject();
    cJSON_AddFalseToObject(c, "touchInputEnabled");
    enviar_mensagem("/streaming/characteristics/touchinputenabledchanged", c);

    enviar_mensagem("/streaming/characteristics/clientdevicecapabilities", cJSON_CreateObject());

    c = cJSON_CreateObject(); // 720p, ou 1080p na TV (v0.16.0, conexao_definir_resolucao)
    cJSON_AddNumberToObject(c, "horizontal", g_res_l);
    cJSON_AddNumberToObject(c, "vertical", g_res_a);
    cJSON_AddNumberToObject(c, "preferredWidth", g_res_l);
    cJSON_AddNumberToObject(c, "preferredHeight", g_res_a);
    cJSON_AddNumberToObject(c, "safeAreaLeft", 0);
    cJSON_AddNumberToObject(c, "safeAreaTop", 0);
    cJSON_AddNumberToObject(c, "safeAreaRight", g_res_l);
    cJSON_AddNumberToObject(c, "safeAreaBottom", g_res_a);
    cJSON_AddTrueToObject(c, "supportsCustomResolution");
    enviar_mensagem("/streaming/characteristics/dimensionschanged", c);
}

// ---------------------------------------------------------------------------
// Callbacks da libdatachannel
// ---------------------------------------------------------------------------
static void ao_descricao(int pc, const char *sdp, const char *tipo, void *ptr) {
    (void)pc; (void)ptr;
    char ufrag[64] = "";
    const char *u = strstr(sdp, "a=ice-ufrag:");
    if (u) {
        u += strlen("a=ice-ufrag:");
        size_t n = strcspn(u, "\r\n");
        if (n >= sizeof ufrag)
            n = sizeof ufrag - 1;
        memcpy(ufrag, u, n);
        ufrag[n] = '\0';
    }
    pthread_mutex_lock(&g_trava);
    free(g_oferta);
    g_oferta = strdup(sdp);
    snprintf(g_estado.ufrag, sizeof g_estado.ufrag, "%s", ufrag);
    g_estado.oferta_pronta = true;
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: descricao local (%s) pronta, %d bytes:\n%s", tipo, (int)strlen(sdp), sdp);
}

static void ao_candidato(int pc, const char *cand, const char *mid, void *ptr) {
    (void)pc; (void)ptr;
    LOG("conexao: candidato local [%s]: %s", mid ? mid : "-", cand);
    pthread_mutex_lock(&g_trava);
    XCandidatos *l = &g_estado.locais;
    if (l->total < XAPI_MAX_CAND) {
        snprintf(l->cand[l->total], sizeof l->cand[0], "%s", cand);
        snprintf(l->mid[l->total], sizeof l->mid[0], "%s", mid ? mid : "0");
        l->total++;
    }
    pthread_mutex_unlock(&g_trava);
}

static void ao_estado_coleta(int pc, rtcGatheringState estado, void *ptr) {
    (void)pc; (void)ptr;
    if (estado != RTC_GATHERING_COMPLETE)
        return;
    pthread_mutex_lock(&g_trava);
    g_estado.coleta_completa = true;
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: coleta de candidatos completa");
}

static void ao_estado(int pc, rtcState estado, void *ptr) {
    (void)pc; (void)ptr;
    pthread_mutex_lock(&g_trava);
    g_estado.estado = estado;
    if (estado == RTC_CONNECTED && !g_estado.conectado) {
        g_estado.conectado = true;
        g_estado.t_conectado = agora_s();
    }
    if (estado == RTC_FAILED || estado == RTC_CLOSED)
        g_estado.falhou = true;
    if (g_estado.conectado && estado != RTC_CONNECTED)
        g_estado.caiu = true;
    double t = agora_s();
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: estado = %s (%.2f s)", conexao_nome_estado(estado), t);
}

static void ao_canal_aberto(int id, void *ptr) {
    (void)id;
    Canal c = (Canal)(intptr_t)ptr;
    if (c < 0 || c >= NUM_CANAIS)
        return;
    pthread_mutex_lock(&g_trava);
    g_estado.canal_aberto[c] = true;
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: canal %s aberto", CANAIS[c].nome);
    if (c == CANAL_MESSAGE)
        enviar_handshake();
}

static void ao_canal_fechado(int id, void *ptr) {
    (void)id;
    Canal c = (Canal)(intptr_t)ptr;
    if (c < 0 || c >= NUM_CANAIS)
        return;
    pthread_mutex_lock(&g_trava);
    g_estado.canal_aberto[c] = false;
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: canal %s fechado", CANAIS[c].nome);
}

// Mensagens repetidas do console (v0.10.7). Ao abrir um jogo ele manda dezenas
// de "canRecordChanged" no mesmo segundo; cada uma virava uma linha gravada no
// SD de dentro da thread de rede, e nos 3 logs em que a fila do decodificador
// encheu (quadros descartados) foi justamente durante uma rajada dessas. Agora
// cada tipo vai para o log na 1ª vez e depois a cada 100.
#define MSG_TIPOS 24
static struct { char alvo[96]; unsigned long n; } g_msgs[MSG_TIPOS];
static int g_num_msgs = 0;

static unsigned long contar_message(const char *alvo) {
    for (int i = 0; i < g_num_msgs; i++)
        if (!strcmp(g_msgs[i].alvo, alvo))
            return ++g_msgs[i].n;
    if (g_num_msgs < MSG_TIPOS) {
        snprintf(g_msgs[g_num_msgs].alvo, sizeof g_msgs[g_num_msgs].alvo, "%s", alvo);
        g_msgs[g_num_msgs].n = 1;
        g_num_msgs++;
    }
    return 1;
}

static void tratar_message(const char *dados, int tamanho) {
    cJSON *raiz = cJSON_ParseWithLength(dados, (size_t)tamanho);
    const cJSON *tipo = cJSON_GetObjectItemCaseSensitive(raiz, "type");
    const cJSON *alvo = cJSON_GetObjectItemCaseSensitive(raiz, "target");
    const char *t = cJSON_IsString(tipo) ? tipo->valuestring : "?";
    char chave[96];
    snprintf(chave, sizeof chave, "%s %s", t, cJSON_IsString(alvo) ? alvo->valuestring : "");
    unsigned long n = contar_message(chave); // só esta thread mexe na tabela
    if (n == 1)
        LOG("conexao: <- message: %s", chave);
    else if (n % 100 == 0)
        LOG("conexao: <- message: %s (%lu vezes)", chave, n);
    // v0.11.4: o console avisa antes de fechar (log de 25/11: 3 s antes do canal
    // cair). Guarda o conteúdo, que deve trazer o motivo, e o main reconecta já.
    if (cJSON_IsString(alvo) && strstr(alvo->valuestring, "serverInitiatedDisconnect")) {
        const cJSON *conteudo = cJSON_GetObjectItemCaseSensitive(raiz, "content");
        const char *c = cJSON_IsString(conteudo) ? conteudo->valuestring : "";
        LOG("conexao: o console vai encerrar a conexao: %.300s", c[0] ? c : "(sem conteudo)");
        pthread_mutex_lock(&g_trava);
        g_estado.servidor_encerrou = true;
        snprintf(g_estado.motivo_encerramento, sizeof g_estado.motivo_encerramento, "%s", c);
        pthread_mutex_unlock(&g_trava);
    }
    if (!strcmp(t, "HandshakeAck")) {
        pthread_mutex_lock(&g_trava);
        bool primeira = !g_estado.handshake_ok;
        g_estado.handshake_ok = true;
        g_estado.t_handshake = agora_s();
        pthread_mutex_unlock(&g_trava);
        if (primeira)
            apos_handshake();
    }
    cJSON_Delete(raiz);
}

static void ao_mensagem(int id, const char *dados, int tamanho, void *ptr) {
    (void)id;
    intptr_t origem = (intptr_t)ptr;
    // tamanho < 0: texto terminado em '\0'; >= 0: binário
    int n = tamanho < 0 ? (int)strlen(dados) : tamanho;

    if (origem == ID_TRILHA_VIDEO) {
        // Pacotes RTP de vídeo (já passaram pela sessão RTCP): o montador junta
        // os quadros e chama ao_quadro()
        if (tamanho >= 0) {
            double t = agora_s();
            pthread_mutex_lock(&g_trava_video);
            if (g_montador)
                montador_pacote(g_montador, (const uint8_t *)dados, (size_t)n, t);
            pthread_mutex_unlock(&g_trava_video);
        }
        return;
    }
    if (origem == ID_TRILHA_AUDIO) {
        if (tamanho >= 0) {
            pthread_mutex_lock(&g_trava);
            g_estado.pacotes_audio++;
            pthread_mutex_unlock(&g_trava);
            audio_receber_rtp((const uint8_t *)dados, n);
        }
        return;
    }

    Canal c = (Canal)origem;
    if (c < 0 || c >= NUM_CANAIS)
        return;
    pthread_mutex_lock(&g_trava);
    unsigned long contagem = ++g_estado.msgs_recebidas[c];
    pthread_mutex_unlock(&g_trava);

    Vibracao vib;
    if (c == CANAL_MESSAGE) {
        tratar_message(dados, n);
    } else if (c == CANAL_INPUT && tamanho >= 0 && vibracao_ler((const uint8_t *)dados, (size_t)n, &vib)) {
        vibracao_receber(&vib); // fase 5: o log mostra os primeiros (vibracao.c)
    } else if (contagem <= 10) {
        // Primeiras mensagens dos outros canais vão para o log (estudo do protocolo)
        if (c == CANAL_CONTROL)
            LOG("conexao: <- control: %.*s", n > 200 ? 200 : n, dados);
        else {
            char hex[3 * 24 + 1] = "";
            for (int i = 0; i < n && i < 24; i++)
                snprintf(hex + 3 * i, 4, "%02x ", (unsigned char)dados[i]);
            LOG("conexao: <- %s: %d bytes: %s", CANAIS[c].nome, n, hex);
        }
    }
}

// Quadro H.264 completo (Annex B), montado pelo depacketizer da libdatachannel
static void ao_quadro(const uint8_t *dados_u, size_t tam, uint32_t timestamp, bool idr, void *ptr) {
    (void)idr; (void)ptr;
    const char *dados = (const char *)dados_u;
    int tamanho = (int)tam;
    if (tamanho <= 0)
        return;
    H264Quadro q;
    h264_analisar_quadro((const uint8_t *)dados, (size_t)tamanho, &q);
    double t = agora_s();
    decod_enviar((const uint8_t *)dados, (size_t)tamanho, q.tem_idr, timestamp);

    pthread_mutex_lock(&g_trava);
    bool primeiro = g_estado.quadros == 0;
    bool primeiro_chave = q.tem_idr && g_estado.quadros_chave == 0;
    bool resolucao_mudou = q.sps_valido && (!g_estado.sps_valido ||
                           g_estado.sps.largura != q.sps.largura || g_estado.sps.altura != q.sps.altura);
    g_estado.quadros++;
    g_estado.bytes_video += (unsigned long)tamanho;
    g_estado.t_ultimo_quadro = t;
    if (primeiro)
        g_estado.t_primeiro_quadro = t;
    if ((unsigned long)tamanho > g_estado.maior_quadro)
        g_estado.maior_quadro = (unsigned long)tamanho;
    if (q.tem_idr) {
        g_estado.quadros_chave++;
        if (primeiro_chave)
            g_estado.t_primeiro_chave = t;
    }
    if (q.sps_valido) {
        g_estado.sps_valido = true;
        g_estado.sps = q.sps;
    }
    unsigned long chaves = g_estado.quadros_chave;
    pthread_mutex_unlock(&g_trava);

    if (primeiro)
        LOG("conexao: primeiro quadro de video (%d bytes, %d NALs)", tamanho, q.num_nals);
    if (primeiro_chave)
        LOG("conexao: primeiro quadro-chave em %.2f s", t);
    else if (q.tem_idr && chaves <= 20)
        LOG("conexao: quadro-chave #%lu (%d bytes)", chaves, tamanho);
    if (resolucao_mudou)
        LOG("conexao: video %dx%d, H.264 %s nivel %d.%d", q.sps.largura, q.sps.altura,
            h264_nome_perfil(q.sps.perfil), q.sps.nivel / 10, q.sps.nivel % 10);
}

// Saídas do montador (rodam na thread que recebe o vídeo)
static void ao_rtcp_montador(const uint8_t *dados, size_t tam, void *u) {
    (void)u;
    int tr = g_trilha_video;
    if (tr >= 0) {
        int rc = rtcSendMessage(tr, (const char *)dados, (int)tam);
        static unsigned long falhas = 0;
        if (rc < 0 && (++falhas == 1 || falhas % 100 == 0))
            LOG("conexao: NACK nao enviado (%d, %lu vezes)", rc, falhas);
    }
}

// v0.16.2: além do PLI (RTCP, UDP: pode se perder ou ser ignorado), o pedido
// vai pelo canal control, que é confiável. É o que o cliente web de referência
// usa (xbox-xcloud-player, channel/control.ts: videoKeyframeRequested).
static void pedir_chave_controle(void) {
    static const char msg[] = "{\"message\":\"videoKeyframeRequested\",\"ifrRequested\":true}";
    enviar(CANAL_CONTROL, msg, (int)sizeof msg - 1);
}

// v0.16.3: o montador roda na thread da rede, dentro do callback da trilha de
// vídeo e com g_trava_video presa. Na v0.16.2 o pedido saía dali mesmo (PLI e
// mensagem no canal control) e o app parou de vez 1 min depois de começar,
// com os pedidos frequentes (log de 09/12, 19:17). Agora o callback só marca, e
// a thread principal manda o pedido no próximo conexao_ler() (a cada quadro).
static volatile int g_chave_pendente;

static void ao_pedir_chave_montador(void *u) {
    (void)u;
    __atomic_store_n(&g_chave_pendente, 1, __ATOMIC_RELEASE);
}

static void atender_pedido_chave(void) {
    if (!__atomic_exchange_n(&g_chave_pendente, 0, __ATOMIC_ACQ_REL))
        return;
    int tr = g_trilha_video;
    if (tr < 0)
        return;
    rtcRequestKeyframe(tr);
    pedir_chave_controle();
    pthread_mutex_lock(&g_trava);
    g_estado.pedidos_quadro_chave++;
    pthread_mutex_unlock(&g_trava);
}

void conexao_enviar_input(const uint8_t *dados, size_t tamanho) {
    enviar(CANAL_INPUT, dados, (int)tamanho);
}

void conexao_pedir_quadro_chave(void) {
    if (g_trilha_video < 0)
        return;
    int rc = rtcRequestKeyframe(g_trilha_video);
    pedir_chave_controle();
    pthread_mutex_lock(&g_trava);
    g_estado.pedidos_quadro_chave++;
    pthread_mutex_unlock(&g_trava);
    LOG("conexao: quadro-chave pedido ao console (%d)", rc);
}

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------
bool conexao_criar(void) {
    conexao_encerrar();
    __atomic_store_n(&g_chave_pendente, 0, __ATOMIC_RELEASE);
    pthread_mutex_lock(&g_trava);
    memset(&g_estado, 0, sizeof g_estado);
    pthread_mutex_unlock(&g_trava);
    g_inicio = armGetSystemTick();
    rtc_comum_iniciar();
    // Decodificador antes da conexão, para o primeiro quadro-chave não se perder.
    // Se falhar, a conexão segue (a tela mostra o motivo; o log também).
    decod_iniciar();
    audio_iniciar(); // fase 3; sem som a conexão segue (o motivo vai para o log)
    vibracao_zerar_contagem();

    rtcConfiguration cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.disableAutoNegotiation = true; // a oferta só sai depois de trilhas e canais

    g_pc = rtcCreatePeerConnection(&cfg);
    if (g_pc < 0) {
        definir_erro("Falha ao criar a conexao WebRTC", g_pc);
        return false;
    }
    rtcSetLocalDescriptionCallback(g_pc, ao_descricao);
    rtcSetLocalCandidateCallback(g_pc, ao_candidato);
    rtcSetGatheringStateChangeCallback(g_pc, ao_estado_coleta);
    rtcSetStateChangeCallback(g_pc, ao_estado);

    g_trilha_audio = rtcAddTrack(g_pc, MIDIA_AUDIO);
    g_trilha_video = rtcAddTrack(g_pc, MIDIA_VIDEO);
    if (g_trilha_audio < 0 || g_trilha_video < 0) {
        definir_erro("Falha ao adicionar as trilhas de audio/video",
                     g_trilha_audio < 0 ? g_trilha_audio : g_trilha_video);
        return false;
    }
    rtcSetUserPointer(g_trilha_video, (void *)(intptr_t)ID_TRILHA_VIDEO);
    rtcSetUserPointer(g_trilha_audio, (void *)(intptr_t)ID_TRILHA_AUDIO);
    rtcSetMessageCallback(g_trilha_audio, ao_mensagem);

    // Vídeo: a sessão RTCP da libdatachannel responde aos relatórios do
    // servidor e pede quadros-chave; os pacotes RTP seguem para o nosso
    // montador (v0.12.1), que junta os quadros H.264 com start codes (o formato
    // que o decodificador espera), espera os atrasados e pede os perdidos.
    pthread_mutex_lock(&g_trava_video);
    montador_liberar(g_montador);
    g_montador = montador_criar((MontadorSaida){ao_quadro, ao_rtcp_montador, ao_pedir_chave_montador, NULL});
    pthread_mutex_unlock(&g_trava_video);
    int rc_r = rtcChainRtcpReceivingSession(g_trilha_video);
    int rc_q = rtcSetMessageCallback(g_trilha_video, ao_mensagem);
    if (!g_montador || rc_r < 0 || rc_q < 0) {
        definir_erro("Falha ao preparar a recepcao de video", rc_r < 0 ? rc_r : rc_q < 0 ? rc_q : -1);
        return false;
    }

    for (int c = 0; c < NUM_CANAIS; c++) {
        rtcDataChannelInit init;
        memset(&init, 0, sizeof init); // ordenado e confiável
        init.protocol = CANAIS[c].protocolo;
        g_canais[c] = rtcCreateDataChannelEx(g_pc, CANAIS[c].nome, &init);
        if (g_canais[c] < 0) {
            definir_erro("Falha ao criar canal de dados", g_canais[c]);
            return false;
        }
        rtcSetUserPointer(g_canais[c], (void *)(intptr_t)c);
        rtcSetOpenCallback(g_canais[c], ao_canal_aberto);
        rtcSetClosedCallback(g_canais[c], ao_canal_fechado);
        rtcSetMessageCallback(g_canais[c], ao_mensagem);
    }

    int rc = rtcSetLocalDescription(g_pc, "offer");
    if (rc < 0) {
        definir_erro("Falha ao gerar a oferta SDP", rc);
        return false;
    }
    LOG("conexao: criada (oferta sendo gerada)");
    return true;
}

char *conexao_oferta(void) {
    pthread_mutex_lock(&g_trava);
    char *copia = g_oferta ? strdup(g_oferta) : NULL;
    pthread_mutex_unlock(&g_trava);
    return copia;
}

bool conexao_aplicar_resposta(const char *sdp) {
    int rc = rtcSetRemoteDescription(g_pc, sdp, "answer");
    if (rc < 0) {
        definir_erro("A resposta do console nao foi aceita", rc);
        return false;
    }
    LOG("conexao: resposta do console aplicada");
    return true;
}

int conexao_adicionar_remotos(const XCandidatos *r) {
    int aceitos = 0;
    for (int i = 0; i < r->total; i++) {
        int rc = rtcAddRemoteCandidate(g_pc, r->cand[i], r->mid[i]);
        if (rc >= 0)
            aceitos++;
        else
            LOG("conexao: candidato remoto recusado (%d): %s", rc, r->cand[i]);
    }
    LOG("conexao: %d de %d candidatos do console aceitos", aceitos, r->total);
    return aceitos;
}

void conexao_ler(ConexaoEstado *copia) {
    atender_pedido_chave(); // thread principal (ver ao_pedir_chave_montador)
    pthread_mutex_lock(&g_trava);
    *copia = g_estado;
    pthread_mutex_unlock(&g_trava);
    pthread_mutex_lock(&g_trava_video);
    if (g_montador)
        montador_estat(g_montador, &copia->rede);
    else
        memset(&copia->rede, 0, sizeof copia->rede);
    pthread_mutex_unlock(&g_trava_video);
    copia->segundos = agora_s();
}

void conexao_encerrar(void) {
    vibracao_parar(); // fase 5: o controle não fica vibrando depois da conexão
    // Fecha a conexão antes de apagar canais e trilhas: senão os pacotes de
    // vídeo que ainda chegam não têm para onde ir (v0.4.4: ~1000 avisos
    // "dropping incoming message" no log a cada desconexão).
    if (g_pc >= 0)
        rtcClosePeerConnection(g_pc);
    // Canais e trilhas: cada um é um identificador próprio na biblioteca
    for (int c = 0; c < NUM_CANAIS; c++) {
        int dc = g_canais[c];
        g_canais[c] = -1; // enviar() para de usar antes de apagar
        if (dc >= 0)
            rtcDeleteDataChannel(dc);
    }
    if (g_trilha_video >= 0)
        rtcDeleteTrack(g_trilha_video);
    if (g_trilha_audio >= 0)
        rtcDeleteTrack(g_trilha_audio);
    g_trilha_video = g_trilha_audio = -1;
    if (g_pc >= 0) {
        rtcDeletePeerConnection(g_pc);
        LOG("conexao: encerrada");
        g_pc = -1;
    }
    // Depois da conexão: não chegam mais pacotes; resumo da rede e libera
    pthread_mutex_lock(&g_trava_video);
    if (g_montador) {
        MontadorEstat r;
        montador_estat(g_montador, &r);
        if (r.pacotes)
            LOG("conexao: rede: %lu pacotes, %lu reordenados, %lu faltaram, %lu recuperados por NACK (%lu NACKs), "
                "%lu atrasados, %lu duplicados, %lu quadros perdidos, %lu descartados esperando quadro-chave",
                r.pacotes, r.fora_de_ordem, montador_faltaram(&r), r.recuperados, r.nacks, r.atrasados,
                r.duplicados, r.quadros_perdidos, r.esperando_chave);
        if (r.esperas) // v0.16.2: quanto tempo a imagem ficou parada esperando quadro-chave
            LOG("conexao: imagem parada %lu vez(es), %lu por mais de 1 s; maior %.1f s, total %.0f s, %lu pedidos de "
                "quadro-chave", r.esperas, r.esperas_longas, r.espera_max_s, r.espera_total_s, r.pedidos_chave);
        montador_liberar(g_montador);
        g_montador = NULL;
    }
    pthread_mutex_unlock(&g_trava_video);
    decod_encerrar();
    audio_encerrar();
    pthread_mutex_lock(&g_trava);
    free(g_oferta);
    g_oferta = NULL;
    pthread_mutex_unlock(&g_trava);
    // Resumo das mensagens repetidas (aqui a thread de rede já parou)
    for (int k = 0; k < g_num_msgs; k++)
        if (g_msgs[k].n > 1)
            LOG("conexao: message %s recebida %lu vezes", g_msgs[k].alvo, g_msgs[k].n);
    g_num_msgs = 0;
}
