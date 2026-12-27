// Lotes do catálogo em paralelo, com um servidor simulado (xnuvem.c incluído para
// alcançar buscar_nomes): um lote que passa do prazo não segura nem perde os outros
#include "../source/api/xnuvem.c"

#include "cJSON.h"
#include <assert.h>
#include <stdarg.h>

static __thread int t_prazo;
static bool g_lento, g_sem_rede;
static int g_pedidos;

void log_msg(const char *fmt, ...) { (void)fmt; }
void http_prazo(int s) { t_prazo = s; }
void http_resposta_liberar(HttpResposta *r) { free(r->corpo); r->corpo = NULL; r->tamanho = 0; }

bool http_requisicao(HttpMetodo m, const char *url, const char *const *h, const char *corpo, HttpResposta *r) {
    (void)m, (void)url, (void)h;
    memset(r, 0, sizeof *r);
    __atomic_add_fetch(&g_pedidos, 1, __ATOMIC_RELAXED);
    usleep(20000);
    if (g_sem_rede || (g_lento && t_prazo && strstr(corpo, "\"P0250\""))) {
        snprintf(r->erro, sizeof r->erro, "Timeout");
        return false;
    }
    cJSON *ped = cJSON_Parse(corpo), *raiz = cJSON_CreateObject(), *prod = cJSON_AddObjectToObject(raiz, "Products");
    const cJSON *id;
    cJSON_ArrayForEach(id, cJSON_GetObjectItem(ped, "Products")) {
        char nome[32];
        snprintf(nome, sizeof nome, "Jogo %s", id->valuestring);
        cJSON_AddStringToObject(cJSON_AddObjectToObject(prod, id->valuestring), "ProductTitle", nome);
    }
    r->corpo = cJSON_PrintUnformatted(raiz);
    r->tamanho = strlen(r->corpo);
    r->status = 200;
    cJSON_Delete(ped);
    cJSON_Delete(raiz);
    return true;
}

static void encher(XTitulos *t) {
    memset(t, 0, sizeof *t);
    t->total = 627;
    t->itens = calloc((size_t)t->total, sizeof *t->itens);
    for (int i = 0; i < t->total; i++)
        snprintf(t->itens[i].produto_id, sizeof t->itens[i].produto_id, "P%04d", i);
}

int main(void) {
    XTitulos t;
    encher(&t);
    g_lento = true;
    assert(buscar_nomes(&t, true) == 527 && g_pedidos == 7);
    assert(!t.itens[250].nome[0] && !strcmp(t.itens[199].nome, "Jogo P0199") && !strcmp(t.itens[626].nome, "Jogo P0626"));
    assert(t_prazo == 0);                                   // o prazo curto não vaza para o resto do app
    assert(buscar_nomes(&t, false) == 100 && g_pedidos == 8); // por trás: só o lote que faltou
    assert(xnuvem_sem_nome(&t) == 0 && buscar_nomes(&t, false) == 0 && g_pedidos == 8);
    free(t.itens);

    encher(&t);
    g_sem_rede = true;
    assert(buscar_nomes(&t, false) == 0 && xnuvem_sem_nome(&t) == 627);
    free(t.itens);
    puts("test_catalogo: ok");
    return 0;
}
