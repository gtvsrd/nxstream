// NXStream - configurações do usuário (fase 5, v0.16.0)
//
// Guardadas em /switch/NXStream/ajustes.json. Mudam na hora (vibração, botões,
// zona morta) ou a partir da próxima sessão (qualidade na TV). A tela fica em
// main.c (ZR fora do jogo, "Configurações" no menu do jogo) e o desenho em
// ui/tela.c (ui_ajustes_cartao).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { VIB_DESLIGADA, VIB_FRACA, VIB_MEDIA, VIB_FORTE, VIB_NIVEIS } NivelVibracao;
typedef enum { DEC_AUTOMATICO, DEC_PLACA, DEC_PROCESSADOR, DEC_OPCOES } DecodificadorVideo;
typedef enum { CAPAS_PEQUENAS, CAPAS_MEDIAS, CAPAS_GRANDES, CAPAS_TAMANHOS } TamanhoCapas;
#define ZONA_NIVEIS 5 // Desligada, 5, 10, 15, 20 %

typedef struct {
    int  vibracao;        // NivelVibracao
    bool botoes_por_nome; // false = pela posição (B do Switch = A do Xbox), como sempre foi
    int  zona_morta;      // 0..ZONA_NIVEIS-1
    bool tv_1080p;        // na dock, pede 1080p (vale na próxima sessão); no Linux, a melhor qualidade
    int  capas;           // TamanhoCapas, na grade da aba Nuvem
    int  decodificador;   // Linux: DecodificadorVideo
    bool tela_cheia;      // Linux: abre em tela cheia
} Ajustes;

void  ajustes_padrao(Ajustes *a);
// Lê o JSON salvo; campos ausentes ou inválidos ficam no padrão
void  ajustes_de_json(const char *json, Ajustes *a);
char *ajustes_para_json(const Ajustes *a); // liberar com free()

float ajustes_escala_vibracao(const Ajustes *a); // 0 .. 1
int   ajustes_zona_pct(const Ajustes *a);        // 0, 5, 10, 15, 20

// Textos da tela
const char *ajustes_texto_vibracao(int nivel);
const char *ajustes_texto_zona(int nivel);
const char *ajustes_texto_capas(int tamanho);
const char *ajustes_texto_decodificador(int opcao);
// Automático: um processador com folga (8 threads ou mais) entrega o quadro um pouco
// antes, sem a cópia de volta da placa; nos menores, a placa alivia o PC
bool ajustes_usar_placa(const Ajustes *a, int threads_do_pc);

// Zona morta radial: abaixo de pct % do curso, o analógico fica parado; acima,
// o restante é esticado para começar do zero (sem salto) e chegar ao máximo.
void ajustes_aplicar_zona(int16_t *x, int16_t *y, int pct);

// Arquivo (stdio: funciona no Switch e no PC)
bool ajustes_carregar(const char *caminho, Ajustes *a); // false = sem arquivo (fica o padrão)
bool ajustes_salvar(const char *caminho, const Ajustes *a);
