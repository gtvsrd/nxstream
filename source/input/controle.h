// NXStream - controle do Switch -> controle do Xbox (fase 3)
//
// Mapeamento por POSIÇÃO (como os botões ficam no controle do Xbox):
//   Switch B (embaixo) -> Xbox A     Switch A (direita) -> Xbox B
//   Switch Y (esquerda) -> Xbox X    Switch X (em cima) -> Xbox Y
//   L/R -> LB/RB, ZL/ZR -> LT/RT (digitais: 0 ou 100%), + -> Menu, - -> View,
//   clique dos analógicos -> LS/RS, direcional -> direcional.
// O botão Xbox (guia): + segurado e clique no - (tratado em main.c), ou pelo menu.
#pragma once
#include <switch.h>
#include "input/pacote_input.h"

// Configurações (v0.16.0): botões pelo nome (A do Switch = A do Xbox) em vez
// da posição, e zona morta radial dos analógicos (0 = desligada)
void controle_definir(bool botoes_por_nome, int zona_morta_pct);
void controle_ler(PadState *pad, EstadoControle *saida);
