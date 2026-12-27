// Toques e arrastos (source/input/toque.c)
#include "input/toque.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    Toque t = {0};
    int x, y;
    toque_atualizar(&t, false, 0, 0);
    assert(!toque_pegar(&t, &x, &y));
    // Toque com o dedo tremendo: vale onde encostou, uma vez, só ao soltar
    toque_atualizar(&t, true, 100, 200);
    toque_atualizar(&t, true, 110, 190);
    assert(!toque_pegar(&t, &x, &y));
    toque_atualizar(&t, false, 0, 0);
    assert(toque_pegar(&t, &x, &y) && x == 100 && y == 200 && !toque_pegar(&t, &x, &y) && !toque_passo(&t));
    // Arrastar para cima desce a lista, e não é toque
    toque_atualizar(&t, true, 600, 600);
    for (int i = 600; i >= 370; i -= 10) toque_atualizar(&t, true, 600 + (600 - i) / 10, i);
    assert(t.vertical && toque_passo(&t) == 1 && toque_passo(&t) == 1 && toque_passo(&t) == 0);
    // Voltar o dedo volta a lista
    toque_atualizar(&t, true, 600, 600);
    assert(toque_passo(&t) == -1);
    toque_atualizar(&t, false, 0, 0);
    assert(!toque_pegar(&t, &x, &y));
    // Para o lado
    toque_atualizar(&t, true, 200, 300);
    toque_atualizar(&t, true, 395, 310);
    assert(!t.vertical && toque_passo(&t) == -1 && toque_passo(&t) == -1 && toque_passo(&t) == 0);
    // Encostar de novo esquece os passos que sobraram
    toque_atualizar(&t, true, 700, 310);
    toque_atualizar(&t, false, 0, 0);
    toque_atualizar(&t, true, 10, 10);
    assert(toque_passo(&t) == 0);
    puts("test_toque: ok");
    return 0;
}
