// Testes do alvo da fila de áudio (source/media/jitter.c), no PC
#include <assert.h>
#include <stdio.h>
#include "media/jitter.h"

// Pacotes de 20 ms (960 amostras) chegando com um atraso extra por pacote
static int rodar(Jitter *j, double *t, uint32_t *ts, int n, double (*atraso)(int)) {
    int alvo = 0;
    for (int i = 0; i < n; i++) {
        *t += 0.020;
        *ts += 960;
        alvo = jitter_pacote(j, *t + atraso(i), *ts);
    }
    return alvo;
}

static double nenhum(int i) { (void)i; return 0; }
static double leve(int i) { return (i % 5) * 0.002; }                 // até 8 ms
static double ruim(int i) { return (i % 50 == 0) ? 0.090 : 0.0; }     // 90 ms de vez em quando

int main(void) {
    Jitter j;
    jitter_zerar(&j);
    double t = 100.0;
    uint32_t ts = 0xFFFF0000u; // perto da volta do contador

    // Rede estável: fica no mínimo (40 ms, o alvo antigo)
    assert(rodar(&j, &t, &ts, 500, nenhum) == JITTER_ALVO_MIN);
    assert(jitter_oscilacao_ms(&j) <= 1);

    // Oscilação pequena: continua no mínimo (8 ms + folga < 40)
    assert(rodar(&j, &t, &ts, 500, leve) == JITTER_ALVO_MIN);

    // Atrasos de 90 ms: o alvo sobe na hora para 90 + folga
    int alvo = rodar(&j, &t, &ts, 60, ruim);
    assert(alvo >= 90 + JITTER_FOLGA_MS - 1 && alvo <= 90 + JITTER_FOLGA_MS + 1);

    // Atraso enorme: limitado ao máximo
    t += 0.020; ts += 960;
    jitter_pacote(&j, t + 0.400, ts);
    assert(jitter_alvo_ms(&j) == JITTER_ALVO_MAX);

    // Rede volta ao normal: depois de 4 s a oscilação some, e o alvo desce
    // devagar (5 ms/s) até o mínimo
    rodar(&j, &t, &ts, 250, nenhum); // 5 s
    assert(jitter_oscilacao_ms(&j) <= 1);
    int depois_5s = jitter_alvo_ms(&j);
    assert(depois_5s < JITTER_ALVO_MAX && depois_5s > JITTER_ALVO_MIN);
    assert(rodar(&j, &t, &ts, 1500, nenhum) == JITTER_ALVO_MIN); // +30 s

    // Pausa longa sem pacotes (repouso): a história antiga não conta
    rodar(&j, &t, &ts, 60, ruim);
    assert(jitter_alvo_ms(&j) > JITTER_ALVO_MIN);
    t += 30.0; ts += 30 * 48000;
    for (int i = 0; i < 600; i++) { // 12 s estáveis depois da pausa
        t += 0.020; ts += 960;
        jitter_pacote(&j, t, ts);
    }
    assert(jitter_alvo_ms(&j) == JITTER_ALVO_MIN);

    // Relógio do Xbox um pouco diferente do Switch (0,01 %): não vira oscilação
    jitter_zerar(&j);
    for (int i = 0; i < 3000; i++) { // 60 s
        t += 0.020 * 1.0001; ts += 960;
        jitter_pacote(&j, t, ts);
    }
    assert(jitter_alvo_ms(&j) == JITTER_ALVO_MIN);

    printf("test_jitter: ok\n");
    return 0;
}
