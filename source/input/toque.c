// NXStream - toque e mouse (ver toque.h)
#include "toque.h"

#include <stdlib.h>
#include <string.h>

#define FOLGA     24   // o dedo treme: até aqui ainda é um toque
#define PASSO_V  110   // meia linha de capas
#define PASSO_H   90

void toque_atualizar(Toque *t, bool encostado, int x, int y) {
    if (!encostado) {
        if (t->encostado && !t->arrastando) {
            t->toque = true;
            t->tx = t->x0;
            t->ty = t->y0;
        }
        t->encostado = t->arrastando = false;
        return;
    }
    if (!t->encostado) {
        t->encostado = true;
        t->arrastando = false;
        t->passos = 0;
        t->x0 = t->x = t->ux = x;
        t->y0 = t->y = t->uy = y;
        return;
    }
    t->x = x;
    t->y = y;
    int dx = x - t->x0, dy = y - t->y0;
    if (!t->arrastando && (abs(dx) > FOLGA || abs(dy) > FOLGA)) {
        t->arrastando = true;
        t->vertical = abs(dy) >= abs(dx); // a direção do começo vale até soltar
    }
    if (!t->arrastando)
        return;
    const int passo = t->vertical ? PASSO_V : PASSO_H;
    int *de = t->vertical ? &t->uy : &t->ux, em = t->vertical ? y : x;
    while (em - *de >= passo) { *de += passo; t->passos--; }
    while (*de - em >= passo) { *de -= passo; t->passos++; }
}

bool toque_pegar(Toque *t, int *x, int *y) {
    if (!t->toque)
        return false;
    t->toque = false;
    *x = t->tx;
    *y = t->ty;
    return true;
}

int toque_passo(Toque *t) {
    int p = t->passos > 0 ? 1 : t->passos < 0 ? -1 : 0;
    t->passos -= p;
    return p;
}
