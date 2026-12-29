#pragma once
/**
 * rpg_app.h - aplikacja gry RPG (klasa RpgApp): silnik, teren, modele glTF z animacjami, kamera, wejście, HUD.
 *
 * Symulację prowadzi World (world/rpg_world.h); RpgApp zamienia klawisze i mysz na HeroCommand,
 * a stan świata pokazuje na ekranie.
 *
 * PLIKI
 *   app_core.cpp       - inicjalizacja (silnik, mapa, teren, światło), pętla klatki, pauza, dźwięki zdarzeń
 *   app_characters.cpp - postacie: instancje glTF, wybór klipu i tempa animacji do ruchu, ragdoll po śmierci
 *                        (kości modelu idą za ciałami fizyki - engine/object/gltf/gltf_ragdoll.h)
 *   app_props.cpp      - proceduralne modele wioski i obozu (MeshBuilder) i ich encje, przedmioty fizyki
 *   app_effects.cpp    - cząsteczki: ogień i dym ogniska, wybuchy (ogień, iskry, dym), iskry lontu, pył uderzeń
 *   app_camera.cpp     - kamera z trzeciej osoby (mysz obraca, kółko przybliża) i sterowanie bohaterem
 *   app_hud.cpp        - pasek życia, misja i znacznik celu, paski wrogów, liczby obrażeń, rozmowa, pomoc
 *   app_menus.cpp      - menu główne, pauza, sterowanie, ustawienia (GameSettingsWindow z silnika)
 *   app_vegetation.cpp - drzewa, krzewy i trawa z modeli 3DS / glTF (skala z granic modelu), RPG_SHOWCASE
 *   app_daynight.cpp   - pora dnia: niebo, słońce / księżyc, otoczenie, mgła, ognisko (zegar World::clockHours)
 *   app_lights.cpp     - latarnie przy domach, świecące okna nocą, pochodnie przy namiotach (światła w klastrach)
 *   app_terrain.cpp    - 8 warstw tekstur terenu z reguł (trawa, łąka, ściółka, plaża, ścieżka, bruk, skała, śnieg)
 *   test/app_tests.cpp - RPG_UITEST (scenariusz testowy) i RPG_AUTOPLAY (bot przechodzi misję)
 */
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "app/engine.h"
#include "app/game_settings.h"
#include "feature/gui/gamepad_help.h"
#include "feature/gui/game_settings_window.h"
#include "feature/particle/system.h"
#include "object/gltf/gltf_animator.h"
#include "object/gltf/gltf_ragdoll.h"
#include "object/gltf/model_gltf.h"
#include "object/static_model.h"
#include "world/rpg_world.h"

namespace engine3d {
class CameraComponent;
class GuiMgr;
class Scene;
class Terrain;
class Entity;
class GuiButton;
class GuiWindow;
class TerrainComponent;
} // namespace engine3d

namespace rpg {

using engine3d::Engine;
using engine3d::Entity;

// Postać na ekranie: własna instancja modelu (bufor kości) i animator, encja korzenia ustawiana co klatkę.
struct CharacterView {
    engine3d::GltfSkinnedInstance instance;
    engine3d::GltfAnimator anim;
    Entity* root = nullptr;
    float scale = 1.0f;
    float footOffset = 0.0f;     // podniesienie modelu, którego środek nie leży w stopach
    int lastAttackSerial = 0;
    // Ragdoll: rig (z kości modelu) i stan przejścia z animacji w fizykę.
    const engine3d::GltfModel* model = nullptr;
    const engine3d::GltfRagdollRig* rig = nullptr;
    bool ragdollOn = false;
    float ragdollStart = 0.0f;
    Vec3 lifePos{};               // gdzie stała encja w ostatniej klatce "życia" (układ pozy przy przejściu)
    float lifeYaw = 0.0f;
    engine3d::GltfPose deathPose, ragdollPose, mixedPose;
    std::vector<engine3d::Matrix4> joints;
};

// Błysk światła wybuchu (gaśnie w ułamku sekundy; ogień i dym to cząsteczki - app_effects.cpp).
struct BlastView {
    Entity* light = nullptr;
    float age = 0.0f;
};

// Model rośliny z docelową wysokością w świecie (skala liczona z granic modelu).
struct PlantModel {
    engine3d::StaticModel model;
    float height = 1.0f;
    std::string label;
};

// Liczba obrażeń unosząca się nad trafionym.
struct FloatingText {
    Vec3 pos;
    std::string text;
    std::array<float, 4> color;
    float age = 0.0f;
};

class RpgApp {
public:
    bool initialize();
    void run();

private:
    // app_core.cpp
    void setupInput();
    bool setupWorld();
    void setupAudio();
    void update(float dt, Engine& e);
    void handleEvents();
    void updateMusic();
    void playMusic(const char* path, float fade);
    void newGame();

    // app_menus.cpp
    enum class Mode { Menu, Playing, Paused };
    void setupMenus();
    void setMode(Mode mode);
    void startNewGame();
    void layoutMenus();
    void handleMenuKeys();
    void openSubWindow(engine3d::GuiWindow* window, engine3d::GuiWindow* returnTo);
    void closeSubWindow();
    void loadSettings();
    void saveSettings();
    void applyAudioSettings();
    engine3d::GuiButton* makeButton(engine3d::GuiWindow* w, const std::string& name, int x, int y, int bw,
                                    const std::string& text, std::function<void()> fn);

    // app_terrain.cpp
    void applyTerrainTextures();

    // app_daynight.cpp
    void updateDayNight();
    void updateCampfireLight(float daylight);
    // app_lights.cpp - lampy wioski i obozu
    void buildLampMeshes();
    void createLamps(const std::string& tag);
    void updateLamps(float daylight);

    // app_characters.cpp
    bool loadCharacterModels();
    void createCharacterViews();
    void syncCharacter(CharacterView& view, const Actor& actor, bool isHero, bool chasing, float dt);
    void syncCharacters(float dt);

    // app_props.cpp
    void buildPropMeshes();
    void createPropEntities();
    void syncProps();
    void syncLooseObjects();   // skrzynie, beczki, mikstury - pozycja i obrót z fizyki

    // app_effects.cpp - cząsteczki (engine/feature/particle): ognisko, wybuchy, lont, pył uderzeń
    void setupEffects();
    void placeCampfireEffects(const Vec3& campfire);
    void updateEffects(float dt);
    void spawnBlast(const Vec3& pos);
    void dustEffect(const Vec3& pos, float strength);
    void hitSparks(const Vec3& pos);
    bool syncRagdoll(CharacterView& view, const Actor& a);

    // app_vegetation.cpp
    void loadVegetationModels();
    Entity* spawnPlant(const PlantModel& p, const std::string& name, const Vec3& ground, float yaw, float sizeJitter, bool shadows);
    void spawnShowcase();
    Entity* spawnTree(const Prop& p, int index, const std::string& name);
    void spawnDecoration(int generation);
    void drawShowcaseLabels();

    // app_camera.cpp
    HeroCommand readHeroCommand(const engine3d::InputSnapshot& in);
    void updateCamera(const engine3d::InputSnapshot& in, float dt);
    void updateMenuCamera(float dt);
    [[nodiscard]] Vec3 cameraForward() const;

    // app_hud.cpp
    void drawHud();
    void drawObjectiveMarker();
    void drawEnemyBars();
    void drawFloatingTexts(float dt);
    void drawDialogue();
    void drawHelp();
    void drawMenuTitle();
    void drawFps();
    static const std::vector<std::pair<std::string, std::string>>& controlsList();
    void text(const std::string& s, float x, float y, float scale, std::array<float, 4> color, float depth = 0.93f);
    void textCentered(const std::string& s, float cx, float y, float scale, std::array<float, 4> color);

    // test/app_tests.cpp
    void runUiTest(float dt);
    void uiCheck(const char* name, bool ok);
    void runSimulationTests();
    void runPhysicsTests();
    HeroCommand autoplayCommand();
    void updateAutoplay(float dt);

    Engine engine_;
    engine3d::Scene* scene_ = nullptr;
    engine3d::CameraComponent* camera_ = nullptr;
    std::shared_ptr<engine3d::GuiMgr> gui_;
    std::shared_ptr<engine3d::Terrain> terrain_;
    engine3d::TerrainComponent* terrainComponent_ = nullptr;
    Entity* sun_ = nullptr;
    Entity* campfireLight_ = nullptr;
    Vec3 campfireLightPos_{};        // środek, wokół którego drga migoczące światło ogniska
    // Lampa: światło punktowe i część świecąca (szybka latarni, okna, płomień) włączana nocą.
    struct LampView {
        Entity* light = nullptr;
        Entity* glow = nullptr;      // nullptr - płomień pochodni (świeci zawsze, jest częścią modelu)
        Entity* windows = nullptr;   // okna domu (tylko latarnie przy domach)
        Vec3 pos{};                  // środek światła (pochodnia drga wokół niego)
        bool torch = false;
        float seed = 0.0f;           // przesunięcie szumu migotania - każda pochodnia migocze inaczej
    };
    std::vector<LampView> lamps_;
    engine3d::MaterialHandle glowMaterial_{};    // świecące szybki i okna (emisja > 1 - bloom)
    engine3d::MaterialHandle flameMaterial_{};   // płomień pochodni
    World world_;
    float waterLevel_ = 20.0f;

    engine3d::GltfSkinnedModel heroModel_, goblinModel_;
    engine3d::GltfRagdollRig heroRig_, goblinRig_;   // szkielet -> ragdoll (szablony trafiają do World)
    std::vector<BlastView> blasts_;
    engine3d::particles::ParticleSystem effects_;   // wszystkie emitery efektów gry
    std::unique_ptr<CharacterView> heroView_, elderView_;
    std::vector<std::unique_ptr<CharacterView>> enemyViews_;
    std::vector<Entity*> propEntities_;    // indeks = rekwizyt świata (world_.props)
    std::vector<Entity*> looseEntities_;   // indeks = ruchomy przedmiot (world_.loose), nullptr = zniknął
    std::vector<Entity*> extraEntities_;   // światła, krzewy, trawa - dekoracja bez odpowiednika w świecie
    engine3d::MaterialHandle solidMaterial_{};
    std::vector<PlantModel> treeModels_, bushModels_, grassModels_;
    std::vector<std::pair<Vec3, std::string>> showcaseLabels_;

    // Kamera z trzeciej osoby
    float camYaw_ = 0.0f, camPitch_ = 0.35f, camDistance_ = 0.0f;
    Vec3 camPos_{}, camTarget_{};
    bool camInitialized_ = false;

    // Menu i ustawienia
    engine3d::GameSettings settings_;
    std::unique_ptr<engine3d::GameSettingsWindow> settingsUi_;
    engine3d::GuiWindow* menuWindow_ = nullptr;
    engine3d::GuiWindow* pauseWindow_ = nullptr;
    engine3d::GuiWindow* controlsWindow_ = nullptr;
    engine3d::GuiWindow* subWindow_ = nullptr;     // otwarte okno podrzędne (ustawienia / sterowanie)
    engine3d::GuiWindow* subReturn_ = nullptr;     // dokąd wrócić po jego zamknięciu
    engine3d::GuiButton* btnContinue_ = nullptr;
    Mode mode_ = Mode::Menu;
    bool gameStarted_ = false;
    float menuOrbit_ = 0.0f;
    bool musicOn_ = true;
    std::string currentMusic_;

    // Stan aplikacji
    bool paused_ = false;
    bool showHelp_ = false;
    bool padHelp_ = false;   // pomoc pokazuje układ pada (otwarta przyciskiem View)
    float screenW_ = 1440.0f, screenH_ = 900.0f;
    std::vector<FloatingText> floating_;
    float bannerTime_ = -100.0f;     // kiedy pokazać napis "Misja ukończona"
    bool battleMusic_ = false;
    float calmTime_ = 0.0f;

    // Testy i autoplay
    bool uiTest_ = false;
    int uiFrame_ = 0;
    int uiErrors_ = 0;
    float autoplaySeconds_ = 0.0f;
    float autoplaySpeed_ = 1.0f;
    float autoplayLog_ = 0.0f;
    PathFollower botPath_;           // trasa A* bota autoplay
};

} // namespace rpg
