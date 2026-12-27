// NXStream (Linux) - medição do sinal do controle (ver sinal.h)
#include "linux/sinal.h"

#include <stdlib.h>
#include <string.h>

#define SEGUIDO_MS     40.0
#define ATRASO_MS      35.0  // entre duas leituras; o normal é 1 ms no jogo e 16 ms nas telas
#define PAUSA_MIN_MS   50.0
#define PAUSA_MAX_MS 5000.0  // mais que isso: analógico parado de propósito
#define SALTO         12000  // ~37% do curso: mais do que o dedo faz entre dois envios

double sinal_ler(Sinal *s, const int valor[SINAL_EIXOS], uint32_t botoes, uint64_t t) {
    if (s->t_leitura && (double)(t - s->t_leitura) / 1e6 > ATRASO_MS)
        s->atrasou = true;
    s->t_leitura = t;
    if (botoes == s->botoes && !memcmp(valor, s->valor, sizeof s->valor))
        return 0;

    double ms = s->mudancas ? (double)(t - s->t) / 1e6 : 1e9;
    double pausa = 0;
    if (s->seguido && !s->atrasou && ms >= PAUSA_MIN_MS && ms <= PAUSA_MAX_MS)
        for (int i = 0; i < SINAL_EIXOS; i++) {
            int antes = abs(s->valor[i]); // no centro ou no fim do curso pode estar mesmo parado
            if (antes >= 3000 && antes <= 31000 && abs(valor[i] - s->valor[i]) >= SALTO)
                pausa = ms;
        }
    if (pausa > 0) {
        s->pausas++;
        s->pausa_total_ms += pausa;
        if (pausa > s->pausa_max_ms)
            s->pausa_max_ms = pausa;
    }
    s->seguido = ms < SEGUIDO_MS;
    if (s->seguido) {
        s->ritmo_soma_ms += ms;
        s->ritmo_n++;
    }
    s->atrasou = false;
    s->t = t;
    s->mudancas++;
    s->botoes = botoes;
    memcpy(s->valor, valor, sizeof s->valor);
    return pausa;
}

double sinal_ritmo_ms(const Sinal *s) { return s->ritmo_n ? s->ritmo_soma_ms / (double)s->ritmo_n : 0; }
