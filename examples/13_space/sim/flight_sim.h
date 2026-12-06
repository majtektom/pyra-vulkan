#pragma once
/**
 * flight_sim.h - lot statku: silnik fizyki (PhysicsWorld) w ruchomym układzie odniesienia + dokładne orbity (double).
 *
 * SKALA. Silnik fizyki liczy na floatach i dobrze działa w promieniu ok. kilometra od (0, 0, 0). Dlatego świat fizyki jest
 * "bańką" wokół statku: jego początek `origin_` (double, względem środka planety) przesuwa się razem ze statkiem.
 *
 * TRZY TRYBY RUCHU:
 *   Surface  - blisko powierzchni. Bańka stoi względem planety, PhysicsWorld ma zwykłą grawitację (w dół planety), a pod
 *              statkiem są kolidery: siatki trójkątów z kafli terenu, wyrzutnia, wieża. Tu działają kontakty, tarcie,
 *              przeguby zaczepów, rozbicie.
 *   FreeFall - w locie. Bańka SPADA SWOBODNIE po orbicie razem ze statkiem (stożkowa + zaburzenia w double). W spadającym układzie
 *              nie ma grawitacji - jak w stacji kosmicznej - więc fizyka liczy tylko ciąg, opór powietrza, obroty i
 *              zderzenia z odrzuconymi stopniami. Ruch po orbicie liczy się poza fizyką, więc nie traci dokładności.
 *   Rails    - przyspieszenie czasu: sam ruch po orbicie, fizyka stoi ("na szynach").
 *
 * ORBITA. "Ruch po orbicie" to stożkowa ze wzoru Keplera plus mała odchyłka od przyciągania pozostałych ciał (metoda
 * Encke'a, gravity.h), całkowana krokami.
 *
 * W każdym stałym kroku (1/60 s): siły (ciąg, opór, moment sterujący) -> PhysicsWorld::step -> przesunięcie bańki.
 *
 * PLIKI: flight_sim.cpp (krok, układy odniesienia, strefy wpływu), flight_vessel.cpp (bryły statku, stopnie, wyrzutnia,
 * kolidery terenu, rozbicie), flight_control.cpp (stabilizacja, siły, opór), flight_dock.cpp (stopień czekający na orbicie, cumowanie).
 */
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "physics/physics_world.h"
#include "sim/bodies.h"
#include "sim/flight_record.h"
#include "sim/heating.h"
#include "sim/planet_terrain.h"
#include "sim/trajectory.h"
#include "sim/vessel.h"

namespace space {

using engine3d::Quaternion;
using engine3d::Vec3;
using engine3d::physics::BodyId;
using engine3d::physics::JointId;
using engine3d::physics::PhysicsWorld;
using engine3d::physics::kInvalidBody;

enum class MotionMode { Surface, FreeFall };

// Tryby stabilizacji (SAS): co ma wskazywać dziób.
enum class SasMode { Off, Hold, Prograde, Retrograde, Normal, AntiNormal, RadialOut, RadialIn, Maneuver, Target, SurfaceUp, Dock };
const char* sasModeName(SasMode m);

struct FlightControls {
    double throttle = 0.0;       // 0..1
    Vec3 rotation{};             // ręczne sterowanie: x - pochylenie, y - obrót wokół osi, z - odchylenie (-1..1)
    Vec3 translation{};          // silniczki manewrowe w układzie statku (-1..1): x - w bok, y - wzdłuż osi, z - "w górę"
    SasMode sas = SasMode::Hold;
    bool relative = false;       // prograd / retrogr. / cel względem czekającego stopnia, nie orbity
    // Kierunek zadany przez autopilota (gdy useDirection) - ważniejszy od SAS.
    bool useDirection = false;
    DVec3 direction{};
};

enum class FlightEventType { Info, Good, Warning, Stage, Liftoff, Touchdown, Crash, SoiChange, ClampRelease, LegsDeployed, Chute, Docked };
struct FlightEvent {
    FlightEventType type;
    std::string text;
    Vec3 position{};     // miejsce w układzie bańki (efekty)
    float strength = 0.0f;
};

// Wynik symulacji hamowania pełnym ciągiem przeciwnie do lotu (od teraz).
struct BrakePrediction {
    bool stops = false;          // zatrzyma się nad ziemią
    double height = 0.0;         // nad terenem w chwili zatrzymania [m]
    double time = 0.0;           // ile trwa hamowanie [s]
    double impactSpeed = 0.0;    // gdy się nie zatrzyma: prędkość uderzenia [m/s]
    DVec3 stopDir{};             // gdzie (kierunek od środka planety) się zatrzyma albo uderzy
};

// Luźne bryły: odrzucone stopnie i odłamki.
struct Debris {
    BodyId id = kInvalidBody;
    int stage = -1;        // numer stopnia (model) albo -1 - odłamek
    Vec3 size{};           // odłamek: wymiary
    Vec3 centerOffset{};   // środek masy względem dołu stopnia
    double age = 0.0;
};

// Drugi stopień zostawiony na orbicie. Z daleka leci wzorem Keplera (jak planety), blisko statku jest zwykłą bryłą fizyki.
struct ParkedStage {
    bool exists = false;
    int body = kHome;            // wokół czego krąży
    OrbitState orbit{};          // stan w chwili `time` (gdy nie jest bryłą)
    double time = 0.0;
    Quaternion orientation{};
    Vec3 centerOffset{};         // środek masy względem dołu stopnia
    BodyId id = kInvalidBody;    // bryła, gdy statek jest blisko
    bool armed = false;          // zaczepy gotowe (po rozłączeniu dopiero, gdy statek się oddali)
};

// Przyrządy cumowania: dół lądownika względem górnego złącza stopnia.
struct DockInfo {
    bool valid = false;
    double distance = 0.0;       // między złączami [m]
    double gap = 0.0;            // wzdłuż osi złącza (> 0 - nad złączem) [m]
    double angle = 0.0;          // odchylenie osi [stopnie]
    double closing = 0.0;        // prędkość zbliżania wzdłuż osi (> 0 - zbliżamy się)
    DVec3 lateral{};             // odsunięcie w bok od osi (świat)
    DVec3 axis{};                // oś złącza (świat)
    DVec3 offset{};              // złącze stopnia -> złącze statku
    DVec3 velocity{};            // prędkość statku względem stopnia
};

// Stałe elementy wyrzutni (grafika rysuje je w tych samych miejscach).
struct PadBody {
    BodyId id = kInvalidBody;
    DVec3 position{};       // względem środka planety
    Vec3 halfExtents{};
    bool arm = false;       // ruchome ramię (dynamiczne, na zawiasie)
};

class FlightSim {
public:
    FlightSim();

    // Statek na wyrzutni, paliwo pełne.
    void resetToPad();
    // Do testów i trybów pokazowych: statek na orbicie kołowej (wysokość nad poziomem 0), z podanym aktywnym stopniem.
    void placeInOrbit(int body, double altitude, int activeStage, double inclination = 0.0);   // nachylenie [rad]
    // Statek nad powierzchnią, lecący ze zadaną prędkością względem powierzchni.
    void placeAbove(int body, const DVec3& dir, double heightAboveGround, const DVec3& velocity, int activeStage);

    // Zapis lotu na dysk (flight_record.cpp): stan do zapisania i odbudowa świata fizyki z niego. restore zwraca false dla
    // niepoprawnego zapisu (np. nieistniejące ciało) - lot zostaje wtedy bez zmian.
    [[nodiscard]] FlightRecord record() const;
    bool restore(const FlightRecord& r);

    // Ćwiczenie cumowania: lądownik na orbicie, drugi stopień czeka `distance` metrów przed nim.
    void placeForDocking(int body, double altitude, double distance);

    // Upływ czasu rzeczywistego dt (s); mnożnik czasu w `warp`.
    void update(double dt);

    FlightControls controls;
    std::vector<ManeuverNode> nodes;
    int targetBody = kTarget;

    // --- Czas ---
    static const std::vector<double>& warpRates();    // 1, 2, 4 (fizyka), 10 ... 100000 (na szynach)
    void setWarpIndex(int i);
    [[nodiscard]] int warpIndex() const { return warpIndex_; }
    [[nodiscard]] double warp() const { return warpRates()[static_cast<size_t>(warpIndex_)]; }
    [[nodiscard]] bool canUseRails(std::string* why = nullptr) const;
    // Przyspiesz do chwili t (zwalnia samo tuż przed); 0 = wyłącz.
    void warpTo(double t) { warpStop_ = t; }
    [[nodiscard]] double warpTarget() const { return warpStop_; }

    // --- Stan lotu ---
    [[nodiscard]] double time() const { return time_; }
    [[nodiscard]] int refBody() const { return refBody_; }
    [[nodiscard]] MotionMode mode() const { return mode_; }
    [[nodiscard]] bool onRails() const { return rails_; }
    [[nodiscard]] bool landed() const { return landed_; }
    [[nodiscard]] bool destroyed() const { return destroyed_; }
    [[nodiscard]] bool launched() const { return launched_; }
    [[nodiscard]] OrbitState state() const;              // względem refBody
    [[nodiscard]] DVec3 up() const;                      // od środka planety
    [[nodiscard]] double altitude() const;               // nad poziomem 0
    [[nodiscard]] double groundHeight() const;           // teren pod statkiem nad poziomem 0
    [[nodiscard]] double heightAboveGround() const;      // od dołu statku do terenu
    [[nodiscard]] double verticalSpeed() const;
    [[nodiscard]] double horizontalSpeed() const;
    [[nodiscard]] DVec3 forward() const;                 // dziób statku
    [[nodiscard]] double currentThrust() const { return thrust_; }
    [[nodiscard]] double dynamicPressure() const { return dynamicPressure_; }
    [[nodiscard]] double gForce() const { return gForce_; }
    // Nagrzewanie przy wejściu w atmosferę (heating.h): temperatura dna i dziobu, zapas osłony ablacyjnej.
    [[nodiscard]] const HeatState& heat() const { return heat_; }
    [[nodiscard]] double pressure() const;
    [[nodiscard]] double landingTimeUniversal() const { return landTime_; }
    // Prędkość względem gruntu w chwili pierwszego dotknięcia (ostatnie lądowanie) [m/s].
    [[nodiscard]] double touchdownSpeed() const { return touchSpeed_; }
    [[nodiscard]] const CelestialBody& ref() const { return system_.body(refBody_); }

    // Pozostała zmiana prędkości pierwszego węzła (układ świata); zero, gdy brak węzłów.
    [[nodiscard]] DVec3 nodeRemaining() const;
    // Stan statku w chwili pierwszego węzła (względem refBody) - lot bez napędu ze wszystkimi ciałami. Liczony raz i trzymany,
    // dopóki nie zmieni się węzeł, strefa wpływu albo nie zadziała ciąg (bez napędu przyszły stan się nie zmienia).
    [[nodiscard]] OrbitState nodeState() const;
    void removeNode() { if (!nodes.empty()) nodes.erase(nodes.begin()); nodeLocked_ = false; }
    [[nodiscard]] double nodeBurnStart() const;           // chwila, w której trzeba zacząć zapłon

    // --- Rozkazy ---
    void stage();
    void toggleLegs();
    void deployChute();
    // Zostawia drugi stopień na orbicie (zamiast odrzucić); warunek: stała orbita ponad atmosferą i górami.
    [[nodiscard]] bool canUndock(std::string* why = nullptr) const;
    void undock();
    static constexpr double kRcsForce = 1200.0;             // ciąg silniczków manewrowych [N]
    static constexpr double kDockGap = 0.35, kDockAngle = 6.0, kDockSpeed = 0.4;   // tak blisko, równo i wolno trzeba dojść
    [[nodiscard]] const ParkedStage& parked() const { return parked_; }
    [[nodiscard]] bool parkedHere() const { return parked_.exists && parked_.body == refBody_; }
    [[nodiscard]] OrbitState parkedState() const;           // względem parked().body
    // Położenie stopnia w chwili obrazu (wygładzone między krokami, jak renderOrigin) względem refBody - do rysowania i napisów.
    [[nodiscard]] DVec3 parkedRenderPosition() const;
    [[nodiscard]] Quaternion parkedOrientation() const;
    [[nodiscard]] DockInfo dockInfo() const;

    // --- Dla grafiki i HUD ---
    [[nodiscard]] const SolarSystem& system() const { return system_; }
    [[nodiscard]] const PlanetTerrain& terrain(int body) const { return *terrains_[static_cast<size_t>(body)]; }
    [[nodiscard]] const Vessel& vessel() const { return vessel_; }
    [[nodiscard]] Vessel& vessel() { return vessel_; }
    [[nodiscard]] PhysicsWorld& physics() { return physics_; }
    [[nodiscard]] const PhysicsWorld& physics() const { return physics_; }
    [[nodiscard]] BodyId shipBody() const { return ship_; }
    [[nodiscard]] Vec3 shipCenterOffset() const { return shipOffset_; }   // środek masy względem dołu aktywnego stopnia
    [[nodiscard]] const DVec3& origin() const { return origin_; }          // początek bańki względem refBody
    // Fizyka liczy stałymi krokami 1/60 s, ekran odświeża się inaczej: ile sekund obraz wyprzedza ostatni krok
    // (do wygładzania ruchu) i gdzie jest wtedy początek bańki.
    [[nodiscard]] double renderLead() const { return rails_ || destroyed_ ? 0.0 : accumulator_; }
    [[nodiscard]] DVec3 renderOrigin() const { return origin_ + frameVel_ * renderLead(); }
    // Szybki zapis / wczytanie: cały lot (z fizyką) to zwykła wartość - wystarczy kopia obiektu.
    [[nodiscard]] const std::vector<Debris>& debris() const { return debris_; }
    [[nodiscard]] const std::vector<PadBody>& pad() const { return pad_; }
    [[nodiscard]] std::vector<FlightEvent>& events() { return events_; }
    [[nodiscard]] int colliderTiles() const { return static_cast<int>(tiles_.size()); }
    [[nodiscard]] double padTopHeight() const;
    // Gdzie zatrzyma się statek, jeśli od teraz hamuje pełnym ciągiem (stopnie odpadają po wypaleniu; landerOnly - od razu sam lądownik).
    // thrustFactor < 1 to zapas, drag - liczyć opór powietrza, dropHeight - poniżej tej wysokości nad terenem stopnie odpadają (lądownik hamuje sam).
    // Lot bez napędu od stanu s (względem refBody, w chwili t) przez dt: stożkowa + zaburzenia, jak leci statek.
    [[nodiscard]] OrbitState coast(const OrbitState& s, double t, double dt) const;
    [[nodiscard]] BrakePrediction predictBrake(bool landerOnly, double thrustFactor = 0.94, bool drag = false, double dropHeight = -1.0) const;
    // To samo dla dowolnego stanu (np. przyszłego, po zejściu z orbity) i zestawu stopni.
    [[nodiscard]] BrakePrediction predictBrakeFrom(OrbitState s, Vessel v, double thrustFactor, bool drag, double dropHeight) const;
    // Baza na ciele, wokół którego leci statek: odległość po powierzchni [m] (nieskończoność, gdy brak bazy) i kierunek.
    [[nodiscard]] double baseDistance() const;
    [[nodiscard]] double baseDistance(const DVec3& dir) const;
    // Opór lądownika lecącego tyłem (Cd * pole) i spadochronu [m^2] - dla autopilota.
    [[nodiscard]] static double landerDragArea();
    static constexpr double kChuteDragArea = 1500.0;        // lądownik opada na Modrej 4-7 m/s
    static constexpr double kChuteOpenPressure = 7000.0;    // powyżej tego q czasza się nie otworzy [Pa]
    // Czy na tym ciele spadochron wystarcza do lądowania (dość gęste powietrze)?
    [[nodiscard]] bool chuteLands(int body) const;
    // Stan statku przyjęty przez prognozę toru.
    [[nodiscard]] std::vector<TrajectorySegment> predict(bool withNodes = true, int maxSegments = 6) const;

    static constexpr double kFixed = static_cast<double>(PhysicsWorld::kFixedStep);

private:
    void fixedStep();
    void advanceRails(double dt);
    void advanceRailsPerturbed(double dt);
    void computeRailsLimits();
    [[nodiscard]] double railsFloor() const;
    void stopRails();
    void advanceParked();
    void checkSoi();
    void setRefBody(int body, const OrbitState& s);
    void enterFreeFall();
    void enterSurface();
    void shiftOrigin(const Vec3& localShift);
    void recenterFreeFall();
    void createWorld();

    // flight_vessel.cpp
    [[nodiscard]] engine3d::physics::Shape stackShape(int activeStage, bool legs, Vec3& offset) const;
    [[nodiscard]] engine3d::physics::Shape stageShape(int stage, Vec3& offset) const;
    void createShip(const DVec3& basePosition, const Quaternion& q, const Vec3& velocity, const Vec3& angular);
    void rebuildShip();          // nowa bryła (nogi, stopień) w tym samym miejscu
    void updateMass();
    void createPad();
    void destroyPad();
    void createClamps();
    void updateClamps();
    void checkImpact(const OrbitState& before);
    void updateTerrainColliders();
    void clearTerrainColliders();
    void clearDebris();
    void updateDebris(double dt);
    void processContacts();
    void destroyShip(const std::string& reason);

    // flight_dock.cpp
    void createParkedBody(const Vec3& position, const Quaternion& q, const Vec3& velocity);
    void spawnParked();
    void despawnParked();
    void updateParked();
    void dock();

    // flight_control.cpp
    void applyForces(double dt);
    void applyAttitude();
    [[nodiscard]] bool desiredDirection(DVec3& dir) const;
    void applyAerodynamics(double dt);
    // Temperatura poszycia (heating.h) z gęstości, prędkości i ustawienia statku; rozpad po przekroczeniu granicy.
    void updateHeating(double density, double speed, double hullRadius, double cosAngle, double dt);

    void event(FlightEventType t, const std::string& text, float strength = 0.0f);
    void event(FlightEventType t, const std::string& text, const Vec3& pos, float strength);

    SolarSystem system_;
    std::vector<std::shared_ptr<const PlanetTerrain>> terrains_;
    Vessel vessel_;
    PhysicsWorld physics_;

    double time_ = 0.0;
    int refBody_ = kHome;
    MotionMode mode_ = MotionMode::Surface;
    DVec3 origin_{};          // początek bańki względem refBody
    DVec3 frameVel_{};        // prędkość bańki (FreeFall)

    BodyId ship_ = kInvalidBody;
    Vec3 shipOffset_{};
    Vec3 inertiaPerMass_{};
    Quaternion holdAttitude_{};
    bool holdValid_ = false;

    std::vector<Debris> debris_;
    ParkedStage parked_;
    std::vector<PadBody> pad_;
    std::vector<JointId> clamps_;
    JointId armHinge_ = -1;
    BodyId anchor_ = kInvalidBody;
    struct TileBody {
        BodyId id = kInvalidBody;
        DVec3 position{};
    };
    std::unordered_map<uint64_t, TileBody> tiles_;

    double accumulator_ = 0.0;
    int warpIndex_ = 0;
    double warpStop_ = 0.0;
    bool rails_ = false;
    double railsStopTime_ = 0.0;     // węzeł - tu kończą się szyny (wysokość i strefę sprawdza każdy krok)

    bool landed_ = false, destroyed_ = false, launched_ = false;
    double restTimer_ = 0.0, landTime_ = 0.0;
    double touchSpeed_ = 0.0;
    bool touching_ = false;          // statek dotyka gruntu (od pierwszego kontaktu do oderwania się)
    double thrust_ = 0.0, dynamicPressure_ = 0.0, gForce_ = 0.0;
    HeatState heat_{};
    bool heatWarned_ = false, shieldWarned_ = false;   // ostrzeżenia raz (z histerezą), nie co krok
    bool nodeLocked_ = false;
    DVec3 nodeRemaining_{};
    // Pamięć nodeState(): dla jakiego węzła i ciała, i czy od tamtej pory nie działał napęd.
    mutable OrbitState nodeCacheState_{};
    mutable double nodeCacheTime_ = -1.0;
    mutable int nodeCacheBody_ = -1;
    mutable bool nodeCacheValid_ = false;

    std::vector<FlightEvent> events_;
};

// Obrót przenoszący oś +Y statku na kierunek dir (najkrótszą drogą).
Quaternion rotationTo(const DVec3& dir);
// Obrót przenoszący oś from na to.
Quaternion rotationBetween(const Vec3& from, const Vec3& to);

} // namespace space
