#!/usr/bin/env bash
# PS250 - test della logica pura del firmware sul PC.
#
#   firmware/strumenti/prova_logica.sh
#
# Compila con g++ i moduli di src/ps250 che non toccano l'hardware insieme a
# ps250_test/test_logica.cpp, e li esegue.
set -euo pipefail
. "$(dirname "$0")/ambiente.sh"

src="$FW/src/ps250"
moduli=(tasto alimentazione led_effetti combo_pad conta_click politiche caricamento)
[ -f "$src/modalita_audio.cpp" ] && moduli+=(modalita_audio)
file=(); for m in "${moduli[@]}"; do file+=("$src/$m.cpp"); done
mkdir -p "$BUILD"
msg "Compilo i test della logica"
g++ -std=c++17 -Wall -Wextra -Werror -DPB_TEST_HOST -I"$src" "$FW/ps250_test/test_logica.cpp" "${file[@]}" -o "$BUILD/test_logica"
"$BUILD/test_logica"
