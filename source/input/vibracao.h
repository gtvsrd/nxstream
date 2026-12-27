// NXStream - vibração do controle (fase 5)
//
// O Xbox (console ou nuvem) manda no canal "input" um relatório de vibração
// (tipo 128) sempre que o jogo muda os motores. Formato (little-endian), como o
// cliente de referência (xbox-xcloud-player, src/channel/input.ts):
//   [0..1] u16 tipo = 128   [2] u8 tipo de vibração (0 = quatro motores)
//   [3] u8 índice do controle
//   [4] motor esquerdo  [5] motor direito  [6] gatilho esquerdo  [7] gatilho direito
//       (u8, 0..100 %)
//   [8..9] u16 duração (ms)  [10..11] u16 atraso (ms)  [12] u8 repetições
//
// No controle do Xbox o motor esquerdo é o pesado (baixa frequência) e o direito
// o leve (alta frequência). No Switch cada Joy-Con (ou cada lado do Pro
// Controller) tem um atuador HD com uma faixa grave e uma aguda: o motor
// esquerdo vai para a faixa grave dos dois lados, o direito para a aguda, e os
// motores dos gatilhos reforçam a faixa aguda do lado correspondente.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VIBRACAO_TIPO_RELATORIO 128
#define VIBRACAO_TAMANHO        13

typedef struct {
    uint8_t  controle;
    uint8_t  motor_esq, motor_dir;     // 0..100
    uint8_t  gatilho_esq, gatilho_dir; // 0..100
    uint16_t duracao_ms, atraso_ms;
    uint8_t  repeticoes;
} Vibracao;

// Intensidades de um instante (0..1) para os dois lados do controle do Switch
typedef struct {
    float grave_esq, aguda_esq; // Joy-Con esquerdo / lado esquerdo
    float grave_dir, aguda_dir; // Joy-Con direito / lado direito
} VibracaoNivel;

// Lê um relatório do canal "input". Falso se não for de vibração.
bool vibracao_ler(const uint8_t *dados, size_t tam, Vibracao *saida);

// Intensidades t segundos depois de o relatório chegar. Duração 0 = segue até o
// próximo relatório. Com atraso e repetições: o motor liga depois do atraso, fica
// "duração" ligado, e o ciclo (atraso + duração) se repete mais "repetições" vezes
// (sem atraso, as repetições são ignoradas: o motor fica só "duração" ligado).
// escala: multiplicador da intensidade (1 = normal). Falso = tudo parado.
bool vibracao_nivel(const Vibracao *v, double t, float escala, VibracaoNivel *saida);

// Chamado da thread da conexão quando chega um relatório
void vibracao_receber(const Vibracao *v);
// Força (0..1) das configurações (v0.16.0); 0 = desligada
void vibracao_definir_escala(float escala);
// Para os motores e esquece o último relatório (fim da conexão)
void vibracao_parar(void);
// Relatórios recebidos nesta conexão (para o log)
unsigned long vibracao_recebidos(void);
// Zera a contagem (início de cada conexão, v0.17.0: antes somava a do app inteiro
// e só a primeira conexão mostrava os primeiros relatórios no log)
void vibracao_zerar_contagem(void);

#if defined(__SWITCH__) || defined(NX_LINUX)
#include <switch.h>
// A cada quadro, da thread principal. permitido = falso (menu aberto, HOME,
// sem jogo na tela) para os motores na hora.
void vibracao_atualizar(PadState *pad, bool permitido);
#endif
