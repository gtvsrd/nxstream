// NXStream (Linux) - janela SDL3: telas do app, vídeo e teclado
//
// A janela roda na thread principal (exigência da SDL). O fluxo do app (login,
// lista, sessão, conexão) roda em outra thread e usa as funções tela_*, que
// podem ser chamadas de qualquer thread.
#pragma once
#include "input/pacote_input.h"
#include "ui/tela.h"
#include <stdbool.h>

typedef enum {
    TECLA_NENHUMA, TECLA_OK, TECLA_VOLTAR, TECLA_CIMA, TECLA_BAIXO, TECLA_ATUALIZAR, TECLA_SAIR_CONTA,
} Tecla;

// --- Thread principal ---------------------------------------------------------
bool janela_abrir(void);
void janela_rodar(void);          // volta quando janela_fechar() for chamada
void janela_destruir(void);

// --- Qualquer thread ----------------------------------------------------------
void janela_fechar(void);         // o fluxo terminou: janela_rodar() volta
bool janela_saindo(void);         // o usuário fechou a janela
Tecla janela_tecla(void);         // última tecla ainda não tratada
// Espera até `s` segundos ou uma tecla/fechamento da janela
Tecla janela_esperar(double s);
void janela_abrir_endereco(const char *url);  // no navegador do sistema

void janela_mostrar_video(bool sim);
// Metadados dos quadros exibidos desde a última chamada (para o canal input)
int  janela_metadados(MetadadoQuadro *saida, int max);
unsigned long janela_quadros_exibidos(void);
// Atraso do quadro completo até a troca de imagem, em ms, desde a última chamada
void janela_atraso(double *medio, double *maximo);

void tela_conta(const char *gamertag);
void tela_status(const char *titulo, const char *status, const char *detalhe, const char *rodape);
void tela_codigo(const char *aviso, const char *endereco, const char *codigo, const char *status, const char *rodape);
void tela_mensagem(UiTipo tipo, const char *titulo, const char *detalhe, const char *rodape);
void tela_lista(const char *titulo, const char *subtitulo, const UiItem *itens, int total, int selecionado,
                const char *mensagem, const char *rodape);

double relogio_s(void);           // segundos, relógio monotônico
