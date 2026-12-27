// NXStream - toque na tela do Switch e mouse no PC (v0.18.0)
//
// Transforma "encostado em x, y" em toques e arrastos, em coordenadas da tela
// (1280x720). Sem libnx nem SDL: testável no PC. O que há em cada ponto é a
// tela que diz (ui_area, em ui/tela.h).
#pragma once
#include <stdbool.h>

typedef struct {
    bool encostado, arrastando, vertical;
    int x0, y0, x, y;        // onde encostou; onde está
    int ux, uy;              // de onde contar o próximo passo do arrasto
    bool toque;              // toque terminado e ainda não lido
    int tx, ty;
    int passos;              // passos do arrasto ainda não lidos (+ = para baixo ou para a direita)
} Toque;

// A cada leitura (Switch) ou a cada evento (mouse). Ao soltar, x e y não importam.
void toque_atualizar(Toque *t, bool encostado, int x, int y);
// Um toque ou clique terminado (sem arrastar), uma vez só
bool toque_pegar(Toque *t, int *x, int *y);
// Um passo do arrasto por vez: -1, 0 ou 1, na direção em que a seleção anda.
// O conteúdo segue o dedo: arrastar para cima desce a lista.
int  toque_passo(Toque *t);
