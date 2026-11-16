/**
 * app_tests.cpp - testy automatyczne.
 *
 * SETTLERS_UITEST=1  - scenariusz testu interfejsu: wstrzykuje zdarzenia klawiatury i myszy
 *                      (tak jak prawdziwy gracz) i sprawdza efekty; wynik w logu "[uitest]".
 * SETTLERS_AUTOPLAY  - AI gra za obie strony, stan partii jest logowany co 30 s gry.
 */
#include <filesystem>
#include <set>
#include <random>
#include <nlohmann/json.hpp>
#include "settlers_app.h"

namespace settlers {

// --- Test interfejsu (zdarzenia SDL trafiają do Platform jak prawdziwe wejście) ---
void SettlersApp::pushMouseMotion(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

// Wstrzykuje naciśnięcie/puszczenie przycisku myszy.
void SettlersApp::pushMouseButton(Uint8 button, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = button;
    SDL_PushEvent(&ev);
}

// Wstrzykuje naciśnięcie/puszczenie klawisza.
void SettlersApp::pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    SDL_PushEvent(&ev);
}

// Zapisuje wynik sprawdzenia w logu i zlicza błędy.
void SettlersApp::uiCheck(const char* name, bool ok) {
    LOG_INFO("[uitest] {}: {}", name, ok ? "OK" : "BŁĄD");
    if (!ok) ++uiFailures_;
}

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
    uiCheck("małe rzeczywiste uszkodzenie ma zlecenie naprawy", w.needsRepairPublic(w.buildings[house]));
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

// SETTLERS_SHOWCASE=1: nowa gra z gotowymi budynkami łańcuchów produkcji przy bazie (do oglądania modeli
// i pracy osadników); kamera nad środkiem ciężkości postawionych budynków.
void SettlersApp::showcaseBuildings() {
    World& w = *world_;
    const Vec3 castlePos = w.buildings[w.factions[kPlayer].castle].pos;
    Vec3 sum{};
    int count = 0;
    const BuildingType types[] = {BuildingType::Sawmill, BuildingType::Mill,  BuildingType::Bakery, BuildingType::Smelter,
                                  BuildingType::Smithy,  BuildingType::Hunter, BuildingType::Fisher, BuildingType::Forester,
                                  BuildingType::Mine,    BuildingType::CoalMine, BuildingType::OreMine};
    for (BuildingType type : types) {
        bool placed = false;
        for (float r = 35.0f; r < 175.0f && !placed; r += 8.0f) {
            for (int k = 0; k < 48 && !placed; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 48.0f;
                const Vec3 p = w.snapToGrid(add(castlePos, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(type, p, kPlayer)) {
                    const int id = w.placeBuilding(type, p, kPlayer, true);
                    w.autoConnectFlag(w.buildings[id].flag);
                    if (r < 120.0f) {
                        sum = add(sum, p);
                        ++count;
                    }
                    placed = true;
                }
            }
        }
    }
    cam_.setFocus(count > 0 ? multiply(sum, 1.0f / static_cast<float>(count)) : castlePos);
    cam_.setDistance(160.0f);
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

// Przejmowanie terenu: wieża gracza postawiona tuż za granicą wroga odbiera mu pas ziemi,
// a wrogi dom na tym pasie płonie. Zburzenie wieży oddaje teren z powrotem.
void SettlersApp::territoryCaptureTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const Vec3 enemyCastle = w.buildings[w.factions[kEnemy].castle].pos;
    const Vec3 playerCastle = w.buildings[w.factions[kPlayer].castle].pos;
    Vec3 dir = subtract(playerCastle, enemyCastle);
    dir.y = 0.0f;
    dir = normalize(dir);
    const float castleR = buildingDef(BuildingType::Castle).territoryRadius;
    const Vec3 housePos = w.snapToGrid(add(enemyCastle, multiply(dir, castleR - 30.0f)));
    const Vec3 towerPos = w.snapToGrid(add(enemyCastle, multiply(dir, castleR + 20.0f)));

    const int house = w.placeBuilding(BuildingType::House, housePos, kEnemy, true);
    w.update(0.1f);
    uiCheck("dom wroga stoi na jego terenie", w.buildings[house].alive && w.territoryOwnerAt(housePos) == kEnemy);
    const int ownerBefore = w.territoryOwnerAt(towerPos);

    const int tower = w.placeBuilding(BuildingType::Tower, towerPos, kPlayer, true);
    w.update(0.1f);
    LOG_INFO("[uitest] przejęcie terenu: właściciel pola wieży przed {} / po {}, dom wroga {}", ownerBefore,
             w.territoryOwnerAt(towerPos), w.buildings[house].alive ? "stoi" : "spłonął");
    uiCheck("wieża przejmuje pas terenu wroga", w.territoryOwnerAt(housePos) == kPlayer);
    uiCheck("wrogi dom na przejętym terenie płonie", !w.buildings[house].alive);
    uiCheck("zamek wroga zostaje na jego terenie", w.territoryOwnerAt(enemyCastle) == kEnemy);
    // Granica w środku nakładania się zasięgów: punkt w połowie drogi wieża-zamek należy do kogoś (brak ziemi niczyjej).
    uiCheck("brak ziemi niczyjej między wieżą a zamkiem wroga",
            w.territoryOwnerAt(multiply(add(towerPos, enemyCastle), 0.5f)) >= 0);

    w.demolish(tower);
    w.update(0.1f);
    uiCheck("po zburzeniu wieży teren wraca do wroga", w.territoryOwnerAt(housePos) == kEnemy);
}

// Szturm wieży: wrogi żołnierz obsadza wieżę stojącą między zamkami; trzech mieczników gracza atakuje -
// obrońca wychodzi z wieży, ginie, a pierwszy napastnik przy drzwiach przejmuje wieżę razem z terenem.
void SettlersApp::towerAssaultTest() {
    World& w = *world_;
    w.aiEnabled = false;
    for (size_t i = 0; i < w.units.size(); ++i) {   // tylko nasz obrońca po stronie wroga
        if (w.units[i].alive && w.units[i].faction == kEnemy && w.units[i].type != UnitType::Settler) {
            w.debugKillUnit(static_cast<int>(i));
        }
    }
    const Vec3 pc = w.buildings[w.factions[kPlayer].castle].pos;
    const Vec3 ec = w.buildings[w.factions[kEnemy].castle].pos;
    Vec3 dir = subtract(ec, pc);
    dir.y = 0.0f;
    dir = normalize(dir);
    Vec3 spot{};
    bool found = false;
    // Szukamy w środkowej części odcinka zamek-zamek (mapy są losowe, więc zakres względem ich odległości),
    // coraz dalej w bok od prostej łączącej zamki.
    const float span = distanceXZ(pc, ec);
    for (int k = 0; k <= 16 && !found; ++k) {
        const int side = (k % 2 == 0) ? k / 2 : -(k + 1) / 2;   // 0, -1, 1, -2, 2...
        for (float d = span * 0.3f; d < span * 0.7f && !found; d += 12.0f) {
            const int kk = side;
            const Vec3 p = w.snapToGrid(add(add(pc, multiply(dir, d)), multiply(Vec3{-dir.z, 0.0f, dir.x}, kk * 15.0f)));
            if (w.nav().isAreaFree(p.x - 9, p.z - 9, p.x + 9, p.z + 9) && w.nav().sameRegion(p, w.buildings[w.factions[kPlayer].castle].door()) &&
                w.heightAt(p.x, p.z) > kWaterLevel + 3.0f && w.heightAt(p.x, p.z) < kMountainLevel) {
                spot = p;
                found = true;
            }
        }
    }
    if (!found) {
        LOG_INFO("[uitest] szturm: brak miejsca na wieżę (zamki {:.0f} j. od siebie) - test pominięty", span);
        return;
    }
    const int tower = w.placeBuilding(BuildingType::Tower, spot, kEnemy, true);
    const int defender = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, w.buildings[tower].door());
    w.commandGarrison({defender}, tower);
    for (int i = 0; i < 300 && w.garrisonOf(tower) == 0; ++i) w.update(0.1f);
    uiCheck("żołnierz obsadza wieżę", w.garrisonOf(tower) == 1);

    std::vector<int> attackers;
    const Vec3 start = add(spot, multiply(dir, -45.0f));
    for (int k = 0; k < 3; ++k) attackers.push_back(w.debugSpawnUnit(UnitType::Swordsman, kPlayer, add(start, {k * 4.0f, 0.0f, 0.0f})));
    w.commandAttackBuilding(attackers, tower);
    bool sally = false;
    float t = 0.0f;
    while (t < 150.0f && w.buildings[tower].faction != kPlayer) {
        w.update(0.1f);
        t += 0.1f;
        sally = sally || (w.units[defender].alive && w.units[defender].state == UnitState::Attack);
    }
    LOG_INFO("[uitest] szturm: po {:.0f} s właściciel wieży {}, załoga {}, obrońca {}, PŻ wieży {:.0f}", t,
             factionName(w.buildings[tower].faction), w.garrisonOf(tower), w.units[defender].alive ? "żyje" : "poległ",
             w.buildings[tower].hp);
    uiCheck("obrońca wychodzi z wieży do walki", sally);
    uiCheck("wieża zdobyta szturmem (nie zburzona)", w.buildings[tower].alive && w.buildings[tower].faction == kPlayer);
    uiCheck("zdobywca wchodzi do załogi", w.garrisonOf(tower) >= 1);
    for (int i = 0; i < 5; ++i) w.update(0.1f);
    uiCheck("teren wokół zdobytej wieży należy do gracza", w.territoryOwnerAt(spot) == kPlayer);
}

// Ostrzał z wieży: żołnierz nie może stać bezczynnie pod strzałami. Samotny wycofuje się poza zasięg,
// a grupa mająca przewagę szturmuje wieżę. Test wywołuje obrażenia z wieży wprost (deterministycznie).
void SettlersApp::towerHarassTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const Vec3 c = w.buildings[w.factions[kPlayer].castle].pos;
    Vec3 spot{};
    bool found = false;
    for (float r = 220.0f; r < 460.0f && !found; r += 12.0f) {
        for (int k = 0; k < 48 && !found; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.013f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (std::abs(p.x) > kWorldHalf - 30.0f || std::abs(p.z) > kWorldHalf - 30.0f) continue;
            if (w.territoryOwnerAt(p) == kPlayer) continue;   // nie zmieniamy terytorium gracza
            if (w.heightAt(p.x, p.z) < kWaterLevel + 3.0f || w.heightAt(p.x, p.z) > kSnowLine - 3.0f) continue;
            if (!w.nav().isAreaFree(p.x - 10.0f, p.z - 10.0f, p.x + 10.0f, p.z + 10.0f)) continue;
            bool otherUnits = false;   // izolacja: "samotny" i "grupa" to naprawdę tylko testowe jednostki
            for (const auto& u : w.units) {
                if (u.alive && distanceXZ(u.pos, p) < 200.0f) { otherUnits = true; break; }
            }
            if (otherUnits) continue;
            spot = p;
            found = true;
        }
    }
    if (!found) {
        LOG_INFO("[uitest] ostrzał wieży: brak miejsca na wieżę testową - pominięto");
        return;
    }
    const int tower = w.placeBuilding(BuildingType::Tower, spot, kEnemy, true);
    const float range = buildingDef(BuildingType::Tower).attackRange;
    auto spawnNear = [&](float angle, float radius) {
        for (int k = 0; k < 12; ++k) {
            const float a = angle + static_cast<float>(k) * 0.5f;
            const Vec3 p = add(spot, {std::cos(a) * radius, 0.0f, std::sin(a) * radius});
            if (w.nav().isWalkableWorld(p.x, p.z)) return w.debugSpawnUnit(UnitType::Swordsman, kPlayer, p);
        }
        return -1;
    };

    // 1. Samotny żołnierz: za mało sił, więc odwrót poza zasięg.
    const int lone = spawnNear(0.0f, 55.0f);
    if (lone >= 0) {
        w.debugDamageUnitFromBuilding(lone, 1.0f, kEnemy, tower);
        const Unit& u = w.units[lone];
        const bool outside = distanceXZ(u.guardPos, spot) > range + 10.0f;
        LOG_INFO("[uitest] ostrzał wieży: samotny stan {}, cel ({:.0f},{:.0f}), zasięg {:.0f}", World::stateName(u.state),
                 u.guardPos.x, u.guardPos.z, range);
        uiCheck("samotny żołnierz wycofuje się poza zasięg wieży",
                u.state == UnitState::Moving && u.targetBuilding < 0 && outside);
        w.debugKillUnit(lone);
    }

    // 2. Szturm na wieżę ma pierwszeństwo przed gonieniem wrogiego osadnika.
    const int bait = w.debugSpawnUnit(UnitType::Settler, kEnemy, add(spot, {20.0f, 0.0f, 0.0f}));
    const int attacker = spawnNear(0.0f, 55.0f);
    if (attacker >= 0) {
        w.commandAttackBuilding({attacker}, tower);
        for (int i = 0; i < 10 && w.buildings[tower].faction == kEnemy; ++i) w.update(0.1f);
        const Unit& a = w.units[attacker];
        LOG_INFO("[uitest] priorytet wieży: stan {}, cel budynek {}, cel jednostka {}", World::stateName(a.state),
                 a.targetBuilding.get(), a.targetUnit.get());
        uiCheck("szturm wieży ma priorytet nad gonieniem osadników",
                a.alive && a.targetBuilding.get() == tower && a.targetUnit < 0);
        w.debugKillUnit(attacker);
    }
    w.debugKillUnit(bait);

    // 3. Grupa z przewagą: atak na wieżę zamiast stania pod ostrzałem.
    std::vector<int> group;
    for (int i = 0; i < 4; ++i) {
        const int id = spawnNear(0.0f, 55.0f);   // ciasno razem: grupa liczy się jako przewaga
        if (id >= 0) group.push_back(id);
    }
    if (group.size() >= 2) {
        w.debugDamageUnitFromBuilding(group[0], 1.0f, kEnemy, tower);
        const Unit& u = w.units[group[0]];
        LOG_INFO("[uitest] ostrzał wieży: grupa {} żołnierzy, stan {}, cel budynek {}", group.size(),
                 World::stateName(u.state), u.targetBuilding.get());
        uiCheck("grupa żołnierzy atakuje wieżę, która ich ostrzeliwuje",
                u.state == UnitState::Attack && u.targetBuilding.get() == tower);
    }
    for (int id : group) w.debugKillUnit(id);
    w.demolish(tower);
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

// Zapis i wczytanie gry: zapis -> wczytanie -> ponowny zapis musi dać identyczny stan świata (te same budynki,
// jednostki, flagi, drogi, zlecenia, frakcje, surowce i stan generatora losowego), a potem gra toczy się dalej.
void SettlersApp::saveLoadTest() {
    const std::string path = "save/settlers_uitest_save.json";
    const Mode prevMode = mode_;
    mode_ = Mode::Game;   // zapis działa tylko w trakcie partii
    for (int i = 0; i < 50; ++i) world_->update(0.1f);   // świat "w ruchu" (tragarze w drodze, budowy)
    nlohmann::json before;
    world_->saveState(before);
    int unitsBefore = 0, buildingsBefore = 0;
    for (const auto& u : world_->units) unitsBefore += u.alive ? 1 : 0;
    for (const auto& b : world_->buildings) buildingsBefore += b.alive ? 1 : 0;
    const bool saved = saveGame(path);
    const size_t meshesBefore = engine_.getMeshManager()->meshCount();
    const bool loaded = saved && loadGame(path);
    // Wczytanie tworzy nowy świat - siatki starego (teren, drogi, granice) muszą zostać zwolnione.
    const size_t meshesAfter = engine_.getMeshManager()->meshCount();
    LOG_INFO("[uitest] siatki w MeshManager: przed wczytaniem {}, po {}", meshesBefore, meshesAfter);
    uiCheck("wczytanie gry nie zostawia siatek starego świata", meshesAfter <= meshesBefore + 5);
    uiCheck("zapis i wczytanie gry z pliku", saved && loaded);
    if (!loaded) {
        mode_ = prevMode;
        return;
    }
    nlohmann::json after;
    world_->saveState(after);
    std::string diff;
    // Wszystkie klucze zapisu (z obu stron) - nowe pole w saveState jest sprawdzane bez dopisywania go tutaj.
    std::set<std::string> keys;
    for (auto it = before.begin(); it != before.end(); ++it) keys.insert(it.key());
    for (auto it = after.begin(); it != after.end(); ++it) keys.insert(it.key());
    for (const std::string& key : keys) {
        if (!before.contains(key) || !after.contains(key) || before[key] != after[key]) diff += (diff.empty() ? "" : ", ") + key;
    }
    uiCheck("zapis zawiera wiedzę AI o mapie (mgła wojny AI)", before.contains("fogExploredAi") && before.contains("aiFogOfWar"));
    LOG_INFO("[uitest] zapis/wczytanie: budynki {}, jednostki {}, plik {} KB, różnice: {}", buildingsBefore, unitsBefore,
             std::filesystem::exists(path) ? std::filesystem::file_size(path) / 1024 : 0, diff.empty() ? "brak" : diff);
    uiCheck("po wczytaniu stan świata jest identyczny z zapisanym", diff.empty());
    // Gra toczy się dalej: symulacja bez błędów, ludzie dalej żyją i pracują.
    const float t0 = world_->gameTime;
    for (int i = 0; i < 600; ++i) world_->update(0.1f);
    int unitsAfter = 0;
    for (const auto& u : world_->units) unitsAfter += u.alive ? 1 : 0;
    LOG_INFO("[uitest] po wczytaniu 60 s gry: jednostek {} (było {})", unitsAfter, unitsBefore);
    uiCheck("po wczytaniu gra toczy się dalej", world_->gameTime > t0 + 59.0f && unitsAfter > unitsBefore / 2);
    // Zapis z końcówką float (jak w sejwie użytkownika) oraz rzeczywiste uszkodzenie.
    int repairHouse = -1;
    for (size_t i = 0; i < world_->buildings.size(); ++i) {
        const Building& b = world_->buildings[i];
        if (b.alive && b.constructed && b.faction == kPlayer && b.type == BuildingType::House) {
            repairHouse = static_cast<int>(i);
            break;
        }
    }
    uiCheck("zapis testowy zawiera dom do kontroli napraw", repairHouse >= 0);
    if (repairHouse >= 0) {
        const float maximum = buildingDef(BuildingType::House).maxHp;
        world_->buildings[repairHouse].hp = maximum - 0.00336f;
        world_->buildings[repairHouse].repairBlocked = true;
        const bool residueLoaded = saveGame(path) && loadGame(path);
        uiCheck("wczytanie usuwa końcówkę float i błędny brak desek", residueLoaded &&
                world_->buildings[repairHouse].hp == maximum && !world_->buildings[repairHouse].repairBlocked);
        world_->buildings[repairHouse].hp = 119.0f;
        world_->buildings[repairHouse].repairCredit = 0.0f;
        world_->buildings[repairHouse].repairBlocked = true;
        world_->buildings[repairHouse].lastDamagedTime = world_->gameTime - 100.0f;
        world_->debugSetStock(kPlayer, Resources::filled(100));
        world_->debugSpawnUnit(UnitType::Settler, kPlayer, world_->buildings[repairHouse].door());
        const bool damageLoaded = saveGame(path) && loadGame(path);
        uiCheck("wczytanie zachowuje prawdziwe obrażenia i potrzebę naprawy", damageLoaded &&
                world_->buildings[repairHouse].hp == 119.0f && world_->needsRepairPublic(world_->buildings[repairHouse]));
        for (int i = 0; i < 1500 && world_->buildings[repairHouse].hp < maximum; ++i) world_->update(0.1f);
        uiCheck("uszkodzony dom po wczytaniu jest naprawiany do pełna", damageLoaded &&
                world_->buildings[repairHouse].hp == maximum && !world_->buildings[repairHouse].repairBlocked);
    }
    // Wiele slotów: zapis do dwóch plików i lista zapisów w oknie (nazwa + czas gry).
    const std::string pathA = "save/settlers_uitest_save_a.json";
    const std::string pathB = "save/settlers_uitest_save_b.json";
    const bool savedA = saveGame(pathA, "Test A");
    const bool savedB = saveGame(pathB, "Test B");
    const auto slots = listSaveSlots();
    bool foundA = false, foundB = false;
    for (const auto& slot : slots) {
        foundA |= slot.name == "Test A";
        foundB |= slot.name == "Test B";
    }
    uiCheck("lista zapisów pokazuje wiele slotów", savedA && savedB && foundA && foundB);
    std::set<std::string> pathsBefore;
    for (const auto& slot : slots) pathsBefore.insert(slot.path);
    saveToNewSlot();   // akcja przycisku "Nowy zapis"
    std::vector<std::string> newPaths;
    for (const auto& slot : listSaveSlots()) {
        if (!pathsBefore.count(slot.path)) newPaths.push_back(slot.path);
    }
    uiCheck("Nowy zapis tworzy nowy slot na liście", !newPaths.empty());
    std::error_code ec;
    for (const std::string& created : newPaths) std::filesystem::remove(created, ec);
    std::filesystem::remove(pathA, ec);
    std::filesystem::remove(pathB, ec);
    std::filesystem::remove(path, ec);
    mode_ = prevMode;
}

// Siatki przestrzenne (optymalizacja) muszą dawać te same wyniki co pełny skan:
// właściciel terenu z mapy komórek = dokładny, najbliższy wróg z kubełków = z przeglądu wszystkich jednostek.
void SettlersApp::spatialGridTest() {
    World& w = *world_;
    w.update(0.1f);   // kubełki jednostek z bieżących pozycji
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> coord(-kWorldHalf + 5.0f, kWorldHalf - 5.0f);
    int ownerMismatch = 0;
    for (int i = 0; i < 3000; ++i) {
        const Vec3 p{coord(rng), 0.0f, coord(rng)};
        if (w.territoryOwnerAt(p) != w.territoryOwnerExactPublic(p)) ++ownerMismatch;
    }
    int enemyMismatch = 0, protectedMismatch = 0;
    for (int i = 0; i < 300; ++i) {
        const Vec3 p{coord(rng), 0.0f, coord(rng)};
        const int f = i % kFactionCount;
        const float radius = 90.0f;
        // Pełny przegląd (wzorzec) - ta sama reguła co findEnemyUnitNear.
        int best = -1, protectedBest = -1;
        float bestScore = std::numeric_limits<float>::max();
        float protectedScore = std::numeric_limits<float>::max();
        for (size_t k = 0; k < w.units.size(); ++k) {
            const Unit& u = w.units[k];
            if (!u.alive || u.faction == f || u.state == UnitState::Garrison) continue;
            const float d = std::sqrt((u.pos.x - p.x) * (u.pos.x - p.x) + (u.pos.z - p.z) * (u.pos.z - p.z));
            if (d > radius) continue;
            const float score = d + (u.type == UnitType::Settler ? 40.0f : 0.0f);
            if (score < bestScore) {
                bestScore = score;
                best = static_cast<int>(k);
            }
            // Ta sama reguła co ostrzał wieży: cywil na własnym terytorium jest pomijany.
            if (u.type == UnitType::Settler && w.isInTerritory(u.faction, u.pos)) continue;
            if (score < protectedScore) {
                protectedScore = score;
                protectedBest = static_cast<int>(k);
            }
        }
        if (w.findEnemyUnitNearPublic(f, p, radius) != best) ++enemyMismatch;
        if (w.findEnemyUnitNearPublic(f, p, radius, true) != protectedBest) ++protectedMismatch;
    }
    LOG_INFO("[uitest] siatki przestrzenne: różnice właściciela terenu {}/3000, najbliższego wroga {}/300, "
             "z ochroną osadników {}/300", ownerMismatch, enemyMismatch, protectedMismatch);
    uiCheck("mapa właścicieli terenu daje te same wyniki co dokładne liczenie", ownerMismatch == 0);
    uiCheck("kubełki jednostek dają tego samego najbliższego wroga co pełny przegląd", enemyMismatch == 0);
    uiCheck("wieża pomija cywilów na ich własnym terytorium", protectedMismatch == 0);
}

// Stabilne uchwyty: slot poległej jednostki jest po kwarantannie zajmowany przez nową (wektor nie rośnie),
// stare odwołanie (cel ataku) do zabitej jednostki daje -1, a nie nową jednostkę z tego samego slotu.
void SettlersApp::slotReuseTest() {
    World& w = *world_;
    const Vec3 c = w.buildings[w.factions[kPlayer].castle].pos;
    const Vec3 p{c.x + 30.0f, 0.0f, c.z + 30.0f};
    const int victim = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, p);
    const int hunter = w.debugSpawnUnit(UnitType::Swordsman, kPlayer, p);
    w.units[hunter].targetUnit = victim;
    const bool refBefore = w.units[hunter].targetUnit == victim;
    w.debugKillUnit(victim);
    const bool refDuringQuarantine = w.units[hunter].targetUnit == victim;   // martwa, ale jeszcze ta sama
    const size_t sizeBefore = w.units.size();
    w.gameTime += 10.0f;   // po kwarantannie
    // Nowe jednostki zajmują wolne sloty (najstarszy wolny najpierw) - aż trafi na slot ofiary.
    int reused = -1;
    std::vector<int> spawned;
    for (int i = 0; i < 64 && reused < 0; ++i) {
        const int id = w.debugSpawnUnit(UnitType::Settler, kPlayer, p);
        spawned.push_back(id);
        if (id == victim) reused = id;
    }
    const bool noGrowth = w.units.size() <= sizeBefore + spawned.size() && reused == victim;
    const bool staleRef = w.units[hunter].targetUnit == -1;
    LOG_INFO("[uitest] sloty: odwołanie przed {} w kwarantannie {}, slot ofiary użyty ponownie {}, stare odwołanie = {}, "
             "wolnych slotów {}", refBefore, refDuringQuarantine, reused == victim, w.units[hunter].targetUnit.get(),
             w.freeSlotCount());
    uiCheck("odwołanie do jednostki działa, także w czasie kwarantanny po śmierci", refBefore && refDuringQuarantine);
    uiCheck("slot poległej jednostki zajmuje nowa jednostka (wektor nie rośnie)", noGrowth);
    uiCheck("stare odwołanie do jednostki z ponownie użytego slotu daje -1", staleRef);
    for (int id : spawned) w.debugKillUnit(id);
    w.debugKillUnit(hunter);
}

// Nieaktualne odwołania: tragarze idą z towarem do magazynów, magazyny zostają zburzone, po kwarantannie ich sloty
// zajmują nowe budynki. Odwołania tragarzy (cel dostawy) muszą dać "brak", a nie nowy budynek ani indeks -1
// (w buildzie z -D_GLIBCXX_ASSERTIONS wyjście poza wektor przerywa program - test wtedy go wykrywa).
void SettlersApp::staleRefTest() {
    World& w = *world_;
    const bool aiWas = w.aiEnabled;
    w.aiEnabled = false;
    const Vec3 c = w.buildings[w.factions[kPlayer].castle].pos;
    auto placeHouse = [&]() {
        for (float r = 40.0f; r < 240.0f; r += 7.0f) {
            for (int k = 0; k < 24; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 24.0f + r * 0.03f;
                const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (w.canPlace(BuildingType::House, p, kPlayer)) return w.placeBuilding(BuildingType::House, p, kPlayer, true);
            }
        }
        return -1;
    };
    // Flaga odbioru: dowolna żywa flaga gracza.
    int flag = -1;
    for (size_t i = 0; i < w.flags.size() && flag < 0; ++i) {
        if (w.flags[i].alive && w.flags[i].faction == kPlayer) flag = static_cast<int>(i);
    }
    const int target = placeHouse();   // "magazyn" docelowy tragarza - zaraz zniknie
    const int carrier = w.debugSpawnUnit(UnitType::Settler, kPlayer, flag >= 0 ? w.flags[flag].pos : c);
    if (flag < 0 || target < 0) {
        uiCheck("test nieaktualnych odwołań: jest flaga i miejsce na budynek", false);
        return;
    }
    w.demolish(target);
    w.gameTime += 40.0f;   // po kwarantannie slotów budynków
    int reusedId = -1;
    for (int k = 0; k < 64 && reusedId != target; ++k) {
        reusedId = placeHouse();
        if (reusedId < 0) break;
    }
    // Tragarz stoi przy fladze odbioru, a jego cel dostawy to zburzony budynek, którego slot zajął już nowy.
    Unit& u = w.units[carrier];
    u.state = UnitState::GoToRoad;
    u.atFlag = flag;
    u.jobFlag = flag;
    u.carry = CarryType::Wood;
    u.carryCount = 1;
    u.path.clear();
    u.pos = w.flags[flag].pos;
    // Odwołanie z generacją sprzed zburzenia (jak u tragarza, który dostał zlecenie, zanim magazyn zniknął):
    // setLoadedIndex daje generację 0, a slot po ponownym użyciu ma już generację >= 1 - odwołanie nieaktualne.
    u.jobDest.setLoadedIndex(target);
    const bool staleBefore = u.jobDest == -1;
    for (int i = 0; i < 20; ++i) w.update(0.1f);   // tragarz przechodzi przez kod odbioru towaru
    LOG_INFO("[uitest] nieaktualne odwołania: slot budynku użyty ponownie {}, odwołanie tragarza nieaktualne {}, gra trwa",
             reusedId == target, staleBefore);
    uiCheck("tragarz z nieaktualnym celem dostawy (slot zajęty przez nowy budynek) nie psuje gry",
            reusedId == target && staleBefore && w.units[carrier].alive);
    w.debugKillUnit(carrier);
    w.aiEnabled = aiWas;
}

// Mgła wojny AI: komputer nie zna budynku gracza, dopóki jego ludzie go nie zobaczą (nie może go wybrać na cel
// fali ataku); po przejściu łucznika wroga obok budynek jest znany. Szukanie miejsca: ten sam wynik za każdym razem.
void SettlersApp::aiFogTest() {
    World& w = *world_;
    const bool aiFogWas = w.aiFogOfWar;
    w.aiFogOfWar = true;
    int target = -1;
    for (size_t i = 0; i < w.buildings.size() && target < 0; ++i) {
        const Building& b = w.buildings[i];
        if (b.alive && b.faction == kPlayer && !w.exploredBy(kEnemy, b.pos)) target = static_cast<int>(i);
    }
    if (target < 0) {
        LOG_INFO("[uitest] mgła AI: wróg zna już wszystkie budynki gracza - część testu pominięta");
    } else {
        auto known = [&]() {
            const auto list = w.aiKnownEnemyBuildingsPublic(kEnemy);
            return std::find(list.begin(), list.end(), target) != list.end();
        };
        const bool hiddenBefore = !w.aiKnowsPublic(kEnemy, w.buildings[target].pos) && !known();
        const int scout = w.debugSpawnUnit(UnitType::Archer, kEnemy, w.buildings[target].door());
        for (int i = 0; i < 4; ++i) w.update(0.2f);   // mgła odświeża się co 0,15 s
        const bool knownAfter = w.aiKnowsPublic(kEnemy, w.buildings[target].pos) && known();
        w.debugKillUnit(scout);
        LOG_INFO("[uitest] mgła AI: budynek gracza nieznany przed zwiadem {}, znany po {}, wróg zna {:.0f}% mapy", hiddenBefore,
                 knownAfter, w.exploredFraction(kEnemy) * 100.0f);
        uiCheck("AI nie zna budynku gracza na nieodkrytym terenie", hiddenBefore);
        uiCheck("AI zna budynek gracza po zwiadzie", knownAfter);
    }
    w.aiFogOfWar = aiFogWas;

    // Deterministyczne szukanie miejsca: dwa wywołania - to samo miejsce, najbliżej środka z dostępnych.
    const Vec3 home = w.buildings[w.factions[kPlayer].castle].pos;
    Vec3 a{}, b{};
    const bool fa = w.findPlacementNearPublic(BuildingType::House, kPlayer, home, 20.0f, 160.0f, a);
    const bool fb = w.findPlacementNearPublic(BuildingType::House, kPlayer, home, 20.0f, 160.0f, b);
    LOG_INFO("[uitest] szukanie miejsca: {} ({:.1f}, {:.1f}) / {} ({:.1f}, {:.1f})", fa, a.x, a.z, fb, b.x, b.z);
    uiCheck("szukanie miejsca na budynek daje ten sam wynik (bez losowania)", fa && fb && distanceXZ(a, b) < 0.01f);
}

// Mgła wojny i zwiad: zamek wroga na początku nieodkryty (jego jednostek nie widać, nie można ich zaznaczyć);
// miecznik gracza podchodzi - zamek odkryty i widoczny; miecznik ginie - zamek zostaje odkryty, ale nie jest widoczny.
void SettlersApp::fogOfWarTest() {
    World& w = *world_;
    w.fogOfWar = true;
    for (int i = 0; i < 5; ++i) w.update(0.1f);
    const Vec3 home = w.buildings[w.factions[kPlayer].castle].pos;
    const int ec = w.factions[kEnemy].castle;
    const Vec3 enemy = w.buildings[ec].pos;
    const bool homeVisible = w.visibleToPlayer(home);
    const bool enemyHiddenAtStart = !w.exploredByPlayer(enemy) && !w.visibleToPlayer(enemy);
    // Zwiadowca obok zamku wroga
    const int scout = w.debugSpawnUnit(UnitType::Swordsman, kPlayer, add(w.buildings[ec].door(), {0.0f, 0.0f, 25.0f}));
    for (int i = 0; i < 5; ++i) w.update(0.1f);
    const bool enemySeen = w.exploredByPlayer(enemy) && w.visibleToPlayer(enemy);
    w.debugKillUnit(scout);
    for (int i = 0; i < 5; ++i) w.update(0.1f);
    const bool enemyRemembered = w.exploredByPlayer(enemy) && !w.visibleToPlayer(enemy);
    LOG_INFO("[uitest] mgła wojny: zamek gracza widoczny {}, zamek wroga na starcie ukryty {}, po zwiadzie widoczny {}, "
             "po odejściu zwiadowcy odkryty-niewidoczny {}",
             homeVisible, enemyHiddenAtStart, enemySeen, enemyRemembered);
    uiCheck("mgła wojny: teren wroga ukryty, dopóki nie dotrze tam zwiadowca", homeVisible && enemyHiddenAtStart && enemySeen);
    uiCheck("mgła wojny: odkryty teren zostaje odkryty, ale bez zwiadu nie jest widoczny", enemyRemembered);
}

// Wolna gra po zwycięstwie (zgłoszenie gracza: po pokonaniu wroga chce dalej rozbudowywać osadę):
// zamek wroga pada -> okno zwycięstwa -> "Graj dalej" -> symulacja biegnie, można budować, okno nie wraca.
void SettlersApp::freePlayTest() {
    World& w = *world_;
    w.fogOfWar = true;   // koniec gry ma odkryć mapę także wtedy, gdy mgła była włączona
    w.factions[kEnemy].defeated = true;
    w.update(0.1f);
    uiCheck("pokonanie wroga = zwycięstwo gracza", w.winner == kPlayer);
    showGameOver();
    const bool overShown = mode_ == Mode::GameOver && gameOverWindow_->isVisible();
    const Vec3 far{kWorldHalf - 30.0f, 0.0f, -kWorldHalf + 30.0f};
    uiCheck("koniec gry odkrywa całą mapę", !w.fogOfWar && w.visibleToPlayer(far) && w.exploredByPlayer(far));
    continueAfterGameOver();
    uiCheck("mgła pozostaje odkryta po kliknięciu Graj dalej / Oglądaj mapę",
            !w.fogOfWar && w.visibleToPlayer(far) && w.exploredByPlayer(far));
    const float t0 = w.gameTime;
    for (int i = 0; i < 20 && simulationRunning(); ++i) w.update(0.1f);
    // Budowa w wolnej grze: plac budowy Domu obok zamku.
    const Vec3 home = w.buildings[w.factions[kPlayer].castle].pos;
    int house = -1;
    for (float r = 40.0f; r < 230.0f && house < 0; r += 6.0f) {
        for (int k = 0; k < 48 && house < 0; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f;
            const Vec3 p = w.snapToGrid(add(home, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (w.canPlace(BuildingType::House, p, kPlayer)) house = w.placeBuilding(BuildingType::House, p, kPlayer, false);
        }
    }
    LOG_INFO("[uitest] wolna gra: okno zwycięstwa {}, tryb gry {}, czas +{:.1f} s, plac Domu {}", overShown ? "tak" : "nie",
             mode_ == Mode::Game ? "Game" : "inny", w.gameTime - t0, house >= 0 ? "jest" : "brak");
    uiCheck("po zwycięstwie 'Graj dalej' wraca do gry i symulacja biegnie",
            overShown && freePlay_ && mode_ == Mode::Game && gameStarted_ && w.gameTime > t0 + 1.5f && house >= 0);
}

// Osadnicy uciekają przed wrogim wojskiem (zamiast pracować i ginąć), a obrońca na własnej ziemi
// dostaje mniej obrażeń niż walczący na obcym terytorium.
void SettlersApp::fleeAndDefenseTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const int castle = w.factions[kPlayer].castle;
    if (castle < 0 || !w.buildings[castle].alive) {
        uiCheck("jest zamek do testu ucieczki", false);
        return;
    }
    const Vec3 c = w.buildings[castle].pos;
    const Vec3 ref = w.buildings[castle].door();   // środek zamku blokuje nawigację (region -1)

    Vec3 spot{};
    bool found = false;
    for (float r = 70.0f; r < 200.0f && !found; r += 8.0f) {
        for (int k = 0; k < 32 && !found; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 32.0f + r * 0.03f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (w.nav().isWalkableWorld(p.x, p.z) && w.nav().sameRegion(ref, p)) {
                spot = p;
                found = true;
            }
        }
    }
    if (!found) {
        uiCheck("jest miejsce do testu ucieczki", false);
        return;
    }
    const int settler = w.debugSpawnUnit(UnitType::Settler, kPlayer, spot);
    const int enemy = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, add(spot, {5.0f, 0.0f, 0.0f}));
    w.update(0.1f);
    const Unit& s = w.units[settler];
    const bool shelter = s.fleeTo >= 0 && w.buildings[s.fleeTo.get()].alive &&
                         (w.buildings[s.fleeTo.get()].type == BuildingType::Castle ||
                          w.buildings[s.fleeTo.get()].type == BuildingType::Tower);
    LOG_INFO("[uitest] ucieczka: stan {}, schronienie {} (cel {})", World::stateName(s.state),
             shelter ? buildingDef(w.buildings[s.fleeTo.get()].type).name : "brak", s.fleeTo.get());
    uiCheck("osadnik ucieka przed wrogim żołnierzem", s.alive && s.state == UnitState::Flee);
    uiCheck("ucieczka prowadzi pod wieżę albo zamek", shelter);
    // Ucieczka w pole ma trwać także w następnym kroku. Wcześniej brak fleeTo
    // był odczytywany jako polecenie ponownego wyboru zamku, mimo aktywnej trasy.
    w.units[settler].fleeTo = -1;
    w.units[settler].fleeCheck = 0.8f;
    const Vec3 fieldStart = w.units[settler].pos;
    const Vec3 fieldGoal = add(fieldStart, {-40.0f, 0.0f, 0.0f});
    w.units[settler].goal = fieldGoal;
    w.units[settler].path = {fieldGoal};
    w.units[settler].pathIndex = 0;
    w.units[enemy].attackCooldown = 1000.0f;
    w.update(0.1f);
    uiCheck("ucieczka w pole nie wraca od razu pod zamek", w.units[settler].alive &&
            w.units[settler].state == UnitState::Flee && w.units[settler].fleeTo < 0 &&
            distanceXZ(w.units[settler].goal, fieldGoal) < 0.1f &&
            distanceXZ(w.units[settler].pos, w.units[enemy].pos) > distanceXZ(fieldStart, w.units[enemy].pos));
    w.debugKillUnit(enemy);
    w.debugKillUnit(settler);

    // Łucznik w zasięgu strzału (50 j.) - osadnik ma zacząć uciekać. Miecznik w tej odległości już nie.
    const int watcher = w.debugSpawnUnit(UnitType::Settler, kPlayer, spot);
    const int farEnemy = w.debugSpawnUnit(UnitType::Archer, kEnemy, add(spot, {50.0f, 0.0f, 0.0f}));
    w.update(0.1f);
    LOG_INFO("[uitest] ucieczka przed łucznikiem: stan {}", World::stateName(w.units[watcher].state));
    uiCheck("osadnik ucieka, gdy jest w zasięgu strzału łucznika", w.units[watcher].alive &&
                                                                   w.units[watcher].state == UnitState::Flee);
    w.debugKillUnit(farEnemy);
    w.debugKillUnit(watcher);

    // Miecznik w tej samej odległości (60 j.) nie sięga - osadnik nie ma powodu uciekać.
    const int calmSettler = w.debugSpawnUnit(UnitType::Settler, kPlayer, spot);
    const int farMelee = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, add(spot, {60.0f, 0.0f, 0.0f}));
    w.update(0.1f);
    uiCheck("osadnik nie ucieka przed miecznikiem poza zasięgiem", w.units[calmSettler].alive &&
                                                                     w.units[calmSettler].state != UnitState::Flee);
    w.debugKillUnit(farMelee);
    w.debugKillUnit(calmSettler);

    // Łucznik na 60 j. jest już poza nowym zasięgiem 55 - osadnik nie ma powodu uciekać.
    const int calmArcherTarget = w.debugSpawnUnit(UnitType::Settler, kPlayer, spot);
    const int farArcher = w.debugSpawnUnit(UnitType::Archer, kEnemy, add(spot, {60.0f, 0.0f, 0.0f}));
    w.update(0.1f);
    uiCheck("osadnik nie ucieka przed łucznikiem poza zasięgiem 55", w.units[calmArcherTarget].alive &&
                                                                       w.units[calmArcherTarget].state != UnitState::Flee);
    w.debugKillUnit(farArcher);
    w.debugKillUnit(calmArcherTarget);

    // Osadnik JUŻ stoi przy zamku i jest atakowany. Ma porzucić to schronienie
    // i uciekać dalej (inna wieża/zamek albo pole), a nie stać w miejscu ataku.
    const int cornered = w.debugSpawnUnit(UnitType::Settler, kPlayer, ref);
    const int pursuer = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, add(ref, {5.0f, 0.0f, 0.0f}));
    w.units[cornered].hp = 1000.0f;
    w.units[cornered].state = UnitState::Flee;
    w.units[cornered].fleeTo = castle;
    w.units[cornered].fleeCheck = 0.0f;
    w.units[pursuer].hp = 10000.0f;   // obrona zamku nie kończy scenariusza przed sprawdzeniem ucieczki
    w.units[pursuer].attackCooldown = 1000.0f;
    bool leftCastle = false, returnedToCastle = false;
    for (int step = 0; step < 12; ++step) {
        w.debugDamageUnit(cornered, 0.01f, kEnemy);
        w.update(0.1f);
        if (w.units[cornered].fleeTo != castle) leftCastle = true;
        else if (leftCastle) returnedToCastle = true;
    }
    uiCheck("atakowany osadnik porzuca atakowane schronienie i ucieka dalej", w.units[cornered].alive &&
            leftCastle && !returnedToCastle && distanceXZ(w.units[cornered].pos, ref) > 1.0f);
    w.debugKillUnit(pursuer);
    w.debugKillUnit(cornered);

    // Wroga wieża z załogą strzela - osadnik musi uciekać, nawet gdy nie ma w pobliżu wrogiego żołnierza.
    Vec3 towerPos{};
    bool towerSpot = false;
    for (float r = 220.0f; r < 430.0f && !towerSpot; r += 10.0f) {
        for (int k = 0; k < 48 && !towerSpot; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.017f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (std::abs(p.x) > kWorldHalf - 40.0f || std::abs(p.z) > kWorldHalf - 40.0f) continue;
            if (w.heightAt(p.x, p.z) < kWaterLevel + 4.0f || !w.nav().isAreaFree(p.x - 10.0f, p.z - 10.0f, p.x + 10.0f, p.z + 10.0f)) continue;
            bool nearPlayer = false;
            for (const auto& b : w.buildings) {
                nearPlayer |= b.alive && b.faction == kPlayer && distanceXZ(b.pos, p) < 200.0f;
            }
            if (!nearPlayer) {
                towerPos = p;
                towerSpot = true;
            }
        }
    }
    if (towerSpot) {
        const int tower = w.placeBuilding(BuildingType::Tower, towerPos, kEnemy, true);
        const int guard = w.debugSpawnUnit(UnitType::Swordsman, kEnemy, w.buildings[tower].door());
        w.commandGarrison({guard}, tower);
        for (int i = 0; i < 20 && w.garrisonOf(tower) == 0 && w.units[guard].alive; ++i) w.update(0.1f);
        Vec3 settlerPos{};
        bool settlerSpot = false;
        const float towerReach = buildingDef(BuildingType::Tower).attackRange;
        for (float r = 70.0f; r < towerReach - 10.0f && !settlerSpot; r += 6.0f) {
            for (int k = 0; k < 24 && !settlerSpot; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 24.0f;
                const Vec3 p = add(towerPos, {std::cos(a) * r, 0.0f, std::sin(a) * r});
                if (w.nav().isWalkableWorld(p.x, p.z)) {
                    settlerPos = p;
                    settlerSpot = true;
                }
            }
        }
        if (w.garrisonOf(tower) > 0 && settlerSpot) {
            const int towerVictim = w.debugSpawnUnit(UnitType::Settler, kPlayer, settlerPos);
            w.update(0.1f);
            LOG_INFO("[uitest] wroga wieża: załoga {}, osadnik stan {}", w.garrisonOf(tower),
                     World::stateName(w.units[towerVictim].state));
            uiCheck("osadnik ucieka przed wrogą wieżą z załogą", w.units[towerVictim].alive &&
                                                                      w.units[towerVictim].state == UnitState::Flee);
        } else {
            LOG_INFO("[uitest] wroga wieża: brak załogi/miejsca - test wieży pominięty");
        }
    } else {
        LOG_INFO("[uitest] brak miejsca na wrogą wieżę - test wieży pominięty");
    }

    // Bonus obrony: identyczni miecznicy na własnej ziemi i poza nią, obrażenia od wroga.
    Vec3 outside{};
    bool haveOutside = false;
    for (float r = 200.0f; r < 430.0f && !haveOutside; r += 10.0f) {
        for (int k = 0; k < 32 && !haveOutside; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 32.0f + r * 0.02f;
            const Vec3 p = w.snapToGrid({c.x + std::cos(a) * r, 0.0f, c.z + std::sin(a) * r});
            if (w.territoryOwnerAt(p) != kPlayer && w.nav().isWalkableWorld(p.x, p.z)) {
                outside = p;
                haveOutside = true;
            }
        }
    }
    if (!haveOutside) {
        LOG_INFO("[uitest] brak miejsca poza terytorium - test bonusu obrony pominięty");
        return;
    }
    const Vec3 home = w.buildings[castle].door();
    const int defender = w.debugSpawnUnit(UnitType::Swordsman, kPlayer, home);
    const int invader = w.debugSpawnUnit(UnitType::Swordsman, kPlayer, outside);
    const float maxHp = unitDef(UnitType::Swordsman).maxHp;
    w.units[defender].hp = maxHp;
    w.units[invader].hp = maxHp;
    w.debugDamageUnit(defender, 60.0f, kEnemy);
    w.debugDamageUnit(invader, 60.0f, kEnemy);
    LOG_INFO("[uitest] bonus obrony: na własnej ziemi {:.0f} PŻ, poza terytorium {:.0f} PŻ", w.units[defender].hp,
             w.units[invader].hp);
    uiCheck("obrońca na własnej ziemi dostaje mniej obrażeń", w.units[defender].hp > w.units[invader].hp + 5.0f);
    w.debugKillUnit(defender);
    w.debugKillUnit(invader);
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

// Statystyki (F2): okno z zakładkami, historia próbek rośnie wraz z czasem gry.
void SettlersApp::statsTest() {
    if (!statsWindow_ || !statsTabs_ || !statsPanel_) {
        uiCheck("okno statystyk istnieje", false);
        return;
    }
    const size_t before = statsTracker_.samples().size();
    world_->gameTime = statsTracker_.lastSampleTime() + 31.0f;
    statsTracker_.update(world_->gameTime, [this]() { return sampleWorld(*world_); });
    const bool historyGrew = statsTracker_.samples().size() > before;

    const Mode wasMode = mode_;
    mode_ = Mode::Game;
    showStats_ = true;
    statsTab_ = 2;
    updateContextWindows();
    const bool visible = statsWindow_->isVisible();
    const bool tabOk = statsTabs_->selected() == 2 && statsTab_ == 2;
    LOG_INFO("[uitest] statystyki: okno {}, zakładka {}, próbki {} -> {}", visible ? "tak" : "nie",
             statsTabs_->selected(), before, statsTracker_.samples().size());
    uiCheck("statystyki: okno z zakładkami i rosnąca historia", visible && tabOk && historyGrew);
    showStats_ = false;
    updateContextWindows();

    showEconomy_ = true;
    economyTab_ = 2;
    updateContextWindows();
    uiCheck("gospodarka: okno z zakładkami (Transport)", economyWindow_->isVisible() && economyTabs_->selected() == 2);
    showEconomy_ = false;
    updateContextWindows();

    const ShadowQuality previousQuality = engine_.getRenderer()->shadowQuality();
    engine_.setShadowQuality(ShadowQuality::Low);
    const bool lowApplied = engine_.getRenderer()->shadowQuality() == ShadowQuality::Low;
    engine_.setShadowQuality(previousQuality);
    uiCheck("silnik przyjmuje preset jakości cieni", lowApplied);
    mode_ = wasMode;
}

// Planista AI (zgłoszenie gracza: AI budowało pełno kamieniarzy i drwali według sztywnej listy):
//  1. kamieniarz bez skał w zasięgu zostaje zburzony przez AI (i tak nic nie wydobędzie),
//  2. AI z 4 drwalami i 1 tartakiem przy braku desek stawia tartak, a nie piątego drwala (1 tartak = 4 drwali).
void SettlersApp::aiPlannerTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const int f = kEnemy;
    const Vec3 home = w.buildings[w.factions[f].castle].pos;
    auto place = [&](BuildingType t, bool needRock) {
        for (float r = 40.0f; r < 230.0f; r += 6.0f) {
            for (int k = 0; k < 48; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.02f;
                const Vec3 p = w.snapToGrid(add(home, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
                if (!w.canPlace(t, p, f)) continue;
                if (needRock && w.countNodesInRangePublic(NodeKind::Rock, p, buildingDef(t).workRadius) > 0) continue;
                return w.placeBuilding(t, p, f, true);
            }
        }
        return -1;
    };
    // 1. Kamieniarz w miejscu bez skał
    const int q = place(BuildingType::Quarry, true);
    if (q < 0) {
        LOG_INFO("[uitest] planista AI: brak miejsca bez skał - część 1 pominięta");
    } else {
        for (int i = 0; i < 60; ++i) w.update(0.1f);   // licznik surowców w zasięgu (co 2 s)
        w.aiEnabled = true;
        for (int i = 0; i < 80 && w.buildings[q].alive; ++i) w.update(0.1f);
        w.aiEnabled = false;
        LOG_INFO("[uitest] planista AI: kamieniarz bez skał {}", w.buildings[q].alive ? "STOI" : "zburzony");
        uiCheck("AI burzy kamieniarza, któremu skończyły się skały", !w.buildings[q].alive);
    }
    // 2. Proporcja tartak : drwale
    for (auto& b : w.buildings) {
        if (b.alive && b.faction == f && (b.type == BuildingType::Woodcutter || b.type == BuildingType::Sawmill)) w.demolish(static_cast<int>(&b - &w.buildings[0]));
    }
    w.update(0.1f);
    for (int k = 0; k < 4; ++k) place(BuildingType::Woodcutter, false);
    place(BuildingType::Sawmill, false);
    w.update(0.1f);
    for (auto& b : w.buildings) {   // "pracowały już" - nie traktujemy ich jak świeżo postawionych
        if (b.alive && b.faction == f && (b.type == BuildingType::Woodcutter || b.type == BuildingType::Sawmill)) b.produced = 5;
    }
    const BuildingType choice = w.aiPlanForPublic(f, CarryType::Planks);
    LOG_INFO("[uitest] planista AI: 4 drwali + 1 tartak, brak desek -> {}", choice == BuildingType::Count ? "nic" : buildingDef(choice).name);
    uiCheck("przy 4 drwalach i 1 tartaku AI dokłada tartak, a nie drwala", choice == BuildingType::Sawmill);

    // Po nieudanej fali kolejna armia rośnie stopniowo (+3), ale najwyżej do połowy ludności frakcji.
    FactionState& ef = w.factions[kEnemy];
    const int wasPenalty = ef.wavePenalty, wasPopulation = ef.population, wasWave = ef.waveNumber;
    ef.waveNumber = 0;
    ef.population = 200;   // duża osada - limit z ludności (100) daleko
    ef.wavePenalty = 0;
    const int baseWave = w.aiRequiredWaveArmyForTest(kEnemy);
    ef.wavePenalty = 3;
    const int nextWave = w.aiRequiredWaveArmyForTest(kEnemy);
    ef.wavePenalty = 1000;
    const int bigTownWave = w.aiRequiredWaveArmyForTest(kEnemy);
    ef.population = 40;    // mała osada - limit 20 (albo baza poziomu, jeśli większa)
    const int smallTownWave = w.aiRequiredWaveArmyForTest(kEnemy);
    const int smallLimit = std::max(baseWave, 20);
    LOG_INFO("[uitest] fala AI: wymagana armia {} -> {} po karze +3; kara +1000: {} przy 200 ludności, {} przy 40",
             baseWave, nextWave, bigTownWave, smallTownWave);
    uiCheck("po nieudanej fali następna armia jest większa o 3", nextWave == baseWave + 3);
    uiCheck("wymagana armia nie przekracza połowy ludności (200 -> 100)", bigTownWave == 100);
    uiCheck("mała osada: wymagana armia ograniczona ludnością", smallTownWave == smallLimit);
    ef.wavePenalty = wasPenalty;
    ef.population = wasPopulation;
    ef.waveNumber = wasWave;
}

// Reakcja obronna AI: po ataku na terytorium wolni żołnierze dostają attackMove w rejon ataku.
void SettlersApp::aiDefenseTest() {
    World& w = *world_;
    w.aiEnabled = false;
    const int f = kEnemy;
    const int castle = w.factions[f].castle;
    if (castle < 0 || !w.buildings[castle].alive) {
        uiCheck("jest zamek AI do testu obrony", false);
        return;
    }
    const Vec3 door = w.buildings[castle].door();
    std::vector<int> squad;
    for (int i = 0; i < 3; ++i) {
        squad.push_back(w.debugSpawnUnit(UnitType::Swordsman, f, add(door, {static_cast<float>(i) * 5.0f, 0.0f, 6.0f})));
    }
    Vec3 threat{};
    bool found = false;
    for (float r = 100.0f; r < 200.0f && !found; r += 10.0f) {
        for (int k = 0; k < 24 && !found; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 24.0f;
            const Vec3 p = w.snapToGrid(add(door, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (w.nav().isWalkableWorld(p.x, p.z) && w.nav().sameRegion(door, p)) {
                threat = p;
                found = true;
            }
        }
    }
    if (!found) threat = add(door, {120.0f, 0.0f, 0.0f});
    const int victim = w.debugSpawnUnit(UnitType::Settler, f, threat);
    w.gameTime += 10.0f;   // pewność, że cooldown poprzedniego rozkazu obrony minął
    w.debugDamageUnit(victim, 0.01f, kPlayer);   // atak gracza ustawia lastAttackPos/Time dla AI
    w.aiDefendForTest(f);

    bool sent = false;
    for (int id : squad) {
        const Unit& u = w.units[id];
        if (u.alive && u.attackMove && distanceXZ(u.guardPos, threat) < 80.0f) sent = true;
    }
    LOG_INFO("[uitest] obrona AI: cel=({:.0f},{:.0f}), wysłani={}", threat.x, threat.z, sent ? "tak" : "nie");
    uiCheck("AI wysyła wolnych żołnierzy do obrony zaatakowanego rejonu", sent);
    for (int id : squad) w.debugKillUnit(id);
    w.debugKillUnit(victim);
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
    const float hunterRadius = buildingDef(BuildingType::Hunter).workRadius;
    Vec3 quiet;
    bool haveQuiet = false;
    for (float r = 30.0f; r < 175.0f && !haveQuiet; r += 6.0f) {
        for (int k = 0; k < 48 && !haveQuiet; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 48.0f + r * 0.013f;
            const Vec3 p = w.snapToGrid(add(c, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            if (!w.canPlace(BuildingType::Hunter, p, kPlayer)) continue;
            bool forestReachable = false;
            for (const auto& n : w.nodes) {
                if (!n.alive || n.kind != NodeKind::Tree || n.growth < 1.0f) continue;
                if (distanceXZ(n.pos, p) > hunterRadius + kForestRadius) continue;
                if (w.isForestAt(n.pos)) { forestReachable = true; break; }
            }
            if (!forestReachable) { quiet = p; haveQuiet = true; }
        }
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
        LOG_INFO("[uitest] brak miejsca bez lasu na terytorium - test myśliwego poza lasem pominięty");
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

// Scenariusz testu UI. Każda klatka (f = numer klatki) wykonuje jeden krok: wstrzyknięcie zdarzenia
// albo sprawdzenie jego efektu kilka klatek później (silnik potrzebuje klatki na przetworzenie wejścia).
void SettlersApp::runUiTestStep() {
    const int f = uiFrame_++;
    World& w = *world_;
    const int castle = w.factions[kPlayer].castle;
    auto project = [&](const Vec3& p, float& sx, float& sy) { return worldToScreen(*camera_, p, screenW_, screenH_, sx, sy); };

    if (f == 20) {
        // Picking: promień z ekranowej pozycji zamku musi trafić w zamek i w teren obok niego
        float sx, sy;
        const Vec3 c = add(w.buildings[castle].pos, {0.0f, 8.0f, 0.0f});
        const bool vis = project(c, sx, sy);
        const Ray ray = screenPointToRay(*camera_, sx, sy, screenW_, screenH_);
        uiCheck("worldToScreen/screenPointToRay -> pickBuilding(zamek)", vis && w.pickBuilding(ray) == castle);
        Vec3 hit;
        float gx, gy;
        const Vec3 g = add(w.buildings[castle].pos, {40.0f, 0.0f, 40.0f});
        project({g.x, w.heightAt(g.x, g.z), g.z}, gx, gy);
        const bool ground = w.pickGround(screenPointToRay(*camera_, gx, gy, screenW_, screenH_), hit);
        uiCheck("Terrain::raycast trafia w punkt terenu", ground && std::abs(hit.x - g.x) < 3.0f && std::abs(hit.z - g.z) < 3.0f);

        // Szukamy miejsca na Dom i wchodzimy w tryb budowy klawiszem "1"
        uiTarget_ = {};
        for (int i = 0; i < 400 && uiTarget_.y == 0.0f; ++i) {
            const float a = i * 0.37f, r = 35.0f + (i % 10) * 6.0f;
            const Vec3 p = w.snapToGrid(add(w.buildings[castle].pos, {std::cos(a) * r, 0.0f, std::sin(a) * r}));
            float px, py;
            if (w.canPlace(BuildingType::House, p, kPlayer) && project(p, px, py) && px > 300 && px < screenW_ - 300 &&
                py > 100 && py < screenH_ - 250) {
                uiTarget_ = p;
                uiTarget_.y = std::max(0.01f, p.y);
            }
        }
        uiSitesBefore_ = 0;
        for (const auto& b : w.buildings) uiSitesBefore_ += (b.alive && b.faction == kPlayer) ? 1 : 0;
        pushKey(SDL_SCANCODE_1, true);
    } else if (f == 22) {
        pushKey(SDL_SCANCODE_1, false);
    } else if (f == 24) {
        uiCheck("klawisz 1 włącza tryb budowy", placing_ && placeType_ == BuildingType::House);
        float sx, sy;
        project(uiTarget_, sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 28) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 30) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 34) {
        int sites = 0;
        for (const auto& b : w.buildings) sites += (b.alive && b.faction == kPlayer) ? 1 : 0;
        uiCheck("LPM stawia plac budowy", sites == uiSitesBefore_ + 1 && !placing_);
    } else if (f == 40) {
        // Ramka zaznaczenia wokół żołnierzy gracza
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        for (const auto& u : w.units) {
            if (!u.alive || u.faction != kPlayer || u.type == UnitType::Settler) continue;
            float sx, sy;
            if (!project(add(u.pos, {0.0f, 3.0f, 0.0f}), sx, sy)) continue;
            minX = std::min(minX, sx); minY = std::min(minY, sy);
            maxX = std::max(maxX, sx); maxY = std::max(maxY, sy);
        }
        uiBox_ = {minX - 15.0f, minY - 15.0f, maxX + 15.0f, maxY + 15.0f};
        pushMouseMotion(uiBox_[0], uiBox_[1]);
    } else if (f == 43) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 46) {
        pushMouseMotion(uiBox_[2], uiBox_[3]);
    } else if (f == 49) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 53) {
        uiCheck("ramka zaznacza wojsko", !selectedSoldiers().empty());
        // Rozkaz ruchu PPM
        uiMoveTarget_ = add(w.buildings[castle].pos, {0.0f, 0.0f, -45.0f});
        uiMoveTarget_.y = w.heightAt(uiMoveTarget_.x, uiMoveTarget_.z);
        float sx, sy;
        project(uiMoveTarget_, sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 56) {
        pushMouseButton(SDL_BUTTON_RIGHT, true);
    } else if (f == 58) {
        pushMouseButton(SDL_BUTTON_RIGHT, false);
    } else if (f == 62) {
        bool ordered = !selectedSoldiers().empty();
        for (int id : selectedSoldiers()) {
            const Unit& u = w.units[id];
            if (std::abs(u.guardPos.x - uiMoveTarget_.x) > 25.0f || std::abs(u.guardPos.z - uiMoveTarget_.z) > 25.0f) ordered = false;
        }
        uiCheck("PPM wydaje rozkaz marszu", ordered);
        // Kliknięcie w zamek zaznacza budynek
        float sx, sy;
        project(add(w.buildings[castle].pos, {0.0f, 8.0f, 0.0f}), sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 65) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 67) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 70) {
        uiCheck("LPM na zamku zaznacza budynek", selectedBuilding_ == castle);
        // Kółko myszy z ułamkowymi wartościami (precyzyjna mysz / touchpad)
        float sx, sy;
        project(add(w.buildings[castle].pos, {60.0f, 0.0f, 60.0f}), sx, sy);
        pushMouseMotion(std::clamp(sx, 400.0f, screenW_ - 400.0f), std::clamp(sy, 200.0f, screenH_ - 300.0f));
        uiDistBefore_ = cam_.distance();
        for (int i = 0; i < 4; ++i) {
            SDL_Event ev{};
            ev.type = SDL_EVENT_MOUSE_WHEEL;
            ev.wheel.y = 0.4f;
            SDL_PushEvent(&ev);
        }
    } else if (f == 90) {
        uiCheck("kółko myszy przybliża kamerę", cam_.distance() < uiDistBefore_ * 0.9f);
        // Podpowiedź brakujących surowców: zerujemy drewno i najeżdżamy na przycisk "Dom"
        {
            Resources r = world_->factions[kPlayer].res;
            r[CarryType::Planks] = 0;
            world_->debugSetStock(kPlayer, r);
        }
        float hx = 0.0f, hy = 0.0f;
        buildBarSlotCenter(0, hx, hy);   // przycisk "Dom" na dolnym pasku
        pushMouseMotion(hx, hy);
    } else if (f == 94) {
        uiCheck("podpowiedź pokazuje brakujące surowce", hoverMissing_.find("20 desek") != std::string::npos);
        LOG_INFO("[uitest] podpowiedź: \"{}\"", hoverMissing_);
        crowdAndAccessTest();
        uiCheck("każdy typ budynku zostaje ukończony przez osadników", constructionStressTest());
        repairHealResourceTest();
        mountainBuildingsTest();
        territoryCaptureTest();
        towerAssaultTest();
        towerHarassTest();
        economyRoadTest();
        productionChainTest();
        storageJamTest();
        autoRecruitTest();
        aiPlannerTest();
        aiDefenseTest();
        spatialGridTest();
        slotReuseTest();
        {
            // Zmiana filtra tekstur w trakcie gry: bez vkDeviceWaitIdle - nowe samplery, podmiana deskryptorów
            // klatka po klatce, stare samplery niszczone po klatkach w locie (sprawdzane walidacją Vulkan).
            const TextureFilter was = engine_.getTextureFilter();
            engine_.setTextureFilter(TextureFilter::Linear);
            engine_.setTextureFilter(was);
            uiCheck("zmiana filtra tekstur w trakcie gry", engine_.getTextureFilter() == was);
        }
        aiFogTest();
        staleRefTest();
        fogOfWarTest();
        saveLoadTest();
        freePlayTest();
        fleeAndDefenseTest();
        carrierLossRecoveryTest();
        staleBlockedWorkshopTest();
        sleepBuildingTest();
        populationGrowthTest();
        idleSpreadTest();
        statsTest();
        showPause();
        uiOrigW_ = static_cast<int>(renderer_->width());
        uiOrigH_ = static_cast<int>(renderer_->height());
    } else if (f == 98) {
        // Pauza -> "Ustawienia" (przycisk na y=220 okna pauzy + pasek tytułu)
        pushMouseMotion(static_cast<float>(pauseWindow_->x() + 140), static_cast<float>(pauseWindow_->y() + 238));
    } else if (f == 100) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 102) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 105) {
        uiCheck("przycisk Ustawienia otwiera okno ustawień", subWindow_ == settingsWindow_ && settingsWindow_->isVisible());
        uiMusicBefore_ = settings_.musicOn;
        // checkbox "Muzyka"
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 20), static_cast<float>(settingsWindow_->y() + 45));
    } else if (f == 107) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 109) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 112) {
        uiCheck("checkbox wyłącza/włącza muzykę", settings_.musicOn != uiMusicBefore_ && musicEnabled_ == settings_.musicOn);
        // suwak głośności muzyki na ~20%
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 300), static_cast<float>(settingsWindow_->y() + 77));
    } else if (f == 114) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 116) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 119) {
        const bool ok = settings_.musicVolume >= 15 && settings_.musicVolume <= 25 &&
                        (!audio_ || std::abs(audio_->musicVolume() - settings_.musicVolume / 100.0f) < 0.001f);
        LOG_INFO("[uitest] głośność muzyki po kliknięciu suwaka: {}%", settings_.musicVolume);
        uiCheck("suwak zmienia głośność muzyki", ok);
        // combobox rozdzielczości - otwarcie
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 60), static_cast<float>(settingsWindow_->y() + 266));
    } else if (f == 121) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 123) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 126) {
        // wybór innej rozdzielczości niż obecna
        uiResIdx_ = -1;
        for (size_t i = 0; i < resolutions_.size(); ++i) {
            if (resolutions_[i][0] != uiOrigW_ && resolutions_[i][0] <= 1280) uiResIdx_ = static_cast<int>(i);
        }
        if (uiResIdx_ < 0) uiResIdx_ = 0;
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 60),
                        static_cast<float>(settingsWindow_->y() + 256 + 25 + uiResIdx_ * 25 + 12));
    } else if (f == 128) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 130) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 145) {
        // Sprawdzenie mgły nie zależy od wcześniejszych kliknięć otwierających ustawienia.
        if (subWindow_ != settingsWindow_) openSubWindow(settingsWindow_, pauseWindow_);
        uiFogOfWarBefore_ = world_->fogOfWar;
        world_->fogOfWar = true;
        uiCheck("mgła liniowa domyślnie włączona", settings_.linearFog && engine_.isFogEnabled());
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 22), static_cast<float>(settingsWindow_->y() + 462));
    } else if (f == 147) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 149) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 152) {
        uiCheck("checkbox wyłącza mgłę liniową", !settings_.linearFog && !engine_.isFogEnabled());
        uiCheck("przełącznik mgły liniowej nie wyłącza mgły wojny", world_->fogOfWar);
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 22), static_cast<float>(settingsWindow_->y() + 462));
    } else if (f == 154) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 156) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 159) {
        uiCheck("checkbox włącza mgłę liniową", settings_.linearFog && engine_.isFogEnabled());
        world_->fogOfWar = uiFogOfWarBefore_;
    } else if (f == 170) {
        const auto want = resolutions_[uiResIdx_];
        LOG_INFO("[uitest] rozdzielczość: wybrano {}x{}, okno {}x{}", want[0], want[1], renderer_->width(), renderer_->height());
        uiCheck("wybór rozdzielczości zmienia rozmiar okna",
                settings_.windowW == want[0] && static_cast<int>(renderer_->width()) == want[0] &&
                    static_cast<int>(renderer_->height()) == want[1]);
        pushKey(SDL_SCANCODE_ESCAPE, true);
    } else if (f == 172) {
        pushKey(SDL_SCANCODE_ESCAPE, false);
    } else if (f == 175) {
        uiCheck("ESC wraca z ustawień do pauzy", subWindow_ == nullptr && pauseWindow_->isVisible() && mode_ == Mode::Pause);
        // "Sterowanie" (wiersze okna pauzy przesunęły się po zmianie rozdzielczości - liczymy od okna)
        pushMouseMotion(static_cast<float>(pauseWindow_->x() + 140), static_cast<float>(pauseWindow_->y() + 288));
    } else if (f == 177) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 179) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 182) {
        uiCheck("przycisk Sterowanie otwiera listę sterowania", subWindow_ == controlsWindow_ && controlsWindow_->isVisible());
        pushKey(SDL_SCANCODE_ESCAPE, true);
    } else if (f == 184) {
        pushKey(SDL_SCANCODE_ESCAPE, false);
    } else if (f == 187) {
        uiCheck("ESC zamyka sterowanie", subWindow_ == nullptr && mode_ == Mode::Pause);
        engine_.setWindowSize(static_cast<uint32_t>(uiOrigW_), static_cast<uint32_t>(uiOrigH_));
        // Przycisk prędkości w pauzie
        uiSpeedBefore_ = gameSpeed_;
    } else if (f == 215) {
        // po zmianie rozmiaru okna pozycje okien GUI są już przeliczone
        pushMouseMotion(static_cast<float>(pauseWindow_->x() + 140), static_cast<float>(pauseWindow_->y() + 88));
    } else if (f == 220) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 222) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 225) {
        uiCheck("przycisk prędkości w pauzie zmienia prędkość", gameSpeed_ == uiSpeedBefore_ * 2);
        enterGame();
        gameSpeed_ = 1;
        pushKey(SDL_SCANCODE_RIGHTBRACKET, true);
    } else if (f == 227) {
        pushKey(SDL_SCANCODE_RIGHTBRACKET, false);
    } else if (f == 229) {
        pushKey(SDL_SCANCODE_RIGHTBRACKET, true);
    } else if (f == 231) {
        pushKey(SDL_SCANCODE_RIGHTBRACKET, false);
    } else if (f == 233) {
        uiCheck("klawisz ] przyspiesza czas (x1 -> x4)", gameSpeed_ == 4);
        uiTimeBefore_ = world_->gameTime;
        uiRealBefore_ = std::chrono::steady_clock::now();
    } else if (f == 236) {
        // Budowa drogi myszą: T, klik na zamku (flaga początkowa), klik na terenie (koniec drogi), PPM.
        clearSelection();
        cam_.setFocus(w.buildings[castle].pos);
        cam_.setDistance(130.0f);
    } else if (f == 246) {
        const int castleFlag = w.buildings[castle].flag;
        uiTarget_ = {};
        std::vector<Vec3> pts;
        for (int i = 0; i < 300 && uiTarget_.y == 0.0f; ++i) {
            const float a = i * 0.41f, r = 30.0f + (i % 8) * 6.0f;
            Vec3 p = add(w.flags[castleFlag].pos, {std::cos(a) * r, 0.0f, std::sin(a) * r});
            p.y = w.heightAt(p.x, p.z);
            float px, py;
            if (w.planRoad(kPlayer, castleFlag, p, pts) && project(p, px, py) && px > 350 && px < screenW_ - 350 && py > 120 &&
                py < screenH_ - 260 && w.pickBuilding(screenPointToRay(*camera_, px, py, screenW_, screenH_)) < 0 &&
                w.flagNear(kPlayer, p, 8.0f) < 0) {
                uiTarget_ = p;
                uiTarget_.y = std::max(0.01f, p.y);
            }
        }
        pushKey(SDL_SCANCODE_T, true);
    } else if (f == 248) {
        pushKey(SDL_SCANCODE_T, false);
    } else if (f == 250) {
        uiCheck("klawisz T włącza tryb drogi", roadMode_ && roadStart_ < 0);
        float sx, sy;
        project(add(w.buildings[castle].pos, {0.0f, 8.0f, 0.0f}), sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 252) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 254) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 256) {
        uiCheck("LPM na zamku wybiera jego flagę jako początek drogi", roadStart_ == w.buildings[castle].flag);
        float sx, sy;
        project(uiTarget_, sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 260) {
        LOG_INFO("[uitest] podgląd drogi: cel ({:.0f},{:.0f}) znaleziony={} punkty={} powód=\"{}\"", uiTarget_.x, uiTarget_.z,
                 uiTarget_.y != 0.0f, roadPreview_.size(), roadReason_);
        uiCheck("podgląd trasy drogi jest poprawny", uiTarget_.y != 0.0f && roadPreviewOk_ && roadPreview_.size() > 2);
        uiSitesBefore_ = 0;
        for (const auto& r : w.roads) uiSitesBefore_ += (r.alive && r.faction == kPlayer) ? 1 : 0;
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 262) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 265) {
        int roadsNow = 0;
        for (const auto& r : w.roads) roadsNow += (r.alive && r.faction == kPlayer) ? 1 : 0;
        uiCheck("LPM buduje drogę i prowadzi ją dalej od nowej flagi",
                roadsNow > uiSitesBefore_ && roadMode_ && roadStart_ >= 0 && roadStart_ != w.buildings[castle].flag);
        pushMouseButton(SDL_BUTTON_RIGHT, true);
    } else if (f == 267) {
        pushMouseButton(SDL_BUTTON_RIGHT, false);
    } else if (f == 270) {
        uiCheck("PPM kończy budowę drogi", !roadMode_);
    } else if (f == 293) {
        const float simDt = world_->gameTime - uiTimeBefore_;
        const float realDt = std::chrono::duration<float>(std::chrono::steady_clock::now() - uiRealBefore_).count();
        LOG_INFO("[uitest] przy x4: {:.1f} s gry w {:.1f} s rzeczywistych", simDt, realDt);
        uiCheck("czas gry płynie ~4x szybciej", simDt > realDt * 3.0f);
        pushKey(SDL_SCANCODE_LEFTBRACKET, true);
    } else if (f == 295) {
        pushKey(SDL_SCANCODE_LEFTBRACKET, false);
    } else if (f == 297) {
        uiCheck("klawisz [ zwalnia czas", gameSpeed_ == 2);
        // Pokaz AI kontra AI z menu głównego
        showMenu();
        pushMouseMotion(static_cast<float>(menuWindow_->x() + 110), static_cast<float>(menuWindow_->y() + 178));
    } else if (f == 300) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 302) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 306) {
        uiCheck("przycisk Pokaz uruchamia AI kontra AI",
                mode_ == Mode::Game && spectator_ && world_->aiControlsPlayer && !buildBarVisible() && gameSpeed_ == 4);
    } else if (f == 600) {
        int playerSites = 0;
        for (const auto& b : world_->buildings) playerSites += (b.alive && b.faction == kPlayer) ? 1 : 0;
        LOG_INFO("[uitest] pokaz: {:.0f} s gry, budynki AI gracza: {}", world_->gameTime, playerSites);
        uiCheck("w pokazie AI rozbudowuje stronę gracza", playerSites > 1);
        LOG_INFO("[uitest] koniec, błędów: {}", uiFailures_);
        uiTest_ = false;
        if (!std::getenv("SETTLERS_UITEST_KEEP")) pushQuitEvent();
    }
}

// SETTLERS_AUTOPLAY: co 30 s gry wypisuje stan obu stron, a po zadanym czasie (lub końcu partii) zamyka program.
void SettlersApp::updateAutoplay() {
    const World& w = *world_;
    // SETTLERS_SAVEAT=<s>: zapis stanu w tej chwili gry (osobny plik - nie nadpisuje zapisu gracza).
    if (const char* sa = std::getenv("SETTLERS_SAVEAT"); sa && !autoplaySaved_ && w.gameTime >= static_cast<float>(std::atof(sa))) {
        autoplaySaved_ = true;
        saveGame("save/settlers_autoplay_save.json");
    }
    if (slowAt_ > 0.0f && w.gameTime >= slowAt_ && gameSpeed_ != 1) {
        gameSpeed_ = 1;
        LOG_INFO("[autoplay] t={}s: zwolnienie do x1 (pomiar wydajności)", static_cast<int>(w.gameTime));
    }
    if (w.gameTime >= nextAutoplayLog_) {
        nextAutoplayLog_ += 30.0f;
        for (int f = 0; f < kFactionCount; ++f) {
            const FactionState& fs = w.factions[f];
            int built = 0, sites = 0, soldiers = 0, workers = 0;
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f) continue;
                (b.constructed ? built : sites)++;
            }
            for (const auto& u : w.units) {
                if (!u.alive || u.faction != f) continue;
                if (u.type != UnitType::Settler) ++soldiers;
                else if (u.building >= 0) ++workers;
            }
            LOG_INFO("[autoplay] t={}s {}: deski={} kamień={} żywność={} pop={}/{} bud={} plac={} wojsko={} pracuje={} zabici={} straty={} fale={}",
                     static_cast<int>(w.gameTime), factionName(f), fs.res[CarryType::Planks], fs.res[CarryType::Stone], fs.res.food(),
                     fs.population, fs.popCap, built, sites, soldiers, workers, fs.enemiesKilled, fs.unitsLost,
                     fs.waveNumber);
        }
        for (int f = 0; f < kFactionCount; ++f) {
            // Transport: drogi, tragarze, towary na flagach, dostawy, magazyny, przestoje warsztatów.
            int roadCount = 0, onFlags = 0, producers = 0, blocked = 0, unlinked = 0;
            for (const auto& r : w.roads) roadCount += (r.alive && r.faction == f) ? 1 : 0;
            for (const auto& fl : w.flags) {
                if (fl.alive && fl.faction == f) onFlags += static_cast<int>(fl.goods.size());
            }
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f || !b.constructed || !producesGoods(b.type)) continue;
                ++producers;
                if (!w.buildingLinked(b)) ++unlinked;
                else if (b.outputBlocked) ++blocked;
            }
            const TransportStats ts = w.transportStats(f);
            Resources unfunded;   // na jakie towary czekają dostawy bez pokrycia w magazynach
            for (const auto& o : w.orders) {
                if (o.alive && o.faction == f && !o.funded) unfunded[o.type] += o.amount;
            }
            if (unfunded.total() > 0) LOG_INFO("[autoplay] {}: dostawy czekają na: {}", factionName(f), stockSummary(unfunded, 6));
            int barracks = 0, queued = 0, garrisoned = 0, towers = 0;   // wojsko: koszary, kolejka, wieże i ich załogi
            for (const auto& b : w.buildings) {
                towers += (b.alive && b.faction == f && w.isCapturable(b)) ? 1 : 0;
                if (!b.alive || b.faction != f || b.type != BuildingType::Barracks) continue;
                barracks += b.constructed ? 1 : 0;
                queued += static_cast<int>(b.trainQueue.size());
            }
            for (const auto& u : w.units) garrisoned += (u.alive && u.faction == f && u.state == UnitState::Garrison) ? 1 : 0;
            {   // Budynki wg typu (ukończone; w nawiasie place budowy) - gdzie urywa się łańcuch produkcji.
                std::array<int, static_cast<size_t>(BuildingType::Count)> done{}, sites{};
                for (const auto& b : w.buildings) {
                    if (b.alive && b.faction == f) (b.constructed ? done : sites)[static_cast<size_t>(b.type)]++;
                }
                std::string list;
                for (size_t t = 0; t < done.size(); ++t) {
                    if (done[t] + sites[t] == 0) continue;
                    list += std::string(list.empty() ? "" : ", ") + buildingDef(static_cast<BuildingType>(t)).name + " " +
                            std::to_string(done[t]) + (sites[t] ? "(+" + std::to_string(sites[t]) + ")" : "");
                }
                std::string trees;   // drzewa w zasięgu każdego drwala (las się nie kończy = leśniczy działa)
                for (const auto& b : w.buildings) {
                    if (b.alive && b.faction == f && b.type == BuildingType::Woodcutter && b.constructed) {
                        trees += (trees.empty() ? "" : "/") + std::to_string(b.resourcesInRange);
                    }
                }
                LOG_INFO("[autoplay] budynki {}: {} | drzewa przy drwalach: {} | magazyny: {}", factionName(f), list,
                         trees.empty() ? "-" : trees, stockSummary(w.factions[f].res, 12));
            }
            // Place budowy: droga, dowiezione materiały, zlecenia i czy ich źródło jest osiągalne drogami.
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f || b.constructed) continue;
                int ord = 0, unreachable = 0;
                std::vector<float> dist;
                std::vector<int> prev;
                if (b.flag >= 0) w.networkDistancesPublic(b.flag, dist, prev);
                for (const auto& o : w.orders) {
                    if (!o.alive || &w.buildings[o.dest] != &b) continue;
                    ++ord;
                    const int src = o.source >= 0 ? w.buildings[o.source].flag : o.sourceFlag;
                    if (o.funded && !o.picked && src >= 0 && (dist.empty() || dist[src] >= 1e8f)) ++unreachable;
                }
                LOG_INFO("[autoplay] plac {} {}: droga {}, dowiezione {}/{}, zlecenia {} (źródło bez drogi: {}), postęp {:.0f}%",
                         factionName(f), buildingDef(b.type).name, w.flagConnected(b.flag) ? "tak" : "NIE", b.delivered.total(),
                         buildingDef(b.type).cost.total(), ord, unreachable, b.progress * 100.0f);
            }
            int freeSoldiers = 0;
            for (const auto& u : w.units) {
                freeSoldiers += (u.alive && u.faction == f && u.type != UnitType::Settler && u.state != UnitState::Garrison &&
                                 u.state != UnitState::GoGarrison) ? 1 : 0;
            }
            LOG_INFO("[autoplay] wojsko {}: broń={} koszary={} w kolejce={} wieże={} w załogach={} wolni żołnierze={} "
                     "ludność={}/{} fale={}", factionName(f), w.factions[f].res[CarryType::Weapons], barracks, queued, towers,
                     garrisoned, freeSoldiers, w.factions[f].population, w.factions[f].popCap, w.factions[f].waveNumber);
            LOG_INFO("[autoplay] transport {}: drogi={} tragarze={}/{} zajęci={} na flagach={} dostawy={} (bez towaru {}) "
                     "magazyn={}/{} warsztaty={} bez drogi={} wstrzymane={}",
                     factionName(f), roadCount, ts.carriers, ts.target, ts.busy, onFlags, ts.ordersWaiting, ts.ordersUnfunded,
                     w.storageUsedOf(f), w.storageCapacityOf(f), producers, unlinked, blocked);
        }
        {
            int units = 0;
            for (const auto& u : w.units) units += u.alive ? 1 : 0;
            LOG_INFO("[autoplay] wydajność gry: fps={:.0f} jednostek={} (przyspieszenie x{})", engine_.getCurrentFPS(), units, gameSpeed_);
            // Mgła wojny AI: ile mapy zna każda strona i czy odkryła już budynki przeciwnika.
            for (int f = 0; f < kFactionCount; ++f) {
                int known = 0;
                for (const auto& b : w.buildings) known += (b.alive && b.faction != f && w.exploredBy(f, b.pos)) ? 1 : 0;
                const int scout = w.factions[f].aiScout;
                LOG_INFO("[autoplay] zwiad {}: odkryte {:.0f}% mapy, znane budynki wroga {}, zwiadowca {}", factionName(f),
                         w.exploredFraction(f) * 100.0f, known,
                         scout >= 0 && w.units[scout].alive ? World::stateName(w.units[scout].state) : "brak");
            }
            // Sloty: rozmiar wektora / żywe obiekty - przy ponownym używaniu slotów wektor nie rośnie przez całą partię.
            auto alive = [](const auto& v) { int n = 0; for (const auto& x : v) n += x.alive ? 1 : 0; return n; };
            LOG_INFO("[autoplay] sloty (wektor/żywe): jednostki {}/{} budynki {}/{} flagi {}/{} drogi {}/{} zlecenia {}/{} "
                     "surowce {}/{}", w.units.size(), alive(w.units), w.buildings.size(), alive(w.buildings), w.flags.size(),
                     alive(w.flags), w.roads.size(), alive(w.roads), w.orders.size(), alive(w.orders), w.nodes.size(), alive(w.nodes));
        }
        if (audio_) LOG_INFO("[autoplay] audio: muzyka={} grająca={} szczyt={:.3f} głosy={}", audio_->currentMusic(),
                             audio_->isMusicPlaying(), audio_->peakLevel(), audio_->activeVoices());
    }
    if (w.winner >= 0 || w.gameTime >= autoplaySeconds_) {
        if (std::getenv("SETTLERS_FLAGDUMP")) {
            for (size_t i = 0; i < w.flags.size(); ++i) {
                const Flag& fl = w.flags[i];
                if (!fl.alive || fl.goods.empty()) continue;
                LOG_INFO("[flagi] {} f={} bud={} towary={} wolne={} conn={}", i, fl.faction,
                         fl.building >= 0 ? buildingDef(w.buildings[fl.building].type).name : "-", fl.goods.size(),
                         w.flagAvailableGoods(fl), fl.connected);
            }
        }
        // Wydajność warsztatów: najlepszy budynek danego typu (bez przestojów), towary na minutę od ukończenia.
        // Do strojenia czasów pracy tak, by zgadzały się proporcje AI (np. tartak przerabia kłody 4 drwali).
        {
            std::array<float, kBuildingTypeCount> best{};
            for (const auto& b : w.buildings) {
                const float minutes = (w.gameTime - b.constructedTime) / 60.0f;
                if (!b.alive || !b.constructed || !producesGoods(b.type) || minutes < 5.0f) continue;
                best[static_cast<size_t>(b.type)] =
                    std::max(best[static_cast<size_t>(b.type)], static_cast<float>(b.produced * productionDef(b.type).outputCount) / minutes);
            }
            std::string line;
            for (size_t t = 0; t < best.size(); ++t) {
                if (best[t] <= 0.0f) continue;
                line += std::format("{}{} {:.1f}", line.empty() ? "" : ", ", buildingDef(static_cast<BuildingType>(t)).name, best[t]);
            }
            LOG_INFO("[autoplay] wydajność (najlepszy budynek, towary/min): {}", line);
        }
        LOG_INFO("[autoplay] koniec: t={}s zwycięzca={}", static_cast<int>(w.gameTime),
                 w.winner >= 0 ? factionName(w.winner) : "brak");
        autoplaySeconds_ = 0.0f;
        pushQuitEvent();
    }
}

} // namespace settlers
