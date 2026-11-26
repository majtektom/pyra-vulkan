// Planowanie manewrów: okrąg, zmiana apsyd, przelot międzyplanetarny, poprawki.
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

Planner::Approach Planner::approach(const OrbitState& s, int center, double t, int target, double arrival, double window) const {
    const double mu = system_.body(center).mu;
    auto dist = [&](double time) { return length(propagate(s, mu, time - t).r - system_.relativeState(target, time).r); };
    Approach best;
    const double a0 = std::max(t, arrival - window), b0 = arrival + window;
    constexpr int kSamples = 48;
    for (int i = 0; i <= kSamples; ++i) {
        const double time = a0 + (b0 - a0) * i / kSamples;
        const double d = dist(time);
        if (d < best.distance) best = {d, time};
    }
    double a = best.time - (b0 - a0) / kSamples, b = best.time + (b0 - a0) / kSamples;
    for (int k = 0; k < 36; ++k) {
        const double m1 = a + (b - a) * 0.382, m2 = a + (b - a) * 0.618;
        if (dist(m1) < dist(m2)) b = m2;
        else a = m1;
    }
    best.time = 0.5 * (a + b);
    best.distance = dist(best.time);
    return best;
}

namespace {
// Minimalizacja funkcji N zmiennych bez pochodnych (Nelder-Mead): sympleks "przeczołguje się" w dół.
template <size_t N, class F>
std::array<double, N> nelderMead(std::array<double, N> x0, std::array<double, N> step, F f, int iterations) {
    std::array<std::array<double, N>, N + 1> p;
    std::array<double, N + 1> v;
    for (size_t i = 0; i <= N; ++i) {
        p[i] = x0;
        if (i > 0) p[i][i - 1] += step[i - 1];
        v[i] = f(p[i]);
    }
    for (int it = 0; it < iterations; ++it) {
        size_t lo = 0, hi = 0;
        for (size_t i = 1; i <= N; ++i) {
            if (v[i] < v[lo]) lo = i;
            if (v[i] > v[hi]) hi = i;
        }
        std::array<double, N> c{};
        for (size_t i = 0; i <= N; ++i) {
            if (i == hi) continue;
            for (size_t k = 0; k < N; ++k) c[k] += p[i][k] / static_cast<double>(N);
        }
        auto along = [&](double k) {
            std::array<double, N> q;
            for (size_t j = 0; j < N; ++j) q[j] = c[j] + (p[hi][j] - c[j]) * k;
            return q;
        };
        const auto r = along(-1.0);
        const double vr = f(r);
        if (vr < v[lo]) {
            const auto e = along(-2.0);
            const double ve = f(e);
            p[hi] = ve < vr ? e : r;
            v[hi] = std::min(ve, vr);
            continue;
        }
        bool worseThanAll = true;
        for (size_t i = 0; i <= N; ++i) worseThanAll &= i == hi || vr >= v[i];
        if (!worseThanAll) {
            p[hi] = r;
            v[hi] = vr;
            continue;
        }
        const auto k = along(0.5);
        const double vk = f(k);
        if (vk < v[hi]) {
            p[hi] = k;
            v[hi] = vk;
            continue;
        }
        for (size_t i = 0; i <= N; ++i) {
            if (i == lo) continue;
            for (size_t j = 0; j < N; ++j) p[i][j] = 0.5 * (p[i][j] + p[lo][j]);
            v[i] = f(p[i]);
        }
    }
    size_t lo = 0;
    for (size_t i = 1; i <= N; ++i) {
        if (v[i] < v[lo]) lo = i;
    }
    return p[lo];
}
} // namespace

std::optional<TransferPlan> Planner::interplanetary(const OrbitState& s, int body, double t, int target) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& tb = system_.body(target);
    const int center = b.parent;
    if (center < 0 || tb.parent != center || body == target) return std::nullopt;
    const double muC = system_.body(center).mu;
    const OrbitElements park = computeElements(s, b.mu);
    if (!park.closed() || park.apoapsis > b.soi * 0.3 || park.periapsis < b.radius) return std::nullopt;

    // 1. Okno startowe: siatka dat i czasów przelotu wokół elipsy Hohmanna.
    const double rp = park.a;
    const double vPark = std::sqrt(b.mu / rp);
    const double at = 0.5 * (b.orbitRadius + tb.orbitRadius);
    const double hohmann = kPi * std::sqrt(at * at * at / muC);
    const double synodic = 2.0 * kPi / std::abs(b.angularSpeed - tb.angularSpeed);
    const DVec3 north{0.0, 1.0, 0.0};
    double bestCost = 1e30, bestDep = 0.0, bestTof = 0.0;
    DVec3 bestInf{}, bestInfArr{};
    const double tFirst = t + park.period * 1.2;
    auto evaluate = [&](double dep, double tof) {
        const OrbitState h = system_.relativeState(body, dep), g = system_.relativeState(target, dep + tof);
        DVec3 v1, v2;
        if (!solveLambert(h.r, g.r, tof, muC, north, v1, v2)) return;
        const double i1 = length(v1 - h.v), i2 = length(v2 - g.v);
        const double cost = std::sqrt(i1 * i1 + 2.0 * vPark * vPark) - vPark + i2 * 0.6 + (dep - tFirst) / synodic * 25.0;
        if (cost < bestCost) {
            bestCost = cost;
            bestDep = dep;
            bestTof = tof;
            bestInf = v1 - h.v;
            bestInfArr = v2 - g.v;
        }
    };
    for (int i = 0; i < 260; ++i) {
        for (int j = 0; j < 22; ++j) evaluate(tFirst + synodic * i / 260.0, hohmann * (0.75 + 0.025 * j));
    }
    if (bestCost > 1e29) return std::nullopt;
    for (double scale = 1.0; scale > 0.02; scale *= 0.5) {
        const double d0 = bestDep, f0 = bestTof;
        for (int i = -2; i <= 2; ++i) {
            for (int j = -2; j <= 2; ++j) evaluate(std::max(tFirst, d0 + synodic / 520.0 * scale * i), f0 + hohmann * 0.0125 * scale * j);
        }
    }

    // 2. Miejsce zapłonu: hiperbola o perycentrum na orbicie parkingowej wychodzi pod kątem nuInf od perycentrum.
    const DVec3 n = normalize(park.h);
    const DVec3 out = normalize(rejectFrom(bestInf, n));
    const double vInf = length(bestInf);
    // Strefa wpływu kończy się w skończonej odległości: prędkość vInf ma zostać na jej granicy (zwykle to bardzo wydłużona elipsa,
    // nie hiperbola). Kąt między perycentrum a kierunkiem lotu na granicy: anomalia granicy + odchylenie toru od promienia.
    const double vLeave = std::sqrt(vInf * vInf + 2.0 * b.mu * (1.0 / rp - 1.0 / b.soi));
    const double e = rp * vLeave * vLeave / b.mu - 1.0;
    const double nuEdge = std::acos(std::clamp((rp * (1.0 + e) / b.soi - 1.0) / e, -1.0, 1.0));
    const double flight = std::acos(std::clamp(rp * vLeave / (b.soi * vInf), 0.0, 1.0));   // kąt toru nad "poziomem" na granicy
    const double nuInf = nuEdge + (kPi * 0.5 - flight);
    const DVec3 periDir = rotateAround(out, n, -nuInf);
    double burn = bestDep;
    for (int i = 0; i < 6; ++i) {
        const DVec3 r = normalize(propagate(s, b.mu, burn - t).r);
        const double ang = std::atan2(dot(cross(r, periDir), n), dot(r, periDir));
        burn += ang / park.meanMotion;
    }
    const double vBurn = length(propagate(s, b.mu, burn - t).v);
    TransferPlan plan;
    plan.node.time = burn;
    plan.node.dv = {vLeave - vBurn, 0.0, 0.0};
    plan.departure = burn;
    plan.arrival = bestDep + bestTof;
    plan.vInfDeparture = vInf;
    plan.vInfArrival = length(bestInfArr);

    // 3. Dostrojenie: po wyjściu ze strefy wpływu tor jest trochę inny niż w uproszczeniu - poprawiamy chwilę i siłę zapłonu.
    const double window = bestTof * 0.3;
    // Koszt całego lotu: zapłon + hamowanie przy celu + przyszła korekta (minięcie daje się poprawić w drodze za ok. 0,02 m/s na km).
    // Samo "najmniejsze minięcie" nie wystarcza: trafia w cel także tor, który nadlatuje dużo za szybko.
    const double rCapture = safePeriapsis(target), vCapture = std::sqrt(tb.mu / rCapture);
    auto missOf = [&](double time, double dv) {
        OrbitState st = propagate(s, b.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        const double exit = timeToRadius(st, b.mu, b.soi, true);
        if (exit < 0.0) return Approach{1e12, plan.arrival};
        const OrbitState atExit = system_.convert(propagate(st, b.mu, exit), body, center, time + exit);
        return approach(atExit, center, time + exit, target, plan.arrival, window);
    };
    const double timeScale = park.period / 60.0;
    const auto best = nelderMead<2>({plan.node.time / timeScale, plan.node.dv.x / 5.0}, {0.6, 0.6}, [&](const std::array<double, 2>& x) {
        const double time = x[0] * timeScale, dv = x[1] * 5.0;
        if (time < t + 30.0) return 1e12;
        OrbitState st = propagate(s, b.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        const double exit = timeToRadius(st, b.mu, b.soi, true);
        if (exit < 0.0) return 1e12;
        const OrbitState out = system_.convert(propagate(st, b.mu, exit), body, center, time + exit);
        const Approach a = approach(out, center, time + exit, target, plan.arrival, window);
        const double vRel = length(propagate(out, muC, a.time - time - exit).v - system_.relativeState(target, a.time).v);
        const double capture = std::sqrt(vRel * vRel + 2.0 * tb.mu * (1.0 / rCapture - 1.0 / tb.soi)) - vCapture;
        // Poza strefą wpływu celu plan byłby bezużyteczny - tam kara jest dużo ostrzejsza.
        return std::abs(dv) + capture + std::max(0.0, a.distance - rCapture) * 2.0e-5 + std::max(0.0, a.distance - tb.soi * 0.6) * 2.0e-3;
    }, 200);
    plan.node.time = best[0] * timeScale;
    plan.node.dv.x = best[1] * 5.0;
    // Po drodze ze strefy może stać księżyc naszej planety. Wtedy przesuwamy zapłon o pełne obiegi orbity parkingowej: kierunek wylotu
    // się nie zmienia, a księżyc zdąży odjechać (mały błąd celu usunie korekta).
    if (!leavesFreely(s, body, t, plan.node)) {
        for (int k = 1; k <= 12; ++k) {
            ManeuverNode later = plan.node;
            later.time += park.period * ((k + 1) / 2) * (k % 2 == 1 ? 1.0 : -1.0);
            if (later.time < t + kLead || !leavesFreely(s, body, t, later)) continue;
            plan.node = later;
            break;
        }
    }
    const Approach a = missOf(plan.node.time, plan.node.dv.x);
    plan.miss = a.distance;
    plan.arrival = a.time;
    plan.departure = plan.node.time;
    return plan;
}

std::optional<TransferPlan> Planner::toChild(const OrbitState& s, int body, double t, int target) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& m = system_.body(target);
    if (m.parent != body) return std::nullopt;
    const OrbitElements park = computeElements(s, b.mu);
    if (!park.closed() || park.apoapsis > m.orbitRadius * 0.6 || park.periapsis < b.radius) return std::nullopt;
    // Hohmann: wyprzedzenie kątowe celu w chwili zapłonu; czekamy na nie najwyżej jeden obieg względny.
    const double at = 0.5 * (park.a + m.orbitRadius);
    const double tof = kPi * std::sqrt(at * at * at / b.mu);
    const DVec3 n = normalize(park.h);
    const double lead = kPi - m.angularSpeed * tof;
    double burn = t + 120.0;
    for (int i = 0; i < 8; ++i) {
        const DVec3 r = normalize(propagate(s, b.mu, burn - t).r), g = normalize(system_.relativeState(target, burn).r);
        double phase = std::atan2(dot(cross(r, g), n), dot(r, g)) - lead;
        phase = std::remainder(phase, 2.0 * kPi);
        if (i == 0 && phase < 0.0) phase += 2.0 * kPi;
        burn += phase / (park.meanMotion - m.angularSpeed);
    }
    TransferPlan plan;
    plan.node.time = burn;
    const double r = length(propagate(s, b.mu, burn - t).r);
    plan.node.dv = {std::sqrt(b.mu * (2.0 / r - 1.0 / at)) - length(propagate(s, b.mu, burn - t).v), 0.0, 0.0};
    plan.arrival = burn + tof;
    auto missOf = [&](double time, double dv) {
        OrbitState st = propagate(s, b.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        return approach(st, body, time, target, plan.arrival, tof * 0.3);
    };
    // Celujemy obok księżyca (w odległość perycentrum ok. 1,6 promienia), nie w jego środek.
    const double aim = m.radius * 2.4;
    const auto best = nelderMead<2>({burn / 20.0, plan.node.dv.x / 3.0}, {0.5, 0.5}, [&](const std::array<double, 2>& x) {
        return std::abs(missOf(x[0] * 20.0, x[1] * 3.0).distance - aim) + std::abs(x[0] * 20.0 - burn) * 10.0;
    }, 160);
    plan.node.time = best[0] * 20.0;
    plan.node.dv.x = best[1] * 3.0;
    const Approach a = missOf(plan.node.time, plan.node.dv.x);
    plan.miss = a.distance;
    plan.arrival = a.time;
    plan.departure = plan.node.time;
    return plan;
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

bool Planner::leavesFreely(const OrbitState& s, int body, double t, const ManeuverNode& node) const {
    OrbitState st = propagate(s, system_.body(body).mu, node.time - t);
    st.v += nodeDeltaV(node, st);
    return TrajectoryPredictor(system_).nextEvent(st, body, node.time, node.time + 4.0e5).end == SegmentEnd::SoiExit;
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

// Ucieczka z księżyca "do tyłu": po wyjściu ze strefy statek ma względem planety mniejszą prędkość niż księżyc, więc opada na nią
// po elipsie, której apocentrum leży na orbicie księżyca, a perycentrum tuż nad atmosferą.
std::optional<TransferPlan> Planner::toParent(const OrbitState& s, int body, double t) const {
    const CelestialBody& m = system_.body(body);
    if (m.parent < 0 || system_.body(m.parent).parent < 0) return std::nullopt;
    const CelestialBody& p = system_.body(m.parent);
    const OrbitElements park = computeElements(s, m.mu);
    if (!park.closed() || park.apoapsis > m.soi * 0.6 || park.periapsis < m.radius) return std::nullopt;
    const double peri = safePeriapsis(m.parent);
    const double vMoon = m.angularSpeed * m.orbitRadius;
    const double vApo = std::sqrt(p.mu * (2.0 / m.orbitRadius - 2.0 / (m.orbitRadius + peri)));
    const double vEdge = vMoon - vApo;   // tyle ma zostać na granicy strefy, przeciwnie do ruchu księżyca
    const double rp = park.a;
    const double vBurn = std::sqrt(vEdge * vEdge + 2.0 * m.mu * (1.0 / rp - 1.0 / m.soi));
    const double e = rp * vBurn * vBurn / m.mu - 1.0;
    const double nuEdge = std::acos(std::clamp((rp * (1.0 + e) / m.soi - 1.0) / e, -1.0, 1.0));
    const DVec3 n = normalize(park.h);
    double burn = t + kLead;
    for (int i = 0; i < 8; ++i) {
        const DVec3 out = normalize(rejectFrom(-system_.relativeState(body, burn).v, n));
        const DVec3 periDir = rotateAround(out, n, -nuEdge);
        const DVec3 r = normalize(propagate(s, m.mu, burn - t).r);
        double ang = std::atan2(dot(cross(r, periDir), n), dot(r, periDir));
        if (i == 0 && ang < 0.0) ang += 2.0 * kPi;
        burn += ang / park.meanMotion;
    }
    if (burn < t + kLead * 0.5) burn += park.period;
    const double dv0 = vBurn - length(propagate(s, m.mu, burn - t).v);
    // Dostrojenie na modelu stref wpływu: chwila i siła zapłonu, aż perycentrum przy planecie będzie właściwe.
    double arrival = 0.0;
    auto missOf = [&](double time, double dv) {
        OrbitState st = propagate(s, m.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        const double exit = timeToRadius(st, m.mu, m.soi, true);
        if (exit < 0.0) return 1e12;
        const OrbitState out = system_.convert(propagate(st, m.mu, exit), body, m.parent, time + exit);
        const OrbitElements el = computeElements(out, p.mu);
        arrival = time + exit + el.timeToPeriapsis;
        return std::abs(el.periapsis - peri) + std::abs(dv - dv0) * 200.0;
    };
    const auto best = nelderMead<2>({burn / 20.0, dv0 / 3.0}, {0.5, 0.5}, [&](const std::array<double, 2>& x) {
        return x[0] * 20.0 < t + 30.0 ? 1e12 : missOf(x[0] * 20.0, x[1] * 3.0);
    }, 160);
    TransferPlan plan;
    plan.node.time = best[0] * 20.0;
    plan.node.dv = {best[1] * 3.0, 0.0, 0.0};
    plan.miss = missOf(plan.node.time, plan.node.dv.x);
    if (plan.miss > 1e11) return std::nullopt;
    plan.departure = plan.node.time;
    plan.arrival = arrival;
    plan.vInfDeparture = vEdge;
    return plan;
}

std::optional<TransferPlan> Planner::transfer(const OrbitState& s, int body, double t, int target, std::string& text) const {
    if (target == body) {
        text = "Statek jest już przy celu";
        return std::nullopt;
    }
    std::optional<TransferPlan> plan;
    if (system_.body(body).parent == target) plan = toParent(s, body, t);
    else if (system_.body(target).parent == body) plan = toChild(s, body, t, target);
    else if (system_.body(target).parent == system_.body(body).parent) plan = interplanetary(s, body, t, target);
    else {
        // Księżyc innej planety: najpierw do planety. My przy księżycu: najpierw na orbitę jego planety.
        const int planet = system_.body(target).parent;
        if (planet >= 0 && planet != kStar && system_.body(planet).parent == system_.body(body).parent) text = "Najpierw leć na orbitę planety " + system_.body(planet).name;
        else text = "Najpierw wróć na orbitę planety " + system_.body(system_.body(body).parent).name;
        return std::nullopt;
    }
    if (!plan) text = "Plan wymaga zamkniętej orbity parkingowej";
    return plan;
}

std::optional<ManeuverNode> Planner::correction(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis) const {
    const CelestialBody& tb = system_.body(target);
    if (tb.parent != body) return std::nullopt;
    const double mu = system_.body(body).mu;
    const OrbitState at = propagate(s, mu, burnTime - t);
    const DVec3 north = normalize(cross(at.r, at.v));
    // Chwila największego zbliżenia obecnego toru.
    const OrbitElements el = computeElements(s, mu);
    const double horizon = el.closed() ? std::min(el.period, 3.0e5) : 3.0e5;
    const Approach now = approach(at, body, burnTime, target, burnTime + horizon * 0.5, horizon * 0.5);
    const double arrival = now.time;
    TrajectoryPredictor predictor(system_);
    std::optional<ManeuverNode> best;
    double bestErr = 1e30;
    const OrbitFrame f = orbitFrame(at);
    for (const double side : {1.0, -1.0}) {
        double offset = periapsis * 1.6;
        for (int i = 0; i < 8; ++i) {
            // Lambert do punktu obok celu (w płaszczyźnie orbity, w poprzek kierunku nadlotu).
            const OrbitState g = system_.relativeState(target, arrival);
            const DVec3 vRel = propagate(at, mu, arrival - burnTime).v - g.v;
            const DVec3 across = normalize(cross(north, vRel));
            DVec3 v1, v2;
            if (!solveLambert(at.r, g.r + across * (offset * side), arrival - burnTime, mu, north, v1, v2)) break;
            const DVec3 dv = v1 - at.v;
            const OrbitState after{at.r, v1};
            const auto path = predictor.predict(after, body, burnTime, {}, 2);
            double peri = -1.0;
            for (const auto& seg : path) {
                if (seg.body == target) peri = seg.elements.periapsis;
            }
            if (peri < 0.0) break;
            const double err = std::abs(peri - periapsis) + length(dv) * 400.0;   // dokładność i koszt razem
            if (err < bestErr) {
                bestErr = err;
                ManeuverNode n;
                n.time = burnTime;
                n.dv = {dot(dv, f.prograde), dot(dv, f.normal), dot(dv, f.radial)};
                best = n;
            }
            if (std::abs(peri - periapsis) < periapsis * 0.003) break;
            // Perycentrum rośnie mniej więcej z kwadratem odsunięcia (ogniskowanie grawitacyjne).
            offset *= std::clamp(std::sqrt(periapsis / std::max(peri, 1.0)), 0.5, 2.0);
        }
    }
    return best;
}

ManeuverNode Planner::tunePeriapsis(const OrbitState& s, int body, double burnTime, double t, double radius) const {
    const double mu = system_.body(body).mu;
    const OrbitState at = propagate(s, mu, burnTime - t);
    const OrbitFrame f = orbitFrame(at);
    // Zapłon w poprzek lotu zmienia moment pędu (dobry na hiperboli), wzdłuż lotu - energię (dobry blisko apocentrum).
    // W każdym kierunku szukamy najmniejszego, który daje żądane perycentrum, i bierzemy tańszy.
    ManeuverNode n;
    n.time = burnTime;
    const double v = length(at.v);
    double bestX = 1e30;
    for (const bool along : {false, true}) {
        const DVec3 axis = along ? f.prograde : f.radial;
        auto peri = [&](double x) { return computeElements({at.r, at.v + axis * x}, mu).periapsis; };
        const double p0 = peri(0.0);
        if (std::abs(p0 - radius) < 1.0) return n;   // już jest dobrze
        for (const double sign : {1.0, -1.0}) {
            double lo = 0.0, prev = p0;
            for (int i = 1; i <= 300; ++i) {
                const double x = sign * v * 0.6 * i / 300.0, p = peri(x);
                if ((prev - radius) * (p - radius) <= 0.0) {
                    double a = lo, b = x;
                    for (int k = 0; k < 50; ++k) {
                        const double mid = 0.5 * (a + b);
                        ((peri(mid) - radius) * (peri(a) - radius) <= 0.0 ? b : a) = mid;
                    }
                    if (std::abs(b) < std::abs(bestX)) {
                        bestX = b;
                        n.dv = along ? DVec3{b, 0.0, 0.0} : DVec3{0.0, 0.0, b};
                    }
                    break;
                }
                lo = x;
                prev = p;
            }
        }
    }
    return n;
}

} // namespace space
