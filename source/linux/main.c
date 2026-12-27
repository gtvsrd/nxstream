// NXStream (Linux) - etapa 2: login, lista de consoles, vídeo, som e controle
//
// Mesmo fluxo de source/main.c (Switch), numa thread própria: aqui as chamadas
// de rede podem bloquear, porque quem desenha é a thread principal (janela.c).
// Ainda sem nuvem, configurações e reconexão automática.
#include "janela.h"
#include "linux/controle.h"
#include "api/config.h"
#include "api/xapi.h"
#include "auth/auth.h"
#include "core/http.h"
#include "core/log.h"
#include "core/terminar.h"
#include "input/vibracao.h"
#include "media/audio.h"
#include "media/decodificador.h"
#include "net/conexao.h"
#include "net/rtc_comum.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Limites iguais aos do Switch (source/main.c)
#define LIMITE_OFERTA_S     10
#define LIMITE_TROCA_S      30
#define LIMITE_CONECTAR_S   20
#define INTERVALO_CONSULTA  0.25
#define QUEDA_S             4.0   // fora de "conectado" por mais que isto = caiu

typedef enum { P_LOGIN, P_STREAMING, P_LISTA, P_SESSAO, P_SAIR } Passo;

static bool g_1080p = true; // melhor qualidade: o Xbox escolhe (o Series X já mandou 1440p)
static AuthConta g_conta;
static AuthStreaming g_streaming;
static XConsole g_console;
static bool g_recem_logado;

static void salvar_token(void) {
    if (!auth_salvar_refresh(NX_ARQ_TOKEN, g_conta.refresh_token))
        LOG("main: nao foi possivel salvar o token");
}

static void esquecer_conta(void) {
    auth_apagar(NX_ARQ_TOKEN);
    auth_conta_liberar(&g_conta);
    auth_streaming_liberar(&g_streaming);
    memset(&g_conta, 0, sizeof g_conta);
    memset(&g_streaming, 0, sizeof g_streaming);
    tela_conta(NULL);
}

// Mostra um erro e espera Enter (true) ou Esc/fechar (false)
static bool erro_tentar(const char *titulo, const char *detalhe, const char *rodape) {
    LOG("main: %s (%s)", titulo, detalhe ? detalhe : "-");
    tela_mensagem(UI_ERRO, titulo, detalhe, rodape);
    while (!janela_saindo()) {
        Tecla t = janela_esperar(3600);
        if (t == TECLA_OK) return true;
        if (t == TECLA_VOLTAR) return false;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Login por código
// ---------------------------------------------------------------------------
static Passo passo_login(void) {
    tela_status("NXStream", "Gerando o código de login...", NULL, NULL);
    AuthCodigo codigo;
    if (auth_codigo_iniciar(&codigo) != AUTH_OK)
        return erro_tentar("Não foi possível gerar o código de login.", auth_ultimo_erro(),
                           "Enter=Tentar de novo|Esc=Fechar") ? P_LOGIN : P_SAIR;

    const char *curto = codigo.endereco;
    if (!strncmp(curto, "https://", 8)) curto += 8;
    if (!strncmp(curto, "www.", 4)) curto += 4;

    double inicio = relogio_s(), proxima = codigo.intervalo_s;
    int intervalo = codigo.intervalo_s;
    bool sem_rede = false;
    while (!janela_saindo()) {
        double passou = relogio_s() - inicio;
        int restante = codigo.expira_em_s - (int)passou;
        if (restante <= 0)
            return erro_tentar("O código expirou.", NULL, "Enter=Gerar outro código|Esc=Fechar") ? P_LOGIN : P_SAIR;
        char status[128];
        if (sem_rede)
            snprintf(status, sizeof status, "Sem conexão no momento, tentando de novo...");
        else
            snprintf(status, sizeof status, "Aguardando login · o código expira em %d:%02d", restante / 60,
                     restante % 60);
        tela_codigo(NULL, curto, codigo.codigo_usuario, status, "Enter=Abrir a página no navegador|Esc=Fechar");

        if (passou >= proxima) {
            AuthStatus st = auth_codigo_verificar(&codigo, &g_conta);
            sem_rede = st == AUTH_ERRO_REDE;
            if (st == AUTH_OK) {
                salvar_token();
                g_recem_logado = true;
                return P_STREAMING;
            }
            if (st == AUTH_LENTO)
                intervalo += 5;
            else if (st != AUTH_PENDENTE && st != AUTH_ERRO_REDE)
                return erro_tentar("O login não foi concluído.", auth_ultimo_erro(),
                                   "Enter=Gerar outro código|Esc=Fechar") ? P_LOGIN : P_SAIR;
            proxima = relogio_s() - inicio + intervalo;
        }
        Tecla t = janela_esperar(0.25);
        if (t == TECLA_VOLTAR)
            return P_SAIR;
        if (t == TECLA_OK)
            janela_abrir_endereco(codigo.endereco);
    }
    return P_SAIR;
}

// ---------------------------------------------------------------------------
// Tokens do Xbox Live e do streaming
// ---------------------------------------------------------------------------
static Passo passo_streaming(void) {
    if (!g_recem_logado) {
        tela_status("NXStream", "Entrando na sua conta...", NULL, NULL);
        AuthStatus st = auth_renovar(&g_conta);
        if (st == AUTH_INVALIDO) {
            esquecer_conta();
            return P_LOGIN;
        }
        if (st != AUTH_OK)
            return erro_tentar("Não foi possível entrar na conta.", auth_ultimo_erro(),
                               "Enter=Tentar de novo|Esc=Fechar") ? P_STREAMING : P_SAIR;
        salvar_token(); // a Microsoft troca o refresh token a cada renovação
    }
    g_recem_logado = false;
    if (janela_saindo())
        return P_SAIR;
    tela_status("NXStream", "Conectando ao Xbox Live...", NULL, NULL);
    AuthStreaming novo = {0};
    if (auth_streaming(&g_conta, &novo) != AUTH_OK) {
        auth_streaming_liberar(&novo);
        return erro_tentar("Não foi possível acessar o Xbox Live.", auth_ultimo_erro(),
                           "Enter=Tentar de novo|Esc=Fechar") ? P_STREAMING : P_SAIR;
    }
    auth_streaming_liberar(&g_streaming);
    g_streaming = novo;
    tela_conta(g_streaming.gamertag);
    return P_LISTA;
}

// O acesso ao streaming dura algumas horas: renova se faltar menos de 10 min
static bool acesso_vencendo(void) {
    return g_streaming.duracao_s > 0 && time(NULL) - g_streaming.obtido_em > g_streaming.duracao_s - 600;
}

// ---------------------------------------------------------------------------
// Lista de consoles
// ---------------------------------------------------------------------------
static bool confirmar_saida_da_conta(void) {
    tela_mensagem(UI_AVISO, "Sair da conta?", "Será preciso fazer login de novo com um código.",
                  "Enter=Sair da conta|Esc=Cancelar");
    while (!janela_saindo()) {
        Tecla t = janela_esperar(3600);
        if (t == TECLA_OK) return true;
        if (t == TECLA_VOLTAR) return false;
    }
    return false;
}

static Passo passo_lista(void) {
    if (acesso_vencendo())
        return P_STREAMING;
    tela_status("NXStream", "Procurando seus consoles...", NULL, NULL);
    XConsoles cs = {0};
    if (!xapi_listar_consoles(&g_streaming, &cs)) // Enter renova o acesso antes de tentar
        return erro_tentar("Não foi possível listar seus consoles.", xapi_ultimo_erro(),
                           "Enter=Tentar de novo|Esc=Fechar") ? P_STREAMING : P_SAIR;

    UiItem itens[UI_MAX_ITENS];
    int total = cs.total < UI_MAX_ITENS ? cs.total : UI_MAX_ITENS, sel = 0;
    for (int i = 0; i < total; i++) {
        const XConsole *x = &cs.itens[i];
        snprintf(itens[i].nome, sizeof itens[i].nome, "%s", x->nome);
        snprintf(itens[i].detalhe, sizeof itens[i].detalhe, "%s · %s", xapi_tipo_amigavel(x->tipo),
                 xapi_estado_amigavel(x->estado));
        itens[i].estado = !strcmp(x->estado, "On") ? 1 : !strcmp(x->estado, "ConnectedStandby") ? 2 : 0;
        if (!strcmp(x->server_id, g_console.server_id))
            sel = i;
    }
    while (!janela_saindo()) {
        tela_lista("Seus consoles", g_1080p ? "Vídeo na melhor qualidade" : "Vídeo em 720p", itens, total, sel,
                   total ? NULL : "Nenhum console encontrado.\nAtive os Recursos remotos no Xbox e atualize a lista.",
                   total ? "Enter=Conectar|F5=Atualizar|Del=Sair da conta|Esc=Fechar"
                         : "F5=Atualizar|Del=Sair da conta|Esc=Fechar");
        switch (janela_esperar(3600)) {
            case TECLA_CIMA:  if (sel > 0) sel--; break;
            case TECLA_BAIXO: if (sel < total - 1) sel++; break;
            case TECLA_ATUALIZAR: return P_LISTA;
            case TECLA_VOLTAR: return P_SAIR;
            case TECLA_SAIR_CONTA:
                if (confirmar_saida_da_conta()) {
                    esquecer_conta();
                    return P_LOGIN;
                }
                break;
            case TECLA_OK:
                if (total) {
                    g_console = cs.itens[sel];
                    return P_SESSAO;
                }
                break;
            default: break;
        }
    }
    return P_SAIR;
}

// ---------------------------------------------------------------------------
// Sessão
// ---------------------------------------------------------------------------
static char g_titulo[96];

static Passo erro_sessao(const char *titulo, const char *detalhe) {
    if (janela_saindo())
        return P_SAIR;
    return erro_tentar(titulo, detalhe, "Enter=Tentar de novo|Esc=Voltar para a lista") ? P_SESSAO : P_LISTA;
}

// Prepara a sessão até ficar pronta. true = pronta; senão, *proximo diz para onde ir.
static bool preparar_sessao(XSessao *sessao, Passo *proximo) {
    double inicio = relogio_s();
    int conexoes = 0, erros = 0;
    char detalhe[160] = "", anterior[160] = "";
    for (;;) {
        double passou = relogio_s() - inicio;
        XSessaoEstado st = xapi_sessao_estado(&g_streaming, sessao, detalhe, sizeof detalhe);
        if (strcmp(detalhe, anterior)) {
            LOG("main: sessao: %s (%.0f s)", detalhe[0] ? detalhe : xapi_sessao_estado_texto(st), passou);
            snprintf(anterior, sizeof anterior, "%s", detalhe);
        }
        if (st == XSESSAO_PRONTA)
            return true;
        if (st == XSESSAO_FALHOU) {
            bool desligado = strstr(detalhe, "WaitingForServerToRegister") || strstr(detalhe, "XboxPowerOff");
            *proximo = desligado
                ? erro_sessao("O Xbox está desligado.", "Ligue o console pelo botão e tente de novo.\nPara ligar de "
                              "longe: Configurações > Geral > Opções de energia > Suspensão.")
                : erro_sessao("O console recusou a sessão.", detalhe);
            return false;
        }
        if (st != XSESSAO_ERRO) {
            erros = 0;
        } else if (++erros >= 5) {
            *proximo = erro_sessao("Perdi contato com o serviço de streaming.", xapi_ultimo_erro());
            return false;
        }
        if (st == XSESSAO_AGUARDA_LOGIN) {
            char *token = NULL;
            bool ok = ++conexoes <= SESSAO_MAX_CONNECT && auth_token_console(&g_conta, &token) == AUTH_OK &&
                      xapi_sessao_conectar(&g_streaming, sessao, token);
            free(token);
            if (!ok) {
                *proximo = erro_sessao("O console não aceitou o login.",
                                       "Confira se é a mesma conta configurada no Xbox.");
                return false;
            }
        }
        if (passou > SESSAO_TEMPO_MAX_PREPARO_S) {
            *proximo = erro_sessao("O console demorou demais para responder.",
                                   "Confira se ele está ligado ou em repouso e conectado à internet.");
            return false;
        }
        char texto[160];
        snprintf(texto, sizeof texto, "%s · %d s", xapi_tipo_amigavel(g_console.tipo), (int)passou);
        tela_status(g_titulo, xapi_sessao_estado_texto(st), texto, "Esc=Cancelar");
        if (janela_esperar(SESSAO_INTERVALO_ESTADO_S) == TECLA_VOLTAR || janela_saindo()) {
            *proximo = janela_saindo() ? P_SAIR : P_LISTA;
            return false;
        }
    }
}

// Troca SDP e candidatos e espera a conexão. NULL = conectado; "" = cancelado;
// senão, a mensagem de erro.
static const char *negociar(const XSessao *sessao) {
    ConexaoEstado e;
    double fim = relogio_s() + LIMITE_OFERTA_S;
    for (conexao_ler(&e); !(e.oferta_pronta && e.coleta_completa); conexao_ler(&e)) {
        if (e.erro[0] || relogio_s() > fim) return "A oferta local não ficou pronta.";
        if (janela_esperar(0.02) == TECLA_VOLTAR || janela_saindo()) return "";
    }
    char *oferta = conexao_oferta();
    bool ok = oferta && xapi_sessao_enviar_sdp(&g_streaming, sessao, oferta);
    free(oferta);
    if (!ok) return "O console não recebeu a oferta.";

    char *resposta = NULL;
    fim = relogio_s() + LIMITE_TROCA_S;
    for (int st; (st = xapi_sessao_receber_sdp(&g_streaming, sessao, &resposta)) != 1;) {
        if (st < 0) return "O console não aceitou a oferta.";
        if (relogio_s() > fim) return "O console não respondeu à oferta.";
        if (janela_esperar(INTERVALO_CONSULTA) == TECLA_VOLTAR || janela_saindo()) return "";
    }
    ok = conexao_aplicar_resposta(resposta);
    free(resposta);
    if (!ok) return "A resposta do console não foi aceita.";

    conexao_ler(&e);
    if (!xapi_sessao_enviar_ice(&g_streaming, sessao, &e.locais, e.ufrag))
        return "O console não recebeu os candidatos de rede.";
    XCandidatos remotos = {0};
    fim = relogio_s() + LIMITE_TROCA_S;
    for (int st; (st = xapi_sessao_receber_ice(&g_streaming, sessao, &remotos)) != 1;) {
        if (st < 0) return "Falha ao receber os candidatos do console.";
        if (relogio_s() > fim) return "O console não enviou os candidatos de rede.";
        if (janela_esperar(INTERVALO_CONSULTA) == TECLA_VOLTAR || janela_saindo()) return "";
    }
    xapi_filtrar_rede_local(&remotos);
    conexao_adicionar_remotos(&remotos);

    fim = relogio_s() + LIMITE_CONECTAR_S;
    for (conexao_ler(&e); !e.conectado; conexao_ler(&e)) {
        if (e.falhou || relogio_s() > fim)
            return "A conexão com o console falhou. Confira se o PC e o Xbox estão na mesma rede.";
        if (janela_esperar(0.02) == TECLA_VOLTAR || janela_saindo()) return "";
    }
    LOG("main: conectado ao console em %.2f s", e.t_conectado);
    return NULL;
}

// Keepalive numa thread própria: a chamada pode demorar e o vídeo não espera por ela
typedef struct {
    const XSessao *sessao;
    pthread_mutex_t trava;
    pthread_cond_t cond;
    bool parar;
} Keepalive;

static void *thread_keepalive(void *arg) {
    Keepalive *k = arg;
    pthread_mutex_lock(&k->trava);
    while (!k->parar) {
        struct timespec ate;
        clock_gettime(CLOCK_REALTIME, &ate);
        ate.tv_sec += SESSAO_INTERVALO_KEEPALIVE_S;
        while (!k->parar && pthread_cond_timedwait(&k->cond, &k->trava, &ate) != ETIMEDOUT) {}
        if (k->parar)
            break;
        pthread_mutex_unlock(&k->trava);
        long http = xapi_sessao_keepalive(&g_streaming, k->sessao);
        if (http < 200 || http >= 300)
            LOG("main: keepalive falhou (HTTP %ld)", http);
        pthread_mutex_lock(&k->trava);
    }
    pthread_mutex_unlock(&k->trava);
    return NULL;
}

// Conectado: mantém a sessão, pede quadros-chave e envia o pacote de input
// (controle e metadados dos quadros exibidos) 60 vezes por segundo, ou antes, se o
// controle mudar (até ENVIO_MIN_S entre pacotes). NULL = o usuário saiu.
#define ENVIO_S      (1.0 / 60)
#define ENVIO_MIN_S  0.008
static const char *acompanhar_video(void) {
    double inicio = relogio_s(), queda = -1, t_log = 0, t_chave = -10, t_janela = 0;
    unsigned long quadros = 0, bytes = 0, exibidos = 0;
    uint32_t seq = 0;
    uint32_t seq_log = 0;
    bool primeiro_botao = false;
    double proximo_envio = inicio, ultimo_envio = inicio;
    controle_pediu_saida(); // esquece um gesto antigo
    for (;;) {
        // Ritmo fixo: o tempo gasto no laço não atrasa os próximos envios
        proximo_envio += ENVIO_S;
        if (proximo_envio < relogio_s())
            proximo_envio = relogio_s();
        Tecla t;
        while ((t = janela_tecla()) == TECLA_NENHUMA && !janela_saindo() && relogio_s() < proximo_envio) {
            if (controle_mudou() && relogio_s() - ultimo_envio >= ENVIO_MIN_S) {
                proximo_envio = relogio_s();
                break;
            }
            SDL_DelayNS(1000000);
        }
        ultimo_envio = relogio_s();
        if (t == TECLA_VOLTAR || janela_saindo() || controle_pediu_saida())
            return NULL;
        double agora = relogio_s() - inicio;
        ConexaoEstado e;
        conexao_ler(&e); // também manda os pedidos de quadro-chave do montador
        DecodEstado d;
        decod_ler(&d);

        if (e.servidor_encerrou)
            return strstr(e.motivo_encerramento, "KickForServerShutdown") ? "O Xbox foi desligado."
                                                                          : "O Xbox encerrou a conexão.";
        if (e.estado == 2 /* RTC_CONNECTED */)
            queda = -1;
        else if (queda < 0)
            queda = agora;
        if (e.falhou || (queda >= 0 && agora - queda > QUEDA_S))
            return "A conexão com o Xbox caiu.";

        bool sem_inicio = e.quadros_chave == 0 && agora > 2 && agora - t_chave >= 2 && e.pedidos_quadro_chave < 5;
        if (sem_inicio || (d.precisa_chave && agora - t_chave >= 1)) {
            decod_limpar_pedido_chave();
            conexao_pedir_quadro_chave();
            t_chave = agora;
        }
        if (e.handshake_ok) {
            MetadadoQuadro meta[INPUT_MAX_METADADOS];
            int n = janela_metadados(meta, INPUT_MAX_METADADOS);
            uint32_t ms = (uint32_t)(agora * 1000);
            for (int i = 0; i < n; i++)
                meta[i].chegada_ms = meta[i].enviado_ms = meta[i].decodificado_ms = meta[i].exibido_ms = ms;
            EstadoControle c;
            controle_ler(&c);
            if (c.botoes && !primeiro_botao) {
                primeiro_botao = true;
                LOG("main: primeiro botao enviado ao Xbox (0x%04x)", c.botoes);
            }
            uint8_t pacote[INPUT_TAMANHO_MAX];
            conexao_enviar_input(pacote, pacote_input_montar(pacote, ++seq, agora * 1000, meta, n, &c));
        }
        if (agora - t_log >= (agora < 60 ? 10 : 60)) {
            double dt = agora - t_janela;
            unsigned long ex = janela_quadros_exibidos();
            double atraso, atraso_max;
            janela_atraso(&atraso, &atraso_max);
            AudioEstado a;
            audio_ler(&a);
            LOG("main: video %.0f fps, %.1f Mbps, %dx%d | tela %.0f/s, atraso %.0f ms (max %.0f) | decod %.1f ms (max %.1f), %lu erros, "
                "%lu descartados | audio %lu pacotes, %lu perdidos, %lu refeitos, fila %d/%d ms, %lu faltas | "
                "rede %lu faltaram, %lu recuperados, %lu quadros perdidos | input %.0f/s | vibracao %lu",
                (e.quadros - quadros) / dt, (e.bytes_video - bytes) * 8 / dt / 1e6, d.largura, d.altura,
                (ex - exibidos) / dt, atraso, atraso_max, d.ms_medio, d.ms_maximo, d.erros, d.descartados,
                a.pacotes, a.perdidos, a.refeitos, a.fila_ms, a.alvo_ms, a.faltas,
                montador_faltaram(&e.rede), e.rede.recuperados, e.rede.quadros_perdidos, (seq - seq_log) / dt,
                vibracao_recebidos());
            seq_log = seq;
            quadros = e.quadros;
            bytes = e.bytes_video;
            exibidos = ex;
            t_janela = t_log = agora;
        }
    }
}

static Passo passo_sessao(void) {
    if (acesso_vencendo())
        return P_STREAMING;
    snprintf(g_titulo, sizeof g_titulo, "Conectando a %s", g_console.nome);
    tela_status(g_titulo, "Abrindo a sessão", NULL, "Esc=Cancelar");
    xapi_definir_1080p(g_1080p);
    conexao_definir_resolucao(g_1080p ? 1920 : 1280, g_1080p ? 1080 : 720);

    XSessao sessao;
    if (!xapi_sessao_iniciar(&g_streaming, g_console.server_id, NULL, &sessao))
        return erro_sessao("Não foi possível abrir a sessão.", xapi_ultimo_erro());

    Passo proximo = P_LISTA;
    if (!preparar_sessao(&sessao, &proximo)) {
        xapi_sessao_encerrar(&g_streaming, &sessao);
        return janela_saindo() ? P_SAIR : proximo;
    }

    tela_status(g_titulo, "Montando a conexão", NULL, "Esc=Cancelar");
    Keepalive k = {.sessao = &sessao, .trava = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER};
    pthread_t th;
    bool tem_ka = pthread_create(&th, NULL, thread_keepalive, &k) == 0;

    char detalhe[200] = "";
    const char *problema = "Não foi possível montar a conexão WebRTC.";
    bool conectou = false;
    if (conexao_criar() && !(problema = negociar(&sessao))) {
        conectou = true;
        tela_status(g_titulo, "Esperando a imagem", "F11: tela cheia\nPara desconectar: Esc no teclado ou View + Menu segurados no controle", NULL);
        janela_mostrar_video(true);
        problema = acompanhar_video();
        janela_mostrar_video(false);
    } else if (problema[0]) {
        ConexaoEstado e;
        conexao_ler(&e);
        snprintf(detalhe, sizeof detalhe, "%s", e.erro);
    }

    tela_status(g_titulo, "Encerrando a sessão...", NULL, NULL);
    conexao_encerrar();
    if (tem_ka) {
        pthread_mutex_lock(&k.trava);
        k.parar = true;
        pthread_cond_signal(&k.cond);
        pthread_mutex_unlock(&k.trava);
        pthread_join(th, NULL);
    }
    xapi_sessao_encerrar(&g_streaming, &sessao);

    if (janela_saindo())
        return P_SAIR;
    if (!problema || !problema[0])
        return P_LISTA;
    return erro_sessao(problema, conectou || !detalhe[0] ? NULL : detalhe);
}

// ---------------------------------------------------------------------------
static void *thread_fluxo(void *arg) {
    (void)arg;
    g_conta.refresh_token = auth_carregar_refresh(NX_ARQ_TOKEN);
    Passo p = g_conta.refresh_token ? P_STREAMING : P_LOGIN;
    while (p != P_SAIR && !janela_saindo()) {
        janela_tecla(); // teclas apertadas na tela anterior não valem na próxima
        switch (p) {
            case P_LOGIN:     p = passo_login(); break;
            case P_STREAMING: p = passo_streaming(); break;
            case P_LISTA:     p = passo_lista(); break;
            case P_SESSAO:    p = passo_sessao(); break;
            case P_SAIR:      break;
        }
    }
    janela_fechar();
    return NULL;
}

// Token e log ficam em $XDG_DATA_HOME/nxstream, só para o usuário. Os caminhos de
// config.h são relativos (NX_PASTA_APP "."), então basta entrar na pasta.
static bool entrar_na_pasta(void) {
    umask(077);
    const char *xdg = getenv("XDG_DATA_HOME"), *casa = getenv("HOME");
    char base[512], pasta[600];
    if (xdg && xdg[0] == '/') {
        snprintf(base, sizeof base, "%s", xdg);
    } else if (casa && casa[0] == '/') {
        snprintf(base, sizeof base, "%s/.local", casa);
        mkdir(base, 0700);
        snprintf(base, sizeof base, "%s/.local/share", casa);
    } else {
        return false;
    }
    mkdir(base, 0700);
    snprintf(pasta, sizeof pasta, "%s/nxstream", base);
    if (mkdir(pasta, 0700) != 0 && errno != EEXIST)
        return false;
    return chdir(pasta) == 0;
}

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--720p")) {
            g_1080p = false;
        } else {
            printf("NXStream %s (Linux, em desenvolvimento)\nUso: %s [--720p]\n"
                   "--720p: menos qualidade, para redes lentas\n"
                   "Dados e log: ~/.local/share/nxstream\n", APP_VERSION, argv[0]);
            return strcmp(argv[i], "--ajuda") && strcmp(argv[i], "--help") ? 2 : 0;
        }
    }
    if (!entrar_na_pasta()) {
        fprintf(stderr, "NXStream: não foi possível criar a pasta de dados: %s\n", strerror(errno));
        return 1;
    }
    log_iniciar(NX_ARQ_LOG, isatty(STDERR_FILENO));
    LOG("main: versao %s para Linux, video %s", APP_VERSION, g_1080p ? "na melhor qualidade" : "em 720p");
    terminar_instalar();

    int saida = 1;
    pthread_t th;
    if (http_iniciar()) {
        if (janela_abrir() && pthread_create(&th, NULL, thread_fluxo, NULL) == 0) {
            janela_rodar();
            pthread_join(th, NULL);
            saida = 0;
        } else {
            fprintf(stderr, "NXStream: a janela não abriu (detalhes no log)\n");
        }
        rtc_comum_finalizar();
        janela_destruir();
        auth_conta_liberar(&g_conta);
        auth_streaming_liberar(&g_streaming);
        http_encerrar();
    }
    log_fechar();
    return saida;
}
