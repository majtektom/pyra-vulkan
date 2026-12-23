/**
 * app_tests.cpp - scenariusz testu SETTLERS_UITEST i narzędzia testów.
 *
 * SETTLERS_UITEST=1 - wstrzykuje zdarzenia klawiatury i myszy (tak jak prawdziwy gracz), sprawdza efekty
 *                     i w jednej klatce uruchamia testy symulacji; wynik w logu "[uitest]", na końcu
 *                     "koniec, błędów: N".
 * Testy symulacji są w osobnych plikach (każdy test to metoda SettlersApp):
 *   tests_economy.cpp  - budowa, drogi i tragarze, magazyny, produkcja, ludność, naprawy,
 *   tests_military.cpp - terytorium i łup, wieże, ucieczka osadników, obrona, AI, mgła wojny,
 *   tests_systems.cpp  - zapis/wczytanie, siatki przestrzenne, sloty i Ref, statystyki.
 * Tryb SETTLERS_AUTOPLAY (AI gra za obie strony) - app_autoplay.cpp.
 * Dostęp testów do wnętrza World: world_test_access.h.
 * Testy działają kolejno na jednym świecie - test, który zostawia ślady (budynki, flagi, odkrytą mapę),
 * powinien po sobie posprzątać albo przygotować warunki na starcie (np. TestAccess::forgetExplored).
 */
#include <filesystem>
#include <set>
#include <random>
#include <nlohmann/json.hpp>
#include "app/settlers_app.h"
#include "feature/gui/game_settings_window.h"
#include "test/world_test_access.h"
#include "core/env.h"

namespace settlers {

using TestAccess = WorldTestAccess;   // wejście testów do wnętrza World (world_test_access.h)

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
                const Vec3 p = w.snapToGrid(castlePos + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r});
                if (w.canPlace(type, p, kPlayer)) {
                    const int id = w.placeBuilding(type, p, kPlayer, true);
                    w.autoConnectFlag(w.buildings[id].flag);
                    if (r < 120.0f) {
                        sum = sum + p;
                        ++count;
                    }
                    placed = true;
                }
            }
        }
    }
    cam_.setFocus(count > 0 ? sum * (1.0f / static_cast<float>(count)) : castlePos);
    cam_.setDistance(160.0f);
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
        const Vec3 c = w.buildings[castle].pos + Vec3{0.0f, 8.0f, 0.0f};
        const bool vis = project(c, sx, sy);
        const Ray ray = screenPointToRay(*camera_, sx, sy, screenW_, screenH_);
        uiCheck("worldToScreen/screenPointToRay -> pickBuilding(zamek)", vis && w.pickBuilding(ray) == castle);
        Vec3 hit;
        float gx, gy;
        const Vec3 g = w.buildings[castle].pos + Vec3{40.0f, 0.0f, 40.0f};
        project({g.x, w.heightAt(g.x, g.z), g.z}, gx, gy);
        const bool ground = w.pickGround(screenPointToRay(*camera_, gx, gy, screenW_, screenH_), hit);
        uiCheck("Terrain::raycast trafia w punkt terenu", ground && std::abs(hit.x - g.x) < 3.0f && std::abs(hit.z - g.z) < 3.0f);

        // Szukamy miejsca na Dom i wchodzimy w tryb budowy klawiszem "1"
        uiTarget_ = {};
        for (int i = 0; i < 400 && uiTarget_.y == 0.0f; ++i) {
            const float a = i * 0.37f, r = 35.0f + (i % 10) * 6.0f;
            const Vec3 p = w.snapToGrid(w.buildings[castle].pos + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r});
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
            if (!project(u.pos + Vec3{0.0f, 3.0f, 0.0f}, sx, sy)) continue;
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
        uiMoveTarget_ = w.buildings[castle].pos + Vec3{0.0f, 0.0f, -45.0f};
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
        project(w.buildings[castle].pos + Vec3{0.0f, 8.0f, 0.0f}, sx, sy);
        pushMouseMotion(sx, sy);
    } else if (f == 65) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 67) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 70) {
        uiCheck("LPM na zamku zaznacza budynek", selectedBuilding_ == castle);
        // Kółko myszy z ułamkowymi wartościami (precyzyjna mysz / touchpad)
        float sx, sy;
        project(w.buildings[castle].pos + Vec3{60.0f, 0.0f, 60.0f}, sx, sy);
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
            const TextureFilter was = engine_.getRenderer()->getTextureFilter();
            engine_.getRenderer()->setTextureFilter(TextureFilter::Linear);
            engine_.getRenderer()->setTextureFilter(was);
            uiCheck("zmiana filtra tekstur w trakcie gry", engine_.getRenderer()->getTextureFilter() == was);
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
        for (size_t i = 0; i < settingsUi_->resolutions().size(); ++i) {
            if (settingsUi_->resolutions()[i][0] != uiOrigW_ && settingsUi_->resolutions()[i][0] <= 1280) uiResIdx_ = static_cast<int>(i);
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
        uiCheck("mgła liniowa domyślnie włączona", settings_.linearFog && engine_.getRenderer()->isFogEnabled());
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 22), static_cast<float>(settingsWindow_->y() + 462));
    } else if (f == 147) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 149) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 152) {
        uiCheck("checkbox wyłącza mgłę liniową", !settings_.linearFog && !engine_.getRenderer()->isFogEnabled());
        uiCheck("przełącznik mgły liniowej nie wyłącza mgły wojny", world_->fogOfWar);
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 22), static_cast<float>(settingsWindow_->y() + 462));
    } else if (f == 154) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 156) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 159) {
        uiCheck("checkbox włącza mgłę liniową", settings_.linearFog && engine_.getRenderer()->isFogEnabled());
        world_->fogOfWar = uiFogOfWarBefore_;
        // Cząsteczki: domyślnie włączone; pole "Cząsteczki" (obok mgły) wyłącza cały system efektów.
        uiCheck("cząsteczki domyślnie włączone (10 emiterów efektów pracy)",
                settings_.particles && particles_ && particles_->enabled() && particles_->emitterCount() == 10);
        if (auto* e = particles_ ? particles_->findEmitter("smoke") : nullptr) e->burst(20, cam_.focus());
        pushMouseMotion(static_cast<float>(settingsWindow_->x() + 272), static_cast<float>(settingsWindow_->y() + 462));
    } else if (f == 161) {
        pushMouseButton(SDL_BUTTON_LEFT, true);
    } else if (f == 163) {
        pushMouseButton(SDL_BUTTON_LEFT, false);
    } else if (f == 166) {
        auto* smoke = particles_ ? particles_->findEmitter("smoke") : nullptr;
        uiCheck("checkbox 'Cząsteczki' wyłącza efekty i czyści cząsteczki",
                !settings_.particles && particles_ && !particles_->enabled() && smoke && smoke->aliveCount() == 0);
        settings_.particles = true;   // przywrócenie (kolejne kroki testu i zrzuty z efektami)
        if (settingsUi_->onParticlesChanged) settingsUi_->onParticlesChanged(true);
        settingsUi_->sync();
    } else if (f == 170) {
        const auto want = settingsUi_->resolutions()[uiResIdx_];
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
        engine_.getPlatform()->setWindowSize(static_cast<uint32_t>(uiOrigW_), static_cast<uint32_t>(uiOrigH_));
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
            Vec3 p = w.flags[castleFlag].pos + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r};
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
        project(w.buildings[castle].pos + Vec3{0.0f, 8.0f, 0.0f}, sx, sy);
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
        if (!env::flag("SETTLERS_UITEST_KEEP").value_or(false)) pushQuitEvent();
    }
}

} // namespace settlers
