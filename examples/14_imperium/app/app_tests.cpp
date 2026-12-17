// IMP_UITEST=1: scenariusz testu interfejsu. Zdarzenia SDL (mysz, klawisze) trafiają do silnika jak prawdziwe
// wejście; kroki co kilka klatek sprawdzają efekt w świecie. Kończy się linią "koniec, błędów: N"
// (IMP_UITEST_KEEP=1 - okno zostaje otwarte).
#include "app/app_internal.h"
#include "core/env.h"

namespace imperium {

namespace {

// Ruch myszy do punktu ekranu.
void pushMouseMotion(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

// Naciśnięcie / puszczenie przycisku myszy (SDL_BUTTON_LEFT...).
void pushMouseButton(Uint8 button, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = button;
    SDL_PushEvent(&ev);
}

// Naciśnięcie / puszczenie klawisza.
void pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    SDL_PushEvent(&ev);
}

} // namespace

// Wynik sprawdzenia w logu i licznik błędów.
void ImperiumApp::uiCheck(const std::string& what, bool ok) {
    LOG_INFO("[uitest] {}: {}", what, ok ? "OK" : "BŁĄD");
    if (!ok) ++uiErrors_;
}

// Start testu: gra od razu, stała mapa (IMP_SEED albo 7), kamera nad Ratuszem.
void ImperiumApp::startUiTest() {
    uiTest_ = true;
    uiStep_ = 0;
    uiTimer_ = 0.0f;
    if (!env::isSet("IMP_SEED")) newGame(7);
    gameStarted_ = true;
    setMode(Mode::Game);
    speed_ = 1;
    cam_.setDistance(120.0f);
}

// Kolejne kroki co ok. 0,25 s (zdarzenia potrzebują klatki, żeby dotrzeć do silnika).
void ImperiumApp::updateUiTest(float dt) {
    uiTimer_ += dt;
    if (uiTimer_ < 0.25f) return;
    uiTimer_ = 0.0f;
    const float sw = static_cast<float>(renderer_->width()), sh = static_cast<float>(renderer_->height());
    // Miejsce na budynek przy Ratuszu, które da się kliknąć: rzut środka na ekran.
    auto screenOfPlacement = [&](BuildingType t, float& sx, float& sy) {
        const Building& hall = world_.buildings[world_.factions[kPlayer].townHall];
        const Cell c0 = world_.cellAt(hall.pos.x, hall.pos.z);
        for (int r = 4; r < 20; ++r) {
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    const Cell c{c0.x + dx, c0.z + dz};
                    if (world_.canPlace(t, c, kPlayer) != PlaceResult::Ok) continue;
                    const int s = buildingDef(t).size;
                    const Vec3 center = (world_.cellCenter(c) + world_.cellCenter({c.x + s - 1, c.z + s - 1})) * 0.5f;
                    cam_.setFocus(center);   // od razu (moveTo przesuwa płynnie - punkt ekranu byłby nieaktualny)
                    cam_.update(0.0f, *camera_);
                    if (worldToScreen(*camera_, center, sw, sh, sx, sy)) return true;
                }
            }
        }
        return false;
    };
    static int buildingsBefore = 0, roadsBefore = 0;
    static float sx = 0.0f, sy = 0.0f;
    auto playerRoads = [&]() {
        int n = 0;
        for (const Road& r : world_.roads) n += r.alive && r.faction == kPlayer ? 1 : 0;
        return n;
    };
    auto playerBuildings = [&]() {
        int n = 0;
        for (const Building& b : world_.buildings) n += b.alive && b.faction == kPlayer ? 1 : 0;
        return n;
    };
    // Klawisz: naciśnięcie w jednym kroku, puszczenie w następnym (gra widzi przejście w osobnej klatce).
    if (uiStep_ == 6 && uiSubDone_ == false) {   // po kroku 5 - podścieżka drogi (kroki 100-103)
        uiSubDone_ = true;
        uiStep_ = 100;
    }
    switch (uiStep_++) {
    case 0:
        uiCheck("gra uruchomiona, Ratusz gracza istnieje", world_.factions[kPlayer].townHall >= 0);
        uiCheck("pasek budowy widoczny", buildBar_.visible() && buildBar_.width() > 100.0f);
        pushKey(SDL_SCANCODE_1, true);   // 1 = Chata Osadnika
        break;
    case 1: pushKey(SDL_SCANCODE_1, false); break;
    case 2:
        uiCheck("klawisz 1 włącza stawianie Chaty", placing_ && placeType_ == BuildingType::Hut);
        buildingsBefore = playerBuildings();
        uiCheck("jest miejsce na Chatę", screenOfPlacement(BuildingType::Hut, sx, sy));
        pushMouseMotion(sx, sy);
        break;
    case 3: pushMouseButton(SDL_BUTTON_LEFT, true); break;
    case 4: pushMouseButton(SDL_BUTTON_LEFT, false); break;
    case 5: {
        uiCheck("klik stawia plac budowy", playerBuildings() > buildingsBefore);
        uiBuilding_ = -1;
        for (size_t i = 0; i < world_.buildings.size(); ++i) {
            const Building& b = world_.buildings[i];
            if (b.alive && b.faction == kPlayer && b.type == BuildingType::Hut) uiBuilding_ = static_cast<int>(i);
        }
        uiCheck("droga nie powstaje sama", uiBuilding_ >= 0 && world_.flags[world_.buildings[uiBuilding_].flag].roads.empty());
        uiCheck("po postawieniu tryb drogi od flagi budynku", roadMode_ && uiBuilding_ >= 0 && roadStart_ == world_.buildings[uiBuilding_].flag);
        // Koniec drogi: flaga Ratusza (klik w nią na ekranie).
        const Flag& hallFlag = world_.flags[world_.buildings[world_.factions[kPlayer].townHall].flag];
        cam_.setFocus(hallFlag.pos);
        cam_.update(0.0f, *camera_);
        worldToScreen(*camera_, hallFlag.pos, sw, sh, sx, sy);
        pushMouseMotion(sx, sy);
        break;
    }
    case 100: pushMouseButton(SDL_BUTTON_LEFT, true); break;
    case 101: pushMouseButton(SDL_BUTTON_LEFT, false); break;
    case 102:
        uiCheck("klik w flagę Ratusza łączy Chatę drogą", !world_.flags[world_.buildings[uiBuilding_].flag].roads.empty());
        pushMouseButton(SDL_BUTTON_RIGHT, true);
        break;
    case 103:
        pushMouseButton(SDL_BUTTON_RIGHT, false);
        uiStep_ = 6;   // wracamy do głównej ścieżki scenariusza
        pushKey(SDL_SCANCODE_R, true);
        break;
    case 6: pushKey(SDL_SCANCODE_R, false); break;
    case 7:
        uiCheck("R otwiera okno technologii", showTech_);
        pushKey(SDL_SCANCODE_R, true);
        break;
    case 8: pushKey(SDL_SCANCODE_R, false); break;
    case 9:
        uiCheck("R zamyka okno technologii", !showTech_);
        world_.setResearch(kPlayer, Tech::Woodworking);
        uiCheck("wybór badania", world_.factions[kPlayer].activeTech == ti(Tech::Woodworking));
        selectedBuilding_ = uiBuilding_;
        roadsBefore = playerRoads();
        pushKey(SDL_SCANCODE_T, true);
        break;
    case 10: pushKey(SDL_SCANCODE_T, false); break;
    case 11: {
        uiCheck("T włącza drogę od zaznaczonego budynku", roadMode_ && roadStart_ >= 0);
        // Koniec drogi: komórka 4-9 komórek od flagi, do której da się poprowadzić drogę.
        bool found = false;
        if (roadStart_ >= 0) {
            const Cell f = world_.flags[roadStart_].cell;
            cam_.setFocus(world_.flags[roadStart_].pos);
            cam_.update(0.0f, *camera_);
            for (int r = 4; r < 10 && !found; ++r) {
                for (int dx = -r; dx <= r && !found; ++dx) {
                    for (int dz : {-r, r}) {
                        std::vector<Cell> path;
                        const Cell c{f.x + dx, f.z + dz};
                        if (!found && world_.previewRoad(roadStart_, c, kPlayer, path) &&
                            worldToScreen(*camera_, world_.cellCenter(c), sw, sh, sx, sy)) found = true;
                    }
                }
            }
        }
        uiCheck("jest miejsce na drogę", found);
        pushMouseMotion(sx, sy);
        break;
    }
    case 12: pushMouseButton(SDL_BUTTON_LEFT, true); break;
    case 13: pushMouseButton(SDL_BUTTON_LEFT, false); break;
    case 14:
        uiCheck("klik buduje drogę", playerRoads() > roadsBefore);
        pushMouseButton(SDL_BUTTON_RIGHT, true);
        break;
    case 15: pushMouseButton(SDL_BUTTON_RIGHT, false); break;
    case 16:
        uiCheck("PPM kończy tryb drogi", !roadMode_);
        speed_ = 8;   // budowa przyspieszona
        uiWaitStart_ = world_.gameTime;
        break;
    case 17:
        // Czekamy na koniec budowy (najwyżej ok. 120 s gry), potem dalej.
        if (!(uiBuilding_ >= 0 && world_.buildings[uiBuilding_].constructed) && world_.gameTime < uiWaitStart_ + 120.0f) uiStep_ = 17;
        else uiStep_ = 29;
        break;
    case 29:
        uiCheck("Chata zbudowana z dowiezionych materiałów", uiBuilding_ >= 0 && world_.buildings[uiBuilding_].constructed);
        speed_ = 1;
        pushKey(SDL_SCANCODE_F5, true);
        break;
    case 30: pushKey(SDL_SCANCODE_F5, false); break;
    case 31:
        buildingsBefore = playerBuildings();
        pushKey(SDL_SCANCODE_F8, true);
        break;
    case 32: pushKey(SDL_SCANCODE_F8, false); break;
    case 33:
        uiCheck("F5 / F8 - zapis i wczytanie zachowują budynki", playerBuildings() == buildingsBefore);
        selectedBuilding_ = -1;
        pushKey(SDL_SCANCODE_ESCAPE, true);
        break;
    case 34: pushKey(SDL_SCANCODE_ESCAPE, false); break;
    case 35:
        uiCheck("ESC - pauza", mode_ == Mode::Pause);
        pushKey(SDL_SCANCODE_ESCAPE, true);
        break;
    case 36: pushKey(SDL_SCANCODE_ESCAPE, false); break;
    case 37: uiCheck("ESC - powrót do gry", mode_ == Mode::Game); break;
    default:
        LOG_INFO("[uitest] koniec, błędów: {}", uiErrors_);
        uiTest_ = false;
        if (!env::flag("IMP_UITEST_KEEP").value_or(false)) engine_.requestQuit();
        break;
    }
}

} // namespace imperium
