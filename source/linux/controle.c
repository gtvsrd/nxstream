// NXStream (Linux) - controle e vibração com SDL3 (ver controle.h)
#include "linux/controle.h"
#include "core/log.h"
#include "input/vibracao.h"

#include <dirent.h>
#include <errno.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <switch.h>

#define SAIDA_S          1.5   // View + Menu por este tempo = desconectar
#define VIB_DURACAO_MS   500   // se o app travar, o motor para sozinho
#define VIB_RENOVAR_S    0.2

static SDL_Gamepad *g_pad;
static bool g_vib_gatilhos;
static int g_fd = -1;              // o /dev/input/eventN aberto pela SDL (dela: não fechar)
static bool g_reservado;

static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static EstadoControle g_estado;
static uint16_t g_apertados;       // desde a última leitura: um toque rápido não se perde
static bool g_mudou;
static atomic_bool g_saida;

static bool g_estava_no_jogo, g_esperar_soltar;
static double g_combo_desde = -1;

static double agora_s(void) { return armGetSystemTick() / 1e9; }

// ---------------------------------------------------------------------------
// Conexão do controle: usa um por vez, o primeiro que aparecer
// ---------------------------------------------------------------------------
// A reserva (EVIOCGRAB) vale para o arquivo aberto que a pediu; tem que ser o da
// própria SDL, que não o informa: procura entre os abertos pelo processo.
static int achar_fd(const char *caminho) {
    DIR *d = caminho && !strncmp(caminho, "/dev/input/event", 16) ? opendir("/proc/self/fd") : NULL;
    int fd = -1;
    for (struct dirent *e; d && fd < 0 && (e = readdir(d));) {
        char nome[64], alvo[128];
        snprintf(nome, sizeof nome, "/proc/self/fd/%.20s", e->d_name);
        ssize_t n = readlink(nome, alvo, sizeof alvo - 1);
        if (n > 0) {
            alvo[n] = 0;
            if (!strcmp(alvo, caminho))
                fd = atoi(e->d_name);
        }
    }
    if (d)
        closedir(d);
    return fd;
}

static void fechar(void) {
    if (g_reservado && g_fd >= 0)
        ioctl(g_fd, EVIOCGRAB, 0);
    g_reservado = false;
    g_fd = -1;
    if (g_pad)
        SDL_CloseGamepad(g_pad);
    g_pad = NULL;
}

bool controle_abrir(SDL_JoystickID id) {
    SDL_Gamepad *p = SDL_OpenGamepad(id);
    if (!p) {
        LOG("controle: nao abriu: %s", SDL_GetError());
        return false;
    }
    fechar();
    g_pad = p;
    g_fd = achar_fd(SDL_GetGamepadPath(p));
    SDL_PropertiesID props = SDL_GetGamepadProperties(p);
    g_vib_gatilhos = SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false);
    LOG("controle: %s (vibracao %s, gatilhos %s%s)", SDL_GetGamepadName(p),
        SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false) ? "sim" : "nao",
        g_vib_gatilhos ? "sim" : "nao", g_fd < 0 ? ", nao da para reservar" : "");
    return true;
}

void controle_evento(const SDL_Event *ev) {
    if (ev->type == SDL_EVENT_GAMEPAD_ADDED && !g_pad) {
        controle_abrir(ev->gdevice.which);
    } else if (ev->type == SDL_EVENT_GAMEPAD_REMOVED && g_pad && SDL_GetGamepadID(g_pad) == ev->gdevice.which) {
        LOG("controle: desconectado");
        fechar();
        int n = 0;
        SDL_JoystickID *outros = SDL_GetGamepads(&n);
        for (int i = 0; i < n && !g_pad; i++)
            if (outros[i] != ev->gdevice.which)
                controle_abrir(outros[i]);
        SDL_free(outros);
    }
}

// ---------------------------------------------------------------------------
// Leitura: por posição, como no controle do Xbox
// ---------------------------------------------------------------------------
static int16_t eixo(int v) { // a SDL vai de -32768 a 32767; o pacote, de -32767 a 32767
    return (int16_t)(v < -32767 ? -32767 : v > 32767 ? 32767 : v);
}

static void ler_sdl(EstadoControle *s) {
    static const struct { SDL_GamepadButton sdl; uint16_t xbox; } MAPA[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, XB_A}, {SDL_GAMEPAD_BUTTON_EAST, XB_B},
        {SDL_GAMEPAD_BUTTON_WEST, XB_X}, {SDL_GAMEPAD_BUTTON_NORTH, XB_Y},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XB_LB}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XB_RB},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, XB_LS}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, XB_RS},
        {SDL_GAMEPAD_BUTTON_START, XB_MENU}, {SDL_GAMEPAD_BUTTON_BACK, XB_VIEW},
        {SDL_GAMEPAD_BUTTON_GUIDE, XB_NEXUS},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, XB_CIMA}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XB_BAIXO},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XB_ESQUERDA}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XB_DIREITA},
    };
    memset(s, 0, sizeof *s);
    if (!g_pad)
        return;
    for (size_t i = 0; i < sizeof MAPA / sizeof *MAPA; i++)
        if (SDL_GetGamepadButton(g_pad, MAPA[i].sdl))
            s->botoes |= MAPA[i].xbox;
    s->lx = eixo(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX));
    s->rx = eixo(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTX));
    // Na SDL, y positivo é para baixo; no pacote do Xbox, para cima
    s->ly = eixo(-SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTY));
    s->ry = eixo(-SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTY));
    int lt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    int rt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    s->lt = (uint16_t)(lt <= 0 ? 0 : lt * 65535 / 32767);
    s->rt = (uint16_t)(rt <= 0 ? 0 : rt * 65535 / 32767);
}

static bool em_repouso(const EstadoControle *s) {
    const int f = 8000;
    return !s->botoes && abs(s->lx) < f && abs(s->ly) < f && abs(s->rx) < f && abs(s->ry) < f && s->lt < f && s->rt < f;
}

void controle_reservar(bool sim) {
    if (g_fd < 0 || sim == g_reservado)
        return;
    if (sim) { // com algo apertado, os outros programas nunca veriam o botão ser solto
        EstadoControle s;
        ler_sdl(&s);
        if (!em_repouso(&s))
            return;
    }
    if (ioctl(g_fd, EVIOCGRAB, sim ? 1 : 0) != 0) {
        LOG("controle: nao deu para reservar (%s); outros programas tambem recebem os botoes", strerror(errno));
        g_fd = -1; // não insiste a cada quadro
        g_reservado = false;
        return;
    }
    g_reservado = sim;
    static bool avisou;
    if (!avisou)
        LOG("controle: reservado para o app enquanto a janela estiver em foco");
    avisou = true;
}

bool controle_reservado(void) { return g_reservado; }

static void atualizar_vibracao(bool permitido);

void controle_quadro(bool no_jogo) {
    EstadoControle s;
    ler_sdl(&s);
    if (no_jogo && !g_estava_no_jogo)
        g_esperar_soltar = true; // o A que escolheu o console não pode valer no jogo
    g_estava_no_jogo = no_jogo;
    if (!s.botoes)
        g_esperar_soltar = false;

    const uint16_t combo = XB_VIEW | XB_MENU;
    if (no_jogo && !g_esperar_soltar && (s.botoes & combo) == combo) {
        s.botoes &= (uint16_t)~combo; // o gesto é do app: não chega ao jogo
        if (g_combo_desde < 0)
            g_combo_desde = agora_s();
        if (agora_s() - g_combo_desde >= SAIDA_S) {
            atomic_store(&g_saida, true);
            g_esperar_soltar = true;
        }
    } else {
        g_combo_desde = -1;
    }
    if (!no_jogo || g_esperar_soltar)
        memset(&s, 0, sizeof s);

    pthread_mutex_lock(&g_trava);
    g_mudou |= memcmp(&s, &g_estado, sizeof s) != 0;
    g_estado = s;
    g_apertados = no_jogo ? g_apertados | s.botoes : 0;
    pthread_mutex_unlock(&g_trava);
    atualizar_vibracao(no_jogo);
}

void controle_ler(EstadoControle *saida) {
    pthread_mutex_lock(&g_trava);
    *saida = g_estado;
    saida->botoes |= g_apertados;
    g_apertados = 0;
    g_mudou = false;
    pthread_mutex_unlock(&g_trava);
}

bool controle_mudou(void) {
    pthread_mutex_lock(&g_trava);
    bool m = g_mudou;
    pthread_mutex_unlock(&g_trava);
    return m;
}

bool controle_pediu_saida(void) { return atomic_exchange(&g_saida, false); }

void controle_encerrar(void) {
    if (!g_pad)
        return;
    SDL_RumbleGamepad(g_pad, 0, 0, 0);
    if (g_vib_gatilhos)
        SDL_RumbleGamepadTriggers(g_pad, 0, 0, 0);
    fechar();
}

// ---------------------------------------------------------------------------
// Vibração: os relatórios chegam na thread de rede; os motores são acionados na
// principal. O controle de Xbox tem os mesmos quatro motores do relatório.
// ---------------------------------------------------------------------------
static pthread_mutex_t g_vib_trava = PTHREAD_MUTEX_INITIALIZER;
static Vibracao g_vib;
static bool g_vib_tem;
static double g_vib_chegou;
static unsigned long g_vib_recebidos;
static float g_vib_escala = 1.0f;
static uint16_t g_vib_enviado[4];  // grave, agudo, gatilho esquerdo, gatilho direito
static double g_vib_t_envio;

static void atualizar_vibracao(bool permitido) {
    uint16_t m[4] = {0};
    pthread_mutex_lock(&g_vib_trava);
    VibracaoNivel nv; // aqui só para saber se o motor está ligado neste instante
    if (permitido && g_vib_tem && vibracao_nivel(&g_vib, agora_s() - g_vib_chegou, g_vib_escala, &nv)) {
        const uint8_t pct[4] = {g_vib.motor_esq, g_vib.motor_dir, g_vib.gatilho_esq, g_vib.gatilho_dir};
        for (int i = 0; i < 4; i++)
            m[i] = (uint16_t)(pct[i] * 65535 / 100 * g_vib_escala);
        if (!g_vib_gatilhos) { // sem motor nos gatilhos: reforça o agudo, como no Switch
            int soma = m[1] + (m[2] > m[3] ? m[2] : m[3]);
            m[1] = (uint16_t)(soma > 65535 ? 65535 : soma);
            m[2] = m[3] = 0;
        }
    }
    pthread_mutex_unlock(&g_vib_trava);

    if (!g_pad) {
        memset(g_vib_enviado, 0, sizeof g_vib_enviado);
        return;
    }
    bool ligado = m[0] || m[1] || m[2] || m[3];
    bool mudou = memcmp(m, g_vib_enviado, sizeof m) != 0;
    if (!mudou && !(ligado && agora_s() - g_vib_t_envio >= VIB_RENOVAR_S))
        return;
    SDL_RumbleGamepad(g_pad, m[0], m[1], ligado ? VIB_DURACAO_MS : 0);
    if (g_vib_gatilhos)
        SDL_RumbleGamepadTriggers(g_pad, m[2], m[3], ligado ? VIB_DURACAO_MS : 0);
    memcpy(g_vib_enviado, m, sizeof m);
    g_vib_t_envio = agora_s();
}

void vibracao_receber(const Vibracao *v) {
    pthread_mutex_lock(&g_vib_trava);
    g_vib = *v;
    g_vib_chegou = agora_s();
    g_vib_tem = true;
    unsigned long n = ++g_vib_recebidos;
    pthread_mutex_unlock(&g_vib_trava);
    if (n <= 8)
        LOG("vibracao: #%lu motores %u/%u gatilhos %u/%u, %u ms, atraso %u ms, repete %u", n, v->motor_esq,
            v->motor_dir, v->gatilho_esq, v->gatilho_dir, v->duracao_ms, v->atraso_ms, v->repeticoes);
}

void vibracao_definir_escala(float escala) {
    pthread_mutex_lock(&g_vib_trava);
    g_vib_escala = escala < 0 ? 0 : escala > 1 ? 1 : escala;
    pthread_mutex_unlock(&g_vib_trava);
}

void vibracao_parar(void) { // o próximo controle_quadro() desliga os motores
    pthread_mutex_lock(&g_vib_trava);
    g_vib_tem = false;
    pthread_mutex_unlock(&g_vib_trava);
}

unsigned long vibracao_recebidos(void) {
    pthread_mutex_lock(&g_vib_trava);
    unsigned long n = g_vib_recebidos;
    pthread_mutex_unlock(&g_vib_trava);
    return n;
}

void vibracao_zerar_contagem(void) {
    pthread_mutex_lock(&g_vib_trava);
    g_vib_recebidos = 0;
    pthread_mutex_unlock(&g_vib_trava);
}
