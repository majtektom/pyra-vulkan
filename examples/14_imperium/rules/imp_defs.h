#pragma once
/**
 * imp_defs.h - typy i tabele gry „Imperium Przekładni” (Epoki I i II).
 *
 * Wszystkie liczby balansu są tutaj i w imp_defs.cpp: towary, budynki z kosztami i recepturami,
 * technologie, potrzeby klas mieszkańców, wielkie projekty epok. Symulacja (world/) czyta tylko te
 * tabele - nowy budynek to wpis w tabeli + ewentualnie model w app/app_assets.cpp.
 *
 * Plik nie zależy od silnika renderującego ani od świata - używają go też testy bez okna.
 */
#include <array>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace imperium {

// ---------------------------------------------------------------------------------------------
// Mapa i czas
// ---------------------------------------------------------------------------------------------
constexpr int kMapCells = 384;                 // komórki mapy w osi (= piksele mapy wysokości terenu)
constexpr float kCellSize = 3.0f;              // metry na komórkę
constexpr float kMapHalf = kMapCells * kCellSize * 0.5f;   // 576 m - mapa od -576 do 576
constexpr float kWaterLevel = 0.0f;            // poziom morza (metry)
constexpr float kTick = 0.1f;                  // stały krok symulacji (s)
constexpr int kFactionCount = 2;               // 0 = gracz, 1 = rywal AI
constexpr int kPlayer = 0;
constexpr int kRival = 1;
constexpr float kYearSeconds = 24.0f * 60.0f;  // rok gry: 4 pory po 6 minut
constexpr int kFlagCapacity = 8;               // towary leżące na jednej fladze
constexpr float kCarrierSpeed = 4.0f;          // m/s bez ładunku (czas gry jest skrócony - szybciej niż człowiek)
constexpr float kCarrierLoadedSpeed = 3.5f;    // m/s z ładunkiem
constexpr float kWorkerSpeed = 3.2f;           // m/s pracownik, budowniczy, rolnik
constexpr float kRoadMaxHeight = 32.0f;        // drogi i flagi po stromych zboczach są dozwolone - nie wolno tylko w wysokich
                                               // górach (powyżej tej wysokości, tam gdzie teren przechodzi w skałę)
constexpr float kTabletPoints = 2.0f;          // punkty nauki z tabliczki
constexpr float kBookPoints = 10.0f;           // punkty nauki z księgi (5 tabliczek)
constexpr int kStartSettlers = 20;             // mieszkańcy wozu osadniczego (mieszkają w Ratuszu)

// ---------------------------------------------------------------------------------------------
// Towary
// ---------------------------------------------------------------------------------------------
enum class Good : uint8_t {
    None,
    // Epoka I
    Logs, Planks, Stone, Fish, Meat, Hide, LeatherClothes, Clay, Tablet, Charcoal, BronzeOre, Bronze, Spear,
    // Epoka II
    Brick, Wheat, Flour, Bread, Barley, Hops, Beer, Wool, WoolCloth, WoolClothes, Flax, Linen,
    IronOre, IronBar, Tools, Weapons, Potash, Sand, Glass, Paper, Book,
    Count
};
constexpr int kGoodCount = static_cast<int>(Good::Count);

struct GoodDef {
    std::string_view name;      // nazwa w grze (po polsku)
    std::array<float, 3> color; // kolor ikony / modelu niesionego towaru
    int epoch;                  // epoka, w której pojawia się towar
    int stockCap = 0;           // zapas, powyżej którego warsztaty go nie robią (0 = bez limitu)
};
const GoodDef& goodDef(Good g);
[[nodiscard]] inline int gi(Good g) { return static_cast<int>(g); }

// Zestaw ilości towarów (koszt budowy, zapas, dostarczone materiały).
struct GoodCounts {
    std::array<int, kGoodCount> v{};
    int& operator[](Good g) { return v[gi(g)]; }
    int operator[](Good g) const { return v[gi(g)]; }
    // Suma wszystkich sztuk (zajętość magazynu).
    [[nodiscard]] int total() const {
        int s = 0;
        for (int x : v) s += x;
        return s;
    }
};

// ---------------------------------------------------------------------------------------------
// Budynki
// ---------------------------------------------------------------------------------------------
enum class BuildingType : uint8_t {
    // Epoka I
    TownHall, Hut, Well, Market, Campfire, Fisher, Hunter, Woodcutter, Forester, Sawmill, Quarry, Tanner,
    ClayPit, Scriptorium, Library, CharcoalKiln, BronzeMine, BronzeFoundry, Bronzesmith, Watchtower, Shrine,
    StoneCircle,
    // Epoka II
    Townhouse, Brickworks, Temple, Bathhouse, WheatFarm, BarleyFarm, HopFarm, FlaxFarm, SheepFarm, Mill, Bakery,
    Brewery, Tavern, Spinnery, Tailor, LinenWeaver, IronMine, IronSmelter, Toolsmith, Armorer, AshKiln, SandPit,
    Glassworks, PaperMill, BookScriptorium, University, Warehouse,
    Count
};
constexpr int kBuildingTypeCount = static_cast<int>(BuildingType::Count);
[[nodiscard]] inline int bi(BuildingType t) { return static_cast<int>(t); }

// Jak budynek działa w symulacji (zachowanie wynika z rodzaju, liczby - z tabeli).
enum class BuildingKind : uint8_t {
    Store,        // magazyn (Ratusz, Skład) - przyjmuje wszystkie towary
    House,        // dom mieszkańców (Chata, Kamienica)
    Market,       // targ - zapas towarów potrzeb dla domów w zasięgu
    Service,      // usługa w zasięgu (studnia, ognisko, świątynia, łaźnia, tawerna)
    Gatherer,     // pracownik chodzi do surowca na mapie (drzewo, skała, zwierzyna)
    Planter,      // leśniczy - sadzi drzewa
    SiteProducer, // produkuje z miejsca (woda w pobliżu, złoże pod budynkiem)
    Workshop,     // receptura: towary wejściowe -> wyjściowe
    Farm,         // poletka stawiane obok budynku
    Library,      // zamienia tabliczki / księgi w punkty nauki
    Watchtower,   // poszerza terytorium po obsadzeniu wojakiem
    Monument,     // wielki projekt epoki - sam koszt budowy, bez pracy
};

// Wymaganie miejsca dla budynku (sprawdzane przy stawianiu).
enum class SiteNeed : uint8_t { None, NearWater, NearTrees, NearRocks, OnBronzeOre, OnIronOre, NearShore };

// Usługi zasięgowe (nie są towarami - działają promieniem budynku).
enum class Service : uint8_t { None, Water, Community, Temple, Bath, Tavern, Count };
constexpr int kServiceCount = static_cast<int>(Service::Count);

struct Recipe {
    std::vector<std::pair<Good, int>> inputs;    // zużycie na jeden cykl
    std::vector<std::pair<Good, int>> outputs;   // wynik cyklu (może być kilka - produkt uboczny)
    float cycle = 10.0f;                         // czas cyklu w sekundach
    std::vector<std::pair<Good, int>> altInputs; // receptura zastępcza (np. Krawiec: len albo skóra); puste = brak
};

struct BuildingDef {
    std::string_view name;
    int epoch = 1;
    BuildingKind kind = BuildingKind::Workshop;
    int size = 2;                     // bok w komórkach (2 = 6 x 6 m)
    GoodCounts cost;                  // materiały dowożone na plac budowy
    int workers = 0;                  // potrzebni robotnicy
    int workerClass = 1;              // klasa robotników (1 = Osadnicy, 2 = Mieszczanie)
    Recipe recipe;
    SiteNeed site = SiteNeed::None;
    float range = 0.0f;               // zasięg pracy / usługi w metrach
    Service service = Service::None;  // usługa zasięgowa (Kind::Service)
    int capacity = 0;                 // dom: mieszkańcy; magazyn/targ: pojemność
    float buildTime = 20.0f;          // czas pracy budowniczego po dowiezieniu materiałów (s)
    int fieldPlots = 0;               // farma: najwięcej poletek
    int culture = 0;                  // punkty kultury na minutę (granice, ustroje)
};
const BuildingDef& buildingDef(BuildingType t);

// ---------------------------------------------------------------------------------------------
// Technologie
// ---------------------------------------------------------------------------------------------
enum class Tech : uint8_t {
    // Epoka I
    Woodworking, Tanning, Shrines, WheelAxle, CoastalBoats, Agriculture, BronzeWorking, IronWorking,
    // Epoka II
    Brickmaking, Milling, Brewing, Husbandry, Religion, Hygiene, Paving, DonkeyBreeding, CartsDepots, StockLimits,
    WaterMechanics, Windmills, LinenWeaving, SeaShipbuilding, Glassmaking, Papermaking, Armoring, CityLaw,
    PrecisionMechanics, OceanNavigation, BasicChemistry,
    Count
};
constexpr int kTechCount = static_cast<int>(Tech::Count);
[[nodiscard]] inline int ti(Tech t) { return static_cast<int>(t); }

struct TechDef {
    std::string_view name;
    int epoch = 1;
    int cost = 50;                              // punkty nauki (tabliczka = 1, księga = 5)
    std::vector<Tech> requires_;                // wymagane technologie
    std::vector<BuildingType> unlocks;          // odblokowane budynki
    std::string_view effect;                    // opis efektu (karta technologii)
};
const TechDef& techDef(Tech t);
// Technologia odblokowująca budynek; Count = budynek dostępny bez technologii (od startu epoki).
Tech techForBuilding(BuildingType t);

// ---------------------------------------------------------------------------------------------
// Mieszkańcy
// ---------------------------------------------------------------------------------------------
// Potrzeba towarowa: którykolwiek z towarów (np. ryba LUB mięso), zużycie na mieszkańca na minutę.
struct GoodNeed {
    std::string_view name;
    std::vector<Good> goods;
    float perResidentPerMinute = 0.1f;
    bool basic = false;          // podstawowa: brak = spadek ludności
    bool winterOnly = false;     // tylko zimą (opał)
};
struct ClassDef {
    std::string_view name;       // „Osadnicy”, „Mieszczanie”
    BuildingType house;          // typ domu klasy
    std::vector<GoodNeed> goods;
    std::vector<Service> services;      // usługi wymagane do awansu / zadowolenia
    std::vector<Service> basicServices; // usługi podstawowe (brak = brak wzrostu)
};
constexpr int kClassCount = 2;
const ClassDef& classDef(int cls);   // cls = 1 lub 2

// ---------------------------------------------------------------------------------------------
// Epoki
// ---------------------------------------------------------------------------------------------
struct EpochDef {
    std::string_view name;
    BuildingType monument;                 // wielki projekt przejścia do następnej epoki
    std::vector<Tech> requiredTechs;       // technologie wymagane do przejścia
    int requiredClass = 1;                 // klasa mieszkańców liczona do warunku
    int requiredPopulation = 50;
    std::vector<BuildingType> requiredBuildings;   // budynki, które muszą stać
};
constexpr int kEpochCount = 2;
const EpochDef& epochDef(int epoch);   // 1 lub 2

// Pora roku z czasu gry.
enum class Season : uint8_t { Spring, Summer, Autumn, Winter };
Season seasonAt(float gameTime);
std::string_view seasonName(Season s);

} // namespace imperium
