// NXStream - configurações do usuário (ver ajustes.h)
#include "core/ajustes.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

void ajustes_padrao(Ajustes *a) {
    memset(a, 0, sizeof *a);
    a->vibracao = VIB_FORTE; // o que a v0.15 já fazia (e o usuário aprovou)
    a->capas = CAPAS_MEDIAS;
#ifdef NX_LINUX
    a->tv_1080p = true;
#endif
}

static int inteiro(const cJSON *raiz, const char *nome, int padrao, int max) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(raiz, nome);
    if (!cJSON_IsNumber(v) || v->valueint < 0 || v->valueint > max)
        return padrao;
    return v->valueint;
}

static bool booleano(const cJSON *raiz, const char *nome, bool padrao) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(raiz, nome);
    return cJSON_IsBool(v) ? cJSON_IsTrue(v) : padrao;
}

void ajustes_de_json(const char *json, Ajustes *a) {
    ajustes_padrao(a);
    cJSON *raiz = json ? cJSON_Parse(json) : NULL;
    if (!cJSON_IsObject(raiz)) {
        cJSON_Delete(raiz);
        return;
    }
    a->vibracao = inteiro(raiz, "vibracao", a->vibracao, VIB_NIVEIS - 1);
    a->botoes_por_nome = booleano(raiz, "botoes_por_nome", a->botoes_por_nome);
    a->zona_morta = inteiro(raiz, "zona_morta", a->zona_morta, ZONA_NIVEIS - 1);
    a->tv_1080p = booleano(raiz, "tv_1080p", a->tv_1080p);
    a->capas = inteiro(raiz, "capas", a->capas, CAPAS_TAMANHOS - 1);
#ifndef __SWITCH__
    a->decodificador = inteiro(raiz, "decodificador", a->decodificador, DEC_OPCOES - 1);
    a->tela_cheia = booleano(raiz, "tela_cheia", a->tela_cheia);
#endif
    cJSON_Delete(raiz);
}

char *ajustes_para_json(const Ajustes *a) {
    cJSON *raiz = cJSON_CreateObject();
    cJSON_AddNumberToObject(raiz, "vibracao", a->vibracao);
    cJSON_AddBoolToObject(raiz, "botoes_por_nome", a->botoes_por_nome);
    cJSON_AddNumberToObject(raiz, "zona_morta", a->zona_morta);
    cJSON_AddBoolToObject(raiz, "tv_1080p", a->tv_1080p);
    cJSON_AddNumberToObject(raiz, "capas", a->capas);
#ifndef __SWITCH__
    cJSON_AddNumberToObject(raiz, "decodificador", a->decodificador);
    cJSON_AddBoolToObject(raiz, "tela_cheia", a->tela_cheia);
#endif
    char *json = cJSON_Print(raiz);
    cJSON_Delete(raiz);
    return json;
}

float ajustes_escala_vibracao(const Ajustes *a) {
    static const float escala[VIB_NIVEIS] = {0.0f, 0.35f, 0.65f, 1.0f};
    return a->vibracao >= 0 && a->vibracao < VIB_NIVEIS ? escala[a->vibracao] : 1.0f;
}

int ajustes_zona_pct(const Ajustes *a) {
    return a->zona_morta >= 0 && a->zona_morta < ZONA_NIVEIS ? a->zona_morta * 5 : 0;
}

const char *ajustes_texto_vibracao(int nivel) {
    static const char *t[VIB_NIVEIS] = {"Desligada", "Fraca", "Média", "Forte"};
    return nivel >= 0 && nivel < VIB_NIVEIS ? t[nivel] : "?";
}

const char *ajustes_texto_zona(int nivel) {
    static const char *t[ZONA_NIVEIS] = {"Desligada", "5%", "10%", "15%", "20%"};
    return nivel >= 0 && nivel < ZONA_NIVEIS ? t[nivel] : "?";
}

const char *ajustes_texto_capas(int tamanho) {
    static const char *t[CAPAS_TAMANHOS] = {"Pequenas", "Médias", "Grandes"};
    return tamanho >= 0 && tamanho < CAPAS_TAMANHOS ? t[tamanho] : "?";
}

const char *ajustes_texto_decodificador(int opcao) {
    static const char *t[DEC_OPCOES] = {"Automática", "Placa de vídeo", "Processador"};
    return opcao >= 0 && opcao < DEC_OPCOES ? t[opcao] : "?";
}

bool ajustes_usar_placa(const Ajustes *a, int threads_do_pc) {
    return a->decodificador == DEC_PLACA || (a->decodificador != DEC_PROCESSADOR && threads_do_pc < 8);
}

void ajustes_aplicar_zona(int16_t *x, int16_t *y, int pct) {
    if (pct <= 0)
        return;
    const double max = 32767.0;
    double fx = *x / max, fy = *y / max;
    double mag = sqrt(fx * fx + fy * fy);
    double zona = pct / 100.0;
    if (mag <= zona) {
        *x = *y = 0;
        return;
    }
    double nova = (mag > 1.0 ? 1.0 : mag);
    nova = (nova - zona) / (1.0 - zona);
    double k = nova / mag;
    double nx = fx * k * max, ny = fy * k * max;
    if (nx > max) nx = max;
    if (nx < -max) nx = -max;
    if (ny > max) ny = max;
    if (ny < -max) ny = -max;
    *x = (int16_t)lround(nx);
    *y = (int16_t)lround(ny);
}

bool ajustes_carregar(const char *caminho, Ajustes *a) {
    ajustes_padrao(a);
    FILE *f = fopen(caminho, "rb");
    if (!f)
        return false;
    char buf[1024];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    ajustes_de_json(buf, a);
    return true;
}

bool ajustes_salvar(const char *caminho, const Ajustes *a) {
    char *json = ajustes_para_json(a);
    if (!json)
        return false;
    FILE *f = fopen(caminho, "wb");
    bool ok = f && fputs(json, f) >= 0;
    if (f)
        ok = (fclose(f) == 0) && ok;
    free(json);
    return ok;
}
