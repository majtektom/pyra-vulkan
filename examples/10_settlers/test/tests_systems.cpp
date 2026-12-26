/**
 * tests_systems.cpp - Testy mechanizmów: zapis i wczytanie, siatki przestrzenne, ponowne użycie slotów, odwołania Ref, swobodna gra, statystyki.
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
                world_->buildings[repairHouse].hp == 119.0f && world_->needsRepair(world_->buildings[repairHouse]));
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
        if (w.territoryOwnerAt(p) != TestAccess::territoryOwnerExact(w, p)) ++ownerMismatch;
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
        if (TestAccess::findEnemyUnitNear(w, f, p, radius) != best) ++enemyMismatch;
        if (TestAccess::findEnemyUnitNear(w, f, p, radius, true) != protectedBest) ++protectedMismatch;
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
                const Vec3 p = w.snapToGrid(c + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r});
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
            const Vec3 p = w.snapToGrid(home + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r});
            if (w.canPlace(BuildingType::House, p, kPlayer)) house = w.placeBuilding(BuildingType::House, p, kPlayer, false);
        }
    }
    LOG_INFO("[uitest] wolna gra: okno zwycięstwa {}, tryb gry {}, czas +{:.1f} s, plac Domu {}", overShown ? "tak" : "nie",
             mode_ == Mode::Game ? "Game" : "inny", w.gameTime - t0, house >= 0 ? "jest" : "brak");
    uiCheck("po zwycięstwie 'Graj dalej' wraca do gry i symulacja biegnie",
            overShown && freePlay_ && mode_ == Mode::Game && gameStarted_ && w.gameTime > t0 + 1.5f && house >= 0);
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
    engine_.getRenderer()->setShadowQuality(ShadowQuality::Low);
    const bool lowApplied = engine_.getRenderer()->shadowQuality() == ShadowQuality::Low;
    engine_.getRenderer()->setShadowQuality(previousQuality);
    uiCheck("silnik przyjmuje preset jakości cieni", lowApplied);

    // Jakość grafiki w trakcie gry: niższy poziom zmniejsza obraz sceny (nowe obrazy GPU), a obraz ekranu i GUI zostaje.
    Renderer* renderer = engine_.getRenderer();
    const GraphicsQuality qualityBefore = renderer->graphicsQuality();
    const VkExtent2D screen = renderer->extent();
    renderer->setGraphicsQuality(GraphicsQuality::High);
    const bool fullScene = renderer->sceneExtent().width == screen.width && renderer->sceneExtent().height == screen.height;
    renderer->setGraphicsQuality(GraphicsQuality::Low);
    const bool smallScene = renderer->sceneExtent().width < screen.width && renderer->extent().width == screen.width;
    renderer->setGraphicsQuality(qualityBefore);
    renderer->setShadowQuality(previousQuality);   // poziom ustawia też cienie
    uiCheck("jakość grafiki zmienia rozmiar sceny, nie ekranu", fullScene && smallScene);
    mode_ = wasMode;
}

} // namespace settlers
