// NXStream (Linux) - medição do sinal do controle, para o log
//
// O controle só manda dados quando algo muda: silêncio, sozinho, não é defeito. Pausa é
// um analógico ou gatilho em pleno movimento que some por 50 ms ou mais e volta longe.
// É uma estimativa: uma falha com só botões apertados não deixa marca.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SINAL_EIXOS 6

typedef struct {
    unsigned long mudancas, pausas;
    double pausa_max_ms, pausa_total_ms;
    double ritmo_soma_ms;            // intervalos durante o uso
    unsigned long ritmo_n;
    // interno
    uint64_t t, t_leitura;           // última mudança e última leitura (ns)
    bool seguido;                    // a última mudança veio logo depois de outra
    bool atrasou;                    // o app ficou sem ler desde a última mudança: o silêncio pode ser dele
    int valor[SINAL_EIXOS];
    uint32_t botoes;
} Sinal;

// Chamada a cada leitura do controle, mude algo ou não. Eixos de -32768 a 32767.
// Devolve a duração da pausa (ms) se esta leitura revelou uma; senão 0
double sinal_ler(Sinal *s, const int valor[SINAL_EIXOS], uint32_t botoes, uint64_t t_ns);
double sinal_ritmo_ms(const Sinal *s);
