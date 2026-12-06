// NXStream - API de streaming do console (xhome)
#pragma once
#include <stdbool.h>
#include "../auth/auth.h"

#define XAPI_MAX_CONSOLES 8

typedef struct {
    char nome[64];        // nome dado ao console (deviceName)
    char server_id[64];   // identificador usado para abrir a sessão
    char estado[32];      // powerState: On, ConnectedStandby, Off...
    char tipo[32];        // consoleType: XboxSeriesX, XboxOne...
} XConsole;

typedef struct {
    XConsole itens[XAPI_MAX_CONSOLES];
    int total;
} XConsoles;

// Sessão de streaming aberta no servidor
typedef struct {
    char caminho[256];    // sessionPath, ex.: v5/sessions/home/ABC123
    char id[256];         // última parte do caminho (para o log)
} XSessao;

typedef enum {
    XSESSAO_PREPARANDO,   // Provisioning
    XSESSAO_AGUARDA_LOGIN,// ReadyToConnect: enviar token do console em /connect
    XSESSAO_PRONTA,       // Provisioned
    XSESSAO_NA_FILA,      // WaitingForResources
    XSESSAO_FALHOU,       // Failed
    XSESSAO_DESCONHECIDO, // estado que ainda não conhecemos
    XSESSAO_ERRO,         // a consulta em si falhou (rede/HTTP)
} XSessaoEstado;

// Candidatos ICE (locais ou do console)
#define XAPI_MAX_CAND 16
typedef struct {
    int  total;
    char cand[XAPI_MAX_CAND][256];  // "a=candidate:..." ou "candidate:..."
    char mid[XAPI_MAX_CAND][16];
} XCandidatos;

// --- Consoles ---------------------------------------------------------------
bool xapi_listar_consoles(const AuthStreaming *streaming, XConsoles *consoles);

// --- Sessão -----------------------------------------------------------------
// Console: server_id preenchido, title_id NULL. Nuvem (xCloud): server_id "" e
// title_id do jogo; a sessão vai para /v5/sessions/cloud/play.
bool xapi_sessao_iniciar(const AuthStreaming *s, const char *server_id, const char *title_id, XSessao *sessao);
// Nuvem: estimativa de espera do jogo em segundos (-1 = não veio). Só informativo.
int  xapi_tempo_espera(const AuthStreaming *s, const char *title_id);
// Nuvem (fase X4): sessões ainda abertas. Só diagnóstico: o corpo vai para o
// log. Retorna o HTTP (0 = sem rede).
long xapi_sessoes_ativas(const AuthStreaming *s);
// detalhe recebe o estado bruto ou a mensagem de erro do servidor
XSessaoEstado xapi_sessao_estado(const AuthStreaming *s, const XSessao *sessao,
                                 char *detalhe, int tam_detalhe);
bool xapi_sessao_conectar(const AuthStreaming *s, const XSessao *sessao, const char *token_console);
// Retorna o código HTTP (0 = sem rede)
long xapi_sessao_keepalive(const AuthStreaming *s, const XSessao *sessao);
bool xapi_sessao_encerrar(const AuthStreaming *s, const XSessao *sessao);

// --- Negociação WebRTC (fase 2b) --------------------------------------------
bool xapi_sessao_enviar_sdp(const AuthStreaming *s, const XSessao *sessao, const char *oferta);
// 1 = resposta pronta (*resposta alocada, liberar com free), 0 = ainda não, -1 = erro
int  xapi_sessao_receber_sdp(const AuthStreaming *s, const XSessao *sessao, char **resposta);
bool xapi_sessao_enviar_ice(const AuthStreaming *s, const XSessao *sessao,
                            const XCandidatos *locais, const char *ufrag);
// 1 = candidatos prontos, 0 = ainda não, -1 = erro
int  xapi_sessao_receber_ice(const AuthStreaming *s, const XSessao *sessao, XCandidatos *remotos);

const char *xapi_ultimo_erro(void);

// Textos amigáveis para a tela
const char *xapi_estado_amigavel(const char *estado);
const char *xapi_tipo_amigavel(const char *tipo);
const char *xapi_sessao_estado_texto(XSessaoEstado estado);

// --- Interpretação das respostas (xapi_parse.c, sem rede, testável no PC) ---
bool xapi_parse_consoles(const char *json, XConsoles *consoles);
bool xapi_parse_sessao(const char *json, XSessao *sessao);
XSessaoEstado xapi_parse_estado(const char *json, char *detalhe, int tam_detalhe);
// JSON do /play; liberar com free(). alta = pedir 1080p (nuvem)
char *xapi_corpo_play(const char *server_id, const char *title_id, bool alta);
// v0.16.0: as próximas sessões pedem 1080p (TV) ou 720p
void xapi_definir_1080p(bool sim);
int   xapi_parse_tempo_espera(const char *json);  // estimatedTotalWaitTimeInSeconds ou -1
char *xapi_corpo_sdp(const char *oferta);                         // liberar com free()
int   xapi_parse_resposta_sdp(const char *json, char **sdp, char *erro, int tam_erro);
char *xapi_corpo_ice(const XCandidatos *locais, const char *ufrag); // liberar com free()
int   xapi_parse_resposta_ice(const char *json, XCandidatos *remotos); // nº de candidatos ou -1
// Endereço Teredo (IPv6 2001::/32) -> IPv4 e porta do cliente. false se não for Teredo.
bool  xapi_teredo(const char *ipv6, char *ipv4, int tam_ipv4, int *porta);
// Mantém só candidatos IPv4 de rede local (10/8, 172.16/12, 192.168/16, 169.254/16).
// O NXStream conecta só ao Xbox da mesma rede: endereços públicos não servem e
// IPv6 não é suportado pela libnx (processar um candidato IPv6 fechava o app).
// Remove também duplicados. Retorna quantos ficaram.
int   xapi_filtrar_rede_local(XCandidatos *candidatos);
// Nuvem: os servidores do xCloud têm endereço público. Mantém qualquer IPv4
// (sem IPv6, pelo mesmo motivo acima) e remove duplicados.
int   xapi_filtrar_ipv4(XCandidatos *candidatos);

