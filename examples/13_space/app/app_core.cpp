// Start, pętla klatki, światło słońca, zdarzenia lotu, dźwięk, cele misji.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "app/space_app.h"
#include "camera/camera_component.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/logger.h"
#include "feature/audio/audio_system.h"
#include "feature/gui/debug_lines_overlay.h"
#include "feature/gui/game_settings_window.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"
#include "feature/space/space_sky.h"
#include "physics/physics_debug.h"
#include "render/renderer.h"
#include "scene/scene.h"
#include "core/env.h"

namespace space {

using namespace engine3d;

namespace {
constexpr const char* kSettingsPath = "save/space_settings.json";
constexpr const char* kSfx = "assets/sound/space/";
const Color kInfo{0.75f, 0.88f, 1.0f, 1.0f}, kWarn{1.0f, 0.78f, 0.30f, 1.0f}, kGood{0.5f, 1.0f, 0.6f, 1.0f}, kBad{1.0f, 0.4f, 0.32f, 1.0f};
} // namespace

SpaceApp::SpaceApp() = default;
SpaceApp::~SpaceApp() { planets_.shutdown(); }

// Start gry: okno i silnik, tryby testowe ze zmiennych środowiskowych, scena, światło, modele, efekty, dźwięki,
// wejście i menu. Zwraca false, gdy nie udało się uruchomić silnika.
bool SpaceApp::initialize() {
    if (!engine_.initialize("engine3d: Szlak Orbitalny", 1440, 900)) return false;
    test_ = env::flag("SPACE_TEST").value_or(false);
    // W grze planowanie przelotu w tle; w testach (bez okna i SPACE_TEST) od razu - wynik nie zależy od szybkości komputera.
    autopilot_.asyncPlanning = !test_;
    tutorialTest_ = env::string("SPACE_TEST") == "tutorial";
    if (!test_) settings_.load(kSettingsPath);
    engine_.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 32);
    Renderer* r = engine_.getRenderer();
    r->setClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    engine_.getRenderer()->setLightingEnabled(true);
    engine_.getRenderer()->setShadowsEnabled(true);
    engine_.getRenderer()->setSunHorizonEnabled(false);   // w kosmosie oś Y nie jest "górą"
    engine_.getRenderer()->setFogEnabled(false);

    sky_ = std::make_shared<SpaceSkyFeature>();
    r->addFeature(sky_);
    air_ = std::make_shared<AtmosphereFeature>();
    r->addFeature(air_);
    gui_ = std::make_shared<GuiMgr>();
    gui_->setTextDrawFn([this](const std::string& s, float x, float y, float scale, Color color, float z) {
        engine_.setTextLabel(s, x, y, scale, color, z);
    });
    gui_->setTextMeasureFn([this](const std::string& s, float scale) { return engine_.measureText(s, scale); });
    gui_->setCursorMode(GuiMgr::CursorMode::System);
    r->addFeature(gui_);
    shapes_ = std::make_shared<ShapeOverlay>();
    r->addFeature(shapes_);

    scene_ = engine_.getSceneManager()->activeScene();
    if (!scene_) return false;
    camera_ = scene_->createEntity("camera")->addComponent<CameraComponent>();
    camera_->fieldOfViewDegrees = 55.0f;
    scene_->setActiveCamera(camera_);
    sunLight_ = scene_->createDirectionalLight("sun", {0.0f, -1.0f, 0.0f}, {1.0f, 0.97f, 0.92f}, 3.0f);

    setupInput();
    createModels();
    createEffects();
    planets_.initialize(engine_, *scene_, sim_);
    setupMenus();
    settingsUi_->applyAll(true);
    engine_.getRenderer()->setFogEnabled(false);   // mgłę odległości zastępuje atmosfera (rozpraszanie)

    AudioSystem* a = engine_.getAudio();
    for (const char* s : {"engine", "wind", "stage", "explosion", "beep", "good", "click", "touchdown", "chute"}) {
        a->loadSound(s, std::string(kSfx) + s + ".ogg");
    }
    a->setSoundLimits("engine", 4, 0.0f);
    a->setSoundLimits("wind", 3, 0.0f);

    newGame();
    if (const char* v = env::get("SPACE_CAM")) {
        float yaw, pitch, dist;
        if (std::sscanf(v, "%f,%f,%f", &yaw, &pitch, &dist) == 3) {
            camYaw_ = yaw;
            camPitch_ = pitch;
            camDist_ = camDistTarget_ = dist;
        }
    }
    const float yaw = camYaw_, pitch = camPitch_, dist = camDistTarget_;
    const char* start = env::get("SPACE_START");
    if (start || test_) {
        setMode(Mode::Flight);
        const std::string s = start ? start : "pad";
        if (s == "orbit") sim_.placeInOrbit(kHome, 48000.0, 1);
        if (s == "high") sim_.placeInOrbit(kHome, 320000.0, 1);
        if (s == "polar") sim_.placeInOrbit(kHome, 60000.0, 1, kPi * 0.5);
        if (s == "target") sim_.placeInOrbit(kTarget, 38000.0, 2);
        if (s == "moon") {
            sim_.placeInOrbit(kMoon, 15000.0, 2);
            sim_.targetBody = kMoon;
        }
        // Lądowisko w słońcu: kierunek do gwiazdy widziany z planety, trochę z boku.
        auto sunny = [&](int body) { return normalize(normalize(-sim_.system().absoluteState(body, 0.0).r) + DVec3{0.35, 0.25, 0.4}); };
        if (s == "landing") sim_.placeAbove(kTarget, sunny(kTarget), 900.0, sunny(kTarget) * -35.0, 2);
        // Spadochron (zrzuty ekranu): lądownik 1,5 km nad Modrą, opada, spadochron otwarty.
        if (s == "chute") {
            sim_.placeAbove(kHome, sunny(kHome), 1500.0, sunny(kHome) * -40.0, 2);
            sim_.deployChute();
        }
        // Wejście w atmosferę (nagrzewanie, zrzuty panelu Poszycie): lądownik na granicy atmosfery Modrej, 2,6 km/s, 15° w dół,
        // dnem do przodu - powrót wprost z planety.
        if (s == "entry") {
            const DVec3 d = sunny(kHome), east = normalize(cross(DVec3{0, 1, 0}, d));
            const double a = 15.0 * kPi / 180.0;
            sim_.placeAbove(kHome, d, 33000.0, (east * std::cos(a) - d * std::sin(a)) * 2600.0, 2);
            sim_.controls.sas = SasMode::Retrograde;
        }
        // Ćwiczenie lądowania precyzyjnego: 2,5 km nad terenem, 1,5 km od bazy Rdzy, opadanie z lekkim dryfem w bok.
        if (s == "base") newGame(MissionKind::LandBase);
        if (s == "surface" || s == "moonsurface") {
            const int body = s == "surface" ? kTarget : kMoon;
            sim_.placeAbove(body, sunny(body), 4.0, {}, 2);
            sim_.toggleLegs();
        }
        if (s == "inner") newGame(MissionKind::LandInner);
        if (s == "ash") newGame(MissionKind::LandInnerMoon);
        if (s == "innersurface" || s == "ashsurface" || s == "sparksurface" || s == "icesurface") {
            const int body = s == "innersurface" ? kInner : s == "ashsurface" ? kInnerMoon : s == "sparksurface" ? kSpark : kIce;
            // Najrówniejsze miejsce w okolicy - szczelina lawy albo krater to kiepskie lądowisko.
            const PlanetTerrain& terr = sim_.terrain(body);
            DVec3 best = sunny(body);
            double flat = -1.0;
            for (int i = 0; i < 400; ++i) {
                const DVec3 d = normalize(sunny(body) + DVec3{std::sin(i * 1.7), std::sin(i * 2.9), std::sin(i * 4.3)} * 0.05);
                const double score = std::min(dot(terr.normal(d, 6.0), d), dot(terr.normal(d, 25.0), d));
                if (score > flat) {
                    flat = score;
                    best = d;
                }
            }
            sim_.placeAbove(body, best, 4.0, {}, 2);
            sim_.toggleLegs();
        }
        if (s == "spark" || s == "giant" || s == "ice") {   // orbita wokół nowych planet (zrzuty ekranu)
            const int body = s == "spark" ? kSpark : s == "giant" ? kGiant : kIce;
            sim_.placeInOrbit(body, s == "giant" ? 90000.0 : 30000.0, 2);
            sim_.targetBody = body;
        }
        if (s == "assistspark") newGame(MissionKind::AssistSpark);
        if (s == "assistice") newGame(MissionKind::AssistIce);
        if (s == "lagrange") newGame(MissionKind::Lagrange);
        if (s == "dock") newGame(MissionKind::Docking);
        if (s == "return") newGame(MissionKind::ReturnFromTarget);
        if (s == "home") newGame(MissionKind::LandHome);
        if (s == "sky") sim_.placeAbove(kHome, normalize(sim_.terrain(kHome).launchDir() + DVec3{0.0, 0.06, 0.02}), 9000.0, {}, 1);
        sim_.events().clear();
        mode_ = Mode::Menu;   // cele spełnione z góry (start z orbity) - bez komunikatów
        updateL1Hold();
    updateObjectives();
        mode_ = Mode::Flight;
    } else {
        setMode(Mode::Menu);
    }
    if (env::isSet("SPACE_CAM")) {
        camYaw_ = yaw;
        camPitch_ = pitch;
        camDist_ = camDistTarget_ = dist;
    }
    if (tutorialTest_ || (start && std::string(start) == "tutorial")) newGame(MissionKind::Tutorial);
    if (env::flag("SPACE_AUTO").value_or(false))
        autopilot_.start(start && std::string(start) == "dock" ? AutoTask::Dock : mission_ == MissionKind::Lagrange ? AutoTask::Lagrange : AutoTask::Mission);
    if (env::flag("SPACE_HELP").value_or(false)) showHelp_ = true;
    if (mode_ == Mode::Menu && env::isSet("SPACE_MENU")) {   // SPACE_MENU=exercises - od razu podmenu ćwiczeń (zrzuty ekranu)
        menuWindow_->setVisible(false);
        exercisesWindow_->setVisible(true);
    }
    if (env::flag("SPACE_NOHUD").value_or(false)) showHud_ = false;
    if (env::flag("SPACE_MAP").value_or(false)) {
        map_ = true;
        openMap();
        if (const double km = env::number("SPACE_MAP").value_or(0.0f); km > 1.0) mapDist_ = mapDistTarget_ = km * 1000.0;   // oddalenie (zrzuty ekranu)
        if (sim_.landed()) {
        } else if (env::flag("SPACE_ASSIST").value_or(false)) {
            planAssist();   // zrzuty ekranu: plan z asystą (wynik po kilku sekundach)
        } else {
            planTransfer();
        }
    }
    if (env::flag("SPACE_DEBUG").value_or(false)) showDebug_ = true;
    if (const auto v = env::number("SPACE_SPEED")) autoSpeed_ = *v;
    if (test_) autoSpeed_ = 1.0f;   // najpierw lot ręczny w zwykłym tempie (app_tests.cpp), potem misja autopilota
    LOG_INFO("13_space: {} cial niebieskich, Modra R={:.0f} km, zapas dv {:.0f} m/s", sim_.system().count(),
             sim_.system().body(kHome).radius / 1000.0, sim_.vessel().totalDeltaV());
    return true;
}

// Główna pętla: silnik woła update co klatkę aż do wyjścia; na końcu zatrzymujemy wątki budujące kafle planet.
void SpaceApp::run() {
    engine_.onUpdate = [this](float dt, Engine&) { update(dt); };
    engine_.run();
    planets_.shutdown();
}

// Komunikat na HUD. Ten sam tekst co ostatni nie dubluje się - tylko odświeża czas wyświetlania.
void SpaceApp::message(const std::string& text, const Color& color) {
    if (!messages_.empty() && messages_.back().text == text) {
        messages_.back().time = 5.0f;
        return;
    }
    messages_.push_back({text, color, 5.0f});
    if (messages_.size() > 4) messages_.erase(messages_.begin());
}

// Jedna klatka gry: wejście, krok symulacji lotu (z przyspieszeniem czasu), autopilot, zdarzenia lotu,
// kamera, modele, efekty, HUD i mapa. dt ograniczamy do 0,1 s, żeby przycięcie okna nie "wystrzeliło" fizyki.
void SpaceApp::update(float dt) {
    dt = std::min(dt, 0.1f);
    // Testy (SPACE_TEST): stały krok 1/60 s na klatkę. Klawisze wstrzykiwane są według numerów klatek ("D od 402 do 470"),
    // więc z prawdziwym czasem klatki ruch sterem i czas lotu zależały od FPS i testy losowo nie przechodziły.
    if (test_) dt = physics::PhysicsWorld::kFixedStep;
    clock_ += dt;
    frameDt_ = dt;
    screenW_ = static_cast<float>(engine_.getRenderer()->width());
    screenH_ = static_cast<float>(engine_.getRenderer()->height());
    const InputSnapshot& mouse = engine_.input();
    const bool anyPressed = engine_.mousePressed(0) || engine_.mousePressed(1) || engine_.mousePressed(2);
    const bool anyDown = engine_.mouseDown(0) || engine_.mouseDown(1) || engine_.mouseDown(2);
    mouseDX_ = anyPressed ? 0.0f : static_cast<float>(mouse.mouseX - lastMouseX_);
    mouseDY_ = anyPressed ? 0.0f : static_cast<float>(mouse.mouseY - lastMouseY_);
    lastMouseX_ = mouse.mouseX;
    lastMouseY_ = mouse.mouseY;
    // Przeciąganie obraca kamerę tylko wtedy, gdy zaczęło się poza przyciskami (mouseOverUi_ z poprzedniej klatki).
    if (anyPressed) {
        dragging_ = !mouseOverUi_ && !gui_->isPointerOverGui();
        dragDistance_ = 0.0f;
    }
    dragDistance_ += std::abs(mouseDX_) + std::abs(mouseDY_);
    ui_ = std::clamp(screenH_ / 900.0f, 0.7f, 2.2f);
    repeatTimer_ -= dt;
    gui_->update(engine_.input(), *engine_.getPlatform(), screenW_, screenH_);
    shapes_->begin(screenW_, screenH_);
    mouseClicked_ = engine_.mousePressed(0) && !gui_->isPointerOverGui();
    if (engine_.mousePressed(0)) {
        pressX_ = mouseClicked_ ? static_cast<float>(mouse.mouseX) : -1.0f;
        pressY_ = mouseClicked_ ? static_cast<float>(mouse.mouseY) : -1.0f;
    }
    mouseOverUi_ = gui_->isPointerOverGui();
    layoutMenus();

    if (engine_.keyPressed(SDL_SCANCODE_H)) showHelp_ = !showHelp_;
    if (engine_.keyPressed(SDL_SCANCODE_ESCAPE)) {
        if (map_) map_ = false;
        else if (mode_ == Mode::Flight) setMode(Mode::Paused);
        else if (mode_ == Mode::Paused) setMode(Mode::Flight);
        else if (mode_ == Mode::Menu && exercisesWindow_->isVisible()) setMode(Mode::Menu);   // z podmenu ćwiczeń do menu głównego
    }
    if (mode_ == Mode::Flight) {
        handleFlightInput(dt);
        // Tryb testu leci szybciej: kilka kroków symulacji na klatkę.
        const int steps = std::max(1, static_cast<int>(autoSpeed_));
        for (int i = 0; i < steps; ++i) {
            autopilot_.update(dt);
            sim_.update(dt);
        }
    }
    // Efemeryda planet: liczona w tle z wyprzedzeniem 60 dni, żeby daleka prognoza (lot do Szronu) nie czekała na nią w klatce.
    sim_.system().prefetch(sim_.time() + 60.0 * 86400.0);
    processEvents();
    pollAssist();
    pollPlan();
    trackFlybys();
    updateObjectives();
    updateCamera(dt);
    updateMap(dt);
    // Kliknięcie (puszczenie bez przeciągania) zapamiętane przed wyzerowaniem dragging_ - mapa sprawdza je dopiero przy rysowaniu
    // (drawHud niżej); wcześniej w tej klatce dragging_ było już false i klik na torze nie dodawał manewru.
    mapClick_ = engine_.mouseReleased(0) && dragging_ && dragDistance_ <= 6.0f;
    if (!anyDown) dragging_ = false;
    updateSun();
    planets_.update(view_);
    planets_.applyAtmosphere(*air_, view_);
    updateEffects(dt);
    syncModels();
    updateAudio(dt);
    landingShown_ = sim_.landed() ? landingShown_ - dt : 0.0f;
    if (mode_ == Mode::Flight) updateTutorial(dt);   // tabliczka znika po chwili albo przy starcie
    for (size_t i = 0; i < messages_.size();) {
        messages_[i].time -= dt;
        if (messages_[i].time <= 0.0f) messages_.erase(messages_.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    drawHud();
    if (showDebug_ && mode_ != Mode::Menu && !map_) {
        std::vector<physics::DebugLine> lines;
        physics::DebugDrawOptions o;
        o.velocities = true;
        physics::buildDebugLines(sim_.physics(), o, lines);
        drawDebugLines3D(*gui_, *camera_, screenW_, screenH_, lines, 1.5f);
        char b[160];
        std::snprintf(b, sizeof(b), "ciała %d  kafle kolizji %d  kafle widoczne %d  w kolejce %d  %s", sim_.physics().bodyCount(), sim_.colliderTiles(),
                      planets_.visibleTiles(), planets_.pending(), sim_.mode() == MotionMode::Surface ? "bańka przy ziemi" : "bańka spada swobodnie");
        textCentered(b, screenW_ * 0.5f, 34 * ui_, 18.0f, kWarn);
    }
    gui_->renderGui();
    if (tutorialTest_) runTutorialTest();
    else if (test_) runTestStep();
}

// Słońce: kierunek z położenia gwiazdy, barwa z grubości powietrza, cień planety.
void SpaceApp::updateSun() {
    const OrbitState ref = sim_.system().absoluteState(sim_.refBody(), sim_.time());
    const DVec3 ship = view_.eyeBody;
    const DVec3 toSun = -(ref.r + ship);
    const double dist = length(toSun);
    const DVec3 dir = toSun / dist;
    const Vec3 d = toFloat(dir);
    sky_->setSun(d, static_cast<float>(std::max(0.012, sim_.system().body(kStar).radius / dist)));
    sky_->setStarBrightness(1.0f);
    air_->setSun(d, 22.0f);
    air_->setExposure(0.8f);

    const CelestialBody& b = sim_.ref();
    const double r = length(ship), alt = std::max(0.0, r - b.radius);
    const double sinEl = dot(ship / r, dir);
    Vec3 color{1.0f, 0.97f, 0.92f};
    // Bliżej gwiazdy jest jaśniej, dalej ciemniej (słabiej niż naprawdę - oko się przyzwyczaja; przy Szronie i tak widać teren).
    float day = 1.0f, intensity = 3.4f * static_cast<float>(std::clamp(std::sqrt(sim_.system().body(kHome).orbitRadius / dist), 0.55, 1.3));
    if (b.terrain != TerrainKind::None) {
        // Cień planety: punkt za planetą, bliżej osi cienia niż promień.
        const double along = dot(ship, dir);
        const double off = length(ship - dir * along);
        const double shadow = along < 0.0 ? std::clamp((off - b.radius * 0.995) / (b.radius * 0.012), 0.0, 1.0) : 1.0;
        intensity *= static_cast<float>(shadow);
        if (b.atmosphere.height > 0.0 && alt < b.atmosphere.height) {
            // Im niżej słońce, tym dłuższa droga w powietrzu - światło słabsze i bardziej czerwone.
            const double rel = b.atmosphere.seaDensity / 1.2 * std::exp(-alt / b.atmosphere.scaleHeight);
            const double air = rel / std::max(0.045, sinEl + 0.03);
            color = {color.x * std::exp(-0.05f * static_cast<float>(air)), color.y * std::exp(-0.11f * static_cast<float>(air)),
                     color.z * std::exp(-0.24f * static_cast<float>(air))};
            day = static_cast<float>(std::clamp((sinEl + 0.12) / 0.3, 0.0, 1.0));
        } else {
            day = static_cast<float>(std::clamp((sinEl + 0.05) / 0.2, 0.0, 1.0));
        }
    }
    auto* l = sunLight_->getComponent<LightComponent>();
    l->direction = d;   // konwencja silnika: kierunek DO światła
    l->color = color;
    l->intensity = intensity;
    // Otoczenie: w kosmosie prawie ciemno (światło odbite od planety), w dziennej atmosferze - światło nieba.
    const float air = b.atmosphere.height > 0.0 ? static_cast<float>(std::exp(-alt / (b.atmosphere.scaleHeight * 1.6)) * std::min(1.0, b.atmosphere.seaDensity * 2.0 + 0.35)) : 0.0f;
    engine_.getRenderer()->setAmbientStrength(0.06f + (0.05f + 0.30f * air) * day);
    const Vec3 skyColor = b.terrain == TerrainKind::Rust ? Vec3{0.95f, 0.75f, 0.6f} : b.terrain == TerrainKind::Storm ? Vec3{0.5f, 0.85f, 0.85f} : Vec3{0.65f, 0.8f, 1.0f};
    const Vec3 amb = lerp(Vec3{0.75f, 0.8f, 0.9f}, skyColor, air);
    engine_.getRenderer()->setAmbientColor(amb.x, amb.y, amb.z);
    engine_.getRenderer()->setAmbientGroundColor(amb.x * 0.92f, amb.y * 0.92f, amb.z * 0.92f);
}

// Zdarzenia zgłoszone przez symulację w tym kroku (zapłon, odłączenie stopnia, lądowanie, katastrofa...)
// zamieniamy na komunikaty, dźwięki i efekty cząsteczkowe - symulacja sama nie zna grafiki ani audio.
void SpaceApp::processEvents() {
    AudioSystem* a = engine_.getAudio();
    auto burst = [&](const char* emitter, int n, const Vec3& p) {
        if (auto* e = effects_.findEmitter(emitter)) e->burst(n, p);
    };
    for (const FlightEvent& e : sim_.events()) {
        switch (e.type) {
        case FlightEventType::Info: message(e.text, kInfo); break;
        case FlightEventType::Good:
            message(e.text, kGood);
            a->play("good", 0.5f);
            break;
        case FlightEventType::Warning:
            message(e.text, kWarn);
            a->play("beep", 0.4f);
            break;
        case FlightEventType::Stage:
            message(e.text, kInfo);
            a->play("stage", 0.9f);
            burst("puff", 70, e.position);
            burst("sparks", 30, e.position);
            break;
        case FlightEventType::Liftoff: message(e.text, kGood); break;
        case FlightEventType::ClampRelease:
            a->play("stage", 0.6f);
            burst("puff", 40, e.position);
            break;
        case FlightEventType::Touchdown:
            if (!e.text.empty()) {
                message(e.text, kGood);
                if (e.text.rfind("Lądowanie", 0) == 0 || e.text.rfind("Wodowanie", 0) == 0) reportLanding();
            }
            a->play("touchdown", std::clamp(e.strength * 0.25f, 0.2f, 1.0f));
            if (e.text.rfind("Wodowanie", 0) == 0) burst("steam", 90, e.position);   // rozbryzg
            else burst("dust", 20, e.position);
            break;
        case FlightEventType::Docked:
            message(e.text, kGood);
            a->play("touchdown", 0.9f, 0.0f, 0.55f);   // metaliczny stuk zaczepów
            a->play("good", 0.5f);
            break;
        case FlightEventType::Crash:
            message(e.text, kBad);
            a->play("explosion", 1.0f);
            explosion(e.position);
            break;
        case FlightEventType::SoiChange:
            message(e.text, kInfo);
            a->play("beep", 0.3f);
            pathTimer_ = 0.0f;
            break;
        case FlightEventType::LegsDeployed:
            message(e.text, kInfo);
            a->play("stage", 0.3f, 0.0f, 1.5f);
            break;
        case FlightEventType::Chute:
            message(e.text, kInfo);
            a->play("chute", 0.8f);
            break;
        }
        if (test_ || env::flag("SPACE_AUTO").value_or(false)) {
            if (!e.text.empty()) LOG_INFO("[lot] t={:.0f} {}", sim_.time(), e.text);
        }
    }
    sim_.events().clear();
}

// Silnik i wiatr: krótkie próbki z łagodnym początkiem i końcem, puszczane na zakładkę - ciągły dźwięk o zmiennej głośności.
void SpaceApp::updateAudio(float dt) {
    AudioSystem* a = engine_.getAudio();
    engineSoundTimer_ -= dt;
    rcsSoundTimer_ -= dt;
    windTimer_ -= dt;
    if (mode_ != Mode::Flight || sim_.onRails()) return;
    // Silniczki manewrowe: krótkie, wysokie syknięcia.
    if (length(sim_.controls.translation) > 0.01f && rcsSoundTimer_ <= 0.0f) {
        rcsSoundTimer_ = 0.32f;
        a->play("wind", 0.22f, 0.0f, 2.3f);
    }
    const float air = static_cast<float>(std::clamp(sim_.pressure() * 1.5, 0.0, 1.0));
    if (thrustShown_ > 0.03f && engineSoundTimer_ <= 0.0f) {
        engineSoundTimer_ = 0.85f;
        const float size = sim_.vessel().activeStage() == 0 ? 1.0f : 0.6f;
        // W próżni słychać tylko drgania kadłuba - cicho i nisko.
        a->play("engine", (0.18f + 0.7f * air) * (0.35f + 0.65f * thrustShown_) * size, 0.0f, 0.72f + 0.28f * air + (1.0f - size) * 0.25f);
    }
    const float q = static_cast<float>(std::min(1.0, sim_.dynamicPressure() / 12000.0));
    if (q > 0.03f && windTimer_ <= 0.0f) {
        windTimer_ = 1.3f;
        a->play("wind", q * 0.5f, 0.0f, 0.8f + q * 0.4f);
    }
}

} // namespace space
