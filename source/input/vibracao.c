// NXStream - vibração do controle (fase 5). Formato em vibracao.h.
#include "vibracao.h"
#include <string.h>

static float limitar(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x;
}

bool vibracao_ler(const uint8_t *d, size_t tam, Vibracao *v) {
    if (!d || tam < VIBRACAO_TAMANHO || (d[0] | d[1] << 8) != VIBRACAO_TIPO_RELATORIO)
        return false;
    memset(v, 0, sizeof *v);
    v->controle = d[3];
    v->motor_esq = d[4] > 100 ? 100 : d[4];
    v->motor_dir = d[5] > 100 ? 100 : d[5];
    v->gatilho_esq = d[6] > 100 ? 100 : d[6];
    v->gatilho_dir = d[7] > 100 ? 100 : d[7];
    v->duracao_ms = (uint16_t)(d[8] | d[9] << 8);
    v->atraso_ms = (uint16_t)(d[10] | d[11] << 8);
    v->repeticoes = d[12];
    return true;
}

bool vibracao_nivel(const Vibracao *v, double t, float escala, VibracaoNivel *s) {
    memset(s, 0, sizeof *s);
    if (!v || t < 0 || escala <= 0)
        return false;
    if (!v->motor_esq && !v->motor_dir && !v->gatilho_esq && !v->gatilho_dir)
        return false;
    double ms = t * 1000.0;
    if (v->duracao_ms) {
        double ciclo = (double)v->atraso_ms + v->duracao_ms;
        int k = (int)(ms / ciclo);
        // v0.15.1: sem atraso, repetir é o mesmo que seguir ligado. A nuvem manda
        // sempre 2550 ms com 235 repetições (log de 04/12, ~17 relatórios/s): seriam
        // 10 min ligado se o relatório de parar se perdesse. Fica só a duração.
        int max_rep = v->atraso_ms ? v->repeticoes : 0;
        if (k > max_rep)
            return false; // acabou
        double no_ciclo = ms - k * ciclo;
        if (no_ciclo < v->atraso_ms)
            return false; // esperando o atraso
    } else if (ms < v->atraso_ms) {
        return false;
    }
    float grave = v->motor_esq / 100.0f * escala;
    float aguda = v->motor_dir / 100.0f * escala;
    s->grave_esq = s->grave_dir = limitar(grave);
    s->aguda_esq = limitar(aguda + v->gatilho_esq / 100.0f * escala);
    s->aguda_dir = limitar(aguda + v->gatilho_dir / 100.0f * escala);
    return s->grave_esq > 0 || s->aguda_esq > 0 || s->aguda_dir > 0;
}

#ifdef __SWITCH__
#include <pthread.h>
#include "core/log.h"

// Frequências das faixas do atuador HD (as mesmas que o Moonlight do Switch
// usa para imitar os motores de um controle comum)
#define FREQ_GRAVE 160.0f
#define FREQ_AGUDA 320.0f

static pthread_mutex_t g_trava = PTHREAD_MUTEX_INITIALIZER;
static Vibracao g_atual;
static u64 g_chegou;           // armGetSystemTick() da chegada
static bool g_tem;
static unsigned long g_recebidos;

// Atuadores do controle em uso (refeitos quando o controle muda)
static HidVibrationDeviceHandle g_disp[2];
static int g_num_disp;
static HidNpadIdType g_id = (HidNpadIdType)-1;
static u32 g_estilo;
static VibracaoNivel g_enviado;
static bool g_ligado;
static float g_escala = 1.0f;

void vibracao_definir_escala(float escala) {
    g_escala = escala < 0 ? 0 : escala > 1 ? 1 : escala;
}

void vibracao_receber(const Vibracao *v) {
    pthread_mutex_lock(&g_trava);
    g_atual = *v;
    g_chegou = armGetSystemTick();
    g_tem = true;
    unsigned long n = ++g_recebidos;
    pthread_mutex_unlock(&g_trava);
    // Os primeiros vão para o log (ainda não se sabe como cada jogo usa duração,
    // atraso e repetições)
    if (n <= 8)
        LOG("vibracao: #%lu motores %u/%u gatilhos %u/%u, %u ms, atraso %u ms, repete %u", n, v->motor_esq,
            v->motor_dir, v->gatilho_esq, v->gatilho_dir, v->duracao_ms, v->atraso_ms, v->repeticoes);
}

void vibracao_zerar_contagem(void) {
    pthread_mutex_lock(&g_trava);
    g_recebidos = 0;
    pthread_mutex_unlock(&g_trava);
}

unsigned long vibracao_recebidos(void) {
    pthread_mutex_lock(&g_trava);
    unsigned long n = g_recebidos;
    pthread_mutex_unlock(&g_trava);
    return n;
}

// Garante os atuadores do controle que está sendo usado (portátil ou No1)
static bool preparar_dispositivos(PadState *pad) {
    HidNpadIdType id = padIsHandheld(pad) ? HidNpadIdType_Handheld : HidNpadIdType_No1;
    u32 estilos = hidGetNpadStyleSet(id);
    u32 estilo = id == HidNpadIdType_Handheld          ? HidNpadStyleTag_NpadHandheld
                 : (estilos & HidNpadStyleTag_NpadFullKey) ? HidNpadStyleTag_NpadFullKey
                 : (estilos & HidNpadStyleTag_NpadJoyDual) ? HidNpadStyleTag_NpadJoyDual
                 : (estilos & HidNpadStyleTag_NpadJoyLeft) ? HidNpadStyleTag_NpadJoyLeft
                 : (estilos & HidNpadStyleTag_NpadJoyRight) ? HidNpadStyleTag_NpadJoyRight
                                                            : 0;
    if (!estilo)
        return false;
    if (id == g_id && estilo == g_estilo && g_num_disp > 0)
        return true;
    int n = (estilo == HidNpadStyleTag_NpadJoyLeft || estilo == HidNpadStyleTag_NpadJoyRight) ? 1 : 2;
    Result rc = hidInitializeVibrationDevices(g_disp, n, id, (HidNpadStyleTag)estilo);
    g_id = id;
    g_estilo = estilo;
    g_num_disp = R_SUCCEEDED(rc) ? n : 0;
    g_ligado = true; // força mandar o estado (parado) para o controle novo
    memset(&g_enviado, 0xff, sizeof g_enviado);
    LOG("vibracao: controle %s (estilo 0x%x, %d atuador(es))%s", id == HidNpadIdType_Handheld ? "portatil" : "No1",
        estilo, n, R_SUCCEEDED(rc) ? "" : " - falhou");
    return g_num_disp > 0;
}

static void enviar(const VibracaoNivel *nv) {
    if (!memcmp(nv, &g_enviado, sizeof *nv))
        return;
    HidVibrationValue val[2];
    // Um Joy-Con sozinho fica com o lado dele; nos pares, [0] = esquerdo, [1] = direito
    bool so_direito = g_num_disp == 1 && g_estilo == HidNpadStyleTag_NpadJoyRight;
    float ge = so_direito ? nv->grave_dir : nv->grave_esq, ae = so_direito ? nv->aguda_dir : nv->aguda_esq;
    val[0] = (HidVibrationValue){.amp_low = ge, .freq_low = FREQ_GRAVE, .amp_high = ae, .freq_high = FREQ_AGUDA};
    val[1] = (HidVibrationValue){.amp_low = nv->grave_dir, .freq_low = FREQ_GRAVE, .amp_high = nv->aguda_dir,
                                 .freq_high = FREQ_AGUDA};
    if (R_SUCCEEDED(hidSendVibrationValues(g_disp, val, g_num_disp)))
        g_enviado = *nv;
}

void vibracao_atualizar(PadState *pad, bool permitido) {
    VibracaoNivel nv;
    memset(&nv, 0, sizeof nv);
    bool ativo = false;
    if (permitido) {
        pthread_mutex_lock(&g_trava);
        if (g_tem)
            ativo = vibracao_nivel(&g_atual, armTicksToNs(armGetSystemTick() - g_chegou) / 1e9, g_escala, &nv);
        pthread_mutex_unlock(&g_trava);
    }
    if (!ativo && !g_ligado)
        return; // já parado: nada a mandar
    if (!preparar_dispositivos(pad))
        return;
    enviar(&nv);
    g_ligado = ativo;
}

void vibracao_parar(void) {
    pthread_mutex_lock(&g_trava);
    bool tinha = g_tem;
    g_tem = false;
    pthread_mutex_unlock(&g_trava);
    if (!tinha && !g_ligado)
        return; // nada vibrando (chamado a cada troca de tela)
    if (g_num_disp > 0) {
        VibracaoNivel zero;
        memset(&zero, 0, sizeof zero);
        memset(&g_enviado, 0xff, sizeof g_enviado);
        enviar(&zero);
    }
    g_ligado = false;
}
#endif
