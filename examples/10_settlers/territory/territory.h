#pragma once
/**
 * territory.h - terytorium frakcji (klasa Territory).
 *
 *   territory.cpp         - kto jest właścicielem punktu (mapa właścicieli + dokładne liczenie przy granicy)
 *                           i słupki granic (grafika),
 *   territory_capture.cpp - skutki zmiany granic: pożar budynków na przejętym terenie, przejęcie dróg
 *                           i flag poprzedniego właściciela, łup dla zdobywcy.
 *
 * Źródłem terytorium są ukończone zamki i wieże (BuildingDef::territoryRadius). Dane świata (budynki, flagi,
 * drogi, jednostki) należą do World - Territory czyta je i zmienia przez referencję (jest "friend" World),
 * tak jak Transport i AiPlanner. Reszta gry pyta przez World::territoryOwnerAt / isInTerritory.
 */
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "rules/settlers_defs.h"

namespace engine3d {
class Entity;
}

namespace settlers {

using engine3d::Vec3;
class World;

class Territory {
public:
    explicit Territory(World& world) : w_(world) {}

    // --- Zapytania ---
    // Właściciel terenu w punkcie (-1 = ziemia niczyja). Spośród zamków i wież, w których zasięgu leży punkt,
    // wygrywa ten, w którego zasięgu punkt leży najgłębiej - granica wypada w środku pasa nakładania się.
    [[nodiscard]] int ownerAt(const Vec3& p) const;
    // To samo liczone bez mapy właścicieli (pełny przegląd źródeł) - do testu zgodności z ownerAt.
    [[nodiscard]] int ownerExact(const Vec3& p) const;
    // Czy punkt należy do frakcji. margin > 0: cały krąg o tym promieniu musi należeć do frakcji,
    // margin < 0: wystarczy dowolny jego fragment.
    [[nodiscard]] bool contains(int faction, const Vec3& p, float margin = 0.0f) const;

    // --- Zmiany ---
    // Zamek / wieża powstał, padł albo zmienił właściciela: przy najbliższym kroku symulacji skutki dla gry,
    // mapa właścicieli przeliczy się przy pierwszym zapytaniu.
    void markChanged() {
        changed_ = true;
        gridDirty_ = true;
    }
    // Tylko grafika (odkryto teren - granice wroga widać na odkrytym obszarze).
    void markMeshDirty() { meshDirty_ = true; }

    // --- Cykl świata ---
    void createEntities();   // encje słupków granic (raz, przy tworzeniu świata)
    void simulate();         // World::simulate: skutki zmiany granic od razu
    void present();          // World::present: słupki granic, gdy trzeba
    void rebuildAll();       // nowa gra / wczytanie: skutki i słupki od razu

private:
    // Źródło terytorium: zamek albo wieża (ukończone).
    struct Source {
        Vec3 pos;
        float radius;
        int faction;
    };
    // Łup z przejętego terenu: towary, które zdobywca zastaje w danym miejscu (gruz, zapasy budynku).
    struct LootPile {
        int faction = -1;   // kto przejął teren
        Vec3 pos{};
        std::vector<CarryType> goods;
    };

    void rebuildGrid() const;
    void rebuildMesh();
    void applyChanges();
    void burnBuildingsOnLostLand(std::vector<LootPile>& loot);
    void takeOverRoadsOnLostLand();
    void dropLoot(const std::vector<LootPile>& loot);

    World& w_;
    // Mapa właścicieli (komórki kFowSize^2 po 4 j.) i lista źródeł - przeliczane leniwie po zmianie.
    // ownerAt czyta komórkę; w komórkach granicznych liczy dokładnie (wynik identyczny jak pełny przegląd).
    mutable std::vector<Source> sources_;
    mutable std::vector<int8_t> grid_;
    mutable bool gridDirty_ = true;
    bool changed_ = true;     // granice się zmieniły - skutki dla gry (pożary, drogi, łup) do wykonania
    bool meshDirty_ = true;   // słupki granic do przebudowy (present)
    engine3d::Entity* entities_[kFactionCount]{};   // słupki granic, jedna siatka na frakcję
};

} // namespace settlers
