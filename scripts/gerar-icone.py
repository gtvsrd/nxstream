#!/usr/bin/env python3
"""Ícone do app no PC: fundo transparente, contorno fino e escuro na cor oposta (verde em volta do vermelho e vice-versa) e pontas retas.

Gera assets/logo/NXStream-icone.svg e os PNG. Contra o serrilhado:
  - cada PNG é desenhado várias vezes maior e reduzido, com transição suave nas bordas;
  - nos tamanhos pequenos, as barras do N e o contorno ocupam pixels inteiros.
Só formas simples, sem clipPath, que o Qt do KDE não aplica.
Precisa de rsvg-convert e ffmpeg. Rodar na raiz do repositório.
"""
import math
import os
import subprocess
import tempfile

PASTA = "assets/logo/"
VERMELHO, VERDE = "#F0353D", "#2BD46A"
OPOSTA = {VERMELHO: "#0F6B34", VERDE: "#86141B"}  # borda: a outra cor, escura


def desenho(z):
    u = z / 100
    pequeno = z <= 64
    contorno = max(1, round(1.5 * u)) if pequeno else 1.5 * u
    anel = max(2, round(9.4 * u)) if pequeno else 9.4 * u
    barra = max(2, round(8 * u)) if pequeno else 8 * u
    raio = z / 2 - contorno - anel / 2 - (0 if pequeno else 1.1 * u)
    h = round(22 * u) if pequeno else 22 * u    # metade da largura e da altura do N
    hy = round(23 * u) if pequeno else 23 * u

    def arco(inicio, fim, sobra):
        a, b = math.radians(inicio) - sobra / raio, math.radians(fim) + sobra / raio
        p = [f"{raio * f(t):.3f}" for t in (a, b) for f in (math.cos, math.sin)]
        return f"M{p[0]} {p[1]} A{raio:.3f} {raio:.3f} 0 0 1 {p[2]} {p[3]}"

    # Diagonais do N e do X: retas y = ±m·x ± o
    m = (hy - barra / 2) / (h - barra / 2)
    o = barra / 2 * math.sqrt(1 + m * m)
    dentro, topo = h - barra, (hy - o) / m
    n = [(-h, -hy), (-topo, -hy), (dentro, m * dentro - o), (dentro, max(-hy, -m * dentro - o)), (topo, -hy), (h, -hy)]
    x = [(topo, -hy), (h, -hy), (h, o - m * h)]

    linhas = []
    for inicio, cor in ((144.6, VERMELHO), (-35.4, VERDE)):
        for cr, w, sobra in ((OPOSTA[cor], anel + 2 * contorno, contorno), (cor, anel, 0)):
            linhas.append(f'<path d="{arco(inicio, inicio + 158.3, sobra)}" fill="none" stroke="{cr}" stroke-width="{w:g}"/>')
    for meia, cor in ((n, VERMELHO), (x, VERDE)):
        pontos = " ".join(f"{a:.3f},{b:.3f}" for a, b in meia + [(-a, -b) for a, b in meia])
        linhas.append(f'<polygon points="{pontos}" fill="{OPOSTA[cor]}" stroke="{OPOSTA[cor]}" '
                      f'stroke-width="{2 * contorno:g}" stroke-linejoin="round"/>')
        linhas.append(f'<polygon points="{pontos}" fill="{cor}"/>')
    corpo = "\n".join("    " + linha for linha in linhas)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {z} {z}" width="{z}" height="{z}">\n'
            f'  <!-- Gerado por scripts/gerar-icone.py. Não editar. -->\n'
            f'  <g transform="translate({z / 2:g} {z / 2:g})">\n{corpo}\n  </g>\n</svg>\n')


with open(PASTA + "NXStream-icone.svg", "w") as f:
    f.write(desenho(1024))
with tempfile.TemporaryDirectory() as tmp:
    grande = os.path.join(tmp, "grande.png")
    for z in (16, 22, 24, 32, 48, 64, 128, 256, 512, 1024):
        vezes = 16 if z <= 256 else 4
        subprocess.run(["rsvg-convert", "-w", str(z * vezes), "-h", str(z * vezes), "-o", grande],
                       input=desenho(z).encode(), check=True)
        # area: média exata, nítida nos pequenos; bilinear: mistura também o vizinho, mais suave
        filtro = "area" if z <= 32 else "bilinear"
        # premultiply: sem ele, o preto dos pixels transparentes escurece a beirada
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", grande, "-vf",
                        f"format=gbrap16,premultiply=inplace=1,scale={z}:{z}:flags={filtro}+accurate_rnd+full_chroma_int,"
                        "unpremultiply=inplace=1,format=rgba",
                        f"{PASTA}NXStream-icone-{z}.png"], check=True)
