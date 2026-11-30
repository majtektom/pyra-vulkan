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
    // Orbita ciała to lekko zmienna elipsa wokół orbity początkowej (ephemeris.h) - zapas kOrbitSpread.
    constexpr double kOrbitSpread = 0.12;
    if (el.periapsis > c.orbitRadius * (1.0 + kOrbitSpread) + c.soi) return -1.0;
    if (el.closed() && el.apoapsis < c.orbitRadius * (1.0 - kOrbitSpread) - c.soi) return -1.0;
    auto gap = [&](double t) { return length(propagate(s, mu, t - t0).r - system_.relativeState(child, t).r) - c.soi; };
    // Krok próbkowania z granic prędkości: przez strefę (2 x soi) przelatujemy nie szybciej niż z prędkością względną.
    const double vMax = std::sqrt(std::max(1.0, 2.0 * mu / std::max(c.orbitRadius * (1.0 - kOrbitSpread) - c.soi, el.periapsis) + 2.0 * el.energy)) +
                        c.angularSpeed * c.orbitRadius * (1.0 + kOrbitSpread);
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
    if (perturbed_) return predictPerturbed(s0, body0, t0, nodes, maxSegments);
    std::vector<TrajectorySegment> out;
    OrbitState s = s0;
    int body = body0;
    double t = t0;
    size_t node = 0;
    while (node < nodes.size() && nodes[node].time < t) ++node;
    while (static_cast<int>(out.size()) < maxSegments) {
        // Wokół gwiazdy loty trwają dłużej (do Szronu ponad 10 dni) - tam odcinek może sięgać dalej.
        const double horizon = system_.body(body).parent < 0 ? 4.0e6 : 4.0e5;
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

OrbitState TrajectorySegment::at(double t) const {
    if (samples.size() < 2) return propagate(start, elements.mu, t - tStart);
    // Poza próbkami - stożkowa od najbliższej (np. orbita rysowana w kółko dalej niż prognoza).
    if (t <= samples.front().t) return propagate({samples.front().r, samples.front().v}, elements.mu, t - samples.front().t);
    if (t >= samples.back().t) return propagate({samples.back().r, samples.back().v}, elements.mu, t - samples.back().t);
    // Sąsiednie próbki i wielomian Hermite'a: trzecia potęga, która na obu końcach ma właściwe położenie i prędkość.
    const auto it = std::upper_bound(samples.begin(), samples.end(), t, [](double x, const PathSample& p) { return x < p.t; });
    const PathSample& b = *it;
    const PathSample& a = *(it - 1);
    const double h = b.t - a.t;
    if (h <= 0.0) return {a.r, a.v};
    const double u = (t - a.t) / h, u2 = u * u, u3 = u2 * u;
    const double h00 = 2.0 * u3 - 3.0 * u2 + 1.0, h10 = u3 - 2.0 * u2 + u, h01 = -2.0 * u3 + 3.0 * u2, h11 = u3 - u2;
    const double d00 = 6.0 * u2 - 6.0 * u, d10 = 3.0 * u2 - 4.0 * u + 1.0, d01 = -6.0 * u2 + 6.0 * u, d11 = 3.0 * u2 - 2.0 * u;
    return {a.r * h00 + a.v * (h10 * h) + b.r * h01 + b.v * (h11 * h), (a.r * d00 + b.r * d01) / h + a.v * d10 + b.v * d11};
}

bool lowestPoint(const TrajectorySegment& seg, double& time, double& distance) {
    if (seg.samples.size() < 2 || seg.end == SegmentEnd::Impact) {
        // Stożkowa: perycentrum wzorem; uderzenie - perycentrum orbity chwilowej w chwili uderzenia (tor "w środek" ciała).
        const OrbitState from = seg.samples.size() >= 2 ? OrbitState{seg.samples.back().r, seg.samples.back().v} : seg.start;
        const double t0 = seg.samples.size() >= 2 ? seg.samples.back().t : seg.tStart;
        const OrbitElements el = seg.samples.size() >= 2 ? computeElements(from, seg.elements.mu) : seg.elements;
        const double dt = el.timeToPeriapsis;
        if (dt < 0.0 || (t0 + dt > seg.tEnd + 1.0 && seg.end != SegmentEnd::Impact)) return false;
        time = t0 + dt;
        distance = el.periapsis;
        return true;
    }
    // Tor zaburzony: najniższa próbka, potem złoty podział między jej sąsiadami.
    size_t bi = 0;
    double bd = 1e300;
    for (size_t i = 0; i < seg.samples.size(); ++i) {
        const double d = length(seg.samples[i].r);
        if (d < bd) {
            bd = d;
            bi = i;
        }
    }
    double a = seg.samples[bi > 0 ? bi - 1 : 0].t, b = seg.samples[std::min(bi + 1, seg.samples.size() - 1)].t;
    for (int k = 0; k < 40; ++k) {
        const double m1 = a + (b - a) * 0.382, m2 = a + (b - a) * 0.618;
        if (length(seg.at(m1).r) < length(seg.at(m2).r)) b = m2;
        else a = m1;
    }
    time = 0.5 * (a + b);
    distance = length(seg.at(time).r);
    return true;
}

ClosestApproach TrajectoryPredictor::closestApproach(const std::vector<TrajectorySegment>& path, int target) const {
    ClosestApproach best;
    for (const TrajectorySegment& seg : path) {
        // Wewnątrz strefy celu najmniejsza odległość to perycentrum odcinka (prawdziwego toru, gdy zaburzony).
        if (seg.body == target) {
            double t = 0.0, d = 0.0;
            if (lowestPoint(seg, t, d) && d < best.distance) best = {true, t, d};
            continue;
        }
        if (system_.body(target).parent != seg.body) continue;
        // Chwile próbek toru zaburzonego (gęściej tam, gdzie tor szybko się zmienia), dla stożkowej - 400 równych kroków.
        auto dist = [&](double t) { return length(seg.at(t).r - system_.relativeState(target, t).r); };
        const bool sampled = seg.samples.size() >= 2;
        const int count = sampled ? static_cast<int>(seg.samples.size()) - 1 : 400;
        auto timeAt = [&](int i) { return sampled ? seg.samples[static_cast<size_t>(i)].t : seg.tStart + (seg.tEnd - seg.tStart) * i / count; };
        int bi = 0;
        double bd = 1e30;
        for (int i = 0; i <= count; ++i) {
            const double d = dist(timeAt(i));
            if (d < bd) {
                bd = d;
                bi = i;
            }
        }
        double a = timeAt(std::max(0, bi - 1)), b = timeAt(std::min(count, bi + 1));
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
