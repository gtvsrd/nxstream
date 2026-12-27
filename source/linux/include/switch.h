// NXStream - no Linux, o mínimo da libnx que os módulos compartilhados usam
//
// Relógio, gerador aleatório e o que source/main.c usa do sistema e do controle
// (o resto está em janela.c e controle.c). Esta pasta entra nos includes apenas
// do Makefile.linux.
#pragma once
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/random.h>
#include <time.h>

typedef uint8_t  u8;
typedef uint32_t u32;
typedef uint64_t u64;

// Aqui 1 "tick" = 1 ns do relógio monotônico
static inline u64 armGetSystemTick(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (u64)t.tv_sec * 1000000000ULL + (u64)t.tv_nsec;
}
static inline u64 armTicksToNs(u64 ticks) { return ticks; }

static inline void randomGet(void *dados, size_t tamanho) {
    uint8_t *p = dados;
    while (tamanho > 0) {
        size_t parte = tamanho > 256 ? 256 : tamanho; // até 256 bytes nunca vêm pela metade
        if (getrandom(p, parte, 0) != (ssize_t)parte) {
            perror("getrandom");
            abort(); // melhor parar do que seguir com identificadores previsíveis
        }
        p += parte;
        tamanho -= parte;
    }
}

static inline void svcSleepThread(int64_t ns) {
    struct timespec t = {ns / 1000000000, ns % 1000000000};
    nanosleep(&t, NULL);
}

// As pilhas pequenas do Switch não bastam para a glibc com curl e OpenSSL
#define NX_PILHA_MINIMA (1024 * 1024)
#define pthread_attr_setstacksize(a, n) \
    pthread_attr_setstacksize(a, (size_t)(n) < NX_PILHA_MINIMA ? (size_t)NX_PILHA_MINIMA : (size_t)(n))

// Botões das telas. O A é o de baixo e o B o da direita, como no controle do Xbox;
// o teclado também vira estes botões (janela.c). O jogo não usa isto: controle_ler()
// lê o controle direto da SDL.
enum {
    HidNpadButton_A = 1 << 0, HidNpadButton_B = 1 << 1, HidNpadButton_X = 1 << 2, HidNpadButton_Y = 1 << 3,
    HidNpadButton_L = 1 << 4, HidNpadButton_R = 1 << 5, HidNpadButton_ZR = 1 << 6,
    HidNpadButton_Plus = 1 << 7, HidNpadButton_Minus = 1 << 8, // Menu e View
    HidNpadButton_AnyUp = 1 << 9, HidNpadButton_AnyDown = 1 << 10,
    HidNpadButton_AnyLeft = 1 << 11, HidNpadButton_AnyRight = 1 << 12,
    HidNpadButton_ZL = 1 << 13,
};
typedef struct { u64 segurados, apertados; } PadState;
void padUpdate(PadState *pad);
static inline u64 padGetButtons(const PadState *pad) { return pad->segurados; }
static inline u64 padGetButtonsDown(const PadState *pad) { return pad->apertados; }

// Console de texto da libnx: aqui a interface gráfica sempre existe
#define consoleInit(c)   ((void)(c))
#define consoleExit(c)   ((void)(c))
#define consoleUpdate(c) ((void)(c))
#define consoleClear()   ((void)0)
