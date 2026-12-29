#pragma once
/**
 * space_app.h - aplikacja: silnik, wejście, kamera, HUD, mapa, dźwięk, menu. Symulację prowadzi FlightSim (sim/).
 *
 * PLIKI (app/)
 *   app_core.cpp    - start, pętla klatki, światło słońca, dźwięk, komunikaty
 *   app_missions.cpp - misje z menu i ich cele (newGame, goalReached, updateObjectives)
 *   app_save.cpp    - zapis lotu na dysk i wczytanie (stan lotu + misja i cele)
 *   app_tutorial.cpp - samouczek "Pierwsza orbita": kroki, warunki ich zaliczenia, panel
 *   app_input.cpp   - klawisze sterowania, autopilot, przyspieszenie czasu, szybki zapis
 *   app_camera.cpp  - kamera wokół statku
 *   app_vessel.cpp  - modele rakiety, wyrzutni i odłamków; ustawianie ich w miejscach brył fizyki
 *   app_effects.cpp - płomień silnika, dym, pył, wybuch, plazma
 *   app_hud.cpp     - przyrządy lotu, paliwo, cele misji, komunikaty, pomoc
 *   app_navball.cpp - sztuczny horyzont (kula) ze znacznikami kierunków
 *   app_map.cpp     - mapa orbit, układ odniesienia, znaczniki (wspólne: map_common.h)
 *   app_node_editor.cpp - edytor manewrów (lista, wybór, dodawanie kliknięciem na torze) i guziki planisty na mapie
 *   app_menus.cpp   - menu główne, pauza, ustawienia
 *   app_tests.cpp   - SPACE_TEST=1, SPACE_TEST=tutorial (bot przechodzi samouczek klawiszami)
 *   planet_renderer - planety (LOD), skala, atmosfery
 */
#include <array>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/planet_renderer.h"
#include "app/engine.h"
#include "app/game_settings.h"
#include "feature/gui/gamepad_help.h"
#include "feature/particle/system.h"
#include "sim/autopilot.h"
#include "sim/flight_sim.h"
#include "sim/landing_score.h"
#include "sim/planner.h"

namespace engine3d {
class CameraComponent;
class GameSettingsWindow;
class GuiButton;
class GuiMgr;
class GuiWindow;
class LightComponent;
class ShapeOverlay;
} // namespace engine3d

namespace space {

using Color = std::array<float, 4>;

// Akcje kamery (lot i mapa).
inline constexpr const char *kCamLeft = "cam.left", *kCamRight = "cam.right", *kCamUp = "cam.up", *kCamDown = "cam.down", *kCamIn = "cam.in", *kCamOut = "cam.out";

struct HudMessage {
    std::string text;
    Color color;
    float time = 0.0f;
};

// Misje z menu: każda ma własną listę celów.
enum class MissionKind {
    Tutorial, Full, FullInner, FromOrbit, ReturnFromTarget, LandTarget, LandInner, LandMoon, LandInnerMoon, LandHome, LandBase, Docking, PolarOrbit, PlaneChange,
    AssistSpark, AssistIce,  // z orbity Modrej z asystą: na Iskrę przez Żar, na Szron przez Grom
    Lagrange                 // z orbity Modrej do punktu L1 między Modrą a Perłą i 10 minut w nim (lagrange.h)
};
enum class Goal { Liftoff, HomeOrbit, CourseTarget, TargetOrbit, TargetLanding, TargetLiftoff, CourseHome, HomeLanding, MoonLanding, Undock, Dock, Inclination, BaseLanding, Flyby,
                  ReachL1, HoldL1 };

// Cele misji (lista na ekranie), odhaczane po kolei; dodatkowe - kiedykolwiek.
struct Objective {
    Goal goal;
    std::string text;
    int body = -1;          // BaseLanding: na którym ciele; Flyby: obok którego ciała
    bool optional = false;
    bool done = false;
};

// Kroki samouczka (app_tutorial.cpp) - kolejność jak w podręczniku pilota, rozdział 3.2.
enum class TutorialStep { Ignite, Pitch, Prograde, Cutoff, Coast, Plan, Point, Burn, Trim, Done };
const char* tutorialTitle(TutorialStep s);

struct ControlHelp {
    const char* keys;
    const char* text;
};
const std::vector<ControlHelp>& controlsList();
// Symbol kierunku z kuli (app_navball.cpp): 0 prograd, 1 retrogr., 2/3 normalna/anty, 4/5 radialnie na zewn./do środka, 6 manewr, 7 cel.
void drawDirectionIcon(engine3d::ShapeOverlay& s, float x, float y, float m, const Color& c, int kind, float w = 2.2f);

class SpaceApp {
public:
    bool initialize();
    void run();
    SpaceApp();
    ~SpaceApp();

private:
    enum class Mode { Menu, Flight, Paused };

    // app_core.cpp
    void update(float dt);
    void updateSun();
    void processEvents();
    void updateAudio(float dt);
    void newGame(MissionKind mission = MissionKind::Full);
    [[nodiscard]] bool goalReached(const Objective& o, bool orbit) const;
    void reportLanding();        // ocena lądowania przy bazie (odległość, przyziemienie, zapas Δv)
    void setMode(Mode m);
    void message(const std::string& text, const Color& color);
    void updateObjectives();

    // app_input.cpp
    void setupInput();
    void handleFlightInput(float dt);
    // Wynik planu liczonego w tle: węzeł albo powód, dlaczego go nie ma, i komunikat.
    struct PlanResult {
        std::optional<ManeuverNode> node;
        std::string text;
        bool good = true;   // komunikat zielony (udało się) czy ostrzeżenie
        std::optional<ManeuverNode> second{};   // drugi zapłon planu (przelot do L1)
    };
    void planTransfer();   // przelot O - w tle (stożkowe + dopracowanie w pełnym modelu, ok. 0,1 s)
    void planCorrection(); // "Korekta" - w tle
    void startPlanJob(std::function<PlanResult()> job);   // w trybie testu od razu (test sprawdza wynik po kilku klatkach)
    void pollPlan();
    void applyPlan(const PlanResult& r);
    void planAssist();     // liczy w tle (kilka sekund) - wynik odbiera pollAssist()
    void pollAssist();
    [[nodiscard]] bool assistPossible() const;   // cel to inna planeta tej samej gwiazdy
    void trackFlybys();    // które ciała statek już minął (cel misji "asysta")
    void cycleTarget();
    void toggleAutopilot(AutoTask task);

    // app_camera.cpp
    void updateCamera(float dt);
    [[nodiscard]] Vec3 shipRenderPosition() const;

    // app_vessel.cpp
    void createModels();
    void syncModels();
    Entity* entity(const std::string& name, const std::string& mesh, MaterialHandle material, bool shadows = true);

    // app_effects.cpp
    void createEffects();
    void updateEffects(float dt);
    void explosion(const Vec3& pos);

    // app_hud.cpp
    void drawHud();
    void drawFlightHud();
    void drawHelp();
    void drawMessages();
    void drawObjectives(float x, float y);
    void drawBodyLabels();
    void drawDocking();
    void drawBrakeGauge();       // "zatrzymasz się X m nad terenem" przy ręcznym lądowaniu
    void drawLandingReport();    // tabliczka z oceną po lądowaniu
    void drawBaseMarker();       // znacznik lądowiska w świecie 3D
    void text(const std::string& s, float x, float y, float size, const Color& c);
    void textCentered(const std::string& s, float cx, float y, float size, const Color& c);
    void textRight(const std::string& s, float x, float y, float size, const Color& c);
    [[nodiscard]] float textWidth(const std::string& s, float size) const;
    void panel(float x, float y, float w, float h);
    // Przycisk "w trybie natychmiastowym": rysuje i zwraca true, gdy kliknięty (repeat - także przytrzymany).
    bool button(float x, float y, float w, float h, const std::string& label, bool active = false, bool repeat = false);

    // app_navball.cpp
    void drawNavball(float cx, float cy, float r);
    void drawSasButtons(float cx, float y);   // tryby SAS z ikonami nad kulą

    // app_map.cpp
    struct MapPoint {
        float x = 0.0f, y = 0.0f;
        bool visible = false;
        double depth = 0.0;   // odległość od kamery wzdłuż kierunku patrzenia (rozmiar tarcz: promień / głębokość)
    };
    void updateMap(float dt);
    void openMap();
    void focusMap(int focus);                       // -1 - statek, inaczej numer ciała
    [[nodiscard]] DVec3 mapFocusTarget() const;
    void drawMap();
    [[nodiscard]] int mapFrame() const;             // ciało, względem którego rysowana jest trasa
    [[nodiscard]] bool insideFrame(int body, int frame) const;
    [[nodiscard]] DVec3 framePoint(int body, const DVec3& rel, double time) const;
    [[nodiscard]] DVec3 segmentPoint(const TrajectorySegment& seg, bool first, const DVec3& rel, double time) const;
    void drawGhost(int body, double time);
    void drawOrbitPath(const TrajectorySegment& seg, bool first, const Color& color, bool dashed);
    void drawMapPlanet(int body, float cx, float cy, float rad, const DVec3& sun);
    void drawBodyOrbit(int body, const Color& color);
    void drawNodeEditor();
    [[nodiscard]] MapPoint mapProject(const DVec3& absolute) const;
    [[nodiscard]] float mapButtonSlot() const;
    void mapMarker(const DVec3& absolute, const std::string& label, const Color& color, float size);
    // Wiele manewrów (app_node_editor.cpp): lista sim_.nodes posortowana po czasie, edytujemy jeden - wybrany.
    struct NodeSpot {
        bool valid = false;
        OrbitState at{};                          // stan statku tuż przed zapłonem (w układzie ciała odcinka)
        const TrajectorySegment* seg = nullptr;   // odcinek prognozy kończący się tym zapłonem
        bool first = false;                       // pierwszy odcinek prognozy (inaczej rysowany - segmentPoint)
    };
    void pickOrbit();
    [[nodiscard]] double pathTimeAt(float mx, float my, float tol) const;
    [[nodiscard]] double dragTimeAt(int node, float mx, float my, float tol) const;
    [[nodiscard]] NodeSpot nodeSpot(int node) const;
    [[nodiscard]] int selectedNode() const;   // indeks wybranego manewru (-1 - brak manewrów)
    void selectNode(int node);
    int addNode(double time);                 // nowy manewr (0 m/s) w chwili time, wybrany; zwraca indeks
    void removeSelectedNode();
    void sortNodes();                         // po zmianie chwili - kolejność zapłonów = kolejność na liście
    void drawNodes();
    void nodeHandles(const MapPoint& p, const OrbitState& at, const DVec3& pos);

    // app_menus.cpp
    void setupMenus();
    void layoutMenus();
    void showMenu();

    // app_save.cpp
    [[nodiscard]] std::string savePath() const;
    bool saveFlight();
    bool loadFlight();

    // app_tutorial.cpp
    [[nodiscard]] bool tutorialStepDone(TutorialStep step, std::string& live) const;
    void updateTutorial(float dt);
    float drawTutorial();

    // app_tests.cpp
    void runTestStep();
    void runTutorialTest();
    void check(const char* name, bool ok);

    Engine engine_;
    Scene* scene_ = nullptr;
    engine3d::CameraComponent* camera_ = nullptr;
    std::shared_ptr<engine3d::GuiMgr> gui_;
    std::shared_ptr<engine3d::ShapeOverlay> shapes_;
    std::shared_ptr<engine3d::SpaceSkyFeature> sky_;
    std::shared_ptr<engine3d::AtmosphereFeature> air_;
    std::unique_ptr<engine3d::GameSettingsWindow> settingsUi_;
    engine3d::GameSettings settings_;
    PlanetRenderer planets_;
    ViewState view_;

    FlightSim sim_;
    Autopilot autopilot_{sim_};
    std::unique_ptr<FlightSim> quickSave_;   // F5 w pamięci: dokładna kopia (z odłamkami); na dysk idzie FlightRecord
    MissionKind mission_ = MissionKind::Full;
    std::future<std::optional<TransferPlan>> assistJob_;   // plan z asystą liczony w osobnym wątku
    std::string assistText_;
    std::future<PlanResult> planJob_;   // przelot albo korekta liczone w osobnym wątku
    uint32_t flybyDone_ = 0;   // bit i - statek wleciał w strefę ciała i i z niej wyleciał
    // Misja L1: jak długo statek bez przerwy jest w punkcie (kL1Radius, kL1Speed) [s gry] i od kiedy liczymy.
    double l1Hold_ = 0.0, l1HoldFrom_ = 0.0;
    static constexpr double kL1Radius = 25000.0, kL1Speed = 10.0, kL1HoldTime = 600.0;
    void updateL1Hold();
    [[nodiscard]] bool inL1() const;
    int prevRef_ = kHome;
    Planner planner_{sim_.system()};

    Mode mode_ = Mode::Menu;
    bool map_ = false;
    bool showHelp_ = false, showDebug_ = false, showHud_ = true;
    bool padHelp_ = false;   // pomoc pokazuje układ pada (View + Menu)
    enum class PadScreen { None, Windows, Flight, Map };
    PadScreen padScreen_ = PadScreen::None;   // dla którego ekranu ustawiony jest układ pada
    void updatePadLayout();
    float ui_ = 1.0f;               // skala interfejsu (wysokość ekranu / 900)
    float screenW_ = 1440.0f, screenH_ = 900.0f;
    float clock_ = 0.0f;
    int nodeHandle_ = -1;            // chwycony uchwyt węzła na mapie (0-5 kierunki, 6 - sam węzeł), -1 - żaden
    double selectedNodeTime_ = -1.0;  // wybrany manewr pamiętamy po chwili zapłonu: po wykonaniu pierwszego indeksy się przesuwają
    float handleGrabX_ = 0.0f, handleGrabY_ = 0.0f;
    float handleX_[6] = {}, handleY_[6] = {}, handleDirX_ = 0.0f, handleDirY_ = 0.0f;   // uchwyty na ekranie (test UI)
    float frameDt_ = 0.0f;           // czas tej klatki [s] (przeciąganie uchwytów)
    bool mouseClicked_ = false;      // lewy przycisk w tej klatce (dla przycisków mapy)
    bool mapClick_ = false;          // lewy przycisk puszczony bez przeciągania (klik na torze - nowy manewr)
    bool mouseOverUi_ = false;
    float repeatTimer_ = 0.0f;
    float pressX_ = -1.0f, pressY_ = -1.0f;   // gdzie wciśnięto lewy przycisk (-1 - w oknie GUI): powtarza tylko guzik wciśnięty, nie ten pod kursorem
    // Ruch myszy liczymy z położenia kursora (silnik podaje przesunięcie tylko przy złapanym kursorze).
    int lastMouseX_ = 0, lastMouseY_ = 0;
    float mouseDX_ = 0.0f, mouseDY_ = 0.0f;
    bool dragging_ = false;          // przeciąganie zaczęte poza oknami i przyciskami
    float dragDistance_ = 0.0f;

    // Kamera lotu
    float camYaw_ = 0.6f, camPitch_ = 0.18f, camDist_ = 62.0f, camDistTarget_ = 62.0f;
    Vec3 camUp_{0.0f, 1.0f, 0.0f};
    bool camLocked_ = false;
    float shake_ = 0.0f;

    // Mapa
    double mapYaw_ = 0.6, mapPitch_ = 0.9, mapDist_ = 8.0e5;
    double mapDistTarget_ = 8.0e5;
    int mapFocus_ = -1;              // -1 - statek
    bool mapAutoFocus_ = true;       // dopóki gracz nie wybierze sam: ciało, wokół którego leci statek
    DVec3 mapFocusOffset_{};         // zanika po zmianie środka (płynne przejście)
    DVec3 mapPan_{};                 // przesunięcie środkowym przyciskiem
    std::vector<TrajectorySegment> path_, plannedPath_;
    float pathTimer_ = 0.0f;
    ClosestApproach approach_;
    int approachTarget_ = -1;        // dla którego celu policzono approach_ (po zmianie celu jest przez chwilę nieaktualne)
    double targetAltitude_ = 100000.0;
    double targetInclination_ = 0.0;     // nachylenie [stopnie] dla guzika "Zmień nachylenie" i startu autopilotem L
    double goalInclination_ = 90.0;      // cel ćwiczeń z nachyleniem [stopnie]   // docelowa wysokość orbity dla guzików "Hohmann", "Ustaw Ap", "Ustaw Pe" [m]

    // Modele
    MaterialHandle hullMaterial_{}, darkMaterial_{}, plumeMaterial_{}, plumeCoreMaterial_{}, padMaterial_{}, chuteMaterial_{};
    std::array<Entity*, kStageCount> stageEntity_{};
    std::array<Entity*, kStageCount> debrisStage_{};
    Entity* parkedEntity_ = nullptr;
    Entity* legsEntity_ = nullptr;
    Entity* chuteEntity_ = nullptr;
    Entity* plume_ = nullptr;
    Entity* plumeCore_ = nullptr;
    Entity* padEntity_ = nullptr;
    Entity* armEntity_ = nullptr;
    std::vector<Entity*> fragments_;
    Entity* sunLight_ = nullptr;
    Entity* engineLight_ = nullptr;
    float legsShown_ = 0.0f, chuteShown_ = 0.0f;

    // Efekty i dźwięk
    engine3d::particles::ParticleSystem effects_;
    float engineSoundTimer_ = 0.0f, rcsSoundTimer_ = 0.0f, brakeTimer_ = 0.0f, windTimer_ = 0.0f, smokeCarry_ = 0.0f, plasmaCarry_ = 0.0f;
    float thrustShown_ = 0.0f;

    std::vector<HudMessage> messages_;
    std::vector<Objective> objectives_;
    bool missionComplete_ = false;
    BrakePrediction brake_;          // gdzie statek się zatrzyma przy pełnym hamowaniu (wskaźnik przy lądowaniu)
    bool brakeShown_ = false;
    LandingScore landing_;           // ostatnia ocena lądowania
    std::string landingBody_;
    float landingShown_ = 0.0f;      // jak długo jeszcze widać tabliczkę [s]
    bool keepStage_ = false;         // misje: drugi stopień zostaje na orbicie i czeka na lądownik (przełącznik w menu)
    bool dockingMode_ = false;       // stery przesuwają statek (silniczki manewrowe) zamiast go obracać
    ClosestApproach stageApproach_;  // najbliższe spotkanie z czekającym stopniem
    engine3d::GuiButton* keepStageButton_ = nullptr;
    int missionTarget_ = kTarget, missionMoon_ = kMoon;   // planeta misji i księżyc celu dodatkowego

    engine3d::GuiWindow* menuWindow_ = nullptr;
    engine3d::GuiWindow* exercisesWindow_ = nullptr;   // podmenu "Ćwiczenia"
    engine3d::GuiWindow* pauseWindow_ = nullptr;
    engine3d::GuiWindow* helpWindow_ = nullptr;
    engine3d::GuiWindow* settingsFrom_ = nullptr;

    // Tryby testowe
    bool tutorial_ = false;          // trwa samouczek
    TutorialStep tutorialStep_ = TutorialStep::Ignite;
    float tutorialFlash_ = 0.0f;     // podświetlenie po zaliczeniu kroku
    float tutorialBottom_ = 0.0f;    // dolna krawędź panelu samouczka (komunikaty rysujemy pod nim)

    bool test_ = false, tutorialTest_ = false;
    int testFrame_ = 0, testErrors_ = 0;
    double testLimit_ = 0.0;
    float autoSpeed_ = 1.0f;
};

} // namespace space
