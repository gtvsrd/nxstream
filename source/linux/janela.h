// NXStream (Linux) - janela SDL3: telas do app, vídeo, teclado e foco
//
// Faz no PC o papel do framebuffer da libnx (ui_iniciar, ui_desenhar...) e do
// deko3d (media/video_tela.h) no Switch, para source/main.c ser o mesmo nos dois.
// Tudo aqui é da thread principal.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "input/toque.h"

// Argumentos, pasta de dados, log e janela. false = sair com *saida.
bool linux_iniciar(int argc, char *argv[], int *saida);
bool linux_forcar_720p(void);     // --720p: ganha da configuração
bool linux_ritmo_fixo(void);      // --ritmo-fixo: sem envios antes da hora quando um botão muda
void linux_encerrar(void);

bool janela_aberta(void);         // false = o usuário fechou a janela
void janela_tela_cheia(bool sim);
bool janela_abrir_endereco(const char *url); // no navegador do sistema
// Tempo de suspensão do PC desde a última chamada, em segundos
double janela_suspenso_s(void);

// Jogo: espera um quadro novo (true) ou, sem ele, até `ate` (segundos do relógio
// monotônico). Volta antes se um botão mudar, mas não antes de `minimo`.
bool janela_esperar_quadro(double minimo, double ate);
Toque *janela_toque(void);        // mouse, como se fosse o dedo na tela
bool janela_pediu_menu(void);     // Esc ou botão direito durante o jogo (uma vez por toque)
bool janela_pediu_estatisticas(void); // F3 durante o jogo

// Texto pelo teclado (busca): enquanto ligado, as letras não valem como botões
void janela_digitar(bool sim, const char *inicial);
const char *janela_texto(void);

double relogio_s(void);           // segundos, relógio monotônico
