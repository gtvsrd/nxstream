// NXStream (Linux) - controle (SDL3) -> controle do Xbox, e vibração (etapa 2)
//
// A SDL lê os controles na thread principal, a cada quadro de tela; a thread do
// fluxo pega o estado com controle_ler() e envia ao Xbox.
#pragma once
#include "input/pacote_input.h"
#include <SDL3/SDL.h>
#include <stdbool.h>

// --- Thread principal ---------------------------------------------------------
void controle_evento(const SDL_Event *ev);       // conexão e remoção de controles
bool controle_abrir(SDL_JoystickID id);
// Uma vez por quadro. no_jogo = vídeo na tela e janela em foco; fora disso o Xbox
// recebe o controle parado e os motores param.
void controle_quadro(bool no_jogo);
// Com a janela em foco o controle fica só para o app: sem isso a Steam e o KDE
// recebem os mesmos botões e reagem no meio do jogo. Fora de foco, volta a todos.
void controle_reservar(bool sim);
bool controle_reservado(void);
void controle_encerrar(void);

// --- Qualquer thread ----------------------------------------------------------
void controle_ler(EstadoControle *saida);
bool controle_mudou(void);                       // algo mudou desde o último controle_ler()
bool controle_pediu_saida(void);                 // View + Menu segurados (só uma vez por gesto)
