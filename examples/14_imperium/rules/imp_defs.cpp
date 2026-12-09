// Tabele balansu Epok I i II: towary, budynki, technologie, klasy mieszkańców, epoki.
// Liczby to wartości startowe do strojenia (doc/plan.md §8–9); wszystkie zmiany balansu tylko tutaj.
#include "rules/imp_defs.h"

#include <algorithm>

namespace imperium {

namespace {

using G = Good;
using B = BuildingType;

// Koszt budowy z listy par (towar, ilość).
GoodCounts cost(std::initializer_list<std::pair<Good, int>> items) {
    GoodCounts c;
    for (const auto& [g, n] : items) c[g] += n;
    return c;
}

// Tabela towarów - kolejność jak w enum Good.
std::vector<GoodDef> makeGoods() {
    return {
        {"brak", {0.5f, 0.5f, 0.5f}, 1},
        {"Kłody", {0.45f, 0.30f, 0.15f}, 1},
        {"Deski", {0.80f, 0.62f, 0.38f}, 1},
        {"Kamień", {0.60f, 0.60f, 0.62f}, 1},
        {"Ryba", {0.55f, 0.70f, 0.85f}, 1},
        {"Mięso", {0.75f, 0.25f, 0.22f}, 1},
        {"Skóra", {0.55f, 0.40f, 0.28f}, 1},
        {"Odzież skórzana", {0.62f, 0.45f, 0.25f}, 1},
        {"Glina", {0.70f, 0.45f, 0.30f}, 1},
        {"Tabliczka", {0.80f, 0.60f, 0.45f}, 1},
        {"Węgiel drzewny", {0.12f, 0.12f, 0.12f}, 1},
        {"Ruda brązu", {0.55f, 0.42f, 0.30f}, 1},
        {"Brąz", {0.80f, 0.55f, 0.25f}, 1},
        {"Włócznia", {0.70f, 0.60f, 0.40f}, 1, 3},   // tylko dla strażnic - brąz idzie też na Kamienny Krąg
        {"Cegła", {0.70f, 0.30f, 0.20f}, 2},
        {"Pszenica", {0.92f, 0.80f, 0.35f}, 2},
        {"Mąka", {0.95f, 0.93f, 0.85f}, 2},
        {"Chleb", {0.80f, 0.55f, 0.25f}, 2},
        {"Jęczmień", {0.85f, 0.75f, 0.40f}, 2},
        {"Chmiel", {0.45f, 0.70f, 0.30f}, 2},
        {"Piwo", {0.85f, 0.60f, 0.15f}, 2},
        {"Wełna", {0.95f, 0.95f, 0.90f}, 2},
        {"Tkanina wełniana", {0.70f, 0.30f, 0.30f}, 2},
        {"Ubranie wełniane", {0.30f, 0.35f, 0.65f}, 2},
        {"Len", {0.75f, 0.80f, 0.55f}, 2},
        {"Płótno", {0.90f, 0.88f, 0.80f}, 2},
        {"Ruda żelaza", {0.45f, 0.30f, 0.28f}, 2},
        {"Sztabka żelaza", {0.55f, 0.58f, 0.62f}, 2},
        {"Narzędzia", {0.50f, 0.50f, 0.55f}, 2},
        {"Miecz i tarcza", {0.65f, 0.65f, 0.70f}, 2, 4},
        {"Potaż", {0.85f, 0.85f, 0.80f}, 2},
        {"Piasek", {0.90f, 0.82f, 0.60f}, 2},
        {"Szkło", {0.70f, 0.90f, 0.95f}, 2},
        {"Papier", {0.97f, 0.96f, 0.90f}, 2},
        {"Księga", {0.50f, 0.25f, 0.20f}, 2},
    };
}

// Budynek z listy pól (skrót do czytelnej tabeli poniżej).
BuildingDef def(std::string_view name, int epoch, BuildingKind kind, GoodCounts c, int workers = 0) {
    BuildingDef d;
    d.name = name;
    d.epoch = epoch;
    d.kind = kind;
    d.cost = c;
    d.workers = workers;
    d.workerClass = 1;
    return d;
}

// Tabela budynków - kolejność jak w enum BuildingType.
std::vector<BuildingDef> makeBuildings() {
    std::vector<BuildingDef> t(kBuildingTypeCount);
    using K = BuildingKind;
    auto& d = t;

    // ---------------- Epoka I ----------------
    d[bi(B::TownHall)] = def("Ratusz", 1, K::Store, cost({{G::Planks, 20}, {G::Stone, 20}}));
    d[bi(B::TownHall)].size = 3;
    d[bi(B::TownHall)].capacity = 400;   // magazyn
    d[bi(B::TownHall)].culture = 2;

    d[bi(B::Hut)] = def("Chata Osadnika", 1, K::House, cost({{G::Planks, 4}, {G::Stone, 2}}));
    d[bi(B::Hut)].capacity = 8;
    d[bi(B::Hut)].buildTime = 12.0f;

    d[bi(B::Well)] = def("Studnia", 1, K::Service, cost({{G::Planks, 1}, {G::Stone, 4}}));
    d[bi(B::Well)].size = 1;
    d[bi(B::Well)].service = Service::Water;
    d[bi(B::Well)].range = 45.0f;
    d[bi(B::Well)].buildTime = 8.0f;

    d[bi(B::Market)] = def("Targ", 1, K::Market, cost({{G::Planks, 5}, {G::Stone, 3}}), 1);
    d[bi(B::Market)].range = 60.0f;
    d[bi(B::Market)].capacity = 40;

    d[bi(B::Campfire)] = def("Ognisko Rady", 1, K::Service, cost({{G::Planks, 3}, {G::Stone, 3}}));
    d[bi(B::Campfire)].service = Service::Community;
    d[bi(B::Campfire)].range = 55.0f;
    d[bi(B::Campfire)].culture = 2;

    d[bi(B::Fisher)] = def("Chata Rybaka", 1, K::SiteProducer, cost({{G::Planks, 4}, {G::Stone, 2}}), 1);
    d[bi(B::Fisher)].recipe = {{}, {{G::Fish, 1}}, 8.0f};
    d[bi(B::Fisher)].site = SiteNeed::NearWater;
    d[bi(B::Fisher)].range = 24.0f;

    d[bi(B::Hunter)] = def("Chata Łowczego", 1, K::Gatherer, cost({{G::Planks, 4}, {G::Stone, 2}}), 1);
    d[bi(B::Hunter)].recipe = {{}, {{G::Meat, 1}, {G::Hide, 1}}, 12.0f};
    d[bi(B::Hunter)].site = SiteNeed::NearTrees;
    d[bi(B::Hunter)].range = 40.0f;

    d[bi(B::Woodcutter)] = def("Chata Drwala", 1, K::Gatherer, cost({{G::Planks, 4}, {G::Stone, 1}}), 1);
    d[bi(B::Woodcutter)].recipe = {{}, {{G::Logs, 1}}, 6.0f};
    d[bi(B::Woodcutter)].site = SiteNeed::NearTrees;
    d[bi(B::Woodcutter)].range = 36.0f;

    d[bi(B::Forester)] = def("Leśniczy", 1, K::Planter, cost({{G::Planks, 2}, {G::Stone, 1}}), 1);
    d[bi(B::Forester)].recipe = {{}, {}, 15.0f};
    d[bi(B::Forester)].range = 30.0f;

    d[bi(B::Sawmill)] = def("Tartak", 1, K::Workshop, cost({{G::Planks, 6}, {G::Stone, 2}}), 1);
    d[bi(B::Sawmill)].recipe = {{{G::Logs, 1}}, {{G::Planks, 1}}, 4.0f};

    d[bi(B::Quarry)] = def("Kamieniołom", 1, K::Gatherer, cost({{G::Planks, 4}, {G::Stone, 4}}), 1);
    d[bi(B::Quarry)].recipe = {{}, {{G::Stone, 1}}, 8.0f};
    d[bi(B::Quarry)].site = SiteNeed::NearRocks;
    d[bi(B::Quarry)].range = 36.0f;

    d[bi(B::Tanner)] = def("Garbarz", 1, K::Workshop, cost({{G::Planks, 5}, {G::Stone, 3}}), 1);
    d[bi(B::Tanner)].recipe = {{{G::Hide, 1}}, {{G::LeatherClothes, 1}}, 10.0f};

    d[bi(B::ClayPit)] = def("Glinianka", 1, K::SiteProducer, cost({{G::Planks, 4}, {G::Stone, 2}}), 1);
    d[bi(B::ClayPit)].recipe = {{}, {{G::Clay, 1}}, 8.0f};
    d[bi(B::ClayPit)].site = SiteNeed::NearWater;
    d[bi(B::ClayPit)].range = 24.0f;

    d[bi(B::Scriptorium)] = def("Skryptorium", 1, K::Workshop, cost({{G::Planks, 6}, {G::Stone, 3}}), 1);
    d[bi(B::Scriptorium)].recipe = {{{G::Clay, 1}}, {{G::Tablet, 1}}, 12.0f};

    d[bi(B::Library)] = def("Biblioteka", 1, K::Library, cost({{G::Planks, 8}, {G::Stone, 6}}), 1);
    d[bi(B::Library)].size = 3;
    d[bi(B::Library)].capacity = 12;
    d[bi(B::Library)].culture = 1;

    d[bi(B::CharcoalKiln)] = def("Mielerz", 1, K::Workshop, cost({{G::Planks, 4}, {G::Stone, 3}}), 1);
    d[bi(B::CharcoalKiln)].recipe = {{{G::Logs, 2}}, {{G::Charcoal, 1}}, 12.0f};

    d[bi(B::BronzeMine)] = def("Kopalnia rudy brązu", 1, K::SiteProducer, cost({{G::Planks, 5}, {G::Stone, 4}}), 1);
    d[bi(B::BronzeMine)].recipe = {{}, {{G::BronzeOre, 1}}, 9.0f};
    d[bi(B::BronzeMine)].site = SiteNeed::OnBronzeOre;

    d[bi(B::BronzeFoundry)] = def("Odlewnia brązu", 1, K::Workshop, cost({{G::Planks, 8}, {G::Stone, 6}}), 2);
    d[bi(B::BronzeFoundry)].recipe = {{{G::BronzeOre, 1}, {G::Charcoal, 1}}, {{G::Bronze, 1}}, 14.0f};

    d[bi(B::Bronzesmith)] = def("Brązownik", 1, K::Workshop, cost({{G::Planks, 7}, {G::Stone, 5}}), 1);
    d[bi(B::Bronzesmith)].recipe = {{{G::Bronze, 1}}, {{G::Spear, 1}}, 10.0f};

    d[bi(B::Watchtower)] = def("Strażnica", 1, K::Watchtower, cost({{G::Planks, 6}, {G::Stone, 6}}), 1);
    d[bi(B::Watchtower)].range = 54.0f;   // promień zajmowanego terenu
    d[bi(B::Watchtower)].culture = 1;

    d[bi(B::Shrine)] = def("Kapliczka", 1, K::Service, cost({{G::Planks, 4}, {G::Stone, 6}}));
    d[bi(B::Shrine)].service = Service::Community;
    d[bi(B::Shrine)].range = 60.0f;
    d[bi(B::Shrine)].culture = 4;

    d[bi(B::StoneCircle)] = def("Kamienny Krąg", 1, K::Monument, cost({{G::Stone, 40}, {G::Planks, 20}, {G::Bronze, 10}}));
    d[bi(B::StoneCircle)].size = 4;
    d[bi(B::StoneCircle)].buildTime = 60.0f;
    d[bi(B::StoneCircle)].culture = 6;

    // ---------------- Epoka II ----------------
    d[bi(B::Townhouse)] = def("Kamienica", 2, K::House, cost({{G::Planks, 10}, {G::Stone, 6}, {G::Brick, 4}}));
    d[bi(B::Townhouse)].capacity = 10;

    d[bi(B::Brickworks)] = def("Cegielnia", 2, K::Workshop, cost({{G::Planks, 6}, {G::Stone, 4}, {G::Tools, 1}}), 1);
    d[bi(B::Brickworks)].recipe = {{{G::Clay, 1}, {G::Logs, 1}}, {{G::Brick, 1}}, 10.0f};

    d[bi(B::Temple)] = def("Świątynia", 2, K::Service, cost({{G::Planks, 10}, {G::Stone, 8}, {G::Tools, 3}}), 1);
    d[bi(B::Temple)].service = Service::Temple;
    d[bi(B::Temple)].range = 80.0f;
    d[bi(B::Temple)].culture = 6;
    d[bi(B::Temple)].size = 3;

    d[bi(B::Bathhouse)] = def("Łaźnia", 2, K::Service, cost({{G::Planks, 8}, {G::Stone, 8}, {G::Tools, 3}}), 1);
    d[bi(B::Bathhouse)].service = Service::Bath;
    d[bi(B::Bathhouse)].range = 70.0f;

    auto farm = [&](B type, std::string_view name, Good out, int plots) {
        d[bi(type)] = def(name, 2, K::Farm, cost({{G::Planks, 6}, {G::Stone, 2}, {G::Tools, 1}}), 2);
        d[bi(type)].recipe = {{}, {{out, 1}}, 4.0f};   // cykl = czas siania / zbioru jednego poletka
        d[bi(type)].fieldPlots = plots;
        d[bi(type)].range = 21.0f;
    };
    farm(B::WheatFarm, "Farma Pszenicy", G::Wheat, 6);
    farm(B::BarleyFarm, "Farma Jęczmienia", G::Barley, 6);
    farm(B::HopFarm, "Farma Chmielu", G::Hops, 4);
    farm(B::FlaxFarm, "Farma Lnu", G::Flax, 6);
    farm(B::SheepFarm, "Farma Owiec", G::Wool, 3);

    auto workshop = [&](B type, std::string_view name, GoodCounts c, int workers, Recipe r) {
        d[bi(type)] = def(name, 2, K::Workshop, c, workers);
        d[bi(type)].recipe = std::move(r);
    };
    workshop(B::Mill, "Młyn", cost({{G::Planks, 10}, {G::Stone, 4}, {G::Tools, 3}}), 1, {{{G::Wheat, 1}}, {{G::Flour, 1}}, 6.0f});
    workshop(B::Bakery, "Piekarnia", cost({{G::Planks, 8}, {G::Stone, 4}, {G::Tools, 2}}), 1,
             {{{G::Flour, 1}, {G::Logs, 1}}, {{G::Bread, 2}}, 8.0f});
    workshop(B::Brewery, "Browar", cost({{G::Planks, 8}, {G::Stone, 4}, {G::Tools, 3}}), 1,
             {{{G::Barley, 1}, {G::Hops, 1}}, {{G::Beer, 2}}, 12.0f});
    d[bi(B::Tavern)] = def("Tawerna", 2, K::Service, cost({{G::Planks, 8}, {G::Stone, 6}, {G::Tools, 2}}), 1);
    d[bi(B::Tavern)].service = Service::Tavern;
    d[bi(B::Tavern)].range = 60.0f;
    d[bi(B::Tavern)].culture = 3;
    d[bi(B::Tavern)].recipe = {{{G::Beer, 1}}, {}, 30.0f};   // zużywa piwo, żeby usługa działała
    workshop(B::Spinnery, "Przędzalnia", cost({{G::Planks, 8}, {G::Stone, 3}, {G::Tools, 2}}), 1,
             {{{G::Wool, 1}}, {{G::WoolCloth, 1}}, 6.0f});
    workshop(B::Tailor, "Krawiec", cost({{G::Planks, 6}, {G::Stone, 3}, {G::Tools, 2}}), 1,
             {{{G::WoolCloth, 1}}, {{G::WoolClothes, 1}}, 8.0f});
    workshop(B::LinenWeaver, "Tkacz lnu", cost({{G::Planks, 5}, {G::Stone, 2}, {G::Tools, 1}}), 1,
             {{{G::Flax, 1}}, {{G::Linen, 1}}, 8.0f});

    d[bi(B::IronMine)] = def("Kopalnia Żelaza", 2, K::SiteProducer, cost({{G::Planks, 8}, {G::Stone, 6}, {G::Bronze, 3}}), 1);
    d[bi(B::IronMine)].recipe = {{{G::Bread, 1}}, {{G::IronOre, 2}}, 9.0f};
    d[bi(B::IronMine)].recipe.altInputs = {{G::Meat, 1}};   // kopalnia zjada chleb albo mięso
    d[bi(B::IronMine)].site = SiteNeed::OnIronOre;
    workshop(B::IronSmelter, "Huta Żelaza", cost({{G::Planks, 12}, {G::Stone, 8}, {G::Bronze, 4}}), 2,
             {{{G::IronOre, 1}, {G::Charcoal, 1}}, {{G::IronBar, 1}}, 14.0f});
    workshop(B::Toolsmith, "Kuźnia Narzędzi", cost({{G::Planks, 10}, {G::Stone, 6}, {G::Bronze, 4}}), 1,
             {{{G::IronBar, 1}, {G::Logs, 1}}, {{G::Tools, 1}}, 12.0f});
    workshop(B::Armorer, "Płatnerz", cost({{G::Planks, 10}, {G::Stone, 6}, {G::Tools, 4}}), 1,
             {{{G::IronBar, 1}}, {{G::Weapons, 1}}, 12.0f});
    workshop(B::AshKiln, "Popielnik", cost({{G::Planks, 4}, {G::Stone, 2}}), 1, {{{G::Logs, 1}}, {{G::Potash, 1}}, 10.0f});
    d[bi(B::SandPit)] = def("Piaskownia", 2, K::SiteProducer, cost({{G::Planks, 4}, {G::Stone, 2}, {G::Tools, 1}}), 1);
    d[bi(B::SandPit)].recipe = {{}, {{G::Sand, 1}}, 8.0f};
    d[bi(B::SandPit)].site = SiteNeed::NearShore;
    d[bi(B::SandPit)].range = 24.0f;
    workshop(B::Glassworks, "Huta Szkła", cost({{G::Planks, 10}, {G::Stone, 6}, {G::Tools, 4}}), 1,
             {{{G::Sand, 1}, {G::Potash, 1}}, {{G::Glass, 1}}, 12.0f});
    workshop(B::PaperMill, "Papiernia", cost({{G::Planks, 10}, {G::Stone, 4}, {G::Tools, 3}}), 1,
             {{{G::Logs, 1}}, {{G::Paper, 1}}, 10.0f});
    workshop(B::BookScriptorium, "Skryptorium Średniowieczne", cost({{G::Planks, 8}, {G::Stone, 4}, {G::Tools, 3}}), 1,
             {{{G::Paper, 1}}, {{G::Book, 1}}, 12.0f});
    d[bi(B::University)] = def("Uniwersytet", 2, K::Monument,
                               cost({{G::Planks, 30}, {G::Stone, 30}, {G::Brick, 20}, {G::Tools, 12}, {G::Book, 20}, {G::Glass, 20}}));
    d[bi(B::University)].size = 4;
    d[bi(B::University)].buildTime = 90.0f;
    d[bi(B::University)].culture = 10;
    d[bi(B::Warehouse)] = def("Skład", 2, K::Store, cost({{G::Planks, 10}, {G::Stone, 6}, {G::Tools, 2}}));
    d[bi(B::Warehouse)].capacity = 200;
    d[bi(B::Warehouse)].size = 3;

    // Mieszczanie pracują w rzemiośle wyższym Ep. II. Młyn, Piekarnia i Kuźnia Narzędzi zostają dla Osadników -
    // inaczej rozruch Ep. II stoi (Mieszczanie powstają dopiero z awansu chat, który wymaga działającej gospodarki).
    for (B type : {B::Brewery, B::Spinnery, B::Tailor, B::Armorer, B::Glassworks, B::PaperMill, B::BookScriptorium,
                   B::Temple, B::Bathhouse, B::Tavern}) {
        d[bi(type)].workerClass = 2;
    }
    return t;
}

// Tabela technologii - kolejność jak w enum Tech.
std::vector<TechDef> makeTechs() {
    using T = Tech;
    std::vector<TechDef> t(kTechCount);
    auto set = [&](T id, std::string_view name, int epoch, int c, std::vector<T> req, std::vector<B> unlocks,
                   std::string_view effect = {}) {
        t[ti(id)] = {name, epoch, c, std::move(req), std::move(unlocks), effect};
    };
    set(T::Woodworking, "Obróbka Drewna", 1, 20, {}, {}, "Tartak +50%, Drwal +25%");
    set(T::Tanning, "Garbarstwo", 1, 30, {}, {B::Tanner});
    set(T::Shrines, "Kapliczki", 1, 30, {}, {B::Shrine});
    set(T::WheelAxle, "Koło i Oś", 1, 50, {T::Woodworking}, {}, "taczka: tragarz niesie 2 sztuki na krótkich trasach");
    set(T::CoastalBoats, "Szkutnictwo Przybrzeżne", 1, 60, {T::Woodworking}, {}, "Rybak +50%");
    set(T::Agriculture, "Rolnictwo", 1, 40, {}, {}, "wymagane dla farm Epoki II");
    set(T::BronzeWorking, "Brązownictwo", 1, 80, {},
        {B::CharcoalKiln, B::BronzeMine, B::BronzeFoundry, B::Bronzesmith, B::Watchtower});
    set(T::IronWorking, "Obróbka Żelaza", 1, 120, {T::BronzeWorking}, {B::StoneCircle},
        "warunek Epoki II; w Ep. II: kopalnia żelaza, huta, kuźnia");

    set(T::Brickmaking, "Ceglarstwo", 2, 80, {}, {B::Brickworks});
    set(T::Milling, "Młynarstwo", 2, 100, {T::Agriculture}, {B::WheatFarm, B::Mill, B::Bakery});
    set(T::Brewing, "Piwowarstwo", 2, 120, {T::Agriculture}, {B::BarleyFarm, B::HopFarm, B::Brewery, B::Tavern});
    set(T::Husbandry, "Hodowla", 2, 120, {T::Agriculture}, {B::SheepFarm, B::Spinnery, B::Tailor});
    set(T::Religion, "Religia", 2, 100, {}, {B::Temple});
    set(T::Hygiene, "Higiena", 2, 100, {T::Brickmaking}, {B::Bathhouse});
    set(T::Paving, "Brukowanie", 2, 80, {}, {}, "droga brukowana +40% prędkości");
    set(T::DonkeyBreeding, "Hodowla Osłów", 2, 80, {T::Husbandry}, {}, "osły w puli tragarzy");
    set(T::CartsDepots, "Wozy i Składy", 2, 120, {T::WheelAxle}, {B::Warehouse});
    set(T::StockLimits, "Limity Zapasów", 2, 60, {}, {}, "limity zapasów w magazynach");
    set(T::WaterMechanics, "Mechanika Wodna", 2, 150, {}, {}, "koło wodne i wały");
    set(T::Windmills, "Wiatraki", 2, 120, {T::WaterMechanics}, {}, "wiatrak");
    set(T::LinenWeaving, "Tkactwo Lnu", 2, 80, {T::Agriculture}, {B::FlaxFarm, B::LinenWeaver});
    set(T::SeaShipbuilding, "Szkutnictwo Morskie", 2, 180, {T::CoastalBoats, T::LinenWeaving}, {}, "port, stocznia, koga");
    set(T::Glassmaking, "Szklarstwo", 2, 150, {T::Brickmaking}, {B::AshKiln, B::SandPit, B::Glassworks});
    set(T::Papermaking, "Papiernictwo", 2, 150, {T::WaterMechanics}, {B::PaperMill, B::BookScriptorium});
    set(T::Armoring, "Płatnerstwo", 2, 120, {}, {B::Armorer});
    set(T::CityLaw, "Prawo Miejskie", 2, 100, {T::Religion}, {}, "karty ustrojów");
    set(T::PrecisionMechanics, "Mechanika Precyzyjna", 2, 300, {T::WaterMechanics, T::Armoring}, {B::University},
        "warunek Epoki III");
    set(T::OceanNavigation, "Nawigacja Oceaniczna", 2, 300, {T::SeaShipbuilding}, {}, "warunek Epoki III");
    set(T::BasicChemistry, "Chemia Podstawowa", 2, 300, {T::Glassmaking, T::Papermaking}, {}, "warunek Epoki III");
    return t;
}

// Klasy mieszkańców: Osadnicy (1) i Mieszczanie (2).
std::vector<ClassDef> makeClasses() {
    ClassDef settlers{"Osadnicy", B::Hut,
                      {{"Żywność", {G::Fish, G::Meat, G::Bread}, 0.2f, true, false},
                       {"Opał", {G::Logs}, 0.1f, true, true},
                       {"Odzież", {G::LeatherClothes, G::WoolClothes}, 0.05f, false, false}},
                      {Service::Community},
                      {Service::Water}};
    ClassDef citizens{"Mieszczanie", B::Townhouse,
                      {{"Żywność", {G::Fish, G::Meat}, 0.15f, true, false},
                       {"Chleb", {G::Bread}, 0.15f, false, false},
                       {"Opał", {G::Logs}, 0.15f, true, true},
                       {"Ubranie wełniane", {G::WoolClothes}, 0.06f, false, false}},
                      {Service::Community, Service::Temple, Service::Bath, Service::Tavern},
                      {Service::Water}};
    return {settlers, citizens};
}

// Epoki: wielki projekt i warunki przejścia.
std::vector<EpochDef> makeEpochs() {
    return {
        {"Pradawna Osada", B::StoneCircle, {Tech::IronWorking}, 1, 50, {B::Library, B::Watchtower}},
        {"Wiek Rzemiosła i Żagli", B::University, {Tech::PrecisionMechanics, Tech::OceanNavigation, Tech::BasicChemistry},
         2, 200, {}},
    };
}

} // namespace

// Opis towaru (nazwa, kolor, epoka).
const GoodDef& goodDef(Good g) {
    static const std::vector<GoodDef> table = makeGoods();
    return table[static_cast<size_t>(g)];
}

// Opis budynku (koszt, receptura, zasięg...).
const BuildingDef& buildingDef(BuildingType t) {
    static const std::vector<BuildingDef> table = makeBuildings();
    return table[static_cast<size_t>(t)];
}

// Opis technologii (koszt, wymagania, odblokowane budynki).
const TechDef& techDef(Tech t) {
    static const std::vector<TechDef> table = makeTechs();
    return table[static_cast<size_t>(t)];
}

// Pierwsza technologia, która odblokowuje budynek; Count = dostępny bez technologii od startu swojej epoki.
Tech techForBuilding(BuildingType t) {
    for (int i = 0; i < kTechCount; ++i) {
        for (BuildingType u : techDef(static_cast<Tech>(i)).unlocks) {
            if (u == t) return static_cast<Tech>(i);
        }
    }
    return Tech::Count;
}

// Opis klasy mieszkańców (1 = Osadnicy, 2 = Mieszczanie).
const ClassDef& classDef(int cls) {
    static const std::vector<ClassDef> table = makeClasses();
    return table[static_cast<size_t>(std::clamp(cls, 1, kClassCount) - 1)];
}

// Opis epoki (1 lub 2): wielki projekt i warunki przejścia.
const EpochDef& epochDef(int epoch) {
    static const std::vector<EpochDef> table = makeEpochs();
    return table[static_cast<size_t>(std::clamp(epoch, 1, kEpochCount) - 1)];
}

// Pora roku: rok kYearSeconds dzielony na 4 równe części, gra zaczyna się wiosną.
Season seasonAt(float gameTime) {
    const float y = gameTime / kYearSeconds;
    const float frac = y - static_cast<float>(static_cast<int>(y));
    return static_cast<Season>(std::min(3, static_cast<int>(frac * 4.0f)));
}

// Nazwa pory roku do HUD.
std::string_view seasonName(Season s) {
    switch (s) {
    case Season::Spring: return "Wiosna";
    case Season::Summer: return "Lato";
    case Season::Autumn: return "Jesień";
    case Season::Winter: return "Zima";
    }
    return "";
}

} // namespace imperium
