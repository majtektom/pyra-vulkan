#!/usr/bin/env bash
# Trening profilu PGO (optymalizacja z profilu) - uruchamia typowe scenariusze na binarkach zbudowanych z
# -DENGINE3D_PGO=generate. Każdy program zapisuje przy WYJŚCIU liczniki (pliki .gcda w ENGINE3D_PGO_DIR), więc
# scenariusze muszą kończyć się same - program zabity sygnałem (timeout) nie zapisze nic.
#
# Pełna procedura (katalog budowania build-pgo, binarki w build-pgo/bin):
#   cmake -S . -B build-pgo -DCMAKE_BUILD_TYPE=Release -DENGINE3D_LTO=ON -DENGINE3D_PGO=generate \
#         -DENGINE3D_OUTPUT_DIR=$PWD/build-pgo/bin
#   cmake --build build-pgo -j
#   tools/pgo_train.sh build-pgo/bin
#   cmake -S . -B build-pgo -DENGINE3D_PGO=use     # ten sam katalog - nazwy plików profilu zależą od ścieżek obiektów
#   cmake --build build-pgo -j
#
# Uruchamiać z katalogu głównego repo (ścieżki assets/ są względne). Trwa kilka minut; okna gier się otwierają.
set -uo pipefail

BIN=${1:?Podaj katalog binarek, np. build-pgo/bin}
run() {
    echo "== $*"
    "$@" > /dev/null 2>&1 || echo "   (kod wyjścia $?)"
}

# Osadnicy: AI za obie strony (symulacja, tłum, render setek modeli), też z tłumem 800 osadników.
run env SETTLERS_AUTOPLAY=300 SETTLERS_SPEED=8 SETTLERS_NOVSYNC=1 SETTLERS_SEED=3 "$BIN/10_settlers_example"
run env SETTLERS_AUTOPLAY=120 SETTLERS_SPEED=4 SETTLERS_NOVSYNC=1 SETTLERS_STRESS=800 SETTLERS_SEED=11 "$BIN/10_settlers_example"
# RPG: bot przechodzi misję (animacje glTF, kontroler postaci, ragdolle).
run env RPG_AUTOPLAY=120 RPG_SPEED=2 "$BIN/11_rpg_example"
# Fizyka: scenariusz testowy placu zabaw i testy silnika fizyki (stosy, ściany, przeguby, pojazdy).
run env PHYS_TEST=1 "$BIN/12_physics_example"
run "$BIN/physics_tests"
# Kosmos: lot z misją (efemeryda, planista, teren planet) i testy symulacji.
run env SPACE_TEST=1 "$BIN/13_space_example"
run env SPACE_TESTS_ONLY=autopilot "$BIN/space_tests"

echo "Profil gotowy - teraz: cmake -S . -B <katalog> -DENGINE3D_PGO=use && cmake --build <katalog> -j"
