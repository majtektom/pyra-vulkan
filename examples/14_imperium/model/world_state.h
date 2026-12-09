#pragma once
/**
 * world_state.h - dane obiektów symulacji (bez silnika renderującego).
 *
 * Obiekty leżą w wektorach świata (World), a indeks jest identyfikatorem. Martwe obiekty zostają
 * w wektorze (alive = false) - odwołania "budynek 17" nie zmieniają znaczenia w trakcie partii.
 * Aplikacja (app/) trzyma własne encje 3D w osobnych tablicach o tych samych indeksach.
 */
#include <array>
#include <string>
#include <vector>

#include "core/math.h"
#include "rules/imp_defs.h"

namespace imperium {

using engine3d::Vec3;

// Komórka mapy (x, z) w zakresie 0..kMapCells-1.
struct Cell {
    int x = 0;
    int z = 0;
    bool operator==(const Cell&) const = default;
};

// ---------------------------------------------------------------------------------------------
// Ludzie
// ---------------------------------------------------------------------------------------------
enum class Role : uint8_t { Carrier, Worker, Builder };

enum class PersonState : uint8_t {
    CarrierWait,     // tragarz czeka przy fladze na zlecenie
    CarrierToSource, // tragarz idzie (pusty) po towar
    CarrierWalk,     // tragarz niesie towar do celu
    GoToWork,        // pracownik / budowniczy idzie do budynku
    AtWork,          // pracownik w budynku (warsztat) albo budowniczy na placu
    GoGather,        // zbieracz idzie do surowca / poletka / miejsca sadzenia
    Gathering,       // zbieracz pracuje przy surowcu
    ReturnHome,      // zbieracz wraca z plonem do budynku
    Leaving,         // zwolniony - wraca do Ratusza i znika
};

struct Person {
    bool alive = false;
    int faction = 0;
    Role role = Role::Carrier;
    PersonState state = PersonState::CarrierWait;
    int cls = 1;                 // klasa mieszkańca (1 Osadnik, 2 Mieszczanin)
    Vec3 pos{};
    float yaw = 0.0f;
    std::vector<Vec3> path;      // punkty trasy
    size_t pathIndex = 0;
    bool onRoad = false;         // idzie po drodze (prędkość drogi), a nie na przełaj
    float timer = 0.0f;
    // Tragarz
    int atFlag = -1;             // flaga, przy której stoi / do której idzie
    int order = -1;              // zlecenie dostawy
    int pickupFlag = -1;         // odbiór: flaga z towarem
    int pickupStore = -1;        // odbiór: magazyn docelowy
    int pickupLoad = 0;          // odbiór: ile sztuk zarezerwowano na fladze (1-2)
    Good carry = Good::None;
    int carryCount = 0;
    // Pracownik / budowniczy
    int building = -1;
    int target = -1;             // surowiec (ResourceNode) albo poletko (FieldPlot)
    Vec3 workSpot{};
};

// ---------------------------------------------------------------------------------------------
// Budynki
// ---------------------------------------------------------------------------------------------
// Powód, dla którego budynek nie pracuje (karta budynku, debug, testy).
enum class StallReason : uint8_t {
    None, Constructing, NoWorkers, NoInput, OutputFull, NoResource, NoRoad, Winter, NoFood, Disabled, WaitingSupply,
};
std::string_view stallReasonName(StallReason r);

struct Building {
    bool alive = false;
    BuildingType type = BuildingType::Hut;
    int faction = 0;
    Cell cell{};                 // lewy dolny róg zajmowanego obszaru
    Vec3 pos{};                  // środek
    int flag = -1;               // flaga przed wejściem
    bool constructed = false;
    uint64_t placedTick = 0;     // krok postawienia (slot rozbiórki w tym samym kroku może być użyty ponownie)
    float progress = 0.0f;       // postęp budowy 0..1
    GoodCounts delivered;        // materiały dowiezione na plac / do ulepszenia
    GoodCounts input;            // wejścia warsztatu, zapas targu, tabliczki biblioteki
    int pendingOrders = 0;       // zlecenia w drodze (odbiór materiałów)
    std::array<int, kGoodCount> incoming{};   // towary danego rodzaju w drodze do budynku
    std::vector<int> workers;    // osoby pracujące tu (pracownicy albo budowniczy)
    float timer = 0.0f;          // postęp cyklu produkcji
    StallReason stall = StallReason::Constructing;
    bool enabled = true;
    int produced = 0;
    // Dom
    int residents = 0;
    int cls = 1;
    std::vector<float> needSat;            // zaspokojenie potrzeb towarowych 0..1 (kolejność jak ClassDef::goods)
    std::vector<float> needAcc;            // zaległe zużycie (ułamki sztuk) każdej potrzeby
    float declineTimer = 0.0f;
    std::array<bool, kServiceCount> services{};
    float growTimer = 0.0f;
    bool upgrading = false;                // trwa ulepszenie Chata -> Kamienica (materiały w delivered)
    // Strażnica
    bool manned = false;
    // Farma
    std::vector<int> plots;
    // Magazyn
    GoodCounts stock;
    int storeIncoming = 0;
};

// ---------------------------------------------------------------------------------------------
// Drogi i transport
// ---------------------------------------------------------------------------------------------
struct Flag {
    bool alive = false;
    int faction = 0;
    Cell cell{};
    Vec3 pos{};
    int building = -1;                       // budynek tej flagi (-1 = flaga na drodze)
    std::vector<Good> goods;                 // leżące towary (najwyżej kFlagCapacity)
    std::array<int, kGoodCount> reserved{};  // zarezerwowane przez tragarzy / zlecenia
    std::vector<int> roads;
    int network = -1;                        // spójna sieć dróg (składowa grafu)
};

struct Road {
    bool alive = false;
    int faction = 0;
    int flagA = -1, flagB = -1;
    std::vector<Cell> cells;                 // komórki od flagA do flagB (włącznie)
    std::vector<Vec3> points;                // środki komórek (trasa marszu)
    float length = 0.0f;
    bool paved = false;
};

// Po co jest zlecenie - decyduje, co dzieje się z towarem po dostawie.
enum class OrderPurpose : uint8_t { Construction, Input, Market, Science, Upgrade };

struct Order {
    bool alive = false;
    int faction = 0;
    Good good = Good::None;
    int amount = 1;              // 1-2 sztuki (tragarz niesie dwie naraz, gdy odbiorca chce więcej)
    OrderPurpose purpose = OrderPurpose::Construction;
    int dest = -1;               // budynek odbiorcy
    int sourceStore = -1;        // magazyn, z którego zdjęto towar (opłacone)
    int sourceFlag = -1;         // albo flaga z zarezerwowanym towarem
    int carrier = -1;
    bool funded = false;
    bool picked = false;
    float created = 0.0f;
};

// ---------------------------------------------------------------------------------------------
// Mapa: surowce i poletka
// ---------------------------------------------------------------------------------------------
enum class NodeKind : uint8_t { Tree, Rock };

struct ResourceNode {
    bool alive = false;
    NodeKind kind = NodeKind::Tree;
    Cell cell{};
    Vec3 pos{};
    int amount = 1;              // porcje (drzewo 1, skała kilka)
    float growth = 1.0f;         // < 1 - sadzonka (nie da się ściąć)
    int reserved = -1;           // pracownik, który idzie do surowca
    int variant = 0;             // wariant modelu
};

struct FieldPlot {
    bool alive = false;
    int farm = -1;
    Cell cell{};                 // lewy dolny róg (3 x 3 komórki)
    Vec3 pos{};
    float growth = 0.0f;         // 0 = puste, (0..1) rośnie, 1 = gotowe do zbioru
    bool sown = false;
    int reserved = -1;           // rolnik idący do poletka
};

// Wielkość poletka w komórkach.
constexpr int kPlotSize = 3;

// ---------------------------------------------------------------------------------------------
// Frakcja
// ---------------------------------------------------------------------------------------------
struct FactionState {
    int townHall = -1;
    int epoch = 1;
    std::array<bool, kTechCount> researched{};
    int activeTech = -1;                     // badana technologia (-1 = brak)
    std::array<float, kTechCount> techProgress{};   // zebrane punkty nauki każdej technologii
    float scienceBank = 0.0f;                // punkty bez wybranej technologii (trafią do następnej)
    float cultureApplied = 0.0f;             // kultura uwzględniona w ostatnim przeliczeniu granic
    float culture = 0.0f;
    int carrierTarget = 8;
    bool carrierAuto = true;
    int shelter = kStartSettlers;            // mieszkańcy bez domu (Ratusz) - klasa 1
    int gold = 0;
    float thinkTimer = 0.0f;                 // AI / autoplay
    float growthCooldown = 0.0f;             // odstęp między przybyciem kolejnych mieszkańców (cała frakcja)
    bool victory = false;                    // spełniony warunek wejścia w Ep. III (koniec v1)
    // Statystyki
    std::array<int, kGoodCount> producedTotal{};
    std::array<int, kGoodCount> consumedTotal{};
};

// Zdarzenia dla aplikacji (dźwięk, komunikat) - świat ich nie odtwarza.
enum class MsgKind : uint8_t { Info, Good, Warning, Danger };
struct GameMessage {
    std::string text;
    MsgKind kind = MsgKind::Info;
    float time = 0.0f;
    int faction = 0;
};
struct SoundEvent {
    std::string name;
    Vec3 pos{};
    float volume = 1.0f;
};

} // namespace imperium
