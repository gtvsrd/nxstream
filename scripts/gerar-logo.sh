#!/bin/sh
# Gera, a partir dos SVG em assets/logo, tudo o que usa o logo:
#   - os PNG (logo de 32 a 1024 px, ícone do PC de 256 a 1024 px)
#   - icon.jpg (ícone do .nro: 256x256; JPEG não tem transparência, por isso o fundo preto)
#   - source/ui/logo_png.h (o NXStream-logo-512.png embutido no app; as telas
#     desenham ESSE arquivo, reduzido para o tamanho de cada lugar)
# Precisa de rsvg-convert e python3 com Pillow. Rodar na raiz do repositório
# sempre que o desenho do logo mudar.
set -e
cd "$(dirname "$0")/.."
L=assets/logo
for s in 128 256 512 1024; do rsvg-convert -w $s -h $s $L/NXStream-logo.svg -o $L/NXStream-logo-$s.png; done
for s in 32 48 64; do rsvg-convert -w $s -h $s $L/NXStream-logo-pequeno.svg -o $L/NXStream-logo-$s.png; done
for s in 256 512 1024; do rsvg-convert -w $s -h $s $L/NXStream-icone.svg -o $L/NXStream-icone-$s.png; done
TMP=$(mktemp)
trap 'rm -f "$TMP"' EXIT
rsvg-convert -w 256 -h 256 $L/NXStream-icone-switch.svg -o "$TMP"
python3 - "$TMP" <<'PY'
import sys
from PIL import Image
Image.open(sys.argv[1]).convert('RGB').save('icon.jpg', quality=100, subsampling=0, optimize=True)
dados = open('assets/logo/NXStream-logo-512.png', 'rb').read()
with open('source/ui/logo_png.h', 'w') as f:
    f.write('// Gerado por scripts/gerar-logo.sh a partir de assets/logo/NXStream-logo-512.png. Não editar.\n')
    f.write('static const unsigned char LOGO_PNG[%d] = {\n' % len(dados))
    for i in range(0, len(dados), 20):
        f.write(''.join('%d,' % b for b in dados[i:i+20]) + '\n')
    f.write('};\n')
print('logo_png.h:', len(dados), 'bytes')
PY
