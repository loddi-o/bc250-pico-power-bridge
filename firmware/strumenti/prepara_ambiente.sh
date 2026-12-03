#!/usr/bin/env bash
# PS250 - prepara l'ambiente di compilazione su Linux (una volta sola; rilanciarlo non rifà niente).
#
#   firmware/strumenti/prepara_ambiente.sh
#
# Servono git, cmake, ninja, g++ e python3. Scarica in $PS250_CACHE (predefinito ~/.cache/bc250-fw-build):
#   - Arm GNU toolchain 14.2.rel1;
#   - pico-sdk 2.2.0 con TinyUSB al commit della CI di DS5-Linux-Bridge;
#   - opus in firmware/lib/opus;
#   - DS5-Linux-Bridge v2.3.0-beta.1 pulito, il riferimento per heap e codice macchina;
#   - picotool, compilato senza USB (serve solo a costruire .uf2 e immagini).
set -euo pipefail
. "$(dirname "$0")/ambiente.sh"

for c in git cmake ninja g++ python3 curl tar; do command -v $c >/dev/null || muori "manca $c"; done
mkdir -p "$PS250_CACHE"

if [ ! -x "$TOOLCHAIN/bin/arm-none-eabi-gcc" ]; then
    msg "Scarico la toolchain Arm 14.2.rel1"
    curl -fL --progress-bar "$TOOLCHAIN_URL" | tar -xJ -C "$PS250_CACHE"
fi

if [ ! -f "$SDK/pico_sdk_init.cmake" ]; then
    msg "Scarico pico-sdk $SDK_TAG"
    git clone -q --depth 1 --branch "$SDK_TAG" https://github.com/raspberrypi/pico-sdk.git "$SDK"
    git -C "$SDK" submodule update -q --init --depth 50 lib/tinyusb lib/btstack lib/cyw43-driver lib/lwip lib/mbedtls
fi
if [ "$(git -C "$SDK/lib/tinyusb" rev-parse HEAD)" != "$TINYUSB_COMMIT" ]; then
    git -C "$SDK/lib/tinyusb" fetch -q --depth 50 origin "$TINYUSB_COMMIT"
    git -C "$SDK/lib/tinyusb" checkout -q --detach "$TINYUSB_COMMIT"
fi
msg "pico-sdk $SDK_TAG, TinyUSB ${TINYUSB_COMMIT:0:8}"

prendi_opus() {   # $1 = cartella di destinazione
    [ -f "$1/CMakeLists.txt" ] && return
    msg "Scarico opus ${OPUS_COMMIT:0:8} in $1"
    rm -rf "$1"; mkdir -p "$1"
    git -C "$1" init -q
    git -C "$1" fetch -q --depth 1 https://github.com/xiph/opus "$OPUS_COMMIT"
    git -C "$1" checkout -q FETCH_HEAD
}
prendi_opus "$FW/lib/opus"

if [ ! -f "$PULITA/CMakeLists.txt" ]; then
    msg "Scarico DS5-Linux-Bridge pulito (${DLB_COMMIT:0:7}) come riferimento"
    git clone -q https://github.com/kungaa/ds5-linux-bridge.git "$PULITA"
    git -C "$PULITA" checkout -q "$DLB_COMMIT"
fi
prendi_opus "$PULITA/lib/opus"

if [ ! -x "$PICOTOOL_DIR/picotool" ]; then
    msg "Compilo picotool $PICOTOOL_TAG (senza USB)"
    rm -rf "$PS250_CACHE/picotool-src" "$PS250_CACHE/picotool-build"
    git clone -q --depth 1 --branch "$PICOTOOL_TAG" https://github.com/raspberrypi/picotool.git "$PS250_CACHE/picotool-src"
    cmake -S "$PS250_CACHE/picotool-src" -B "$PS250_CACHE/picotool-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DPICOTOOL_NO_LIBUSB=1 -DPICOTOOL_FLAT_INSTALL=1 -DCMAKE_INSTALL_PREFIX="$PS250_CACHE/picotool" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 >/dev/null
    cmake --build "$PS250_CACHE/picotool-build" >/dev/null
    cmake --install "$PS250_CACHE/picotool-build" >/dev/null
fi
msg "Ambiente pronto in $PS250_CACHE"
