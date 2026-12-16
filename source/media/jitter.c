// NXStream - alvo da fila de áudio pela oscilação da rede (ver jitter.h)
#include "media/jitter.h"

#include <string.h>

#define TAXA 48000.0

void jitter_zerar(Jitter *j) {
    memset(j, 0, sizeof *j);
    j->alvo_ms = JITTER_ALVO_MIN;
}

static double oscilacao_s(const Jitter *j) {
    if (!j->iniciado || j->cheias == 0)
        return 0;
    double mn = j->tmin[j->atual], mx = j->tmax[j->atual];
    for (int k = 1; k < j->cheias; k++) {
        int i = (j->atual - k + JITTER_JANELAS) % JITTER_JANELAS;
        if (j->tmin[i] < mn) mn = j->tmin[i];
        if (j->tmax[i] > mx) mx = j->tmax[i];
    }
    return mx - mn;
}

int jitter_pacote(Jitter *j, double agora, uint32_t ts) {
    if (!j->iniciado) {
        jitter_zerar(j);
        j->iniciado = true;
        j->t0 = agora;
        j->ts0 = ts;
        j->ini_janela = agora;
        j->t_alvo = agora;
        j->atual = 0;
        j->cheias = 1;
        j->tmin[0] = j->tmax[0] = 0;
        return (int)j->alvo_ms;
    }
    // Trânsito relativo ao primeiro pacote. A diferença de timestamps em int32
    // aguenta a volta do contador (a cada ~24 h a 48 kHz).
    double transito = (agora - j->t0) - (double)(int32_t)(ts - j->ts0) / TAXA;

    double desde = agora - j->ini_janela;
    if (desde >= JITTER_JANELA_S * JITTER_JANELAS) {
        // Muito tempo sem pacotes (repouso, rede parada): história velha não vale
        j->cheias = 0;
        j->atual = -1;
        desde = JITTER_JANELA_S;
    }
    if (desde >= JITTER_JANELA_S) {
        j->atual = (j->atual + 1) % JITTER_JANELAS;
        if (j->cheias < JITTER_JANELAS)
            j->cheias++;
        j->tmin[j->atual] = j->tmax[j->atual] = transito;
        j->ini_janela = agora;
    } else {
        if (transito < j->tmin[j->atual]) j->tmin[j->atual] = transito;
        if (transito > j->tmax[j->atual]) j->tmax[j->atual] = transito;
    }

    double desejado = oscilacao_s(j) * 1000.0 + JITTER_FOLGA_MS;
    if (desejado < JITTER_ALVO_MIN) desejado = JITTER_ALVO_MIN;
    if (desejado > JITTER_ALVO_MAX) desejado = JITTER_ALVO_MAX;
    double dt = agora - j->t_alvo;
    j->t_alvo = agora;
    if (desejado >= j->alvo_ms) {
        j->alvo_ms = desejado; // rede piorou: sobe na hora
    } else {
        double desce = JITTER_DESCIDA_MS * (dt > 0 ? dt : 0);
        j->alvo_ms = j->alvo_ms - desce < desejado ? desejado : j->alvo_ms - desce;
    }
    return (int)(j->alvo_ms + 0.5);
}

int jitter_alvo_ms(const Jitter *j) {
    return (int)(j->alvo_ms + 0.5);
}

int jitter_oscilacao_ms(const Jitter *j) {
    return (int)(oscilacao_s(j) * 1000.0 + 0.5);
}
