// NXStream (Linux) - janela SDL3 (ver janela.h)
#include "linux/janela.h"
#include "linux/controle.h"
#include "core/log.h"
#include "input/toque.h"
#include "media/decodificador.h"
#include "media/video_tela.h"
#include "ui/sobreposicao.h"
#include "ui/tela.h"

#include <SDL3/SDL.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#define QUADRO_UI_S (1.0 / 60) // as animações das telas contam com 60 quadros/s

static SDL_Window *g_janela;
static SDL_Renderer *g_render;
static SDL_Texture *g_tex_ui, *g_tex_sobre, *g_tex_video;
static int g_tex_l, g_tex_a;      // tamanho das duas primeiras
static int g_vid_l, g_vid_a;
static SDL_Colorspace g_vid_cores;
static SDL_PixelFormat g_vid_formato;
static unsigned char *g_fonte;

static enum { M_NADA, M_UI, M_VIDEO } g_modo;
static bool g_fechada, g_no_controle, g_redesenhar, g_menu, g_estatisticas;
static bool g_tem_imagem, g_sobre_visivel;
static double g_t0, g_desenhou;
static char g_erro_video[160];

// Teclado: teclas apertadas viram os mesmos botões do controle
static u64 g_teclas, g_teclas_novas, g_antes;
static bool g_digitando;
static char g_texto[41];

static Toque g_toque;
static float g_roda;               // voltas da roda ainda não usadas
static double g_mouse_mexeu = -10;

double relogio_s(void) { return armGetSystemTick() / 1e9; }

// ---------------------------------------------------------------------------
// Abrir e fechar
// ---------------------------------------------------------------------------
static bool carregar_fonte(void) {
    const char *caminhos[] = {
        getenv("NXSTREAM_FONTE"),
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
    };
    for (size_t i = 0; i < sizeof caminhos / sizeof *caminhos; i++) {
        size_t tam = 0;
        if (caminhos[i] && (g_fonte = SDL_LoadFile(caminhos[i], &tam))) {
            ui_definir_fonte(g_fonte);
            LOG("janela: fonte %s", caminhos[i]);
            return true;
        }
    }
    LOG("janela: nenhuma fonte encontrada; defina NXSTREAM_FONTE com o caminho de um .ttf");
    return false;
}

// Telas e menus têm o tamanho da janela, para o texto sair nítido e não sobrar
// faixa preta. Acima de 1440 linhas a placa de vídeo amplia o resto (a CPU desenha).
// true = o tamanho mudou.
static bool ajustar_texturas(void) {
    int l, a;
    if (!SDL_GetRenderOutputSize(g_render, &l, &a) || l < 1 || a < 1)
        return false;
    float f = SDL_min(1.0f, SDL_min(2560.0f / l, 1440.0f / a));
    l = SDL_max(1, (int)(l * f));
    a = SDL_max(1, (int)(a * f));
    if (g_tex_ui && l == g_tex_l && a == g_tex_a)
        return false;
    SDL_Texture *ui = SDL_CreateTexture(g_render, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, l, a);
    SDL_Texture *sobre = SDL_CreateTexture(g_render, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, l, a);
    if (!ui || !sobre) {
        LOG("janela: textura das telas %dx%d falhou: %s", l, a, SDL_GetError());
        SDL_DestroyTexture(ui);
        SDL_DestroyTexture(sobre);
        return false;
    }
    SDL_DestroyTexture(g_tex_ui);
    SDL_DestroyTexture(g_tex_sobre);
    g_tex_ui = ui;
    g_tex_sobre = sobre;
    g_tex_l = l;
    g_tex_a = a;
    SDL_SetTextureBlendMode(g_tex_ui, SDL_BLENDMODE_NONE);
    SDL_SetTextureBlendMode(g_tex_sobre, SDL_BLENDMODE_BLEND);
    ui_definir_saida(l, a);
    return true;
}

bool janela_abrir(void) {
    SDL_SetAppMetadata("NXStream", APP_VERSION, "io.github.gtvsrd.nxstream");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        LOG("janela: SDL_Init falhou: %s", SDL_GetError());
        return false;
    }
    if (!SDL_CreateWindowAndRenderer("NXStream", UI_LARGURA, UI_ALTURA,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &g_janela, &g_render)) {
        LOG("janela: nao foi possivel abrir a janela: %s", SDL_GetError());
        return false;
    }
    // Sem som ou sem controle o app funciona do mesmo jeito: só avisa
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        LOG("janela: sem som: %s", SDL_GetError());
    // Controle sempre pelo evdev: é o único caminho que dá para reservar (controle.c)
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
        LOG("janela: sem controles: %s", SDL_GetError());
    SDL_SetRenderVSync(g_render, 1);
    if (!ajustar_texturas())
        return false;
    LOG("janela: SDL %d, video %s, desenho %s", SDL_GetVersion(), SDL_GetCurrentVideoDriver(),
        SDL_GetRendererName(g_render));
    g_t0 = relogio_s();
    ui_definir_entrada(UI_TECLADO);
    return carregar_fonte();
}

void janela_destruir(void) {
    controle_encerrar();
    SDL_DestroyTexture(g_tex_video);
    SDL_DestroyTexture(g_tex_sobre);
    SDL_DestroyTexture(g_tex_ui);
    SDL_DestroyRenderer(g_render);
    SDL_DestroyWindow(g_janela);
    g_tex_video = g_tex_sobre = g_tex_ui = NULL;
    g_render = NULL;
    g_janela = NULL;
    SDL_Quit();
    SDL_free(g_fonte);
    g_fonte = NULL;
}

bool janela_aberta(void) { return !g_fechada; }

void janela_tela_cheia(bool sim) {
    if (sim != !!(SDL_GetWindowFlags(g_janela) & SDL_WINDOW_FULLSCREEN))
        SDL_SetWindowFullscreen(g_janela, sim);
}

bool janela_abrir_endereco(const char *url) {
    bool ok = !strncmp(url, "https://", 8) && SDL_OpenURL(url);
    if (!ok)
        LOG("janela: nao foi possivel abrir o navegador"); // sem o endereço: ele leva o código de login
    return ok;
}

// CLOCK_BOOTTIME anda com o PC suspenso; CLOCK_MONOTONIC, não
double janela_suspenso_s(void) {
    static double antes = -1;
    struct timespec b, m;
    clock_gettime(CLOCK_MONOTONIC, &m);
    clock_gettime(CLOCK_BOOTTIME, &b);
    double dif = (double)(b.tv_sec - m.tv_sec) + (b.tv_nsec - m.tv_nsec) / 1e9;
    double parado = antes < 0 ? 0 : dif - antes;
    antes = dif;
    return parado > 0 ? parado : 0;
}

// ---------------------------------------------------------------------------
// Eventos: teclado, controle e janela
// ---------------------------------------------------------------------------
static u64 botao_da_tecla(const SDL_KeyboardEvent *k) {
    switch (k->key) {
        case SDLK_RETURN: case SDLK_KP_ENTER: return HidNpadButton_A;
        case SDLK_ESCAPE: return HidNpadButton_B;
        case SDLK_UP:     return HidNpadButton_AnyUp;
        case SDLK_DOWN:   return HidNpadButton_AnyDown;
        case SDLK_LEFT:   return HidNpadButton_AnyLeft;
        case SDLK_RIGHT:  return HidNpadButton_AnyRight;
        case SDLK_F5:     return HidNpadButton_Minus;
        case SDLK_F10:    return HidNpadButton_Plus;
        case SDLK_PAGEUP:   return HidNpadButton_ZL;
        case SDLK_PAGEDOWN: return HidNpadButton_ZR;
        default: break;
    }
    if (g_digitando)
        return 0;
    switch (k->key) {
        case SDLK_X: return HidNpadButton_X;
        case SDLK_Y: return HidNpadButton_Y;
        case SDLK_Q: return HidNpadButton_L;
        case SDLK_E: return HidNpadButton_R;
        case SDLK_TAB: return (k->mod & SDL_KMOD_SHIFT) ? HidNpadButton_L : HidNpadButton_R;
        default: return 0;
    }
}

static void entrada(UiEntrada e) {
    g_no_controle = e == UI_CONTROLE;
    ui_definir_entrada(e);
}

static void apagar_letra(void) { // o último caractere UTF-8
    size_t n = strlen(g_texto);
    while (n > 0 && (g_texto[--n] & 0xC0) == 0x80) {}
    g_texto[n] = 0;
}

static void tratar_tecla(const SDL_KeyboardEvent *k) {
    if (!k->down) {
        // Com Shift solto antes, Tab não acharia o mesmo botão: solta os dois
        g_teclas &= ~(k->key == SDLK_TAB ? (u64)(HidNpadButton_L | HidNpadButton_R) : botao_da_tecla(k));
        return;
    }
    entrada(UI_TECLADO);
    if (g_digitando && k->key == SDLK_BACKSPACE)
        apagar_letra();
    if (k->repeat)
        return;
    if (k->key == SDLK_F11) {
        janela_tela_cheia(!(SDL_GetWindowFlags(g_janela) & SDL_WINDOW_FULLSCREEN));
        return;
    }
    if (g_modo == M_VIDEO && k->key == SDLK_ESCAPE)
        g_menu = true;
    if (g_modo == M_VIDEO && k->key == SDLK_F3)
        g_estatisticas = true;
    u64 b = botao_da_tecla(k);
    g_teclas |= b;
    g_teclas_novas |= b;
}

// ---------------------------------------------------------------------------
// Mouse: o botão esquerdo faz o papel do dedo na tela do Switch (input/toque.h)
// ---------------------------------------------------------------------------
static void ponto_da_tela(float jx, float jy, int *x, int *y) {
    int l, a;
    float px = 0, py = 0;
    SDL_GetRenderOutputSize(g_render, &l, &a);
    SDL_RenderCoordinatesFromWindow(g_render, jx, jy, &px, &py);
    ui_ponto(px * g_tex_l / SDL_max(l, 1), py * g_tex_a / SDL_max(a, 1), x, y);
}

static void cursor_mao(bool mao) {
    static SDL_Cursor *cursores[2];
    static int atual;
    if (mao == atual)
        return;
    if (!cursores[mao])
        cursores[mao] = SDL_CreateSystemCursor(mao ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT);
    if (cursores[mao])
        SDL_SetCursor(cursores[mao]);
    atual = mao;
}

static void tratar_mouse(const SDL_Event *ev) {
    int x, y, i;
    g_mouse_mexeu = relogio_s();
    if (ev->type == SDL_EVENT_MOUSE_WHEEL) {
        g_roda += ev->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev->wheel.y : ev->wheel.y;
        return;
    }
    if (ev->type == SDL_EVENT_MOUSE_MOTION) {
        ponto_da_tela(ev->motion.x, ev->motion.y, &x, &y);
        cursor_mao(ui_area(x, y, &i) != UI_AREA_NADA);
        if (g_toque.encostado)
            toque_atualizar(&g_toque, true, x, y);
        return;
    }
    if (ev->button.button == SDL_BUTTON_LEFT) {
        ponto_da_tela(ev->button.x, ev->button.y, &x, &y);
        toque_atualizar(&g_toque, ev->button.down, x, y);
    } else if (ev->button.button == SDL_BUTTON_RIGHT && ev->button.down) { // voltar, como o Esc
        if (g_modo == M_VIDEO)
            g_menu = true;
        else
            g_teclas_novas |= HidNpadButton_B;
    }
}

Toque *janela_toque(void) { return &g_toque; }

static bool foco(void) { return !g_fechada && SDL_GetKeyboardFocus() == g_janela; }

// Lê tudo o que chegou. Chamada a cada 1 ms durante o jogo.
static void bombear(void) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST)
            g_redesenhar = true; // mudou de tamanho, foi descoberta...
        switch (ev.type) {
            case SDL_EVENT_QUIT:
                if (!g_fechada)
                    LOG("janela: fechada pelo usuario");
                g_fechada = true;
                SDL_HideWindow(g_janela); // o app ainda vai encerrar a sessão no Xbox
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST: // as teclas soltas fora daqui não chegam
                g_teclas = 0;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                tratar_tecla(&ev.key);
                break;
            case SDL_EVENT_MOUSE_MOTION:
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                tratar_mouse(&ev);
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (g_digitando && strlen(g_texto) + strlen(ev.text.text) < sizeof g_texto)
                    strcat(g_texto, ev.text.text);
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (foco())
                    entrada(UI_CONTROLE);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                controle_evento(&ev);
                entrada(UI_CONTROLE);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                controle_evento(&ev);
                entrada(SDL_HasGamepad() ? UI_CONTROLE : UI_TECLADO);
                break;
            default: break;
        }
    }
    bool f = foco();
    controle_reservar(f);
    controle_atualizar(f);
    u64 b = controle_botoes();
    g_teclas_novas |= b & ~g_antes; // apertos do controle também não se perdem entre leituras
    g_antes = b;
}

void padUpdate(PadState *pad) {
    bombear();
    pad->segurados = g_teclas | controle_botoes();
    if (g_roda >= 1 || g_roda <= -1) { // uma linha por vez
        g_teclas_novas |= g_roda > 0 ? HidNpadButton_AnyUp : HidNpadButton_AnyDown;
        g_roda += g_roda > 0 ? -1 : 1;
    }
    pad->apertados = g_teclas_novas;
    g_teclas_novas = 0;
}

bool janela_pediu_estatisticas(void) {
    bool e = g_estatisticas;
    g_estatisticas = false;
    return e;
}

bool janela_pediu_menu(void) {
    bool m = g_menu;
    g_menu = false;
    return m;
}

void janela_digitar(bool sim, const char *inicial) {
    g_digitando = sim;
    if (sim) {
        size_t n = SDL_strlcpy(g_texto, inicial ? inicial : "", sizeof g_texto);
        if (n >= sizeof g_texto)
            apagar_letra();
        // A letra que abriu a busca ainda vai virar texto: descarta antes de ligar
        SDL_PumpEvents();
        SDL_FlushEvent(SDL_EVENT_TEXT_INPUT);
        SDL_StartTextInput(g_janela);
    } else {
        SDL_StopTextInput(g_janela);
    }
}

const char *janela_texto(void) { return g_texto; }

// ---------------------------------------------------------------------------
// Telas do app (ui/tela.h)
// ---------------------------------------------------------------------------
// Imagem inteira na janela, sem distorcer (faixas pretas se a proporção for outra)
static void desenhar_ajustado(SDL_Texture *t, int l, int a) {
    int jl, ja;
    SDL_GetRenderOutputSize(g_render, &jl, &ja);
    float e = SDL_min((float)jl / l, (float)ja / a);
    SDL_FRect r = {(jl - l * e) / 2, (ja - a * e) / 2, l * e, a * e};
    SDL_RenderTexture(g_render, t, NULL, &r);
}

static void limpar(void) {
    SDL_SetRenderDrawColor(g_render, 0, 0, 0, 255);
    SDL_RenderClear(g_render);
}

bool ui_iniciar(void) {
    if (!g_render)
        return false;
    SDL_ShowCursor();
    g_modo = M_UI;
    return true;
}
void ui_encerrar(void) {
    if (g_modo == M_UI)
        g_modo = M_NADA;
}
bool ui_ativa(void) { return g_modo == M_UI; }

void ui_desenhar(void) {
    if (g_modo != M_UI)
        return;
    double falta = g_desenhou + QUADRO_UI_S - relogio_s();
    if (falta > 0)
        SDL_DelayPrecise((Uint64)(falta * 1e9));
    g_desenhou = relogio_s();
    if (g_fechada)
        return;
    ajustar_texturas();
    void *px;
    int passo;
    if (SDL_LockTexture(g_tex_ui, NULL, &px, &passo)) {
        ui_renderizar(px, passo / 4, relogio_s() - g_t0);
        SDL_UnlockTexture(g_tex_ui);
    }
    limpar();
    SDL_RenderTexture(g_render, g_tex_ui, NULL, NULL);
    SDL_RenderPresent(g_render);
}

// ---------------------------------------------------------------------------
// Vídeo (media/video_tela.h): quadro YUV 4:2:0 -> textura (a GPU converte para RGB)
// ---------------------------------------------------------------------------
static bool enviar_quadro(const AVFrame *q) {
    bool nv12 = q->format == AV_PIX_FMT_NV12; // decodificado pela placa de vídeo
    if (!nv12 && q->format != AV_PIX_FMT_YUV420P && q->format != AV_PIX_FMT_YUVJ420P) {
        snprintf(g_erro_video, sizeof g_erro_video, "Formato de video nao suportado: %s",
                 av_get_pix_fmt_name(q->format));
        static bool avisou;
        if (!avisou)
            LOG("janela: %s", g_erro_video);
        avisou = true;
        return false;
    }
    bool cheia = q->color_range == AVCOL_RANGE_JPEG || q->format == AV_PIX_FMT_YUVJ420P;
    bool bt601 = q->colorspace == AVCOL_SPC_SMPTE170M || q->colorspace == AVCOL_SPC_BT470BG;
    SDL_Colorspace cores = bt601 ? (cheia ? SDL_COLORSPACE_JPEG : SDL_COLORSPACE_BT601_LIMITED)
                                 : (cheia ? SDL_COLORSPACE_BT709_FULL : SDL_COLORSPACE_BT709_LIMITED);
    SDL_PixelFormat formato = nv12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV;
    if (!g_tex_video || g_vid_l != q->width || g_vid_a != q->height || g_vid_cores != cores ||
        g_vid_formato != formato) {
        SDL_DestroyTexture(g_tex_video);
        g_tem_imagem = false;
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, formato);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STREAMING);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, q->width);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, q->height);
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_COLORSPACE_NUMBER, cores);
        g_tex_video = SDL_CreateTextureWithProperties(g_render, p);
        SDL_DestroyProperties(p);
        if (!g_tex_video) {
            LOG("janela: textura de video %dx%d falhou: %s", q->width, q->height, SDL_GetError());
            return false;
        }
        SDL_SetTextureBlendMode(g_tex_video, SDL_BLENDMODE_NONE);
        g_vid_l = q->width;
        g_vid_a = q->height;
        g_vid_cores = cores;
        g_vid_formato = formato;
        LOG("janela: video %dx%d, %s, faixa %s", q->width, q->height, bt601 ? "BT.601" : "BT.709",
            cheia ? "cheia" : "limitada");
    }
    if (nv12)
        return SDL_UpdateNVTexture(g_tex_video, NULL, q->data[0], q->linesize[0], q->data[1], q->linesize[1]);
    return SDL_UpdateYUVTexture(g_tex_video, NULL, q->data[0], q->linesize[0], q->data[1], q->linesize[1],
                                q->data[2], q->linesize[2]);
}

// Atraso do quadro completo até a troca de imagem: uma linha no log a cada 10 s no
// primeiro minuto e depois a cada 60 s
static void anotar_atraso(double chegou) {
    static double soma, maximo, desde, inicio;
    static int n;
    double agora = relogio_s(), ms = (agora - chegou) * 1000;
    if (agora - desde > 90 || desde == 0) { // vídeo novo
        soma = maximo = 0;
        n = 0;
        inicio = desde = agora;
    }
    soma += ms;
    n++;
    if (ms > maximo)
        maximo = ms;
    if (agora - desde >= (agora - inicio < 60 ? 10 : 60)) {
        LOG("janela: %.0f quadros/s na tela, atraso %.1f ms (max %.1f)", n / (agora - desde), soma / n, maximo);
        soma = maximo = 0;
        n = 0;
        desde = agora;
    }
}

bool video_tela_iniciar(void) {
    g_modo = M_VIDEO;
    g_tem_imagem = g_sobre_visivel = false;
    g_redesenhar = true;
    g_menu = false;
    g_erro_video[0] = 0;
    return true;
}
void video_tela_definir_tamanho(int largura, int altura) { (void)largura; (void)altura; } // a janela se ajusta
void video_tela_encerrar(void) {
    if (g_modo == M_VIDEO)
        g_modo = M_NADA;
    SDL_ShowCursor();
}
bool video_tela_ativa(void) { return g_modo == M_VIDEO; }
const char *video_tela_erro(void) { return g_erro_video; }

bool janela_esperar_quadro(double ate) {
    for (;;) {
        bombear();
        if (decod_tem_quadro())
            return true;
        double agora = relogio_s();
        if (agora >= ate || g_fechada || g_redesenhar || g_menu)
            return false;
        SDL_DelayNS(1000000);
    }
}

// Só redesenha quando há quadro novo, o texto por cima mudou ou a janela pediu.
// Redesenhando sempre, o quadro que chegasse esperaria a vez de uma imagem repetida.
long long video_tela_desenhar(AVFrame *q) {
    long long pts = -1;
    double chegou = 0;
    if (q) {
        if (!g_fechada && enviar_quadro(q)) {
            pts = q->pts;
            chegou = (double)q->pkt_dts / 1e9;
            g_tem_imagem = true;
        }
        decod_liberar_quadro(q);
    }
    if (g_fechada)
        return pts;
    if (relogio_s() - g_mouse_mexeu < 2) // no jogo o cursor só aparece enquanto o mouse mexe
        SDL_ShowCursor();
    else
        SDL_HideCursor();
    if (ajustar_texturas() | sobre_mudou()) {
        void *px;
        int passo;
        g_sobre_visivel = sobre_visivel();
        if (SDL_LockTexture(g_tex_sobre, NULL, &px, &passo)) {
            sobre_renderizar(px, passo / 4, g_tex_l, g_tex_a);
            SDL_UnlockTexture(g_tex_sobre);
        }
        g_redesenhar = true;
    }
    if (pts < 0 && !g_redesenhar && relogio_s() - g_desenhou < 0.25)
        return -1;
    g_redesenhar = false;
    g_desenhou = relogio_s();
    limpar();
    if (g_tem_imagem)
        desenhar_ajustado(g_tex_video, g_vid_l, g_vid_a);
    if (g_sobre_visivel)
        SDL_RenderTexture(g_render, g_tex_sobre, NULL, NULL);
    SDL_RenderPresent(g_render);
    if (chegou > 0)
        anotar_atraso(chegou);
    return pts;
}
