/**
 * 14_imperium - „Imperium Przekładni”: strategia ekonomiczna o logistyce przez epoki (v1: Epoki I-II).
 *
 * Gracz buduje osadę na wyspie: drogi i tragarze (jak w Osadnikach), domy z potrzebami mieszkańców i targi,
 * łańcuchy produkcji, nauka z fizycznie dostarczanych tabliczek i ksiąg, terytorium, pory roku. Rywal AI gra
 * na drugiej wyspie tą samą ekonomią. Wejście w Epokę II po Kamiennym Kręgu; koniec wersji v1 - Uniwersytet.
 * Plan całej gry (sześć epok): doc/plan.md.
 *
 * MAPA PLIKÓW (katalogi = warstwy):
 *   rules/imp_defs.*      - wszystkie liczby: towary, budynki, receptury, technologie, klasy, epoki, pory roku
 *   model/world_state.h   - dane: Person, Building, Flag, Road, Order, ResourceNode, FieldPlot, FactionState
 *   world/                - symulacja (World, opis plików w imp_world.h), bez okna - testy: tests/imperium_tests.cpp
 *   ai/rival_ai.*         - komputerowy gracz (rywal, bot autoplay) - te same polecenia co gracz
 *   app/                  - grafika, wejście, HUD (ImperiumApp, opis plików w imp_app.h)
 *
 * Tryby: IMP_UITEST=1, IMP_AUTOPLAY=<s> + IMP_SPEED=<x>, IMP_OPEN=game|tech|economy|settings, IMP_SEED=<n>,
 * IMP_CAMERA=<odległość>.
 */
#include "app/imp_app.h"

int main() {
    imperium::ImperiumApp app;
    if (!app.initialize()) return 1;
    app.run();
    return 0;
}
