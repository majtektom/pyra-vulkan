#pragma once
/**
 * imp_app.h - aplikacja „Imperium Przekładni” (grafika, wejście, HUD, menu) nad symulacją World.
 *
 * MAPA PLIKÓW (app/):
 *   app_core.cpp    - start, nowa gra, pętla klatki (stały krok symulacji x prędkość), tryby (menu/gra/pauza)
 *   app_assets.cpp  - tekstury proceduralne (deski, kamień, strzecha, tynk, dachówka, cegła), materiały,
 *                     modele budynków z części (MeshBuilder z UV), ludzie, flagi, towary, skały
 *   app_view.cpp    - świat -> encje 3D: teren, budynki, ludzie, flagi z towarami, drogi, drzewa, poletka, granice
 *   app_input.cpp   - kamera, stawianie budynków, drogi (T), flagi, poletka, zaznaczanie, klawisze
 *   app_hud.cpp     - pasek budowy (GuiToolbar), górny pasek, karta budynku, okno technologii, komunikaty, pomoc
 *   app_tests.cpp   - IMP_UITEST (scenariusz z zdarzeniami SDL) i IMP_AUTOPLAY (komputer gra za gracza)
 *
 * Symulacja nie zna silnika: aplikacja tylko czyta World i wydaje mu polecenia (placeBuilding, buildRoad...).
 */
#include <array>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "ai/rival_ai.h"
#include "camera/rts_camera_controller.h"
#include "app/engine.h"
#include "app/game_settings.h"
#include "feature/gui/gamepad_help.h"
#include "feature/gui/game_settings_window.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_toolbar.h"
#include "object/static_model.h"
#include "world/imp_world.h"

namespace engine3d {
class Entity;
class Scene;
class CameraComponent;
class SkydomeRenderer;
class OceanRenderer;
class Terrain;
class TerrainComponent;
} // namespace engine3d

namespace imperium {

using engine3d::Entity;

// Materiały gry (indeksy do MaterialManager).
struct AppMaterials {
    engine3d::MaterialHandle solid{};      // kolor w wierzchołkach, bez tekstury (ludzie, towary, flagi)
    engine3d::MaterialHandle planks{}, plaster{}, stone{}, thatch{}, tiles{}, brick{}, soil{}, road{}, slate{}, shingle{};
    engine3d::MaterialHandle ghostOk{}, ghostBad{};
};

class ImperiumApp {
public:
    bool initialize();
    void run();

private:
    enum class Mode { Menu, Game, Pause };

    // --- app_core.cpp ---
    void update(float dt, engine3d::Engine& e);
    void newGame(uint32_t seed);
    void setupSkyAndWater();
    void setupInput();
    void setMode(Mode m);
    void openSettings();
    void centerWindows();
    void stepSimulation(float dt);
    void loadSettings();
    void saveSettings();
    void showcase();
    void saveGame(const std::string& path);
    bool loadGame(const std::string& path);
    // --- app_assets.cpp ---
    void createTextures();
    void createMaterials();
    void buildMeshes();
    std::string buildingMesh(BuildingType t, int faction, int part) const;
    // --- app_view.cpp ---
    void createTerrain();
    void syncView(float dt);
    void syncBuildings();
    void syncPeople(float alpha);
    void syncFlags();
    void syncRoads();
    void syncNodes();
    void syncPlots();
    void syncBorders();
    void clearView();
    // --- app_input.cpp ---
    void handleInput(float dt, engine3d::Engine& e);
    bool groundUnderMouse(Vec3& out) const;
    Cell placementCell(Vec3 ground, BuildingType t) const;
    void beginPlacement(BuildingType t);
    void cancelModes();
    void clickWorld(Vec3 ground);
    void updateGhost();
    // --- app_hud.cpp ---
    void setupGui();
    void setupBuildBar();
    void refreshBuildBar();
    void drawHud();
    void drawTopBar();
    void drawSelection();
    void drawTechWindow();
    void drawEconomyWindow();
    void drawStatsWindow();
    void drawMessages();
    void drawHelp();
    void pushMessage(const std::string& text, MsgKind kind = MsgKind::Info);
    // --- app_tests.cpp ---
    void startUiTest();
    void updateUiTest(float dt);
    void uiCheck(const std::string& what, bool ok);

    engine3d::Engine engine_;
    engine3d::Renderer* renderer_ = nullptr;
    engine3d::Scene* scene_ = nullptr;
    engine3d::CameraComponent* camera_ = nullptr;
    Entity* sun_ = nullptr;
    engine3d::RtsCameraController cam_;
    std::shared_ptr<engine3d::SkydomeRenderer> skydome_;
    std::shared_ptr<engine3d::OceanRenderer> ocean_;
    std::shared_ptr<engine3d::Terrain> terrain_;
    std::shared_ptr<engine3d::GuiMgr> gui_;
    std::unique_ptr<engine3d::GameSettingsWindow> settingsWindow_;
    engine3d::GameSettings settings_;
    engine3d::GuiWindow* menuWindow_ = nullptr;
    engine3d::GuiWindow* pauseWindow_ = nullptr;
    engine3d::GuiToolbar buildBar_;
    AppMaterials mats_;
    std::vector<engine3d::StaticModel> treeModels_;

    World world_;
    std::array<std::unique_ptr<RivalAi>, kFactionCount> ai_;   // ai_[kPlayer] tylko w autoplay
    Mode mode_ = Mode::Menu;
    bool gameStarted_ = false;
    int speed_ = 1;                       // mnożnik czasu (0 = pauza w grze)
    float accumulator_ = 0.0f;
    float alpha_ = 0.0f;                  // interpolacja ruchu między krokami symulacji

    // Widok (indeksy jak w World)
    std::vector<std::vector<Entity*>> buildingEntities_;
    std::vector<BuildingType> buildingEntityType_;
    std::vector<bool> buildingEntityBuilt_;
    std::vector<Entity*> personEntities_;
    std::vector<Role> personEntityRole_;
    std::vector<Entity*> carriedEntities_;
    std::vector<Good> carriedEntityGood_;
    std::vector<Vec3> personPrevPos_;
    std::vector<Entity*> flagEntities_;
    std::vector<std::array<Entity*, kFlagCapacity>> flagGoodEntities_;
    std::vector<std::array<Good, kFlagCapacity>> flagGoodShown_;
    std::vector<Entity*> nodeEntities_;
    std::vector<float> nodeShownGrowth_;
    std::vector<Entity*> plotEntities_;
    std::vector<Entity*> plotCropEntities_;
    std::vector<float> plotShownGrowth_;
    Entity* borderEntity_ = nullptr;
    engine3d::TerrainComponent* terrainComp_ = nullptr;   // teren - warstwa dróg ma maskę odświeżaną po zmianie dróg
    engine3d::TextureHandle roadTexture_{};
    std::vector<float> roadMask_;         // maska warstwy dróg (2 piksele na komórkę mapy)
    uint64_t roadsVersion_ = ~0ull;
    uint64_t bordersVersion_ = ~0ull;
    int entityGeneration_ = 0;

    // Wejście
    bool placing_ = false;
    BuildingType placeType_ = BuildingType::Hut;
    Entity* ghost_ = nullptr;
    bool roadMode_ = false;
    int roadStart_ = -1;
    Entity* roadPreview_ = nullptr;
    std::vector<Cell> roadPreviewCells_;
    bool plotMode_ = false;
    bool flagMode_ = false;
    int selectedBuilding_ = -1;
    int selectedFlag_ = -1;
    bool showTech_ = false;
    bool showEconomy_ = false;
    bool showStats_ = false;
    // Próbki liczników produkcji/zużycia co 10 s gry (statystyki: towary na minutę).
    struct StatSample {
        float time;
        std::array<int, kGoodCount> produced;
        std::array<int, kGoodCount> consumed;
    };
    std::deque<StatSample> statSamples_;
    bool showHelp_ = false;
    bool padHelp_ = false;            // pomoc pokazuje układ pada (otwarta przyciskiem View)
    std::optional<bool> padInGame_;   // dla którego trybu ustawiony jest układ pada
    void updatePadLayout();
    bool mouseMoved_ = false;
    std::string hint_;                    // komunikat pod kursorem (np. "Za stromo")
    std::vector<std::array<float, 4>> uiRects_;   // prostokąty paneli HUD z poprzedniej klatki (klik nie trafia w świat)
    int buildCategory_ = 0;               // otwarta kategoria paska budowy
    int shownEpoch_ = 0;                  // epoka, dla której zbudowano pasek
    bool uiClick_ = false;                // klik lewym przyciskiem w tej klatce (dla paneli HUD)

    // HUD
    struct HudMessage {
        std::string text;
        MsgKind kind;
        float time;
    };
    std::vector<HudMessage> hudMessages_;
    float realTime_ = 0.0f;

    // Tryby testowe
    bool uiTest_ = false;
    int uiStep_ = 0;
    float uiTimer_ = 0.0f;
    int uiErrors_ = 0;
    float autoplaySeconds_ = 0.0f;
    float autoplayLog_ = 0.0f;
    int uiBuilding_ = -1;
    bool uiSubDone_ = false;
    float uiWaitStart_ = 0.0f;            // test UI: początek czekania na budowę (czas gry)              // test UI: podścieżka budowy drogi wykonana
};

} // namespace imperium
