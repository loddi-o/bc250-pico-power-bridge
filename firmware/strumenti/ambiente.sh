# PS250 - percorsi comuni degli script (da includere con: . "$(dirname "$0")/ambiente.sh").
# Tutto quello che si scarica o si compila sta fuori dalla repo, in $PS250_CACHE.

FW="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PS250_CACHE="${PS250_CACHE:-$HOME/.cache/bc250-fw-build}"
TOOLCHAIN="$PS250_CACHE/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi"
SDK="$PS250_CACHE/pico-sdk-dlb"
PULITA="$PS250_CACHE/dlb-pulita"
PICOTOOL_DIR="$PS250_CACHE/picotool/picotool"
BUILD="$PS250_CACHE/build-ps250"

# Commit fissati (gli stessi della build Windows della 0.4.3, vedi BASE_DLB.txt)
SDK_TAG=2.2.0
TINYUSB_COMMIT=08f9855e3dc51291a8c30e2eeccab31f8f07d0a9   # TINYUSB_REF della CI di DS5-Linux-Bridge
OPUS_COMMIT=2d862ea14b233e5a3f3afaf74d96050691af3cd5      # sottomodulo lib/opus di DS5-Linux-Bridge
DLB_COMMIT=1e15ea2d47d302437580c3b13850ec937cbc1c88       # DS5-Linux-Bridge v2.3.0-beta.1
PICOTOOL_TAG=2.2.0                                         # versione richiesta dall'SDK 2.2.0
TOOLCHAIN_URL=https://developer.arm.com/-/media/Files/downloads/gnu/14.2.rel1/binrel/arm-gnu-toolchain-14.2.rel1-x86_64-arm-none-eabi.tar.xz

export PICO_SDK_PATH="$SDK" PICO_TOOLCHAIN_PATH="$TOOLCHAIN" picotool_DIR="$PICOTOOL_DIR"
export PATH="$TOOLCHAIN/bin:$PATH"

msg() { printf '[PS250] %s\n' "$*"; }
muori() { printf '[PS250] ERRORE: %s\n' "$*" >&2; exit 1; }
