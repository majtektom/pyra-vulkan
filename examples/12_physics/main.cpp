/**
 * 12_physics - plac zabaw własnego silnika fizyki z debugerem fizyki.
 *
 * Opis sceny, sterowania i plików: physics_demo.h.
 * Tryby: PHYS_TEST=1 - scenariusz testowy (strzał, chwyt, rzut, wybuch, CCD, postać, debuger, reset),
 *        PHYS_DEBUG=1..3 - start z debugerem fizyki, PHYS_KEEP=1 - po teście okno zostaje otwarte.
 * Uruchamiać z katalogu głównego repo: ./bin/12_physics_example
 */
#include "physics_demo.h"

int main() {
    physdemo::PhysicsDemo demo;
    if (!demo.initialize()) return 1;
    demo.run();
    return 0;
}
