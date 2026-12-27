// Teste de ponta a ponta no Linux, sem Xbox e sem internet.
//
// Um "Xbox de mentira" (outra conexão da libdatachannel, no mesmo processo)
// responde à oferta de conexao.c, faz o handshake do canal "message" e transmite
// um vídeo H.264 de verdade por RTP/SRTP. Confere: ICE, DTLS, canais de dados,
// montador, decodificador, os quadros que chegariam à tela, o som (um tom de 440 Hz
// em Opus, conferido na saída) e um relatório de vibração.
//
// Com "perda", o vídeo passa por um retransmissor UDP que joga fora 1 em cada 100
// pacotes de vídeo e 1 em cada 20 de som: os NACKs têm de sair e os pacotes, voltar.
//
// Uso: teste_conexao video.h264 [perda]   (Annex B, um AUD no início de cada quadro)
#include "core/log.h"
#include "media/decodificador.h"
#include "net/conexao.h"
#include "net/rtc_comum.h"
#include "input/pacote_input.h"
#include "input/vibracao.h"
#include "media/audio.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <opus/opus.h>

#include <libavutil/frame.h>
#include <pthread.h>
#include <rtc/rtc.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>

static int g_pc = -1, g_trilha = -1, g_som = -1;
static atomic_int g_canal_input = -1;
static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static char *g_resposta;
static atomic_bool g_coletou, g_trilha_aberta, g_handshake;
static atomic_int g_inputs, g_dimensoes;
static int g_falhas;
static bool g_com_perda;

static void conferir(bool ok, const char *o_que) {
    printf("%s %s\n", ok ? "ok    " : "FALHOU", o_que);
    if (!ok) g_falhas++;
}

#define ESPERAR(cond, s) ({ \
    double fim_ = armGetSystemTick() / 1e9 + (s); \
    while (!(cond) && armGetSystemTick() / 1e9 < fim_) usleep(2000); \
    (cond); })

// --- Xbox de mentira ----------------------------------------------------------
static void x_descricao(int pc, const char *sdp, const char *tipo, void *u) {
    (void)pc; (void)tipo; (void)u;
    pthread_mutex_lock(&g_trava);
    free(g_resposta);
    g_resposta = strdup(sdp);
    pthread_mutex_unlock(&g_trava);
}
static void x_coleta(int pc, rtcGatheringState e, void *u) {
    (void)pc; (void)u;
    if (e == RTC_GATHERING_COMPLETE) g_coletou = true;
}
static void x_mensagem(int id, const char *dados, int tam, void *u) {
    (void)u;
    char nome[32] = "";
    rtcGetDataChannelLabel(id, nome, sizeof nome);
    int n = tam < 0 ? (int)strlen(dados) : tam;
    if (!strcmp(nome, "input")) {
        g_inputs++;
        g_canal_input = id;
    } else if (!strcmp(nome, "message")) {
        char *txt = strndup(dados, (size_t)n);
        if (strstr(txt, "\"Handshake\"")) {
            static const char ack[] = "{\"type\":\"HandshakeAck\",\"version\":\"messageV1\",\"id\":\"0\",\"cv\":\"0\"}";
            rtcSendMessage(id, ack, (int)sizeof ack - 1);
            g_handshake = true;
        }
        if (strstr(txt, "dimensionschanged") && strstr(txt, "1280")) g_dimensoes++;
        free(txt);
    }
}
static void x_canal(int pc, int dc, void *u) {
    (void)pc; (void)u;
    rtcSetMessageCallback(dc, x_mensagem);
}
static void x_trilha_aberta(int id, void *u) { (void)id; (void)u; g_trilha_aberta = true; }
// Trilha de vídeo criada antes da oferta, com SSRC próprio: a libdatachannel usa o
// SSRC para entregar o vídeo ao app e os NACKs de volta ao "Xbox"
static bool x_criar_trilha(void) {
    rtcTrackInit t = {.direction = RTC_DIRECTION_SENDONLY, .codec = RTC_CODEC_H264, .payloadType = 102,
                      .ssrc = 42, .mid = "1", .name = "xbox"};
    rtcPacketizerInit p = {.ssrc = 42, .cname = "xbox", .payloadType = 102, .clockRate = 90000,
                           .nalSeparator = RTC_NAL_SEPARATOR_START_SEQUENCE, .maxFragmentSize = 1100};
    g_trilha = rtcAddTrackEx(g_pc, &t);
    rtcTrackInit ts = {.direction = RTC_DIRECTION_SENDRECV, .codec = RTC_CODEC_OPUS, .payloadType = 111,
                       .ssrc = 43, .mid = "0", .name = "xbox"};
    rtcPacketizerInit ps = {.ssrc = 43, .cname = "xbox", .payloadType = 111, .clockRate = 48000};
    g_som = rtcAddTrackEx(g_pc, &ts);
    if (g_som < 0 || rtcSetOpusPacketizer(g_som, &ps) < 0) return false;
    return g_trilha >= 0 && rtcSetH264Packetizer(g_trilha, &p) >= 0 &&
           (!g_com_perda || rtcChainRtcpNackResponder(g_trilha, 512) >= 0) &&
           rtcSetOpenCallback(g_trilha, x_trilha_aberta) >= 0;
}

// Som: 20 ms de um tom de 440 Hz por vez, com correção de erros (FEC) como o Xbox
static OpusEncoder *g_enc;
static int g_blocos_som;
static void x_enviar_som(void) {
    if (!g_enc) {
        g_enc = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, NULL);
        opus_encoder_ctl(g_enc, OPUS_SET_BITRATE(64000));
        opus_encoder_ctl(g_enc, OPUS_SET_INBAND_FEC(1));
        opus_encoder_ctl(g_enc, OPUS_SET_PACKET_LOSS_PERC(20));
    }
    int16_t pcm[960 * 2];
    for (int i = 0; i < 960; i++)
        pcm[i * 2] = pcm[i * 2 + 1] = (int16_t)(8000 * sin(2 * M_PI * 440 * (g_blocos_som * 960 + i) / 48000));
    uint8_t pac[1000];
    int n = opus_encode(g_enc, pcm, 960, pac, sizeof pac);
    rtcSetTrackRtpTimestamp(g_som, (uint32_t)(g_blocos_som++ * 960));
    if (n > 0) rtcSendMessage(g_som, (const char *)pac, n);
}

// O que sairia nas caixas de som
static int16_t g_saida[48000 * 8];
static int g_saida_n;
static bool ler_saida(const char *arquivo, SDL_AudioSpec f) {
    size_t tam = 0;
    void *d = SDL_LoadFile(arquivo, &tam);
    Uint8 *conv = NULL;
    int n = 0;
    SDL_AudioSpec mono = {SDL_AUDIO_S16, 1, 48000};
    bool ok = d && SDL_ConvertAudioSamples(&f, d, (int)tam, &mono, &conv, &n);
    if (ok) {
        g_saida_n = (int)SDL_min((size_t)n, sizeof g_saida) / 2;
        memcpy(g_saida, conv, (size_t)g_saida_n * 2);
    }
    SDL_free(conv);
    SDL_free(d);
    return ok;
}
// Frequência do tom (cruzamentos por zero no trecho com som) e volume
static void medir_som(double *hz, double *rms) {
    int n = g_saida_n, ini = 0, sobe = 0;
    while (ini < n && abs(g_saida[ini]) < 1000) ini++;
    int fim = ini + 48000 * 2 < n ? ini + 48000 * 2 : n;
    double soma = 0;
    for (int i = ini + 1; i < fim; i++) {
        sobe += g_saida[i - 1] < 0 && g_saida[i] >= 0;
        soma += (double)g_saida[i] * g_saida[i];
    }
    double s = (fim - ini) / 48000.0;
    *hz = s > 0 ? sobe / s : 0;
    *rms = fim > ini ? sqrt(soma / (fim - ini)) : 0;
}

// --- Rede com perda: app <-> g_lado_app | g_lado_xbox <-> Xbox de mentira ------
static int g_lado_app = -1, g_lado_xbox = -1;
static struct sockaddr_in g_end_xbox;
static atomic_bool g_perder, g_parar_rede;
static atomic_int g_jogados_fora, g_som_fora;

static void *thread_rede(void *arg) {
    (void)arg;
    struct sockaddr_in app = {0};
    static uint8_t b[2048];
    unsigned conta = 0, conta_som = 0;
    while (!g_parar_rede) {
        struct pollfd p[2] = {{g_lado_app, POLLIN, 0}, {g_lado_xbox, POLLIN, 0}};
        if (poll(p, 2, 50) <= 0) continue;
        if (p[0].revents & POLLIN) {
            socklen_t t = sizeof app;
            ssize_t n = recvfrom(g_lado_app, b, sizeof b, 0, (struct sockaddr *)&app, &t);
            if (n > 0) sendto(g_lado_xbox, b, (size_t)n, 0, (struct sockaddr *)&g_end_xbox, sizeof g_end_xbox);
        }
        if (p[1].revents & POLLIN) {
            ssize_t n = recv(g_lado_xbox, b, sizeof b, 0);
            bool rtp = n > 12 && (b[0] >> 6) == 2 && (b[1] & 0x7F) == 102;
            if (rtp && g_perder && ++conta % 100 == 0) { g_jogados_fora++; continue; }
            bool som = n > 12 && (b[0] >> 6) == 2 && (b[1] & 0x7F) == 111;
            if (som && g_perder && ++conta_som % 20 == 0) { g_som_fora++; continue; }
            if (n > 0 && app.sin_port) sendto(g_lado_app, b, (size_t)n, 0, (struct sockaddr *)&app, sizeof app);
        }
    }
    return NULL;
}

// Tira os candidatos da resposta e devolve um que aponta para o retransmissor
static bool rede_com_perda(char *sdp, pthread_t *th, char *cand, size_t tam) {
    char ip[64] = "";
    int porta = 0;
    for (char *l; (l = strstr(sdp, "a=candidate:"));) {
        char i[64];
        int po;
        if (sscanf(l, "a=candidate:%*s %*d %*s %*s %63s %d", i, &po) == 2 && !strchr(i, ':')) {
            strcpy(ip, i);
            porta = po;
        }
        char *fim = strstr(l, "\r\n") + 2;
        memmove(l, fim, strlen(fim) + 1);
    }
    g_end_xbox = (struct sockaddr_in){.sin_family = AF_INET, .sin_port = htons((uint16_t)porta)};
    struct sockaddr_in local = {.sin_family = AF_INET};
    if (inet_pton(AF_INET, ip, &g_end_xbox.sin_addr) != 1) return false;
    local.sin_addr = g_end_xbox.sin_addr;
    socklen_t t = sizeof local;
    g_lado_app = socket(AF_INET, SOCK_DGRAM, 0);
    g_lado_xbox = socket(AF_INET, SOCK_DGRAM, 0);
    if (bind(g_lado_xbox, (struct sockaddr *)&local, t) || bind(g_lado_app, (struct sockaddr *)&local, t) ||
        getsockname(g_lado_app, (struct sockaddr *)&local, &t))
        return false;
    snprintf(cand, tam, "candidate:1 1 UDP 2122260223 %s %d typ host", ip, ntohs(local.sin_port));
    return pthread_create(th, NULL, thread_rede, NULL) == 0;
}

// --- Quadros do arquivo: cortados no AUD (NAL 9) ------------------------------
static long proximo_aud(const uint8_t *d, long tam, long de) {
    for (long i = de; i + 3 < tam; i++)
        if (!d[i] && !d[i + 1] && d[i + 2] == 1 && (d[i + 3] & 0x1F) == 9)
            return i > 0 && !d[i - 1] ? i - 1 : i;
    return tam;
}

int main(int argc, char **argv) {
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) { fprintf(stderr, "uso: %s video.h264\n", argv[0]); return 2; }
    fseek(f, 0, SEEK_END);
    long tam = ftell(f);
    rewind(f);
    uint8_t *video = malloc((size_t)tam);
    if (!video || fread(video, 1, (size_t)tam, f) != (size_t)tam) return 2;
    fclose(f);
    g_com_perda = argc > 2 && !strcmp(argv[2], "perda");
    log_iniciar(NULL, getenv("DETALHES") != NULL);

    // A saída de som vai para um arquivo: nada toca nas caixas do PC
    char arq_som[64];
    snprintf(arq_som, sizeof arq_som, "/tmp/nxstream-teste-%d.pcm", (int)getpid());
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
    SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, arq_som);
    conferir(SDL_Init(SDL_INIT_AUDIO), "som iniciado");

    ConexaoEstado e;
    conferir(conexao_criar(), "conexao criada");
    conferir(ESPERAR((conexao_ler(&e), e.oferta_pronta && e.coleta_completa), 10), "oferta e candidatos locais");

    rtcConfiguration cfg = {0};
    g_pc = rtcCreatePeerConnection(&cfg);
    rtcSetLocalDescriptionCallback(g_pc, x_descricao);
    rtcSetGatheringStateChangeCallback(g_pc, x_coleta);
    rtcSetDataChannelCallback(g_pc, x_canal);
    conferir(x_criar_trilha(), "trilha de video do outro lado");
    char *oferta = conexao_oferta();
    conferir(rtcSetRemoteDescription(g_pc, oferta, "offer") >= 0, "oferta aceita pelo outro lado");
    free(oferta);
    for (int i = 0; i < e.locais.total && !g_com_perda; i++) // com perda, só pelo retransmissor
        rtcAddRemoteCandidate(g_pc, e.locais.cand[i], e.locais.mid[i]);
    conferir(ESPERAR(g_coletou, 10), "resposta gerada");
    static char sdp[32768];
    rtcGetLocalDescription(g_pc, sdp, sizeof sdp); // já com os candidatos
    conferir(strstr(sdp, "a=ssrc:42") != NULL, "resposta com a trilha de video");
    pthread_t th_rede;
    char cand[128];
    if (g_com_perda)
        conferir(rede_com_perda(sdp, &th_rede, cand, sizeof cand), "rede com perda montada");
    conferir(conexao_aplicar_resposta(sdp), "resposta aplicada");
    if (g_com_perda) {
        XCandidatos r = {.total = 1};
        snprintf(r.cand[0], sizeof r.cand[0], "%s", cand);
        strcpy(r.mid[0], "0");
        conferir(conexao_adicionar_remotos(&r) == 1, "candidato do retransmissor aceito");
    }
    conferir(ESPERAR((conexao_ler(&e), e.conectado), 15), "ICE e DTLS conectados");
    conferir(ESPERAR((conexao_ler(&e), e.handshake_ok), 5), "handshake do canal message");
    conferir(ESPERAR(g_dimensoes > 0, 5), "resolucao 1280x720 pedida");
    conferir(ESPERAR(g_trilha_aberta, 5), "trilha de video aberta");

    // 60 quadros por segundo, lendo os decodificados como a janela faria
    int enviados = 0, exibidos = 0, l = 0, a = 0;
    uint32_t seq = 0;
    bool cores_ok = false;
    double t0 = armGetSystemTick() / 1e9;
    for (long i = proximo_aud(video, tam, 0); i < tam && g_trilha >= 0;) {
        long fim = proximo_aud(video, tam, i + 5);
        rtcSetTrackRtpTimestamp(g_trilha, (uint32_t)(enviados * 1500));
        g_perder = enviados >= 5; // o primeiro quadro-chave chega inteiro
        if (rtcSendMessage(g_trilha, (const char *)video + i, (int)(fim - i)) >= 0) enviados++;
        i = fim;
        while (g_blocos_som * 0.020 < enviados / 60.0) x_enviar_som();
        if (enviados == 90 && g_canal_input >= 0) { // vibração: motores 80/40, 300 ms
            const uint8_t vib[VIBRACAO_TAMANHO] = {128, 0, 0, 0, 80, 40, 0, 0, 44, 1, 0, 0, 0};
            rtcSendMessage(g_canal_input, (const char *)vib, sizeof vib);
        }
        while (armGetSystemTick() / 1e9 < t0 + enviados / 60.0) usleep(500);
        conexao_ler(&e);
        AVFrame *q = decod_pegar_quadro();
        if (q) {
            exibidos++;
            seq++;
            l = q->width;
            a = q->height;
            int min = 255, max = 0; // imagem de verdade, não um quadro liso
            for (int x = 0; x < l; x++) {
                int y = q->data[0][(a / 2) * q->linesize[0] + x];
                if (y < min) min = y;
                if (y > max) max = y;
            }
            cores_ok = max - min > 60;
            EstadoControle parado = {0};
            MetadadoQuadro m = {.chave = (uint32_t)q->pts};
            uint8_t pac[INPUT_TAMANHO_MAX];
            conexao_enviar_input(pac, pacote_input_montar(pac, seq, seq * 16.0, &m, 1, &parado));
            decod_liberar_quadro(q);
        }
    }
    usleep(200000);
    DecodEstado d;
    decod_ler(&d);
    conexao_ler(&e);
    printf("       %d enviados, %lu montados, %lu decodificados, %d exibidos, %dx%d, decod %.2f ms (max %.2f), "
           "%lu erros, %d pacotes de input\n",
           enviados, e.quadros, d.decodificados, exibidos, l, a, d.ms_medio, d.ms_maximo, d.erros, (int)g_inputs);
    AudioEstado a_;
    audio_ler(&a_);
    SDL_AudioSpec formato = {SDL_AUDIO_S16, 2, 48000};
    SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &formato, NULL);
    conferir(ler_saida(arq_som, formato), "saida de som gravada");
    double hz, rms;
    medir_som(&hz, &rms);
    printf("       som: %d enviados, %lu recebidos, %lu perdidos, %lu refeitos, %lu erros, %lu faltas, alvo %d ms, "
           "saida %.0f Hz, volume %.0f\n", g_blocos_som, a_.pacotes, a_.perdidos, a_.refeitos, a_.erros, a_.faltas,
           a_.alvo_ms, hz, rms);
    conferir(a_.erros == 0 && a_.pacotes + a_.perdidos + 3 >= (unsigned long)g_blocos_som, "som decodificado");
    conferir(fabs(hz - 440) < 12 && rms > 4500 && rms < 6500, "tom de 440 Hz na saida, no volume certo");
    conferir(vibracao_recebidos() == 1, "relatorio de vibracao recebido");
    if (g_com_perda)
        conferir(g_som_fora >= 5 && a_.refeitos + 1 >= (unsigned long)g_som_fora, "som perdido refeito (FEC)");
    if (g_com_perda) {
        printf("       %d pacotes jogados fora, %lu NACKs, %lu recuperados, %lu quadros perdidos\n",
               (int)g_jogados_fora, e.rede.nacks, e.rede.recuperados, e.rede.quadros_perdidos);
        conferir(g_jogados_fora >= 10, "a rede perdeu pacotes");
        conferir(e.rede.recuperados + 2 >= (unsigned long)g_jogados_fora, "pacotes perdidos recuperados por NACK");
        conferir(e.rede.quadros_perdidos == 0, "nenhum quadro perdido");
    }
    conferir(enviados >= 170, "video de 3 s enviado");
    conferir(e.quadros + 2 >= (unsigned long)enviados, "quadros montados sem perda");
    conferir(d.decodificados + 2 >= (unsigned long)enviados && d.erros == 0, "quadros decodificados sem erro");
    conferir(exibidos >= enviados * 9 / 10 && l == 1280 && a == 720 && cores_ok, "quadros prontos para a tela");
    conferir(g_inputs > 100, "pacotes de input recebidos do outro lado");

    rtcClosePeerConnection(g_pc);
    rtcDeletePeerConnection(g_pc);
    conexao_encerrar();
    rtc_comum_finalizar();
    if (g_com_perda) {
        g_parar_rede = true;
        pthread_join(th_rede, NULL);
    }
    SDL_Quit();
    remove(arq_som);
    if (g_enc) opus_encoder_destroy(g_enc);
    free(video);
    free(g_resposta);
    printf(g_falhas ? "teste_conexao: %d FALHA(S)\n" : "teste_conexao: ok\n", g_falhas);
    return g_falhas != 0;
}
