#pragma once
/**
 * trajectory.h - prognoza toru: kolejne odcinki stożkowe przez strefy wpływu, z zaplanowanymi manewrami.
 *
 * Każdy odcinek (TrajectorySegment) to zwykła orbita wokół jednego ciała, ważna od tStart do tEnd. Kończy się zdarzeniem:
 * wyjściem ze strefy wpływu, wejściem w strefę księżyca/planety, zderzeniem z powierzchnią, wejściem w atmosferę albo
 * zaplanowanym zapłonem. Z tego samego kodu korzystają mapa (rysowanie), komputer pokładowy (planowanie poprawek)
 * i przyspieszenie czasu (kiedy zwolnić).
 */
#include <vector>

#include "sim/bodies.h"

namespace space {

// Węzeł manewru: w chwili `time` zmień prędkość o dv = (prograde, normal, radial) m/s.
struct ManeuverNode {
    double time = 0.0;
    DVec3 dv{};   // x - prograde, y - normalny, z - radialny (w ramce orbity w chwili zapłonu)
};

// Zmiana prędkości w układzie świata dla stanu s.
DVec3 nodeDeltaV(const ManeuverNode& node, const OrbitState& s);

enum class SegmentEnd { None, SoiExit, SoiEnter, Impact, Maneuver };

struct TrajectorySegment {
    int body = kHome;
    double tStart = 0.0, tEnd = 0.0;
    OrbitState start{};          // stan w tStart względem body
    OrbitElements elements{};
    SegmentEnd end = SegmentEnd::None;
    int nextBody = -1;           // SoiEnter / SoiExit: dokąd
    [[nodiscard]] OrbitState at(double t) const { return propagate(start, elements.mu, t - tStart); }
};

// Największe zbliżenie do wybranego ciała znalezione na torze.
struct ClosestApproach {
    bool valid = false;
    double time = 0.0;
    double distance = 1e30;   // od środka ciała
};

class TrajectoryPredictor {
public:
    explicit TrajectoryPredictor(const SolarSystem& system) : system_(system) {}

    // Tor od stanu `s` wokół ciała `body` w chwili t. nodes - posortowane po czasie. maxSegments - ile odcinków.
    [[nodiscard]] std::vector<TrajectorySegment> predict(const OrbitState& s, int body, double t, const std::vector<ManeuverNode>& nodes,
                                                         int maxSegments = 6) const;
    // Najbliższe zderzenie z powierzchnią / wejście / wyjście z odcinka stożkowego (bez manewrów).
    [[nodiscard]] TrajectorySegment nextEvent(const OrbitState& s, int body, double t, double tLimit) const;
    // Największe zbliżenie toru do obiektu krążącego wokół `body` (stan q w chwili tq) - czekającego stopnia.
    [[nodiscard]] ClosestApproach closestToOrbit(const std::vector<TrajectorySegment>& path, int body, const OrbitState& q, double tq) const;
    // Największe zbliżenie toru do ciała `target`.
    [[nodiscard]] ClosestApproach closestApproach(const std::vector<TrajectorySegment>& path, int target) const;

private:
    // Chwila wejścia w strefę wpływu dziecka `child` w przedziale [t0, t1]; < 0 - brak.
    [[nodiscard]] double findSoiEntry(const OrbitState& s, int body, int child, double t0, double t1) const;
    const SolarSystem& system_;
};

} // namespace space
