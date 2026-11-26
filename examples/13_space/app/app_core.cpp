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

namespace space {

using namespace engine3d;

namespace {
constexpr const char* kSettingsPath = "save/space_settings.json";
constexpr const char* kSfx = "assets/sound/space/";
const Color kInfo{0.75f, 0.88f, 1.0f, 1.0f}, kWarn{1.0f, 0.78f, 0.30f, 1.0f}, kGood{0.5f, 1.0f, 0.6f, 1.0f}, kBad{1.0f, 0.4f, 0.32f, 1.0f};
} // namespace

SpaceApp::SpaceApp() = default;
SpaceApp::~SpaceApp() { planets_.shutdown(); }

bool SpaceApp::initialize() {
    if (!engine_.initialize("engine3d: Szlak Orbitalny", 1440, 900)) return false;
    test_ = std::getenv("SPACE_TEST") != nullptr;
    if (!test_) settings_.load(kSettingsPath);
    engine_.loadFont("ui", "assets/fonts/LiberationSerif-Regular.ttf", 32);
    Renderer* r = engine_.getRenderer();
    r->setClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    engine_.setLightingEnabled(true);
    engine_.setShadowsEnabled(true);
    engine_.getRenderer()->setSunHorizonEnabled(false);   // w kosmosie oś Y nie jest "górą"
    engine_.setFogEnabled(false);

    sky_ = std::make_shared<SpaceSkyFeature>();
    r->addFeature(sky_);
    air_ = std::make_shared<AtmosphereFeature>();
    r->addFeature(air_);
    gui_ = std::make_shared<GuiMgr>();
    gui_->setTextDrawFn([this](const std::string& s, float x, float y, float scale, Color color, float z) {
        engine_.setTextLabel(s, "ui", x, y, scale, color, z);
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
    engine_.setFogEnabled(false);   // mgłę odległości zastępuje atmosfera (rozpraszanie)

    AudioSystem* a = engine_.getAudio();
    for (const char* s : {"engine", "wind", "stage", "explosion", "beep", "good", "click", "touchdown", "chute"}) {
        a->loadSound(s, std::string(kSfx) + s + ".ogg");
    }
    a->setSoundLimits("engine", 4, 0.0f);
    a->setSoundLimits("wind", 3, 0.0f);

    newGame();
    if (const char* v = std::getenv("SPACE_CAM")) {
        float yaw, pitch, dist;
        if (std::sscanf(v, "%f,%f,%f", &yaw, &pitch, &dist) == 3) {
            camYaw_ = yaw;
            camPitch_ = pitch;
            camDist_ = camDistTarget_ = dist;
        }
    }
    const float yaw = camYaw_, pitch = camPitch_, dist = camDistTarget_;
    const char* start = std::getenv("SPACE_START");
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
        if (s == "surface" || s == "moonsurface") {
            const int body = s == "surface" ? kTarget : kMoon;
            sim_.placeAbove(body, sunny(body), 4.0, {}, 2);
            sim_.toggleLegs();
        }
        if (s == "inner") newGame(MissionKind::LandInner);
        if (s == "ash") newGame(MissionKind::LandInnerMoon);
        if (s == "innersurface" || s == "ashsurface") {
            const int body = s == "innersurface" ? kInner : kInnerMoon;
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
        if (s == "dock") newGame(MissionKind::Docking);
        if (s == "return") newGame(MissionKind::ReturnFromTarget);
        if (s == "home") newGame(MissionKind::LandHome);
        if (s == "sky") sim_.placeAbove(kHome, normalize(sim_.terrain(kHome).launchDir() + DVec3{0.0, 0.06, 0.02}), 9000.0, {}, 1);
        sim_.events().clear();
        mode_ = Mode::Menu;   // cele spełnione z góry (start z orbity) - bez komunikatów
        updateObjectives();
        mode_ = Mode::Flight;
    } else {
        setMode(Mode::Menu);
    }
    if (std::getenv("SPACE_CAM")) {
        camYaw_ = yaw;
        camPitch_ = pitch;
        camDist_ = camDistTarget_ = dist;
    }
    if (std::getenv("SPACE_AUTO")) autopilot_.start(start && std::string(start) == "dock" ? AutoTask::Dock : AutoTask::Mission);
    if (std::getenv("SPACE_HELP")) showHelp_ = true;
    if (std::getenv("SPACE_NOHUD")) showHud_ = false;
    if (std::getenv("SPACE_MAP")) {
        map_ = true;
        openMap();
        if (const double km = std::atof(std::getenv("SPACE_MAP")); km > 1.0) mapDist_ = mapDistTarget_ = km * 1000.0;   // oddalenie (zrzuty ekranu)
        if (!sim_.landed()) planTransfer();
    }
    if (std::getenv("SPACE_DEBUG")) showDebug_ = true;
    if (const char* v = std::getenv("SPACE_SPEED")) autoSpeed_ = static_cast<float>(std::atof(v));
    if (test_) autoSpeed_ = 1.0f;   // najpierw lot ręczny w zwykłym tempie (app_tests.cpp), potem misja autopilota
    LOG_INFO("13_space: {} cial niebieskich, Modra R={:.0f} km, zapas dv {:.0f} m/s", sim_.system().count(),
             sim_.system().body(kHome).radius / 1000.0, sim_.vessel().totalDeltaV());
    return true;
}

void SpaceApp::run() {
    engine_.onUpdate = [this](float dt, Engine&) { update(dt); };
    engine_.run();
    planets_.shutdown();
}

namespace {
// Odmiana nazw do celów misji: kurs na (kogo? co?), orbita (kogo? czego?), lądowanie na (kim? czym?).
struct BodyNames {
    const char *to, *of, *on;
};
const BodyNames& bodyNames(int body) {
    static const BodyNames names[] = {{"Zorzę", "Zorzy", "Zorzy"}, {"Modrą", "Modrej", "Modrej"}, {"Perłę", "Perły", "Perle"},
                                      {"Rdzę", "Rdzy", "Rdzy"},    {"Żar", "Żaru", "Żarze"},      {"Popiół", "Popiołu", "Popiele"}};
    return names[body];
}
} // namespace

void SpaceApp::newGame(MissionKind mission) {
    autopilot_.stop();
    sim_.resetToPad();
    missionTarget_ = mission == MissionKind::FullInner || mission == MissionKind::LandInner || mission == MissionKind::LandInnerMoon ? kInner : kTarget;
    missionMoon_ = missionTarget_ == kInner ? kInnerMoon : kMoon;
    sim_.targetBody = missionTarget_;
    const BodyNames &name = bodyNames(missionTarget_), &moonName = bodyNames(missionMoon_);
    const Objective liftoff{Goal::Liftoff, "Start z wyrzutni"}, homeOrbit{Goal::HomeOrbit, "Orbita Modrej"}, course{Goal::CourseTarget, std::string("Kurs na ") + name.to},
        orbit{Goal::TargetOrbit, std::string("Orbita ") + name.of}, landing{Goal::TargetLanding, std::string("Lądowanie na ") + name.on},
        back{Goal::TargetLiftoff, std::string("Start z ") + name.of}, courseHome{Goal::CourseHome, "Kurs na Modrą"}, home{Goal::HomeLanding, "Lądowanie na Modrej"},
        moon{Goal::MoonLanding, std::string("Lądowanie na ") + moonName.on};
    const Objective undock{Goal::Undock, "Stopień 2 zostaje na orbicie"}, dock{Goal::Dock, "Cumowanie do stopnia 2"};
    Objective extraMoon = moon;
    extraMoon.text = "Dodatkowo: " + sim_.system().body(missionMoon_).name;
    extraMoon.optional = true;
    switch (mission) {
    case MissionKind::Full:
    case MissionKind::FullInner: objectives_ = {liftoff, homeOrbit, course, orbit, landing, back, courseHome, home, extraMoon}; break;
    case MissionKind::FromOrbit:
        objectives_ = {course, orbit, landing, back, courseHome, home, extraMoon};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        break;
    case MissionKind::ReturnFromTarget: {
        objectives_ = {back, courseHome, home};
        const DVec3 d = normalize(normalize(-sim_.system().absoluteState(kTarget, 0.0).r) + DVec3{0.35, 0.25, 0.4});
        sim_.placeAbove(kTarget, d, 4.0, {}, kLanderStage);
        sim_.toggleLegs();
        sim_.vessel().setFuel(kLanderStage, 1600.0);   // mniej więcej tyle zostaje po lądowaniu
        sim_.targetBody = kHome;
        break;
    }
    case MissionKind::LandTarget:
    case MissionKind::LandInner:
        objectives_ = {landing};
        sim_.placeInOrbit(missionTarget_, missionTarget_ == kInner ? 25000.0 : 38000.0, kLanderStage);
        break;
    case MissionKind::LandMoon:
    case MissionKind::LandInnerMoon:
        objectives_ = {moon};
        sim_.placeInOrbit(missionMoon_, missionMoon_ == kInnerMoon ? 9500.0 : 15000.0, kLanderStage);
        sim_.targetBody = missionMoon_;
        break;
    case MissionKind::LandHome:
        objectives_ = {home};
        sim_.placeInOrbit(kHome, 48000.0, kLanderStage);
        sim_.targetBody = kHome;
        break;
    case MissionKind::PolarOrbit:
        goalInclination_ = 90.0;
        targetInclination_ = 90.0;
        objectives_ = {liftoff, {Goal::Inclination, "Orbita biegunowa (nachylenie 90°)"}};
        break;
    case MissionKind::PlaneChange:
        goalInclination_ = 30.0;
        targetInclination_ = 30.0;
        objectives_ = {{Goal::Inclination, "Orbita o nachyleniu 30°"}};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        sim_.targetBody = kHome;
        break;
    case MissionKind::Docking:
        objectives_ = {dock};
        sim_.placeForDocking(kTarget, 38000.0, 250.0);
        sim_.targetBody = kHome;
        break;
    }
    // Wybór z menu: drugi stopień czeka na orbicie - dochodzą dwa cele (można je pominąć, odrzucając stopień po staremu).
    if (keepStage_ && objectives_.size() > 3 && mission != MissionKind::ReturnFromTarget) {
        for (size_t i = 0; i < objectives_.size(); ++i) {
            if (objectives_[i].goal == Goal::TargetLanding) objectives_.insert(objectives_.begin() + static_cast<std::ptrdiff_t>(i++), undock);
            else if (objectives_[i].goal == Goal::TargetLiftoff) objectives_.insert(objectives_.begin() + static_cast<std::ptrdiff_t>(++i), dock);
        }
    }
    dockingMode_ = mission == MissionKind::Docking;
    if (dockingMode_) {
        sim_.controls.sas = SasMode::Dock;
        sim_.controls.relative = true;
    }
    autopilot_.keepStage = keepStage_;
    stageApproach_ = {};
    sim_.events().clear();
    missionComplete_ = false;
    messages_.clear();
    camYaw_ = 2.2f;
    camPitch_ = 0.12f;
    camDist_ = camDistTarget_ = 62.0f;
    camUp_ = toFloat(sim_.up());
    legsShown_ = chuteShown_ = thrustShown_ = 0.0f;
    pathTimer_ = 0.0f;
    map_ = false;
    mapAutoFocus_ = true;
    mapPan_ = mapFocusOffset_ = {};
}

void SpaceApp::message(const std::string& text, const Color& color) {
    if (!messages_.empty() && messages_.back().text == text) {
        messages_.back().time = 5.0f;
        return;
    }
    messages_.push_back({text, color, 5.0f});
    if (messages_.size() > 4) messages_.erase(messages_.begin());
}

void SpaceApp::update(float dt) {
    dt = std::min(dt, 0.1f);
    clock_ += dt;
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
    mouseOverUi_ = gui_->isPointerOverGui();
    layoutMenus();

    if (engine_.keyPressed(SDL_SCANCODE_H)) showHelp_ = !showHelp_;
    if (engine_.keyPressed(SDL_SCANCODE_ESCAPE)) {
        if (map_) map_ = false;
        else if (mode_ == Mode::Flight) setMode(Mode::Paused);
        else if (mode_ == Mode::Paused) setMode(Mode::Flight);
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
    processEvents();
    updateObjectives();
    updateCamera(dt);
    updateMap(dt);
    if (!anyDown) dragging_ = false;
    updateSun();
    planets_.update(view_);
    planets_.applyAtmosphere(*air_, view_);
    updateEffects(dt);
    syncModels();
    updateAudio(dt);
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
    if (test_) runTestStep();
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
    // Bliżej gwiazdy jest jaśniej (trochę mniej niż naprawdę - oko się przyzwyczaja).
    float day = 1.0f, intensity = 3.4f * static_cast<float>(std::clamp(std::sqrt(sim_.system().body(kHome).orbitRadius / dist), 1.0, 1.3));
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
    engine_.setAmbientStrength(0.06f + (0.05f + 0.30f * air) * day);
    const Vec3 skyColor = b.terrain == TerrainKind::Rust ? Vec3{0.95f, 0.75f, 0.6f} : Vec3{0.65f, 0.8f, 1.0f};
    const Vec3 amb = lerp(Vec3{0.75f, 0.8f, 0.9f}, skyColor, air);
    engine_.setAmbientColor(amb.x, amb.y, amb.z);
    engine_.setAmbientGroundColor(amb.x * 0.92f, amb.y * 0.92f, amb.z * 0.92f);
}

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
            if (!e.text.empty()) message(e.text, kGood);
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
        if (test_ || std::getenv("SPACE_AUTO")) {
            if (!e.text.empty()) LOG_INFO("[lot] t={:.0f} {}", sim_.time(), e.text);
        }
    }
    sim_.events().clear();
}

// Czy cel jest spełniony w tej chwili? orbit - zamknięta orbita ponad atmosferą i górami.
bool SpaceApp::goalReached(Goal g, bool orbit) const {
    const int ref = sim_.refBody();
    const auto onCourse = [&](int body) {
        return ref == body || (sim_.targetBody == body && approachTarget_ == body && sim_.nodes.empty() && approach_.valid && approach_.distance < sim_.system().body(body).soi);
    };
    switch (g) {
    case Goal::Liftoff: return sim_.launched();
    case Goal::HomeOrbit: return ref == kHome && orbit;
    case Goal::CourseTarget: return onCourse(missionTarget_);
    case Goal::TargetOrbit: return ref == missionTarget_ && orbit;
    case Goal::TargetLanding: return ref == missionTarget_ && sim_.landed();
    case Goal::TargetLiftoff: return ref == missionTarget_ && !sim_.landed() && sim_.heightAboveGround() > 300.0;
    case Goal::CourseHome: return onCourse(kHome) && ref != missionTarget_;
    case Goal::HomeLanding: return ref == kHome && sim_.landed() && sim_.launched();
    case Goal::Undock: return sim_.parked().exists && sim_.parked().body == missionTarget_;
    case Goal::Dock: return !sim_.parked().exists && sim_.vessel().activeStage() == kOrbiterStage;
    case Goal::Inclination:
        return ref == kHome && orbit && std::abs(computeElements(sim_.state(), sim_.ref().mu).inclination * 180.0 / kPi - goalInclination_) < 2.0;
    case Goal::MoonLanding: return ref == missionMoon_ && sim_.landed();
    }
    return false;
}

void SpaceApp::updateObjectives() {
    if (objectives_.empty() || sim_.destroyed()) return;
    const OrbitElements el = computeElements(sim_.state(), sim_.ref().mu);
    const CelestialBody& b = sim_.ref();
    const bool orbit = el.closed() && el.periapsis > b.radius + std::max(b.atmosphere.height, b.maxTerrain) && el.apoapsis < b.soi;
    // Cele główne odhaczamy po kolei ("lądowanie na Modrej" liczy się dopiero po wizycie na Rdzy). Etapy pośrednie można pominąć,
    // np. wylądować bez wchodzenia na orbitę. Cele dodatkowe nie czekają na nic.
    const auto skippable = [&objectives = objectives_](const Objective& o) {
        return o.optional || o.goal == Goal::Undock || (o.goal == Goal::Dock && objectives.size() > 1) || o.goal == Goal::HomeOrbit || o.goal == Goal::CourseTarget || o.goal == Goal::TargetOrbit || o.goal == Goal::CourseHome;
    };
    bool blocked = false;
    for (Objective& o : objectives_) {
        if (!o.done && (!blocked || o.optional) && goalReached(o.goal, orbit)) {
            o.done = true;
            if (mode_ == Mode::Flight) {
                message("Cel osiągnięty: " + o.text, kGood);
                engine_.getAudio()->play("good", 0.7f);
            }
            // Po lądowaniu u celu czas wracać: cel podróży przełącza się sam.
            if (o.goal == Goal::TargetLanding && sim_.targetBody == missionTarget_ && objectives_.size() > 1) {
                sim_.targetBody = kHome;
                pathTimer_ = 0.0f;
                if (mode_ == Mode::Flight) message("Pora wracać na Modrą (J - autopilot, L - sam start)", kInfo);
            }
        }
        if (!o.done && !skippable(o)) blocked = true;
    }
    if (!blocked && !missionComplete_) {
        missionComplete_ = true;
        message("MISJA WYKONANA!", kGood);
    }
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
