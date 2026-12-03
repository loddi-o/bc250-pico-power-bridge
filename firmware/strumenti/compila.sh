#!/usr/bin/env bash
# PS250 - compila il firmware e controlla che i percorsi critici restino quelli di DS5-Linux-Bridge.
#
#   firmware/strumenti/compila.sh                    # versione di CMakeLists.txt, data di adesso
#   firmware/strumenti/compila.sh --versione 0.5.1 --data "2026-12-05 21:00"
#   firmware/strumenti/compila.sh --senza-confronto  # salta il riferimento (piu' veloce)
#
# 1. test della logica sul PC (prova_logica.sh)
# 2. firmware in $PS250_CACHE/build-ps250/normale
# 3. DS5-Linux-Bridge pulito con le stesse opzioni, come riferimento
# 4. heap e confronto del codice macchina dei percorsi critici (confronta_codice.py)
# 5. immagini da pubblicare (artefatti.py) in $PS250_CACHE/build-ps250/rilascio
#
# Prima volta: strumenti/prepara_ambiente.sh
set -euo pipefail
. "$(dirname "$0")/ambiente.sh"

versione=""; data=""; confronto=1
while [ $# -gt 0 ]; do
    case "$1" in
        --versione) versione="$2"; shift 2 ;;
        --data) data="$2"; shift 2 ;;
        --senza-confronto) confronto=0; shift ;;
        *) muori "opzione sconosciuta: $1" ;;
    esac
done
[ -f "$FW/lib/opus/CMakeLists.txt" ] && [ -f "$SDK/pico_sdk_init.cmake" ] || muori "manca l'ambiente: lancia strumenti/prepara_ambiente.sh"

"$FW/strumenti/prova_logica.sh"

compila() {   # sorgente cartella [opzioni cmake...]
    local sorgente="$1" cartella="$2"; shift 2
    mkdir -p "$cartella"
    local log="$cartella/build.log"
    if ! cmake -S "$sorgente" -B "$cartella" -G Ninja -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="$(command -v python3)" \
            -DENABLE_WIFI_WOL=OFF -DENABLE_BATT_LED=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@" >"$log" 2>&1; then
        tail -30 "$log"; muori "configurazione fallita ($sorgente)"
    fi
    grep -h 'PS250:' "$log" | sed 's/^-- /       /' || true
    if ! cmake --build "$cartella" --target ds5-bridge >>"$log" 2>&1; then
        grep -E 'error|FAILED' "$log" | grep -v 'lib/opus' | head -40; muori "compilazione fallita: log in $log"
    fi
    grep -E 'warning:' "$log" | grep -v -E 'lib/opus|#warning' | sort -u | head -20 || true
    grep -h 'size guard' "$log" | tail -1 || true
}

normale="$BUILD/normale"
opzioni=()
[ -n "$versione" ] && opzioni+=("-DPS250_VERSIONE=$versione")
[ -n "$data" ] && opzioni+=("-DPS250_DATA=$data")
# la data si ricalcola a ogni configurazione: senza --data vale l'ora della build
[ -z "$data" ] && opzioni+=("-DPS250_DATA=")
msg "Compilo il firmware"
compila "$FW" "$normale" "${opzioni[@]}"
msg "OK: $normale/ds5-bridge.uf2"

if [ $confronto = 1 ]; then
    msg "Compilo il riferimento (DS5-Linux-Bridge v2.3.0-beta.1 pulito, WiFi spento)"
    compila "$PULITA" "$BUILD/riferimento" -DVERSION=dlb-v2.3.0-beta.1
    python3 "$FW/strumenti/confronta_codice.py" "$BUILD/riferimento/ds5-bridge.elf" "$normale/ds5-bridge.elf" \
        || muori "confronto del codice macchina: percorsi critici DIVERSI dal riferimento"
else
    python3 "$FW/strumenti/confronta_codice.py" --solo-heap "$normale/ds5-bridge.elf"
fi

if [ -f "$FW/strumenti/artefatti.py" ]; then
    python3 "$FW/strumenti/artefatti.py" --picotool "$PICOTOOL_DIR/picotool" --build "$normale" --uscita "$BUILD/rilascio"
fi
