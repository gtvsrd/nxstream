// Testes das configurações (source/core/ajustes.c), no PC
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core/ajustes.h"

int main(void) {
    Ajustes a;
    ajustes_padrao(&a);
    assert(a.vibracao == VIB_FORTE && !a.botoes_por_nome && a.zona_morta == 0 && !a.tv_1080p);
    assert(a.capas == CAPAS_MEDIAS && !strcmp(ajustes_texto_capas(a.capas), "Médias"));
    assert(ajustes_escala_vibracao(&a) == 1.0f && ajustes_zona_pct(&a) == 0);

    // Ida e volta pelo JSON
    a.vibracao = VIB_FRACA;
    a.botoes_por_nome = true;
    a.zona_morta = 2;
    a.tv_1080p = true;
    a.decodificador = DEC_PROCESSADOR;
    a.tela_cheia = true;
    a.capas = CAPAS_GRANDES;
    char *json = ajustes_para_json(&a);
    Ajustes b;
    ajustes_de_json(json, &b);
    free(json);
    assert(b.vibracao == VIB_FRACA && b.botoes_por_nome && b.zona_morta == 2 && b.tv_1080p);
    assert(b.decodificador == DEC_PROCESSADOR && b.tela_cheia && b.capas == CAPAS_GRANDES);
    // Decodificação do vídeo (Linux): automática pela folga do processador, ou a escolhida
    assert(!ajustes_usar_placa(&b, 2));
    b.decodificador = DEC_AUTOMATICO;
    assert(ajustes_usar_placa(&b, 4) && !ajustes_usar_placa(&b, 8));
    b.decodificador = DEC_PLACA;
    assert(ajustes_usar_placa(&b, 32));
    assert(ajustes_zona_pct(&b) == 10);
    assert(fabsf(ajustes_escala_vibracao(&b) - 0.35f) < 1e-6f);

    // Inválidos e ausentes: padrão
    ajustes_de_json("{\"vibracao\":9,\"zona_morta\":-1,\"tv_1080p\":\"sim\",\"capas\":3}", &b);
    assert(b.capas == CAPAS_MEDIAS);
    assert(b.vibracao == VIB_FORTE && b.zona_morta == 0 && !b.tv_1080p);
    ajustes_de_json("lixo", &b);
    assert(b.vibracao == VIB_FORTE);
    ajustes_de_json(NULL, &b);
    assert(b.vibracao == VIB_FORTE);
    ajustes_de_json("{\"vibracao\":0}", &b);
    assert(b.vibracao == VIB_DESLIGADA && ajustes_escala_vibracao(&b) == 0.0f);

    // Textos
    assert(!strcmp(ajustes_texto_vibracao(VIB_MEDIA), "Média"));
    assert(!strcmp(ajustes_texto_zona(4), "20%"));

    // Zona morta: dentro fica zero; fora, começa do zero e chega ao máximo
    int16_t x = 2000, y = 2000; // ~8,6% do curso
    ajustes_aplicar_zona(&x, &y, 10);
    assert(x == 0 && y == 0);
    x = 3277, y = 0; // 10% exatos: ainda zero
    ajustes_aplicar_zona(&x, &y, 10);
    assert(x == 0 && y == 0);
    x = 32767, y = 0; // máximo continua máximo
    ajustes_aplicar_zona(&x, &y, 10);
    assert(x == 32767 && y == 0);
    x = 0, y = -32767;
    ajustes_aplicar_zona(&x, &y, 20);
    assert(x == 0 && y == -32767);
    x = 16384, y = 0; // metade -> (0,5-0,1)/0,9 = 44,4%
    ajustes_aplicar_zona(&x, &y, 10);
    assert(abs(x - 14563) <= 2 && y == 0);
    x = 23170, y = 23170; // diagonal: a direção se mantém
    ajustes_aplicar_zona(&x, &y, 15);
    assert(x == y && x > 0);
    x = 1000, y = 1000; // desligada: nada muda
    ajustes_aplicar_zona(&x, &y, 0);
    assert(x == 1000 && y == 1000);
    x = 32767, y = 32767; // canto (magnitude > 1): limitado
    ajustes_aplicar_zona(&x, &y, 10);
    assert(x > 23000 && x == y);

    // Arquivo
    const char *arq = "/tmp/nxstream-ajustes-teste.json";
    a.vibracao = VIB_MEDIA;
    assert(ajustes_salvar(arq, &a));
    assert(ajustes_carregar(arq, &b) && b.vibracao == VIB_MEDIA && b.zona_morta == 2);
    remove(arq);
    assert(!ajustes_carregar(arq, &b) && b.vibracao == VIB_FORTE);

    printf("test_ajustes: ok\n");
    return 0;
}
