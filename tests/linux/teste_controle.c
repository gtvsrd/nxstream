// Teste do controle e da vibração no Linux, com um controle virtual da SDL
#include "core/log.h"
#include "input/vibracao.h"
#include "linux/controle.h"

#include <fcntl.h>
#include <glob.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int g_falhas;
static Uint16 g_grave, g_agudo, g_gat_esq, g_gat_dir;

static void conferir(bool ok, const char *o_que) {
    printf("%s %s\n", ok ? "ok    " : "FALHOU", o_que);
    if (!ok) g_falhas++;
}
static bool SDLCALL ao_vibrar(void *u, Uint16 g, Uint16 a) { (void)u; g_grave = g; g_agudo = a; return true; }
static bool SDLCALL ao_gatilhos(void *u, Uint16 e, Uint16 d) { (void)u; g_gat_esq = e; g_gat_dir = d; return true; }

static EstadoControle ler(bool no_jogo) {
    EstadoControle c;
    SDL_UpdateGamepads();
    controle_atualizar(no_jogo);
    controle_ler(NULL, &c);
    vibracao_atualizar(NULL, no_jogo);
    return c;
}
static bool parado(EstadoControle c) {
    static const EstadoControle zero;
    return !memcmp(&c, &zero, sizeof c);
}

// --- Reserva: um controle criado no kernel (uinput) e um segundo leitor, no papel da Steam
static void emitir(int u, int tipo, int cod, int val) {
    struct input_event e[2] = {{.type = tipo, .code = cod, .value = val}, {.type = EV_SYN, .code = SYN_REPORT}};
    if (write(u, e, sizeof e) != sizeof e)
        conferir(false, "escrita no uinput");
    SDL_Delay(30);
}
static int teclas_vistas(int fd) { // eventos de botão que chegaram ao outro programa
    struct input_event e;
    int n = 0;
    while (read(fd, &e, sizeof e) == sizeof e)
        n += e.type == EV_KEY;
    return n;
}
static void testar_reserva(void) {
    int u = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (u < 0) {
        printf("pulado reserva do controle (sem acesso a /dev/uinput)\n");
        return;
    }
    ioctl(u, UI_SET_EVBIT, EV_KEY);
    ioctl(u, UI_SET_EVBIT, EV_ABS);
    for (int b = BTN_SOUTH; b <= BTN_THUMBR; b++)
        ioctl(u, UI_SET_KEYBIT, b);
    static const int EIXOS[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y};
    for (size_t i = 0; i < sizeof EIXOS / sizeof *EIXOS; i++) {
        bool gat = EIXOS[i] == ABS_Z || EIXOS[i] == ABS_RZ, hat = EIXOS[i] >= ABS_HAT0X;
        struct uinput_abs_setup a = {.code = (__u16)EIXOS[i], .absinfo = {
            .minimum = gat ? 0 : hat ? -1 : -32768, .maximum = gat ? 1023 : hat ? 1 : 32767}};
        ioctl(u, UI_ABS_SETUP, &a);
    }
    struct uinput_setup c = {.id = {BUS_USB, 0x045e, 0x028e, 0x0110}, .name = "NXStream teste de reserva"};
    char nome[64] = "", padrao[128], no[64] = "";
    if (ioctl(u, UI_DEV_SETUP, &c) || ioctl(u, UI_DEV_CREATE) || ioctl(u, UI_GET_SYSNAME(sizeof nome), nome) < 0) {
        conferir(false, "controle no uinput");
        close(u);
        return;
    }
    snprintf(padrao, sizeof padrao, "/sys/devices/virtual/input/%s/event*", nome);
    SDL_JoystickID id = 0;
    for (int t = 0; t < 60 && !id; t++) { // o udev leva um instante para liberar o acesso
        SDL_Delay(50);
        glob_t g;
        if (!no[0] && glob(padrao, 0, NULL, &g) == 0) {
            snprintf(no, sizeof no, "/dev/input/%s", strrchr(g.gl_pathv[0], '/') + 1);
            globfree(&g);
        }
        SDL_PumpEvents();
        int n = 0;
        SDL_JoystickID *js = SDL_GetGamepads(&n);
        for (int i = 0; i < n; i++) {
            const char *cam = SDL_GetGamepadPathForID(js[i]);
            if (cam && !strcmp(cam, no))
                id = js[i];
        }
        SDL_free(js);
    }
    // O outro leitor abre depois: o app procura o arquivo da SDL entre os do processo
    bool abriu = id && controle_abrir(id);
    int outro = open(no, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    conferir(abriu && outro >= 0, "controle do kernel aberto pelo app e por outro programa");
    if (abriu && outro >= 0) {
        // Caminho completo da medição do sinal: kernel, SDL e a leitura a cada ms
        static const int CURSO[] = {4000, 8000, 12000, 16000, -20000, -24000};
        ler(true);
        for (int i = 0; i < 6; i++) {
            struct input_event e[2] = {{.type = EV_ABS, .code = ABS_X, .value = CURSO[i]}, {.type = EV_SYN}};
            conferir(write(u, e, sizeof e) == sizeof e, "analogico no uinput");
            for (Uint64 fim = SDL_GetTicks() + (i == 3 ? 150 : 10); SDL_GetTicks() < fim; SDL_Delay(1))
                ler(true);
        }
        const Sinal *s = controle_sinal();
        printf("       %lu mudancas, %lu pausas, max %.0f ms\n", s->mudancas, s->pausas, s->pausa_max_ms);
        conferir(s->pausas == 1 && s->pausa_max_ms > 145 && s->pausa_max_ms < 190, "pausa medida no app");
        emitir(u, EV_ABS, ABS_X, 0);
        ler(true);
        teclas_vistas(outro);
        emitir(u, EV_KEY, BTN_THUMBL, 1);
        conferir(ler(true).botoes == XB_LS && teclas_vistas(outro) == 1, "sem reserva os dois recebem o botao");
        controle_reservar(true);
        conferir(!controle_reservado(), "nao reserva com botao apertado");
        emitir(u, EV_KEY, BTN_THUMBL, 0);
        ler(true);
        controle_reservar(true);
        conferir(controle_reservado(), "reserva com o controle solto");
        teclas_vistas(outro);
        emitir(u, EV_KEY, BTN_THUMBL, 1);
        SDL_UpdateGamepads();
        controle_atualizar(true);
        conferir(ler(true).botoes == XB_LS && teclas_vistas(outro) == 0, "com reserva so o app recebe");
        emitir(u, EV_KEY, BTN_THUMBL, 0);
        ler(true);
        controle_reservar(false);
        emitir(u, EV_KEY, BTN_THUMBL, 1);
        conferir(!controle_reservado() && teclas_vistas(outro) == 1, "fora de foco volta para os outros");
        emitir(u, EV_KEY, BTN_THUMBL, 0);
        ler(true);
        controle_reservar(true);
        controle_encerrar();
        teclas_vistas(outro);
        emitir(u, EV_KEY, BTN_THUMBL, 1);
        conferir(teclas_vistas(outro) == 1, "ao encerrar o app a reserva acaba");
        emitir(u, EV_KEY, BTN_THUMBL, 0);
    }
    if (outro >= 0)
        close(outro);
    ioctl(u, UI_DEV_DESTROY);
    close(u);
}

// --- Medição do sinal: horas inventadas, uma leitura por ms
static double g_ms = 1000;
static void passar(Sinal *s, int ms) { // o app lê e nada mudou
    int v[SINAL_EIXOS];
    memcpy(v, s->valor, sizeof v);
    for (; ms > 0; ms--)
        sinal_ler(s, v, s->botoes, (uint64_t)(++g_ms * 1e6));
}
static double ir(Sinal *s, int x) {
    int v[SINAL_EIXOS] = {x};
    return sinal_ler(s, v, s->botoes, (uint64_t)(++g_ms * 1e6));
}
static void mover(Sinal *s, int de, int ate, int passos) { // o controle envia a cada 8 ms
    for (int i = 1; i <= passos; i++) {
        ir(s, de + (ate - de) * i / passos);
        passar(s, 7);
    }
}
static void testar_sinal(void) {
    Sinal s = {0};
    for (int i = 0; i < 20; i++) { // vai e volta depressa, parando no centro e no fim do curso
        mover(&s, 0, 32767, 5);
        passar(&s, 300);
        mover(&s, 32767, 0, 5);
        passar(&s, 700);
    }
    mover(&s, 0, 15000, 5);
    passar(&s, 900); // segurado no meio, e depois segue sem salto
    mover(&s, 15000, 32767, 6);
    int v[SINAL_EIXOS] = {32767};
    for (int i = 1; i <= 30; i++) {
        passar(&s, 120);
        sinal_ler(&s, v, i & 1, (uint64_t)(++g_ms * 1e6));
    }
    conferir(!s.pausas, "sinal bom nao acusa pausa");
    conferir(sinal_ritmo_ms(&s) > 7.9 && sinal_ritmo_ms(&s) < 8.1, "ritmo dos envios");

    memset(&s, 0, sizeof s);
    mover(&s, 0, 16000, 5);
    passar(&s, 192);
    double ms = ir(&s, -20000);
    conferir(s.pausas == 1 && ms > 199 && ms < 201, "pausa no meio do movimento");
    mover(&s, -20000, -16000, 5);
    g_ms += 200; // o app travou, não o controle
    conferir(ir(&s, 16000) == 0 && s.pausas == 1, "atraso do proprio app nao conta");
}

int main(void) {
    log_iniciar(NULL, getenv("DETALHES") != NULL);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); // o teste não tem janela
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0"); // como em janela.c
    if (!SDL_Init(SDL_INIT_GAMEPAD)) { printf("SDL: %s\n", SDL_GetError()); return 2; }
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "Controle de teste";
    d.Rumble = ao_vibrar;
    d.RumbleTriggers = ao_gatilhos;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    conferir(id && controle_abrir(id), "controle virtual aberto");
    // Recém-conectado, sem nenhum sinal ainda: o Linux informa tudo no mínimo
    SDL_Joystick *novo = SDL_OpenJoystick(id);
    for (int i = SDL_GAMEPAD_AXIS_LEFTX; i <= SDL_GAMEPAD_AXIS_RIGHTY; i++)
        SDL_SetJoystickVirtualAxis(novo, i, -32768);
    EstadoControle vazio = ler(true);
    conferir(!vazio.lx && !vazio.ly && !vazio.rx && !vazio.ry && !controle_botoes(), "controle sem sinal ainda fica parado");
    for (int i = SDL_GAMEPAD_AXIS_LEFTX; i <= SDL_GAMEPAD_AXIS_RIGHTY; i++)
        SDL_SetJoystickVirtualAxis(novo, i, 0);
    ler(true);
    SDL_CloseJoystick(novo);
    testar_sinal();
    SDL_Joystick *j = SDL_GetJoystickFromID(id);
    for (int e = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; e <= SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; e++)
        SDL_SetJoystickVirtualAxis(j, e, -32768); // gatilhos soltos

    // O A que escolheu o console continua apertado quando o jogo aparece
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, true);
    conferir(parado(ler(false)), "fora do jogo o Xbox recebe o controle parado");
    conferir(parado(ler(true)), "botao segurado ao entrar no jogo e ignorado");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, false);
    conferir(parado(ler(true)), "controle solto = tudo zero");

    static const struct { int sdl; uint16_t xb; const char *nome; } B[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, XB_A, "A"}, {SDL_GAMEPAD_BUTTON_EAST, XB_B, "B"},
        {SDL_GAMEPAD_BUTTON_WEST, XB_X, "X"}, {SDL_GAMEPAD_BUTTON_NORTH, XB_Y, "Y"},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XB_LB, "LB"}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XB_RB, "RB"},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, XB_LS, "LS"}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, XB_RS, "RS"},
        {SDL_GAMEPAD_BUTTON_START, XB_MENU, "Menu"}, {SDL_GAMEPAD_BUTTON_BACK, XB_VIEW, "View"},
        {SDL_GAMEPAD_BUTTON_GUIDE, XB_NEXUS, "Xbox"},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, XB_CIMA, "cima"}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XB_BAIXO, "baixo"},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XB_ESQUERDA, "esquerda"},
        {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XB_DIREITA, "direita"},
    };
    for (size_t i = 0; i < sizeof B / sizeof *B; i++) {
        SDL_SetJoystickVirtualButton(j, B[i].sdl, true);
        bool certo = ler(true).botoes == B[i].xb;
        SDL_SetJoystickVirtualButton(j, B[i].sdl, false);
        char t[48];
        snprintf(t, sizeof t, "botao %s", B[i].nome);
        conferir(certo && ler(true).botoes == 0, t);
    }

    // Toque mais curto que o intervalo entre dois envios
    EstadoControle c;
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_UpdateGamepads(); controle_atualizar(true);
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, false);
    SDL_UpdateGamepads(); controle_atualizar(true);
    controle_ler(NULL, &c);
    conferir(c.botoes == XB_A, "toque rapido nao se perde");
    controle_ler(NULL, &c);
    conferir(c.botoes == 0, "e vale uma vez so");

    // Direcional em cruz: trocar de lado não pode mandar os dois lados juntos
    #define CRUZ(b, v) (SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_DPAD_##b, v), SDL_UpdateJoysticks(), \
                        controle_atualizar(true))
    CRUZ(LEFT, true);
    controle_ler(NULL, &c);
    controle_atualizar(true); // continua segurado até trocar, como na leitura a cada 1 ms
    CRUZ(LEFT, false);
    CRUZ(DOWN, true);
    controle_ler(NULL, &c);
    conferir(c.botoes == XB_BAIXO, "cruz: esquerda para baixo manda so baixo");
    controle_atualizar(true);
    CRUZ(DOWN, false);
    controle_ler(NULL, &c);
    conferir(c.botoes == 0, "cruz: solta na hora");
    CRUZ(LEFT, true); CRUZ(LEFT, false); CRUZ(RIGHT, true); CRUZ(RIGHT, false); // tudo entre dois envios
    controle_ler(NULL, &c);
    conferir(c.botoes == XB_DIREITA, "cruz: dois toques entre envios, vale o ultimo");
    CRUZ(UP, true); CRUZ(RIGHT, true);
    controle_ler(NULL, &c);
    conferir(c.botoes == (XB_CIMA | XB_DIREITA), "cruz: diagonal de verdade continua");
    CRUZ(UP, false); CRUZ(RIGHT, false);
    controle_ler(NULL, &c);

    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 32767);
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTY, -32768); // para cima, na SDL
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHTY, 32767); // para baixo
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
    c = ler(true);
    conferir(c.lx == 32767 && c.ly == 32767 && c.rx == 0 && c.ry == -32767, "analogicos (y para cima e positivo)");
    conferir(c.lt == 0 && c.rt == 65535, "gatilhos analogicos");
    conferir(parado(ler(false)), "janela sem foco solta tudo");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 0);
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTY, 0);
    ler(true);

    // View + Menu
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, true);
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, true);
    conferir(ler(true).botoes == 0, "View + Menu nao chegam ao jogo");
    conferir(controle_botoes() == (HidNpadButton_Plus | HidNpadButton_Minus | HidNpadButton_ZR),
             "e abrem o menu do app, mesmo com o RT apertado");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -4000); // 14336 de 32767: abaixo da metade
    ler(true);
    conferir(controle_botoes() & HidNpadButton_ZR, "RT solto pela metade ainda vale nos menus");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    ler(true);
    conferir(controle_botoes() == (HidNpadButton_Plus | HidNpadButton_Minus), "RT solto");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_BACK, false);
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_START, false);
    ler(true);

    // Botão usado no menu do app: não vale no jogo nem ao ser solto
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, true);
    SDL_Delay(120); // menu aberto: ninguém lê o controle para o jogo
    conferir(parado(ler(true)), "botao do menu nao passa para o jogo");
    SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, false);
    conferir(ler(true).botoes == 0 && ler(true).botoes == 0, "nem quando e solto");

    // Configurações
    controle_definir(false, 20);
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 4000);
    conferir(ler(true).lx == 0, "zona morta de 20%");
    controle_definir(false, 0);
    conferir(ler(true).lx == 4000, "sem zona morta");
    SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFTX, 0);
    ler(true);

    // Vibração: 100%, 50%, 20%, 0% por 200 ms
    Vibracao v = {.motor_esq = 100, .motor_dir = 50, .gatilho_esq = 20, .duracao_ms = 200};
    vibracao_receber(&v);
    ler(true);
    conferir(g_grave == 65535 && g_agudo == 32767 && g_gat_esq == 13107 && g_gat_dir == 0, "quatro motores");
    SDL_Delay(250);
    ler(true);
    conferir(!g_grave && !g_agudo && !g_gat_esq, "motores param no fim da duracao");
    v.duracao_ms = 0;
    vibracao_receber(&v);
    ler(true);
    bool ligou = g_grave > 0;
    ler(false);
    conferir(ligou && !g_grave, "motores param sem foco");
    ler(true);
    ligou = g_grave > 0;
    vibracao_parar();
    ler(true);
    conferir(ligou && !g_grave, "motores param no fim da conexao");

    SDL_Event ev = {.gdevice = {.type = SDL_EVENT_GAMEPAD_REMOVED, .which = id}};
    SDL_DetachVirtualJoystick(id);
    controle_evento(&ev);
    ler(true);
    conferir(true, "controle removido no meio do jogo");
    controle_encerrar();
    testar_reserva();
    SDL_Quit();
    printf(g_falhas ? "teste_controle: %d FALHA(S)\n" : "teste_controle: ok\n", g_falhas);
    return g_falhas != 0;
}
