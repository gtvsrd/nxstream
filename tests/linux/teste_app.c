// O app inteiro (source/main.c) no Linux, sem Xbox, internet nem conta.
//
// Aqui ficam versões de mentira do login, da API de streaming, da lista da nuvem e
// do HTTP, e um "Xbox" (outra conexão da libdatachannel) que transmite um vídeo de
// verdade. Um roteiro aperta teclas e botões e confere em que tela o app está e o
// que chegou ao "Xbox". --wrap do linker dá acesso às telas e às imagens.
//
// Uso: teste_app video.h264 [pasta para as fotos das telas]
// TESTE_PLACA=1 SDL_RENDER_DRIVER=opengl: com a placa de vídeo de verdade, sem abrir janela
#include "api/xapi.h"
#include "api/xnuvem.h"
#include "auth/auth.h"
#include "core/http.h"
#include "input/pacote_input.h"
#include "ui/sobreposicao.h"
#include "ui/tela.h"

#include <SDL3/SDL.h>
#include <pthread.h>
#include <rtc/rtc.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int nx_main(int argc, char *argv[]); // main() de source/main.c

static int g_falhas;
static void conferir(bool ok, const char *o_que);
static double agora(void) { return SDL_GetTicksNS() / 1e9; }
#define ESPERAR(cond, s) ({ double fim_ = agora() + (s); while (!(cond) && agora() < fim_) usleep(3000); (cond); })

// ---------------------------------------------------------------------------
// Que tela o app mostra (chamadas interceptadas)
// ---------------------------------------------------------------------------
static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static char g_tela[32], g_texto[1024];
static atomic_bool g_menu_aberto, g_estat, g_aj_jogo;
static atomic_int g_sel_menu;

static void anotar(const char *tela, const char *a, const char *b, const char *c) {
    pthread_mutex_lock(&g_trava);
    snprintf(g_tela, sizeof g_tela, "%s", tela);
    snprintf(g_texto, sizeof g_texto, "%s|%s|%s", a ? a : "", b ? b : "", c ? c : "");
    pthread_mutex_unlock(&g_trava);
}
static bool na_tela(const char *tela, const char *trecho) {
    pthread_mutex_lock(&g_trava);
    bool ok = !strcmp(g_tela, tela) && (!trecho || strstr(g_texto, trecho));
    pthread_mutex_unlock(&g_trava);
    return ok;
}
void __real_ui_status(const char *, const char *, const char *, const char *);
void __wrap_ui_status(const char *t, const char *s, const char *d, const char *r) {
    anotar("status", t, s, d); __real_ui_status(t, s, d, r);
}
void __real_ui_codigo(const char *, const char *, const char *, const char *, const char *);
void __wrap_ui_codigo(const char *a, const char *e, const char *c, const char *s, const char *r) {
    anotar("codigo", e, c, s); __real_ui_codigo(a, e, c, s, r);
}
void __real_ui_mensagem(UiTipo, const char *, const char *, const char *);
void __wrap_ui_mensagem(UiTipo i, const char *t, const char *d, const char *r) {
    anotar("mensagem", t, d, r); __real_ui_mensagem(i, t, d, r);
}
void __real_ui_lista(const char *, const char *, const UiItem *, int, int, const char *, const char *);
void __wrap_ui_lista(const char *t, const char *s, const UiItem *i, int n, int sel, const char *m, const char *r) {
    anotar("lista", t, n ? i[sel].nome : "", r); __real_ui_lista(t, s, i, n, sel, m, r);
}
static int g_capas_linha, g_capas_fim; // capas inteiras na linha da escolhida, e onde a última acaba
void __real_ui_nuvem(const UiNuvem *, const char *);
void __wrap_ui_nuvem(const UiNuvem *n, const char *r) {
    int linha = 0, fim = 0, y = 0;
    for (int i = 0; i < n->n_cartoes; i++) if (n->cartoes[i].selecionado) y = n->cartoes[i].y;
    for (int i = 0; i < n->n_cartoes; i++)
        if (n->cartoes[i].y == y) { linha++; if (n->cartoes[i].x + n->capa_l > fim) fim = n->cartoes[i].x + n->capa_l; }
    g_capas_linha = linha, g_capas_fim = fim;
    anotar("nuvem", n->nome, n->n_rotulos ? n->rotulos[n->n_rotulos - 1].texto : "", n->aviso); __real_ui_nuvem(n, r);
}
void __real_ui_ajustes(const UiAjustes *);
void __wrap_ui_ajustes(const UiAjustes *a) {
    anotar("ajustes", a->itens[a->selecionado].nome, a->itens[a->selecionado].valor, a->ajuda); __real_ui_ajustes(a);
}
void __real_ui_perfil(const UiPerfil *, const char *);
void __wrap_ui_perfil(const UiPerfil *p, const char *r) {
    anotar("perfil", p->gamertag, p->rotulo, NULL); __real_ui_perfil(p, r);
}
bool __real_video_tela_iniciar(void);
bool __wrap_video_tela_iniciar(void) { anotar("video", NULL, NULL, NULL); return __real_video_tela_iniciar(); }
void __real_sobre_limpar(uint8_t);
void __wrap_sobre_limpar(uint8_t f) { g_menu_aberto = f > 0; g_estat = g_aj_jogo = false; __real_sobre_limpar(f); }
void __real_sobre_menu(const char *, const char *, const char *const *, int, int, const char *);
void __wrap_sobre_menu(const char *t, const char *s, const char *const *i, int n, int sel, const char *r) {
    g_sel_menu = sel; __real_sobre_menu(t, s, i, n, sel, r);
}
void __real_sobre_estatisticas(const UiEstatisticas *);
void __wrap_sobre_estatisticas(const UiEstatisticas *e) { g_estat = e->largura > 0; __real_sobre_estatisticas(e); }
void __real_sobre_ajustes(const UiAjustes *);
void __wrap_sobre_ajustes(const UiAjustes *a) { g_aj_jogo = true; __real_sobre_ajustes(a); }

// O driver sem tela da SDL não tem foco de verdade
static atomic_bool g_foco = true;
static SDL_Window *g_janela;
SDL_Window *__wrap_SDL_GetKeyboardFocus(void) { return g_foco ? g_janela : NULL; }
bool __wrap_SDL_OpenURL(const char *u) { return strstr(u, "otc=TESTE123") != NULL; }

// Tempo de desenho das telas (a CPU desenha no tamanho da janela)
static atomic_int g_desenho_us;
void __real_ui_renderizar(uint32_t *, int, double);
void __wrap_ui_renderizar(uint32_t *px, int passo, double t) {
    double ini = agora();
    __real_ui_renderizar(px, passo, t);
    g_desenho_us = (int)((agora() - ini) * 1e6);
}

// Mouse: procura na tela a área pedida e devolve o meio dela, em pontos da janela
static atomic_int g_procurar = -1, g_procurar_indice, g_largura_janela, g_altura_janela;
static float g_achou_x, g_achou_y;
static atomic_bool g_achou, g_faixa_preta;
static void procurar(SDL_Renderer *r) {
    int l, a, l0 = 1 << 30, l1 = -1, a0 = 1 << 30, a1 = -1;
    SDL_GetWindowSize(g_janela, &l, &a);
    g_largura_janela = l;
    g_altura_janela = a;
    if (g_procurar < 0)
        return;
    for (int y = 0; y < a; y += 4)
        for (int x = 0; x < l; x += 4) {
            int tx, ty, i;
            ui_ponto((float)x, (float)y, &tx, &ty);
            if ((int)ui_area(tx, ty, &i) == g_procurar && i == g_procurar_indice) {
                l0 = SDL_min(l0, x); l1 = SDL_max(l1, x);
                a0 = SDL_min(a0, y); a1 = SDL_max(a1, y);
            }
        }
    (void)r;
    g_achou = l1 >= 0;
    g_achou_x = (l0 + l1) / 2.0f;
    g_achou_y = (a0 + a1) / 2.0f;
    g_procurar = -1;
}

// Foto do que vai para a tela, tirada na thread que desenha
static atomic_bool g_foto;
static char g_foto_nome[64];
static const char *g_pasta;
static atomic_int g_cores;
bool __real_SDL_RenderPresent(SDL_Renderer *);
bool __wrap_SDL_RenderPresent(SDL_Renderer *r) {
    g_janela = SDL_GetRenderWindow(r);
    procurar(r);
    if (g_foto) {
        SDL_Surface *s = SDL_RenderReadPixels(r, NULL);
        int min = 255, max = 0;
        for (int i = 0; s && i < 400; i++) {
            Uint8 R, G, B, A;
            SDL_ReadSurfacePixel(s, (i * 37) % s->w, (i * 91) % s->h, &R, &G, &B, &A);
            if (G < min) min = G;
            if (G > max) max = G;
        }
        g_cores = max - min;
        g_faixa_preta = false;
        for (int i = 0; s && i < 4; i++) { // meio de cada borda
            Uint8 R, G, B, A;
            SDL_ReadSurfacePixel(s, i == 0 ? 1 : i == 1 ? s->w - 2 : s->w / 2, i < 2 ? s->h / 2 : i == 2 ? 1 : s->h - 2,
                                 &R, &G, &B, &A);
            g_faixa_preta = g_faixa_preta || G < 8;
        }
        if (s && g_pasta) {
            char c[512];
            snprintf(c, sizeof c, "%s/%s.bmp", g_pasta, g_foto_nome);
            SDL_SaveBMP(s, c);
        }
        SDL_DestroySurface(s);
        g_foto = false;
    }
    return __real_SDL_RenderPresent(r);
}
static int foto(const char *nome) { // devolve a variação de brilho da imagem
    snprintf(g_foto_nome, sizeof g_foto_nome, "%s", nome);
    g_foto = true;
    return ESPERAR(!g_foto, 3) ? (int)g_cores : -1;
}

// ---------------------------------------------------------------------------
// Serviços de mentira
// ---------------------------------------------------------------------------
static atomic_int g_abertas, g_encerradas, g_keepalives, g_verificacoes, g_consoles = 2;
static atomic_bool g_sem_internet, g_nuvem_pedida, g_alta, g_login_expirado;

AuthStatus auth_codigo_iniciar(AuthCodigo *c) {
    *c = (AuthCodigo){.codigo_usuario = "TESTE123", .endereco = "https://www.microsoft.com/link", .expira_em_s = 900, .intervalo_s = 1};
    return AUTH_OK;
}
static AuthStatus conta_nova(AuthConta *c) {
    auth_conta_liberar(c);
    c->access_token = strdup("a");
    c->refresh_token = strdup("teste");
    c->obtido_em = time(NULL);
    return AUTH_OK;
}
AuthStatus auth_codigo_verificar(const AuthCodigo *c, AuthConta *conta) {
    (void)c;
    return ++g_verificacoes < 2 ? AUTH_PENDENTE : conta_nova(conta);
}
AuthStatus auth_renovar(AuthConta *c) { return g_login_expirado ? AUTH_INVALIDO : conta_nova(c); }
static AuthStatus acesso(AuthStreaming *s, const char *oferta) {
    memset(s, 0, sizeof *s);
    s->gs_token = strdup("g");
    strcpy(s->base_uri, "https://teste.invalid");
    strcpy(s->gamertag, "Jogador Teste");
    strcpy(s->oferta, oferta);
    strcpy(s->regiao, "BrazilSouth");
    s->duracao_s = 14400;
    s->obtido_em = time(NULL);
    return AUTH_OK;
}
AuthStatus auth_streaming(const AuthConta *c, AuthStreaming *s) { (void)c; return acesso(s, "xhome"); }
AuthStatus auth_nuvem(const AuthConta *c, AuthStreaming *s) { (void)c; return acesso(s, "xgpuweb"); }
AuthStatus auth_foto_perfil(const AuthConta *c, char *u, int t, long *g) { (void)c; (void)u; (void)t; *g = 12345; return AUTH_ERRO; }
AuthStatus auth_token_console(const AuthConta *c, char **t) { (void)c; *t = strdup("t"); return AUTH_OK; }
const char *auth_ultimo_erro(void) { return "erro de teste"; }

bool http_iniciar(void) { return true; }
void http_encerrar(void) {}
bool http_requisicao(HttpMetodo m, const char *u, const char *const *h, const char *c, HttpResposta *r) {
    (void)m; (void)u; (void)h; (void)c;
    *r = (HttpResposta){.status = g_sem_internet ? 0 : 404};
    return !g_sem_internet;
}
void http_resposta_liberar(HttpResposta *r) { free(r->corpo); r->corpo = NULL; }
void http_descartar_conexoes(void) {}
void http_definir_ao_terminar(void (*f)(void)) { (void)f; }
void http_silencioso(bool s) { (void)s; }
char *http_codificar(const char *t) { return strdup(t); }

bool xnuvem_listar(const AuthStreaming *s, XTitulos *t, bool rapido) {
    (void)rapido;
    (void)s;
    static const char *nomes[] = {"Aventura na Montanha", "Corrida de Cristal", "Pokémon de Teste", "Reino das Águas"};
    t->total = t->total_servidor = 40;
    t->itens = calloc(40, sizeof *t->itens);
    for (int i = 0; i < 40; i++) {
        XTitulo *x = &t->itens[i];
        snprintf(x->titulo_id, sizeof x->titulo_id, "JOGO%d", i);
        snprintf(x->produto_id, sizeof x->produto_id, "P%d", i);
        if (i < 4) snprintf(x->nome, sizeof x->nome, "%s", nomes[i]);
        else snprintf(x->nome, sizeof x->nome, "Jogo %02d", i);
        strcpy(x->editora, "Editora");
        x->tem_direito = true;
        x->recente = i < 3 ? i + 1 : 0;
        x->novidade = i == 9 ? 1 : i == 5 ? 2 : 0; // o Jogo 09 chegou por último
        x->generos = i < 4 ? 1u << 0 : i < 14 ? 1u << 2 : 1u << 11;
    }
    return true;
}
const char *xnuvem_ultimo_erro(void) { return "erro de teste"; }
bool xnuvem_carregar_salva(XTitulos *t) { (void)t; return false; }

// --- O "Xbox" ----------------------------------------------------------------
static uint8_t *g_video;
static long g_tam_video;
static struct { atomic_int pc; atomic_int trilha; atomic_bool coletou, aberta; char sdp[32768]; } g_x;
static atomic_int g_inputs;
static atomic_uint g_botoes, g_botoes_vistos;
// Cada mudança dos botões, como o Xbox a recebeu
static struct { double t; unsigned b; } g_hist[4096];
static atomic_int g_n_hist;
static atomic_int g_chaves;

static void x_coleta(int pc, rtcGatheringState e, void *u) { (void)pc; (void)u; if (e == RTC_GATHERING_COMPLETE) g_x.coletou = true; }
static void x_aberta(int id, void *u) { (void)id; (void)u; g_x.aberta = true; }
static void x_pli(int id, void *u) { (void)id; (void)u; g_chaves++; }
static void x_mensagem(int id, const char *d, int tam, void *u) {
    (void)u;
    char nome[32] = "";
    rtcGetDataChannelLabel(id, nome, sizeof nome);
    int n = tam < 0 ? (int)strlen(d) : tam;
    if (!strcmp(nome, "message") && memmem(d, (size_t)n, "\"Handshake\"", 11)) {
        static const char ack[] = "{\"type\":\"HandshakeAck\",\"version\":\"messageV1\",\"id\":\"0\",\"cv\":\"0\"}";
        rtcSendMessage(id, ack, (int)sizeof ack - 1);
    } else if (!strcmp(nome, "input")) {
        g_inputs++;
        // Relatório do controle: cabeçalho (14), metadados (1 + 28 cada), 1 + controle
        const uint8_t *p = (const uint8_t *)d;
        int tipo = p[0] | p[1] << 8, pos = 14;
        if (tipo & 1) pos += 1 + p[pos] * 28;
        if ((tipo & 2) && pos + 4 <= n) {
            unsigned b = p[pos + 2] | p[pos + 3] << 8;
            if (b != g_botoes && g_n_hist < 4096) {
                g_hist[g_n_hist].t = agora();
                g_hist[g_n_hist].b = b;
                g_n_hist++;
            }
            g_botoes = b;
            g_botoes_vistos |= b;
        }
    }
}
static void x_canal(int pc, int dc, void *u) { (void)pc; (void)u; rtcSetMessageCallback(dc, x_mensagem); }

static long proximo_aud(const uint8_t *d, long tam, long de) {
    for (long i = de; i + 3 < tam; i++)
        if (!d[i] && !d[i + 1] && d[i + 2] == 1 && (d[i + 3] & 0x1F) == 9)
            return i > 0 && !d[i - 1] ? i - 1 : i;
    return tam;
}
static atomic_bool g_parar;
static void *thread_video(void *u) {
    (void)u;
    uint32_t n = 0;
    long i = 0;
    int de = -1;
    double prox = agora();
    while (!g_parar) {
        if (g_x.pc < 0 || !g_x.aberta) { usleep(2000); prox = agora(); continue; }
        if (de != g_x.pc) { de = g_x.pc; i = 0; } // conexão nova: do quadro-chave
        long fim = proximo_aud(g_video, g_tam_video, i + 5);
        rtcSetTrackRtpTimestamp(g_x.trilha, n++ * 1500);
        rtcSendMessage(g_x.trilha, (const char *)g_video + i, (int)(fim - i));
        i = fim >= g_tam_video ? 0 : fim;
        prox += 1 / 60.0;
        if (prox > agora()) usleep((useconds_t)((prox - agora()) * 1e6));
    }
    return NULL;
}
static void x_cair(void) { // o Xbox some da rede
    int pc = g_x.pc;
    g_x.aberta = false;
    g_x.pc = -1;
    usleep(40000);
    if (pc >= 0) { rtcClosePeerConnection(pc); rtcDeletePeerConnection(pc); }
}

void xapi_definir_1080p(bool sim) { g_alta = sim; }
bool xapi_listar_consoles(const AuthStreaming *s, XConsoles *c) {
    (void)s;
    memset(c, 0, sizeof *c);
    c->total = g_consoles;
    c->itens[0] = (XConsole){"XBOX da Sala", "S1", "On", "XboxSeriesX"};
    c->itens[1] = (XConsole){"XBOX do Quarto", "S2", "ConnectedStandby", "XboxOne"};
    return true;
}
bool xapi_sessao_iniciar(const AuthStreaming *s, const char *id, const char *titulo, XSessao *x) {
    (void)s; (void)id;
    if (g_sem_internet) return false;
    g_nuvem_pedida = titulo != NULL;
    snprintf(x->caminho, sizeof x->caminho, "sessao/%d", (int)++g_abertas);
    return true;
}
int  xapi_tempo_espera(const AuthStreaming *s, const char *t) { (void)s; (void)t; return 60; }
long xapi_sessoes_ativas(const AuthStreaming *s) { (void)s; return 200; }
XSessaoEstado xapi_sessao_estado(const AuthStreaming *s, const XSessao *x, char *d, int t) {
    (void)s; (void)x; if (t) d[0] = 0; return XSESSAO_PRONTA;
}
bool xapi_sessao_conectar(const AuthStreaming *s, const XSessao *x, const char *t) { (void)s; (void)x; (void)t; return true; }
long xapi_sessao_keepalive(const AuthStreaming *s, const XSessao *x) { (void)s; (void)x; g_keepalives++; return 200; }
bool xapi_sessao_encerrar(const AuthStreaming *s, const XSessao *x) { (void)s; (void)x; g_encerradas++; return true; }
bool xapi_sessao_enviar_sdp(const AuthStreaming *s, const XSessao *x, const char *oferta) {
    (void)s; (void)x;
    x_cair();
    rtcConfiguration cfg = {0};
    g_x.coletou = g_x.aberta = false;
    int pc = rtcCreatePeerConnection(&cfg);
    rtcSetGatheringStateChangeCallback(pc, x_coleta);
    rtcSetDataChannelCallback(pc, x_canal);
    rtcTrackInit t = {.direction = RTC_DIRECTION_SENDONLY, .codec = RTC_CODEC_H264, .payloadType = 102, .ssrc = 42, .mid = "1", .name = "xbox"};
    rtcPacketizerInit p = {.ssrc = 42, .cname = "xbox", .payloadType = 102, .clockRate = 90000,
                           .nalSeparator = RTC_NAL_SEPARATOR_START_SEQUENCE, .maxFragmentSize = 1100};
    g_x.trilha = rtcAddTrackEx(pc, &t);
    rtcSetH264Packetizer(g_x.trilha, &p);
    rtcChainPliHandler(g_x.trilha, x_pli);
    rtcSetOpenCallback(g_x.trilha, x_aberta);
    bool ok = rtcSetRemoteDescription(pc, oferta, "offer") >= 0;
    g_x.pc = pc;
    return ok;
}
int xapi_sessao_receber_sdp(const AuthStreaming *s, const XSessao *x, char **r) {
    (void)s; (void)x;
    if (!g_x.coletou) return 0;
    rtcGetLocalDescription(g_x.pc, g_x.sdp, sizeof g_x.sdp);
    *r = strdup(g_x.sdp);
    return 1;
}
bool xapi_sessao_enviar_ice(const AuthStreaming *s, const XSessao *x, const XCandidatos *l, const char *u) {
    (void)s; (void)x; (void)u;
    for (int i = 0; i < l->total; i++) rtcAddRemoteCandidate(g_x.pc, l->cand[i], l->mid[i]);
    return true;
}
int xapi_sessao_receber_ice(const AuthStreaming *s, const XSessao *x, XCandidatos *r) {
    (void)s; (void)x;
    r->total = 0;
    for (char *l = g_x.sdp; (l = strstr(l, "a=candidate:")) && r->total < 8; l++) {
        snprintf(r->cand[r->total], sizeof r->cand[0], "%.*s", (int)strcspn(l, "\r\n"), l);
        strcpy(r->mid[r->total++], "0");
    }
    return 1;
}
const char *xapi_ultimo_erro(void) { return g_sem_internet ? "Sem conexao com o servico de streaming (teste)." : ""; }

// ---------------------------------------------------------------------------
// Roteiro
// ---------------------------------------------------------------------------
static void tecla(SDL_Keycode k) {
    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .key = k, .down = true}};
    SDL_PushEvent(&e);
    usleep(40000);
    e.key.type = SDL_EVENT_KEY_UP;
    e.key.down = false;
    SDL_PushEvent(&e);
    usleep(60000);
}
static void digitar(const char *t) {
    SDL_Event e = {.text = {.type = SDL_EVENT_TEXT_INPUT, .text = t}};
    SDL_PushEvent(&e);
    usleep(60000);
}
static void mouse(SDL_EventType tipo, int b, float x, float y) {
    SDL_Event e = {.type = tipo};
    if (tipo == SDL_EVENT_MOUSE_MOTION) {
        e.motion.x = x, e.motion.y = y;
    } else {
        e.button.button = (Uint8)b, e.button.down = tipo == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.x = x, e.button.y = y;
    }
    SDL_PushEvent(&e);
    usleep(40000);
}
static void clicar_em(int b, float x, float y) {
    mouse(SDL_EVENT_MOUSE_MOTION, 0, x, y);
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, b, x, y);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP, b, x, y);
    usleep(60000);
}
static bool achar(UiArea tipo, int indice) {
    g_achou = false;
    g_procurar_indice = indice;
    g_procurar = tipo;
    return ESPERAR(g_procurar < 0, 2) && g_achou;
}
static bool clicar(UiArea tipo, int indice) {
    usleep(80000); // a tela nova já foi desenhada
    if (!achar(tipo, indice)) return false;
    clicar_em(SDL_BUTTON_LEFT, g_achou_x, g_achou_y);
    return true;
}
static void roda(float y) {
    SDL_Event e = {.wheel = {.type = SDL_EVENT_MOUSE_WHEEL, .y = y}};
    SDL_PushEvent(&e);
    usleep(60000);
}
static void redimensionar_ja(void *t) { SDL_SetWindowSize(g_janela, ((int *)t)[0], ((int *)t)[1]); }
static void redimensionar(int l, int a) {
    int t[2] = {l, a};
    SDL_RunOnMainThread(redimensionar_ja, t, true);
    ESPERAR(g_largura_janela == l && g_altura_janela == a, 2);
    usleep(150000);
}
static SDL_Joystick *g_pad;
static void botao(int b, bool apertado) { SDL_SetJoystickVirtualButton(g_pad, b, apertado); }
static void toque(int b) { botao(b, true); usleep(60000); botao(b, false); usleep(80000); }

// Apertos em ritmo de jogo, com os analógicos em movimento: o Xbox tem que receber
// cada um deles uma vez, na ordem, sem nada junto e sem demora.
static void bateria_de_botoes(const char *nome) {
    static const struct { int sdl; unsigned xbox; } B[] = {
        {SDL_GAMEPAD_BUTTON_DPAD_UP, XB_CIMA}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XB_BAIXO},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XB_ESQUERDA}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XB_DIREITA},
        {SDL_GAMEPAD_BUTTON_SOUTH, XB_A}, {SDL_GAMEPAD_BUTTON_EAST, XB_B}, {SDL_GAMEPAD_BUTTON_WEST, XB_X},
        {SDL_GAMEPAD_BUTTON_NORTH, XB_Y}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XB_LB}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XB_RB},
    };
    enum { N = 80 };
    static double quando[N * 2];
    unsigned esperado[N * 2], semente = 7;
    ESPERAR(!g_botoes, 1);
    g_n_hist = 0;
    int pacotes = g_inputs;
    double comeco = agora();
    for (int i = 0; i < N; i++) {
        semente = semente * 1103515245 + 12345;
        int k = (int)(semente >> 16) % 10, dura = i % 4 == 3 ? 20 : 60 + (int)(semente >> 20) % 80;
        esperado[i * 2] = B[k].xbox;
        esperado[i * 2 + 1] = 0;
        for (int v = 1; v >= 0; v--) {
            quando[i * 2 + !v] = agora();
            botao(B[k].sdl, v);
            for (int ms = 0; ms < (v ? dura : 40); ms += 4) {
                SDL_SetJoystickVirtualAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(ms * 211 % 20000));
                usleep(4000);
            }
        }
    }
    double ritmo = (g_inputs - pacotes) / (agora() - comeco);
    printf("       %.1f pacotes por segundo com os analogicos em movimento\n", ritmo);
    conferir(ritmo > 57 && ritmo < 63, "ritmo fixo mesmo com os analogicos em movimento");
    SDL_SetJoystickVirtualAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX, 0);
    ESPERAR(g_n_hist >= N * 2, 1);
    int certos = 0, total = g_n_hist;
    double pior = 0, soma = 0;
    for (int i = 0; i < N * 2 && i < total; i++) {
        certos += g_hist[i].b == esperado[i];
        double d = (g_hist[i].t - quando[i]) * 1000;
        soma += d;
        if (d > pior) pior = d;
    }
    printf("       %s: %d de %d mudancas certas (%d recebidas), demora media %.1f ms, pior %.1f ms\n", nome, certos, N * 2,
           total, soma / (N * 2), pior);
    conferir(certos == N * 2 && total == N * 2 && pior < 60, nome);
}

static void conferir(bool ok, const char *o_que) {
    pthread_mutex_lock(&g_trava);
    if (ok) printf("ok     %s\n", o_que);
    else printf("FALHOU %s (tela: %s, %s)\n", o_que, g_tela, g_texto);
    pthread_mutex_unlock(&g_trava);
    fflush(stdout);
    if (!ok) g_falhas++;
}

static void *roteiro(void *u) {
    (void)u;
    // Login
    bool abriu = ESPERAR(na_tela("codigo", "TESTE123"), 10);
    conferir(abriu, "tela do codigo de login");
    if (!abriu) exit(1); // sem a janela, o resto só esperaria à toa
    conferir(foto("01-login") > 60, "tela desenhada");
    tecla(SDLK_RETURN); // abre o navegador e confere o login na hora
    conferir(ESPERAR(na_tela("lista", "XBOX da Sala"), 10), "login feito, lista de consoles");
    foto("02-lista-teclado");
    tecla(SDLK_DOWN);
    conferir(ESPERAR(na_tela("lista", "XBOX do Quarto"), 2), "seta escolhe o outro console");
    tecla(SDLK_UP);

    // Abas e configurações
    tecla(SDLK_Q);
    conferir(ESPERAR(na_tela("perfil", "Jogador Teste"), 3), "aba Perfil");
    tecla(SDLK_Q);
    conferir(ESPERAR(na_tela("ajustes", "Vibra"), 3), "aba Configuracoes");
    for (int i = 0; i < 3; i++) tecla(SDLK_DOWN);
    conferir(ESPERAR(na_tela("ajustes", "A melhor"), 2), "qualidade: a melhor por padrao");
    foto("03-ajustes");
    tecla(SDLK_DOWN);
    conferir(ESPERAR(na_tela("ajustes", "Autom"), 2), "decodificacao automatica por padrao");
    tecla(SDLK_RIGHT);
    conferir(ESPERAR(na_tela("ajustes", "Placa"), 2), "decodificacao muda");
    if (!getenv("TESTE_PLACA")) // com ela, o resto do teste decodifica pela placa de vídeo
        tecla(SDLK_LEFT);
    usleep(200000);
    conferir(access("ajustes.json", F_OK) == 0, "configuracoes gravadas");
    tecla(SDLK_E); tecla(SDLK_E);
    conferir(ESPERAR(na_tela("lista", NULL), 3), "de volta aos consoles");

    // Jogo pelo console
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("video", NULL), 15), "video na tela");
    conferir(g_alta && !g_nuvem_pedida, "pediu a melhor qualidade ao console");
    usleep(500000);
    conferir(foto("04-video") > 60, "imagem do jogo");
    int antes = g_inputs;
    usleep(1000000);
    int ritmo = g_inputs - antes;
    printf("       %d pacotes de controle por segundo\n", ritmo);
    conferir(ritmo >= 55 && ritmo <= 75, "pacotes de controle a 60 por segundo");

    // Controle no jogo
    g_botoes_vistos = 0;
    toque(SDL_GAMEPAD_BUTTON_SOUTH);
    conferir(ESPERAR(g_botoes_vistos == XB_A, 1), "A chega ao Xbox");
    toque(SDL_GAMEPAD_BUTTON_START);
    conferir(ESPERAR(g_botoes_vistos & XB_MENU, 1), "Menu chega ao Xbox");
    usleep(200000);
    bateria_de_botoes("botoes em ritmo de jogo");
    g_foco = false;
    usleep(100000);
    g_botoes_vistos = 0;
    toque(SDL_GAMEPAD_BUTTON_EAST);
    conferir(g_botoes_vistos == 0, "sem foco nada chega ao Xbox");
    g_foco = true;
    usleep(100000);

    // Menu pelo controle: View + Menu
    g_botoes_vistos = 0;
    botao(SDL_GAMEPAD_BUTTON_BACK, true); botao(SDL_GAMEPAD_BUTTON_START, true);
    conferir(ESPERAR(g_menu_aberto, 3), "View + Menu abrem o menu");
    botao(SDL_GAMEPAD_BUTTON_BACK, false); botao(SDL_GAMEPAD_BUTTON_START, false);
    usleep(150000);
    foto("05-menu");
    toque(SDL_GAMEPAD_BUTTON_DPAD_DOWN); toque(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    conferir(ESPERAR(g_sel_menu == 2, 1), "direcional anda no menu");
    g_botoes_vistos = 0;
    toque(SDL_GAMEPAD_BUTTON_SOUTH);
    conferir(ESPERAR(!g_menu_aberto && g_estat, 2), "estatisticas ligadas");
    usleep(300000);
    conferir(g_botoes_vistos == 0, "o A do menu nao vai para o jogo");
    usleep(1000000);
    foto("06-estatisticas");
    tecla(SDLK_F3);
    conferir(ESPERAR(!g_estat, 2), "F3 esconde as estatisticas");
    tecla(SDLK_F3);
    conferir(ESPERAR(g_estat, 2), "F3 mostra as estatisticas");
    tecla(SDLK_ESCAPE);
    conferir(ESPERAR(g_menu_aberto, 2), "Esc abre o menu");
    for (int i = 0; i < 3; i++) tecla(SDLK_DOWN);
    tecla(SDLK_RETURN);
    conferir(ESPERAR(g_aj_jogo, 2), "configuracoes dentro do jogo");
    foto("07-ajustes-jogo");
    tecla(SDLK_ESCAPE);
    conferir(ESPERAR(!g_menu_aberto, 2), "Esc fecha o menu");
    usleep(300000);
    conferir(na_tela("video", NULL), "e o jogo continua");

    // Queda: o Xbox some e a internet também, por alguns segundos
    int abertas = g_abertas;
    g_sem_internet = true;
    x_cair();
    conferir(ESPERAR(na_tela("status", "sem internet"), 15), "avisa que esta sem internet");
    foto("08-sem-internet");
    g_sem_internet = false;
    conferir(ESPERAR(na_tela("video", NULL), 20), "reconectou sozinho");
    conferir(g_abertas == abertas + 1 && ESPERAR(g_encerradas >= 1, 5), "com sessao nova, e a antiga encerrada");
    antes = g_inputs;
    ESPERAR(g_inputs > antes + 10, 5); // o canal do controle abre logo depois do vídeo
    g_botoes_vistos = 0;
    toque(SDL_GAMEPAD_BUTTON_WEST);
    conferir(ESPERAR(g_botoes_vistos & XB_X, 2), "controle funciona depois de reconectar");
    conferir(foto("09-reconectado") > 60, "imagem depois de reconectar");

    // Desconectar pelo menu
    int encerradas = g_encerradas;
    tecla(SDLK_ESCAPE);
    for (int i = 0; i < 4; i++) tecla(SDLK_DOWN);
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("lista", NULL), 10) && g_encerradas == encerradas + 1, "desconectar volta para a lista");
    toque(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    foto("10-lista-controle");

    // Nuvem
    toque(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    conferir(ESPERAR(na_tela("nuvem", "Todos os jogos (40)"), 5), "aba Nuvem com a grade");
    foto("11-nuvem");
    // Categorias: Todos, Adicionados recentemente, Ação e aventura, RPG, Outros
    SDL_SetJoystickVirtualAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    conferir(ESPERAR(na_tela("nuvem", "Adicionados recentemente ao Game Pass (2)"), 2), "RT: adicionados recentemente");
    conferir(na_tela("nuvem", "Jogo 09"), "o ultimo a chegar vem primeiro");
    usleep(300000);
    conferir(na_tela("nuvem", "Adicionados recentemente ao Game Pass (2)"), "RT segurado anda uma so");
    SDL_SetJoystickVirtualAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    foto("11-nuvem-novos");
    usleep(100000);
    tecla(SDLK_PAGEDOWN); tecla(SDLK_PAGEDOWN);
    conferir(ESPERAR(na_tela("nuvem", "RPG (10)"), 2), "PgDn: genero");
    tecla(SDLK_Y);
    ESPERAR(na_tela("mensagem", "Digite"), 2);
    digitar("0");
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("nuvem", "“0” em RPG (7)"), 2), "busca dentro do genero");
    tecla(SDLK_ESCAPE);
    conferir(ESPERAR(na_tela("nuvem", "RPG (10)"), 2), "voltar limpa a busca e fica no genero");
    tecla(SDLK_ESCAPE);
    conferir(ESPERAR(na_tela("nuvem", "Todos os jogos (40)"), 2), "voltar de novo mostra todos");
    tecla(SDLK_PAGEUP);
    usleep(150000);
    conferir(na_tela("nuvem", "Todos os jogos (40)"), "antes do primeiro nao ha nada");
    tecla(SDLK_Y);
    conferir(ESPERAR(na_tela("mensagem", "Digite"), 2), "busca aberta");
    digitar("poke"); digitar("x");
    tecla(SDLK_BACKSPACE);
    foto("12-busca");
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("nuvem", "Pokémon de Teste"), 2), "busca acha sem acento");
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("video", NULL), 15) && g_nuvem_pedida, "jogo da nuvem abre");
    tecla(SDLK_ESCAPE);
    for (int i = 0; i < 4; i++) tecla(SDLK_DOWN);
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("nuvem", NULL), 10), "da nuvem volta para a grade");
    tecla(SDLK_Q);
    conferir(ESPERAR(na_tela("lista", NULL), 5), "consoles de novo");

    // Janela em outras medidas: sem faixa preta, em tempo de 60 quadros/s
    static const int medidas[][2] = {{1920, 1010}, {900, 900}, {640, 360}, {3840, 2160}, {1920, 1010}};
    for (size_t i = 0; i < sizeof medidas / sizeof *medidas; i++) {
        char n[64];
        redimensionar(medidas[i][0], medidas[i][1]);
        snprintf(n, sizeof n, "20-janela-%dx%d", medidas[i][0], medidas[i][1]);
        bool ok = foto(n) > 60 && !g_faixa_preta;
        printf("       %s: tela desenhada em %.1f ms\n", n, g_desenho_us / 1000.0);
        conferir(ok, n);
    }

    // Tudo pelo mouse, com a janela maximizada
    conferir(clicar(UI_AREA_ABA, 3) && ESPERAR(na_tela("perfil", NULL), 3), "mouse: aba Perfil");
    foto("21-perfil");
    conferir(clicar(UI_AREA_BOTAO, 'L') && ESPERAR(na_tela("ajustes", NULL), 3), "mouse: botao de aba");
    conferir(clicar(UI_AREA_ITEM, 1) && ESPERAR(na_tela("ajustes", "Bot"), 2), "mouse: escolhe a configuracao");
    clicar(UI_AREA_ITEM, 0);
    conferir(ESPERAR(na_tela("ajustes", "Vibra"), 2), "mouse: outra configuracao");
    char antes_v[sizeof g_texto], depois[sizeof g_texto];
    snprintf(antes_v, sizeof antes_v, "%s", g_texto);
    clicar(UI_AREA_MAIS, 0);
    usleep(100000);
    snprintf(depois, sizeof depois, "%s", g_texto);
    conferir(strcmp(antes_v, depois) != 0, "mouse: seta muda o valor");
    clicar(UI_AREA_MENOS, 0);
    conferir(ESPERAR(!strcmp(antes_v, g_texto), 2), "mouse: a outra seta volta");
    foto("22-ajustes");
    // Tamanho das capas: a linha tem sempre a mesma largura
    static const struct { const char *nome; int por_linha; } tamanhos[] = {{"Grandes", 5}, {"Pequenas", 9}, {"Médias", 7}};
    for (int i = 0; i < 3; i++) {
        clicar(UI_AREA_ITEM, 0); // clicar na que já está escolhida mudaria o valor
        clicar(UI_AREA_ITEM, 6);
        conferir(ESPERAR(na_tela("ajustes", "Tamanho das capas"), 2), "tamanho das capas nas configuracoes");
        clicar(UI_AREA_MAIS, 6);
        conferir(ESPERAR(na_tela("ajustes", tamanhos[i].nome), 2), tamanhos[i].nome);
        clicar(UI_AREA_ABA, 1);
        ESPERAR(na_tela("nuvem", NULL), 5);
        if (clicar(UI_AREA_BOTAO, 'B')) usleep(200000);
        tecla(SDLK_DOWN); // da faixa para a grade
        char f[40];
        snprintf(f, sizeof f, "26-capas-%d", tamanhos[i].por_linha);
        foto(f);
        conferir(g_capas_linha == tamanhos[i].por_linha && g_capas_fim == 1178, "linha cheia e alinhada");
        conferir(clicar(UI_AREA_ABA, 2) && ESPERAR(na_tela("ajustes", NULL), 5), "volta as configuracoes");
    }
    conferir(clicar(UI_AREA_ABA, 1) && ESPERAR(na_tela("nuvem", NULL), 5), "mouse: aba Nuvem");
    if (clicar(UI_AREA_BOTAO, 'B')) usleep(200000); // limpa a busca de antes
    conferir(clicar(UI_AREA_FILTRO, 4) && ESPERAR(na_tela("nuvem", "Outros (26)"), 2), "mouse: escolhe a categoria");
    conferir(clicar(UI_AREA_BOTAO, '<') && ESPERAR(na_tela("nuvem", "RPG (10)"), 2), "mouse: categoria anterior");
    conferir(clicar(UI_AREA_FILTRO, 0) && ESPERAR(na_tela("nuvem", "Todos os jogos (40)"), 2), "mouse: todos");
    foto("23-nuvem");
    conferir(clicar(UI_AREA_CARTAO, 100000 + 1) && ESPERAR(na_tela("nuvem", NULL), 1), "mouse: 1o clique so escolhe o jogo");
    snprintf(antes_v, sizeof antes_v, "%s", g_texto);
    roda(-1);
    conferir(ESPERAR(strcmp(antes_v, g_texto) != 0, 2), "mouse: a roda desce a lista");
    roda(1);
    conferir(ESPERAR(!strcmp(antes_v, g_texto), 2), "mouse: e sobe");
    // Arrastar, como o dedo no Switch
    usleep(300000);
    achar(UI_AREA_CARTAO, 100000 + 1);
    float ax = g_achou_x, ay = g_achou_y;
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, ax, ay);
    for (int i = 1; i <= 8; i++) mouse(SDL_EVENT_MOUSE_MOTION, 0, ax, ay - i * 22);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, ax, ay - 176);
    conferir(ESPERAR(na_tela("nuvem", NULL) && strcmp(antes_v, g_texto), 2), "arrastar rola a grade e nao abre o jogo");
    conferir(clicar(UI_AREA_BOTAO, 'Y') && ESPERAR(na_tela("mensagem", "Digite"), 2), "mouse: Buscar no rodape");
    clicar_em(SDL_BUTTON_RIGHT, 30, 500);
    conferir(ESPERAR(na_tela("nuvem", NULL), 2), "mouse: botao direito volta");
    clicar_em(SDL_BUTTON_LEFT, 5, 500);
    usleep(150000);
    conferir(na_tela("nuvem", NULL), "mouse: clicar no vazio nao faz nada");
    conferir(clicar(UI_AREA_ABA, 0) && ESPERAR(na_tela("lista", NULL), 5), "mouse: aba Consoles");
    conferir(clicar(UI_AREA_ITEM, 0) && ESPERAR(na_tela("video", NULL), 15), "mouse: clique no console abre o jogo");
    usleep(700000);
    g_botoes_vistos = 0;
    clicar_em(SDL_BUTTON_LEFT, 960, 500);
    clicar_em(SDL_BUTTON_LEFT, 1800, 970);
    usleep(150000);
    conferir(g_botoes_vistos == 0 && na_tela("video", NULL) && !g_menu_aberto, "mouse: clicar no jogo nao faz nada");
    clicar_em(SDL_BUTTON_RIGHT, 960, 500);
    conferir(ESPERAR(g_menu_aberto, 2), "mouse: botao direito abre o menu do jogo");
    usleep(300000);
    foto("24-menu");
    conferir(clicar(UI_AREA_ITEM, 3) && ESPERAR(g_aj_jogo, 2), "mouse: configuracoes no jogo");
    usleep(300000);
    foto("25-ajustes-jogo");
    conferir(clicar(UI_AREA_BOTAO, 'B') && ESPERAR(!g_aj_jogo && g_menu_aberto, 2), "mouse: volta ao menu");
    usleep(300000);
    conferir(clicar(UI_AREA_BOTAO, 'B') && ESPERAR(!g_menu_aberto, 2), "mouse: fecha o menu");
    conferir(g_botoes_vistos == 0, "mouse: nada disso chegou ao Xbox");
    clicar_em(SDL_BUTTON_RIGHT, 960, 500);
    usleep(300000);
    conferir(clicar(UI_AREA_ITEM, 4) && ESPERAR(na_tela("lista", NULL), 10), "mouse: desconectar");
    redimensionar(1280, 720);

    // Fechar a janela no meio do jogo encerra a sessão no Xbox
    tecla(SDLK_RETURN);
    conferir(ESPERAR(na_tela("video", NULL), 15), "jogo aberto de novo");
    encerradas = g_encerradas;
    SDL_Event e = {.type = SDL_EVENT_QUIT};
    SDL_PushEvent(&e);
    conferir(ESPERAR(g_encerradas == encerradas + 1, 10), "fechar a janela encerra a sessao no Xbox");
    return NULL;
}

int main(int argc, char **argv) {
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) { fprintf(stderr, "uso: %s video.h264 [pasta]\n", argv[0]); return 2; }
    fseek(f, 0, SEEK_END);
    g_tam_video = ftell(f);
    rewind(f);
    g_video = malloc((size_t)g_tam_video);
    if (fread(g_video, 1, (size_t)g_tam_video, f) != (size_t)g_tam_video) return 2;
    fclose(f);
    if (argc > 2) {
        mkdir(argv[2], 0755);
        g_pasta = realpath(argv[2], NULL);
    }
    // Dados numa pasta nova: não mexe na conta de verdade
    char pasta[] = "/tmp/nxstream-teste-XXXXXX";
    if (!mkdtemp(pasta)) return 2;
    setenv("XDG_DATA_HOME", pasta, 1);
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_LINUX_CLASSIC, "0");
    // Um controle ligado neste PC não pode entrar no lugar do simulado
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x4e58/0x0001");
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "Controle de teste";
    d.vendor_id = 0x4e58;
    d.product_id = 0x0001;
    g_pad = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
    for (int e = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; e <= SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; e++)
        SDL_SetJoystickVirtualAxis(g_pad, e, -32768);
    g_x.pc = -1;
    pthread_t a, b;
    pthread_create(&b, NULL, thread_video, NULL);
    pthread_create(&a, NULL, roteiro, NULL);
    char *args[] = {"nxstream", NULL};
    int rc = nx_main(1, args);
    pthread_join(a, NULL);
    conferir(rc == 0, "app terminou sem erro");
    g_parar = true;
    pthread_join(b, NULL);
    char cmd[128];
    if (getenv("DETALHES")) {
        snprintf(cmd, sizeof cmd, "cat %s/nxstream/NXStream.log", pasta);
        if (system(cmd)) {}
    }
    snprintf(cmd, sizeof cmd, "rm -rf %s", pasta); // a pasta criada por mkdtemp acima
    if (system(cmd)) {}
    free(g_video);
    printf(g_falhas ? "teste_app: %d FALHA(S)\n" : "teste_app: ok\n", g_falhas);
    return g_falhas != 0;
}
