// NXStream (Linux) - argumentos, pasta de dados, log e janela (ver janela.h)
#include "linux/janela.h"
#include "api/config.h"
#include "core/log.h"

#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

bool janela_abrir(void);
void janela_destruir(void);

static bool g_720p, g_ritmo_fixo;
static int g_trava = -1;

bool linux_forcar_720p(void) { return g_720p; }
bool linux_ritmo_fixo(void) { return g_ritmo_fixo; }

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

// Dois ao mesmo tempo trocariam o token de login um do outro
static bool unico(void) {
    g_trava = open("em-uso", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    return g_trava < 0 || flock(g_trava, LOCK_EX | LOCK_NB) == 0 || errno != EWOULDBLOCK;
}

bool linux_iniciar(int argc, char *argv[], int *saida) {
    bool cheia = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--720p")) {
            g_720p = true;
        } else if (!strcmp(argv[i], "--ritmo-fixo")) {
            g_ritmo_fixo = true;
        } else if (!strcmp(argv[i], "--tela-cheia")) {
            cheia = true;
        } else if (!strcmp(argv[i], "--versao") || !strcmp(argv[i], "--version")) {
            printf("NXStream %s\n", APP_VERSION);
            *saida = 0;
            return false;
        } else {
            printf("NXStream %s para Linux\nUso: %s [--tela-cheia] [--720p] [--ritmo-fixo]\n"
                   "  --tela-cheia  abre em tela cheia (F11 alterna)\n"
                   "  --720p        menos qualidade desta vez, para redes lentas\n"
                   "  --ritmo-fixo  controle a 60 envios por segundo, como no Switch\n"
                   "Dados e log: ~/.local/share/nxstream\n", APP_VERSION, argv[0]);
            *saida = strcmp(argv[i], "--ajuda") && strcmp(argv[i], "--help") ? 2 : 0;
            return false;
        }
    }
    *saida = 1;
    if (!entrar_na_pasta()) {
        fprintf(stderr, "NXStream: não foi possível criar a pasta de dados: %s\n", strerror(errno));
        return false;
    }
    if (!unico()) {
        fprintf(stderr, "NXStream: o app já está aberto.\n");
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "NXStream", "O NXStream já está aberto.", NULL);
        return false;
    }
    log_iniciar(NX_ARQ_LOG, isatty(STDERR_FILENO));
    LOG("main: versao %s para Linux%s%s", APP_VERSION, g_720p ? ", --720p" : "", g_ritmo_fixo ? ", --ritmo-fixo" : "");
    if (!janela_abrir()) {
        fprintf(stderr, "NXStream: a janela não abriu (detalhes em ~/.local/share/nxstream/NXStream.log)\n");
        janela_destruir();
        log_fechar();
        return false;
    }
    if (cheia)
        janela_tela_cheia(true);
    *saida = 0;
    return true;
}

void linux_encerrar(void) {
    janela_destruir();
    log_fechar();
    if (g_trava >= 0)
        close(g_trava);
}
