// Prognoza toru metodą stref wpływu (patched conics).
#include "sim/trajectory.h"

#include <algorithm>
#include <cmath>

namespace space {

DVec3 nodeDeltaV(const ManeuverNode& node, const OrbitState& s) {
    const OrbitFrame f = orbitFrame(s);
    return f.prograde * node.dv.x + f.normal * node.dv.y + f.radial * node.dv.z;
}

// Wejście w strefę dziecka: próbkujemy odległość co krok (krótszy niż czas przelotu przez strefę), a minima lokalne i
// przejście przez promień strefy doprecyzowujemy bisekcją. Szybki test: tor nie sięga orbity dziecka - nie liczymy wcale.
double TrajectoryPredictor::findSoiEntry(const OrbitState& s, int body, int child, double t0, double t1) const {
    const CelestialBody& c = system_.body(child);
    const double mu = system_.body(body).mu;
    const OrbitElements el = computeElements(s, mu);
    if (el.periapsis > c.orbitRadius + c.soi) return -1.0;
    if (el.closed() && el.apoapsis < c.orbitRadius - c.soi) return -1.0;
    auto gap = [&](double t) { return length(propagate(s, mu, t - t0).r - system_.relativeState(child, t).r) - c.soi; };
    // Krok próbkowania z granic prędkości: przez strefę (2 x soi) przelatujemy nie szybciej niż z prędkością względną.
    const double vMax = std::sqrt(std::max(1.0, 2.0 * mu / std::max(c.orbitRadius - c.soi, el.periapsis) + 2.0 * el.energy)) +
                        c.angularSpeed * c.orbitRadius;
    const double span = t1 - t0;
    const int samples = std::clamp(static_cast<int>(span / (0.35 * c.soi / vMax)), 64, 1600);
    double tPrev = t0, gPrev = gap(t0), tPrev2 = t0, gPrev2 = gPrev;
    for (int i = 1; i <= samples; ++i) {
        const double t = t0 + span * i / samples;
        const double g = gap(t);
        double tIn = -1.0;
        if (g < 0.0 && gPrev >= 0.0) {
            tIn = t;
        } else if (i >= 2 && gPrev < gPrev2 && gPrev < g && gPrev > 0.0 && gPrev < c.soi * 1.5) {
            // Minimum lokalne między próbkami mogło zejść poniżej zera - złoty podział.
            double a = tPrev2, b = t;
            for (int k = 0; k < 40; ++k) {
                const double m1 = a + (b - a) * 0.382, m2 = a + (b - a) * 0.618;
                if (gap(m1) < gap(m2)) b = m2;
                else a = m1;
            }
            const double tm = 0.5 * (a + b);
            if (gap(tm) < 0.0) {
                tIn = tm;
                tPrev = tPrev2;
            }
        }
        if (tIn > 0.0) {
            double lo = tPrev, hi = tIn;
            for (int k = 0; k < 60; ++k) {
                const double mid = 0.5 * (lo + hi);
                (gap(mid) < 0.0 ? hi : lo) = mid;
            }
            return hi;
        }
        tPrev2 = tPrev;
        gPrev2 = gPrev;
        tPrev = t;
        gPrev = g;
    }
    return -1.0;
}

TrajectorySegment TrajectoryPredictor::nextEvent(const OrbitState& s, int body, double t, double tLimit) const {
    const CelestialBody& b = system_.body(body);
    TrajectorySegment seg;
    seg.body = body;
    seg.tStart = t;
    seg.start = s;
    seg.elements = computeElements(s, b.mu);
    double tEnd = tLimit;
    // Orbita zamknięta bez zdarzeń powtarza się - wystarczy kilka obiegów (dzieci się poruszają, więc nie jeden).
    if (seg.elements.closed()) tEnd = std::min(tEnd, t + seg.elements.period * 1.02);
    if (seg.elements.periapsis < b.radius) {
        const double dt = timeToRadius(s, b.mu, b.radius, false);
        if (dt >= 0.0 && t + dt < tEnd) {
            tEnd = t + dt;
            seg.end = SegmentEnd::Impact;
        }
    }
    if (b.parent >= 0 && seg.elements.apoapsis > b.soi) {
        const double dt = timeToRadius(s, b.mu, b.soi, true);
        if (dt >= 0.0 && t + dt < tEnd) {
            tEnd = t + dt;
            seg.end = SegmentEnd::SoiExit;
            seg.nextBody = b.parent;
        }
    }
    for (int child = 0; child < system_.count(); ++child) {
        if (system_.body(child).parent != body) continue;
        // Dla orbity zamkniętej szukamy spotkania dalej niż jeden obieg (cel nadlatuje powoli).
        const double limit = seg.end == SegmentEnd::None && seg.elements.closed() ? std::min(tLimit, t + seg.elements.period * 1.5) : tEnd;
        const double te = findSoiEntry(s, body, child, t, limit);
        if (te > t + 1e-3 && te < std::max(tEnd, limit)) {
            tEnd = te;
            seg.end = SegmentEnd::SoiEnter;
            seg.nextBody = child;
        }
    }
    seg.tEnd = tEnd;
    return seg;
}

std::vector<TrajectorySegment> TrajectoryPredictor::predict(const OrbitState& s0, int body0, double t0,
                                                            const std::vector<ManeuverNode>& nodes, int maxSegments) const {
    std::vector<TrajectorySegment> out;
    OrbitState s = s0;
    int body = body0;
    double t = t0;
    size_t node = 0;
    while (node < nodes.size() && nodes[node].time < t) ++node;
    while (static_cast<int>(out.size()) < maxSegments) {
        // Wokół gwiazdy loty trwają dłużej (do Szronu ponad 10 dni) - tam odcinek może sięgać dalej.
        const double horizon = system_.body(body).parent < 0 ? 2.0e6 : 4.0e5;
        TrajectorySegment seg = nextEvent(s, body, t, t + horizon);
        if (node < nodes.size() && (seg.end == SegmentEnd::None || nodes[node].time < seg.tEnd)) {
            // Zapłon przed najbliższym zdarzeniem: odcinek kończy się w węźle.
            if (nodes[node].time - t > 1e-6 || out.empty()) {
                seg.tEnd = nodes[node].time;
                seg.end = SegmentEnd::Maneuver;
                out.push_back(seg);
            }
            s = propagate(s, system_.body(body).mu, nodes[node].time - t);
            s.v += nodeDeltaV(nodes[node], s);
            t = nodes[node].time;
            ++node;
            continue;
        }
        out.push_back(seg);
        if (seg.end == SegmentEnd::None || seg.end == SegmentEnd::Impact) break;
        s = system_.convert(seg.at(seg.tEnd), body, seg.nextBody, seg.tEnd);
        t = seg.tEnd;
        body = seg.nextBody;
    }
    return out;
}

ClosestApproach TrajectoryPredictor::closestToOrbit(const std::vector<TrajectorySegment>& path, int body, const OrbitState& q, double tq) const {
    ClosestApproach best;
    const double mu = system_.body(body).mu;
    for (const TrajectorySegment& seg : path) {
        if (seg.body != body) continue;
        auto dist = [&](double t) { return length(seg.at(t).r - propagate(q, mu, t - tq).r); };
        // Zamknięta orbita bez dalszych zdarzeń trwa - patrzymy dwa obiegi naprzód.
        const double end = seg.end == SegmentEnd::None && seg.elements.closed() ? seg.tStart + 2.0 * seg.elements.period : seg.tEnd;
        constexpr int samples = 240;
        const double step = (end - seg.tStart) / samples;
        for (int i = 0; i <= samples; ++i) {
            const double t = seg.tStart + step * i, d = dist(t);
            if (d < best.distance) best = {true, t, d};
        }
        double a = std::max(seg.tStart, best.time - step), b = std::min(end, best.time + step);
        if (best.time < seg.tStart || best.time > end) continue;
        for (int k = 0; k < 36; ++k) {
            const double m1 = a + (b - a) * 0.382, m2 = a + (b - a) * 0.618;
            if (dist(m1) < dist(m2)) b = m2;
            else a = m1;
        }
        const double t = 0.5 * (a + b), d = dist(t);
        if (d < best.distance) best = {true, t, d};
    }
    return best;
}

ClosestApproach TrajectoryPredictor::closestApproach(const std::vector<TrajectorySegment>& path, int target) const {
    ClosestApproach best;
    for (const TrajectorySegment& seg : path) {
        // Wewnątrz strefy celu najmniejsza odległość to perycentrum odcinka.
        if (seg.body == target) {
            const double dt = seg.elements.timeToPeriapsis;
            if (dt >= 0.0 && (seg.tStart + dt <= seg.tEnd + 1.0 || seg.end == SegmentEnd::Impact) && seg.elements.periapsis < best.distance) {
                best = {true, seg.tStart + dt, seg.elements.periapsis};
            }
            continue;
        }
        if (system_.body(target).parent != seg.body) continue;
        const int samples = 400;
        auto dist = [&](double t) { return length(seg.at(t).r - system_.relativeState(target, t).r); };
        double bt = seg.tStart, bd = 1e30;
        for (int i = 0; i <= samples; ++i) {
            const double t = seg.tStart + (seg.tEnd - seg.tStart) * i / samples;
            const double d = dist(t);
            if (d < bd) {
                bd = d;
                bt = t;
            }
        }
        const double step = (seg.tEnd - seg.tStart) / samples;
        double a = std::max(seg.tStart, bt - step), b = std::min(seg.tEnd, bt + step);
        for (int k = 0; k < 40; ++k) {
            const double m1 = a + (b - a) * 0.382, m2 = a + (b - a) * 0.618;
            if (dist(m1) < dist(m2)) b = m2;
            else a = m1;
        }
        const double d = dist(0.5 * (a + b));
        if (d < best.distance) best = {true, 0.5 * (a + b), d};
    }
    return best;
}

} // namespace space
