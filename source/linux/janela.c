// NXStream (Linux) - janela SDL3 (ver janela.h)
#include "janela.h"
#include "linux/controle.h"
#include "core/log.h"
#include "media/decodificador.h"

#include <SDL3/SDL.h>
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

static SDL_Window *g_janela;
static SDL_Renderer *g_render;
static SDL_Texture *g_tex_ui, *g_tex_video;
static int g_vid_l, g_vid_a;
static SDL_Colorspace g_vid_cores;
static bool g_tem_imagem;          // já há um quadro na textura de vídeo
static unsigned char *g_fonte;

static atomic_bool g_saindo, g_acabou, g_video;
static atomic_int g_tecla;
static bool g_no_controle;        // o rodapé mostra botões do controle, não teclas (thread principal)
static atomic_ulong g_exibidos;

// Protege o estado das telas (ui/tela.c não é seguro entre threads) e os metadados
static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static MetadadoQuadro g_meta[INPUT_MAX_METADADOS];
static int g_num_meta;
static double g_atraso_soma, g_atraso_max;
static int g_atraso_n;

double relogio_s(void) { return armGetSystemTick() / 1e9; }

// ---------------------------------------------------------------------------
// Fonte: a mesma tela do Switch, com uma fonte TrueType do sistema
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
    g_tex_ui = SDL_CreateTexture(g_render, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, UI_LARGURA, UI_ALTURA);
    if (!g_tex_ui) {
        LOG("janela: textura das telas falhou: %s", SDL_GetError());
        return false;
    }
    LOG("janela: SDL %d, video %s, desenho %s", SDL_GetVersion(), SDL_GetCurrentVideoDriver(),
        SDL_GetRendererName(g_render));
    return carregar_fonte();
}

void janela_destruir(void) {
    controle_encerrar();
    SDL_DestroyTexture(g_tex_video);
    SDL_DestroyTexture(g_tex_ui);
    SDL_DestroyRenderer(g_render);
    SDL_DestroyWindow(g_janela);
    SDL_Quit();
    SDL_free(g_fonte);
}

// ---------------------------------------------------------------------------
// Vídeo: quadro YUV 4:2:0 da CPU -> textura (a GPU converte para RGB)
// ---------------------------------------------------------------------------
static bool enviar_quadro(const AVFrame *q) {
    if (q->format != AV_PIX_FMT_YUV420P && q->format != AV_PIX_FMT_YUVJ420P) {
        static bool avisou;
        if (!avisou)
            LOG("janela: formato de video nao suportado: %s", av_get_pix_fmt_name(q->format));
        avisou = true;
        return false;
    }
    bool cheia = q->color_range == AVCOL_RANGE_JPEG || q->format == AV_PIX_FMT_YUVJ420P;
    bool bt601 = q->colorspace == AVCOL_SPC_SMPTE170M || q->colorspace == AVCOL_SPC_BT470BG;
    SDL_Colorspace cores = bt601 ? (cheia ? SDL_COLORSPACE_JPEG : SDL_COLORSPACE_BT601_LIMITED)
                                 : (cheia ? SDL_COLORSPACE_BT709_FULL : SDL_COLORSPACE_BT709_LIMITED);
    if (!g_tex_video || g_vid_l != q->width || g_vid_a != q->height || g_vid_cores != cores) {
        SDL_DestroyTexture(g_tex_video);
        g_tem_imagem = false;
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetNumberProperty(p, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_IYUV);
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
        g_vid_l = q->width;
        g_vid_a = q->height;
        g_vid_cores = cores;
        LOG("janela: video %dx%d, %s, faixa %s", q->width, q->height, bt601 ? "BT.601" : "BT.709",
            cheia ? "cheia" : "limitada");
    }
    return SDL_UpdateYUVTexture(g_tex_video, NULL, q->data[0], q->linesize[0], q->data[1], q->linesize[1],
                                q->data[2], q->linesize[2]);
}

// Passa um quadro novo para a textura. Devolve quando ele chegou (0 = não havia).
static double pegar_video(void) {
    double chegou = 0;
    AVFrame *q = decod_pegar_quadro();
    if (q) {
        if (enviar_quadro(q)) {
            chegou = (double)q->pkt_dts / 1e9;
            g_tem_imagem = true;
            atomic_fetch_add(&g_exibidos, 1);
            pthread_mutex_lock(&g_trava);
            if (g_num_meta < INPUT_MAX_METADADOS) // tempos: preenchidos por quem envia
                g_meta[g_num_meta++] = (MetadadoQuadro){.chave = (uint32_t)q->pts};
            pthread_mutex_unlock(&g_trava);
        }
        decod_liberar_quadro(q);
    }
    return chegou;
}

static void anotar_atraso(double chegou) {
    double ms = (relogio_s() - chegou) * 1000;
    pthread_mutex_lock(&g_trava);
    g_atraso_soma += ms;
    g_atraso_n++;
    if (ms > g_atraso_max)
        g_atraso_max = ms;
    pthread_mutex_unlock(&g_trava);
}

// Imagem inteira na janela, sem distorcer (faixas pretas se a proporção for outra)
static void desenhar_ajustado(SDL_Texture *t, int l, int a) {
    int jl, ja;
    SDL_GetRenderOutputSize(g_render, &jl, &ja);
    float e = SDL_min((float)jl / l, (float)ja / a);
    SDL_FRect r = {(jl - l * e) / 2, (ja - a * e) / 2, l * e, a * e};
    SDL_RenderTexture(g_render, t, NULL, &r);
}

static void desenhar_tela(void) {
    void *px;
    int passo;
    if (!SDL_LockTexture(g_tex_ui, NULL, &px, &passo))
        return;
    pthread_mutex_lock(&g_trava);
    ui_definir_controle(g_no_controle);
    ui_renderizar(px, passo / 4, relogio_s());
    pthread_mutex_unlock(&g_trava);
    SDL_UnlockTexture(g_tex_ui);
    desenhar_ajustado(g_tex_ui, UI_LARGURA, UI_ALTURA);
}

// ---------------------------------------------------------------------------
// Laço da thread principal
// ---------------------------------------------------------------------------
static void tratar_tecla(const SDL_KeyboardEvent *k) {
    if (k->repeat && k->key != SDLK_UP && k->key != SDLK_DOWN)
        return;
    switch (k->key) {
        case SDLK_F11: SDL_SetWindowFullscreen(g_janela, !(SDL_GetWindowFlags(g_janela) & SDL_WINDOW_FULLSCREEN)); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: atomic_store(&g_tecla, TECLA_OK); break;
        case SDLK_ESCAPE: atomic_store(&g_tecla, TECLA_VOLTAR); break;
        case SDLK_UP:     atomic_store(&g_tecla, TECLA_CIMA); break;
        case SDLK_DOWN:   atomic_store(&g_tecla, TECLA_BAIXO); break;
        case SDLK_F5:     atomic_store(&g_tecla, TECLA_ATUALIZAR); break;
        case SDLK_DELETE: atomic_store(&g_tecla, TECLA_SAIR_CONTA); break;
        default: break;
    }
}

// Nas telas do app o controle também navega: A, B, X, Y e direcional
static void tratar_botao(SDL_GamepadButton b) {
    if (atomic_load(&g_video))
        return; // no jogo os botões são do Xbox (controle.c)
    switch (b) {
        case SDL_GAMEPAD_BUTTON_SOUTH:     atomic_store(&g_tecla, TECLA_OK); break;
        case SDL_GAMEPAD_BUTTON_EAST:      atomic_store(&g_tecla, TECLA_VOLTAR); break;
        case SDL_GAMEPAD_BUTTON_WEST:      atomic_store(&g_tecla, TECLA_ATUALIZAR); break;
        case SDL_GAMEPAD_BUTTON_NORTH:     atomic_store(&g_tecla, TECLA_SAIR_CONTA); break; // pede confirmação
        case SDL_GAMEPAD_BUTTON_DPAD_UP:   atomic_store(&g_tecla, TECLA_CIMA); break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: atomic_store(&g_tecla, TECLA_BAIXO); break;
        default: break;
    }
}

void janela_rodar(void) {
    bool escondida = false, redesenhar = true;
    double desenhou = 0;
    while (!atomic_load(&g_acabou)) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type >= SDL_EVENT_WINDOW_FIRST && ev.type <= SDL_EVENT_WINDOW_LAST)
                redesenhar = true; // mudou de tamanho, foi descoberta...
            if (ev.type == SDL_EVENT_QUIT)
                atomic_store(&g_saindo, true);
            else if (ev.type == SDL_EVENT_KEY_DOWN) {
                g_no_controle = false;
                tratar_tecla(&ev.key);
            } else if (ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                g_no_controle = true;
                tratar_botao(ev.gbutton.button);
            } else {
                controle_evento(&ev);
                if (ev.type == SDL_EVENT_GAMEPAD_ADDED)
                    g_no_controle = true;
                else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED)
                    g_no_controle = SDL_HasGamepad();
            }
        }
        // Também com a janela já fechada, para os motores pararem
        bool foco = !atomic_load(&g_saindo) && SDL_GetKeyboardFocus() == g_janela;
        controle_reservar(foco);
        controle_quadro(atomic_load(&g_video) && foco);
        if (atomic_load(&g_saindo)) { // o fluxo ainda vai encerrar a sessão no Xbox
            if (!escondida)
                SDL_HideWindow(g_janela);
            escondida = true;
            SDL_Delay(20);
            continue;
        }
        double inicio = relogio_s(), chegou = 0;
        bool video = atomic_load(&g_video);
        if (video)
            chegou = pegar_video();
        else
            g_tem_imagem = false;
        // No jogo, só redesenha quando há quadro novo. Redesenhando sempre, o quadro que
        // chegava ainda esperava a vez atrás de uma imagem repetida; assim vai direto
        // para a tela, e o controle é lido a cada 2 ms, não uma vez por atualização.
        if (video && g_tem_imagem && chegou == 0 && !redesenhar && inicio - desenhou < 0.25) {
            SDL_DelayNS(2000000);
            continue;
        }
        redesenhar = false;
        desenhou = inicio;
        SDL_SetRenderDrawColor(g_render, 0, 0, 0, 255);
        SDL_RenderClear(g_render);
        if (video && g_tem_imagem)
            desenhar_ajustado(g_tex_video, g_vid_l, g_vid_a);
        else
            desenhar_tela();
        SDL_RenderPresent(g_render);
        if (chegou > 0)
            anotar_atraso(chegou);
        // Sem vsync (janela coberta ou minimizada) o laço não pode girar solto
        double gasto = relogio_s() - inicio;
        if (gasto < 0.002)
            SDL_DelayNS((Uint64)((0.002 - gasto) * 1e9));
    }
}

// ---------------------------------------------------------------------------
// Qualquer thread
// ---------------------------------------------------------------------------
void janela_fechar(void) { atomic_store(&g_acabou, true); }
bool janela_saindo(void) { return atomic_load(&g_saindo); }
Tecla janela_tecla(void) { return (Tecla)atomic_exchange(&g_tecla, TECLA_NENHUMA); }

Tecla janela_esperar(double s) {
    double fim = relogio_s() + s;
    while (!janela_saindo()) {
        Tecla t = janela_tecla();
        if (t != TECLA_NENHUMA || relogio_s() >= fim)
            return t;
        double resta = fim - relogio_s();
        if (resta > 0)
            SDL_DelayPrecise((Uint64)((resta < 0.01 ? resta : 0.01) * 1e9));
    }
    return TECLA_NENHUMA;
}

void janela_abrir_endereco(const char *url) {
    if (strncmp(url, "https://", 8) || !SDL_OpenURL(url))
        LOG("janela: nao foi possivel abrir o navegador");
}

void janela_mostrar_video(bool sim) {
    pthread_mutex_lock(&g_trava);
    g_num_meta = 0;
    pthread_mutex_unlock(&g_trava);
    atomic_store(&g_exibidos, 0);
    atomic_store(&g_video, sim);
}

int janela_metadados(MetadadoQuadro *saida, int max) {
    pthread_mutex_lock(&g_trava);
    int n = g_num_meta < max ? g_num_meta : max;
    memcpy(saida, g_meta, sizeof *saida * (size_t)n);
    g_num_meta = 0;
    pthread_mutex_unlock(&g_trava);
    return n;
}

void janela_atraso(double *medio, double *maximo) {
    pthread_mutex_lock(&g_trava);
    *medio = g_atraso_n ? g_atraso_soma / g_atraso_n : 0;
    *maximo = g_atraso_max;
    g_atraso_soma = g_atraso_max = 0;
    g_atraso_n = 0;
    pthread_mutex_unlock(&g_trava);
}

unsigned long janela_quadros_exibidos(void) { return atomic_load(&g_exibidos); }

#define COM_TRAVA(chamada) do { \
    pthread_mutex_lock(&g_trava); chamada; pthread_mutex_unlock(&g_trava); } while (0)

void tela_conta(const char *gamertag) { COM_TRAVA(ui_definir_conta(gamertag)); }
void tela_status(const char *titulo, const char *status, const char *detalhe, const char *rodape) {
    COM_TRAVA(ui_status(titulo, status, detalhe, rodape));
}
void tela_codigo(const char *aviso, const char *endereco, const char *codigo, const char *status, const char *rodape) {
    COM_TRAVA(ui_codigo(aviso, endereco, codigo, status, rodape));
}
void tela_mensagem(UiTipo tipo, const char *titulo, const char *detalhe, const char *rodape) {
    COM_TRAVA(ui_mensagem(tipo, titulo, detalhe, rodape));
}
void tela_lista(const char *titulo, const char *subtitulo, const UiItem *itens, int total, int selecionado,
                const char *mensagem, const char *rodape) {
    COM_TRAVA(ui_lista(titulo, subtitulo, itens, total, selecionado, mensagem, rodape));
}
