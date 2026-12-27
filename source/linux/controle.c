// NXStream (Linux) - controle e vibração com SDL3 (ver controle.h)
#include "linux/controle.h"
#include "core/ajustes.h"
#include "core/log.h"
#include "input/vibracao.h"

#include <dirent.h>
#include <errno.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <switch.h>

#define VIB_DURACAO_MS   500   // se o app travar, o motor para sozinho
#define VIB_RENOVAR_S    0.2

static SDL_Gamepad *g_pad;
static bool g_vib_gatilhos;
static int g_fd = -1;              // o /dev/input/eventN aberto pela SDL (dela: não fechar)
static bool g_reservado;

static EstadoControle g_estado;
static uint16_t g_apertados;       // desde a última leitura: um toque rápido não se perde
static bool g_foco;
static double g_leitura = -1;      // último controle_ler()
static bool g_esperar_soltar;

static bool g_por_nome;
static int g_zona_pct;

void controle_definir(bool botoes_por_nome, int zona_morta_pct) {
    g_por_nome = botoes_por_nome;
    g_zona_pct = zona_morta_pct;
}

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

// ---------------------------------------------------------------------------
// Sinal do controle, no log: cada pausa (até 40 por controle) e um resumo
// ---------------------------------------------------------------------------
static Sinal g_sinal;
static unsigned long g_sinal_pausas, g_sinal_mudancas; // no último resumo
static double g_sinal_t;
static int g_alcance[4][2];        // menor e maior valor de cada analógico desde a conexão
// Vezes que cada botão foi apertado e quantas foram para o Xbox: se diferem fora dos
// menus, ele se perdeu aqui. Mais os pacotes, para saber o ritmo dos envios.
static unsigned g_recebidos[16], g_enviados[16];
static uint16_t g_ultimo_enviado;
static unsigned g_pacotes, g_pacotes_max, g_pacotes_s;
static double g_pacotes_t;

static void contar(unsigned *contas, uint16_t novos) {
    for (int i = 0; i < 16; i++)
        contas[i] += novos >> i & 1;
}

// Um controle que acabou de conectar só diz onde estão os analógicos quando algo
// nele muda. Até lá o Linux informa zero, que nos de Xbox é todo para cima e para a
// esquerda (os dois no canto ao mesmo tempo: não acontece com o controle na mão).
static bool sem_leitura(void) {
    for (int i = SDL_GAMEPAD_AXIS_LEFTX; i <= SDL_GAMEPAD_AXIS_RIGHTY; i++)
        if (SDL_GetGamepadAxis(g_pad, (SDL_GamepadAxis)i) > -32767)
            return false;
    return true;
}

const Sinal *controle_sinal(void) { return &g_sinal; }

static void sinal_resumo(void) {
    LOG("controle: sinal: %lu mudancas, ritmo %.1f ms, %lu pausas (max %.0f ms, soma %.1f s)", g_sinal.mudancas,
        sinal_ritmo_ms(&g_sinal), g_sinal.pausas, g_sinal.pausa_max_ms, g_sinal.pausa_total_ms / 1000);
    LOG("controle: alcance: esquerdo x %d a %d, y %d a %d; direito x %d a %d, y %d a %d", g_alcance[0][0], g_alcance[0][1], g_alcance[1][0], g_alcance[1][1],
        g_alcance[2][0], g_alcance[2][1], g_alcance[3][0], g_alcance[3][1]);
    static const char *const NOMES[16] = {"", "Xbox", "Menu", "View", "A", "B", "X", "Y", "cima", "baixo", "esquerda",
                                          "direita", "LB", "RB", "LS", "RS"};
    char lista[320] = "";
    for (int i = 1, n = 0; i < 16; i++)
        if (g_recebidos[i] || g_enviados[i])
            n += snprintf(lista + n, sizeof lista - (size_t)n, " %s %u/%u", NOMES[i], g_recebidos[i], g_enviados[i]);
    LOG("controle: apertos (no controle/enviados ao Xbox):%s; %u pacotes, ate %u por segundo", lista[0] ? lista : " nenhum",
        g_pacotes, g_pacotes_max);
    g_sinal_pausas = g_sinal.pausas;
    g_sinal_mudancas = g_sinal.mudancas;
    g_sinal_t = agora_s();
}

static void sinal_medir(void) {
    if (!g_pad || sem_leitura())
        return;
    int eixos[SINAL_EIXOS];
    uint32_t botoes = 0;
    for (int i = 0; i < SINAL_EIXOS; i++)
        eixos[i] = SDL_GetGamepadAxis(g_pad, (SDL_GamepadAxis)i);
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && i < 32; i++)
        botoes |= (uint32_t)SDL_GetGamepadButton(g_pad, (SDL_GamepadButton)i) << i;
    for (int i = 0; i < 4; i++) {
        g_alcance[i][0] = SDL_min(g_alcance[i][0], eixos[i]);
        g_alcance[i][1] = SDL_max(g_alcance[i][1], eixos[i]);
    }
    double ms = sinal_ler(&g_sinal, eixos, botoes, SDL_GetTicksNS());
    if (ms > 0 && g_sinal.pausas <= 40)
        LOG("controle: sinal parado por %.0f ms no meio de um movimento", ms);
    double dt = agora_s() - g_sinal_t; // resumo: 10 s depois de uma pausa, ou a cada 60 s de uso
    if ((dt >= 10 && g_sinal.pausas != g_sinal_pausas) || (dt >= 60 && g_sinal.mudancas != g_sinal_mudancas))
        sinal_resumo();
}

static void fechar(void) {
    if (g_pad && g_sinal.mudancas)
        sinal_resumo();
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
    memset(&g_sinal, 0, sizeof g_sinal);
    memset(g_alcance, 0, sizeof g_alcance);
    memset(g_recebidos, 0, sizeof g_recebidos);
    memset(g_enviados, 0, sizeof g_enviados);
    g_pacotes = g_pacotes_max = g_pacotes_s = 0;
    g_sinal_pausas = g_sinal_mudancas = 0;
    g_sinal_t = agora_s();
    const int barramento = SDL_GetJoystickGUID(SDL_GetGamepadJoystick(p)).data[0]; // BUS_* do kernel
    SDL_PropertiesID props = SDL_GetGamepadProperties(p);
    g_vib_gatilhos = SDL_GetBooleanProperty(props, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false);
    LOG("controle: %s, %s (vibracao %s, gatilhos %s%s)", SDL_GetGamepadName(p),
        barramento == BUS_BLUETOOTH ? "Bluetooth" : barramento == BUS_USB ? "USB" : "outra conexao",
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
    if (g_por_nome) { // controles da Nintendo: o A deles, à direita, vira o A do Xbox
        s->botoes &= (uint16_t)~(XB_A | XB_B | XB_X | XB_Y);
        for (int i = 0; i < 4; i++) {
            if (!SDL_GetGamepadButton(g_pad, MAPA[i].sdl))
                continue;
            switch (SDL_GetGamepadButtonLabel(g_pad, MAPA[i].sdl)) {
                case SDL_GAMEPAD_BUTTON_LABEL_A: s->botoes |= XB_A; break;
                case SDL_GAMEPAD_BUTTON_LABEL_B: s->botoes |= XB_B; break;
                case SDL_GAMEPAD_BUTTON_LABEL_X: s->botoes |= XB_X; break;
                case SDL_GAMEPAD_BUTTON_LABEL_Y: s->botoes |= XB_Y; break;
                default:                         s->botoes |= MAPA[i].xbox; break; // PlayStation: posição
            }
        }
    }
    if (sem_leitura())
        return;
    s->lx = eixo(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX));
    s->rx = eixo(SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTX));
    // Na SDL, y positivo é para baixo; no pacote do Xbox, para cima
    s->ly = eixo(-SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTY));
    s->ry = eixo(-SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHTY));
    int lt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    int rt = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    s->lt = (uint16_t)(lt <= 0 ? 0 : lt * 65535 / 32767);
    s->rt = (uint16_t)(rt <= 0 ? 0 : rt * 65535 / 32767);
    ajustes_aplicar_zona(&s->lx, &s->ly, g_zona_pct);
    ajustes_aplicar_zona(&s->rx, &s->ry, g_zona_pct);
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

void controle_atualizar(bool foco) {
    EstadoControle s;
    sinal_medir();
    ler_sdl(&s);
    if (!foco)
        memset(&s, 0, sizeof s);
    else if (!g_foco && s.botoes)
        g_esperar_soltar = true; // apertado antes de a janela ganhar o foco
    g_foco = foco;
    // Só o que foi apertado agora: um botão já enviado e solto não pode ir de novo.
    // No direcional vale o último lado; somar dois toques daria uma diagonal falsa.
    const uint16_t cruz = XB_CIMA | XB_BAIXO | XB_ESQUERDA | XB_DIREITA;
    const uint16_t novos = s.botoes & (uint16_t)~g_estado.botoes;
    if (s.botoes & cruz)
        g_apertados &= (uint16_t)~cruz;
    g_apertados |= novos;
    contar(g_recebidos, novos);
    g_estado = s;
}

u64 controle_botoes(void) {
    static const struct { uint16_t xbox; u64 tela; } MAPA[] = {
        {XB_A, HidNpadButton_A}, {XB_B, HidNpadButton_B}, {XB_X, HidNpadButton_X}, {XB_Y, HidNpadButton_Y},
        {XB_LB, HidNpadButton_L}, {XB_RB, HidNpadButton_R}, {XB_MENU, HidNpadButton_Plus}, {XB_VIEW, HidNpadButton_Minus},
        {XB_CIMA, HidNpadButton_AnyUp}, {XB_BAIXO, HidNpadButton_AnyDown},
        {XB_ESQUERDA, HidNpadButton_AnyLeft}, {XB_DIREITA, HidNpadButton_AnyRight},
    };
    u64 b = 0;
    for (size_t i = 0; i < sizeof MAPA / sizeof *MAPA; i++)
        if (g_estado.botoes & MAPA[i].xbox)
            b |= MAPA[i].tela;
    const int meio = 16384;
    if (g_estado.ly > meio) b |= HidNpadButton_AnyUp;
    if (g_estado.ly < -meio) b |= HidNpadButton_AnyDown;
    if (g_estado.lx < -meio) b |= HidNpadButton_AnyLeft;
    if (g_estado.lx > meio) b |= HidNpadButton_AnyRight;
    // Gatilhos: apertado na metade, solto só abaixo de um quarto (não treme no limite)
    static bool lt, rt;
    lt = g_estado.lt > (lt ? 16384 : 32768);
    rt = g_estado.rt > (rt ? 16384 : 32768);
    if (lt) b |= HidNpadButton_ZL;
    if (rt) b |= HidNpadButton_ZR;
    return b;
}

// Só é chamada com o jogo valendo (sem menu). Se ficou um tempo sem ser, o botão que
// ainda está apertado foi para uma tela ou para o menu: não vale no jogo até soltar.
void controle_ler(PadState *pad, EstadoControle *saida) {
    (void)pad;
    if (g_leitura < 0 || agora_s() - g_leitura > 0.1) {
        g_esperar_soltar = g_estado.botoes != 0;
        g_apertados = 0;
    }
    g_leitura = agora_s();
    *saida = g_estado;
    saida->botoes |= g_apertados;
    g_apertados = 0;
    const uint16_t combo = XB_VIEW | XB_MENU;
    if ((saida->botoes & combo) == combo)
        saida->botoes &= (uint16_t)~combo; // os dois juntos abrem o menu do app: não chegam ao jogo
    if (!g_foco || g_esperar_soltar)
        memset(saida, 0, sizeof *saida);
    contar(g_enviados, saida->botoes & (uint16_t)~g_ultimo_enviado);
    g_ultimo_enviado = saida->botoes;
    g_pacotes++;
    if (g_leitura - g_pacotes_t >= 1) {
        g_pacotes_t = g_leitura;
        g_pacotes_s = 0;
    }
    if (++g_pacotes_s > g_pacotes_max)
        g_pacotes_max = g_pacotes_s;
    if (!g_estado.botoes) // só depois de zerar: g_apertados pode trazer um botão apertado e solto na espera
        g_esperar_soltar = false;
}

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

void vibracao_atualizar(PadState *pad, bool permitido) {
    (void)pad;
    permitido = permitido && g_foco;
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

void vibracao_parar(void) {
    pthread_mutex_lock(&g_vib_trava);
    g_vib_tem = false;
    pthread_mutex_unlock(&g_vib_trava);
    vibracao_atualizar(NULL, false); // já para os motores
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
