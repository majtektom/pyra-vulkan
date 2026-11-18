/**
 * tests_military.cpp - Testy wojska i AI: terytorium i łup, szturm wieży, ucieczka osadników, obrona, planista AI, mgła wojny.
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
    // Zapasy przy domu: 3 chleby na jego fladze i 2 ryby w środku - zdobywca przejmuje je w całości,
    // a z gruzu - połowę kosztu budowy.
    const Vec3 houseDoor = w.buildings[house].door();
    const int houseFlag = w.buildings[house].flag;
    if (houseFlag >= 0) w.flags[houseFlag].goods.assign(3, CarryType::Bread);
    // Krótka droga wroga od domu w bok (wzdłuż granicy) - po przejęciu ma należeć do gracza.
    // Mapa jest losowa (drzewa, skały, woda) - próbujemy kilku kierunków.
    const Vec3 side{-dir.z, 0.0f, dir.x};
    Vec3 roadEnd = houseDoor;
    std::string roadReason;
    int enemyRoadFlag = -1;
    for (const Vec3& d : {side, multiply(side, -1.0f), dir, normalize(add(side, dir)), normalize(subtract(dir, side))}) {
        if (houseFlag < 0 || enemyRoadFlag >= 0) break;
        roadEnd = w.snapToGrid(add(houseDoor, multiply(d, 14.0f)));
        enemyRoadFlag = w.buildRoad(kEnemy, houseFlag, roadEnd, &roadReason);
    }
    if (enemyRoadFlag < 0) LOG_INFO("[uitest] droga wroga od domu niemożliwa na tej mapie: {}", roadReason);
    w.buildings[house].delivered[CarryType::Fish] = 2;
    int expectedLoot = 5;
    for (int t = 1; t <= kGoodTypeCount; ++t) expectedLoot += buildingDef(BuildingType::House).cost.v[t] / 2;
    auto playerLootNearHouse = [&] {
        int n = 0;
        for (const auto& fl : w.flags) {
            if (fl.alive && fl.faction == kPlayer && fl.building < 0 && distanceXZ(fl.pos, houseDoor) < 40.0f) {
                n += static_cast<int>(fl.goods.size());
            }
        }
        return n;
    };

    const int tower = w.placeBuilding(BuildingType::Tower, towerPos, kPlayer, true);
    w.update(0.1f);
    LOG_INFO("[uitest] przejęcie terenu: właściciel pola wieży przed {} / po {}, dom wroga {}", ownerBefore,
             w.territoryOwnerAt(towerPos), w.buildings[house].alive ? "stoi" : "spłonął");
    uiCheck("wieża przejmuje pas terenu wroga", w.territoryOwnerAt(housePos) == kPlayer);
    uiCheck("wrogi dom na przejętym terenie płonie", !w.buildings[house].alive);
    const int loot = playerLootNearHouse();
    LOG_INFO("[uitest] łup z wrogiego domu: {} towarów (oczekiwano {})", loot, expectedLoot);
    uiCheck("łup z domu (połowa kosztu + zapasy) leży na flagach gracza", loot == expectedLoot);
    // Drogi wroga w całości na przejętym terenie przechodzą na gracza (razem z flagą przed domem).
    if (enemyRoadFlag >= 0 && w.territoryOwnerAt(roadEnd) == kPlayer) {
        const Flag& hf = w.flags[houseFlag];
        bool roadTaken = hf.alive && hf.faction == kPlayer && !hf.roads.empty();
        for (int r : hf.roads) roadTaken = roadTaken && w.roads[r].alive && w.roads[r].faction == kPlayer;
        LOG_INFO("[uitest] przejęta droga wroga: flaga {} dróg {}", hf.alive ? (hf.faction == kPlayer ? "gracza" : "wroga") : "zniknęła",
                 hf.roads.size());
        uiCheck("droga wroga na przejętym terenie należy do gracza", roadTaken);
    }
    uiCheck("zamek wroga zostaje na jego terenie", w.territoryOwnerAt(enemyCastle) == kEnemy);
    // Granica w środku nakładania się zasięgów: punkt w połowie drogi wieża-zamek należy do kogoś (brak ziemi niczyjej).
    uiCheck("brak ziemi niczyjej między wieżą a zamkiem wroga",
            w.territoryOwnerAt(multiply(add(towerPos, enemyCastle), 0.5f)) >= 0);

    w.demolish(tower);
    w.update(0.1f);
    uiCheck("po zburzeniu wieży teren wraca do wroga", w.territoryOwnerAt(housePos) == kEnemy);
    // Łup i drogi wracają teraz do wroga - sprzątamy je, żeby nie zmieniały warunków kolejnych testów.
    for (size_t i = 0; i < w.flags.size(); ++i) {
        if (w.flags[i].alive && w.flags[i].building < 0 && distanceXZ(w.flags[i].pos, houseDoor) < 50.0f) {
            w.removeFlag(static_cast<int>(i));
        }
    }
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
            const auto list = TestAccess::aiKnownEnemyBuildings(w, kEnemy);
            return std::find(list.begin(), list.end(), target) != list.end();
        };
        const bool hiddenBefore = !TestAccess::aiKnows(w, kEnemy, w.buildings[target].pos) && !known();
        const int scout = w.debugSpawnUnit(UnitType::Archer, kEnemy, w.buildings[target].door());
        for (int i = 0; i < 4; ++i) w.update(0.2f);   // mgła odświeża się co 0,15 s
        const bool knownAfter = TestAccess::aiKnows(w, kEnemy, w.buildings[target].pos) && known();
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
    const bool fa = TestAccess::findPlacementNear(w, BuildingType::House, kPlayer, home, 20.0f, 160.0f, a);
    const bool fb = TestAccess::findPlacementNear(w, BuildingType::House, kPlayer, home, 20.0f, 160.0f, b);
    LOG_INFO("[uitest] szukanie miejsca: {} ({:.1f}, {:.1f}) / {} ({:.1f}, {:.1f})", fa, a.x, a.z, fb, b.x, b.z);
    uiCheck("szukanie miejsca na budynek daje ten sam wynik (bez losowania)", fa && fb && distanceXZ(a, b) < 0.01f);
}

// Mgła wojny i zwiad: zamek wroga na początku nieodkryty (jego jednostek nie widać, nie można ich zaznaczyć);
// miecznik gracza podchodzi - zamek odkryty i widoczny; miecznik ginie - zamek zostaje odkryty, ale nie jest widoczny.
void SettlersApp::fogOfWarTest() {
    World& w = *world_;
    w.fogOfWar = true;
    // Wcześniejsze testy stawiają jednostki i wieże gracza przy zamku wroga - zaczynamy od czystej mgły.
    TestAccess::forgetExplored(w, kPlayer);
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
            // Wrogów test stawia 5, 50 i 60 j. dalej w osi X; zajęte pole przesunęłoby jednostkę na
            // najbliższe wolne (spawnUnit), a test sprawdza właśnie granicę zasięgu 55 - wszystkie muszą być wolne.
            auto free = [&](float dx) { return w.nav().isWalkableWorld(p.x + dx, p.z); };
            if (free(0.0f) && free(5.0f) && free(50.0f) && free(60.0f) && w.nav().sameRegion(ref, p)) {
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
                if (needRock && TestAccess::countNodesInRange(w, NodeKind::Rock, p, buildingDef(t).workRadius) > 0) continue;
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
    const BuildingType choice = TestAccess::aiPlanFor(w, f, CarryType::Planks);
    LOG_INFO("[uitest] planista AI: 4 drwali + 1 tartak, brak desek -> {}", choice == BuildingType::Count ? "nic" : buildingDef(choice).name);
    uiCheck("przy 4 drwalach i 1 tartaku AI dokłada tartak, a nie drwala", choice == BuildingType::Sawmill);

    // Po nieudanej fali kolejna armia rośnie stopniowo (+3), ale najwyżej do połowy ludności frakcji.
    FactionState& ef = w.factions[kEnemy];
    const int wasPenalty = ef.wavePenalty, wasPopulation = ef.population, wasWave = ef.waveNumber;
    ef.waveNumber = 0;
    ef.population = 200;   // duża osada - limit z ludności (100) daleko
    ef.wavePenalty = 0;
    const int baseWave = TestAccess::aiRequiredWaveArmy(w, kEnemy);
    ef.wavePenalty = 3;
    const int nextWave = TestAccess::aiRequiredWaveArmy(w, kEnemy);
    ef.wavePenalty = 1000;
    const int bigTownWave = TestAccess::aiRequiredWaveArmy(w, kEnemy);
    ef.population = 40;    // mała osada - limit 20 (albo baza poziomu, jeśli większa)
    const int smallTownWave = TestAccess::aiRequiredWaveArmy(w, kEnemy);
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
    TestAccess::aiDefend(w, f);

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

} // namespace settlers
