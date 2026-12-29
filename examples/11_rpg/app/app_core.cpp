// Inicjalizacja (silnik, mapa z terenem, słońce, modele), pętla klatki, pauza, dźwięki i muzyka.
#include "app/json_map.h"
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

#include <nlohmann/json.hpp>

#include <SDL3/SDL.h>

#include "core/entity.h"
#include "core/light_component.h"
#include "core/logger.h"
#include "feature/audio/audio_system.h"
#include "feature/gui/gui.h"
#include "object/skydome_renderer.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_loader.h"
#include "render/renderer.h"
#include "scene/scene.h"
#include "core/env.h"

namespace rpg {

using namespace engine3d;

namespace {
constexpr const char* kMapPath = "assets/maps/rpg_dolina.map";
constexpr const char* kSfxDir = "assets/sound/settlers/sfx/";
constexpr const char* kMusicPeace = "assets/sound/settlers/music/peace_market_day.ogg";
constexpr const char* kMusicBattle = "assets/sound/settlers/music/battle.ogg";
constexpr const char* kMusicMenu = "assets/sound/settlers/music/menu_exploration.ogg";

// Akcje wejścia (nazwy zamiast kodów klawiszy - łatwo przypisać inne klawisze).
constexpr const char* kActForward = "move.forward";
constexpr const char* kActBack = "move.back";
constexpr const char* kActLeft = "move.left";
constexpr const char* kActRight = "move.right";
// Poziom wody z sekcji "ocean" mapy - ten sam, który silnik podaje rendererowi oceanu.
float mapWaterLevel(const std::string& path) {
    std::ifstream file(path);
    try {
        nlohmann::json root;
        file >> root;
        if (root.contains("ocean") && root["ocean"].value("enabled", false)) return root["ocean"].value("waterLevel", 20.0f);
    } catch (const std::exception&) {
    }
    return -1e9f;   // bez oceanu - brak wody
}
} // namespace

// Start gry: silnik z fizyką, wejście, czcionka, dźwięki, teren, modele, świat, menu.
bool RpgApp::initialize() {
    if (!engine_.initialize("engine3d: Amulet doliny (RPG)", 1440, 900)) return false;
    engine_.attachPhysics(world_.physics);   // jedna pula wątków silnika dla fizyki
    setupInput();
    engine_.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 32);
    engine_.getRenderer()->setClearColor(0.55f, 0.68f, 0.88f, 1.0f);
    engine_.getRenderer()->setLightingEnabled(true);
    engine_.getRenderer()->setShadowsEnabled(true);
    engine_.getRenderer()->configureDirectionalShadow(260.0f);   // cienie w zasięgu walki - ostre przy postaciach
    // Ambient hemisferyczny: zbocza odwrócone od słońca nie są czarne (niebo chłodne, ziemia ciepła).
    engine_.getRenderer()->setAmbientGroundColor(0.5f, 0.46f, 0.36f);

    gui_ = std::make_shared<GuiMgr>();
    gui_->useEngineText(engine_);
    gui_->enableCursor(false);   // mysz obraca kamerę - kursor niewidoczny
    engine_.getRenderer()->addFeature(gui_);

    uiTest_ = env::flag("RPG_UITEST").value_or(false);
    if (const auto a = env::number("RPG_AUTOPLAY")) {
        autoplaySeconds_ = *a;
        if (const auto s = env::number("RPG_SPEED")) autoplaySpeed_ = std::max(1.0f, *s);
        LOG_INFO("[autoplay] start: {} s gry, przyspieszenie x{}", autoplaySeconds_, autoplaySpeed_);
    }
    if (const auto d = env::number("RPG_CAMERA")) camDistance_ = *d;

    if (!setupWorld()) return false;
    setupAudio();
    loadSettings();
    setupMenus();
    settingsUi_->applyAll(true);   // okno, VSync, FPS, cienie, mgła i dźwięk z ustawień gracza
    musicOn_ = settings_.musicOn;

    // Start: menu główne; autoplay od razu gra. RPG_OPEN=game|settings|controls|pause - do zrzutów ekranu.
    setMode(Mode::Menu);
    const std::string what = env::string("RPG_OPEN").value_or("");
    if (autoplaySeconds_ > 0.0f || what == "game" || what == "pause") startNewGame();
    if (what == "pause") setMode(Mode::Paused);
    if (env::flag("RPG_SHOWCASE").value_or(false)) {
        startNewGame();
        spawnShowcase();
    }
    if (what == "settings") openSubWindow(settingsUi_->window(), menuWindow_);
    if (what == "controls") openSubWindow(controlsWindow_, menuWindow_);
    engine_.onUpdate = [this](float dt, Engine& e) { update(dt, e); };
    return true;
}

void RpgApp::run() { engine_.run(); }

// Klawisze akcji (WASD/strzałki, atak, blok, unik, interakcja, mikstura, pauza).
void RpgApp::setupInput() {
    auto& map = engine_.inputActions();
    map.bindKey(kActForward, SDL_SCANCODE_W);
    map.bindKey(kActForward, SDL_SCANCODE_UP);
    map.bindKey(kActBack, SDL_SCANCODE_S);
    map.bindKey(kActBack, SDL_SCANCODE_DOWN);
    map.bindKey(kActLeft, SDL_SCANCODE_A);
    map.bindKey(kActLeft, SDL_SCANCODE_LEFT);
    map.bindKey(kActRight, SDL_SCANCODE_D);
    map.bindKey(kActRight, SDL_SCANCODE_RIGHT);
    map.bindKey("move.run", SDL_SCANCODE_LSHIFT);
    map.bindKey("move.run", SDL_SCANCODE_RSHIFT);
    map.bindKey("move.sprint", SDL_SCANCODE_SPACE);
    map.bindKey("act.interact", SDL_SCANCODE_E);
    map.bindKey("act.potion", SDL_SCANCODE_Q);
    map.bindKey("act.light", SDL_SCANCODE_J);    // atak także z klawiatury (bez myszy)
    map.bindKey("act.heavy", SDL_SCANCODE_K);
    map.bindKey("ui.pause", SDL_SCANCODE_ESCAPE);
    map.bindKey("ui.help", SDL_SCANCODE_F1);
    map.bindKey("ui.quit", SDL_SCANCODE_F10);
    map.bindKey("time.speed", SDL_SCANCODE_T);

    // Pad: lewa gałka - ruch płynny (readHeroCommand), prawa - kamera, reszta udaje klawisze (lista: kPadControls).
    map.bindPadAxis(kActForward, PadAxis::LeftY, 1.0f);
    map.bindPadAxis(kActBack, PadAxis::LeftY, -1.0f);
    map.bindPadAxis(kActLeft, PadAxis::LeftX, -1.0f);
    map.bindPadAxis(kActRight, PadAxis::LeftX, 1.0f);
    GamepadLayout pad = GamepadLayout::game();
    pad.key(PadButton::RB, SDL_SCANCODE_J).axisKey(PadAxis::RT, SDL_SCANCODE_K);
    pad.key(PadButton::A, SDL_SCANCODE_E).key(PadButton::X, SDL_SCANCODE_Q);
    pad.key(PadButton::B, SDL_SCANCODE_SPACE).key(PadButton::LeftStick, SDL_SCANCODE_SPACE);
    pad.key(PadButton::Up, SDL_SCANCODE_T).key(PadButton::View, SDL_SCANCODE_F1);
    engine_.gamepad().setGameLayout(pad);
    engine_.gamepad().setCursorLayout(GamepadLayout::menu().key(PadButton::B, SDL_SCANCODE_ESCAPE));
}

// Scena: mapa (niebo, ocean, mgła), teren z warstwami, słońce, kamera; potem świat gry i modele postaci.
bool RpgApp::setupWorld() {
    auto* scenes = engine_.getSceneManager();
    scene_ = scenes->createScene("rpg");
    engine_.configureScene(*scene_);
    scenes->setActiveScene("rpg");
    addTerrainSystems(engine_, *scene_);
    terrain_ = spawnTerrainFromJson(engine_, *scene_, mapTerrainPath(kMapPath), "rpg_terrain", &terrainComponent_);
    if (!engine_.map().load(kMapPath, scene_)) LOG_WARN("Nie udało się wczytać mapy {}", kMapPath);
    waterLevel_ = mapWaterLevel(kMapPath);

    // Słońce: kierunek, barwę i siłę ustawia co klatkę updateDayNight (app_daynight.cpp) z zegara gry.
    sun_ = scene_->createDirectionalLight("sun", normalize(Vec3{-0.4f, -1.0f, -0.3f}), {1.0f, 0.96f, 0.88f}, 2.2f);

    Entity* camEntity = scene_->createEntity("rpg_camera");
    camera_ = camEntity->addComponent<CameraComponent>();
    camera_->fieldOfViewDegrees = 55.0f;
    camera_->nearPlane = 0.5f;
    camera_->farPlane = 9000.0f;
    scene_->setActiveCamera(camera_);

    if (!loadCharacterModels()) return false;
    buildPropMeshes();
    loadVegetationModels();
    setupEffects();   // emitery przed newGame - ognisko ustawia na nich swoje źródło
    newGame();
    applyTerrainTextures();   // warstwy zależą od położenia wioski i obozu (ścieżka, plac) - po rozmieszczeniu świata
    return true;
}

// Nowa gra: świat od zera na tym samym terenie, encje postaci i rekwizytów od nowa.
void RpgApp::newGame() {
    TerrainQuery q;
    q.height = [t = terrain_](float x, float z) { return t ? t->getHeight(x, z) : 0.0f; };
    q.waterLevel = waterLevel_;
    if (terrain_) {
        const float half = terrain_->worldSizeXZ() * 0.5f;
        q.minXZ = -half;
        q.maxXZ = half;
    }
    if (!world_.create(q)) LOG_WARN("Teren bez dobrego miejsca na wioskę - układ zapasowy");
    LOG_INFO("Wioska ({:.0f}, {:.0f}), obóz ({:.0f}, {:.0f}), odległość {:.0f}", world_.village.x, world_.village.z,
             world_.camp.x, world_.camp.z, distanceXZ(world_.village, world_.camp));
    createCharacterViews();
    createPropEntities();
    // RPG_HOUR=<godzina> - start o danej porze dnia (zrzuty ekranu nocy, zmierzchu).
    if (const auto hour = env::number("RPG_HOUR")) world_.clockHours = *hour;
    // RPG_HERO_AT=house|tent - bohater obok latarni pierwszego domu / pochodni pierwszego namiotu, kamera za nim
    // patrzy na rekwizyt (zrzuty ekranu cieni lamp nocą).
    if (const auto at = env::string("RPG_HERO_AT")) {
        const PropKind kind = *at == "tent" ? PropKind::Tent : PropKind::House;
        for (const Prop& p : world_.props) {
            if (p.kind != kind) continue;
            Vec3 pos = p.pos + rotateY(Vec3{kind == PropKind::Tent ? 5.0f : 2.0f, 0.0f, 13.0f}, p.yaw);
            pos.y = world_.heightAt(pos.x, pos.z);
            world_.hero.pos = pos;
            world_.hero.yaw = std::atan2(p.pos.x - pos.x, p.pos.z - pos.z);
            break;
        }
    }
    camYaw_ = world_.hero.yaw;
    camInitialized_ = false;
    floating_.clear();
    bannerTime_ = -100.0f;
}

// Dźwięki gry (kilka wariantów każdego - losowany przy odtwarzaniu, mniej monotonne) i muzyka.
void RpgApp::setupAudio() {
    AudioSystem* audio = engine_.getAudio();
    if (!audio) return;
    for (int i = 0; i < 5; ++i) audio->loadSound("sword", std::string(kSfxDir) + "sword_" + std::to_string(i) + ".ogg");
    for (int i = 0; i < 3; ++i) audio->loadSound("hit", std::string(kSfxDir) + "arrow_hit_" + std::to_string(i) + ".ogg");
    for (int i = 0; i < 3; ++i) audio->loadSound("death", std::string(kSfxDir) + "death_" + std::to_string(i) + ".ogg");
    for (const char* s : {"complete", "victory", "defeat", "deliver", "select", "ui_click"}) {
        audio->loadSound(s, std::string(kSfxDir) + s + ".ogg");
    }
    for (int i = 0; i < 3; ++i) audio->loadSound("thud", std::string(kSfxDir) + "hit_building_" + std::to_string(i) + ".ogg");
    audio->setSoundLimits("sword", 4, 0.05f);
    audio->setSoundLimits("thud", 3, 0.08f);
    for (int i = 0; i < 3; ++i) audio->loadSound("boom", std::string(kSfxDir) + "collapse_" + std::to_string(i) + ".ogg");
    audio->setSoundLimits("boom", 3, 0.06f);
    audio->setDistanceModel(40.0f, 600.0f);
}

// Klatka: wejście -> symulacja -> zdarzenia (dźwięki, liczby obrażeń) -> kamera, modele -> HUD.
void RpgApp::update(float dt, Engine& e) {
    screenW_ = static_cast<float>(engine_.getRenderer()->width());
    screenH_ = static_cast<float>(engine_.getRenderer()->height());
    const InputSnapshot& in = e.input();
    const bool wasPlaying = mode_ == Mode::Playing;   // przed obsługą okien - przycisk może zaraz zmienić tryb
    gui_->update(in, *e.getPlatform(), screenW_, screenH_);   // kliknięcia w okna menu, rozmiar ekranu dla HUD
    layoutMenus();
    handleMenuKeys();
    if (e.actionPressed("ui.help") && mode_ == Mode::Playing) toggleHelp(showHelp_, padHelp_, in);
    if (e.gamepadLost() && mode_ == Mode::Playing) setMode(Mode::Paused);   // koniec baterii w walce nie zabija bohatera
    if (e.actionPressed("ui.quit")) e.requestQuit();
    // T: szybszy upływ doby - żeby zobaczyć wschód i zachód słońca bez czekania 20 minut.
    if (e.actionPressed("time.speed") && mode_ == Mode::Playing) {
        world_.clockSpeed = world_.clockSpeed < 5.0f ? 10.0f : (world_.clockSpeed < 30.0f ? 60.0f : 1.0f);
        world_.messages.push_back({"Upływ czasu: x" + std::to_string(static_cast<int>(world_.clockSpeed)), world_.time});
    }
    paused_ = mode_ == Mode::Paused;

    // W menu świat żyje w tle (patrole, ognisko), ale bohater stoi; w pauzie wszystko stoi.
    if (!paused_) {
        // Klatka, w której kliknięcie w menu zaczęło albo wznowiło grę, nie steruje bohaterem - to samo kliknięcie
        // byłoby też ciosem.
        HeroCommand cmd = wasPlaying && mode_ == Mode::Playing ? readHeroCommand(in) : HeroCommand{};
        float steps = 1.0f;
        if (autoplaySeconds_ > 0.0f) {
            cmd = autoplayCommand();
            steps = autoplaySpeed_;
        }
        // Krok symulacji najwyżej 1/30 s (przy przyspieszeniu kilka kroków na klatkę).
        const float total = std::min(dt, 0.1f) * steps;
        const int n = std::max(1, static_cast<int>(std::ceil(total / 0.034f)));
        for (int i = 0; i < n; ++i) {
            world_.update(total / static_cast<float>(n), cmd);
            cmd.lightAttack = cmd.heavyAttack = cmd.interact = cmd.drinkPotion = false;   // jednorazowe - tylko w 1. kroku
        }
        if (autoplaySeconds_ > 0.0f) updateAutoplay(total);
    }
    if (uiTest_) runUiTest(dt);   // także w pauzie i menu - scenariusz sprawdza też okna
    handleEvents();
    updateMusic();
    updateDayNight();
    if (mode_ == Mode::Menu) updateMenuCamera(dt);
    else updateCamera(in, dt);
    syncCharacters(paused_ ? 0.0f : dt * (autoplaySeconds_ > 0.0f ? autoplaySpeed_ : 1.0f));
    syncProps();
    syncLooseObjects();
    updateEffects(paused_ ? 0.0f : dt * (autoplaySeconds_ > 0.0f ? autoplaySpeed_ : 1.0f));
    if (AudioSystem* audio = engine_.getAudio()) {
        const Vec3 f = cameraForward();
        audio->setListener(camPos_, normalize(Vec3{-f.z, 0.0f, f.x}));
    }
    if (mode_ == Mode::Menu) drawMenuTitle();
    else drawHud();
    drawShowcaseLabels();
    drawFps();
    gui_->renderGui();   // nakładki HUD dodane w tej klatce -> renderer GUI
}

// Zdarzenia świata -> dźwięki 3D i liczby nad głowami.
void RpgApp::handleEvents() {
    AudioSystem* audio = engine_.getAudio();
    for (const GameEvent& ev : world_.events) {
        const Vec3 head{ev.pos.x, ev.pos.y + 10.0f, ev.pos.z};
        switch (ev.kind) {
        case EventKind::Swing:
            if (audio) audio->play3D("sword", ev.pos, 0.35f, 0.15f);
            break;
        case EventKind::Hit:
            if (audio) audio->play3D("hit", ev.pos, 0.9f);
            engine_.getPlatform()->rumble(0.0f, 0.35f, 0.08f);
            hitSparks({ev.pos.x, ev.pos.y + 5.0f, ev.pos.z});
            floating_.push_back({head, std::to_string(static_cast<int>(ev.amount)), {1.0f, 0.95f, 0.5f, 1.0f}});
            break;
        case EventKind::HeroHurt:
            engine_.getPlatform()->rumble(0.7f, 0.4f, 0.2f);
            if (audio && ev.amount > 0.0f) audio->play3D("hit", ev.pos, 1.0f);
            floating_.push_back({head, "-" + std::to_string(static_cast<int>(ev.amount)), {1.0f, 0.35f, 0.3f, 1.0f}});
            break;
        case EventKind::EnemyDied:
            if (audio) audio->play3D("death", ev.pos, 0.9f);
            break;
        case EventKind::HeroDied:
            if (audio) audio->play("defeat", 0.8f);
            break;
        case EventKind::Potion:
            if (audio) audio->play("deliver", 0.7f);
            floating_.push_back({head, "+" + std::to_string(static_cast<int>(ev.amount)), {0.5f, 1.0f, 0.5f, 1.0f}});
            break;
        case EventKind::PotionPicked:
            if (audio) audio->play("select", 0.8f);
            floating_.push_back({head, "+1 mikstura", {0.6f, 0.8f, 1.0f, 1.0f}});
            break;
        case EventKind::Thud:
            // Głośność od siły uderzenia: lekkie trącenie cicho, kopnięcie skrzyni głośno.
            if (audio) audio->play3D("thud", ev.pos, std::clamp(ev.amount / 35.0f, 0.15f, 0.8f), 0.15f);
            dustEffect(ev.pos, ev.amount);
            break;
        case EventKind::FuseLit:
            if (audio) audio->play3D("sword", ev.pos, 0.5f, 0.3f);   // syk krzesiwa
            floating_.push_back({{ev.pos.x, ev.pos.y + 6.0f, ev.pos.z}, "lont!", {1.0f, 0.75f, 0.3f, 1.0f}});
            break;
        case EventKind::Explosion:
            // Im dalej od wybuchu, tym słabsza wibracja; od 80 jednostek żadna.
            if (const float near = 1.0f - distanceXZ(ev.pos, world_.hero.pos) / 80.0f; near > 0.0f) engine_.getPlatform()->rumble(near, near, 0.5f);
            if (audio) audio->play3D("boom", ev.pos, 1.0f, 0.1f);
            spawnBlast(ev.pos);
            floating_.push_back({{ev.pos.x, ev.pos.y + 12.0f, ev.pos.z}, "BUM!", {1.0f, 0.55f, 0.2f, 1.0f}});
            break;
        case EventKind::QuestStep:
        case EventKind::ChestOpened:
            if (audio) audio->play("complete", 0.7f);
            break;
        case EventKind::QuestDone:
            if (audio) audio->play("victory", 0.9f);
            bannerTime_ = world_.time;
            break;
        }
    }
    world_.events.clear();
}

// Utwór zmienia się tylko, gdy inny niż obecny (i gdy muzyka jest włączona w ustawieniach).
void RpgApp::playMusic(const char* path, float fade) {
    AudioSystem* audio = engine_.getAudio();
    if (!audio || !musicOn_ || currentMusic_ == path) return;
    currentMusic_ = path;
    audio->playMusic(path, true, fade);
}

// Menu - spokojna muzyka eksploracji; w grze muzyka bitewna, gdy jakiś goblin goni bohatera,
// a po 8 s spokoju wraca spokojna.
void RpgApp::updateMusic() {
    if (!musicOn_) {
        currentMusic_.clear();
        return;
    }
    if (mode_ == Mode::Menu) {
        playMusic(kMusicMenu, 1.5f);
        return;
    }
    bool fighting = false;
    for (const auto& e : world_.enemies) {
        fighting |= e.alive && e.state != ActorState::Dead && e.mind == EnemyMind::Chase;
    }
    if (fighting) {
        calmTime_ = world_.time;
        battleMusic_ = true;
    } else if (battleMusic_ && world_.time - calmTime_ > 8.0f) {
        battleMusic_ = false;
    }
    playMusic(battleMusic_ ? kMusicBattle : kMusicPeace, battleMusic_ ? 1.5f : 3.0f);
}

} // namespace rpg
