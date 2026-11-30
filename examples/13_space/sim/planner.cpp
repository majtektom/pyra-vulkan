// Planowanie manewrów wokół jednego ciała: okrąg, zmiana apsyd, Hohmann, nachylenie, spotkanie na orbicie.
#include "sim/planner.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace space {

ManeuverNode Planner::circularize(const OrbitState& s, int body, double t, bool atApoapsis) const {
    const double mu = system_.body(body).mu;
    const OrbitElements el = computeElements(s, mu);
    ManeuverNode n;
    n.time = t + (atApoapsis ? el.timeToApoapsis : el.timeToPeriapsis);
    const OrbitState at = propagate(s, mu, n.time - t);
    n.dv.x = std::sqrt(mu / length(at.r)) - length(at.v);
    return n;
}

ManeuverNode Planner::circularizeAt(const OrbitState& s, int body, double t, double time) const {
    const double mu = system_.body(body).mu;
    const OrbitState at = propagate(s, mu, time - t);
    // Docelowa prędkość: okrąg na obecnej wysokości, w tej samej płaszczyźnie i w tę samą stronę (składowa pionowa znika).
    const DVec3 up = normalize(at.r);
    const DVec3 along = normalize(rejectFrom(at.v, up));
    const DVec3 change = along * std::sqrt(mu / length(at.r)) - at.v;
    const OrbitFrame f = orbitFrame(at);
    return {time, {dot(change, f.prograde), dot(change, f.normal), dot(change, f.radial)}};
}

std::optional<ManeuverNode> Planner::setOppositeApsis(const OrbitState& s, int body, double t, bool atApoapsis, double radius,
                                                      std::string& text) const {
    const double mu = system_.body(body).mu;
    const OrbitElements el = computeElements(s, mu);
    if (atApoapsis && !el.closed()) {
        text = "Tor ucieczki nie ma apocentrum";
        return std::nullopt;
    }
    ManeuverNode n;
    n.time = t + (atApoapsis ? el.timeToApoapsis : el.timeToPeriapsis);
    if (el.closed() && n.time < t + kLead) n.time += el.period;   // za blisko - następny obieg
    if (n.time < t) {
        text = "Perycentrum już minęło";
        return std::nullopt;
    }
    const OrbitState at = propagate(s, mu, n.time - t);
    const double r = length(at.r);
    if (r < system_.body(body).radius) {
        text = "Zapłon wypadłby pod powierzchnią";
        return std::nullopt;
    }
    n.dv.x = std::sqrt(mu * (2.0 / r - 2.0 / (r + radius))) - length(at.v);
    return n;
}

std::optional<HohmannPlan> Planner::hohmann(const OrbitState& s, int body, double t, double radius, std::string& text) const {
    const double mu = system_.body(body).mu;
    const OrbitElements el = computeElements(s, mu);
    if (!el.closed() || el.periapsis < system_.body(body).radius) {
        text = "Najpierw wejdź na orbitę";
        return std::nullopt;
    }
    std::optional<HohmannPlan> best;
    // Z elipsy można ruszyć z perycentrum albo z apocentrum - liczymy oba i bierzemy tańsze. Prawie okrąg nie ma wyraźnych
    // apsyd, a każde jego miejsce jest tak samo dobre - zapłon jak najwcześniej.
    const bool circular = el.e < 0.005;
    for (const bool atApoapsis : {false, true}) {
        HohmannPlan p;
        if (circular) {
            p.first.time = t + kLead;
        } else {
            p.first.time = t + (atApoapsis ? el.timeToApoapsis : el.timeToPeriapsis);
            if (p.first.time < t + kLead) p.first.time += el.period;
        }
        OrbitState at = propagate(s, mu, p.first.time - t);
        const double r = length(at.r), a = 0.5 * (r + radius);
        p.first.dv.x = std::sqrt(mu * (2.0 / r - 1.0 / a)) - length(at.v);   // vis-viva na elipsie przelotowej
        at.v += nodeDeltaV(p.first, at);
        // Drugi zapłon pół obiegu elipsy dalej: pełna różnica do prędkości kołowej (z drobną składową pionową).
        p.second.time = p.first.time + kPi * std::sqrt(a * a * a / mu);
        const OrbitState end = propagate(at, mu, p.second.time - p.first.time);
        const DVec3 horizontal = normalize(rejectFrom(end.v, normalize(end.r)));
        const DVec3 dv = horizontal * std::sqrt(mu / length(end.r)) - end.v;
        const OrbitFrame f = orbitFrame(end);
        p.second.dv = {dot(dv, f.prograde), dot(dv, f.normal), dot(dv, f.radial)};
        if (!best || p.totalDv() < best->totalDv()) best = p;
        if (circular) break;
    }
    if (best->totalDv() < 0.5) {
        text = "Statek jest już na tej orbicie";
        return std::nullopt;
    }
    return best;
}

// Dwa zapłony jak przy przelocie międzyplanetarnym, tylko wokół jednej planety: dla wielu par (chwila startu, czas lotu) zagadnienie
// Lamberta daje tor, którym statek i stopień spotkają się w tym samym miejscu; wybieramy najtańszą.
std::optional<HohmannPlan> Planner::rendezvous(const OrbitState& s, const OrbitState& q, int body, double t, std::string& text) const {
    const CelestialBody& b = system_.body(body);
    const OrbitElements me = computeElements(s, b.mu), st = computeElements(q, b.mu);
    if (!me.closed() || me.periapsis < b.radius) {
        text = "Najpierw wejdź na orbitę";
        return std::nullopt;
    }
    const DVec3 n = normalize(me.h);
    const double floor = b.radius + std::max(b.atmosphere.height, b.maxTerrain) + 500.0;
    const double meanPeriod = 0.5 * (me.period + st.period);
    // Dogonienie trwa tyle, ile różnica okresów pozwala (okres synodyczny), ale szukamy najwyżej 25 obiegów naprzód.
    const double synodic = me.period * st.period / std::max(1.0, std::abs(me.period - st.period));
    const double horizon = std::min(synodic * 1.1, 25.0 * meanPeriod);
    double best = 1e30, bestDep = 0.0, bestTof = 0.0;
    auto evaluate = [&](double dep, double tof) {
        if (dep < t + kLead || tof < 0.1 * meanPeriod) return;
        const OrbitState a = propagate(s, b.mu, dep - t), c = propagate(q, b.mu, dep + tof - t);
        DVec3 v1, v2;
        if (!solveLambert(a.r, c.r, tof, b.mu, n, v1, v2)) return;
        // Tor nie może zahaczyć o górę ani atmosferę (chyba że jego perycentrum nie leży na trasie - tego nie sprawdzamy).
        if (computeElements({a.r, v1}, b.mu).periapsis < floor) return;
        const double cost = length(v1 - a.v) + length(v2 - c.v) + (dep + tof - t) / meanPeriod * 0.6;   // drobna kara za czekanie
        if (cost < best) {
            best = cost;
            bestDep = dep;
            bestTof = tof;
        }
    };
    constexpr int kDep = 140, kTof = 26;
    for (int i = 0; i <= kDep; ++i) {
        for (int j = 0; j <= kTof; ++j) evaluate(t + kLead + horizon * i / kDep, meanPeriod * (0.15 + 0.80 * j / kTof));
    }
    if (best > 1e29) {
        // Ta sama orbita, stopień daleko z przodu albo z tyłu: odległość sama się nie zmieni. Najpierw zmieniamy okres obiegu - niższa
        // orbita jest szybsza (doganiamy), wyższa wolniejsza (czekamy, aż stopień nas dogoni). Spotkanie planujemy potem od nowa.
        const double r = length(s.r), ahead = std::atan2(dot(cross(s.r, q.r), n), dot(s.r, q.r));
        const bool lower = ahead > 0.0 && me.periapsis - floor > 4000.0;
        const double other = lower ? std::max(floor + 1500.0, r * 0.94) : std::min(r * 1.10, b.soi * 0.8);
        const auto phasing = setOppositeApsis(s, body, t, false, other, text);
        if (!phasing) return std::nullopt;
        HohmannPlan plan;
        plan.first = *phasing;
        text = "Najpierw zmiana okresu obiegu, potem zaplanuj spotkanie jeszcze raz";
        return plan;
    }
    for (double scale = 1.0; scale > 0.002; scale *= 0.6) {
        const double d0 = bestDep, f0 = bestTof;
        for (int i = -2; i <= 2; ++i) {
            for (int j = -2; j <= 2; ++j) evaluate(d0 + horizon / kDep * 0.5 * scale * i, f0 + meanPeriod * 0.016 * scale * j);
        }
    }
    const OrbitState a = propagate(s, b.mu, bestDep - t), c = propagate(q, b.mu, bestDep + bestTof - t);
    DVec3 v1, v2;
    if (!solveLambert(a.r, c.r, bestTof, b.mu, n, v1, v2)) return std::nullopt;
    const auto node = [](double time, const DVec3& dv, const OrbitState& at) {
        const OrbitFrame f = orbitFrame(at);
        return ManeuverNode{time, {dot(dv, f.prograde), dot(dv, f.normal), dot(dv, f.radial)}};
    };
    HohmannPlan plan;
    plan.first = node(bestDep, v1 - a.v, a);
    plan.second = node(bestDep + bestTof, c.v - v2, {c.r, v2});
    text.clear();
    return plan;
}

ManeuverNode Planner::matchVelocity(const OrbitState& s, const OrbitState& q, int body, double t, double time) const {
    const double mu = system_.body(body).mu;
    const OrbitState a = propagate(s, mu, time - t), c = propagate(q, mu, time - t);
    const OrbitFrame f = orbitFrame(a);
    const DVec3 dv = c.v - a.v;
    return {time, {dot(dv, f.prograde), dot(dv, f.normal), dot(dv, f.radial)}};
}

// Zmiana płaszczyzny: w punkcie na linii węzłów obracamy wektor prędkości wokół promienia - wtedy płaszczyzna orbity obraca się wokół tej linii
// i zmienia się tylko nachylenie. Koszt 2 v sin(kąt / 2), więc wybieramy węzeł, w którym statek leci wolniej.
std::optional<ManeuverNode> Planner::changeInclination(const OrbitState& s, int body, double t, double inclination, std::string& text) const {
    const double mu = system_.body(body).mu;
    const OrbitElements el = computeElements(s, mu);
    if (!el.closed() || el.periapsis < system_.body(body).radius) {
        text = "Najpierw wejdź na orbitę";
        return std::nullopt;
    }
    std::optional<ManeuverNode> best;
    double bestCost = 1e30;
    const auto tryAt = [&](double time) {
        if (time < t + kLead) time += el.period;
        const OrbitState at = propagate(s, mu, time - t);
        const DVec3 axis = normalize(at.r);
        for (const double sign : {1.0, -1.0}) {
            // Kąt obrotu, przy którym nachylenie jest najbliższe żądanemu: przegląd co pół stopnia, potem złoty podział.
            const auto miss = [&](double a) { return std::abs(computeElements({at.r, rotateAround(at.v, axis, sign * a)}, mu).inclination - inclination); };
            double bestA = 0.0;
            for (int k = 1; k <= 360; ++k) {
                if (miss(kPi * k / 360.0) < miss(bestA)) bestA = kPi * k / 360.0;
            }
            double lo = std::max(0.0, bestA - kPi / 360.0), hi = std::min(kPi, bestA + kPi / 360.0);
            for (int k = 0; k < 50; ++k) {
                const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
                (miss(m1) < miss(m2) ? hi : lo) = miss(m1) < miss(m2) ? m2 : m1;
            }
            hi = 0.5 * (lo + hi);
            if (miss(hi) > 0.003) continue;   // z tego węzła się nie da (cel dalej niż obrót o 180°)
            const DVec3 dv = rotateAround(at.v, axis, sign * hi) - at.v;
            if (length(dv) < bestCost) {
                bestCost = length(dv);
                const OrbitFrame f = orbitFrame(at);
                best = ManeuverNode{time, {dot(dv, f.prograde), dot(dv, f.normal), dot(dv, f.radial)}};
            }
        }
    };
    if (lengthSq(el.ascendingNode) < 0.5) {
        tryAt(t + kLead);   // orbita równikowa: każdy punkt leży na "linii węzłów"
    } else {
        for (const double side : {1.0, -1.0}) {   // węzeł wstępujący i zstępujący
            const DVec3 dir = el.ascendingNode * side;
            const double nu = std::atan2(dot(dir, el.qDir), dot(dir, el.eDir));
            double dt = timeFromPeriapsis(el, nu) - timeFromPeriapsis(el, el.trueAnomaly);
            dt = std::fmod(dt, el.period);
            if (dt < 0.0) dt += el.period;
            tryAt(t + dt);
        }
    }
    if (!best) text = "Nie da się ustawić takiego nachylenia";
    else if (bestCost < 0.3) {
        text = "Orbita ma już takie nachylenie";
        return std::nullopt;
    }
    return best;
}

double Planner::safePeriapsis(int body) const {
    const CelestialBody& b = system_.body(body);
    return b.radius + std::max(b.atmosphere.height, b.maxTerrain) + std::min(15000.0, b.soi * 0.12);
}

} // namespace space
