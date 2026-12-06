// Planowanie przelotów między ciałami: okno startowe (Lambert + Nelder-Mead), księżyce, powrót z księżyca, korekty kursu.
#include "sim/planner.h"
#include "sim/nelder_mead.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace space {

// Największe zbliżenie do celu w oknie czasu wokół planowanego przylotu: 48 próbek odległości (ruch po stożkowej
// kontra efemeryda celu), potem zawężenie wokół najlepszej metodą złotego podziału (36 kroków, punkty 0,382 / 0,618).
Planner::Approach Planner::approach(const OrbitState& s, int center, double t, int target, double arrival, double window, double until) const {
    const double mu = system_.body(center).mu;
    auto dist = [&](double time) { return length(propagate(s, mu, time - t).r - system_.relativeState(target, time).r); };
    Approach best;
    const double a0 = std::max(t, arrival - window), b0 = std::max(a0 + 1.0, std::min(arrival + window, until));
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


// Zapłon ucieczki z orbity parkingowej, po którym statek opuści strefę `body` z prędkością `inf` (względem planety) około chwili
// `departure`. Hiperbola o perycentrum na orbicie parkingowej wychodzi pod kątem nuInf od perycentrum - tam musi wypaść zapłon.
ManeuverNode Planner::escapeBurn(const OrbitState& s, int body, double t, const DVec3& inf, double departure) const {
    const CelestialBody& b = system_.body(body);
    const OrbitElements park = computeElements(s, b.mu);
    const double rp = park.a;
    const DVec3 n = normalize(park.h);
    const DVec3 out = normalize(rejectFrom(inf, n));
    const double vInf = length(inf);
    // Strefa wpływu kończy się w skończonej odległości: prędkość vInf ma zostać na jej granicy (zwykle to bardzo wydłużona elipsa,
    // nie hiperbola). Kąt między perycentrum a kierunkiem lotu na granicy: anomalia granicy + odchylenie toru od promienia.
    const double vLeave = std::sqrt(vInf * vInf + 2.0 * b.mu * (1.0 / rp - 1.0 / b.soi));
    const double e = rp * vLeave * vLeave / b.mu - 1.0;
    const double nuEdge = std::acos(std::clamp((rp * (1.0 + e) / b.soi - 1.0) / e, -1.0, 1.0));
    const double flight = std::acos(std::clamp(rp * vLeave / (b.soi * vInf), 0.0, 1.0));   // kąt toru nad "poziomem" na granicy
    const double nuInf = nuEdge + (kPi * 0.5 - flight);
    const DVec3 periDir = rotateAround(out, n, -nuInf);
    double burn = departure;
    for (int i = 0; i < 6; ++i) {
        const DVec3 r = normalize(propagate(s, b.mu, burn - t).r);
        const double ang = std::atan2(dot(cross(r, periDir), n), dot(r, periDir));
        burn += ang / park.meanMotion;
    }
    ManeuverNode node;
    node.time = burn;
    node.dv = {vLeave - length(propagate(s, b.mu, burn - t).v), 0.0, 0.0};
    return node;
}

// Przelot na inną planetę tej samej gwiazdy, w trzech krokach: 1) okno startowe - siatka dat i czasów lotu wokół
// elipsy Hohmanna, każdy punkt z problemu Lamberta (jaka prędkość łączy dwa punkty w zadanym czasie); 2) zapłon
// ucieczki z orbity parkingowej dający wymaganą prędkość nadmiarową; 3) dostrojenie chwili i siły zapłonu
// (Nelder-Mead) na torze z przejściem przez granicę strefy - koszt = zapłon + hamowanie + przyszła korekta.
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

    // 2. Miejsce i siła zapłonu ucieczki (escapeBurn).
    const ManeuverNode burnNode = escapeBurn(s, body, t, bestInf, bestDep);
    TransferPlan plan;
    plan.node = burnNode;
    plan.departure = burnNode.time;
    plan.arrival = bestDep + bestTof;
    plan.vInfDeparture = length(bestInf);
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

// Przelot z orbity planety do jej księżyca: elipsa Hohmanna (v = sqrt(mu (2/r - 1/a)) w perycentrum) z zapłonem
// w chwili, gdy księżyc ma właściwe wyprzedzenie kątowe; potem Nelder-Mead dostraja chwilę i siłę, by minąć
// księżyc w odległości ok. 1,6 jego promienia (nie w środek).
std::optional<TransferPlan> Planner::toChild(const OrbitState& s, int body, double t, int target) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& m = system_.body(target);
    if (m.parent != body) return std::nullopt;
    const OrbitElements park = computeElements(s, b.mu);
    // Orbita parkingowa musi leżeć wyraźnie pod strefą wpływu księżyca (inaczej przelot Hohmanna jest za krótki, a statek i tak
    // ociera się o strefę). Mały księżyc (Popiół) ma małą strefę - wystarczy zejść pod nią z zapasem pół jej promienia.
    if (!park.closed() || park.apoapsis > m.orbitRadius - 1.5 * m.soi || park.periapsis < b.radius) return std::nullopt;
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

// Czy po tym zapłonie statek opuści strefę ciała (następne zdarzenie toru = wyjście ze strefy).
bool Planner::leavesFreely(const OrbitState& s, int body, double t, const ManeuverNode& node) const {
    OrbitState st = propagate(s, system_.body(body).mu, node.time - t);
    st.v += nodeDeltaV(node, st);
    return TrajectoryPredictor(system_).nextEvent(st, body, node.time, node.time + 4.0e5).end == SegmentEnd::SoiExit;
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

// Przelot do dowolnego celu: wybiera właściwą metodę - do rodzica (toParent), do księżyca (toChild), na inną planetę
// (interplanetary). Cel "piętro dalej" (księżyc innej planety) - odmowa z podpowiedzią, dokąd lecieć najpierw;
// przy braku planu - wyjaśnienie w text (np. orbita parkingowa za blisko księżyca).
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
    if (!plan) {
        const OrbitElements el = computeElements(s, system_.body(body).mu);
        const CelestialBody& tb = system_.body(target);
        const double limit = tb.orbitRadius - 1.5 * tb.soi - system_.body(body).radius;
        if (tb.parent == body && el.closed() && el.apoapsis - system_.body(body).radius > limit) {
            text = "Orbita za blisko celu (" + tb.name + ") - obniż apocentrum poniżej " + std::to_string(static_cast<int>(limit / 1000.0)) + " km";
        } else {
            text = "Plan wymaga zamkniętej orbity parkingowej";
        }
    }
    return plan;
}

// Korekta w drodze na stożkowych: Lambert z punktu zapłonu do punktu obok celu (przesuniętego w poprzek nadlotu
// tak, by perycentrum wyszło zadane) w chwili przylotu. Gdy obecny tor mija cel bardzo daleko - przylot szukany
// od nowa po siatce czasów lotu.
std::optional<ManeuverNode> Planner::correction(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis, int turn) const {
    const CelestialBody& tb = system_.body(target);
    if (tb.parent != body) return std::nullopt;
    const double mu = system_.body(body).mu;
    const OrbitState at = propagate(s, mu, burnTime - t);
    const DVec3 north = normalize(cross(at.r, at.v));
    // Chwila największego zbliżenia obecnego toru.
    const OrbitElements el = computeElements(s, mu);
    // Szukamy w ciągu jednego obiegu (lot do dalekiego Szronu trwa ponad 10 dni - krótszy horyzont znalazłby złe "zbliżenie").
    // Tor otwarty wokół gwiazdy (np. po przelocie obok Gromu, który dał więcej, niż trzeba) też leci daleko - do Szronu ponad 10 dni.
    const double horizon = el.closed() ? std::min(el.period, 4.0e6) : (system_.body(body).parent < 0 ? 4.0e6 : 3.0e5);
    const Approach now = approach(at, body, burnTime, target, burnTime + horizon * 0.5, horizon * 0.5);
    double arrival = now.time;
    // Tor mija cel bardzo daleko (np. po nieudanym przelocie obok Gromu oddala się od Szronu) - "największe zbliżenie" obecnego
    // toru to wtedy zła chwila przylotu. Szukamy jej od nowa: najtańszy Lambert do celu po siatce czasów lotu.
    if (now.distance > 10.0 * tb.soi) {
        double bestDv = 1e30;
        const DVec3 n0 = normalize(cross(at.r, at.v));
        // Okres obecnej orbity nie ma tu znaczenia (zmieni ją korekta) - wokół gwiazdy szukamy do 4e6 s.
        const double span = system_.body(body).parent < 0 ? 4.0e6 : horizon;
        for (int k = 1; k <= 80; ++k) {
            const double tof = span * k / 80.0;
            DVec3 v1, v2;
            if (!solveLambert(at.r, system_.relativeState(target, burnTime + tof).r, tof, mu, n0, v1, v2)) continue;
            if (length(v1 - at.v) < bestDv) {
                bestDv = length(v1 - at.v);
                arrival = burnTime + tof;
            }
        }
    }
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
            // 4 zdarzenia: tuż po przelocie obok planety tor może jeszcze raz zahaczyć o jej strefę, zanim doleci do celu.
            const auto path = predictor.predict(after, body, burnTime, {}, 4);
            double peri = -1.0, spin = 0.0;
            for (const auto& seg : path) {
                if (seg.body != target) continue;
                peri = seg.elements.periapsis;
                spin = seg.elements.h.y;
            }
            if (peri < 0.0) break;
            if (turn != 0 && spin * turn < 0.0) break;   // przelot z drugiej strony celu - ta strona odpada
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

// Zapłon ustawiający perycentrum na radius (np. przed wejściem na orbitę celu): próbuje zapłonu w poprzek lotu
// (zmienia moment pędu - dobry na hiperboli) i wzdłuż lotu (zmienia energię) i bierze tańszy.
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
