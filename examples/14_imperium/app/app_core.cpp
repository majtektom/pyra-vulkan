// Rdzeń aplikacji: start, nowa gra, pętla klatki (stały krok symulacji x prędkość), tryby, zapis gry.
#include "app/app_internal.h"
#include "render/shader_path.h"
#include "core/env.h"

#include <chrono>

namespace imperium {

// Start: okno, silnik, oświetlenie, niebo i ocean, zasoby, GUI, ustawienia, pierwszy świat (tło menu)
// oraz tryby uruchomienia ze zmiennych środowiskowych (IMP_OPEN, IMP_UITEST, IMP_AUTOPLAY...).
bool ImperiumApp::initialize() {
    if (!engine_.initialize("engine3d: Imperium Przekładni", 1440, 900)) return false;
    renderer_ = engine_.getRenderer();
    renderer_->setClearColor(0.55f, 0.68f, 0.85f, 1.0f);
    engine_.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 28);
    engine_.getRenderer()->setLightingEnabled(true);
    engine_.getRenderer()->setShadowsEnabled(true);
    engine_.getRenderer()->configureDirectionalShadow(420.0f);
    engine_.getRenderer()->setAmbientStrength(0.4f);
    engine_.getRenderer()->setAmbientColor(0.42f, 0.46f, 0.54f);
    engine_.setTessellationEnabled(false);
    engine_.getRenderer()->setFogEnabled(true);
    engine_.getRenderer()->setFogStart(700.0f);
    engine_.getRenderer()->setFogEnd(2200.0f);
    renderer_->setAmbientOcclusion(true, 4.0f, 1.2f);
    setupInput();
    setupSkyAndWater();
    createTextures();
    createMaterials();
    buildMeshes();
    treeModels_.push_back(loadStaticModel(engine_, "assets/models/gLTF/oaktree.gltf"));
    treeModels_.push_back(loadStaticModel(engine_, "assets/models/3ds/drzewko1.3DS"));
    treeModels_.push_back(loadStaticModel(engine_, "assets/models/3ds/drzewko2.3DS"));
    loadSettings();
    setupGui();
    settingsWindow_->applyAll(true);

    uint32_t seed = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    if (const auto s = env::unsignedInteger("IMP_SEED")) seed = *s;
    newGame(seed);
    setMode(Mode::Menu);

    if (const auto open = env::string("IMP_OPEN")) {
        const std::string& what = *open;
        if (what == "game" || what == "tech" || what == "economy") {
            setMode(Mode::Game);
            gameStarted_ = true;
            showTech_ = what == "tech";
            showEconomy_ = what == "economy";
        }
        if (what == "settings") {
            menuWindow_->setVisible(false);
            openSettings();
        }
    }
    if (const auto a = env::number("IMP_AUTOPLAY")) {
        autoplaySeconds_ = *a;
        speed_ = std::max(1, env::integer("IMP_SPEED").value_or(8));
        ai_[kPlayer] = std::make_unique<RivalAi>(kPlayer);
        ai_[kPlayer]->log = ai_[kRival]->log = true;
        setMode(Mode::Game);
        gameStarted_ = true;
        LOG_INFO("[autoplay] {} s gry, prędkość x{}", autoplaySeconds_, speed_);
    }
    if (env::flag("IMP_SHOWCASE").value_or(false)) showcase();
    if (env::string("IMP_OPEN") == "stats") {
        setMode(Mode::Game);
        gameStarted_ = true;
        showStats_ = true;
    }
    if (const auto d = env::number("IMP_CAMERA")) cam_.setDistance(*d);
    if (env::flag("IMP_UITEST").value_or(false)) startUiTest();
    engine_.onUpdate = [this](float dt, Engine& e) { update(dt, e); };
    return true;
}

// IMP_SHOWCASE=1: wszystkie budynki obu epok gotowe przy Ratuszu (zrzuty modeli). Tryb pokazowy - stan ustawiany
// wprost (epoka, technologie, ukończenie budowy), nie przez rozgrywkę.
void ImperiumApp::showcase() {
    FactionState& fs = world_.factions[kPlayer];
    fs.epoch = 2;
    fs.researched.fill(true);
    const Building& hall = world_.buildings[fs.townHall];
    const Cell c0 = world_.cellAt(hall.pos.x, hall.pos.z);
    int placed = 0;
    for (int t = 0; t < kBuildingTypeCount; ++t) {
        const BuildingType type = static_cast<BuildingType>(t);
        if (type == BuildingType::TownHall) continue;
        bool ok = false;
        for (int r = 4; r < 45 && !ok; ++r) {
            for (int dz = -r; dz <= r && !ok; ++dz) {
                for (int dx = -r; dx <= r && !ok; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    const int id = world_.placeBuilding(type, {c0.x + dx, c0.z + dz}, kPlayer);
                    if (id < 0) continue;
                    world_.buildings[id].constructed = true;
                    world_.buildings[id].progress = 1.0f;
                    world_.buildings[id].stall = StallReason::None;
                    ok = true;
                    ++placed;
                }
            }
        }
    }
    LOG_INFO("[showcase] postawiono {} budynków", placed);
    setMode(Mode::Game);
    gameStarted_ = true;
    speed_ = 0;
}

// Główna pętla silnika (wraca po zamknięciu okna).
void ImperiumApp::run() {
    engine_.run();
}

// Klawisze -> akcje (jedna akcja może mieć kilka klawiszy).
void ImperiumApp::setupInput() {
    auto& map = engine_.inputActions();
    map.clearAll();
    map.bindKey(kActRoad, SDL_SCANCODE_T);
    map.bindKey(kActFlag, SDL_SCANCODE_F);
    map.bindKey(kActTech, SDL_SCANCODE_R);
    map.bindKey(kActEconomy, SDL_SCANCODE_I);
    map.bindKey(kActHelp, SDL_SCANCODE_F1);
    map.bindKey(kActDemolish, SDL_SCANCODE_DELETE);
    map.bindKey(kActPause, SDL_SCANCODE_P);
    map.bindKey(kActEsc, SDL_SCANCODE_ESCAPE);
    map.bindKey(kActSave, SDL_SCANCODE_F5);
    map.bindKey(kActLoad, SDL_SCANCODE_F8);
    map.bindKey(kActRotL, SDL_SCANCODE_Q);
    map.bindKey(kActRotR, SDL_SCANCODE_E);
    map.bindKey(kActPanUp, SDL_SCANCODE_W);
    map.bindKey(kActPanUp, SDL_SCANCODE_UP);
    map.bindKey(kActPanDown, SDL_SCANCODE_S);
    map.bindKey(kActPanDown, SDL_SCANCODE_DOWN);
    map.bindKey(kActPanLeft, SDL_SCANCODE_A);
    map.bindKey(kActPanLeft, SDL_SCANCODE_LEFT);
    map.bindKey(kActPanRight, SDL_SCANCODE_D);
    map.bindKey(kActPanRight, SDL_SCANCODE_RIGHT);
    map.bindKey(kActZoomIn, SDL_SCANCODE_PAGEUP);
    map.bindKey(kActZoomOut, SDL_SCANCODE_PAGEDOWN);

    // Pad: lewa gałka prowadzi kursor (GamepadLayout), prawa przesuwa kamerę, spusty przybliżają.
    map.bindPadAxis(kActPanUp, PadAxis::RightY, 1.0f);
    map.bindPadAxis(kActPanDown, PadAxis::RightY, -1.0f);
    map.bindPadAxis(kActPanLeft, PadAxis::RightX, -1.0f);
    map.bindPadAxis(kActPanRight, PadAxis::RightX, 1.0f);
    map.bindPadAxis(kActZoomIn, PadAxis::RT);
    map.bindPadAxis(kActZoomOut, PadAxis::LT);
}

// Układ pada: w grze przyciski gry (lista: kPadControls w app_hud.cpp), w menu i pauzie prawa gałka przewija listy.
void ImperiumApp::updatePadLayout() {
    const bool inGame = mode_ == Mode::Game;
    if (padInGame_ == inGame) return;
    padInGame_ = inGame;
    GamepadLayout pad = GamepadLayout::menu();
    pad.key(PadButton::B, SDL_SCANCODE_ESCAPE);
    if (inGame) {
        pad.wheel = GamepadLayout::Stick::None;   // prawa gałka przesuwa kamerę
        pad.key(PadButton::LB, SDL_SCANCODE_Q).key(PadButton::RB, SDL_SCANCODE_E).key(PadButton::Y, SDL_SCANCODE_T);
        pad.key(PadButton::Up, SDL_SCANCODE_I).key(PadButton::Down, SDL_SCANCODE_G);
        pad.key(PadButton::Left, SDL_SCANCODE_LEFTBRACKET).key(PadButton::Right, SDL_SCANCODE_RIGHTBRACKET);
        pad.key(PadButton::LeftStick, SDL_SCANCODE_F).key(PadButton::RightStick, SDL_SCANCODE_R).key(PadButton::View, SDL_SCANCODE_F1);
    }
    engine_.gamepad().setCursorLayout(pad);
}

// Niebo (pora dnia) i ocean - efekty renderera na cały czas działania programu.
void ImperiumApp::setupSkyAndWater() {
    skydome_ = std::make_shared<SkydomeRenderer>();
    SkydomeConfig sky;
    sky.enabled = true;
    sky.timeOfDay = 11.0f;
    sky.cloudCoverage = 0.35f;
    sky.enableSunLight = true;
    skydome_->configure(sky, shaderPath("skydome"), "skydome");
    skydome_->setEnabled(true);
    renderer_->addFeature(skydome_);
    ocean_ = std::make_shared<OceanRenderer>();
    OceanConfig oc;
    oc.enabled = true;
    oc.waterLevel = kWaterLevel;
    oc.wind = {.speed = 10.0f, .fetchKm = 99.0f};
    oc.waveHeightScale = 0.62f;
    oc.waveSpeed = 0.7f;
    oc.breakingFoam = 0.0f;
    ocean_->configure(oc, shaderPath("ocean"), "ocean");
    ocean_->setEnabled(true);
    renderer_->addFeature(ocean_);
}

// Nowa partia: świat z ziarna, scena z kamerą i słońcem, teren, rywal AI.
void ImperiumApp::newGame(uint32_t seed) {
    LOG_INFO("Nowa gra: ziarno mapy {} (powtórzenie: IMP_SEED={})", seed, seed);
    cancelModes();
    selectedBuilding_ = -1;
    clearView();
    if (engine_.getSceneManager()->getScene("game")) {
        renderer_->waitIdle();
        engine_.getSceneManager()->removeScene("game");
    }
    scene_ = engine_.getSceneManager()->createScene("game");
    engine_.configureScene(*scene_);
    scene_->addSystem(std::make_unique<TerrainSystem>(*engine_.getMeshManager()));
    auto* camEntity = scene_->createEntity("rts_camera");
    camera_ = camEntity->addComponent<CameraComponent>();
    camera_->fieldOfViewDegrees = 45.0f;
    camera_->nearPlane = 1.0f;
    camera_->farPlane = 5000.0f;
    scene_->setActiveCamera(camera_);
    sun_ = scene_->createDirectionalLight("sun", normalize(Vec3{-0.4f, -1.0f, -0.3f}), {1.0f, 0.96f, 0.88f}, 2.2f);

    world_.create(seed);
    ai_[kRival] = std::make_unique<RivalAi>(kRival);
    ai_[kPlayer].reset();
    createTerrain();

    cam_ = RtsCameraController{};
    cam_.boundsMin = {-kMapHalf + 40.0f, 0.0f, -kMapHalf + 40.0f};
    cam_.boundsMax = {kMapHalf - 40.0f, 0.0f, kMapHalf - 40.0f};
    cam_.minDistance = 30.0f;
    cam_.maxDistance = 650.0f;
    World* w = &world_;
    cam_.groundHeight = [w](float x, float z) { return std::max(w->heightAt(x, z), kWaterLevel); };
    const Building& hall = world_.buildings[world_.factions[kPlayer].townHall];
    cam_.setFocus(hall.pos);
    cam_.setDistance(140.0f);
    cam_.setPitch(50.0f);
    cam_.setYaw(30.0f);
    cam_.update(0.0f, *camera_);
    engine_.getSceneManager()->setActiveScene("game");
    accumulator_ = 0.0f;
    hudMessages_.clear();
}

// Zmiana trybu: menu (świat w tle stoi), gra, pauza (symulacja stoi, okno pauzy).
void ImperiumApp::setMode(Mode m) {
    mode_ = m;
    menuWindow_->setVisible(m == Mode::Menu);
    pauseWindow_->setVisible(m == Mode::Pause);
    settingsWindow_->window()->setVisible(false);
    if (m == Mode::Menu) gui_->setActive(menuWindow_->name());
    if (m == Mode::Pause) gui_->setActive(pauseWindow_->name());
    gui_->enableCursor(true);
}

// Symulacja: stałe kroki kTick, tyle ile wynika z czasu klatki x prędkości (najwyżej 40 kroków na klatkę,
// żeby przy dużym przyspieszeniu klatka nie wydłużała się bez końca). Reszta czasu -> interpolacja ruchu.
void ImperiumApp::stepSimulation(float dt) {
    if (speed_ <= 0) {
        alpha_ = 1.0f;
        return;
    }
    accumulator_ += std::min(dt, 0.1f) * static_cast<float>(speed_);
    int steps = 0;
    while (accumulator_ >= kTick && steps < 40) {
        // Pozycje ludzi przed krokiem - render interpoluje między nimi a pozycją po kroku.
        personPrevPos_.resize(world_.people.size());
        for (size_t i = 0; i < world_.people.size(); ++i) personPrevPos_[i] = world_.people[i].pos;
        for (auto& ai : ai_) {
            if (ai) ai->update(world_, kTick);
        }
        world_.step();
        accumulator_ -= kTick;
        ++steps;
    }
    if (steps >= 40) accumulator_ = 0.0f;
    alpha_ = std::clamp(accumulator_ / kTick, 0.0f, 1.0f);
}

// Klatka: wejście, symulacja (w grze), widok 3D, HUD, tryby testowe.
void ImperiumApp::update(float dt, Engine& e) {
    realTime_ += dt;
    if (e.input().mouseDeltaX != 0 || e.input().mouseDeltaY != 0) mouseMoved_ = true;
    updatePadLayout();
    // Okna GUI dostają wejście pierwsze (przyciski menu, ustawienia), potem gra.
    gui_->update(e.input(), *e.getPlatform(), static_cast<float>(renderer_->width()), static_cast<float>(renderer_->height()));
    handleInput(dt, e);
    if (mode_ == Mode::Game) stepSimulation(dt);
    for (const GameMessage& m : world_.messages) {
        if (m.faction == kPlayer) pushMessage(m.text, m.kind);
    }
    world_.messages.clear();
    world_.sounds.clear();
    // Pora dnia: pełny dzień co 4 minuty gry (słońce wędruje), noc krótka.
    const float hour = 6.0f + std::fmod(world_.gameTime / 240.0f * 24.0f, 15.0f);
    skydome_->setTimeOfDay(hour);
    cam_.update(dt, *camera_);
    syncView(dt);
    drawHud();
    gui_->renderGui();   // geometria GUI tej klatki (prostokąty HUD i okna) - po całym HUD
    if (uiTest_) updateUiTest(dt);
    if (autoplaySeconds_ > 0.0f) {
        autoplayLog_ += dt * static_cast<float>(speed_);
        if (autoplayLog_ >= 30.0f) {
            autoplayLog_ = 0.0f;
            std::string missing;
            (void)world_.epochConditionMet(kPlayer, &missing);
            LOG_INFO("[autoplay] {:.0f} s: ludność {}/{}, epoka {}/{}, tragarze {}, czeka zleceń {}, brakuje: {}", world_.gameTime,
                     world_.population(kPlayer), world_.population(kRival), world_.factions[kPlayer].epoch,
                     world_.factions[kRival].epoch, world_.carrierCount(kPlayer), world_.waitingOrders(kPlayer), missing);
        }
        if (world_.gameTime >= autoplaySeconds_) e.requestQuit();
    }
}

// Ustawienia gracza z pliku (w trybach testowych - domyślne).
void ImperiumApp::loadSettings() {
    if (env::flag("IMP_UITEST").value_or(false) || env::isSet("IMP_AUTOPLAY")) return;
    settings_.load("save/imperium_settings.json");
}

// Zapis ustawień (po zamknięciu okna Ustawienia).
void ImperiumApp::saveSettings() {
    if (env::flag("IMP_UITEST").value_or(false) || env::isSet("IMP_AUTOPLAY")) return;
    settings_.save("save/imperium_settings.json");
}

// Zapis gry do pliku JSON (F5).
void ImperiumApp::saveGame(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream out(path);
    out << world_.saveJson();
    pushMessage(out ? "Gra zapisana" : "Nie udało się zapisać gry", out ? MsgKind::Good : MsgKind::Danger);
}

// Wczytanie gry (F8): nowy świat z pliku, widok budowany od nowa.
bool ImperiumApp::loadGame(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        pushMessage("Brak zapisu", MsgKind::Warning);
        return false;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    World loaded;
    std::string err;
    if (!loaded.loadJson(ss.str(), &err)) {
        pushMessage("Błąd zapisu: " + err, MsgKind::Danger);
        return false;
    }
    newGame(loaded.seed());   // ta sama mapa wysokości (z ziarna) - teren jest już dobry
    world_ = std::move(loaded);
    clearView();
    pushMessage("Gra wczytana", MsgKind::Good);
    return true;
}

} // namespace imperium
