// Wejście: kamera (WASD, Q/E, kółko, krawędź ekranu), stawianie budynków z podglądem, drogi (T), flagi (F),
// poletka farmy (P), zaznaczanie budynku, rozbiórka (Delete), okna (R technologie, I gospodarka, F1 pomoc),
// pauza (P / ESC), prędkość ([ ]), zapis F5 / wczytanie F8.
#include "app/app_internal.h"

namespace imperium {

// Punkt terenu pod kursorem (promień z kamery, przecięcie z terenem albo z poziomem morza).
bool ImperiumApp::groundUnderMouse(Vec3& out) const {
    const auto& in = engine_.input();
    const float w = static_cast<float>(renderer_->width()), h = static_cast<float>(renderer_->height());
    const Ray ray = screenPointToRay(*camera_, static_cast<float>(in.mouseX), static_cast<float>(in.mouseY), w, h);
    if (terrain_ && terrain_->raycast(ray, 3000.0f, out)) return true;
    return rayPlaneY(ray, kWaterLevel, out);
}

// Komórka lewego dolnego rogu budynku tak, żeby jego środek był pod kursorem.
Cell ImperiumApp::placementCell(Vec3 ground, BuildingType t) const {
    const Cell c = world_.cellAt(ground.x, ground.z);
    const int s = buildingDef(t).size;
    return {c.x - s / 2, c.z - s / 2};
}

// Tryb stawiania budynku: podgląd (ściany budynku, zielony/czerwony) idzie za kursorem.
void ImperiumApp::beginPlacement(BuildingType t) {
    cancelModes();
    placing_ = true;
    placeType_ = t;
    if (!ghost_) {
        ghost_ = scene_->createEntity("imp_ghost_" + std::to_string(++entityGeneration_));
        auto* mc = ghost_->addComponent<MeshComponent>(buildingMesh(t, kPlayer, 0));
        mc->materialHandle = mats_.ghostOk;
        mc->castShadows = false;
    }
    auto* mc = ghost_->getComponent<MeshComponent>();
    mc->meshName = buildingMesh(t, kPlayer, 0);
    mc->materialInstance.reset();
    ghost_->setActive(true);
}

// Koniec wszystkich trybów (stawianie, droga, poletka).
void ImperiumApp::cancelModes() {
    placing_ = false;
    roadMode_ = false;
    roadStart_ = -1;
    roadPreviewCells_.clear();
    plotMode_ = false;
    flagMode_ = false;
    hint_.clear();
    if (ghost_) ghost_->setActive(false);
}

// Podgląd budynku pod kursorem: zielony = można, czerwony = nie (powód w podpowiedzi).
void ImperiumApp::updateGhost() {
    if (!placing_ || !ghost_) return;
    Vec3 g;
    if (!groundUnderMouse(g)) return;
    const Cell c = placementCell(g, placeType_);
    const PlaceResult r = world_.canPlace(placeType_, c, kPlayer);
    const int s = buildingDef(placeType_).size;
    Vec3 pos = (world_.cellCenter(c) + world_.cellCenter({c.x + s - 1, c.z + s - 1})) * 0.5f;
    pos.y = world_.heightAt(pos.x, pos.z);
    ghost_->transform().position = pos;
    auto* mc = ghost_->getComponent<MeshComponent>();
    const MaterialHandle want = r == PlaceResult::Ok ? mats_.ghostOk : mats_.ghostBad;
    if (mc->materialHandle != want) {
        mc->materialHandle = want;
        mc->materialInstance.reset();
    }
    hint_ = std::string(placeResultText(r));
}

// Kliknięcie w świat zależnie od trybu: postawienie budynku, kolejny odcinek drogi, poletko albo zaznaczenie.
void ImperiumApp::clickWorld(Vec3 ground) {
    const Cell cell = world_.cellAt(ground.x, ground.z);
    if (placing_) {
        const Cell c = placementCell(ground, placeType_);
        const int id = world_.placeBuilding(placeType_, c, kPlayer);
        if (id < 0) {
            pushMessage(std::string(placeResultText(world_.canPlace(placeType_, c, kPlayer))), MsgKind::Warning);
            return;
        }
        // Shift = stawiamy dalej ten sam typ. Inaczej od razu tryb drogi od flagi nowego budynku - gracz sam
        // prowadzi drogę do sieci (flaga stojąca na istniejącej drodze jest już połączona).
        if (SDL_GetModState() & SDL_KMOD_SHIFT) return;
        cancelModes();
        if (world_.flags[world_.buildings[id].flag].roads.empty()) {
            roadMode_ = true;
            roadStart_ = world_.buildings[id].flag;
            selectedBuilding_ = id;
        }
        return;
    }
    if (roadMode_) {
        if (roadStart_ < 0) {
            int f = world_.flagAt(cell);
            if (f < 0) f = world_.nearestFlag(kPlayer, ground, 6.0f);
            if (f < 0) f = world_.placeFlag(cell, kPlayer);
            if (f < 0) {
                pushMessage("Tu nie można zacząć drogi", MsgKind::Warning);
                return;
            }
            roadStart_ = f;
            return;
        }
        // Koniec przyciągany do flagi w promieniu 4 m (trafienie obok flagi nie tworzy osobnej, niepołączonej drogi).
        Cell end = cell;
        const int snap = world_.nearestFlag(kPlayer, ground, 4.0f);
        if (snap >= 0 && snap != roadStart_) end = world_.flags[snap].cell;
        const int road = world_.buildRoad(roadStart_, end, kPlayer);
        if (road < 0) {
            pushMessage("Nie da się poprowadzić drogi (woda, wysokie góry, zajęte, poza terytorium)", MsgKind::Warning);
            return;
        }
        // Następny odcinek zaczyna się na końcu poprzedniego (łańcuch dróg jednym ciągiem kliknięć).
        roadStart_ = world_.roads[road].flagB;
        return;
    }
    if (flagMode_) {
        if (world_.placeFlag(cell, kPlayer) < 0) pushMessage("Tu nie można postawić flagi", MsgKind::Warning);
        return;
    }
    if (plotMode_ && selectedBuilding_ >= 0) {
        const Cell c{cell.x - kPlotSize / 2, cell.z - kPlotSize / 2};
        if (world_.placeFieldPlot(selectedBuilding_, c) < 0) pushMessage("Tu nie można założyć poletka", MsgKind::Warning);
        return;
    }
    selectedBuilding_ = world_.buildingAt(cell);
    selectedFlag_ = world_.flagAt(cell);
    if (selectedBuilding_ >= 0 && world_.buildings[selectedBuilding_].faction != kPlayer) selectedBuilding_ = -1;
}

// Wejście w klatce: okna GUI mają pierwszeństwo, pasek budowy, potem świat.
void ImperiumApp::handleInput(float dt, Engine& e) {
    const auto& in = e.input();
    if (e.actionPressed(kActEsc)) {
        if (placing_ || roadMode_ || plotMode_ || flagMode_) cancelModes();
        else if (showTech_ || showEconomy_ || showHelp_ || showStats_) showTech_ = showEconomy_ = showHelp_ = showStats_ = false;
        else if (selectedBuilding_ >= 0) selectedBuilding_ = -1;
        else if (mode_ == Mode::Game) setMode(Mode::Pause);
        else if (mode_ == Mode::Pause) setMode(Mode::Game);
        return;
    }
    if (mode_ != Mode::Game) return;

    // Kamera
    const float panSpeed = cam_.distance() * 1.2f * dt;
    const float panX = e.actionValue(kActPanRight) - e.actionValue(kActPanLeft);
    const float panY = e.actionValue(kActPanUp) - e.actionValue(kActPanDown);
    if (panX != 0.0f || panY != 0.0f) cam_.pan(panX * panSpeed, panY * panSpeed);
    const float zoom = e.actionValue(kActZoomIn) - e.actionValue(kActZoomOut);
    if (zoom != 0.0f) cam_.zoom(4.0f * zoom * dt);
    if (e.actionDown(kActRotL)) cam_.rotate(-70.0f * dt);
    if (e.actionDown(kActRotR)) cam_.rotate(70.0f * dt);
    if (in.mouseWheelF != 0.0f && !buildBar_.contains(static_cast<float>(in.mouseX), static_cast<float>(in.mouseY))) cam_.zoom(in.mouseWheelF);
    if (e.mouseDown(2)) {   // środkowy przycisk: obrót i pochylenie
        cam_.rotate(static_cast<float>(in.mouseDeltaX) * 0.3f);
        cam_.tilt(static_cast<float>(-in.mouseDeltaY) * 0.2f);
    }
    if (mouseMoved_ && !in.padCursor) {   // kursor z gałki pada zostawiony przy krawędzi przewijałby bez końca
        const float w = static_cast<float>(renderer_->width()), h = static_cast<float>(renderer_->height());
        const float edge = 6.0f;
        if (in.mouseX < edge) cam_.pan(-panSpeed, 0.0f);
        if (in.mouseX > w - edge) cam_.pan(panSpeed, 0.0f);
        if (in.mouseY < edge) cam_.pan(0.0f, panSpeed);
        if (in.mouseY > h - edge) cam_.pan(0.0f, -panSpeed);
    }

    // Klawisze
    if (e.actionPressed(kActRoad)) {
        cancelModes();
        roadMode_ = true;
        if (selectedBuilding_ >= 0) roadStart_ = world_.buildings[selectedBuilding_].flag;
    }
    if (e.actionPressed(kActFlag)) {
        Vec3 g;
        if (groundUnderMouse(g) && world_.placeFlag(world_.cellAt(g.x, g.z), kPlayer) < 0) pushMessage("Tu nie można postawić flagi", MsgKind::Warning);
    }
    if (e.actionPressed(kActTech)) showTech_ = !showTech_;
    if (e.keyPressed(SDL_SCANCODE_G)) showStats_ = !showStats_;
    if (e.actionPressed(kActEconomy)) showEconomy_ = !showEconomy_;
    if (e.actionPressed(kActHelp)) toggleHelp(showHelp_, padHelp_, in);
    if (e.actionPressed(kActPause)) {
        if (selectedBuilding_ >= 0 && buildingDef(world_.buildings[selectedBuilding_].type).kind == BuildingKind::Farm) {
            cancelModes();
            plotMode_ = true;   // P przy zaznaczonej farmie: stawianie poletek
        } else {
            speed_ = speed_ == 0 ? 1 : 0;
        }
    }
    if (e.keyPressed(SDL_SCANCODE_LEFTBRACKET)) speed_ = std::max(0, speed_ == 1 ? 0 : speed_ / 2);
    if (e.keyPressed(SDL_SCANCODE_RIGHTBRACKET)) speed_ = std::min(8, std::max(1, speed_ * 2));
    if (e.actionPressed(kActDemolish) && selectedBuilding_ >= 0) {
        world_.demolish(selectedBuilding_);
        selectedBuilding_ = -1;
    }
    if (e.actionPressed(kActSave)) saveGame("save/imperium_save.json");
    if (e.actionPressed(kActLoad)) loadGame("save/imperium_save.json");
    for (int i = 0; i < 9; ++i) {
        if (e.keyPressed(SDL_SCANCODE_1 + i)) {
            static const BuildingType quick[] = {BuildingType::Hut, BuildingType::Woodcutter, BuildingType::Sawmill,
                                                 BuildingType::Quarry, BuildingType::Fisher, BuildingType::Well,
                                                 BuildingType::Market, BuildingType::Forester, BuildingType::Hunter};
            if (world_.techAvailable(kPlayer, quick[i])) beginPlacement(quick[i]);
        }
    }

    updateGhost();
    // Podgląd drogi pod kursorem
    roadPreviewCells_.clear();
    if (roadMode_ && roadStart_ >= 0) {
        Vec3 g;
        if (groundUnderMouse(g)) {
            Cell end = world_.cellAt(g.x, g.z);
            const int snap = world_.nearestFlag(kPlayer, g, 4.0f);
            if (snap >= 0 && snap != roadStart_) end = world_.flags[snap].cell;
            world_.previewRoad(roadStart_, end, kPlayer, roadPreviewCells_);
        }
    }

    // Mysz: pasek budowy i okna GUI mają pierwszeństwo przed światem.
    bool overUi = gui_->isPointerOverGui() || buildBar_.contains(static_cast<float>(in.mouseX), static_cast<float>(in.mouseY));
    for (const auto& r : uiRects_) {   // panele HUD z poprzedniej klatki (karta budynku, technologie...)
        overUi |= in.mouseX >= r[0] && in.mouseX <= r[0] + r[2] && in.mouseY >= r[1] && in.mouseY <= r[1] + r[3];
    }
    if (e.mousePressed(0) && !overUi) {
        Vec3 g;
        if (groundUnderMouse(g)) clickWorld(g);
    }
    if (e.mousePressed(1)) {   // prawy przycisk: anulowanie trybu / odznaczenie
        if (placing_ || roadMode_ || plotMode_ || flagMode_) cancelModes();
        else selectedBuilding_ = -1;
    }
}

} // namespace imperium
