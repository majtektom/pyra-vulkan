/**
 * app_core.cpp - rdzeń aplikacji.
 *
 * Start programu (initialize), tworzenie świata dla nowej partii (newWorld),
 * przełączanie trybów (menu / gra / pauza / koniec gry), prędkość czasu
 * oraz główna funkcja klatki update(), która decyduje, co dzieje się w danym trybie.
 */
#include "app/settlers_app.h"

#include "profiling/profiler.h"
#include "render/shader_path.h"
#include "core/env.h"

namespace settlers {

// Start aplikacji: okno i silnik, zasoby (modele, materiały), GUI, ustawienia, dźwięk,
// pierwszy świat (widoczny w tle menu) oraz obsługa zmiennych środowiskowych trybów testowych.
bool SettlersApp::initialize() {
    if (!engine_.initialize("engine3d: Osadnicy", 1440, 900)) {
        return false;
    }
    setupInput();
    renderer_ = engine_.getRenderer();
    renderer_->setClearColor(0.5f, 0.65f, 0.85f, 1.0f);
    engine_.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 28);

    engine_.getRenderer()->setLightingEnabled(true);
    engine_.getRenderer()->setShadowsEnabled(true);
    engine_.getRenderer()->configureDirectionalShadow(450.0f);
    engine_.getRenderer()->setAmbientStrength(0.35f);
    engine_.getRenderer()->setAmbientColor(0.42f, 0.45f, 0.52f);
    engine_.setTessellationEnabled(false);
    engine_.getRenderer()->setFogEnabled(true);
    engine_.getRenderer()->setFogStart(900.0f);
    engine_.getRenderer()->setFogEnd(2600.0f);

    setupSkyAndWater();
    buildGameMeshes(engine_);
    materials_ = createGameMaterials(engine_);
    loadSettings();
    if (const auto q = env::integer("SETTLERS_SHADOW_QUALITY")) {
        settings_.resolveAutomaticQuality(engine_);   // przed wyborem cieni - dobór do karty mógłby je obniżyć
        settings_.shadowQuality = std::clamp(*q, 0, 3);
    }
    setupGui();
    setupAudio();
    applySettings(true);
    // SETTLERS_NOVSYNC=1 - bez synchronizacji pionowej (FPS nie jest ograniczony do odświeżania monitora); pomiary
    // wydajności w każdym trybie, niezależnie od ustawień gracza.
    if (env::flag("SETTLERS_NOVSYNC").value_or(false)) engine_.getRenderer()->setPresentMode(PresentMode::Immediate);

    newWorld(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()), Difficulty::Normal);
    world_->aiEnabled = false;
    showMenu();

    // Tryb autotestu: SETTLERS_AUTOPLAY=<sekundy gry>, SETTLERS_SPEED=<mnożnik czasu>
    if (env::isSet("SETTLERS_AUTOPLAY")) {
        autoplaySeconds_ = env::number("SETTLERS_AUTOPLAY").value_or(0.0f);
        if (const auto sp = env::integer("SETTLERS_SPEED")) autoplaySpeed_ = std::max(1, *sp);
        startNewGame();
        world_->aiControlsPlayer = true;
        gameSpeed_ = autoplaySpeed_;
        // Pomiar wydajności dużej osady: SETTLERS_SLOWAT=<s> - od tej chwili gry autoplay zwalnia do x1
        // (z ENGINE_PROFILE=1 widać wtedy czasy klatki bez wielokrotnych kroków symulacji),
        if (const auto sa = env::number("SETTLERS_SLOWAT")) slowAt_ = *sa;
        LOG_INFO("[autoplay] start: {} s czasu gry, przyspieszenie x{}", autoplaySeconds_, autoplaySpeed_);
    }

    // Pomocnicze: SETTLERS_OPEN=settings|controls|help|economy|demo|game - okno lub partia od razu po starcie
    if (const auto open = env::string("SETTLERS_OPEN")) {
        const std::string& what = *open;
        if (what == "settings") openSubWindow(settingsWindow_, menuWindow_);
        if (what == "controls") openSubWindow(controlsWindow_, menuWindow_);
        if (what == "demo") startNewGame(true);
        if (what == "load") {
            if (const auto load = env::string("SETTLERS_LOAD")) loadGame(*load);
            else openLoadBrowser();
        }
        if (what == "game" || what == "economy" || what == "help" || what == "stats") startNewGame();
        if (what == "save") {
            if (!gameStarted_) startNewGame();
            openSaveBrowser();
        }
        if (what == "economy") showEconomy_ = true;   // okno gospodarki w trakcie partii
        if (what == "help") showHelp_ = true;
        if (what == "stats") {
            showStats_ = true;   // okno statystyk (F2) od razu po starcie
            if (const auto tab = env::integer("SETTLERS_STATS_TAB")) statsTab_ = std::clamp(*tab, 0, 3);
        }
        // SETTLERS_PLACE=<n> (z OPEN=game): od razu tryb stawiania n-tego budynku z paska (kursor na środku ekranu)
        if (const auto place = env::integer("SETTLERS_PLACE"); place && gameStarted_) {
            beginPlacement(kBuildMenu[std::clamp(*place, 0, kBuildMenuSize - 1)]);
        }
        }
        // SETTLERS_SELECT=barracks (z OPEN=game): gotowe koszary obok zamku, zaznaczone (zrzuty okna koszar)
        if (env::string("SETTLERS_SELECT") == "barracks" && gameStarted_) {
            const Vec3 home = world_->buildings[world_->factions[kPlayer].castle].pos;
            for (float r = 45.0f; r < 150.0f && selectedBuilding_ < 0; r += 8.0f) {
                for (int k = 0; k < 24 && selectedBuilding_ < 0; ++k) {
                    const float a = static_cast<float>(k) * 2.0f * PI / 24.0f;
                    const Vec3 p = world_->snapToGrid(home + Vec3{std::cos(a) * r, 0.0f, std::sin(a) * r});
                    if (!world_->canPlace(BuildingType::Barracks, p, kPlayer)) continue;
                    selectedBuilding_ = world_->placeBuilding(BuildingType::Barracks, p, kPlayer, true);
                    cam_.moveTo(p);
                }
            }
        }
        // SETTLERS_STRESS=<n> (z OPEN=game): każda strona dostaje n osadników więcej (test wydajności przy dużej ludności)
        if (const auto st = env::integer("SETTLERS_STRESS"); st && gameStarted_) {
            const int n = std::clamp(*st, 0, kMaxPopulation);
            for (int f = 0; f < kFactionCount; ++f) {
                const Vec3 door = world_->buildings[world_->factions[f].castle].door();
                for (int i = 0; i < n; ++i) world_->debugSpawnUnit(UnitType::Settler, f, door);
            }
            LOG_INFO("[stress] dodano {} osadników na stronę", n);
        }
        if (env::flag("SETTLERS_SHOWCASE").value_or(false)) {
            if (!gameStarted_) startNewGame();
            showcaseBuildings();
        }
        // Pomocnicze: SETTLERS_CAMERA=<odległość> ustawia odległość kamery (np. zbliżenie na zamek)
        if (const auto camDist = env::number("SETTLERS_CAMERA")) {
            cam_.setDistance(*camDist);
    }
    if (const auto dbg = env::integer("SETTLERS_DEBUG")) debugMode_ = std::clamp(*dbg, 0, 2);

    // Test interfejsu: SETTLERS_UITEST=1 - wstrzykuje zdarzenia SDL (klawiatura/mysz) i sprawdza efekty.
    if (env::flag("SETTLERS_UITEST").value_or(false)) {
        startNewGame();
        uiTest_ = true;
    }

    engine_.onUpdate = [this](float dt, Engine& e) { update(dt, e); };
    return true;
}

// Przypisuje klawisze do nazwanych akcji. Jedna akcja może mieć kilka klawiszy (np. W i strzałka w górę).
void SettlersApp::setupInput() {
    auto& map = engine_.inputActions();
    map.clearAll();
    map.bindKey(kActPanLeft, SDL_SCANCODE_A);
    map.bindKey(kActPanLeft, SDL_SCANCODE_LEFT);
    map.bindKey(kActPanRight, SDL_SCANCODE_D);
    map.bindKey(kActPanRight, SDL_SCANCODE_RIGHT);
    map.bindKey(kActPanUp, SDL_SCANCODE_W);
    map.bindKey(kActPanUp, SDL_SCANCODE_UP);
    map.bindKey(kActPanDown, SDL_SCANCODE_S);
    map.bindKey(kActPanDown, SDL_SCANCODE_DOWN);
    map.bindKey(kActRotL, SDL_SCANCODE_Q);
    map.bindKey(kActRotR, SDL_SCANCODE_E);
    map.bindKey(kActHome, SDL_SCANCODE_SPACE);
    map.bindKey(kActZoomIn, SDL_SCANCODE_EQUALS);
    map.bindKey(kActZoomIn, SDL_SCANCODE_KP_PLUS);
    map.bindKey(kActZoomIn, SDL_SCANCODE_PAGEUP);
    map.bindKey(kActZoomOut, SDL_SCANCODE_MINUS);
    map.bindKey(kActZoomOut, SDL_SCANCODE_KP_MINUS);
    map.bindKey(kActZoomOut, SDL_SCANCODE_PAGEDOWN);
    map.bindKey(kActEsc, SDL_SCANCODE_ESCAPE);
    map.bindKey(kActRotateBuilding, SDL_SCANCODE_R);
    map.bindKey(kActDemolish, SDL_SCANCODE_DELETE);
    map.bindKey(kActHalt, SDL_SCANCODE_H);
    map.bindKey(kActHelp, SDL_SCANCODE_F1);
    map.bindKey(kActSelectArmy, SDL_SCANCODE_TAB);
    map.bindKey(kActMuteMusic, SDL_SCANCODE_M);
    map.bindKey(kActDebug, SDL_SCANCODE_F3);
    map.bindKey(kActSlower, SDL_SCANCODE_LEFTBRACKET);
    map.bindKey(kActFaster, SDL_SCANCODE_RIGHTBRACKET);
    map.bindKey(kActDebugDump, SDL_SCANCODE_F9);
    map.bindKey(kActRoad, SDL_SCANCODE_T);
    map.bindKey(kActEconomy, SDL_SCANCODE_I);
    map.bindKey(kActStats, SDL_SCANCODE_F2);
    map.bindKey(kActSaveGame, SDL_SCANCODE_F5);
    map.bindKey(kActLoadGame, SDL_SCANCODE_F8);
    static const SDL_Scancode numKeys[] = {SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5,
                                            SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8, SDL_SCANCODE_9};
    for (int i = 0; i < kHotkeyBuildings; ++i) {
        map.bindKey("build." + std::to_string(i + 1), numKeys[i]);
    }

    // Pad: lewa gałka prowadzi kursor (GamepadLayout), prawa przesuwa kamerę, spusty przybliżają.
    map.bindPadAxis(kActPanLeft, PadAxis::RightX, -1.0f);
    map.bindPadAxis(kActPanRight, PadAxis::RightX, 1.0f);
    map.bindPadAxis(kActPanUp, PadAxis::RightY, 1.0f);
    map.bindPadAxis(kActPanDown, PadAxis::RightY, -1.0f);
    map.bindPadAxis(kActZoomIn, PadAxis::RT);
    map.bindPadAxis(kActZoomOut, PadAxis::LT);
}

// Układ pada: w partii przyciski gry (lista: kPadControls w app_hud.cpp), w menu i oknach pauzy prawa gałka przewija listy.
void SettlersApp::updatePadLayout() {
    const bool inGame = mode_ == Mode::Game;
    if (padInGame_ == inGame) return;
    padInGame_ = inGame;
    GamepadLayout pad = GamepadLayout::menu();
    pad.key(PadButton::B, SDL_SCANCODE_ESCAPE);
    if (inGame) {
        pad.wheel = GamepadLayout::Stick::None;   // prawa gałka przesuwa kamerę
        pad.key(PadButton::LB, SDL_SCANCODE_Q).key(PadButton::RB, SDL_SCANCODE_E).key(PadButton::Y, SDL_SCANCODE_T);
        pad.key(PadButton::Up, SDL_SCANCODE_I).key(PadButton::Down, SDL_SCANCODE_SPACE);
        pad.key(PadButton::Left, SDL_SCANCODE_LEFTBRACKET).key(PadButton::Right, SDL_SCANCODE_RIGHTBRACKET);
        pad.key(PadButton::LeftStick, SDL_SCANCODE_TAB).key(PadButton::RightStick, SDL_SCANCODE_R).key(PadButton::View, SDL_SCANCODE_F1);
    }
    engine_.gamepad().setCursorLayout(pad);
}

// Niebo z chmurami i słońcem (SkydomeRenderer) oraz powierzchnia wody (OceanRenderer).
// Są to efekty renderera, a nie encje sceny - tworzymy je raz na cały czas działania programu.
void SettlersApp::setupSkyAndWater() {
    skydome_ = std::make_shared<SkydomeRenderer>();
    SkydomeConfig sky;
    sky.enabled = true;
    sky.domeScale = 1.6f;
    sky.timeOfDay = 13.0f;
    sky.cloudCoverage = 0.35f;
    sky.sunElevation = 50.0f;
    sky.enableSunLight = true;
    skydome_->configure(sky, shaderPath("skydome"), "skydome");
    skydome_->setEnabled(true);
    renderer_->addFeature(skydome_);

    ocean_ = std::make_shared<OceanRenderer>();
    OceanConfig oc;
    oc.enabled = true;
    oc.waterLevel = kWaterLevel;
    oc.wind = {.speed = 10.0f, .fetchKm = 99.0f};
    oc.waveHeightScale = 0.75f;
    oc.waveSpeed = 0.8f;
    oc.breakingFoam = 0.0f;
    ocean_->configure(oc, shaderPath("ocean"), "ocean");
    ocean_->setEnabled(true);
    renderer_->addFeature(ocean_);
}

// Tworzy nową partię: usuwa starą scenę, tworzy nową z kamerą i słońcem,
// generuje świat (World::create) i ustawia kamerę nad zamkiem gracza.
bool SettlersApp::newWorld(uint32_t seed, Difficulty diff, const nlohmann::json* save, std::string* error) {
    clearSelection();
    placing_ = false;
    roadMode_ = false;
    roadStart_ = -1;
    roadPreview_.clear();
    ghost_ = nullptr;
    world_.reset();
    if (sceneManager()->getScene("game")) {
        renderer_->waitIdle();
        sceneManager()->removeScene("game");
    }
    scene_ = sceneManager()->createScene("game");
    engine_.configureScene(*scene_);
    scene_->addSystem(std::make_unique<TerrainSystem>(*engine_.getMeshManager()));

    auto* camEntity = scene_->createEntity("rts_camera");
    camera_ = camEntity->addComponent<CameraComponent>();
    camera_->fieldOfViewDegrees = 45.0f;
    camera_->nearPlane = 1.0f;
    camera_->farPlane = 6000.0f;
    scene_->setActiveCamera(camera_);

    sun_ = scene_->createDirectionalLight("sun", normalize(Vec3{-0.4f, -1.0f, -0.3f}), {1.0f, 0.96f, 0.88f}, 2.2f);

    world_ = std::make_unique<World>(engine_, materials_);
    freePlay_ = false;
    fogVersionSent_ = ~0ull;
    minimapFogVersion_ = ~0ull;   // nowy świat (może mieć ten sam adres co stary) - minimapa do przeliczenia
    if (save) {
        if (!world_->loadState(scene_, *save, error)) return false;
    } else {
        // SETTLERS_SEED=<n>: zawsze ta sama mapa (porównanie zachowania AI przed/po zmianie, powtarzanie błędów).
        if (const auto fixed = env::unsignedInteger("SETTLERS_SEED")) seed = *fixed;
        LOG_INFO("Nowa gra: ziarno mapy {} (powtórzenie: SETTLERS_SEED={})", seed, seed);
        world_->create(scene_, seed, diff);
    }
    setupParticles();   // emitery należą do sceny partii - przy nowej grze budowane od nowa
    // SETTLERS_AIFOG=0: AI zna całą mapę (bez mgły wojny AI) - do porównań.
    if (const auto aiFog = env::flag("SETTLERS_AIFOG")) world_->aiFogOfWar = *aiFog;
    // Decyzje AI do logu ("[ai] ... buduje Tartak - ..."): w autoplayu albo z SETTLERS_AILOG=1.
    world_->aiLog = env::isSet("SETTLERS_AUTOPLAY") || env::flag("SETTLERS_AILOG").value_or(false);

    debugNavEntity_ = scene_->createEntity("debug_nav");
    {
        auto* dm = debugNavEntity_->addComponent<MeshComponent>("");
        dm->materialHandle = materials_.debug;
        dm->castShadows = false;
        debugNavEntity_->setActive(false);
    }
    debugNavTimer_ = 0.0f;

    ghost_ = scene_->createEntity("build_ghost");
    auto* gm = ghost_->addComponent<MeshComponent>(buildingMeshName(BuildingType::House, kPlayer));
    gm->materialHandle = materials_.ghostOk;
    gm->castShadows = false;
    ghost_->setActive(false);

    cam_ = RtsCameraController{};
    cam_.boundsMin = {-kWorldHalf + 60.0f, 0.0f, -kWorldHalf + 60.0f};
    cam_.boundsMax = {kWorldHalf - 60.0f, 0.0f, kWorldHalf - 60.0f};
    cam_.minDistance = 45.0f;
    cam_.maxDistance = 750.0f;
    World* w = world_.get();
    cam_.groundHeight = [w](float x, float z) { return std::max(w->heightAt(x, z), kWaterLevel); };
    cam_.setFocus(world_->startPos[kPlayer]);
    cam_.setDistance(260.0f);
    cam_.setPitch(52.0f);
    // Kamera patrzy od strony gracza w stronę środka mapy
    const Vec3 sp = world_->startPos[kPlayer];
    cam_.setYaw(std::atan2(sp.x, sp.z) * 180.0f / PI);
    cam_.update(0.0f, *camera_);

    sceneManager()->setActiveScene("game");
    if (world_) statsTracker_.reset(sampleWorld(*world_), world_->gameTime);
    return true;
}

// spectator = true: pokaz "AI kontra AI" - komputer gra za obie strony, gracz tylko ogląda.
void SettlersApp::startNewGame(bool spectator) {
    const int idx = comboDifficulty_->selectedIdx();
    const Difficulty diff = idx == 0 ? Difficulty::Easy : (idx == 2 ? Difficulty::Hard : Difficulty::Normal);
    newWorld(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()), diff);
    world_->aiEnabled = true;
    world_->aiControlsPlayer = spectator;
    // Mgła wojny w zwykłej grze (w pokazie AI widz ogląda całą mapę; SETTLERS_NOFOG=1 wyłącza - zrzuty, testy).
    world_->fogOfWar = (!spectator && !env::flag("SETTLERS_NOFOG").value_or(false) && !env::isSet("SETTLERS_AUTOPLAY")) ||
                       env::flag("SETTLERS_FOG").value_or(false);   // SETTLERS_FOG=1: mgła także w autoplay (pomiar wydajności)
    spectator_ = spectator;
    gameSpeed_ = spectator ? 4 : 1;
    updateSpeedButton();
    gameStarted_ = true;
    if (spectator) {
        world_->pushMessage("Pokaz: AI kontra AI. Prędkość: [ i ], ESC - menu", MsgKind::Warning);
    }
    enterGame();
}

// Klawisze [ i ]: zmiana prędkości czasu o jeden stopień z listy kSpeeds.
void SettlersApp::changeGameSpeed(int dir) {
    int idx = 0;
    for (int i = 0; i < 5; ++i) {
        if (kSpeeds[i] <= gameSpeed_) idx = i;
    }
    idx = std::clamp(idx + dir, 0, 4);
    gameSpeed_ = kSpeeds[idx];
    updateSpeedButton();
    if (world_) world_->pushMessage("Prędkość gry: x" + std::to_string(gameSpeed_), MsgKind::Info);
}

// Przycisk w pauzie: kolejna prędkość, po najwyższej (x24) wraca do x1.
void SettlersApp::cycleGameSpeed() {
    if (gameSpeed_ >= kSpeeds[std::size(kSpeeds) - 1]) {
        gameSpeed_ = 1;
        updateSpeedButton();
        if (world_) world_->pushMessage("Prędkość gry: x1", MsgKind::Info);
    } else {
        changeGameSpeed(+1);
    }
}

// Aktualizuje napis na przycisku prędkości w menu pauzy.
void SettlersApp::updateSpeedButton() {
    if (btnSpeed_) btnSpeed_->setText("Prędkość: x" + std::to_string(gameSpeed_));
}

// Ukrywa wszystkie okna GUI - każda funkcja show...() zaczyna od czystego ekranu.
void SettlersApp::hideAllWindows() {
    menuWindow_->setVisible(false);
    pauseWindow_->setVisible(false);
    gameOverWindow_->setVisible(false);
    settingsWindow_->setVisible(false);
    controlsWindow_->setVisible(false);
    saveWindow_->setVisible(false);
    loadWindow_->setVisible(false);
    subWindow_ = nullptr;
    barracksWindow_->setVisible(false);
    actionsWindow_->setVisible(false);
    carriersWindow_->setVisible(false);
    statsWindow_->setVisible(false);
    showStats_ = false;
    economyWindow_->setVisible(false);
    showEconomy_ = false;
}

// Menu główne (w tle świat dalej żyje, kamera krąży).
void SettlersApp::showMenu() {
    mode_ = Mode::Menu;
    hideAllWindows();
    menuWindow_->setVisible(true);
    gui_->setActive(menuWindow_->name());
    gui_->enableCursor(true);
    if (world_ && gameStarted_ && !simulationRunning()) {
        gameStarted_ = false;
    }
}

// Rozgrywka: widoczny panel budowy (w pokazie AI - ukryty).
void SettlersApp::enterGame() {
    mode_ = Mode::Game;
    hideAllWindows();
    gui_->enableCursor(true);
}

// Pauza: symulacja stoi, widoczne menu pauzy.
void SettlersApp::showPause() {
    mode_ = Mode::Pause;
    cancelPlacement();
    hideAllWindows();
    pauseWindow_->setVisible(true);
    gui_->setActive(pauseWindow_->name());
}

// Koniec partii: melodia wygranej/przegranej, okno z wynikiem i statystykami.
void SettlersApp::showGameOver() {
    mode_ = Mode::GameOver;
    // Koniec partii: cała mapa odkryta (także po „Oglądaj mapę” / „Graj dalej”).
    world_->revealAllFog();
    minimapFogVersion_ = ~0ull;   // minimapa musi się przeliczyć bez mgły
    fogVersionSent_ = ~0ull;
    cancelPlacement();
    hideAllWindows();
    gameOverWindow_->setVisible(true);
    gui_->setActive(gameOverWindow_->name());
    const bool won = world_->winner == kPlayer;
    if (audio_) {
        audio_->stopMusic(1.0f);
        sfx(won ? "victory" : "defeat", 1.0f);
    }
    gameOverText_->setText(won ? "ZWYCIĘSTWO! Zamek wroga upadł." : "PORAŻKA... Twój zamek został zdobyty.");
    gameOverText_->color_ = won ? Color{0.5f, 1.0f, 0.5f, 1.0f} : Color{1.0f, 0.45f, 0.4f, 1.0f};
    std::ostringstream ss;
    const int minutes = static_cast<int>(world_->gameTime) / 60;
    ss << "Czas: " << minutes << " min   Pokonani wrogowie: " << world_->factions[kPlayer].enemiesKilled
       << "   Straty: " << world_->factions[kPlayer].unitsLost;
    gameOverStats_->setText(ss.str());
    btnGameOverContinue_->setText(won ? "Graj dalej" : "Oglądaj mapę");
    gameStarted_ = false;
}

// Gra po zakończeniu partii: okno końca znika, mgła zostaje odkryta (można oglądać mapę i grać dalej).
void SettlersApp::continueAfterGameOver() {
    if (!world_) return;
    // Mgła zostaje odkryta także po zamknięciu okna końca gry (oglądanie mapy / wolna gra).
    world_->revealAllFog();
    minimapFogVersion_ = ~0ull;
    fogVersionSent_ = ~0ull;
    if (world_->winner != kPlayer) {   // porażka: zamek stracony - tylko oglądanie mapy
        gameOverWindow_->setVisible(false);
        return;
    }
    freePlay_ = true;
    gameStarted_ = true;
    enterGame();
    world_->pushMessage("Wolna gra: wróg pokonany - rozbudowuj osadę dalej (zapis F5 działa)", MsgKind::Good);
}

// GŁÓWNA FUNKCJA KLATKI - wywoływana przez silnik przed renderowaniem sceny.
void SettlersApp::update(float dt, Engine& e) {
    const auto& in = e.input();

    // Pomocnicze (zrzuty ekranu): SETTLERS_HOVERBAR=<n> - po chwili kursor nad n-tym przyciskiem paska budowy
    // (0-8 budynki jak klawisze 1-9, -1 droga).
    static int hoverFrames = 0;
    if (env::isSet("SETTLERS_PLACE") && placing_ && ++hoverFrames >= 30 && hoverFrames % 5 == 0) {
        pushMouseMotion(screenW_ * 0.5f, screenH_ * 0.55f);
    }
    if (const auto hb = env::integer("SETTLERS_HOVERBAR"); hb && ++hoverFrames >= 30 && hoverFrames % 5 == 0) {
        float hx, hy;
        const int n = *hb;
        if (buildBarSlotCenter(n < 0 ? kBarRoad : n, hx, hy)) pushMouseMotion(hx, hy);
    }

    // 1. Rozmiar okna mógł się zmienić (zmiana rozdzielczości, pełny ekran) - przestawiamy okna GUI.
    if (static_cast<int>(renderer_->width()) != lastW_ || static_cast<int>(renderer_->height()) != lastH_) {
        layoutGui();
    }
    screenW_ = static_cast<float>(renderer_->width());
    screenH_ = static_cast<float>(renderer_->height());

    updatePadLayout();

    // 2. Klawisze działające zawsze (pomoc, muzyka, debug) i GUI (kliknięcia w przyciski).
    handleGlobalKeys(e);
    gui_->update(in, *e.getPlatform(), screenW_, screenH_);

    // 3. Logika bieżącego trybu: wejście gracza i krok symulacji.
    updateMode(dt, e, in);

    // 4. Kamera, niebo, dźwięk.
    cam_.update(dt, *camera_);
    if (uiTest_) runUiTestStep();
    updateSky(dt);
    updateParticles(mode_ == Mode::Pause ? 0.0f : dt);   // przed updateAudio - czyta zdarzenia "collapse"
    updateAudio();

    // 5. Interfejs rysowany od nowa w każdej klatce.
    cleanupSelection();
    if (world_ && mode_ != Mode::Menu) statsTracker_.update(world_->gameTime, [this]() { return sampleWorld(*world_); });
    updateContextWindows();
    // Mgła wojny -> renderer (tekstura widoczności tylko po zmianie).
    if (world_) {
        renderer_->setFogOfWar(world_->fogOfWar, -kWorldHalf, -kWorldHalf, 2.0f * kWorldHalf, 0.45f);
        if (world_->fogOfWar && world_->fogVersion() != fogVersionSent_ && !world_->fogTexture().empty()) {
            renderer_->updateFogOfWar(world_->fogTexture());
            fogVersionSent_ = world_->fogVersion();
        }
    }
    {
        PROFILE_SCOPE("gra.HUD");
        drawHud(e, in);
    }
    updateDebugNavMesh(dt);
    if (debugMode_ > 0 && mode_ != Mode::Menu) drawDebug(in);
    gui_->renderGui();
}

// Klawisze działające w każdym trybie: F1 pomoc, M muzyka, F3 tryb debug, F9 zrzut stanu, F5/F8 zapis/wczytanie.
void SettlersApp::handleGlobalKeys(Engine& e) {
    if (e.actionPressed(kActHelp)) {
        toggleHelp(showHelp_, padHelp_, e.input());
        if (showHelp_) showEconomy_ = false;
    }
    if (e.actionPressed(kActEconomy) && mode_ != Mode::Menu) {
        showEconomy_ = !showEconomy_;
        if (showEconomy_) { showHelp_ = false; showStats_ = false; }
    }
    if (e.actionPressed(kActStats) && world_ && mode_ != Mode::Menu) {
        showStats_ = !showStats_;
        if (showStats_) { showHelp_ = false; showEconomy_ = false; }
    }
    if (e.actionPressed(kActMuteMusic)) toggleMusic();
    if (e.actionPressed(kActDebug)) {
        debugMode_ = (debugMode_ + 1) % 3;
        static const char* names[] = {"Debug: wyłączony", "Debug: ścieżki, stany, wejścia (F3)", "Debug: + siatka kolizji (F3)"};
        world_->pushMessage(names[debugMode_], MsgKind::Info);
    }
    if (e.actionPressed(kActDebugDump)) dumpDebug();
    if (!subWindow_) {
        if (e.actionPressed(kActSaveGame) && !spectator_) openSaveBrowser();
        if (e.actionPressed(kActLoadGame)) openLoadBrowser();
    }
}

// Co dzieje się w danym trybie:
//   Menu     - kamera krąży, świat żyje w tle; ESC wraca do gry albo zamyka program,
//   Game     - kamera, wejście gracza, prędkość czasu, gameSpeed_ kroków symulacji; ESC = pauza,
//   Pause    - symulacja stoi; ESC wraca do gry,
//   GameOver - można oglądać mapę, świat dalej się animuje.
// ESC w otwartym oknie Ustawienia/Sterowanie najpierw zamyka to okno.
void SettlersApp::updateMode(float dt, Engine& e, const InputSnapshot& in) {
    const bool escConsumed = subWindow_ && e.actionPressed(kActEsc);
    if (escConsumed) closeSubWindow();
    const bool escPressed = e.actionPressed(kActEsc) && !escConsumed && !subWindow_;

    switch (mode_) {
    case Mode::Menu:
        updateMenuCamera(dt);
        world_->update(dt);
        if (escPressed) {
            if (gameStarted_) enterGame(); else pushQuitEvent();
        }
        break;

    case Mode::Game: {
        const bool wasPlacing = placing_ || roadMode_;   // ESC przy stawianiu budynku/drogi anuluje budowę, a nie pauzuje
        updateCameraInput(dt, e, in);
        handleGameInput(e, in);
        if (e.actionPressed(kActSlower)) changeGameSpeed(-1);
        if (e.actionPressed(kActFaster)) changeGameSpeed(+1);
        advanceSimulation(dt);
        if (autoplaySeconds_ > 0.0f) updateAutoplay();
        if (world_->winner >= 0 && !freePlay_) {
            showGameOver();
        } else if (e.actionPressed(kActEsc) && !wasPlacing) {
            if (showStats_) showStats_ = false;
            else if (showEconomy_) showEconomy_ = false;
            else showPause();
        }
        break;
    }

    case Mode::Pause:
        if (escPressed) enterGame();
        break;

    case Mode::GameOver:
        updateCameraInput(dt, e, in);
        world_->update(dt);
        break;
    }
}

// Czas gry tej klatki (dt x prędkość) dzielony na krótkie kroki symulacji (najwyżej kSimMaxStep), a modele,
// mgła wojny i granice - raz na klatkę (World::present). Wcześniej przy x24 całe World::update (z modelami
// i mgłą) leciało 24 razy na klatkę, a dt obcinane do 0,1 s gubiło czas przy zacięciach.
// Limit kroków na klatkę chroni przed "spiralą śmierci": gdy komputer nie nadąża, gra zwalnia zamiast się zawiesić.
void SettlersApp::advanceSimulation(float dt) {
    constexpr float kSimMaxStep = 0.05f;
    constexpr int kSimMaxSteps = 12;
    const float gameDt = dt * static_cast<float>(gameSpeed_);
    const int steps = std::clamp(static_cast<int>(std::ceil(gameDt / kSimMaxStep)), 1, kSimMaxSteps);
    const float step = std::min(gameDt / static_cast<float>(steps), kSimMaxStep);
    for (int i = 0; i < steps && simulationRunning(); ++i) world_->simulate(step);
    world_->present(dt);
}

// Pora dnia waha się łagodnie między porankiem a popołudniem (bez nocy - to gra strategiczna).
// Kierunek i kolor słońca oraz światło otoczenia bierzemy z modelu nieba (skydome).
namespace {
// Otoczenie w dzień. Model nieba (skydome) daje ok. 0,3 x (0,35; 0,38; 0,45) ~ 0,11 - przy słońcu 2,2
// zbocze odwrócone od słońca miało ~1/7 jasności oświetlonego i wyglądało jak czarny cień.
// Gra RTS potrzebuje czytelnych zboczy, więc otoczenie jest jaśniejsze: niebo chłodne, ziemia ciepła.
const Vec3 kSkyAmbient{0.70f, 0.78f, 0.95f};
const Vec3 kGroundAmbient{0.50f, 0.46f, 0.36f};
float ambientStrengthOverride() {   // SETTLERS_AMBIENT=<siła> - strojenie bez przebudowy
    static const float v = env::number("SETTLERS_AMBIENT").value_or(0.0f);
    return v;
}
constexpr float kAmbientDay = 0.45f;   // 0,35 - wyraźna rzeźba, 0,55 - płaski obraz (zrzuty porównawcze)
} // namespace

// Pora dnia wolno waha się wokół południa (12:30 +- 3 h) - bez nocy, żeby było widać grę; ocean dostaje czas fal.
void SettlersApp::updateSky(float dt) {
    (void)dt;
    const float tod = 12.5f + 3.2f * std::sin(world_->gameTime * 0.004f);
    skyTime_ = (tod - 11.0f) / 0.05f;
    skydome_->setTime(skyTime_);
    ocean_->setTime(world_->gameTime);
    if (sun_) {
        if (auto* light = sun_->getComponent<LightComponent>()) {
            light->direction = skydome_->getSunDirection();   // płynnie, co klatkę
            light->color = skydome_->getSunColor();
            light->intensity = std::max(1.4f, skydome_->getSunIntensity());
        }
    }
    updateShadowRange();
    // Otoczenie hemisferyczne: od nieba kolor z modelu nieba, od ziemi ciepły, ciemniejszy odblask trawy
    // i piasku. Silniejsze niż dawne jednolite otoczenie, bo zbocza odwrócone od słońca (N·L <= 0) widzą
    // głównie niebo - bez tego były płasko ciemne i wyglądały jak cień, także przy wyłączonych cieniach.
    // Pora dnia waha się tylko między porankiem a popołudniem, więc siła jest stała (bez nocy).
    const float amb = ambientStrengthOverride() > 0.0f ? ambientStrengthOverride() : kAmbientDay;
    engine_.getRenderer()->setAmbientStrength(amb);
    engine_.getRenderer()->setAmbientColor(kSkyAmbient.x, kSkyAmbient.y, kSkyAmbient.z);
    engine_.getRenderer()->setAmbientGroundColor(kGroundAmbient.x, kGroundAmbient.y, kGroundAmbient.z);
    engine_.setFogColor(0.62f, 0.72f, 0.86f);
}

// Dopasowuje kaskady cieni do tego, co widzi kamera RTS. Kamera patrzy z góry pod kątem, więc najbliższy
// widoczny teren leży daleko od niej (np. 200 jednostek) - kaskady zaczynamy dopiero tam, a kończymy przy
// górnej krawędzi ekranu. Cała rozdzielczość mapy cieni trafia wtedy w widoczny obszar.
// Wartości są zaokrąglane do 20 jednostek, żeby kaskady nie zmieniały się (i nie migały) przy każdym ruchu.
void SettlersApp::updateShadowRange() {
    if (!camera_) return;
    const float halfFov = radians(camera_->fieldOfViewDegrees * 0.5f);
    const float pitch = radians(cam_.pitch());
    const float height = cam_.distance() * std::sin(pitch);   // wysokość kamery nad punktem skupienia

    // Promień przez dolną krawędź ekranu: kąt pitch + halfFov w dół; głębokość = odległość * cos(halfFov).
    const float nearDepth = height / std::sin(std::min(pitch + halfFov, radians(89.0f))) * std::cos(halfFov);
    // Górna krawędź ekranu: przy płaskiej kamerze widać aż po horyzont - ograniczamy do 900.
    const float upAngle = pitch - halfFov;
    float farDepth = 900.0f;
    if (upAngle > radians(4.0f)) farDepth = std::min(900.0f, height / std::sin(upAngle) * std::cos(halfFov) * 1.1f);

    // Zapas na wzgórza i wysokie budynki (wieża ma ~34 j.), które sięgają bliżej kamery niż płaski teren.
    float start = std::max(0.0f, nearDepth * 0.55f);
    float end = std::max(start + 150.0f, farDepth);
    // Płynnie (bez skoków przy zoomie): zakres podąża za kamerą z lekkim wygładzeniem.
    if (shadowStart_ < 0.0f) {
        shadowStart_ = start;
        shadowEnd_ = end;
    }
    shadowStart_ += (start - shadowStart_) * 0.15f;
    shadowEnd_ += (end - shadowEnd_) * 0.15f;
    engine_.getRenderer()->configureDirectionalShadow(shadowEnd_, shadowStart_, 0.5f);
}

// W menu kamera powoli obraca się wokół punktu na mapie.
void SettlersApp::updateMenuCamera(float dt) {
    cam_.rotate(dt * 4.0f);
}

} // namespace settlers
