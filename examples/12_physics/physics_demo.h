#pragma once
/**
 * physics_demo.h - plac zabaw silnika fizyki (engine/physics) z debugerem fizyki.
 *
 * Co pokazuje (każda rzecz to osobna część sceny):
 *   - kształty: skrzynie (pudła), kule, kapsuły; teren jako funkcja wysokości (pagórek),
 *   - piramida i wieża skrzyń (solver, tarcie, ciepły start, wyspy - zasypiają razem),
 *   - most z desek i huśtawka (przeguby: dwa przeguby kulowe na krawędziach = zawias),
 *   - dwie kołyski Newtona (przeguby + sprężyste zderzenia: pęd przechodzi przez rząd kul); druga na dwóch
 *     linach do dwóch belek, więc boczne pchnięcie nie rozhuśta kul na boki,
 *   - obrotowe ramię (ciało kinematyczne - rusza je kod, a ono pcha ciała dynamiczne),
 *   - cienka ściana (CCD: pocisk F nie przelatuje; klawisz X wyłącza CCD, żeby zobaczyć różnicę),
 *   - schody i rampa (kontroler postaci: tryb C - chodzenie kapsułą, stopnie, zbocza, ślizg po ścianach),
 *   - ragdoll (przeguby ze stożkiem wychylenia),
 *   - rynna i misa z siatki trójkątów (ShapeType::Mesh - dowolna nieruchoma powierzchnia),
 *   - otoczki wypukłe (ShapeType::Convex: kamienie toczące się z pagórka, kryształy, stos sześcianów) i kształty
 *     złożone (ShapeType::Compound: stół ze skrzyniami na blacie, hantle, litera L),
 *   - basen z wodą (wypór, opór, prąd) i wyzwalacz (strefa bez kolizji; HUD pokazuje wejścia i ciała w środku),
 *   - domino z 42 klocków z dwoma łukami i kamiennymi arkadami nad prostymi odcinkami,
 *   - laboratorium: rzut ukośny 45° (tarcza w miejscu teoretycznego zasięgu), wahadło proste,
 *     sprężyna i trzy kule o różnych współczynnikach odbicia,
 *   - auto na promieniach (physics/vehicle.h): B - wsiądź, W/S gaz i wsteczny, A/D skręt, spacja hamulec, Shift ręczny,
 *   - liny i tkaniny XPBD (physics/cloth.h, za kamerą startową): flaga na wietrze z porywami, hamak łapiący skrzynię,
 *     lina ze skrzynią pod belką (strzał rozhuśta skrzynię; zaczep i kontakty działają w obie strony),
 *   - rozpad brył Voronoi (physics/fracture.h, za tkaninami): mur z bloków, kolumny i kryształ pękają na odłamki od
 *     kuli, pocisku albo wybuchu (energia uderzenia z contactEvents; przełomy jaśniejsze).
 * Narzędzia gracza (celownik na środku ekranu):
 *   LPM - wystrzel kulę, PPM (trzymaj) - złap ciało i nieś, LPM podczas trzymania - rzuć,
 *   kółko - odległość trzymanego ciała, F - pocisk 200 m/s, E - wybuch w miejscu celownika, 1-5 - postaw ciało.
 * Debuger (F3): 0 wył. -> 1 kształty, kontakty, przeguby -> 2 + AABB i prędkości -> 3 kolory wysp + siatka terenu;
 *   V - ukryj modele (zostają same kształty fizyki), P - pauza, N - jeden krok, T - zwolnione tempo.
 *
 * PLIKI
 *   main.cpp        - start: silnik, PhysicsDemo, pętla
 *   demo_scene.cpp  - siatki, teren, budowa sceny (każda część osobną funkcją), reset
 *   demo_tools.cpp  - strzał, chwytanie i rzut, wybuch, stawianie ciał, tryb postaci, krok fizyki
 *   demo_hud.cpp    - HUD (statystyki fizyki), pomoc, celownik, debuger (linie 3D na nakładce)
 *   demo_vehicle.cpp - auto na promieniach (B): wsiadanie, sterowanie, kamera za autem, modele kół
 *   demo_cloth.cpp  - liny i tkaniny XPBD: flaga, hamak, lina ze skrzynią; siatki co klatkę (updateMesh)
 *   demo_tests.cpp  - PHYS_TEST=1: scenariusz testowy (kończy się linią "koniec, błędów: N";
 *                     test domina trwa ok. 16 s, dlatego cały scenariusz ~25 s)
 */
#include <memory>
#include <string>
#include <vector>

#include "app/engine.h"
#include "feature/gui/gamepad_help.h"
#include "feature/gui/gui.h"
#include "physics/character_controller.h"
#include "physics/cloth.h"
#include "physics/fracture.h"
#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/physics_debug.h"
#include "physics/ragdoll.h"
#include "physics/vehicle.h"

namespace engine3d {
class Scene;
class CameraComponent;
} // namespace engine3d

namespace physdemo {

using namespace engine3d;
using namespace engine3d::physics;

// Ciało fizyki i jego model na scenie.
struct BodyView {
    BodyId id = kInvalidBody;
    Entity* entity = nullptr;
    std::string ownedMesh;   // własna siatka (odłamek) - usuwana razem z widokiem; pusta - siatka wspólna (meshFor)
};

// Bryła, która może pęknąć (demo_fracture.cpp) - kolor przekazywany odłamkom.
struct Breakable {
    BodyId id = kInvalidBody;
    Vec3 color{};
};

// Lina albo tkanina (physics/cloth.h) i jej model - siatka budowana od nowa co klatkę (demo_cloth.cpp).
struct ClothView {
    enum class Pattern { Plain, Stripes, Flag };
    Cloth cloth;
    Entity* entity = nullptr;
    std::string mesh;
    Vec3 color{1, 1, 1};
    Pattern pattern = Pattern::Plain;
    [[nodiscard]] Vec3 colorAt(int i, int j, int columns, int rows) const;
};

class PhysicsDemo {
public:
    bool initialize();
    void run();

private:
    // demo_scene.cpp
    void createMaterials();
    void createGroundMesh();
    std::string meshFor(const Shape& shape, const Vec3& color);
    BodyId addBody(const BodyDesc& desc, const Vec3& color);
    void addStatic(const Shape& shape, const Vec3& pos, const Quaternion& q, const Vec3& color);
    void buildScene();
    void clearScene();
    void createObstacles();
    void createStacks();
    void createStressWall(int count);   // PHYS_STRESS=<n> - ściana n skrzyń (pomiar solvera na wątkach)
    void createBridge();
    void createSeesaw();
    void createNewtonsCradle();
    void createSecondNewtonsCradle();
    void createExperiments();
    void createSweeper();
    void createRagdoll(const Vec3& feet, float yaw);
    void createMeshZone();
    void createShapeData();
    void createShapeZone();
    void createWaterZone();
    void createDominoRun();
    void updateZoneStats();
    void addTriangleMesh(const std::string& name, const std::vector<Vec3>& vertices, const std::vector<uint32_t>& indices,
                         const Vec3& pos, const Vec3& color, bool flatEndCaps = false);
    void syncEntities();

    // demo_tools.cpp
    void update(float dt);
    void stepPhysics(float dt);
    Vec3 aimOrigin() const;
    Vec3 aimDirection() const;
    void shootBall(float speed, float radius = 0.2f);
    bool tryGrab();
    void updateGrab(float dt);
    void throwHeld();
    void releaseCloth();
    void explode();
    void spawnInFront(int kind);
    void toggleCharacter();
    void updateCharacter(float dt);
    void updateMovingPlatform(float dt);
    void updateSweeper(float dt);
    void removeFallen();

    // demo_experiments.cpp
    void updateExperiments(float dt);
    void updateExperimentVisuals();

    // demo_cloth.cpp
    void createClothZone();
    void addClothView(Cloth cloth, const Vec3& color, ClothView::Pattern pattern);
    void updateCloths(float dt);
    void syncCloths();
    void clearCloths();

    // demo_fracture.cpp
    void createFractureZone();
    void addBreakable(const BodyDesc& desc, const Vec3& color);
    void addFragmentView(BodyId id, const FracturePiece& piece, const Vec3& color);
    bool breakBody(BodyId id, const Vec3& point, float energy);
    void processFractures();
    void breakInRadius(const Vec3& center, float radius);
    void forgetBreakable(BodyId id);
    [[nodiscard]] int wallBlocks() const;

    // demo_vehicle.cpp
    void createVehicle();
    void removeVehicle();
    void toggleVehicle();
    void updateVehicle(float dt);
    void syncVehicle();

    // demo_hud.cpp
    void drawHud();
    void drawHelp();
    void drawDebug();

    // demo_tests.cpp
    void runTestStep();
    void check(const char* name, bool ok);
    void lookAt(const Vec3& eye, const Vec3& target);

    Engine engine_;
    Scene* scene_ = nullptr;
    CameraComponent* camera_ = nullptr;
    std::shared_ptr<GuiMgr> gui_;
    MaterialHandle material_{}, groundMaterial_{}, waterMaterial_{}, triggerMaterial_{};
    PhysicsWorld physics_;
    std::vector<BodyView> views_;
    int heldCloth_ = -1;   // tkanina trzymana PPM (indeks w cloths_), -1 - żadna
    std::vector<std::string> builtMeshes_;
    // Rozpad brył (demo_fracture.cpp)
    std::vector<Breakable> breakables_;
    std::shared_ptr<const ConvexHull> fractureCrystal_;
    Vec3 fractureZone_{};
    int fragments_ = 0;          // odłamki na scenie (limit kMaxFragments)
    int fragmentCounter_ = 0;    // do unikalnych nazw siatek odłamków
    int fractureSeed_ = 0;
    int brokenBodies_ = 0;
    BodyId crystalBody_ = kInvalidBody;
    RagdollTemplate ragdollTemplate_;

    // Stan sceny
    BodyId sweeper_ = kInvalidBody;
    float sweeperAngle_ = 0.0f;
    BodyId thinWall_ = kInvalidBody;
    BodyId bridgeMid_ = kInvalidBody;
    BodyId breakLoad_ = kInvalidBody;      // skrzynia na zerwalnej linie
    JointId breakJoint_ = kInvalidJoint;
    int brokenJoints_ = 0;
    Entity* breakRopeEntity_ = nullptr;    // cienki walec - widoczna lina (znika po zerwaniu)
    BodyId movingPlatform_ = kInvalidBody; // kinematyczna platforma (jazda w trybie postaci)
    Vec3 movingPlatformHome_{};
    float movingPlatformPhase_ = 0.0f;
    Vec3 pyramidTop_{}, towerTop_{}, stairsStart_{};
    BodyId pyramidTopBody_ = kInvalidBody;
    int initialBodies_ = 0;
    int ragdolls_ = 0;

    // Narzędzia
    BodyId held_ = kInvalidBody;
    float holdDistance_ = 6.0f;
    bool paused_ = false;
    bool stepOnce_ = false;
    bool slowMotion_ = false;
    float lastStepMs_ = 0.0f;

    // Tryb postaci (kontroler)
    bool characterMode_ = false;
    Vec3 characterPos_{};          // środek kapsuły
    float characterVy_ = 0.0f;
    bool characterGround_ = false;
    float characterYaw_ = 0.0f, characterPitch_ = 0.0f;
    BodyId characterBody_ = kInvalidBody;   // kinematyczna kapsuła - postać pcha skrzynie
    BodyId characterGroundBody_ = kInvalidBody;   // platforma pod stopami (z poprzedniej klatki)
    CharacterSettings characterSettings_;

    // Debuger
    int debugMode_ = 0;            // F3: 0 wył., 1, 2, 3
    bool hideModels_ = false;
    std::vector<DebugLine> debugLines_;
    int debugDrawn_ = 0;
    bool showHelp_ = true;
    bool padHelp_ = false;   // pomoc pokazuje układ pada (otwarta przyciskiem View)
    void applyPadLayout();
    float screenW_ = 1440.0f, screenH_ = 900.0f;

    // Test automatyczny
    bool test_ = false;
    int testFrame_ = 0;
    int testErrors_ = 0;
    Vec3 testMemo_{};
    float testValue_ = 0.0f;
    BodyId testBody_ = kInvalidBody;
    Vec3 testWalk_{};              // test: kierunek "wciśniętych" klawiszy ruchu w trybie postaci
    BodyId cradleLast_ = kInvalidBody;   // ostatnia kula kołyski Newtona
    std::vector<BodyId> cradleBalls_;
    std::vector<Vec3> cradleAnchors_;
    std::vector<Entity*> cradleRopeEntities_;
    std::vector<float> cradleSnapshot_;   // prędkości kul w chwili najszybszej ostatniej kuli

    // Druga kołyska: każda kula na dwóch linach do dwóch belek (jak w prawdziwej kołysce).
    std::vector<BodyId> cradle2Balls_;
    std::vector<Vec3> cradle2AnchorA_, cradle2AnchorB_;
    std::vector<Entity*> cradle2RopeA_, cradle2RopeB_;
    BodyId cradle2Last_ = kInvalidBody;
    std::vector<float> cradle2Snapshot_;
    float cradle2Max_ = 0.0f;
    Vec3 halfpipeCenter_{};              // rynna z siatki trójkątów (dno)
    std::vector<BodyId> meshZoneCrates_;
    // Otoczki wypukłe i kształty złożone (dane tworzone raz)
    std::shared_ptr<const ConvexHull> rockHulls_[3], crystalHull_, cubeHull_;
    std::shared_ptr<const CompoundShape> tableShape_, dumbbellShape_, lShape_;
    Vec3 shapeZone_{};
    BodyId tableBody_ = kInvalidBody, hullStackTop_ = kInvalidBody;
    std::vector<BodyId> rockBodies_;

    // Woda i wyzwalacz (strefa na basenie)
    Vec3 waterZone_{};
    float waterLevel_ = 0.0f;
    BodyId waterTrigger_ = kInvalidBody;
    BodyId waterSinkBody_ = kInvalidBody;
    BodyId waterFloaterBody_ = kInvalidBody;
    std::vector<BodyId> waterBodies_;
    Entity* waterSurfaceEntity_ = nullptr;
    Entity* triggerZoneEntity_ = nullptr;
    int waterSubmerged_ = 0;
    int triggerInside_ = 0;
    int triggerEntries_ = 0;

    // Laboratorium: rzut ukośny, wahadło, sprężyna i odbicia.
    BodyId labProjectile_ = kInvalidBody;
    float labProjectileTimer_ = 0.0f;
    Vec3 labProjectileStart_{};
    BodyId labPendulumBall_ = kInvalidBody;
    Vec3 labPendulumAnchor_{};
    Entity* labPendulumRope_ = nullptr;
    BodyId labSpringMass_ = kInvalidBody;
    Vec3 labSpringAnchor_{};
    Entity* labSpringRope_ = nullptr;
    float labSpringMinY_ = 1e9f, labSpringMaxY_ = -1e9f;
    std::vector<BodyId> labBounceBalls_;
    float labBounceTimer_ = 0.0f;
    std::vector<Entity*> labVisualEntities_;

    // Domino: rząd klocków z dwoma łukami, przewracany od pierwszego.
    std::vector<BodyId> dominoBodies_;
    BodyId dominoFirst_ = kInvalidBody;
    int dominoFallen_ = 0;

    // Liny i tkaniny (demo_cloth.cpp): flaga, hamak, lina ze skrzynią.
    std::vector<ClothView> cloths_;
    Vec3 clothZone_{};
    float clothTime_ = 0.0f;
    BodyId hammockCrate_ = kInvalidBody, ropeBox_ = kInvalidBody;

    // Pojazd (B - wsiądź / wysiądź)
    Vehicle car_;
    std::shared_ptr<const CompoundShape> carShape_;
    std::vector<Entity*> wheelEntities_;
    bool vehicleMode_ = false;
    Vec3 carCamEye_{};
    float testThrottle_ = 0.0f, testSteer_ = 0.0f;   // test: "wciśnięty" gaz i skręt
};

} // namespace physdemo
