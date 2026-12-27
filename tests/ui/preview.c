// Gera imagens das telas da interface no PC (para conferir o visual sem o Switch).
// Uso: make -C tests/ui FONTE=/caminho/fonte.ttf  -> tests/ui/saida/*.ppm
#include "ui/tela.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t px[UI_LARGURA * UI_ALTURA];

static void salvar(const char *nome) {
    char caminho[256];
    snprintf(caminho, sizeof caminho, "saida/%s.ppm", nome);
    FILE *f = fopen(caminho, "wb");
    fprintf(f, "P6\n%d %d\n255\n", UI_LARGURA, UI_ALTURA);
    for (int i = 0; i < UI_LARGURA * UI_ALTURA; i++) {
        unsigned char c[3] = {px[i] & 0xFF, (px[i] >> 8) & 0xFF, (px[i] >> 16) & 0xFF};
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}

static void exemplo_ajustes(UiAjustes *a, int sel, const char *rodape) {
    static const char *nomes[5] = {"Vibração", "Botões A/B e X/Y", "Zona morta dos analógicos", "Qualidade na TV",
                                    "Tamanho das capas"};
    static const char *valores[5] = {"Forte", "Pela posição", "10%", "720p", "Médias"};
    static const char *ajuda[4] = {
        "Força da vibração do controle durante o jogo.", "",
        "Ignora movimentos pequenos dos analógicos. Aumente se o personagem andar ou a câmera girar sozinhos (drift).",
        ""};
    memset(a, 0, sizeof *a);
    snprintf(a->titulo, sizeof a->titulo, "Configurações");
    snprintf(a->subtitulo, sizeof a->subtitulo, "Valem para o console e para a nuvem");
    a->total = 5;
    a->selecionado = sel;
    for (int i = 0; i < 5; i++) {
        snprintf(a->itens[i].nome, sizeof a->itens[i].nome, "%s", nomes[i]);
        snprintf(a->itens[i].valor, sizeof a->itens[i].valor, "%s", valores[i]);
    }
    snprintf(a->ajuda, sizeof a->ajuda, "%s", ajuda[sel]);
    snprintf(a->rodape, sizeof a->rodape, "%s", rodape);
}

int main(int argc, char **argv) {
    FILE *f = fopen(argc > 1 ? argv[1] : "", "rb");
    if (!f) { fprintf(stderr, "fonte?\n"); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *ttf = malloc(n); if (fread(ttf, 1, n, f) != (size_t)n) return 1; fclose(f);
    ui_definir_fonte(ttf);

    ui_definir_conta("Gamertag123");
    // Foto do perfil falsa (um rosto simples em cima de um degradê)
    static uint32_t foto[UI_FOTO * UI_FOTO];
    for (int j = 0; j < UI_FOTO; j++)
        for (int i = 0; i < UI_FOTO; i++) {
            float dx = i - 17.0f, dy = j - 13.0f, dy2 = j - 40.0f;
            uint32_t c = 0xFF000000u | (uint32_t)(0x60 + j * 3) << 16 | (uint32_t)(0x40 + j * 2) << 8 | 0x30;
            if (dx * dx + dy * dy < 49) c = 0xFF9CC4E8;              // cabeça
            if (dx * dx + dy2 * dy2 < 260) c = 0xFF2B8AD4;           // ombros
            foto[j * UI_FOTO + i] = c;
        }
    ui_definir_abas(0); // v0.14.1: abas em todas as telas (menos o login)
    ui_status("Conectando a XBOX", "Preparando o console",
              "Xbox Series X · em repouso · 6 s\nSe o console estava em repouso, ele acorda sem ligar a TV.",
              "B=Cancelar");
    ui_renderizar(px, UI_LARGURA, 0.0); salvar("1_status");

    ui_status("Reconectando a XBOX", "Nova tentativa em 2 s", "Tentativa 2 de 5", "B=Voltar para a lista");
    ui_renderizar(px, UI_LARGURA, 1.1); salvar("2_reconectando");

    ui_status("Conectando a XBOX", "O Xbox está desligado",
              "Ligue o console pelo botão: o NXStream conecta sozinho quando ele ligar (12 s).\n"
              "Para ligar de longe: Configurações > Geral > Opções de energia > Suspensão.",
              "B=Voltar para a lista|+=Fechar");
    ui_renderizar(px, UI_LARGURA, 0.3); salvar("11_ligue_o_xbox");

    ui_definir_abas(1);
    ui_status("Abrindo Hades II", "Na fila para jogar", "Xbox Cloud Gaming · 48 s\nEspera estimada: 9 min", "B=Cancelar");
    ui_renderizar(px, UI_LARGURA, 0.7); salvar("12_fila_nuvem");

    ui_status("Voltando para Gears of War: E-Day", "O Switch está sem internet",
              "Assim que a internet voltar, o app tenta voltar ao jogo na nuvem.\nSem conexão há 1 min 07 s",
              "B=Voltar para a lista|+=Fechar");
    ui_renderizar(px, UI_LARGURA, 0.4); salvar("13_sem_internet");
    ui_definir_abas(-1);

    ui_definir_conta(NULL); // no login ainda não há conta (nem abas)
    ui_codigo(NULL, "microsoft.com/link", "ABCD1234", "Aguardando login · o código expira em 14:32",
              "A=Abrir a página no Switch|+=Fechar");
    ui_renderizar(px, UI_LARGURA, 0.5); salvar("3_codigo");
    ui_definir_conta("Gamertag123");

    ui_mensagem(UI_ERRO, "Não foi possível abrir a sessão.",
                "xapi: criar sessao respondeu HTTP 503: {\"code\":\"ServiceUnavailable\"} Confira se o console "
                "está ligado ou em repouso e conectado à internet.",
                "A=Tentar de novo|B=Voltar para a lista|+=Fechar");
    ui_definir_abas(0);
    ui_renderizar(px, UI_LARGURA, 0); salvar("4_erro");
    ui_definir_abas(-1);

    ui_mensagem(UI_AVISO, "Sair da conta?", "Na próxima vez será preciso fazer login de novo.",
                "A=Sair da conta|B=Cancelar");
    ui_renderizar(px, UI_LARGURA, 0); salvar("5_aviso");

    UiItem itens[2] = {{"XBOX", "Xbox Series X · Em repouso", 2}, {"Sala", "Xbox One S · Desligado", 0}};
    ui_definir_abas(0);
    ui_definir_foto(foto);
    ui_lista("Seus consoles", "Conectado como Gamertag123", itens, 2, 0, NULL,
             "A=Conectar|Y=Atualizar|X=Sair da conta|-=Diagnóstico|+=Fechar");
    ui_renderizar(px, UI_LARGURA, 0); salvar("6_lista");

    ui_lista("Seus consoles", "Conectado como Gamertag123", NULL, 0, 0,
             "Nenhum console encontrado nesta conta.\nNo Xbox, ative em: Configurações > Dispositivos e conexões > "
             "Recursos remotos > Habilitar recursos remotos.",
             "Y=Atualizar|X=Sair da conta|+=Fechar");
    ui_renderizar(px, UI_LARGURA, 0); salvar("7_lista_vazia");

    // xCloud (fase X3): faixa de recentes + grade de capas (capas falsas)
    {
        static uint32_t capas[8][UI_CAPA_L * UI_CAPA_A];
        const uint32_t cores[8][2] = {{0xFF2A4A8A, 0xFF101828}, {0xFF2050C0, 0xFF0A1530}, {0xFF309040, 0xFF0A2010},
                                      {0xFF8040A0, 0xFF200A30}, {0xFF20A0D0, 0xFF082030}, {0xFFC06030, 0xFF301008},
                                      {0xFF3070E0, 0xFF101C40}, {0xFF608060, 0xFF101810}};
        for (int k = 0; k < 8; k++)
            for (int j = 0; j < UI_CAPA_A; j++)
                for (int i = 0; i < UI_CAPA_L; i++) {
                    float t = (float)j / UI_CAPA_A;
                    uint32_t a = cores[k][0], c = cores[k][1], r = 0xFF000000u;
                    for (int sh = 0; sh < 24; sh += 8) {
                        int va = (a >> sh) & 0xFF, vc = (c >> sh) & 0xFF;
                        r |= (uint32_t)(va + (vc - va) * t) << sh;
                    }
                    if ((i / 20 + j / 20) % 5 == 0) r = (r & 0xFF000000u) | ((r & 0xFEFEFE) >> 1);
                    capas[k][j * UI_CAPA_L + i] = r;
                }
        // Capa de verdade (JPEG 180x270 do catálogo), reduzida para 140x210
        uint32_t *real = NULL;
        FILE *fj = fopen("capa_teste.jpg", "rb");
        if (fj) {
            static unsigned char jpg[200000];
            size_t nj = fread(jpg, 1, sizeof jpg, fj);
            fclose(fj);
            real = ui_decodificar_capa(jpg, nj, UI_CAPA_L, UI_CAPA_A);
        }
        static const char *nomes[] = {"Gears Tactics", "FINAL FANTASY VII REMAKE INTERGRADE", "Minecraft Dungeons II",
                                      "Balatro", "Minecraft Dungeons", "Forza Horizon 5", "Hollow Knight", "Hades II",
                                      "A Plague Tale: Requiem", "Age of Empires IV", "Among Us", "Ara: History Untold",
                                      "Avowed", "Back 4 Blood"};
        UiNuvem n;
        memset(&n, 0, sizeof n);
        static const char *cats[] = {"Todos", "Adicionados recentemente", "Ação e aventura", "Tiro", "RPG", "Simulação",
                                     "Plataforma", "Família e crianças", "Estratégia", "Corrida e voo", "Esportes",
                                     "Luta", "Clássicos", "Outros"};
        n.n_filtros = 14;
        for (int i = 0; i < 14; i++) snprintf(n.filtros[i], sizeof n.filtros[i], "%s", cats[i]);
        n.clip_topo = 136;
        n.clip_base = 592;
        snprintf(n.rotulos[0].texto, sizeof n.rotulos[0].texto, "Jogados recentemente");
        n.rotulos[0].y = 136;
        snprintf(n.rotulos[1].texto, sizeof n.rotulos[1].texto, "Todos os jogos (622)");
        n.rotulos[1].y = 404;
        n.n_rotulos = 2;
        for (int i = 0; i < 7; i++) {
            UiCartao *c = &n.cartoes[n.n_cartoes++];
            c->x = 102 + i * 156; c->y = 172;
            snprintf(c->nome, sizeof c->nome, "%s", nomes[i]);
            c->capa = i == 5 ? NULL : (i == 1 && real) ? real : capas[i % 8];
            c->selecionado = i == 1;
        }
        for (int i = 0; i < 7; i++) {
            UiCartao *c = &n.cartoes[n.n_cartoes++];
            c->x = 102 + i * 156; c->y = 440;
            snprintf(c->nome, sizeof c->nome, "%s", nomes[7 + i]);
            c->capa = i == 3 ? NULL : capas[(i + 3) % 8];
        }
        snprintf(n.nome, sizeof n.nome, "FINAL FANTASY VII REMAKE INTERGRADE");
        snprintf(n.info, sizeof n.info, "Square Enix · jogado recentemente");
        ui_definir_abas(1);
        ui_nuvem(&n, "A=Jogar|X=Detalhes|Y=Buscar|-=Atualizar|+=Fechar");
        ui_definir_foto(foto);
        ui_renderizar(px, UI_LARGURA, 0); salvar("10_nuvem");
        // A barra não cabe inteira: o escolhido e os vizinhos aparecem, nas três entradas
        n.filtro_sel = 7; ui_nuvem(&n, "A=Jogar|X=Detalhes|Y=Buscar|B=Todos|-=Atualizar|+=Fechar");
        ui_definir_entrada(UI_CONTROLE); ui_renderizar(px, UI_LARGURA, 0); salvar("17_nuvem_meio");
        n.filtro_sel = 13; ui_nuvem(&n, "A=Jogar|X=Detalhes|Y=Buscar|B=Todos|-=Atualizar|+=Fechar");
        ui_definir_entrada(UI_TECLADO); ui_renderizar(px, UI_LARGURA, 0); salvar("18_nuvem_fim");
        ui_definir_entrada(UI_SWITCH);
        // Aba Configurações (v0.16.1)
        UiAjustes aj;
        exemplo_ajustes(&aj, 2, "A=Mudar|+=Fechar");
        ui_definir_abas(2);
        ui_ajustes(&aj);
        ui_renderizar(px, UI_LARGURA, 0); salvar("14_configuracoes");
        // Aba Perfil (v0.16.1)
        static UiPerfil pf;
        memset(&pf, 0, sizeof pf);
        snprintf(pf.gamertag, sizeof pf.gamertag, "Gamertag123");
        snprintf(pf.gamerscore, sizeof pf.gamerscore, "12.345");
        snprintf(pf.info[0][0], sizeof pf.info[0][0], "Xbox Cloud Gaming");
        snprintf(pf.info[0][1], sizeof pf.info[0][1], "Liberado · 620 jogos para você");
        snprintf(pf.info[1][0], sizeof pf.info[1][0], "Servidor da nuvem");
        snprintf(pf.info[1][1], sizeof pf.info[1][1], "Brasil Sul");
        snprintf(pf.rotulo, sizeof pf.rotulo, "Jogados recentemente na nuvem · Forza Horizon 5");
        for (int i = 0; i < 6; i++) {
            UiCartao *c = &pf.cartoes[pf.n_cartoes++];
            snprintf(c->nome, sizeof c->nome, "%s", nomes[i]);
            c->capa = i == 2 ? NULL : capas[i % 8];
            c->selecionado = i == 1;
        }
        uint32_t *fg = malloc(UI_FOTO_GRANDE * UI_FOTO_GRANDE * 4);
        for (int j = 0; j < UI_FOTO_GRANDE; j++)
            for (int i = 0; i < UI_FOTO_GRANDE; i++)
                fg[j * UI_FOTO_GRANDE + i] = foto[(j * UI_FOTO / UI_FOTO_GRANDE) * UI_FOTO + i * UI_FOTO / UI_FOTO_GRANDE];
        ui_definir_foto_grande(fg);
        ui_definir_abas(3);
        ui_perfil(&pf, "A=Jogar|X=Sair da conta|+=Fechar");
        ui_renderizar(px, UI_LARGURA, 0); salvar("16_perfil");
        ui_definir_foto_grande(NULL);
        free(fg);
        ui_definir_foto(NULL);
        ui_definir_abas(-1);
        free(real);
    }
    // Menu por cima do vídeo: fundo simulando um quadro do jogo com o véu escuro
    for (int i = 0; i < UI_LARGURA * UI_ALTURA; i++) {
        int x = i % UI_LARGURA, y = i / UI_LARGURA;
        px[i] = 0xFF000000u | ((uint32_t)(40 + y / 12) << 16) | ((uint32_t)(30 + x / 20) << 8) | (uint32_t)(20 + x / 40);
    }
    uint32_t *fundo_jogo = malloc((size_t)UI_LARGURA * UI_ALTURA * 4);
    memcpy(fundo_jogo, px, (size_t)UI_LARGURA * UI_ALTURA * 4);
    const char *opcoes[] = {"Voltar ao jogo", "Botão Xbox (guia)", "Mostrar estatísticas", "Configurações",
                           "Desconectar", "Fechar o NXStream"};
    ui_menu_video(px, UI_LARGURA, "NXStream", "XBOX · conectado há 12 min", opcoes, 6, 0, "A=Escolher|B=Voltar");
    salvar("8_menu_video");
    memcpy(px, fundo_jogo, (size_t)UI_LARGURA * UI_ALTURA * 4);
    {
        UiAjustes aj;
        exemplo_ajustes(&aj, 0, "A=Mudar|B=Voltar ao menu");
        ui_ajustes_cartao(px, UI_LARGURA, &aj);
        salvar("15_configuracoes_jogo");
    }
    free(fundo_jogo);

    // Estatísticas por cima do vídeo
    for (int i = 0; i < UI_LARGURA * UI_ALTURA; i++) {
        int x = i % UI_LARGURA, y = i / UI_LARGURA;
        px[i] = 0xFF000000u | ((uint32_t)(40 + y / 12) << 16) | ((uint32_t)(30 + x / 20) << 8) | (uint32_t)(20 + x / 40);
    }
    UiEstatisticas st = {0};
    snprintf(st.console, sizeof st.console, "XBOX");
    st.conectado_s = 754; st.largura = 1280; st.altura = 720; st.fps = 60; st.fps_decod = 60; st.mbps = 5.4f;
    st.decod_ms = 2.1f; st.decod_ms_max = 2.7f; st.hardware = true; st.pulados = 43; st.repetidos = 54;
    st.audio_ativo = true; st.audio_fila_ms = 40; st.keepalive_status = 200; st.keepalive_ha_s = 12;
    st.hist_total = 60;
    st.rede_pacotes = 331982; st.rede_faltaram = 72; st.rede_recuperados = 67;
    for (int i = 0; i < 60; i++) st.hist_mbps[i] = 4.5f + 1.5f * (float)((i * 37 % 11) / 10.0) + (i > 40 ? 1.2f : 0);
    ui_estatisticas_video(px, UI_LARGURA, &st);
    salvar("9_estatisticas");
    return 0;
}
