// NXStream (Linux) - controle (SDL3) -> controle do Xbox, e vibração
//
// Também implementa controle_definir() e controle_ler() (input/controle.h) e a
// vibração (input/vibracao.h). Thread principal, fora vibracao_receber().
#pragma once
#include "input/controle.h"
#include "linux/sinal.h"
#include <SDL3/SDL.h>
#include <stdbool.h>

void controle_evento(const SDL_Event *ev);       // conexão e remoção de controles
bool controle_abrir(SDL_JoystickID id);
// Lê o controle. foco = janela em foco; sem foco o Xbox recebe o controle parado.
void controle_atualizar(bool foco);
u64  controle_botoes(void);                      // para as telas: botões e analógico esquerdo
bool controle_mudou(void);                       // algo mudou desde o último controle_ler()
// Com a janela em foco o controle fica só para o app: sem isso a Steam e o KDE
// recebem os mesmos botões e reagem no meio do jogo. Fora de foco, volta a todos.
void controle_reservar(bool sim);
bool controle_reservado(void);
const Sinal *controle_sinal(void);               // medição do sinal do controle atual, que vai para o log
void controle_encerrar(void);
