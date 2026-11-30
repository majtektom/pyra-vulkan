#pragma once
/**
 * autopilot.h - komputer pokładowy: prowadzi pojedynczy etap (start, manewr, lądowanie) albo całą misję.
 *
 * Autopilot steruje statkiem TYLKO tak, jak gracz: przepustnica, kierunek dzioba, odrzucanie stopni, przyspieszenie
 * czasu. Nie przesuwa statku ani nie zmienia prędkości - jeśli coś pójdzie źle, statek się rozbije.
 */
#include <future>
#include <optional>
#include <string>

#include "sim/flight_sim.h"
#include "sim/planner.h"

namespace space {

// Lagrange - lot do punktu L1 księżyca sim.targetBody (z orbity jego planety) i utrzymanie się w nim (planner_lagrange.cpp).
enum class AutoTask { None, Launch, ExecuteNode, Land, Dock, Mission, Lagrange };

class Autopilot {
public:
    explicit Autopilot(FlightSim& sim) : sim_(sim), planner_(sim.system()) {}

    void start(AutoTask task);
    void stop();
    // Wołać co klatkę przed FlightSim::update. dt - czas rzeczywisty klatki.
    void update(double dt);

    [[nodiscard]] AutoTask task() const { return task_; }
    [[nodiscard]] bool active() const { return task_ != AutoTask::None; }
    [[nodiscard]] const std::string& status() const { return status_; }
    [[nodiscard]] bool failed() const { return failed_; }
    [[nodiscard]] bool missionDone() const { return missionDone_; }
    // Wolno autopilotowi przyspieszać czas (gracz może woleć sam).
    bool allowWarp = true;
    double orbitAltitude = 45000.0;
    // Przed lądowaniem zostawić drugi stopień na orbicie (zamiast odrzucić go przy hamowaniu), a w drodze powrotnej do niego zacumować.
    bool keepStage = false;
    // Nachylenie orbity przy starcie autopilotem L [rad]: 0 - na wschód, 90° - biegunowa (na północ). Cała misja leci zawsze z obiegiem planet.
    double launchInclination = 0.0;
    // Lądować przy bazie (gdy orbita nad nią przechodzi); inaczej - w równym, oświetlonym miejscu.
    bool aimAtBase = true;
    // Lot na inną planetę z asystą grawitacyjną (Planner::bestAssist), gdy jest tańsza; plan liczy się w tle (kilka sekund).
    bool useAssist = false;
    // Plan przelotu (asysta albo wprost + dopracowanie w pełnym modelu) w osobnym wątku - gra płynie dalej. Domyślnie wyłączone:
    // testy bez okna liczą od razu, wtedy wynik nie zależy od szybkości komputera; gra włącza to w SpaceApp::initialize.
    bool asyncPlanning = false;

private:
    enum class Step {
        Idle, Ascent, Coast, Node, PlanTransfer, TransferNode, WaitExit, PlanCorrection, CorrectionNode, WaitEncounter,
        TuneNode, WaitCapture, CaptureNode, Deorbit, DeorbitNode, Entry, Chute, Braking, Descent, Touchdown, Rendezvous, Docking, MoonFlyby, FlybyNode,
        KeepOrbit, L1Plan, L1Node, L1Hold, L1HoldNode, Done
    };
    void setStep(Step s, const std::string& status);
    void fail(const std::string& why);
    void finish(const std::string& text);
    void point(const DVec3& dir);
    void release();
    [[nodiscard]] double alignment(const DVec3& dir) const;   // cosinus kąta dziób - kierunek
    bool autoStage();                                          // true - stopień właśnie odrzucony
    void throttleTo(double t) { sim_.controls.throttle = t; }
    void warpTo(double t);

    [[nodiscard]] double parkingAltitude() const;
    // Normalna orbity, na którą prowadzi start z obecnego miejsca, z zadanym nachyleniem.
    [[nodiscard]] DVec3 launchNormal(double inclination) const;
    void updateAscent();
    void updateCoast();
    bool updateNode(double dt);     // true - manewr wykonany
    void startDescent();
    [[nodiscard]] bool clearOfMoons(const OrbitState& s, const ManeuverNode& node) const;
    void updateBraking();
    void updateDescent(double dt);
    void updateEntry(double dt);    // wejście w atmosferę: hamuje powietrze, potem spadochron
    void updateChute();
    void updateDocking(double dt);
    // Nieplanowane wejście w strefę księżyca: omija jego powierzchnię i czeka na wyjście. true - statek jest w takiej strefie.
    // W strefie ciała, które nie jest ani startem, ani celem (przelot obok księżyca albo planety)?
    bool inForeignBody() const;
    // Na torze jest jeszcze przelot obok innego ciała niż cel (asysta) - korekty liczy wtedy correctionVia.
    [[nodiscard]] bool flybyAhead() const;
    // Korekta, która zachowuje (albo odzyskuje) zaplanowany przelot obok assistBody_.
    [[nodiscard]] std::optional<ManeuverNode> assistCorrection(const OrbitState& s, double now);
    void updateFlyby(double dt);
    // Przesuwanie silniczkami: dąży do prędkości względem stopnia.
    void translateTo(const DVec3& wantVelocity, const DVec3& velocity);
    // Gdzie lądownik zejdzie na spadochronie (kierunek od środka planety), licząc opór; false - odbije się od atmosfery.
    [[nodiscard]] bool predictEntry(const OrbitState& start, DVec3& dir, double startTime = -1.0) const;
    [[nodiscard]] double entryPeriapsis(int body) const;       // perycentrum do zejścia w atmosferę
    // Symulacja hamowania pełnym ciągiem wstecz: wysokość nad gruntem, na której statek się zatrzyma (< 0 - rozbije się).
    [[nodiscard]] double brakeStopHeight(double& stopTime) const;
    [[nodiscard]] DVec3 flatSpot(double radius) const;
    // Gdzie wyląduje statek po zejściu z orbity węzłem `node` (hamowanie jak w updateBraking); false - nie da się policzyć.
    // exact - lot po zapłonie w dokładnym modelu grawitacji (wolniej; do dostrojenia chwili zapłonu), inaczej stożkowa.
    [[nodiscard]] double timeToSoiExit() const;
    [[nodiscard]] bool orbitDecaysBefore(double time) const;
    [[nodiscard]] int correctionAim(int target) const;
    [[nodiscard]] bool landingPoint(const ManeuverNode& node, DVec3& where, bool exact = false) const;
    [[nodiscard]] bool baseUnderTrack() const;   // baza leży pod torem obecnej orbity         // najrówniejsze miejsce w pobliżu (kierunek od środka planety)

    FlightSim& sim_;
    Planner planner_;
    AutoTask task_ = AutoTask::None;
    Step step_ = Step::Idle;
    std::string status_;
    bool failed_ = false, missionDone_ = false;
    double timer_ = 0.0;
    double simStart_ = 0.0;
    DVec3 nodeDir_{};
    bool burning_ = false;
    double lastCheck_ = -1e9, stopHeight_ = 0.0;
    double lastHoldBurn_ = -1e9;   // utrzymanie L1: chwila ostatniego zapłonu
    void updateLagrange(double dt);
    DVec3 spot_{};
    int corrections_ = 0, rendezvousTries_ = 0, captures_ = 0, retunes_ = 0, keeps_ = 0, avoids_ = 0;   // zapłony wejścia na orbitę, korekty perycentrum, utrzymanie orbity, omijanie przy przelocie
    bool keepChecked_ = false;   // w tym kroku sprawdziliśmy już, czy orbita dotrwa do zapłonu
    int originBody_ = kHome;     // skąd odlatujemy (wejście w strefę innego ciała = przelot)
    std::future<std::optional<TransferPlan>> planning_;   // plan z asystą liczony w tle
    std::string planningText_;
    int assistBody_ = -1;        // zaplanowany przelot (asysta), dopóki statek go nie minie
    double assistPeri_ = 0.0;    // zaplanowane perycentrum przy nim [m]
    double assistArrival_ = 0.0; // planowana chwila przylotu do celu
    int assistTurn_ = 1;         // strona przelotu (FlybyInfo::turn)
    int flybyMid_ = 0;           // korekta w połowie drogi do przelotu: 0 - jeszcze nie, 1 - lecę do połowy, 2 - zrobiona
    int targetMid_ = 0;          // to samo w drodze do celu
    bool flybyFixed_ = false;
    int flybyBody_ = -1;         // ciało, obok którego właśnie przelatujemy    // korekta po wejściu w strefę mijanego ciała już policzona
    bool fixedOrbit_ = false;
    bool directEntry_ = false;
    DVec3 ascentNormal_{0.0, 1.0, 0.0};   // płaszczyzna, w której leci start   // brak paliwa na orbitę - prosto w atmosferę celu
};

} // namespace space
