// NXStream - requisições HTTPS (camada fina sobre o libcurl)
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { HTTP_GET, HTTP_POST, HTTP_DELETE } HttpMetodo;

typedef struct {
    long status;       // código HTTP (0 se a requisição nem chegou ao servidor)
    char *corpo;       // resposta, terminada em '\0' (pode ser NULL)
    size_t tamanho;
    size_t recebido;   // bytes que vieram pela rede (menor que tamanho se veio comprimido)
    char erro[160];    // descrição do erro de transporte, se houver
} HttpResposta;

bool http_iniciar(void);
void http_encerrar(void);

// headers: lista de "Nome: valor" terminada em NULL (pode ser NULL).
// corpo: usado apenas no POST (pode ser NULL).
// Retorna false só em erro de transporte (sem rede, DNS, TLS, timeout).
// Qualquer resposta do servidor, mesmo 4xx/5xx, retorna true.
bool http_requisicao(HttpMetodo metodo, const char *url, const char *const *headers,
                     const char *corpo, HttpResposta *resposta);

void http_resposta_liberar(HttpResposta *resposta);

// As conexões HTTPS ficam abertas entre requisições. Depois de um repouso do
// Switch elas morreram: chamar isto faz a próxima requisição abrir conexões novas.
void http_descartar_conexoes(void);

// Função chamada ao fim de cada requisição (com ou sem sucesso).
// O app usa para descontar o tempo de rede do detector de suspensão.
void http_definir_ao_terminar(void (*funcao)(void));

// Na thread atual, as falhas de transporte não vão para o log (o teste de
// internet roda a cada poucos segundos enquanto o Switch está sem rede).
void http_silencioso(bool sim);
// Prazo total das próximas requisições desta thread, em segundos; 0 = o normal
void http_prazo(int segundos);

// Codifica um texto para uso em formulário/URL. Liberar com free().
char *http_codificar(const char *texto);
