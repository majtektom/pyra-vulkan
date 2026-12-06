#pragma once

// Dane symulacji bez zależności od renderera i Engine. Wskaźniki Entity są
// niewłasnościowymi powiązaniami prezentacji; reguły gospodarki ich nie używają.
#include <array>
#include <deque>
#include <string>
#include <vector>
#include "rules/settlers_defs.h"
#include "model/slot_ref.h"

namespace engine3d { class Entity; }
namespace settlers {

struct Unit;
struct Building;
struct Flag;
struct Road;
struct TransportOrder;
struct ResourceNode;

using engine3d::Entity;

// ======================================================================================
// Jednostki
// ======================================================================================

// Stan jednostki - steruje tym, co robi w każdej klatce (automat stanów).
enum class UnitState {
    Idle,           // bezczynność (osadnik kręci się koło zamku, żołnierz stoi na posterunku)
    Moving,         // marsz do punktu (żołnierz)
    GoBuild,        // osadnik idzie na plac budowy / do naprawy
    Building,       // osadnik buduje lub naprawia
    GoToWork,       // osadnik idzie do warsztatu, w którym będzie pracował
    WorkWait,       // pracownik czeka przy warsztacie na kolejny cykl
    GoGather,       // pracownik idzie do surowca (drzewo / skała / pole)
    Gathering,      // pracownik zbiera surowiec
    ReturnHome,     // pracownik niesie surowiec do warsztatu
    Attack,         // żołnierz atakuje cel
    GoToRoad,       // tragarz idzie (bez ładunku) po towar albo wraca do magazynu
    CarrierWait,    // tragarz czeka przy magazynie na zlecenie
    CarrierWalk,    // tragarz niesie towar do celu zlecenia
    GoGarrison,     // żołnierz idzie do wieży, którą ma obsadzić
    Garrison,       // żołnierz w załodze wieży (niewidoczny, wieża strzela)
    Flee,           // osadnik ucieka przed wrogim wojskiem pod wieżę / zamek
    GoToBarracks,   // osadnik idzie do koszar, żeby zostać żołnierzem
    Training,       // osadnik w koszarach pobiera broń i racje, potem staje się żołnierzem
};
constexpr int kUnitStateCount = static_cast<int>(UnitState::Training) + 1;

struct Unit {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    UnitType type = UnitType::Settler;
    int faction = 0;
    Entity* entity = nullptr;    // model postaci
    Entity* ring = nullptr;      // pierścień zaznaczenia pod stopami

    Vec3 pos{};
    float yaw = 0.0f;            // kierunek patrzenia (obrót wokół Y)
    float hp = 1.0f;
    UnitState state = UnitState::Idle;

    // --- Ruch ---
    std::vector<Vec3> path;      // punkty trasy (y nieistotne)
    size_t pathIndex = 0;        // następny punkt trasy
    Vec3 goal{};                 // cel ostatniego setPath
    bool attackMove = false;     // marsz bojowy: atakuje napotkanych wrogów po drodze
    bool aiWave = false;         // AI: żołnierz należy do trwającej fali ataku (obrońcy z attackMove - nie)
    float repathTimer = 0.0f;    // pościg: kiedy odświeżyć ścieżkę
    float stuckTimer = 0.0f;     // jak długo nie udaje się dojść do celu
    float fleeCheck = 0.0f;      // osadnik: odliczanie do ponownej oceny zagrożenia
    Ref<Building> fleeTo;        // osadnik: wieża / zamek, pod który ucieka (-1 = ucieczka w pole)

    // --- Praca (osadnicy) ---
    Ref<Building> building;      // plac budowy lub warsztat
    Ref<ResourceNode> resourceNode;   // drzewo / skała, do której idzie lub którą obrabia
    CarryType carry = CarryType::None;
    Vec3 workSpot{};             // rolnik: miejsce na polu

    // --- Transport (tragarze) ---
    Ref<Flag> atFlag;            // flaga, przy której stoi (albo do której właśnie idzie)
    Ref<Flag> jobFlag;           // zlecenie odbioru: flaga, z której zabiera towar
    Ref<TransportOrder> jobOrder;   // zlecenie dostawy: indeks w World::orders
    Ref<Building> jobDest;       // budynek docelowy (magazyn przy odbiorze, odbiorca przy dostawie)
    int carryCount = 0;          // ile towarów niesie / ma podnieść (1-2, wszystkie typu carry)

    // --- Walka (żołnierze) ---
    Ref<Unit> targetUnit;
    Ref<Building> targetBuilding;
    float attackCooldown = 0.0f; // czas do kolejnego ciosu / strzału
    Vec3 guardPos{};             // posterunek - tu wraca po walce
    Ref<Building> homeTower;     // wieża, w której załodze jest (lub do której idzie / wraca po wypadzie)

    // --- Liczniki czasu i animacja ---
    float timer = 0.0f;          // wielozadaniowy licznik (czas pracy, odpoczynku, wykrywania wrogów)
    float animTime = 0.0f;
    float hitFlash = 0.0f;       // krótki podskok po otrzymaniu obrażeń
    float sfxTimer = 0.0f;       // odstęp między dźwiękami pracy (siekiera, kilof, młotek)
    float lastDamagedTime = -100.0f;
    bool moving = false;         // czy w tej klatce się przemieszczał (animacja kroku)
    bool selected = false;
    std::string meshName;

    // --- Wykrywanie zablokowania ---
    Vec3 progressPos{};          // tłok: czy jednostka posuwa się naprzód
    float progressTimer = 0.0f;
    float ghostTimer = 0.0f;     // > 0: przeciska się przez tłum (ignoruje rozpychanie)
    Vec3 stallPos{};             // zawieszenie: pozycja odniesienia
    float stallTime = 0.0f;      // ile sekund jednostka "w drodze" nie zmienia położenia
    int stallCount = 0;          // ile razy wykryto zawieszenie (debug)
};

// ======================================================================================
// Budynki
// ======================================================================================

struct Building {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    BuildingType type = BuildingType::House;
    int faction = 0;
    Entity* entity = nullptr;    // model budynku
    Entity* scaffold = nullptr;  // rusztowanie (tylko w trakcie budowy)
    Entity* ring = nullptr;      // pierścień zaznaczenia
    Vec3 pos{};
    float rotY = 0.0f;           // obrót (wielokrotność 90°) - decyduje, gdzie są drzwi
    float hp = 1.0f;
    bool constructed = false;
    float progress = 0.0f;       // postęp budowy 0..1
    Ref<Unit> worker;            // pracownik warsztatu
    bool sleeping = false;       // uśpiony: produkcja wstrzymana, pracownik zwolniony do innych zadań
    int produced = 0;            // ile razy pracownik dostarczył surowiec
    float lastDamagedTime = -100.0f;
    float placedTime = 0.0f;     // kiedy postawiono (plac budowy) - AI burzy place, które długo stoją bez drogi
    float constructedTime = 0.0f;   // kiedy ukończono (pomiar wydajności warsztatów)
    bool selected = false;

    // Koszary
    std::deque<UnitType> trainQueue;
    float trainTimer = 0.0f;
    bool autoTrain = false;          // automatyczna rekrutacja (kolejka uzupełniana sama)
    int swordShare = 70;             // udział mieczników w %, reszta to łucznicy
    int autoSwords = 0, autoArchers = 0;   // ilu zamówiła rekrutacja automatyczna (pilnowanie proporcji)
    float autoTrainTimer = 0.0f;
    float autoTrainMsgTime = -100.0f;
    // Wieża / zamek
    float attackCooldown = 0.0f;
    // Zamek
    float settlerTimer = 0.0f;   // odliczanie do przyjęcia kolejnego osadnika

    // Drwal / kamieniarz: surowce w zasięgu
    bool lacksResources = false;     // brak dostępnego surowca w zasięgu (stan bieżący)
    int resourcesInRange = -1;       // liczba drzew/skał w zasięgu pracy (-1 = jeszcze nie liczono)
    float lowResourcesMsgTime = -100.0f;
    float resourceCheckTimer = 0.0f;

    // Naprawa
    float repairCredit = 0.0f;       // PŻ, które można jeszcze naprawić z opłaconego drewna
    bool repairBlocked = false;      // naprawa wstrzymana - brak drewna
    float repairMsgTime = -100.0f;

    // Dostępność
    int accessFailures = 0;          // ile razy osadnicy zrezygnowali z dojścia
    bool unreachable = false;        // osadnicy nie mogą dojść do budynku
    float unreachableTime = -100.0f;

    // Transport i magazyn
    Ref<Flag> flag;                  // flaga przed wejściem (tu pracownik odkłada towary)
    Resources stock;                 // zapasy (tylko zamek i magazyn)
    int incoming = 0;                // magazyn: towary w drodze do niego (zarezerwowane miejsce)
    Resources delivered;             // dowiezione materiały (plac budowy, koszary)
    bool trainPaid = false;          // koszary: koszt bieżącego szkolenia już dowieziony
    Ref<Unit> trainee;               // koszary: osadnik wyznaczony do bieżącego szkolenia
    bool outputBlocked = false;      // warsztat: flaga pełna - produkcja wstrzymana
    bool inputStarved = false;       // warsztat: brak towarów wejściowych (żywność, surowiec)
    float inputMsgTime = -100.0f;
    float inputRequestTimer = 0.0f;
    float outputMsgTime = -100.0f;

    // Punkt przed wejściem (z przodu budynku, uwzględnia obrót).
    [[nodiscard]] Vec3 door() const;
};

// ======================================================================================
// Drogi i flagi (transport towarów)
// ======================================================================================

// Flaga: węzeł sieci dróg. Leży przed wejściem budynku albo na drodze (skrzyżowanie, podział drogi).
struct Flag {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    int faction = 0;
    Vec3 pos{};
    Ref<Building> building;          // budynek, którego to flaga (-1 = zwykła flaga na drodze)
    std::vector<CarryType> goods;    // towary czekające na odbiór (najwyżej kFlagCapacity)
    std::array<int, kGoodTypeCount + 1> reserved{};   // ile towarów danego rodzaju zarezerwowali tragarze
    std::vector<int> roads;          // odcinki dróg zaczynające się / kończące na tej fladze
    bool connected = false;          // drogi prowadzą do jakiegoś magazynu (nawet pełnego)
    bool castleLinked = false;       // drogi prowadzą do zamku (dla flagi Magazynu: czy jest włączony w sieć)
    Entity* entity = nullptr;
    std::array<Entity*, kFlagCapacity> goodEntities{};   // modele leżących towarów (tworzone w miarę potrzeby)
    bool selected = false;
};

// Odcinek drogi między dwiema flagami; wspólna pula tragarzy niesie całą trasą.
struct Road {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    int faction = 0;
    Ref<Flag> flagA, flagB;
    std::vector<Vec3> points;        // trasa od flagA do flagB (punkty co ok. 2 jednostki)
    float length = 0.0f;
    Entity* entity = nullptr;        // ubity trakt na terenie
};

// Zlecenie dostawy: towar z magazynu do odbiorcy (plac budowy, koszary).
// "Opłacone" (funded) = zapas zdjęty z magazynu source albo zarezerwowany na sourceFlag.
struct TransportOrder {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    int faction = 0;
    CarryType type = CarryType::Wood;
    int amount = 1;                  // 1-2 sztuki
    Ref<Building> source;            // magazyn, z którego tragarz zabierze towar
    Ref<Flag> sourceFlag;            // albo flaga, na której towar leży (zarezerwowany w Flag::reserved)
    Ref<Building> dest;              // odbiorca
    Ref<Unit> carrier;               // tragarz realizujący zlecenie
    bool funded = false;
    bool picked = false;             // tragarz już niesie towar
};

// Podsumowanie transportu frakcji (panel gospodarki, logi).
struct TransportStats {
    int carriers = 0;                // wszyscy tragarze
    int busy = 0;                    // w trakcie zlecenia
    int target = 0;                  // docelowa liczba tragarzy
    int goodsWaiting = 0;            // towary na flagach czekające na odbiór
    int ordersWaiting = 0;           // dostawy bez tragarza
    int ordersUnfunded = 0;          // dostawy czekające na towar w magazynie
};

// ======================================================================================
// Pozostałe obiekty świata
// ======================================================================================

enum class NodeKind { Tree, Rock };

// Surowiec na mapie: drzewo albo skała.
struct ResourceNode {
    bool alive = false;
    uint32_t gen = 0;            // generacja slotu (slot_ref.h)
    NodeKind kind = NodeKind::Tree;
    Entity* entity = nullptr;
    Vec3 pos{};
    int amount = 0;              // ile porcji surowca zostało
    int maxAmount = 0;
    int reserved = 0;            // liczba pracowników zmierzających do surowca
    float baseScale = 1.0f;
    float radius = 3.0f;
    float fallTimer = -1.0f;     // >= 0: animacja przewracania ściętego drzewa
    float blockedUntil = -1.0f;  // surowiec chwilowo nieosiągalny (pracownik nie mógł dojść)
    float shake = 0.0f;          // drganie drzewa przy ścinaniu
    float heightJitter = 1.0f;   // losowe wydłużenie modelu w pionie (tylko wygląd)
    float growth = 1.0f;         // < 1: sadzonka posadzona przez leśniczego (rośnie, nie można jej ściąć)
    int variant = 0;             // wariant modelu (do odtworzenia sadzonki po wczytaniu zapisu)
};

// Strzała lecąca po łuku od strzelca do celu.
struct Projectile {
    bool alive = false;
    Entity* entity = nullptr;
    Vec3 start{};
    Vec3 end{};
    float t = 0.0f;              // postęp lotu 0..1
    float duration = 1.0f;
    float arcHeight = 8.0f;
    int faction = 0;
    Ref<Unit> targetUnit;
    Ref<Building> targetBuilding;
    Ref<Unit> shooter;           // kto strzelił (zaatakowany może odpowiedzieć)
    Ref<Building> shooterBuilding;   // wieża/zamek, który strzelił (reakcja na ostrzał)
    float damage = 0.0f;
};

// Krótkotrwały efekt wizualny.
struct Effect {
    bool alive = false;
    Entity* entity = nullptr;
    float t = 0.0f;
    float duration = 1.0f;
    float baseScale = 1.0f;
    int kind = 0;                // 0 = znacznik rozkazu, 1 = gruzowisko
};

// Stan jednej frakcji (gracz / wróg): gospodarka, statystyki, pamięć AI.
struct FactionState {
    Resources res;
    int popCap = 0;              // limit ludności (zamek + domy)
    int population = 0;
    bool defeated = false;
    Ref<Building> castle;
    float jobTimer = 0.0f;       // odliczanie do kolejnego przydziału prac
    float garrisonTimer = 0.0f;  // odliczanie do obsadzania pustych wież
    float underAttackMsgTime = -100.0f;
    float popCapMsgTime = -100.0f;
    int unitsLost = 0;
    int enemiesKilled = 0;
    // Pamięć AI
    float aiThinkTimer = 0.0f;
    int aiPlacementFailures = 0;   // nieudane próby postawienia z rzędu (-> wieża poszerzająca teren)
    int aiExpandFor = -1;          // BuildingType, dla którego zabrakło miejsca/surowców (-1 = brak)
    float waveTimer = 0.0f;
    int waveNumber = 0;
    int wavePenalty = 0;           // dodatkowi żołnierze wymagani po nieudanej fali
    bool waveActive = false;       // trwa fala ataku (czekamy na wynik)
    int waveTarget = -1;           // budynek, na który poszła fala
    float waveStartTime = 0.0f;
    int waveArmySize = 0;
    int waveDestroyedAtStart = 0;  // liczniki z chwili startu fali
    int waveCapturedAtStart = 0;
    int buildingsDestroyed = 0;    // zniszczone budynki wroga (walka, nie rozbiórka/bunt terytorium)
    int towersCaptured = 0;        // zdobyte wieże
    int soldiersTrained = 0;
    float aiScoutTimer = 0.0f;     // odliczanie do kolejnego rozkazu dla zwiadowcy
    float aiNoTowerUntil = 0.0f;   // po "żadna wieża nie doda lądu" - do tego czasu bez wież poszerzających
    Vec3 lastAttackPos{};          // skąd ostatnio zaatakował wróg (pozycja napastnika) - front obrony AI
    float lastAttackTime = -1000.0f;
    Ref<Unit> aiScout;             // żołnierz na zwiadzie (nie bierze udziału w falach ataku)
    // Tragarze: docelowa liczba (gracz ustawia w oknie gospodarki) albo dobierana automatycznie.
    int carrierTarget = 6;
    bool carrierAuto = true;
    // Limity zapasu w magazynach dla każdego towaru (indeks = CarryType).
    StockLimits stockLimit = defaultStockLimits();
};

// Zdarzenie dźwiękowe zgłoszone przez symulację - odtwarza je aplikacja (świat nie zależy od audio).
struct SoundEvent {
    std::string name;
    Vec3 pos{};
    float volume = 1.0f;
    bool positional = true;     // false = dźwięk interfejsu (bez położenia)
};

// Komunikat dla gracza ("Budowa ukończona: Dom").
// Rodzaj komunikatu - decyduje o kolorze (messageColor). Kod gry mówi, CO się stało, a nie jakim kolorem to pokazać.
enum class MsgKind {
    Plain,     // zwykły biały tekst
    Info,      // informacja / polecenie gracza przyjęte (niebieskawy)
    Good,      // sukces: ukończono, zdobyto, zapisano (zielony)
    Warning,   // coś wymaga uwagi: brak surowca, limit (żółty)
    Danger,    // strata albo zagrożenie: atak, zniszczenie, brak dojścia (czerwony)
    Neutral,   // potwierdzenie bez oceny: usunięto flagę (szary)
};
// Kolor komunikatu wg rodzaju (informacja, sukces, ostrzeżenie, zagrożenie).
[[nodiscard]] inline std::array<float, 4> messageColor(MsgKind kind) {
    switch (kind) {
    case MsgKind::Info: return {0.8f, 0.9f, 1.0f, 1.0f};
    case MsgKind::Good: return {0.6f, 1.0f, 0.6f, 1.0f};
    case MsgKind::Warning: return {1.0f, 0.8f, 0.4f, 1.0f};
    case MsgKind::Danger: return {1.0f, 0.5f, 0.4f, 1.0f};
    case MsgKind::Neutral: return {0.85f, 0.85f, 0.85f, 1.0f};
    case MsgKind::Plain: break;
    }
    return {1.0f, 1.0f, 1.0f, 1.0f};
}

struct GameMessage {
    std::string text;
    std::array<float, 4> color{1, 1, 1, 1};
    float time = 0.0f;          // czas gry, w którym się pojawił
};

} // namespace settlers
