/**
 * tests_economy.cpp - Testy gospodarki: budowa, drogi i tragarze, magazyny, produkcja, ludność, naprawy.
 *
 * Testy wołane są ze scenariusza SETTLERS_UITEST (runUiTestStep w app_tests.cpp), wynik: uiCheck -> log "[uitest]".
 */
#include <filesystem>
#include <set>
#include <random>
#include <nlohmann/json.hpp>
#include "app/settlers_app.h"
#include "test/world_test_access.h"

namespace settlers {

using TestAccess = WorldTestAccess;   // wejście testów do wnętrza World (world_test_access.h)

// Tłum wojska na drodze budowniczych, plac bez dojścia, budynek postawiony na jednostkach.
void SettlersApp::crowdAndAccessTest() {
    World& w = *world_;
    w.aiEnabled = false;
    w.debugSetStock(kPlayer, Resources::filled(150));
    const int castle = w.factions[kPlayer].castle;
    const Vec3 door = w.buildings[castle].door();

    // 1) Plac budowy ~45 jednostek przed bramą, a między nimi zwarty blok 20 żołnierzy
    Vec3 site{};
    bool found = false;
    for (int i = 0; i < 200 && !found; ++i) {
        const float a = i * 0.31f;
        const Vec3 p = w.snapToGrid(add(door, {std::sin(a) * 45.0f, 0.0f, std::cos(a) * 45.0f}));
        if (w.canPlace(BuildingType::House, p, kPlayer)) {
            site = p;
            found = true;
        }
    }
    uiCheck("znaleziono miejsce na test tłumu", found);
    if (found) {
        const Vec3 mid = lerp(door, site, 0.55f);
        std::vector<int> soldiers;
        for (int i = 0; i < 20; ++i) {
            soldiers.push_back(w.debugSpawnUnit(UnitType::Swordsman, kPlayer,
                                                {mid.x + (i % 5 - 2) * 3.5f, 0.0f, mid.z + (i / 5 - 2) * 3.5f}));
        }
        const int b = w.placeBuilding(BuildingType::House, site, kPlayer, false);
        w.autoConnectFlag(w.buildings[b].flag);   // tragarze donoszą materiały drogą
        float t = 0.0f;
        while (t < 180.0f && w.buildings[b].alive && !w.buildings[b].constructed) {
            w.update(0.1f);
            t += 0.1f;
        }
        LOG_INFO("[uitest] dom za tłumem wojska ukończony po {:.0f} s", t);
        uiCheck("budowniczowie i tragarze przechodzą przez tłum wojska", w.buildings[b].constructed && t < 120.0f);
    }

    // 2) Teren bez dojścia z zamku: szukamy przechodniej komórki w innym obszarze niż brama zamku
    const auto& nav = w.nav();
    const int castleRegion = nav.regionAt(door.x, door.z);
    Vec3 isolated{};
    bool haveIsolated = false;
    for (int cz = 10; cz < nav.height() - 10 && !haveIsolated; cz += 2) {
        for (int cx = 10; cx < nav.width() - 10 && !haveIsolated; cx += 2) {
            const Vec3 c = nav.cellCenter(cx, cz);
            const int r = nav.regionAt(c.x, c.z);
            if (r < 0 || r == castleRegion) continue;
            // obszar musi pomieścić dom z wejściem
            if (!nav.isAreaFree(c.x - 9, c.z - 9, c.x + 9, c.z + 13) || nav.regionAt(c.x, c.z + 10) != r) continue;
            isolated = w.snapToGrid(c);
            haveIsolated = true;
        }
    }
    if (!haveIsolated) {
        LOG_INFO("[uitest] na tej mapie nie ma odciętych obszarów - test dojścia pominięty");
    } else {
        std::string reason;
        // canPlace odrzuca też "poza terytorium" - sprawdzamy sam warunek dojścia
        const bool sameRegion = nav.sameRegion(door, add(isolated, {0.0f, 0.0f, 10.0f}));
        uiCheck("obszar odcięty od zamku wykryty", !sameRegion);
        const int b = w.placeBuilding(BuildingType::House, isolated, kPlayer, false);
        for (int i = 0; i < 400 && !w.buildings[b].unreachable; ++i) w.update(0.1f);
        uiCheck("plac budowy bez dojścia jest oznaczony", w.buildings[b].unreachable);
        w.demolish(b);
    }
    // canPlace z powodem "Brak dojścia" (dla obszaru odciętego w zasięgu terytorium)
    {
        std::string reason;
        bool sawAccess = false;
        const Vec3 c = w.buildings[castle].pos;
        for (int i = 0; i < 4000 && !sawAccess; ++i) {
            const float a = i * 0.0731f, r = 40.0f + (i % 37) * 4.0f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (!w.canPlace(BuildingType::House, p, kPlayer, &reason)) sawAccess = sawAccess || reason.find("dojścia") != std::string::npos;
        }
        LOG_INFO("[uitest] canPlace zgłosił 'Brak dojścia' w terytorium: {}", sawAccess ? "tak" : "nie (brak odciętych miejsc w zasięgu)");
    }

    // 3) Budynek postawiony na stojącej jednostce - jednostka wychodzi na zewnątrz
    Vec3 spot{};
    bool ok = false;
    for (int i = 0; i < 300 && !ok; ++i) {
        const float a = i * 0.53f, r = 50.0f + (i % 9) * 8.0f;
        const Vec3 p = w.snapToGrid(add(w.buildings[castle].pos, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
        if (w.canPlace(BuildingType::Barracks, p, kPlayer)) {
            spot = p;
            ok = true;
        }
    }
    if (ok) {
        const int u = w.debugSpawnUnit(UnitType::Archer, kPlayer, spot);
        w.placeBuilding(BuildingType::Barracks, spot, kPlayer, true);
        for (int i = 0; i < 40; ++i) w.update(0.1f);
        uiCheck("jednostka wychodzi z budynku postawionego na niej", w.nav().isWalkableWorld(w.units[u].pos.x, w.units[u].pos.z));
    }
}

// Naprawa budynku, leczenie jednostki i sygnalizacja braku surowca.
void SettlersApp::repairHealResourceTest() {
    world_->debugSetStock(kPlayer, Resources::filled(100));   // deski na naprawę
    World& w = *world_;
    // Naprawa: uszkodzony dom
    int house = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (b.alive && b.faction == kPlayer && b.constructed && b.type == BuildingType::House) house = static_cast<int>(i);
    }
    int soldier = -1;
    for (size_t i = 0; i < w.units.size(); ++i) {
        if (w.units[i].alive && w.units[i].faction == kPlayer && w.units[i].type == UnitType::Swordsman) soldier = static_cast<int>(i);
    }
    const float houseMax = buildingDef(BuildingType::House).maxHp;
    w.buildings[house].hp = houseMax * 0.35f;
    w.buildings[house].lastDamagedTime = w.gameTime;
    w.units[soldier].hp = 20.0f;
    w.units[soldier].lastDamagedTime = w.gameTime;
    const int woodBefore = w.factions[kPlayer].res[CarryType::Planks];
    bool sawRepairer = false;
    for (int i = 0; i < 1500; ++i) {
        w.update(0.1f);
        sawRepairer = sawRepairer || w.repairersOf(house) > 0;
    }
    LOG_INFO("[uitest] dom: {:.0f}/{:.0f} PŻ, zużyte deski: {}, żołnierz: {:.0f} PŻ", w.buildings[house].hp, houseMax,
             woodBefore - w.factions[kPlayer].res[CarryType::Planks], w.units[soldier].hp);
    uiCheck("osadnicy naprawiają uszkodzony budynek", sawRepairer && w.buildings[house].hp >= houseMax * 0.99f);
    w.buildings[house].repairBlocked = true;   // stary zapis: znacznik został po naprawie
    w.update(0.1f);
    uiCheck("pełny budynek nie pokazuje braku desek do naprawy", !w.buildings[house].repairBlocked);
    // Rzeczywisty brak 1 PŻ nie może utknąć poniżej dawnego progu 97%.
    w.buildings[house].hp = houseMax - 1.0f;
    w.buildings[house].repairCredit = 0.0f;
    w.buildings[house].repairBlocked = true;
    w.buildings[house].lastDamagedTime = w.gameTime - 100.0f;
    const int planksBeforeSmallRepair = w.factions[kPlayer].res[CarryType::Planks];
    uiCheck("małe rzeczywiste uszkodzenie ma zlecenie naprawy", w.needsRepair(w.buildings[house]));
    for (int i = 0; i < 1500 && w.buildings[house].hp < houseMax; ++i) w.update(0.1f);
    uiCheck("stary znacznik braku desek nie blokuje naprawy z magazynu",
            w.buildings[house].hp == houseMax && !w.buildings[house].repairBlocked &&
            w.factions[kPlayer].res[CarryType::Planks] < planksBeforeSmallRepair);
    // Naprawa może wziąć deski z połączonej flagi, gdy w magazynach ich nie ma.
    FactionState& fs = w.factions[kPlayer];
    const int oldPlankLimit = fs.stockLimit[static_cast<int>(CarryType::Planks)];
    fs.stockLimit[static_cast<int>(CarryType::Planks)] = 0;   // tragarze nie zabiorą desek z flagi
    for (auto& b : w.buildings) {
        if (b.alive && b.faction == kPlayer && storageCapacity(b.type) > 0) b.stock[CarryType::Planks] = 0;
    }
    w.refreshFactionResources();
    int woodFlag = -1;
    for (size_t i = 0; i < w.flags.size(); ++i) {
        const Flag& fl = w.flags[i];
        if (fl.alive && fl.faction == kPlayer && fl.connected && fl.building < 0) {
            woodFlag = static_cast<int>(i);
            break;
        }
    }
    if (woodFlag >= 0) {
        w.flags[woodFlag].goods.push_back(CarryType::Planks);
        w.flags[woodFlag].goods.push_back(CarryType::Planks);
        w.flags[woodFlag].reserved[static_cast<int>(CarryType::Planks)] = 0;
        w.buildings[house].hp = houseMax * 0.6f;
        w.buildings[house].lastDamagedTime = w.gameTime - 100.0f;
        w.buildings[house].repairBlocked = true;
        const float before = w.buildings[house].hp;
        for (int i = 0; i < 200; ++i) w.update(0.1f);
        const int planksOnFlag = static_cast<int>(std::count(w.flags[woodFlag].goods.begin(), w.flags[woodFlag].goods.end(),
                                                             CarryType::Planks));
        LOG_INFO("[uitest] naprawa z flagi: {:.0f} -> {:.0f} PŻ, deski na fladze {}", before, w.buildings[house].hp,
                 planksOnFlag);
        uiCheck("naprawa bierze deski z flagi, gdy magazyny puste", w.buildings[house].hp > before + houseMax * 0.03f &&
                                                                     planksOnFlag < 2);
    } else {
        LOG_INFO("[uitest] brak flagi poza magazynem - test naprawy z flagi pominięty");
    }
    fs.stockLimit[static_cast<int>(CarryType::Planks)] = oldPlankLimit;
    uiCheck("jednostka poza walką się leczy", w.units[soldier].hp >= unitDef(UnitType::Swordsman).maxHp * 0.99f);

    // Brak surowca: drwal bez drzew w zasięgu
    int woodcutter = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (b.alive && b.faction == kPlayer && b.constructed && b.type == BuildingType::Woodcutter) woodcutter = static_cast<int>(i);
    }
    for (auto& n : w.nodes) {
        if (n.kind == NodeKind::Tree) n.amount = 0;
    }
    bool msg = false;
    for (int i = 0; i < 600; ++i) {
        w.update(0.1f);
        for (const auto& m : w.messages) msg = msg || m.text.find("BRAK DRZEW") != std::string::npos;
    }
    uiCheck("drwal sygnalizuje brak drzew", woodcutter >= 0 && w.buildings[woodcutter].lacksResources);
    uiCheck("komunikat o braku drzew", msg);
}

// Góry, kopalnia i leśniczy:
//  1. ośnieżone szczyty są nieprzechodnie, a zbocza poniżej linii śniegu w większości dostępne,
//  2. kopalnia w górach (w terytorium gracza) daje kamień bez skał na powierzchni,
//  3. leśniczy sadzi drzewa, które po kTreeGrowSeconds wyrastają.
void SettlersApp::mountainBuildingsTest() {
    World& w = *world_;
    w.aiEnabled = false;
    w.debugSetStock(kPlayer, Resources::filled(150));
    const auto& nav = w.nav();

    // 1. Śnieg i zbocza
    int snowCells = 0, snowWalkable = 0, slopeCells = 0, slopeWalkable = 0;
    for (int cz = 0; cz < nav.height(); ++cz) {
        for (int cx = 0; cx < nav.width(); ++cx) {
            const Vec3 c = nav.cellCenter(cx, cz);
            const float h = w.heightAt(c.x, c.z);
            if (h > kSnowLine) {
                ++snowCells;
                if (nav.isWalkable(cx, cz)) ++snowWalkable;
            } else if (h > kMountainLevel) {
                ++slopeCells;
                if (!nav.isStaticBlocked(cx, cz)) ++slopeWalkable;
            }
        }
    }
    LOG_INFO("[uitest] teren: śnieg {} komórek (dostępnych {}), góry poniżej śniegu {} komórek (dostępnych {}%)", snowCells,
             snowWalkable, slopeCells, slopeCells > 0 ? slopeWalkable * 100 / slopeCells : 0);
    uiCheck("ośnieżone szczyty są niedostępne", snowWalkable == 0);
    uiCheck("zbocza gór w większości dostępne", slopeCells > 0 && slopeWalkable * 100 / slopeCells >= 60);

    // Miejsce na budynek w terytorium gracza (pierścienie wokół zamku)
    const Vec3 castlePos = w.buildings[w.factions[kPlayer].castle].pos;
    auto findSpot = [&](BuildingType type, Vec3& out) {
        for (float r = 40.0f; r < 175.0f; r += 8.0f) {
            for (int k = 0; k < 48; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 48.0f;
                const Vec3 p = w.snapToGrid(add(castlePos, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(type, p, kPlayer)) {
                    out = p;
                    return true;
                }
            }
        }
        return false;
    };

    // 2. Kopalnia
    Vec3 mineSpot;
    const bool haveMine = findSpot(BuildingType::Mine, mineSpot);
    uiCheck("jest miejsce na kopalnię w górach przy bazie", haveMine);
    std::string reason;
    w.canPlace(BuildingType::Mine, add(castlePos, {0.0f, 0.0f, 40.0f}), kPlayer, &reason);   // nizina przy zamku
    LOG_INFO("[uitest] kopalnia na nizinie: \"{}\"", reason);
    if (haveMine) {
        const int mine = w.placeBuilding(BuildingType::Mine, mineSpot, kPlayer, true);
        w.autoConnectFlag(w.buildings[mine].flag);   // górnik potrzebuje żywności dowiezionej drogą
        for (int i = 0; i < 2400 && w.buildings[mine].produced < 2; ++i) w.update(0.1f);
        LOG_INFO("[uitest] kopalnia: wysokość {:.0f}, dostaw kamienia: {}", w.buildings[mine].pos.y, w.buildings[mine].produced);
        uiCheck("kopalnia wydobywa kamień", w.buildings[mine].produced >= 2);
    }

    // 3. Leśniczy
    Vec3 forestSpot;
    if (findSpot(BuildingType::Forester, forestSpot)) {
        const int forester = w.placeBuilding(BuildingType::Forester, forestSpot, kPlayer, true);
        const float until = w.gameTime + 60.0f + kTreeGrowSeconds + 10.0f;
        while (w.gameTime < until) w.update(0.1f);
        int growing = 0;
        for (const auto& n : w.nodes) {
            if (n.alive && n.kind == NodeKind::Tree && n.growth < 1.0f) ++growing;
        }
        const int planted = w.buildings[forester].produced;
        LOG_INFO("[uitest] leśniczy: posadzone {}, nadal rośnie {}, wyrosło {}", planted, growing, planted - growing);
        uiCheck("leśniczy sadzi drzewa", planted >= 3);
        uiCheck("posadzone drzewa wyrastają", planted - growing >= 1);
    } else {
        uiCheck("jest miejsce na leśniczego", false);
    }
}

// Transport towarów (wspólna pula tragarzy):
//  1. drwal bez drogi zapełnia flagę (kFlagCapacity) i wstrzymuje produkcję,
//  2. droga do zamku (autoConnectFlag) - tragarze niosą drewno całą trasą do zamku,
//  3. ręczna liczba tragarzy jest utrzymywana,
//  4. dostawy: materiały na plac budowy (dom zostaje ukończony) i koszt szkolenia do koszar,
//  5. pełny zamek - towary trafiają do Magazynu; zamek nie przekracza pojemności.
void SettlersApp::economyRoadTest() {
    World& w = *world_;
    w.aiEnabled = false;
    w.debugSetStock(kPlayer, Resources{{CarryType::Planks, 40}, {CarryType::Stone, 40}, {CarryType::Bread, 40}});
    const int castle = w.factions[kPlayer].castle;
    const Vec3 c = w.buildings[castle].pos;
    for (int i = 0; i < 8; ++i) w.debugSpawnUnit(UnitType::Settler, kPlayer, w.buildings[castle].door());
    FactionState& fs = w.factions[kPlayer];

    auto findSpot = [&](BuildingType type, float minR, float maxR, Vec3& out) {
        for (float r = minR; r < maxR; r += 6.0f) {
            for (int k = 0; k < 40; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 40.0f + r * 0.01f;
                const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(type, p, kPlayer)) {
                    out = p;
                    return true;
                }
            }
        }
        return false;
    };
    auto carriers = [&]() {
        int n = 0;
        for (const auto& u : w.units) {
            if (u.alive && u.faction == kPlayer &&
                (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait || u.state == UnitState::CarrierWalk)) ++n;
        }
        return n;
    };
    Vec3 spot;
    if (!findSpot(BuildingType::Woodcutter, 75.0f, 150.0f, spot)) {
        uiCheck("jest miejsce na drwala do testu transportu", false);
        return;
    }
    const int wc = w.placeBuilding(BuildingType::Woodcutter, spot, kPlayer, true);
    const int wcFlag = w.buildings[wc].flag;

    // 1. Bez drogi
    for (int i = 0; i < 6000 && !w.buildings[wc].outputBlocked; ++i) w.update(0.1f);
    LOG_INFO("[uitest] drwal bez drogi: na fladze {} towarów, wstrzymany: {}", w.flags[wcFlag].goods.size(),
             w.buildings[wc].outputBlocked ? "tak" : "nie");
    uiCheck("warsztat bez drogi zapełnia flagę i wstrzymuje produkcję",
            w.buildings[wc].outputBlocked && w.flags[wcFlag].goods.size() + kGoodsPerTrip > static_cast<size_t>(kFlagCapacity));

    // 2. Droga do zamku. Zamek opróżniamy - warsztaty z wcześniejszych testów też dowożą do niego towary.
    //    Limit zapasu drewna wyłączony (test transportu, limity sprawdza storageJamTest).
    fs.stockLimit[static_cast<int>(CarryType::Wood)] = kNoStockLimit;
    w.debugSetStock(kPlayer, Resources{});
    const int producedBefore = w.buildings[wc].produced;
    std::string reason;
    const bool connected = w.autoConnectFlag(wcFlag, &reason);
    LOG_INFO("[uitest] droga drwal-zamek: {} {}", connected ? "zbudowana" : "BRAK", reason);
    uiCheck("autoConnectFlag łączy warsztat drogą z zamkiem", connected);
    {   // Siatki dróg: usunięcie dróg zwalnia ich siatki (wcześniej każda budowa / rozbiórka zostawiała je w VRAM).
        const size_t withRoads = engine_.getMeshManager()->meshCount();
        std::vector<int> roadIds;
        for (size_t r = 0; r < w.roads.size(); ++r) {
            if (w.roads[r].alive && (w.roads[r].flagA == wcFlag || w.roads[r].flagB == wcFlag)) roadIds.push_back(static_cast<int>(r));
        }
        for (int r : roadIds) w.removeRoad(r);
        const size_t without = engine_.getMeshManager()->meshCount();
        LOG_INFO("[uitest] siatki dróg: {} odcinków przy drwalu, siatek {} -> {} po usunięciu", roadIds.size(), withRoads, without);
        uiCheck("usunięcie drogi zwalnia jej siatkę", !roadIds.empty() && without + roadIds.size() <= withRoads);
        w.autoConnectFlag(wcFlag, &reason);   // droga z powrotem - dalsza część testu jej potrzebuje
    }
    for (int i = 0; i < 2400; ++i) w.update(0.1f);
    const int delivered = w.buildings[castle].stock[CarryType::Wood];
    const int produced = w.buildings[wc].produced - producedBefore;
    LOG_INFO("[uitest] po 240 s: drewno w zamku {}, drwal wznowił produkcję: {} kursów, tragarzy {}", delivered, produced,
             carriers());
    uiCheck("tragarze niosą drewno całą trasą do zamku", delivered >= 10);
    uiCheck("odbierane towary wznawiają produkcję warsztatu", produced >= 3);

    // 3. Ręczna liczba tragarzy
    fs.carrierAuto = false;
    fs.carrierTarget = 3;
    for (int i = 0; i < 300; ++i) w.update(0.1f);
    LOG_INFO("[uitest] ręcznie 3 tragarzy -> jest {}", carriers());
    uiCheck("liczba tragarzy ustawiona ręcznie jest utrzymywana", carriers() == 3);

    // Czekający tragarze nie mogą stać w jednym punkcie (wcześniej ghostTimer blokował rozpychanie
    // i cała grupa wyglądała na mapie jak pojedyncza jednostka, dopóki nie dostała zlecenia).
    fs.carrierTarget = 10;
    const int homeFlag = w.buildings[castle].flag;
    std::vector<int> waiting;
    for (int i = 0; i < 4; ++i) {
        const int id = w.debugSpawnUnit(UnitType::Settler, kPlayer, w.flags[homeFlag].pos);
        Unit& u = w.units[id];
        u.state = UnitState::CarrierWait;
        u.atFlag = homeFlag;
        u.timer = 0.0f;
        w.crowd().stopPassingThrough(u);
        u.path.clear();
        waiting.push_back(id);
    }
    for (int i = 0; i < 30; ++i) w.update(0.1f);
    float maxWaitDist = 0.0f;
    for (size_t a = 0; a < waiting.size(); ++a)
        for (size_t b = a + 1; b < waiting.size(); ++b)
            maxWaitDist = std::max(maxWaitDist, distanceXZ(w.units[waiting[a]].pos, w.units[waiting[b]].pos));
    LOG_INFO("[uitest] czekający tragarze: rozstaw {:.1f}", maxWaitDist);
    uiCheck("oczekujący tragarze rozpychają się i nie znikają w jednym punkcie", maxWaitDist > 1.0f);
    for (int id : waiting) w.debugKillUnit(id);
    fs.carrierAuto = true;

    // 4a. Dostawa materiałów na plac budowy
    w.debugSetStock(kPlayer, Resources{{CarryType::Planks, 60}, {CarryType::Stone, 40}, {CarryType::Bread, 10}});
    Vec3 houseSpot;
    if (findSpot(BuildingType::House, 40.0f, 120.0f, houseSpot)) {
        const int house = w.placeBuilding(BuildingType::House, houseSpot, kPlayer, false);
        w.autoConnectFlag(w.buildings[house].flag);
        int maxDelivered = 0;
        for (int i = 0; i < 3000 && !w.buildings[house].constructed; ++i) {
            w.update(0.1f);
            if (w.buildings[house].alive) maxDelivered = std::max(maxDelivered, w.buildings[house].delivered.total());
        }
        LOG_INFO("[uitest] dom: dowiezione materiały (max) {}/{}, ukończony: {}", maxDelivered,
                 buildingDef(BuildingType::House).cost.total(), w.buildings[house].constructed ? "tak" : "nie");
        uiCheck("tragarze dowożą materiały i dom zostaje ukończony", w.buildings[house].constructed);
        uiCheck("ukończony dom ma pełne PŻ (nie wymaga naprawy)",
                w.buildings[house].hp >= buildingDef(BuildingType::House).maxHp * 0.999f);
    } else {
        uiCheck("jest miejsce na dom do testu dostaw", false);
    }

    // 4b. Koszt szkolenia dowożony do koszar
    Vec3 barracksSpot;
    if (findSpot(BuildingType::Barracks, 40.0f, 140.0f, barracksSpot)) {
        const int bar = w.placeBuilding(BuildingType::Barracks, barracksSpot, kPlayer, true);
        for (int k = 0; k < 4; ++k) {   // miejsce w limicie ludności na nowego żołnierza
            Vec3 hs;
            if (findSpot(BuildingType::House, 30.0f, 160.0f, hs)) w.placeBuilding(BuildingType::House, hs, kPlayer, true);
        }
        w.debugSetStock(kPlayer, Resources{{CarryType::Planks, 60}, {CarryType::Stone, 40}, {CarryType::Bread, 30}, {CarryType::Fish, 30}, {CarryType::Weapons, 10}});
        for (size_t i = 0; i < w.units.size(); ++i) {   // żołnierze z wcześniejszych testów zajmują limit ludności
            if (w.units[i].alive && w.units[i].faction == kPlayer && w.units[i].type != UnitType::Settler) w.debugKillUnit(static_cast<int>(i));
        }
        w.update(0.1f);
        w.autoConnectFlag(w.buildings[bar].flag);
        int soldiersBefore = 0;
        for (const auto& u : w.units) soldiersBefore += (u.alive && u.faction == kPlayer && u.type == UnitType::Swordsman) ? 1 : 0;
        std::string why;
        const bool queued = w.queueTraining(bar, UnitType::Swordsman, &why);
        int soldiersAfter = soldiersBefore;
        for (int i = 0; i < 2400 && soldiersAfter == soldiersBefore; ++i) {
            w.update(0.1f);
            soldiersAfter = 0;
            for (const auto& u : w.units) soldiersAfter += (u.alive && u.faction == kPlayer && u.type == UnitType::Swordsman) ? 1 : 0;
        }
        LOG_INFO("[uitest] koszary: kolejka {} ({}), wyszkolono: {}, ludność {}/{}", queued ? "tak" : "nie", why,
                 soldiersAfter - soldiersBefore, w.factions[kPlayer].population, w.factions[kPlayer].popCap);
        uiCheck("koszt szkolenia trafia do koszar i żołnierz zostaje wyszkolony", queued && soldiersAfter > soldiersBefore);
    }

    // 5. Pełny zamek -> Magazyn
    w.debugSetStock(kPlayer, Resources{{CarryType::Stone, storageCapacity(BuildingType::Castle)}});
    Vec3 storeSpot;
    if (!findSpot(BuildingType::Warehouse, 40.0f, 140.0f, storeSpot)) {
        uiCheck("jest miejsce na magazyn", false);
        return;
    }
    const int store = w.placeBuilding(BuildingType::Warehouse, storeSpot, kPlayer, true);
    const bool storeConnected = w.autoConnectFlag(w.buildings[store].flag, &reason);
    for (int i = 0; i < 2400; ++i) w.update(0.1f);
    LOG_INFO("[uitest] magazyn: połączony {}, zapas {} / zamek {}", storeConnected ? "tak" : "nie",
             w.buildings[store].stock.total(), w.buildings[castle].stock.total());
    uiCheck("przy pełnym zamku towary trafiają do Magazynu", storeConnected && w.buildings[store].stock[CarryType::Wood] > 0);
    uiCheck("zamek nie przekracza pojemności", w.buildings[castle].stock.total() <= storageCapacity(BuildingType::Castle));
    uiCheck("surowce gracza = suma magazynów", w.factions[kPlayer].res.total() == w.storageUsedOf(kPlayer));
    fs.stockLimit = defaultStockLimits();
}

// Zapchane magazyny (zgłoszenie gracza: magazyny pełne kamienia, deski tylko na fladze tartaku, nic nie da się
// zbudować):
//  1. dostawy biorą towar prosto z flagi warsztatu - dom zostaje ukończony mimo pełnych magazynów,
//  2. towary na flagach liczą się do "stać nas" (pasek budowy),
//  3. limit zapasu: towaru powyżej limitu tragarze nie wnoszą do magazynu (zostaje na fladze, przyczyna "limit"),
//  4. przyciski limitu: krok 10, powyżej 200 - bez limitu.
void SettlersApp::storageJamTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    const Vec3 c = w.buildings[fs.castle].pos;
    for (int i = 0; i < 6; ++i) w.debugSpawnUnit(UnitType::Settler, kPlayer, w.buildings[fs.castle].door());
    auto findSpot = [&](BuildingType type, Vec3& out) {
        for (float r = 40.0f; r < 170.0f; r += 6.0f) {
            for (int k = 0; k < 40; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 40.0f + r * 0.013f;
                const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(type, p, kPlayer)) {
                    out = p;
                    return true;
                }
            }
        }
        return false;
    };
    // Wszystkie magazyny gracza pełne kamienia.
    auto fillStores = [&]() {
        for (auto& b : w.buildings) {
            if (b.alive && b.faction == kPlayer && storageCapacity(b.type) > 0) b.stock = Resources{{CarryType::Stone, storageCapacity(b.type)}};
        }
        w.refreshFactionResources();
    };
    fillStores();

    Vec3 sawSpot, houseSpot;
    if (!findSpot(BuildingType::Sawmill, sawSpot)) {
        uiCheck("jest miejsce na tartak do testu pełnych magazynów", false);
        return;
    }
    const int saw = w.placeBuilding(BuildingType::Sawmill, sawSpot, kPlayer, true);
    w.autoConnectFlag(w.buildings[saw].flag);
    const int planksNeeded = buildingDef(BuildingType::House).cost[CarryType::Planks];
    Flag& sawFlag = w.flags[w.buildings[saw].flag];
    for (int k = 0; k < planksNeeded; ++k) sawFlag.goods.push_back(CarryType::Planks);
    w.update(0.1f);
    uiCheck("deski na fladze liczą się do dostępnych towarów", w.spendable(kPlayer)[CarryType::Planks] >= planksNeeded &&
                                                                    w.factions[kPlayer].res[CarryType::Planks] == 0);
    uiCheck("przyczyna czekania desek: magazyny pełne", w.flagBlockReason(w.buildings[saw].flag) == World::FlagBlock::StorageFull);

    if (findSpot(BuildingType::House, houseSpot)) {
        const int house = w.placeBuilding(BuildingType::House, houseSpot, kPlayer, false);
        w.autoConnectFlag(w.buildings[house].flag);
        for (int i = 0; i < 3000 && !w.buildings[house].constructed; ++i) w.update(0.1f);
        LOG_INFO("[uitest] pełne magazyny: dom {}, deski na fladze tartaku {}, magazyny {}/{}",
                 w.buildings[house].constructed ? "ukończony" : "NIE ukończony", w.flags[w.buildings[saw].flag].goods.size(),
                 w.storageUsedOf(kPlayer), w.storageCapacityOf(kPlayer));
        uiCheck("przy pełnych magazynach deski idą z flagi tartaku prosto na budowę", w.buildings[house].constructed);
    } else {
        uiCheck("jest miejsce na dom do testu pełnych magazynów", false);
    }

    // 3. Limit zapasu: puste magazyny, limit desek 0 -> deski zostają na fladze.
    for (auto& b : w.buildings) {
        if (b.alive && b.faction == kPlayer && storageCapacity(b.type) > 0) b.stock = Resources{};
    }
    w.refreshFactionResources();
    fs.stockLimit[static_cast<int>(CarryType::Planks)] = 0;
    // Tragarze, którzy już nieśli deski do magazynu (przydział sprzed limitu), kończą kurs - potem zerujemy deski.
    for (int i = 0; i < 300; ++i) w.update(0.1f);
    for (auto& b : w.buildings) {
        if (b.alive && b.faction == kPlayer && storageCapacity(b.type) > 0) b.stock[CarryType::Planks] = 0;
    }
    w.refreshFactionResources();
    Flag& sf = w.flags[w.buildings[saw].flag];
    sf.goods.clear();
    for (int k = 0; k < 4; ++k) sf.goods.push_back(CarryType::Planks);   // tartak może dorobić więcej (drewno z flag drwali)
    for (int i = 0; i < 600; ++i) w.update(0.1f);
    const int planksLeft = static_cast<int>(std::count(w.flags[w.buildings[saw].flag].goods.begin(),
                                                       w.flags[w.buildings[saw].flag].goods.end(), CarryType::Planks));
    LOG_INFO("[uitest] limit desek 0: na fladze {}, w magazynach {}", planksLeft, w.factions[kPlayer].res[CarryType::Planks]);
    // Deski mogą zabrać odbiorcy (dostawy z flagi) - ważne, że żadna nie trafiła do magazynu.
    uiCheck("towar powyżej limitu nie trafia do magazynu", w.factions[kPlayer].res[CarryType::Planks] == 0);
    uiCheck("przyczyna czekania: limit zapasu",
            planksLeft == 0 || w.flagBlockReason(w.buildings[saw].flag) == World::FlagBlock::StockLimit);
    fs.stockLimit[static_cast<int>(CarryType::Planks)] = 10;
    for (int i = 0; i < 900; ++i) w.update(0.1f);
    LOG_INFO("[uitest] limit desek 10: w magazynach {}", w.factions[kPlayer].res[CarryType::Planks]);
    uiCheck("po podniesieniu limitu tragarze zanoszą towar do magazynu", w.factions[kPlayer].res[CarryType::Planks] >= std::min(planksLeft, 4));

    // 4. Przyciski limitu
    fs.stockLimit[static_cast<int>(CarryType::Planks)] = kNoStockLimit;
    changeStockLimit(CarryType::Planks, -1);
    const int a = fs.stockLimit[static_cast<int>(CarryType::Planks)];
    changeStockLimit(CarryType::Planks, -1);
    const int b = fs.stockLimit[static_cast<int>(CarryType::Planks)];
    changeStockLimit(CarryType::Planks, +1);
    changeStockLimit(CarryType::Planks, +1);
    uiCheck("przyciski limitu: bez -> 200 -> 190, 200 + 10 -> bez",
            a == kStockLimitMax && b == kStockLimitMax - kStockLimitStep && fs.stockLimit[static_cast<int>(CarryType::Planks)] == kNoStockLimit);
    fs.stockLimit = defaultStockLimits();
}

// Rekrutacja automatyczna koszar (zgłoszenie gracza: dużo broni, a nie da się wyklikać szkolenia):
//  1. okno koszar widoczne po zaznaczeniu, nad oknem akcji, oba nad paskiem budowy (nic się nie zasłania),
//  2. auto 50%: kolejka uzupełnia się sama, powstają miecznicy i łucznicy,
//  3. auto 100%: same miecznicy.
void SettlersApp::autoRecruitTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    const Vec3 c = w.buildings[fs.castle].pos;
    int bar = -1;
    for (float r = 45.0f; r < 230.0f && bar < 0; r += 5.0f) {   // mapy są losowe - szukamy szeroko
        for (int k = 0; k < 64 && bar < 0; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 64.0f + r * 0.01f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (w.canPlace(BuildingType::Barracks, p, kPlayer)) bar = w.placeBuilding(BuildingType::Barracks, p, kPlayer, true);
        }
    }
    if (bar < 0) {
        uiCheck("jest miejsce na koszary do testu rekrutacji", false);
        return;
    }
    w.autoConnectFlag(w.buildings[bar].flag);
    // Miejsce w limicie ludności: usuwamy wojsko z wcześniejszych testów i podnosimy limit domami.
    for (size_t i = 0; i < w.units.size(); ++i) {
        if (w.units[i].alive && w.units[i].faction == kPlayer && w.units[i].type != UnitType::Settler) w.debugKillUnit(static_cast<int>(i));
    }
    for (int k = 0; k < 4; ++k) {
        for (float r = 40.0f; r < 200.0f; r += 9.0f) {
            const float a = static_cast<float>(k) * 1.7f + r * 0.05f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (w.canPlace(BuildingType::House, p, kPlayer)) {
                w.placeBuilding(BuildingType::House, p, kPlayer, true);
                break;
            }
        }
    }
    w.debugSetStock(kPlayer, Resources{{CarryType::Weapons, 40}, {CarryType::Bread, 40}, {CarryType::Fish, 40}, {CarryType::Planks, 60}});
    // Mapy są losowe - gdy domów nie dało się postawić, robimy miejsce w limicie ludności (bezczynni osadnicy odchodzą).
    w.update(0.1f);
    // Najpierw bezczynni; gdy to za mało (wszyscy zajęci), dowolni osadnicy - test sprawdza rekrutację, nie gospodarkę.
    for (int pass = 0; pass < 2; ++pass) for (size_t i = 0; i < w.units.size() && fs.popCap - fs.population < 8; ++i) {
        const Unit& u = w.units[i];
        if (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && (pass == 1 || u.state == UnitState::Idle)) {
            w.debugKillUnit(static_cast<int>(i));
            --fs.population;
        }
    }
    // Test dotyczy koszar: zatrzymujemy nabór w zamku, żeby nowi osadnicy nie wypełnili limitu w trakcie.
    Building& playerCastle = w.buildings[fs.castle];
    playerCastle.settlerTimer = -1.0e6f;

    // 1. Okna
    selectedBuilding_ = bar;
    updateContextWindows();
    const bool visible = barracksWindow_->isVisible() && actionsWindow_->isVisible();
    const bool stacked = barracksWindow_->y() + barracksWindow_->height() <= actionsWindow_->y();
    const bool aboveBar = !buildBarVisible() || buildBar_.x() > 14.0f + actionsWindow_->width() ||
                          actionsWindow_->y() + actionsWindow_->height() <= static_cast<int>(buildBar_.y());
    LOG_INFO("[uitest] okna koszar: widoczne {}, koszary y={}..{}, akcje y={}..{}, pasek y={:.0f}", visible ? "tak" : "nie",
             barracksWindow_->y(), barracksWindow_->y() + barracksWindow_->height(), actionsWindow_->y(),
             actionsWindow_->y() + actionsWindow_->height(), buildBar_.y());
    uiCheck("okno koszar widoczne i nie zasłonięte przez okno akcji", visible && stacked && aboveBar);
    uiCheck("okno akcji pokazuje tylko sensowne akcje koszar",
            btnDemolish_->isVisible() && btnRoadFrom_->isVisible() && !btnConnect_->isVisible() &&
                !btnRelease_->isVisible() && !btnSleep_->isVisible());

    // 2. Auto 50%
    toggleAutoTrainSelected();
    changeSwordShareSelected(-20);   // 70% -> 50%
    auto countType = [&](UnitType t) {
        int n = 0;
        for (const auto& u : w.units) n += (u.alive && u.faction == kPlayer && u.type == t) ? 1 : 0;
        return n;
    };
    const int popBeforeRecruit = countType(UnitType::Settler) + countType(UnitType::Swordsman) + countType(UnitType::Archer);
    const int settlersBeforeRecruit = countType(UnitType::Settler);
    for (int i = 0; i < 4000 && countType(UnitType::Swordsman) + countType(UnitType::Archer) < 4; ++i) w.update(0.1f);
    const int s1 = countType(UnitType::Swordsman), a1 = countType(UnitType::Archer);
    LOG_INFO("[uitest] auto-rekrutacja 50%: miecznicy {}, łucznicy {}, ludność {}/{}", s1, a1, fs.population, fs.popCap);
    uiCheck("auto-rekrutacja szkoli sama, obu typów wg proporcji", s1 >= 1 && a1 >= 1 && s1 + a1 >= 4);

    // 3. Auto 100% - same miecznicy
    changeSwordShareSelected(+100);
    w.buildings[bar].trainQueue.clear();
    w.buildings[bar].trainPaid = false;
    w.buildings[bar].trainTimer = 0.0f;
    for (int i = 0; i < 3000 && countType(UnitType::Swordsman) < s1 + 2; ++i) w.update(0.1f);
    LOG_INFO("[uitest] auto-rekrutacja 100%: miecznicy {} (+{}), łucznicy {}", countType(UnitType::Swordsman),
             countType(UnitType::Swordsman) - s1, countType(UnitType::Archer));
    uiCheck("auto 100% mieczników: przybywa tylko mieczników", countType(UnitType::Swordsman) >= s1 + 2 && countType(UnitType::Archer) <= a1 + 1);
    const int settlersAfterRecruit = countType(UnitType::Settler);
    const int popAfterRecruit = countType(UnitType::Settler) + countType(UnitType::Swordsman) + countType(UnitType::Archer);
    LOG_INFO("[uitest] rekrutacja z osadników: ludność {} -> {}, osadnicy {} -> {}", popBeforeRecruit, popAfterRecruit,
             settlersBeforeRecruit, settlersAfterRecruit);
    uiCheck("rekrutacja zamienia wolnych osadników w żołnierzy bez wzrostu ludności",
            popAfterRecruit == popBeforeRecruit && settlersAfterRecruit < settlersBeforeRecruit);
    w.buildings[bar].autoTrain = false;
    playerCastle.settlerTimer = 0.0f;   // przywracamy normalny nabór dla dalszych testów
    selectedBuilding_ = -1;
}

// Zgłoszenie gracza: po wybiciu tragarzy wszystko stoi (nie ma komu nosić towarów), a nowi osadnicy nie
// pomagają, bo są zajęci w warsztatach - trzeba burzyć budynki, żeby zwolnić ludzi. Po stracie tragarzy
// pracownik warsztatu z pełną flagą ma wrócić do puli tragarzy bez burzenia budynków.
void SettlersApp::carrierLossRecoveryTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    const int castle = fs.castle;
    if (castle < 0 || !w.buildings[castle].alive) {
        uiCheck("jest zamek do testu utraty tragarzy", false);
        return;
    }
    w.buildings[castle].settlerTimer = 0.0f;   // nowi osadnicy nie pomogą w teście "bez wolnych rąk"
    fs.carrierAuto = false;
    fs.carrierTarget = 4;
    for (auto& u : w.units) {
        if (u.alive && u.faction == kPlayer && (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait ||
                                                u.state == UnitState::CarrierWalk)) {
            w.debugKillUnit(static_cast<int>(&u - &w.units[0]));
        }
    }

    // Warsztat z pełną flagą - jego pracownik jest bezproduktywny, dopóki nikt nie odbierze towarów.
    int producer = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (!b.alive || b.faction != kPlayer || !b.constructed || !buildingDef(b.type).needsWorker) continue;
        if (b.worker >= 0 && w.units[b.worker].alive && b.flag >= 0 && w.flags[b.flag].alive) {
            producer = static_cast<int>(i);
            break;
        }
    }
    if (producer < 0) {
        LOG_INFO("[uitest] brak warsztatu z pracownikiem - test utraty tragarzy pominięty");
        uiCheck("jest warsztat do testu utraty tragarzy", false);
        fs.carrierAuto = true;
        return;
    }
    Building& prod = w.buildings[producer];
    const int workerBefore = prod.worker.get();
    const CarryType out = productionDef(prod.type).output != CarryType::None ? productionDef(prod.type).output : CarryType::Wood;
    w.flags[prod.flag].goods.assign(static_cast<size_t>(kFlagCapacity), out);
    prod.outputBlocked = true;

    // Wszyscy wolni osadnicy znikają - zostają tylko pracownicy (jak u gracza po wybiciu części ludzi).
    for (size_t i = 0; i < w.units.size(); ++i) {
        const Unit& u = w.units[i];
        if (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && u.state == UnitState::Idle) {
            w.debugKillUnit(static_cast<int>(i));
        }
    }
    int carriersAfter = 0;
    for (int i = 0; i < 60 && carriersAfter == 0; ++i) {
        w.update(0.1f);
        for (const auto& u : w.units) {
            carriersAfter += (u.alive && u.faction == kPlayer &&
                              (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait ||
                               u.state == UnitState::CarrierWalk)) ? 1 : 0;
        }
    }
    LOG_INFO("[uitest] utrata tragarzy: tragarzy {}, warsztat {} pracownik {} -> {}", carriersAfter,
             buildingDef(prod.type).name, workerBefore, prod.worker.get());
    uiCheck("po wybiciu tragarzy warsztat oddaje pracownika do noszenia towarów", carriersAfter > 0);
    fs.carrierAuto = true;
}

// Zgłoszenie gracza: warsztat stoi z nieaktualnym znacznikiem "flaga pełna", a ratunek transportu zabiera mu
// pracownika, zanim ten odłoży towar. Pracownik wraca, znowu jest zabierany i tartak nigdy nie produkuje.
// Ratunek ma zwalniać ludzi tylko wtedy, gdy flaga jest naprawdę pełna I blokuje ją brak tragarzy.
void SettlersApp::staleBlockedWorkshopTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    int id = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (b.alive && b.faction == kPlayer && b.constructed && buildingDef(b.type).needsWorker &&
            b.worker >= 0 && w.units[b.worker].alive && b.flag >= 0 && w.flags[b.flag].alive) {
            id = static_cast<int>(i);
            break;
        }
    }
    if (id < 0) {
        LOG_INFO("[uitest] brak warsztatu z pracownikiem - test nieaktualnej flagi pominięty");
        uiCheck("jest warsztat do testu nieaktualnej flagi", false);
        return;
    }
    Building& b = w.buildings[id];
    const int worker = b.worker.get();
    const std::vector<CarryType> oldGoods = w.flags[b.flag].goods;
    const std::array<int, kGoodTypeCount + 1> oldReserved = w.flags[b.flag].reserved;
    const bool oldBlocked = b.outputBlocked;
    const bool wasAuto = fs.carrierAuto;
    const int wasTarget = fs.carrierTarget;

    w.flags[b.flag].goods.clear();   // flaga pusta, ale outputBlocked został z przeszłości
    w.flags[b.flag].reserved = {};
    b.outputBlocked = true;
    fs.carrierAuto = false;
    fs.carrierTarget = 50;           // duże zapotrzebowanie: ratunek transportu chciałby kogoś zwolnić
    for (size_t i = 0; i < w.units.size(); ++i) {
        const Unit& u = w.units[i];
        if (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && u.state == UnitState::Idle) {
            w.debugKillUnit(static_cast<int>(i));
        }
    }
    for (int i = 0; i < 30; ++i) w.update(0.1f);
    const bool kept = b.alive && b.worker == worker && w.units[worker].alive;
    LOG_INFO("[uitest] nieaktualna pełna flaga: pracownik {} -> {}, wyprodukowano {}", worker, b.worker.get(), b.produced);
    uiCheck("nieaktualny znacznik pełnej flagi nie zabiera pracownika warsztatu", kept);

    w.flags[b.flag].goods = oldGoods;
    w.flags[b.flag].reserved = oldReserved;
    b.outputBlocked = oldBlocked;
    fs.carrierAuto = wasAuto;
    fs.carrierTarget = wasTarget;
}

// Uśpienie warsztatu: pracownik zostaje zwolniony (może iść do innej pracy), budynek nie produkuje
// i nie dostaje nowego pracownika, dopóki gracz go nie wybudzi.
void SettlersApp::sleepBuildingTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    int id = -1;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        const Vec3 door = b.door();
        if (b.alive && b.faction == kPlayer && b.constructed && buildingDef(b.type).needsWorker &&
            b.worker >= 0 && w.units[b.worker].alive && w.nav().isWalkableWorld(door.x, door.z)) {
            id = static_cast<int>(i);
            break;
        }
    }
    if (id < 0) {
        LOG_INFO("[uitest] brak warsztatu z pracownikiem - test uśpienia pominięty");
        uiCheck("jest warsztat do testu uśpienia", false);
        return;
    }
    Building& b = w.buildings[id];
    const int worker = b.worker.get();
    const bool wasAuto = fs.carrierAuto;
    const int wasTarget = fs.carrierTarget;
    int carriersNow = 0;
    for (const auto& u : w.units) {
        if (u.alive && u.faction == kPlayer && (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait ||
                                                u.state == UnitState::CarrierWalk)) {
            ++carriersNow;
        }
    }
    fs.carrierAuto = false;
    fs.carrierTarget = carriersNow;   // utrzymujemy obecnych tragarzy: ani naboru, ani zwalniania do idle

    w.setBuildingSleeping(id, true);
    const bool freed = b.sleeping && b.worker < 0 && w.units[worker].alive && w.units[worker].state == UnitState::Idle;
    for (int i = 0; i < 50; ++i) w.update(0.1f);   // 5 s: dispatcher nie może obsadzić uśpionego budynku
    const bool stayedSleeping = b.sleeping && b.worker < 0;
    LOG_INFO("[uitest] uśpienie: pracownik {} -> {}, po 5 s pracownik {}", worker,
             freed ? "zwolniony" : "NIE zwolniony", b.worker.get());

    // Na czas testu blokujemy inne wakaty (place budowy / warsztaty bez pracownika), żeby wybudzony
    // budynek na pewno dostał jednego z przygotowanych osadników.
    struct SavedAccess {
        int id;
        uint32_t gen;
        bool unreachable;
        float time;
    };
    std::vector<SavedAccess> saved;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        Building& o = w.buildings[i];
        if (static_cast<int>(i) == id || !o.alive || o.faction != kPlayer) continue;
        const bool vacancy = !o.constructed || (buildingDef(o.type).needsWorker && o.worker < 0);
        if (!vacancy) continue;
        saved.push_back({static_cast<int>(i), o.gen, o.unreachable, o.unreachableTime});
        o.unreachable = true;
        o.unreachableTime = w.gameTime + 1000.0f;
    }
    // Tylko przygotowani osadnicy są wolni - żaden stojący gdzie indziej nie zabierze miejsca w budynku.
    for (size_t i = 0; i < w.units.size(); ++i) {
        const Unit& u = w.units[i];
        if (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && u.state == UnitState::Idle) {
            w.debugKillUnit(static_cast<int>(i));
        }
    }
    const Vec3 door = b.door();
    const Vec3 offsets[4] = {{0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 3.0f}, {-3.0f, 0.0f, 0.0f}};
    for (const Vec3& off : offsets) {
        const int s = w.debugSpawnUnit(UnitType::Settler, kPlayer, add(door, off));
        w.units[s].state = UnitState::Idle;
        w.units[s].timer = 1000.0f;   // stoją w miejscu (nie spacerują), czekają na przydział
    }
    w.setBuildingSleeping(id, false);
    bool assigned = false;
    for (int i = 0; i < 100 && !assigned; ++i) {
        w.update(0.1f);
        assigned = b.worker >= 0 && w.units[b.worker].alive;
    }
    for (const SavedAccess& s : saved) {
        Building& o = w.buildings[s.id];
        if (o.alive && o.gen == s.gen) {
            o.unreachable = s.unreachable;
            o.unreachableTime = s.time;
        }
    }
    int idleAfter = 0;
    for (const auto& u : w.units) {
        idleAfter += (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && u.state == UnitState::Idle) ? 1 : 0;
    }
    LOG_INFO("[uitest] wybudzenie: pracownik {} (produkcja {}), wolni osadnicy {}, budynek osiagalny {}", b.worker.get(),
             assigned ? "wznowiona" : "brak", idleAfter, b.unreachable ? "nie" : "tak");
    uiCheck("uśpiony budynek zwalnia pracownika i nie przyjmuje nowego", freed && stayedSleeping);
    uiCheck("po wybudzeniu pracownik wraca do budynku", assigned);
    fs.carrierAuto = wasAuto;
    fs.carrierTarget = wasTarget;
}

// Zgłoszenie gracza: osadnicy mają się rodzić, gdy jest jedzenie i miejsce w limicie, a nie tylko gdy brakuje rąk.
// Test usypia budynki (zero wakatów), zostawia kilka wolnych osadników i sprawdza, że zamek i tak przyjmuje nowego.
void SettlersApp::populationGrowthTest() {
    World& w = *world_;
    w.aiEnabled = false;
    FactionState& fs = w.factions[kPlayer];
    const int castle = fs.castle;
    if (castle < 0 || !w.buildings[castle].alive) {
        uiCheck("jest zamek do testu naboru ludności", false);
        return;
    }
    Building& keep = w.buildings[castle];
    const float wasTimer = keep.settlerTimer;

    // Zero wakatów: uśpione budynki nie liczą się do zapotrzebowania na pracowników.
    std::vector<std::pair<int, bool>> wasSleeping;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        Building& b = w.buildings[i];
        if (!b.alive || b.faction != kPlayer || static_cast<int>(i) == castle) continue;
        wasSleeping.push_back({static_cast<int>(i), b.sleeping});
        b.sleeping = true;
    }

    auto livePopulation = [&]() {
        int n = 0;
        for (const auto& u : w.units) n += (u.alive && u.faction == kPlayer) ? 1 : 0;
        return n;
    };
    // Miejsce na kilku nowych + kilka wolnych osadników (dużo więcej niż stare "wantedIdle").
    for (int guard = 0; guard < 200 && fs.popCap - livePopulation() < 10; ++guard) {
        int victim = -1;
        for (size_t i = 0; i < w.units.size(); ++i) {
            const Unit& u = w.units[i];
            if (u.alive && u.faction == kPlayer && u.type == UnitType::Settler && u.state == UnitState::Idle) {
                victim = static_cast<int>(i);
                break;
            }
        }
        if (victim < 0) break;
        w.debugKillUnit(victim);
    }
    for (int i = 0; i < 4; ++i) {
        const int s = w.debugSpawnUnit(UnitType::Settler, kPlayer, add(keep.door(), {static_cast<float>(i) * 2.0f, 0.0f, 0.0f}));
        w.units[s].state = UnitState::Idle;
        w.units[s].timer = 1000.0f;   // stoją i czekają, nie rozchodzą się
    }
    w.debugSetStock(kPlayer, Resources{{CarryType::Bread, 50}, {CarryType::Fish, 50}});

    const int popBefore = livePopulation();
    keep.settlerTimer = 6.9f;
    for (int i = 0; i < 20; ++i) w.update(0.1f);
    const int popAfter = livePopulation();
    LOG_INFO("[uitest] nabór bez wakatów: ludność {} -> {} (limit {})", popBefore, popAfter, fs.popCap);
    uiCheck("zamek przyjmuje osadnika, gdy jest jedzenie i miejsce (nawet bez wakatów)", popAfter > popBefore);

    keep.settlerTimer = wasTimer;
    for (const auto& [id, sleeping] : wasSleeping) {
        Building& b = w.buildings[id];
        if (b.alive) b.sleeping = sleeping;
    }
}

// Bezczynny osadnik ma zostać w rejonie zakończonej pracy (rozłożeni po mapie), a nie biec do zamku:
// dzięki temu zadanie dostaje najbliższy człowiek.
void SettlersApp::idleSpreadTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const int castle = w.factions[kPlayer].castle;
    if (castle < 0 || !w.buildings[castle].alive) {
        uiCheck("jest zamek do testu powrotu bezczynnych", false);
        return;
    }
    const Vec3 home = w.buildings[castle].door();
    Vec3 spot{};
    bool found = false;
    for (float r = 240.0f; r < 340.0f && !found; r += 12.0f) {
        for (int k = 0; k < 48 && !found; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.011f;
            const Vec3 p = w.snapToGrid(add(home, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (std::abs(p.x) > kWorldHalf - 20.0f || std::abs(p.z) > kWorldHalf - 20.0f) continue;
            if (!w.nav().isWalkableWorld(p.x, p.z)) continue;
            if (w.heightAt(p.x, p.z) < kWaterLevel + 2.0f) continue;
            if (w.territoryOwnerAt(p) == kEnemy) continue;
            bool enemyNear = false;   // bez ucieczki: test sprawdza tylko bezczynność
            for (const auto& u : w.units) {
                if (u.alive && u.faction == kEnemy && distanceXZ(u.pos, p) < 180.0f) { enemyNear = true; break; }
            }
            if (enemyNear) continue;
            spot = p;
            found = true;
        }
    }
    if (!found) {
        LOG_INFO("[uitest] brak miejsca na test powrotu bezczynnych - pominięto");
        return;
    }
    // Zero wakatów i tragarzy: test sprawdza tylko zachowanie bezczynnego osadnika.
    FactionState& fs = w.factions[kPlayer];
    const bool wasCarrierAuto = fs.carrierAuto;
    const int wasCarrierTarget = fs.carrierTarget;
    fs.carrierAuto = false;
    fs.carrierTarget = 0;
    std::vector<std::pair<int, bool>> wasSleeping;
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        Building& b = w.buildings[i];
        if (!b.alive || b.faction != kPlayer) continue;
        wasSleeping.push_back({static_cast<int>(i), b.sleeping});
        b.sleeping = true;
    }
    const int id = w.debugSpawnUnit(UnitType::Settler, kPlayer, spot);
    Unit& u = w.units[id];
    w.crowd().stopPassingThrough(u);
    u.state = UnitState::Idle;
    u.timer = 0.0f;
    const Vec3 start = u.pos;
    const float before = distanceXZ(start, home);
    for (int i = 0; i < 200; ++i) w.update(0.1f);
    const bool alive = w.units[id].alive;
    const float after = alive ? distanceXZ(w.units[id].pos, home) : 0.0f;
    const float moved = alive ? distanceXZ(w.units[id].pos, start) : 0.0f;
    LOG_INFO("[uitest] bezczynny na posterunku: dystans do zamku {:.0f} -> {:.0f}, odejście od miejsca {:.0f}", before,
             after, moved);
    uiCheck("bezczynny osadnik zostaje w swoim rejonie zamiast biec do zamku", alive && moved < 70.0f && after > 100.0f);
    if (alive) w.debugKillUnit(id);
    for (const auto& [bid, sleeping] : wasSleeping) {
        Building& b = w.buildings[bid];
        if (b.alive) b.sleeping = sleeping;
    }
    fs.carrierAuto = wasCarrierAuto;
    fs.carrierTarget = wasCarrierTarget;
}

// Łańcuchy produkcji: każdy warsztat dostaje drogą swoje towary wejściowe z zamku i oddaje wyrób.
// Zamek startuje z surowcami (kłody, zboże, mąka, ruda, węgiel, żelazo, żywność); po kilku minutach gry
// sprawdzamy, że każdy budynek coś wyprodukował, a kopalnia zużyła żywność.
void SettlersApp::productionChainTest() {
    World& w = *world_;
    w.aiEnabled = false;
    using C = CarryType;
    w.debugSetStock(kPlayer, Resources{{C::Wood, 20}, {C::Grain, 16}, {C::Flour, 8}, {C::Ore, 12}, {C::Coal, 20},
                                       {C::Iron, 8}, {C::Bread, 20}, {C::Fish, 10}, {C::Planks, 20}, {C::Stone, 10}});
    const int castle = w.factions[kPlayer].castle;
    const Vec3 c = w.buildings[castle].pos;
    for (int i = 0; i < 16; ++i) w.debugSpawnUnit(UnitType::Settler, kPlayer, w.buildings[castle].door());

    auto findSpot = [&](BuildingType type, Vec3& out) {
        // Myśliwy potrzebuje lasu w zasięgu pracy (min. 5 drzew obok siebie) - szukaj miejsca przy lesie.
        if (type == BuildingType::Hunter) {
            for (const auto& n : w.nodes) {
                if (!n.alive || n.kind != NodeKind::Tree || n.growth < 1.0f || w.territoryOwnerAt(n.pos) != kPlayer) continue;
                if (!w.isForestAt(n.pos)) continue;
                for (float r = 8.0f; r <= 50.0f; r += 6.0f) {
                    for (int k = 0; k < 32; ++k) {
                        const float a = static_cast<float>(k) * 2.0f * PI / 32.0f;
                        const Vec3 p = w.snapToGrid(add(n.pos, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                        if (w.canPlace(type, p, kPlayer)) {
                            out = p;
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        for (float r = 30.0f; r < 175.0f; r += 6.0f) {
            for (int k = 0; k < 48; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.013f;
                const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(type, p, kPlayer)) {
                    out = p;
                    return true;
                }
            }
        }
        return false;
    };
    const BuildingType chain[] = {BuildingType::Sawmill, BuildingType::Mill,     BuildingType::Bakery,
                                  BuildingType::Smelter, BuildingType::Smithy,   BuildingType::CoalMine,
                                  BuildingType::Hunter,  BuildingType::Fisher};
    std::vector<std::pair<BuildingType, int>> placed;
    for (BuildingType t : chain) {
        Vec3 p;
        if (!findSpot(t, p)) {
            LOG_INFO("[uitest] łańcuch: brak miejsca na {} - pominięty", buildingDef(t).name);
            continue;
        }
        const int id = w.placeBuilding(t, p, kPlayer, true);
        std::string why;
        if (!w.autoConnectFlag(w.buildings[id].flag, &why)) LOG_INFO("[uitest] łańcuch: {} bez drogi ({})", buildingDef(t).name, why);
        placed.push_back({t, id});
    }
    const Resources before = w.factions[kPlayer].res;
    for (int i = 0; i < 3600; ++i) w.update(0.1f);
    const Resources after = w.factions[kPlayer].res;
    for (const auto& [t, id] : placed) {
        const Building& b = w.buildings[id];
        LOG_INFO("[uitest] łańcuch: {} - wyprodukował {} razy, wejścia: {}", buildingDef(t).name, b.produced,
                 stockSummary(b.delivered, 4));
        const bool required = t != BuildingType::Fisher && t != BuildingType::CoalMine;   // zależne od mapy
        if (required || b.produced > 0) {
            uiCheck((std::string(buildingDef(t).name) + " produkuje").c_str(), b.produced >= 1);
        }
    }
    LOG_INFO("[uitest] łańcuch: magazyn przed: {}", stockSummary(before, 12));
    LOG_INFO("[uitest] łańcuch: magazyn po:    {}", stockSummary(after, 12));
    uiCheck("kłody zamienione na deski", after[C::Planks] > before[C::Planks]);
    uiCheck("kuźnia dostarcza broń", after[C::Weapons] > before[C::Weapons]);

    // Myśliwy poza lasem: brak zwierzyny - nie produkuje mięsa i zgłasza brak lasu.
    // Test sam przygotowuje miejsce: wycina wszystkie drzewa (także sadzonki - przez 180 s symulacji dorosłyby)
    // wokół punktu z dala od leśniczych (oni sadzą nowe). Wcześniej szukał "miejsca bez lasu" na losowej mapie
    // i bywał pomijany albo trafiał obok młodego lasu.
    const float hunterRadius = buildingDef(BuildingType::Hunter).workRadius;
    const float clearRadius = hunterRadius + kForestRadius + 2.0f;
    auto nearForester = [&](const Vec3& p) {
        for (const auto& b : w.buildings) {
            if (b.alive && b.type == BuildingType::Forester &&
                distanceXZ(b.pos, p) < buildingDef(BuildingType::Forester).workRadius + clearRadius) {
                return true;
            }
        }
        return false;
    };
    Vec3 quiet;
    bool haveQuiet = false;
    for (float r = 30.0f; r < 175.0f && !haveQuiet; r += 6.0f) {
        for (int k = 0; k < 48 && !haveQuiet; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.013f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (!w.canPlace(BuildingType::Hunter, p, kPlayer) || nearForester(p)) continue;
            quiet = p;
            haveQuiet = true;
        }
    }
    if (haveQuiet) {
        for (auto& n : w.nodes) {
            if (!n.alive || n.kind != NodeKind::Tree || distanceXZ(n.pos, quiet) > clearRadius) continue;
            n.growth = 1.0f;
            n.fallTimer = 0.0f;   // drzewo się przewraca i po 3,4 s znika
        }
        for (int i = 0; i < 40; ++i) w.update(0.1f);
    }
    if (haveQuiet) {
        const int hunter = w.placeBuilding(BuildingType::Hunter, quiet, kPlayer, true);
        w.autoConnectFlag(w.buildings[hunter].flag);
        bool sawLackMessage = false;
        for (int i = 0; i < 1800; ++i) {
            w.update(0.1f);
            if (w.buildings[hunter].lacksResources) {
                for (const auto& m : w.messages) sawLackMessage = sawLackMessage || m.text.find("BRAK LASU") != std::string::npos;
            }
        }
        const Building& hb = w.buildings[hunter];
        LOG_INFO("[uitest] myśliwy poza lasem: pracownik {}, wyprodukował {}, brak lasu {}, komunikat {}",
                 hb.worker >= 0 && w.units[hb.worker].alive ? "jest" : "brak", hb.produced, hb.lacksResources, sawLackMessage);
        if (hb.worker >= 0 && w.units[hb.worker].alive) {
            uiCheck("myśliwy poza lasem nie produkuje mięsa", hb.produced == 0 && hb.lacksResources && sawLackMessage);
        }
    } else {
        LOG_INFO("[uitest] brak miejsca na myśliwego z dala od leśniczych - test myśliwego poza lasem pominięty");
    }
}

// Stawia po kilka placów budowy każdego typu i symuluje świat - wszystkie muszą zostać ukończone.
bool SettlersApp::constructionStressTest() {
    World& w = *world_;
    w.aiEnabled = false;
    w.debugSetStock(kPlayer, Resources::filled(1000));
    for (int i = 0; i < 12; ++i) w.debugSpawnUnit(UnitType::Settler, kPlayer, w.buildings[w.factions[kPlayer].castle].door());
    const BuildingType types[] = {BuildingType::Tower, BuildingType::House, BuildingType::Woodcutter, BuildingType::Quarry,
                                  BuildingType::Farm, BuildingType::Barracks};
    std::vector<int> sites;
    const Vec3 c = w.buildings[w.factions[kPlayer].castle].pos;
    int attempt = 0;
    for (int round = 0; round < 3; ++round) {
        for (BuildingType t : types) {
            for (int i = 0; i < 300; ++i, ++attempt) {
                const float a = attempt * 2.399f, r = 40.0f + static_cast<float>((attempt * 7) % 120);
                const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(t, p, kPlayer)) {
                    sites.push_back(w.placeBuilding(t, p, kPlayer, false, (attempt % 4) * PI * 0.5f));
                    w.autoConnectFlag(w.buildings[sites.back()].flag);   // materiały dowożą tragarze
                    break;
                }
            }
        }
    }
    for (int step = 0; step < 12000; ++step) {
        w.update(0.1f);
        bool done = true;
        for (int id : sites) done = done && (!w.buildings[id].alive || w.buildings[id].constructed);
        if (done) break;
    }
    int unfinished = 0;
    for (int id : sites) {
        const Building& b = w.buildings[id];
        if (b.alive && !b.constructed) {
            ++unfinished;
            const TransportStats ts = w.transportStats(kPlayer);
            LOG_INFO("[uitest]   nieukończony: {} postęp={}% materiały={}/{} droga={} brakDojścia={} | tragarze {}/{} zajęci {} dostawy {} bez towaru {}",
                     buildingDef(b.type).name, static_cast<int>(b.progress * 100), b.delivered.total(),
                     buildingDef(b.type).cost.total(), w.flagConnected(b.flag), b.unreachable, ts.carriers, ts.target, ts.busy,
                     ts.ordersWaiting, ts.ordersUnfunded);
        }
    }
    LOG_INFO("[uitest] place budowy: {}, nieukończone po {} s gry: {}", sites.size(), static_cast<int>(w.gameTime), unfinished);
    return !sites.empty() && unfinished == 0;
}

} // namespace settlers
