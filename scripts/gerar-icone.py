#!/usr/bin/env python3
"""Ícone do app no PC: fundo transparente, contorno preto e pontas arredondadas.

Gera assets/logo/NXStream-icone.svg e os PNG. Cada tamanho pequeno é desenhado para os
pixels dele (barras e contorno em pixels inteiros): só reduzir o grande deixa a borda
serrilhada e borrada. Só traços simples, sem clipPath, que o Qt do KDE não aplica.
Precisa de rsvg-convert. Rodar na raiz do repositório.
"""
import math
import subprocess

PASTA = "assets/logo/"
VERMELHO, VERDE, PRETO = "#F0353D", "#2BD46A", "#000000"


def desenho(z):
    c = z / 2
    contorno = max(1, z * 0.024) if z < 128 else z * 0.024
    if z <= 48:
        contorno = max(1, round(contorno))
    anel = max(2, round(z * 0.092))
    barra = max(2, round(z * 0.084))
    raio = c - contorno - anel / 2
    folga = z * 0.018 if z > 48 else 0  # nos pequenos, os contornos do N e do anel se juntam
    canto = (raio - anel / 2 - 2 * contorno - folga - barra / 2) / math.sqrt(2)
    canto = math.floor(canto + barra / 2) - barra / 2  # bordas das barras em pixels inteiros
    vao = math.asin((anel / 2 + contorno + max(0.5, z * 0.012)) / raio)

    def ponto(a):
        return f"{c + raio * math.cos(a):.3f} {c + raio * math.sin(a):.3f}"

    def arco(meio):  # metade do anel, menos o vão, em volta do ângulo dado
        return f"M{ponto(meio - math.pi / 2 + vao)} A{raio:.3f} {raio:.3f} 0 0 1 {ponto(meio + math.pi / 2 - vao)}"

    a, b = f"{c - canto:g}", f"{c + canto:g}"
    partes = [
        (arco(math.radians(225)), VERMELHO, anel),
        (arco(math.radians(45)), VERDE, anel),
        (f"M{a} {b} V{a} L{b} {b} V{a}", VERMELHO, barra),
        (f"M{b} {a} L{a} {b}", VERDE, barra),
    ]
    linhas = []
    for d, cor, larg in partes:
        for cr, w in ((PRETO, larg + 2 * contorno), (cor, larg)):
            linhas.append(f'  <path d="{d}" fill="none" stroke="{cr}" stroke-width="{w:g}" '
                          'stroke-linecap="round" stroke-linejoin="round"/>')
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {z} {z}" width="{z}" height="{z}">\n'
            '  <!-- Gerado por scripts/gerar-icone.py. Não editar. -->\n' + "\n".join(linhas) + "\n</svg>\n")


with open(PASTA + "NXStream-icone.svg", "w") as f:
    f.write(desenho(1024))
for z in (16, 22, 24, 32, 48, 64, 128, 256, 512, 1024):
    subprocess.run(["rsvg-convert", "-w", str(z), "-h", str(z), "-o", f"{PASTA}NXStream-icone-{z}.png"],
                   input=desenho(z).encode(), check=True)
