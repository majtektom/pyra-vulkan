/**
 * 11_rpg - "Amulet doliny": gra RPG akcji z kamerą z trzeciej osoby.
 *
 * Bohater (model glTF hooded-blade) przemierza wyspę (teren z warstwami tekstur jak w 08_game), rozmawia
 * ze starszym wioski, walczy z goblinami (model glTF goblin) i odzyskuje amulet z obozu ich herszta.
 * Animacje dobierają się do ruchu: idle / chód / trucht / sprint z tempem zgranym z prędkością,
 * ciosy zsynchronizowane z momentem trafienia w symulacji, płynne przejścia (GltfAnimator z silnika).
 *
 * MAPA PLIKÓW - katalogi to warstwy, każda zależy tylko od warstw powyżej
 *   rules/rpg_defs.h      LICZBY: ruch, ataki, przeciwnicy, misja, kamera, nazwy klipów
 *   world/                SYMULACJA bez grafiki (klasa World, opis w rpg_world.h)
 *     world_core.cpp      -   rozmieszczenie wioski i obozu na terenie, krok symulacji, ruch, kolizje
 *     world_combat.cpp    -   ataki z momentem trafienia, obrażenia, AI goblinów
 *     world_quest.cpp     -   etapy obu misji (amulet, skład prochu), rozmowy, skrzynia
 *     world_nav.cpp       -   siatka A* (NavGrid z silnika) i podążanie trasą: gobliny i bot obchodzą domy i drzewa
 *     world_physics.cpp   -   fizyka (engine/physics): skrzynie i beczki, ragdolle pokonanych, proch i wybuchy, mikstury
 *   app/                  APLIKACJA (klasa RpgApp, opis w rpg_app.h): silnik, modele, kamera, HUD, dźwięk
 *   test/app_tests.cpp    RPG_UITEST=1 (test automatyczny) i RPG_AUTOPLAY=<s> (bot przechodzi misję)
 *
 * Elementy silnika: GltfSkinnedModel/Instance + GltfAnimator (object/gltf), spawnTerrainFromJson
 * (object/terrain/terrain_loader.h), applyTerrainLayers (tekstury terenu z reguł), StaticModel (drzewa, krzewy,
 * trawa z modeli 3DS / glTF), Engine::loadMap (niebo, ocean, mgła), MeshBuilder (wioska, obóz), GameSettingsWindow,
 * GuiMgr::addOverlay* (HUD), worldToScreen (znaczniki i paski nad głowami), AudioSystem (dźwięk 3D, muzyka).
 */
#include "app/rpg_app.h"

int main() {
    rpg::RpgApp app;
    if (!app.initialize()) return 1;
    app.run();
    return 0;
}
