// NXStream - alvo da fila de áudio pela oscilação da rede (v0.17.0)
//
// No log de 09/12 (Balatro na nuvem, à noite) a fila de áudio, com alvo fixo de
// 40 ms, esvaziava a cada atraso da rede (209 faltas) e, quando os pacotes
// atrasados chegavam todos juntos, passava do limite e era cortada (91 s de som
// jogados fora em 44 min). Com a rede de casa e de manhã, 40 ms bastavam.
//
// Este módulo mede o quanto a chegada dos pacotes oscila e devolve um alvo para
// a fila: para cada pacote, "trânsito" = hora da chegada - hora no relógio do
// Xbox (timestamp RTP, 48 kHz). A diferença entre o maior e o menor trânsito
// dos últimos 4 s é a oscilação; o alvo é ela mais uma folga, entre 40 e 150 ms.
// Sobe na hora quando a rede piora e desce devagar (5 ms por segundo) quando
// melhora, para não ficar subindo e descendo.
//
// Sem threads e sem Switch: testável no PC (tests/test_jitter.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define JITTER_JANELAS     8     // janelas de 0,5 s: 4 s de história
#define JITTER_JANELA_S    0.5
#define JITTER_ALVO_MIN    40    // ms (o alvo fixo até a v0.16)
#define JITTER_ALVO_MAX    150   // ms
#define JITTER_FOLGA_MS    15
#define JITTER_DESCIDA_MS  5.0   // por segundo

typedef struct {
    bool iniciado;
    double t0;              // chegada do primeiro pacote (s)
    uint32_t ts0;           // timestamp RTP do primeiro pacote
    double ini_janela;      // começo da janela atual (s)
    int atual, cheias;
    double tmin[JITTER_JANELAS], tmax[JITTER_JANELAS];
    double alvo_ms;
    double t_alvo;          // última atualização do alvo (para a descida)
} Jitter;

void jitter_zerar(Jitter *j);
// Um pacote: agora = segundos (relógio monotônico); ts = timestamp RTP (48 kHz).
// Devolve o alvo da fila em ms.
int jitter_pacote(Jitter *j, double agora, uint32_t ts);
int jitter_alvo_ms(const Jitter *j);
// Oscilação medida nos últimos 4 s (ms), para o log
int jitter_oscilacao_ms(const Jitter *j);
