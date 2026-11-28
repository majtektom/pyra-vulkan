/**
 * 10_settlers - strategia ekonomiczno-wojenna w stylu klasycznych "Osadników".
 *
 * Gracz rozbudowuje osadę (drwal, kamieniarz, farma, domy, koszary, wieże),
 * osadnicy samodzielnie budują i pracują, a wojsko walczy z komputerowym przeciwnikiem.
 * Celem jest zniszczenie wrogiego zamku.
 *
 * MAPA PLIKÓW (od czego zacząć czytanie) - katalogi to warstwy, każda zależy tylko od warstw powyżej
 * ------------------------------------------------------------------------------------------------
 *   model/       DANE (bez silnika i grafiki)
 *     world_state.h          - obiekty gry: Unit, Building, Flag, Road, TransportOrder, FactionState, MsgKind
 *     slot_ref.h             - Ref<T>: odwołanie indeks + generacja (silnikowe core/slot_ref.h)
 *   rules/       REGUŁY (biblioteka settlers_rules - gra + testy bez okna w tests/)
 *     settlers_defs.h/.cpp   - typy i balans: budynki, jednostki, towary, stałe, salvageOf
 *     production_planner.*   - który budynek brakuje w łańcuchu produkcji; economy_snapshot.h - obraz gospodarki
 *     ai_economy_rules.h     - polityka gospodarcza AI w tabelach (proporcje, progi)
 *     stock_ledger.h         - księgowanie zapasów (silnikowe StockView/StockLedger), storeRoom/isStore
 *     building_repair.h      - reguły napraw
 *   world/       SYMULACJA - klasa World (opis w settlers_world.h)
 *     world_create / world_entities / world_queries / world_movement / world_update (krok symulacji, budynki)
 *     world_jobs (ludność, prace) / world_economy / world_logistics (zapotrzebowanie, flagi)
 *     world_settlers (automat osadnika) / world_combat / world_roads / world_fog / world_save
 *     unit_crowd.*           - tłum: adapter do silnikowego Crowd (rozpychanie solverem fizyki, szukanie w pobliżu)
 *   logistics/   TRANSPORT - klasa Transport: trasy po drogach, finansowanie zleceń, przydział i automat tragarza
 *   territory/   TERYTORIUM - klasa Territory: właściciel terenu, słupki granic, pożar, przejęcie dróg, łup
 *   ai/          KOMPUTEROWY PRZECIWNIK - AiPlanner: koordynacja, ai_economy / ai_placement / ai_military
 *   app/         APLIKACJA - klasa SettlersApp (opis w settlers_app.h): wejście, HUD, menu, dźwięk, zapis
 *     settlers_assets.*      - proceduralne modele 3D (MeshBuilder) i materiały
 *     app_autoplay.cpp       - tryb SETTLERS_AUTOPLAY (AI gra za obie strony)
 *     game_stats.* / stats_panel.* / economy_panel.h - statystyki F2 i okno gospodarki I
 *   test/        TESTY UI - app_tests.cpp (scenariusz SETTLERS_UITEST), tests_economy / tests_military /
 *                tests_systems; world_test_access.h - jedyne wejście testów do wnętrza World i AiPlanner
 *
 * Include zawsze z katalogiem warstwy: #include "rules/settlers_defs.h".
 *
 * Przepływ jednej klatki (simulate -> present) krok po kroku: doc/32_settlers_przeplyw_klatki.md.
 *
 * Elementy silnika użyte w przykładzie:
 *  - RtsCameraController (kamera strategiczna), screenPointToRay / worldToScreen (picking),
 *  - Terrain::raycast + Terrain::setHeightmap (proceduralny teren z warstwami tekstur),
 *  - NavGrid (A*, obszary dostępności), MeshBuilder (proceduralne modele low-poly),
 *  - GuiMgr::addOverlayRect (HUD, paski życia, minimapa, ramka zaznaczenia),
 *  - AudioSystem (efekty 3D, muzyka), SkydomeRenderer, OceanRenderer, cienie, PBR.
 */
#include "app/settlers_app.h"

int main() {
    settlers::SettlersApp app;
    if (!app.initialize()) {
        return 1;
    }
    app.run();
    return 0;
}
