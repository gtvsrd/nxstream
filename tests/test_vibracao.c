// Testes da vibração (source/input/vibracao.c), no PC
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "input/vibracao.h"

static int perto(float a, float b) { return fabsf(a - b) < 1e-4f; }

int main(void) {
    Vibracao v;
    VibracaoNivel n;

    // Relatório de 13 bytes: tipo 128, quatro motores, controle 0,
    // motores 60/30, gatilhos 0/50, 200 ms, sem atraso, sem repetir
    const uint8_t r[13] = {0x80, 0x00, 0x00, 0x00, 60, 30, 0, 50, 200, 0, 0, 0, 0};
    assert(vibracao_ler(r, sizeof r, &v));
    assert(v.controle == 0 && v.motor_esq == 60 && v.motor_dir == 30);
    assert(v.gatilho_esq == 0 && v.gatilho_dir == 50);
    assert(v.duracao_ms == 200 && v.atraso_ms == 0 && v.repeticoes == 0);

    // Outros relatórios do canal (dimensões do vídeo, tipo 16) e curtos: não
    const uint8_t dim[13] = {0x10, 0x00, 0x70, 0x08, 0, 0, 0, 0x0f, 0, 0, 0, 0, 0};
    assert(!vibracao_ler(dim, sizeof dim, &v));
    assert(!vibracao_ler(r, 12, &v));
    assert(!vibracao_ler(NULL, 13, &v));

    // Valores acima de 100 % são limitados
    const uint8_t alto[13] = {0x80, 0, 0, 1, 250, 101, 100, 0, 0, 0, 0, 0, 0};
    assert(vibracao_ler(alto, sizeof alto, &v));
    assert(v.controle == 1 && v.motor_esq == 100 && v.motor_dir == 100 && v.gatilho_esq == 100);

    // Níveis: motor esquerdo = grave nos dois lados; direito = agudo; gatilho
    // reforça o agudo do seu lado
    vibracao_ler(r, sizeof r, &v);
    assert(vibracao_nivel(&v, 0.05, 1.0f, &n));
    assert(perto(n.grave_esq, 0.6f) && perto(n.grave_dir, 0.6f));
    assert(perto(n.aguda_esq, 0.3f) && perto(n.aguda_dir, 0.8f));
    // Escala e limite em 1
    assert(vibracao_nivel(&v, 0.05, 2.0f, &n));
    assert(perto(n.grave_esq, 1.0f) && perto(n.aguda_esq, 0.6f) && perto(n.aguda_dir, 1.0f));
    // Depois da duração, para
    assert(!vibracao_nivel(&v, 0.25, 1.0f, &n));
    assert(n.grave_esq == 0 && n.aguda_dir == 0);

    // Duração 0: segue até o próximo relatório
    v.duracao_ms = 0;
    assert(vibracao_nivel(&v, 30.0, 1.0f, &n));
    // Tudo zero: parado
    Vibracao zero = {0};
    zero.duracao_ms = 100;
    assert(!vibracao_nivel(&zero, 0.01, 1.0f, &n));

    // Atraso e repetições: atraso 100, duração 50, repete 2 -> ligado em
    // [100,150), [250,300), [400,450) ms
    Vibracao rep = {0, 50, 0, 0, 0, 50, 100, 2};
    assert(!vibracao_nivel(&rep, 0.050, 1.0f, &n));
    assert(vibracao_nivel(&rep, 0.120, 1.0f, &n));
    assert(!vibracao_nivel(&rep, 0.200, 1.0f, &n));
    assert(vibracao_nivel(&rep, 0.260, 1.0f, &n));
    assert(vibracao_nivel(&rep, 0.420, 1.0f, &n));
    assert(!vibracao_nivel(&rep, 0.460, 1.0f, &n));
    assert(!vibracao_nivel(&rep, 0.520, 1.0f, &n));
    // Sem atraso, repetições ignoradas (a nuvem manda 2550 ms, repete 235)
    Vibracao nuvem = {0, 20, 0, 0, 0, 2550, 0, 235};
    assert(vibracao_nivel(&nuvem, 2.0, 1.0f, &n));
    assert(!vibracao_nivel(&nuvem, 2.6, 1.0f, &n));
    assert(!vibracao_nivel(&nuvem, 60.0, 1.0f, &n));
    // Tempo negativo ou escala 0: parado
    assert(!vibracao_nivel(&rep, -1.0, 1.0f, &n));
    assert(!vibracao_nivel(&rep, 0.120, 0.0f, &n));

    printf("test_vibracao: ok\n");
    return 0;
}
