#!/bin/sh
# Compila a libdatachannel (WebRTC) para o Linux em deps/linux.
#
# Mesmo commit do Switch (LDC_COMMIT em compilar-deps.sh) e os mesmos patches de
# compat/patches: quase todos só têm efeito com __SWITCH__, mas o do RTCP vale
# aqui também (sem ele a biblioteca descarta os NACKs e nada é recuperado). Usa o
# OpenSSL do sistema no lugar do mbedTLS. Usa os Makefiles das próprias bibliotecas: não precisa de cmake.
#
# Precisa de: git, python3, gcc, make, autoconf, automake, libtool, pkg-config, openssl
set -eu

RAIZ=$(cd "$(dirname "$0")/.." && pwd)
FONTES=$RAIZ/deps/fontes-linux
DESTINO=$RAIZ/deps/linux
LDC=$FONTES/libdatachannel
LDC_COMMIT=$(sed -n 's/^LDC_COMMIT=//p' "$RAIZ/scripts/compilar-deps.sh")
JOBS=$(nproc 2>/dev/null || echo 2)
LOGS=$FONTES/logs
mkdir -p "$LOGS" "$DESTINO/lib" "$DESTINO/include"

if [ "$(git -C "$LDC" rev-parse HEAD 2>/dev/null || true)" != "$LDC_COMMIT" ] || [ ! -f "$LDC/deps/libjuice/Makefile" ]; then
    echo "== Baixando a libdatachannel =="
    mkdir -p "$LDC"
    [ -d "$LDC/.git" ] || git init --quiet "$LDC"
    git -C "$LDC" fetch --quiet --depth 1 https://github.com/paullouisageneau/libdatachannel "$LDC_COMMIT"
    git -C "$LDC" checkout --quiet FETCH_HEAD
    git -C "$LDC" submodule update --quiet --init --depth 1 --jobs 4 \
        deps/libjuice deps/libsrtp deps/usrsctp deps/plog deps/json
fi

python3 "$RAIZ/compat/patches/aplicar.py" "$LDC"

# As três dependências são independentes: compilam ao mesmo tempo
cd "$LDC"
# usrsctp: o GCC atual tem avisos novos e o projeto usa -Werror. Configurada aqui
# com as mesmas opções do Makefile da libdatachannel, mas sem parar nos avisos.
compilar_usrsctp() {
    cd "$LDC/deps/usrsctp"
    ./bootstrap
    ./configure --enable-static --disable-programs --disable-debug --disable-inet --disable-inet6 \
        --disable-warnings-as-errors CFLAGS="-O2 -fPIC"
    make clean
    make -j"$JOBS"
    cp usrsctplib/.libs/libusrsctp.a "$LDC/"
}
OPCOES="NO_WEBSOCKET=1"
echo "== libusrsctp.a =="
(set -e; compilar_usrsctp) > "$LOGS/libusrsctp.a.log" 2>&1 &
PIDS="$!:libusrsctp.a"
for lib in libsrtp2.a libjuice.a; do
    echo "== $lib =="
    CFLAGS="-O2 -fPIC" make -j"$JOBS" $OPCOES "$lib" > "$LOGS/$lib.log" 2>&1 &
    PIDS="$PIDS $!:$lib"
done
falhou=0
for item in $PIDS; do
    wait "${item%%:*}" || { echo "FALHOU: ${item#*:} (ver $LOGS/${item#*:}.log)"; tail -25 "$LOGS/${item#*:}.log"; falhou=1; }
done
[ $falhou = 0 ] || exit 1

echo "== libdatachannel.a =="
make -j"$JOBS" $OPCOES libdatachannel.a > "$LOGS/libdatachannel.log" 2>&1 ||
    { grep -E 'error|erro' "$LOGS/libdatachannel.log" | head -20; exit 1; }

cp libdatachannel.a libusrsctp.a libsrtp2.a libjuice.a "$DESTINO/lib/"
cp -r include/rtc "$DESTINO/include/"
echo "== Pronto: $DESTINO =="
