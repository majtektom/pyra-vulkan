#pragma once
/**
 * imp_world.h - symulacja gry (klasa World), bez okna, grafiki i wejścia.
 *
 * MAPA PLIKÓW (world/):
 *   world_map.cpp         - generator mapy: wyspy, wysokości, lasy, skały, złoża; zapytania o teren
 *   world_build.cpp       - polecenia gracza i AI: stawianie budynków, flag, dróg, poletek, rozbiórka
 *   world_roads.cpp       - siatka zajętości, A* dróg po komórkach, sieci (składowe grafu), trasy po drogach
 *   world_transport.cpp   - zlecenia z rezerwacją, pula tragarzy, automat tragarza (jak 10_settlers)
 *   world_production.cpp  - budowa, robotnicy, warsztaty, zbieracze, leśniczy, farmy z poletkami
 *   world_population.cpp  - domy, targi, potrzeby, wzrost, awans Chata -> Kamienica
 *   world_science.cpp     - nauka, technologie, kultura, terytorium, epoki
 *   world_update.cpp      - krok symulacji (stały 0,1 s), ruch po trasach, zdarzenia
 *   world_save.cpp        - zapis/wczytanie JSON i skrót stanu (test determinizmu)
 *
 * Gracz i AI zmieniają świat tymi samymi funkcjami poleceń (sekcja "Polecenia") - AI nie zmienia
 * stanu wprost (zasada z doc/plan.md §17).
 */
#include <random>
#include <string>
#include <vector>

#include "feature/ai/road_network.h"
#include "model/world_state.h"

namespace imperium {

// Wynik sprawdzenia miejsca pod budynek (komunikat dla gracza, testy).
enum class PlaceResult : uint8_t {
    Ok, OutOfMap, Water, Slope, Occupied, NotOwned, Locked, NeedsWater, NeedsTrees, NeedsRocks, NeedsOre, NeedsShore,
    WrongEpoch, TooFar,
};
std::string_view placeResultText(PlaceResult r);

class World {
public:
    World() = default;

    // Nowa partia z ziarna mapy: wyspy, surowce, Ratusze obu stron.
    void create(uint32_t seed);

    // Jeden stały krok symulacji (kTick). Aplikacja woła go tyle razy, ile wynika z czasu i prędkości gry.
    void step();

    // =========================== Polecenia (gracz i AI) ===========================
    PlaceResult canPlace(BuildingType type, Cell cell, int faction) const;
    int placeBuilding(BuildingType type, Cell cell, int faction);          // -1 = nie można
    int placeFlag(Cell cell, int faction);                                 // istniejąca albo nowa flaga; -1 = nie można
    // Droga od flagi do komórki (flaga, istniejąca droga - podział, albo puste pole - nowa flaga). -1 = brak trasy.
    int buildRoad(int fromFlag, Cell to, int faction);
    // Łączy flagę z siecią: droga do najbliższej flagi z drogą (albo flagi Ratusza), a gdy istniejące drogi
    // zasłaniają przejście - do najbliższej komórki drogi (powstaje tam nowa flaga). -1 = nie da się.
    int connectFlag(int flag, int faction);
    // Czy z komórki (przyszłej flagi) da się poprowadzić drogę do sieci frakcji - sprawdzenie przed postawieniem.
    [[nodiscard]] bool canConnectCell(Cell cell, int faction) const;
    // Podgląd trasy drogi (bez budowania) - aplikacja rysuje linię pod kursorem.
    bool previewRoad(int fromFlag, Cell to, int faction, std::vector<Cell>& out) const;
    void demolish(int building);
    void removeRoad(int road);
    void removeFlag(int flag);
    bool setResearch(int faction, Tech tech);
    int placeFieldPlot(int farm, Cell cell);                               // -1 = nie można
    bool canPlacePlot(int farm, Cell cell) const;
    void setCarrierTarget(int faction, int count, bool automatic);
    void setBuildingEnabled(int building, bool enabled);

    // =========================== Zapytania ===========================
    [[nodiscard]] float heightAt(float x, float z) const;
    [[nodiscard]] float cellHeight(Cell c) const;
    [[nodiscard]] Vec3 cellCenter(Cell c) const;
    [[nodiscard]] Cell cellAt(float x, float z) const;
    [[nodiscard]] bool inMap(Cell c) const { return c.x >= 0 && c.z >= 0 && c.x < kMapCells && c.z < kMapCells; }
    [[nodiscard]] bool isWater(Cell c) const;
    [[nodiscard]] int ownerAt(Cell c) const;                               // -1 = niczyje
    [[nodiscard]] int flagAt(Cell c) const;
    [[nodiscard]] int roadAt(Cell c) const;
    [[nodiscard]] int buildingAt(Cell c) const;
    [[nodiscard]] bool techAvailable(int faction, BuildingType type) const;  // epoka + technologia
    [[nodiscard]] bool canResearch(int faction, Tech t) const;
    [[nodiscard]] int population(int faction) const;
    [[nodiscard]] int populationOfClass(int faction, int cls) const;
    [[nodiscard]] int housing(int faction) const;
    [[nodiscard]] int employed(int faction, int cls) const;
    [[nodiscard]] int carrierCount(int faction) const;
    [[nodiscard]] int countBuildings(int faction, BuildingType type, bool constructedOnly = true) const;
    [[nodiscard]] int storedGood(int faction, Good g) const;              // w magazynach
    [[nodiscard]] int goodsOnFlags(int faction) const;
    [[nodiscard]] int waitingOrders(int faction) const;                   // opłacone zlecenia bez tragarza
    [[nodiscard]] Season season() const { return seasonAt(gameTime); }
    [[nodiscard]] bool epochConditionMet(int faction, std::string* missing = nullptr) const;
    [[nodiscard]] int nearestFlag(int faction, Vec3 pos, float maxDist) const;
    [[nodiscard]] float roadDistance(int fromFlag, int toFlag) const;      // po drogach; 1e9 = brak połączenia
    void step0Networks();                                                   // przelicza sieci po zmianie dróg (bez kroku)
    [[nodiscard]] Vec3 doorOf(const Building& b) const;
    [[nodiscard]] uint64_t stateHash() const;                             // skrót stanu (test determinizmu)
    [[nodiscard]] int totalGoods(int faction, Good g) const;              // magazyny + flagi + w drodze + budynki
    [[nodiscard]] uint32_t seed() const { return seed_; }
    [[nodiscard]] const std::vector<float>& heights() const { return heights_; }
    [[nodiscard]] uint64_t mapVersion() const { return mapVersion_; }      // zmienia się po zmianie dróg/terytorium
    [[nodiscard]] uint64_t territoryVersion() const { return territoryVersion_; }

    // =========================== Zapis ===========================
    std::string saveJson() const;
    bool loadJson(const std::string& text, std::string* error = nullptr);

    // =========================== Dane (czytane przez aplikację, testy i AI) ===========================
    std::vector<Person> people;
    std::vector<Building> buildings;
    std::vector<Flag> flags;
    std::vector<Road> roads;
    std::vector<Order> orders;
    std::vector<ResourceNode> nodes;
    std::vector<FieldPlot> plots;
    std::array<FactionState, kFactionCount> factions{};
    std::array<Cell, kFactionCount> startCell{};
    std::vector<GameMessage> messages;       // aplikacja zabiera i czyści
    std::vector<SoundEvent> sounds;          // aplikacja zabiera i czyści
    float gameTime = 0.0f;
    uint64_t tickCount = 0;
    std::vector<uint8_t> bronzeOre;          // złoże rudy brązu w komórce (0/1)
    std::vector<uint8_t> ironOre;            // złoże rudy żelaza w komórce (0/1)
    bool winterFreeze = true;                // zima wpływa na gospodarkę (testy mogą wyłączyć)

    void pushMessage(int faction, std::string text, MsgKind kind = MsgKind::Info);

private:
    friend struct WorldTestAccess;
    // --- mapa ---
    void generateMap(uint32_t seed);
    void placeResources();
    void createStart(int faction);
    [[nodiscard]] float slopeAt(Cell c) const;
    // Czy teren pozwala na drogę / flagę: każde nachylenie, ale nie wysokie góry (kRoadMaxHeight).
    [[nodiscard]] bool roadTerrainOk(Cell c) const { return cellHeight(c) <= kRoadMaxHeight; }
    [[nodiscard]] size_t idx(Cell c) const { return static_cast<size_t>(c.z) * kMapCells + c.x; }
    [[nodiscard]] bool nearWater(Vec3 p, float radius) const;
    [[nodiscard]] int countNodesNear(NodeKind kind, Vec3 p, float radius, bool grownOnly) const;
    // --- siatka zajętości i drogi ---
    enum Occ : uint8_t { Free = 0, OccBuilding, OccRoad, OccFlag, OccPlot, OccNode };
    void setOcc(Cell c, Occ o, int id);
    [[nodiscard]] bool roadWalkable(Cell c, int faction, Cell goal) const;
    bool findRoadPath(Cell from, Cell to, int faction, std::vector<Cell>& out) const;
    int createFlag(Cell c, int faction, int building);
    int createRoad(int flagA, int flagB, const std::vector<Cell>& cells, int faction);
    int splitRoad(int road, Cell at);
    void rebuildNetworks();
    bool networkPath(int fromFlag, int toFlag, std::vector<Vec3>& out) const;
    [[nodiscard]] const engine3d::RoadNetwork::Distances& networkFrom(int flag) const;
    // --- transport ---
    void updateTransport(int faction);
    void manageCarriers(int faction);
    void createOrders(int faction);
    bool fundOrder(Order& o);
    void unfundOrder(Order& o);
    void releaseOrder(int order);
    void assignCarriers(int faction);
    void updateCarrier(Person& p, int id);
    void carrierArrivedAtSource(Person& p);
    void carrierArrivedAtTarget(Person& p);
    void dropCarried(Person& p, int flag);
    void finishCarrierJob(Person& p);
    void releaseCarrier(Person& p);
    int nearestStoreWithRoom(int faction, int fromFlag) const;
    [[nodiscard]] int unreservedOnFlag(const Flag& f, Good g) const;
    void deliverToBuilding(Building& b, Order& o, int count);
    [[nodiscard]] int storeRoom(const Building& b) const;
    [[nodiscard]] bool isStore(const Building& b, int faction) const;
    int requestGoods(int building, Good g, int wanted, OrderPurpose purpose);
    // --- produkcja ---
    void updateBuilding(int id);
    void updateConstruction(Building& b, int id);
    void completeBuilding(Building& b, int id);
    void assignWorkers(int faction);
    int spawnPerson(int faction, Role role, int cls, Vec3 at);
    void dismissWorkers(Building& b);
    void updateWorker(Person& p, int id);
    void updateGatherer(Person& p, int id, Building& b);
    void updateFarmer(Person& p, int id, Building& b);
    bool putOnFlag(Building& b, Good g, int count);
    void updateProduction(Building& b, int id);
    void growNodes();
    int findNode(const Building& b, NodeKind kind) const;
    // --- mieszkańcy ---
    void updatePopulation(int faction);
    void updateHouse(Building& b, int id);
    void loseResident(Building& b);
    // --- nauka, terytorium, epoki ---
    void updateScience(int faction);
    void addSciencePoints(int faction, float points);
    void recomputeTerritory();
    void checkEpoch(int faction);
    // --- ruch ---
    bool walk(Person& p, float speed);      // true = doszedł do końca trasy
    void setStraightPath(Person& p, Vec3 to);
    float randf(float a, float b);

    uint32_t seed_ = 0;
    std::mt19937 rng_;
    std::vector<float> heights_;            // wysokość w narożnikach komórek (kMapCells x kMapCells)
    std::vector<uint8_t> water_;            // komórka pod wodą
    std::vector<uint8_t> occ_;              // Occ
    std::vector<int> occId_;                // id obiektu w komórce
    std::vector<int8_t> owner_;             // terytorium: -1 / frakcja
    engine3d::RoadNetwork network_;
    uint64_t mapVersion_ = 0;
    uint64_t territoryVersion_ = 0;
    bool networksDirty_ = true;
    bool territoryDirty_ = true;
    std::vector<int> freeBuildingSlots_;    // sloty budynków rozebranych w kroku postawienia (do ponownego użycia)
    float slowTimer_ = 0.0f;                // zadania wykonywane co 1 s (przydział, potrzeby)
};

} // namespace imperium
