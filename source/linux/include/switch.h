// NXStream - no Linux, o mínimo da libnx que os módulos compartilhados usam
//
// conexao.c e decodificador.c incluem <switch.h> só pelo relógio e pelo gerador
// aleatório. Esta pasta entra nos includes apenas do Makefile.linux.
#pragma once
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
