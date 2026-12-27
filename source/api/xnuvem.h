// NXStream - xCloud (jogos na nuvem), fase X0: lista de jogos
//
// Fluxo: auth_nuvem() dá o gsToken da nuvem; xnuvem_listar() lê os jogos
// liberados (/v2/titles), os recentes (/v2/titles/mru) e os nomes no catálogo
// do Game Pass. Referência: docs/XCLOUD.md
#pragma once
#include <stdbool.h>
#include "../auth/auth.h"

typedef struct {
    char titulo_id[64];    // titleId do xCloud (abre a sessão na fase X1)
    char produto_id[24];   // productId da loja (chave do catálogo)
    char nome[96];         // do catálogo; vazio se não veio
    char editora[64];
    char capa[160];        // URL do pôster (2:3) no catálogo; vazio se não veio
    bool tem_direito;      // hasEntitlement (Game Pass/comprado) ou gratuito na loja
    int  recente;          // posição em "jogados recentemente" (1 = o último); 0 = não
    int  novidade;         // posição em "adicionados recentemente" ao Game Pass (1 = o último); 0 = não
    unsigned generos;      // v0.19.0: um bit por gênero (xnuvem_genero); 0 = o catálogo ainda não disse
} XTitulo;

typedef struct {
    XTitulo *itens;        // só os jogos com direito, ordenados: recentes, depois por nome
    int total;
    // Diagnóstico (log e tela)
    int total_servidor;    // quantos /v2/titles trouxe, com e sem direito
    int com_nome;
    int recentes;
} XTitulos;

// Lista completa (várias requisições). false = falhou (xnuvem_ultimo_erro()).
// rapido: não espera os nomes que o catálogo demora a dar (com_nome < total no fim).
bool xnuvem_listar(const AuthStreaming *nuvem, XTitulos *titulos, bool rapido);
void xnuvem_liberar(XTitulos *titulos);
const char *xnuvem_ultimo_erro(void);

// --- Interpretação das respostas (xnuvem_parse.c, sem rede, testável no PC) ---
// /v2/titles: substitui o conteúdo de *t (todos os jogos, inclusive sem direito).
bool  xnuvem_parse_titulos(const char *json, XTitulos *t);
// /v2/titles/mru: marca XTitulo.recente. Retorna quantos foram marcados (-1 = JSON inválido).
int   xnuvem_parse_recentes(const char *json, XTitulos *t);
// Lista "Adicionados recentemente" do Game Pass (v0.19.0), a mais nova primeiro: marca
// XTitulo.novidade. Retorna quantos foram marcados (-1 = JSON inválido).
int   xnuvem_parse_novidades(const char *json, XTitulos *t);
// Gêneros da barra da aba Nuvem. "Outros" é o último e junta os que têm poucos jogos.
#define XNUVEM_GENEROS 12
const char *xnuvem_genero(int i);
// Jogos que ainda não têm nome ou gêneros (os que vão ao catálogo)
int   xnuvem_sem_nome(const XTitulos *t);
// Corpo do POST do catálogo com os productIds dos jogos acima, do inicio-ésimo
// ao (inicio+n)-ésimo deles. Liberar com free().
char *xnuvem_corpo_catalogo(const XTitulos *t, int inicio, int n);
// Resposta do catálogo: preenche nome, editora, capa e gêneros. Retorna quantos foram completados (-1 = inválido).
int   xnuvem_parse_catalogo(const char *json, XTitulos *t);
// Busca (v0.13.0): `busca` aparece em `nome`, sem diferenciar maiúsculas nem
// acentos ("pokemon" acha "Pokémon"). Busca vazia combina com tudo.
bool  xnuvem_combina(const char *nome, const char *busca);
// Cache dos nomes no SD (v0.11.1; v2 com a capa; v3 com os gêneros):
// {"versao":3,"idioma":..,"produtos":{"9N..":["Nome","Editora","URL da capa",gêneros]}}.
// O v2 ainda vale: os nomes aparecem na hora e os gêneros vêm do catálogo.
// montar: liberar com free(). aplicar: preenche os nomes e devolve quantos (-1 = inválido
// ou de outro idioma).
char *xnuvem_cache_montar(const XTitulos *t, const char *idioma);
int   xnuvem_cache_aplicar(const char *json, const char *idioma, XTitulos *t);
// Lista salva no SD (v0.13.2): só os jogos com direito, para a aba Nuvem abrir
// na hora e atualizar por trás. {"versao":1,"jogos":[["titleId","productId",recente,novidade],..]}
char *xnuvem_lista_montar(const XTitulos *t);
bool  xnuvem_lista_aplicar(const char *json, XTitulos *t);  // substitui *t; false = inválida
// Lê a lista salva e os nomes salvos (rede nenhuma). false = não há lista salva.
bool  xnuvem_carregar_salva(XTitulos *t);
// Mantém só os jogos com direito e ordena (recentes primeiro, depois por nome).
void  xnuvem_filtrar_ordenar(XTitulos *t);
