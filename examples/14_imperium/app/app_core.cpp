// Rdzeń aplikacji: start, nowa gra, pętla klatki (stały krok symulacji x prędkość), tryby, zapis gry.
#include "app/app_internal.h"

#include <chrono>

namespace imperium {

// Start: okno, silnik, oświetlenie, niebo i ocean, zasoby, GUI, ustawienia, pierwszy świat (tło menu)
// oraz tryby uruchomienia ze zmiennych środowiskowych (IMP_OPEN, IMP_UITEST, IMP_AUTOPLAY...).
bool ImperiumApp::initialize() {
    if (!engine_.initialize("engine3d: Imperium Przekładni", 1440, 900)) return false;
    renderer_ = engine_.getRenderer();
    renderer_->setClearColor(0.55f, 0.68f, 0.85f, 1.0f);
    engine_.loadFont(kFont, "assets/fonts/LiberationSerif-Regular.ttf", 28);
    engine_.setLightingEnabled(true);
    engine_.setShadowsEnabled(true);
    engine_.configureDirectionalShadow(420.0f);
    engine_.setAmbientStrength(0.4f);
    engine_.setAmbientColor(0.42f, 0.46f, 0.54f);
    engine_.setTessellationEnabled(false);
    engine_.setFogEnabled(true);
    engine_.setFogStart(700.0f);
    engine_.setFogEnd(2200.0f);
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
    if (const char* s = std::getenv("IMP_SEED")) seed = static_cast<uint32_t>(std::strtoul(s, nullptr, 10));
    newGame(seed);
    setMode(Mode::Menu);

    if (const char* open = std::getenv("IMP_OPEN")) {
        const std::string what = open;
        if (what == "game" || what == "tech" || what == "economy") {
            setMode(Mode::Game);
            gameStarted_ = true;
            showTech_ = what == "tech";
            showEconomy_ = what == "economy";
        }
        if (what == "settings") {
            menuWindow_->setVisible(false);
            settingsWindow_->sync();
            settingsWindow_->window()->setVisible(true);
            gui_->setActive(settingsWindow_->window()->name());
        }
    }
    if (const char* a = std::getenv("IMP_AUTOPLAY")) {
        autoplaySeconds_ = static_cast<float>(std::atof(a));
        speed_ = std::getenv("IMP_SPEED") ? std::max(1, std::atoi(std::getenv("IMP_SPEED"))) : 8;
        ai_[kPlayer] = std::make_unique<RivalAi>(kPlayer);
        ai_[kPlayer]->log = ai_[kRival]->log = true;
        setMode(Mode::Game);
        gameStarted_ = true;
        LOG_INFO("[autoplay] {} s gry, prędkość x{}", autoplaySeconds_, speed_);
    }
    if (std::getenv("IMP_SHOWCASE")) showcase();
    if (std::getenv("IMP_OPEN") && std::string(std::getenv("IMP_OPEN")) == "stats") {
        setMode(Mode::Game);
        gameStarted_ = true;
        showStats_ = true;
    }
    if (const char* d = std::getenv("IMP_CAMERA")) cam_.setDistance(static_cast<float>(std::atof(d)));
    if (std::getenv("IMP_UITEST")) startUiTest();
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
}

// Niebo (pora dnia) i ocean - efekty renderera na cały czas działania programu.
void ImperiumApp::setupSkyAndWater() {
    skydome_ = std::make_shared<SkydomeRenderer>();
    SkydomeConfig sky;
    sky.enabled = true;
    sky.timeOfDay = 11.0f;
    sky.cloudCoverage = 0.35f;
    sky.enableSunLight = true;
    skydome_->configure(sky, "bin/assets/shaders/skydome", "skydome");
    skydome_->setEnabled(true);
    renderer_->addFeature(skydome_);
    ocean_ = std::make_shared<OceanRenderer>();
    OceanConfig oc;
    oc.enabled = true;
    oc.waterLevel = kWaterLevel;
    oc.waveAmplitude = 0.5f;
    oc.waveSpeed = 0.7f;
    oc.waveFrequency = 8.0f;
    oc.foamThreshold = 2.5f;
    ocean_->configure(oc, "bin/assets/shaders/ocean", "ocean");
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
    scene_->addSystem(std::make_unique<TerrainSystem>(*engine_.getMeshManager(), *engine_.getMaterialManager(),
                                                      *engine_.getMaterialSystem()));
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
    if (std::getenv("IMP_UITEST") || std::getenv("IMP_AUTOPLAY")) return;
    settings_.load("save/imperium_settings.json");
}

// Zapis ustawień (po zamknięciu okna Ustawienia).
void ImperiumApp::saveSettings() {
    if (std::getenv("IMP_UITEST") || std::getenv("IMP_AUTOPLAY")) return;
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
