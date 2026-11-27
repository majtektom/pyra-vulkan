// Testy gry 13_space ("Szlak Orbitalny") bez okna i GPU: mechanika orbitalna, rakieta, lot w silniku fizyki, autopilot.
#include <cmath>
#include <cstdio>
#include <string>

#include "sim/autopilot.h"
#include "sim/flight_sim.h"
#include "sim/kepler.h"
#include "sim/landing_score.h"
#include "sim/planner.h"

using namespace space;

namespace {
int failures = 0;

void check(const char* name, bool ok, double value = 0.0) {
    if (!ok) ++failures;
    std::printf("%s %s (%.6g)\n", ok ? "[ OK ]" : "[BŁĄD]", name, value);
}

// Jak gra: klatki po 1/60 s (albo rzadsze) z autopilotem.
void run(FlightSim& sim, double seconds, Autopilot* ap = nullptr, double frame = 1.0 / 60.0) {
    for (double t = 0.0; t < seconds; t += frame) {
        if (ap) ap->update(frame);
        sim.update(frame);
    }
}

bool hasEvent(FlightSim& sim, FlightEventType type) {
    for (const FlightEvent& e : sim.events()) {
        if (e.type == type) return true;
    }
    return false;
}

// --- Orbity ---

void keplerTests() {
    const double mu = 3.9e11;
    // Wzór (zmienne uniwersalne) kontra całkowanie krok po kroku (RK4) - muszą dać to samo.
    for (const double speed : {1100.0, 1500.0, 2600.0}) {   // elipsa, elipsa, hiperbola
        const OrbitState s{{250e3, 10e3, 0}, {50.0, 120.0, speed}};
        OrbitState n = s;
        const double h = 0.05;
        auto acc = [&](const DVec3& r) { return r * (-mu / std::pow(length(r), 3.0)); };
        for (int i = 0; i < 12000; ++i) {
            const DVec3 k1v = acc(n.r), k1r = n.v;
            const DVec3 k2v = acc(n.r + k1r * (h / 2)), k2r = n.v + k1v * (h / 2);
            const DVec3 k3v = acc(n.r + k2r * (h / 2)), k3r = n.v + k2v * (h / 2);
            const DVec3 k4v = acc(n.r + k3r * h), k4r = n.v + k3v * h;
            n.r += (k1r + k2r * 2 + k3r * 2 + k4r) * (h / 6);
            n.v += (k1v + k2v * 2 + k3v * 2 + k4v) * (h / 6);
        }
        const OrbitState a = propagate(s, mu, 600.0);
        check("propagacja wzorem = całkowanie RK4 [m]", length(a.r - n.r) < 0.5, length(a.r - n.r));
        const OrbitState back = propagate(a, mu, -600.0);
        check("propagacja tam i z powrotem [m]", length(back.r - s.r) < 1e-3, length(back.r - s.r));
        const double e0 = computeElements(s, mu).energy, e1 = computeElements(propagate(s, mu, 1e5), mu).energy;
        check("energia orbity zachowana", std::abs(e1 / e0 - 1.0) < 1e-8, e1 / e0 - 1.0);
    }
    const OrbitState s{{250e3, 0, 0}, {0, 0, -1400.0}};
    const OrbitElements el = computeElements(s, mu);
    check("po okresie statek jest w tym samym miejscu [m]", length(propagate(s, mu, el.period).r - s.r) < 1e-2, el.period);
    check("apocentrum = promień w połowie okresu", std::abs(length(propagate(s, mu, el.period / 2).r) - el.apoapsis) < 0.1, el.apoapsis);

    // Lambert: tor między dwoma punktami orbity musi odtworzyć prędkości.
    const OrbitState b = propagate(s, mu, el.period * 0.3);
    DVec3 v1, v2;
    const bool ok = solveLambert(s.r, b.r, el.period * 0.3, mu, normalize(el.h), v1, v2);
    check("Lambert odtwarza prędkość startu [m/s]", ok && length(v1 - s.v) < 0.01, ok ? length(v1 - s.v) : -1.0);
    check("Lambert odtwarza prędkość na mecie [m/s]", ok && length(v2 - b.v) < 0.01, ok ? length(v2 - b.v) : -1.0);
}

void systemTests() {
    const SolarSystem sys;
    const double t = 12345.0;
    const OrbitState s{{150e3, 20e3, -90e3}, {300.0, -20.0, 700.0}};
    OrbitState c = sys.convert(s, kHome, kStar, t);
    c = sys.convert(c, kStar, kMoon, t);
    c = sys.convert(c, kMoon, kHome, t);
    check("przeliczanie układów planet w obie strony [m]", length(c.r - s.r) < 1e-4 && length(c.v - s.v) < 1e-8, length(c.r - s.r));
    // Ruch planety po okręgu zgadza się ze wzorem Keplera.
    const OrbitState p0 = sys.relativeState(kTarget, 0.0);
    const OrbitState p1 = propagate(p0, sys.body(kStar).mu, 5000.0);
    check("planeta porusza się po orbicie Keplera [m]", length(p1.r - sys.relativeState(kTarget, 5000.0).r) < 1.0, 0.0);
    const CelestialBody& h = sys.body(kHome);
    check("strefa wpływu księżyca nie sięga planety", sys.body(kMoon).soi < sys.body(kMoon).orbitRadius - h.radius, sys.body(kMoon).soi);
    check("powietrze rzednie i kończy się na granicy", h.density(0) > 1.0 && h.density(8000) < h.density(0) * 0.2 && h.density(h.atmosphere.height + 1) == 0.0, h.density(8000));
}

void vesselTests() {
    Vessel v;
    double dv = 0.0;
    for (int i = 0; i < kStageCount; ++i) dv += v.stageDeltaV(i, 0.0);
    check("zapas prędkości = suma stopni", std::abs(dv - v.totalDeltaV()) < 1e-6, dv);
    // Wypalenie stopnia krok po kroku daje prędkość ze wzoru Ciołkowskiego.
    const double expected = v.stageDeltaV(0, 0.0);
    double speed = 0.0;
    while (v.fuel(0) > 0.0) {
        const double thrust = v.burn(v.maxThrust(0.0), 0.0, 0.01);
        speed += thrust / v.mass() * 0.01;
    }
    check("wzór Ciołkowskiego = całkowanie ciągu [%]", std::abs(speed / expected - 1.0) < 0.002, speed / expected);
    check("bez paliwa nie ma ciągu", v.burn(1e5, 0.0, 1.0) == 0.0);
}

// Kolider fizyki i wysokość terenu: kafel używany przez grafikę i fizykę leży na funkcji wysokości.
void terrainTests() {
    const SolarSystem sys;
    for (const int body : {kHome, kMoon, kTarget, kInner, kInnerMoon, kSpark, kGiant, kIce}) {
        const PlanetTerrain t(sys.body(body));
        const DVec3 dir = normalize(DVec3{0.4, 0.3, 0.7});
        const TileKey key = t.tileAt(dir, t.maxLevel());
        const TileGeometry g = t.buildTile(key, false);
        double worst = 0.0;
        for (const auto& p : g.positions) {
            const DVec3 w = g.center + toDouble(p);
            worst = std::max(worst, std::abs(length(w) - sys.body(body).radius - t.height(normalize(w))));
        }
        check("wierzchołki kafla leżą na terenie [m]", worst < 0.05, worst);
        double hi = -1e9;
        for (int i = 0; i < 4000; ++i) {
            const double a = i * 2.399963, y = 1.0 - 2.0 * (i + 0.5) / 4000.0, r = std::sqrt(1.0 - y * y);
            hi = std::max(hi, t.height({r * std::cos(a), y, r * std::sin(a)}));
        }
        check("góry nie wyższe niż maxTerrain [m]", hi <= sys.body(body).maxTerrain, hi);
        // Baza: płaski plac na równiku (pod lądowisko precyzyjne).
        check("ciało ma bazę", t.hasBase());
        const DVec3 base = t.baseDir(), side = normalize(cross(base, DVec3{0.0, 1.0, 0.0}));
        double bump = 0.0;
        for (const double m : {10.0, 25.0, 40.0}) {
            bump = std::max(bump, std::abs(t.solidHeight(normalize(base + side * (m / sys.body(body).radius))) - t.solidHeight(base)));
        }
        check("plac bazy płaski (do 40 m) [m]", bump < 0.5, bump);
    }
    // Ocena lądowania: progi i kara za twarde przyziemienie.
    check("ocena: 20 m, miękko = złoto", scoreLanding(20.0, 1.0, 500.0).medal == Medal::Gold);
    check("ocena: 20 m, twardo = srebro", scoreLanding(20.0, 5.0, 500.0).medal == Medal::Silver);
    check("ocena: 600 m = brąz", scoreLanding(600.0, 1.0, 500.0).medal == Medal::Bronze);
    check("ocena: 5 km = bez medalu", scoreLanding(5000.0, 1.0, 500.0).medal == Medal::None);
    const PlanetTerrain home(sys.body(kHome));
    check("wyrzutnia stoi na lądzie", home.launchHeight() > 1.0, home.launchHeight());
}

// --- Lot (silnik fizyki) ---

void padTests() {
    FlightSim sim;
    const DVec3 r0 = sim.state().r;
    run(sim, 20.0);
    check("rakieta stoi na wyrzutni [m]", length(sim.state().r - r0) < 0.1 && !sim.destroyed() && !sim.launched(), length(sim.state().r - r0));
    check("rakieta stoi pionowo", dot(sim.forward(), sim.up()) > 0.9999, dot(sim.forward(), sim.up()));
    // Za mały ciąg: zaczepy trzymają.
    sim.controls.throttle = 0.4;
    run(sim, 5.0);
    check("mały ciąg nie zrywa zaczepów", !sim.launched() && sim.heightAboveGround() < 20.0);
    sim.controls.throttle = 1.0;
    sim.events().clear();
    run(sim, 6.0);
    check("pełny ciąg zrywa zaczepy (breakForce)", sim.launched() && hasEvent(sim, FlightEventType::ClampRelease));
    check("rakieta wznosi się pionowo [m/s]", sim.verticalSpeed() > 15.0 && sim.horizontalSpeed() < 5.0 && !sim.destroyed(), sim.verticalSpeed());
    // Silnik gaśnie tuż nad ziemią - rakieta spada i się rozbija.
    sim.controls.throttle = 0.0;
    run(sim, 40.0);
    check("upadek z wysokości = rozbicie i odłamki", sim.destroyed() && sim.debris().size() > 5, static_cast<double>(sim.debris().size()));
}

void freeFallTests() {
    FlightSim sim;
    sim.placeInOrbit(kHome, 60000.0, 1);
    sim.controls.sas = SasMode::Off;
    const OrbitState s0 = sim.state();
    const double t0 = sim.time();
    run(sim, 300.0);
    const OrbitState expected = propagate(s0, sim.ref().mu, sim.time() - t0);
    check("swobodny lot w fizyce = orbita Keplera [m]", length(sim.state().r - expected.r) < 0.5, length(sim.state().r - expected.r));
    check("w swobodnym spadku nie ma przeciążenia [g]", sim.gForce() < 0.01, sim.gForce());

    // Odrzucenie stopnia: środek masy układu leci dalej tą samą orbitą (zachowanie pędu).
    const Vec3 v0 = sim.physics().body(sim.shipBody()).linearVelocity;
    const double m0 = sim.vessel().mass();
    sim.stage();
    const auto& ship = sim.physics().body(sim.shipBody());
    const auto& deb = sim.physics().body(sim.debris().back().id);
    const double ms = sim.vessel().mass(), md = m0 - ms;
    const DVec3 p = toDouble(ship.linearVelocity) * ms + toDouble(deb.linearVelocity) * md;
    const double err = length(p / m0 - toDouble(v0));
    check("odrzucenie stopnia zachowuje pęd [m/s]", err < 0.01, err);
    run(sim, 5.0);
    const double gap = engine3d::physics::length(sim.physics().body(sim.shipBody()).position - sim.physics().body(sim.debris().back().id).position);
    check("stopień oddala się od statku [m]", gap > 10.0 && !sim.destroyed(), gap);

    // Odrzucony stopień leci po własnej orbicie Keplera, choć bańka spada ze statkiem (różnica grawitacji - pływy).
    for (const SasMode mode : {SasMode::Prograde, SasMode::RadialOut, SasMode::Normal}) {
        FlightSim tidal;
        tidal.placeInOrbit(kHome, 48000.0, 1);
        tidal.controls.sas = mode;
        run(tidal, 30.0);
        tidal.stage();
        tidal.controls.sas = SasMode::Off;
        const auto debrisState = [&] {
            const auto& b = tidal.physics().body(tidal.debris().back().id);
            const auto& me = tidal.physics().body(tidal.shipBody());
            const OrbitState st = tidal.state();
            return OrbitState{st.r + toDouble(b.position - me.position), st.v + toDouble(b.linearVelocity - me.linearVelocity)};
        };
        const OrbitState d0 = debrisState();
        const double start = tidal.time();
        run(tidal, 230.0);
        const double off = length(debrisState().r - propagate(d0, tidal.ref().mu, tidal.time() - start).r);
        check("odrzucony stopień po 230 s na własnej orbicie [m]", !tidal.debris().empty() && off < 2.0, off);
    }

    // SAS: dziób dogania kierunek lotu.
    sim.controls.sas = SasMode::Retrograde;
    run(sim, 25.0);
    check("SAS ustawia dziób przeciwnie do lotu", dot(sim.forward(), normalize(sim.state().v)) < -0.999, dot(sim.forward(), normalize(sim.state().v)));

    // Zapłon: zmiana prędkości zgodna ze zużytym paliwem.
    const double dv0 = sim.vessel().totalDeltaV();
    const OrbitElements e0 = computeElements(sim.state(), sim.ref().mu);
    sim.controls.throttle = 1.0;
    run(sim, 5.0);
    sim.controls.throttle = 0.0;
    const OrbitElements e1 = computeElements(sim.state(), sim.ref().mu);
    check("hamowanie obniża orbitę", e1.periapsis < e0.periapsis - 1000.0, e1.periapsis - e0.periapsis);
    check("paliwo ubyło", sim.vessel().totalDeltaV() < dv0 - 20.0, dv0 - sim.vessel().totalDeltaV());
}

void railsTests() {
    FlightSim sim;
    sim.placeInOrbit(kHome, 60000.0, 1);
    const OrbitState s0 = sim.state();
    const OrbitElements e0 = computeElements(s0, sim.ref().mu);
    sim.setWarpIndex(5);
    const double t0 = sim.time();
    run(sim, 20.0);
    check("przyspieszenie czasu działa (szyny)", sim.time() - t0 > 200.0, sim.time() - t0);
    const OrbitState expected = propagate(s0, sim.ref().mu, sim.time() - t0);
    check("szyny = orbita Keplera [m]", length(sim.state().r - expected.r) < 1.0, length(sim.state().r - expected.r));
    sim.setWarpIndex(0);
    run(sim, 1.0);
    const OrbitElements e1 = computeElements(sim.state(), sim.ref().mu);
    check("orbita po przyspieszeniu ta sama [m]", std::abs(e1.apoapsis - e0.apoapsis) < 5.0, e1.apoapsis - e0.apoapsis);

    // W atmosferze nie wolno przyspieszać "na szynach".
    sim.placeAbove(kHome, {1.0, 0.0, 0.0}, 9000.0, {}, 2);
    check("w atmosferze szyny są zablokowane", !sim.canUseRails());
}

// Manewr Hohmanna: plan (wzory) i wykonanie obu zapłonów przez autopilota w silniku fizyki.
void hohmannTests() {
    const SolarSystem sys;
    const Planner planner(sys);
    const double mu = sys.body(kHome).mu, R = sys.body(kHome).radius;
    std::string why;
    auto after = [&](const OrbitState& s, const HohmannPlan& p) {
        OrbitState a = propagate(s, mu, p.first.time);
        a.v += nodeDeltaV(p.first, a);
        a = propagate(a, mu, p.second.time - p.first.time);
        a.v += nodeDeltaV(p.second, a);
        return computeElements(a, mu);
    };
    const double r1 = R + 48000.0, r2 = R + 320000.0;
    const OrbitState circle{{r1, 0, 0}, {0, 0, -std::sqrt(mu / r1)}};
    const auto up = planner.hohmann(circle, kHome, 0.0, r2, why);
    const double dv1 = std::sqrt(mu / r1) * (std::sqrt(2.0 * r2 / (r1 + r2)) - 1.0), dv2 = std::sqrt(mu / r2) * (1.0 - std::sqrt(2.0 * r1 / (r1 + r2)));
    check("Hohmann: oba zapłony zgodne ze wzorem [m/s]", up && std::abs(up->first.dv.x - dv1) < 0.01 && std::abs(up->second.dv.x - dv2) < 0.01, up ? up->totalDv() : -1.0);
    check("Hohmann w górę daje okrąg na celu [m]", up && std::abs(after(circle, *up).apoapsis - r2) < 10.0 && std::abs(after(circle, *up).periapsis - r2) < 10.0);
    // Z elipsy: w górę, w dół i pomiędzy apsydami - zawsze okrąg na celu, a pierwszy zapłon nie za wcześnie.
    const OrbitState ellipse = propagate({{R + 60000.0, 0, 0}, {0, 0, -1400.0}}, mu, 700.0);
    const OrbitElements ee = computeElements(ellipse, mu);
    for (const double h : {40000.0, 150000.0, 900000.0}) {
        const auto p = planner.hohmann(ellipse, kHome, 0.0, R + h, why);
        const bool ok = p && std::abs(after(ellipse, *p).apoapsis - R - h) < 10.0 && std::abs(after(ellipse, *p).periapsis - R - h) < 10.0 && p->first.time >= Planner::kLead;
        check("Hohmann z elipsy daje okrąg na celu [km]", ok, h / 1000.0);
    }
    for (const bool atAp : {false, true}) {
        const auto n = planner.setOppositeApsis(ellipse, kHome, 0.0, atAp, R + 200000.0, why);
        OrbitState a = propagate(ellipse, mu, n ? n->time : 0.0);
        if (n) a.v += nodeDeltaV(*n, a);
        const OrbitElements e = computeElements(a, mu);
        // Zapłon w Pe zostawia Pe i przestawia Ap (i odwrotnie).
        const double kept = atAp ? ee.apoapsis : ee.periapsis, set = R + 200000.0;
        check(atAp ? "Ustaw Pe" : "Ustaw Ap", n && std::abs(e.periapsis - std::min(kept, set)) < 10.0 && std::abs(e.apoapsis - std::max(kept, set)) < 10.0, e.apoapsis - R);
    }
    check("Hohmann odmawia na tej samej wysokości", !planner.hohmann(circle, kHome, 0.0, r1, why) && !why.empty());
    const OrbitState escape{{r1, 0, 0}, {0, 0, -2500.0}};
    check("Hohmann odmawia na torze ucieczki", !planner.hohmann(escape, kHome, 0.0, r2, why));
    const OrbitState outgoing = propagate(escape, mu, 500.0);
    check("Ustaw Ap odmawia po minięciu perycentrum", !planner.setOppositeApsis(outgoing, kHome, 0.0, false, r2, why));

    FlightSim sim;
    sim.placeInOrbit(kHome, 48000.0, 1);
    const auto plan = planner.hohmann(sim.state(), kHome, sim.time(), r2, why);
    sim.nodes = {plan->first, plan->second};
    Autopilot ap(sim);
    ap.start(AutoTask::ExecuteNode);
    for (int i = 0; i < 60 * 3600 && ap.active(); ++i) {
        ap.update(1.0 / 60.0);
        sim.update(1.0 / 60.0);
    }
    const OrbitElements e = computeElements(sim.state(), mu);
    check("autopilot wykonuje oba zapłony Hohmanna [km]", !ap.failed() && sim.nodes.empty() && e.periapsis > r2 - 5000.0 && e.apoapsis < r2 + 5000.0, (e.periapsis - R) / 1000.0);
}

// Wyjście ze strefy wpływu: prędkość względem gwiazdy jest ciągła.
void soiTests() {
    FlightSim sim;
    sim.placeInOrbit(kHome, 60000.0, 2);
    const OrbitState s = sim.state();
    ManeuverNode n;
    n.time = sim.time() + 120.0;
    n.dv = {900.0, 0.0, 0.0};
    sim.nodes.push_back(n);
    const auto path = sim.predict();
    bool exits = false;
    for (const auto& seg : path) exits |= seg.end == SegmentEnd::SoiExit;
    check("prognoza: silny zapłon wyprowadza ze strefy planety", exits && s.r.x != 0.0);
    // Na granicy stref zmienia się tylko punkt odniesienia: położenie i prędkość względem gwiazdy są ciągłe.
    double jumpR = 0.0, jumpV = 0.0;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        if (path[i].end == SegmentEnd::Maneuver) continue;
        const OrbitState a = path[i].at(path[i].tEnd), A = sim.system().absoluteState(path[i].body, path[i].tEnd);
        const OrbitState b = path[i + 1].start, B = sim.system().absoluteState(path[i + 1].body, path[i + 1].tStart);
        jumpR = std::max(jumpR, length(A.r + a.r - B.r - b.r));
        jumpV = std::max(jumpV, length(A.v + a.v - B.v - b.v));
    }
    check("tor ciągły na granicach stref wpływu [m]", jumpR < 0.01 && jumpV < 1e-5, jumpR);
    Autopilot ap(sim);
    ap.start(AutoTask::ExecuteNode);
    for (int i = 0; i < 60 * 900 && ap.active(); ++i) {
        ap.update(1.0 / 60.0);
        sim.update(1.0 / 60.0);
    }
    check("autopilot wykonał manewr", !ap.failed() && sim.nodes.empty());
    OrbitState before = sim.system().absoluteState(kHome, sim.time());
    before.r += sim.state().r;
    before.v += sim.state().v;
    const double t0 = sim.time();
    for (int i = 0; i < 60 * 600 && sim.refBody() != kStar; ++i) {
        sim.setWarpIndex(8);   // zwalnia samo na granicach stref (np. gdy tor zahacza o strefę księżyca)
        sim.update(1.0 / 60.0);
    }
    check("statek wyszedł ze strefy planety na orbitę gwiazdy", sim.refBody() == kStar && sim.time() > t0, sim.time() - t0);
    const double speed = length(sim.state().v);
    check("prędkość wokół gwiazdy wynika z prędkości planety [m/s]", std::abs(speed - length(before.v)) < 1200.0 && speed > 1000.0, speed);
}

// Zapis lotu na dysk: stan -> JSON -> nowy lot. Odtworzony lot ma lecieć tak samo jak oryginał.
void recordTests() {
    const auto roundTrip = [](const FlightSim& from, FlightSim& to) {
        FlightRecord r;
        return flightRecordFromJson(flightRecordToJson(from.record()), r) && to.restore(r);
    };
    // Orbita nachylona z planem manewru: po 120 s lotu oba statki w tym samym miejscu.
    {
        FlightSim a;
        a.placeInOrbit(kHome, 48000.0, 1, 0.3);
        a.nodes.push_back({a.time() + 600.0, {50.0, 0.0, 0.0}});
        a.controls.sas = SasMode::Prograde;
        run(a, 10.0);
        FlightSim b;
        check("zapis lotu: JSON -> odtworzenie", roundTrip(a, b));
        check("zapis lotu: to samo położenie [m]", length(a.state().r - b.state().r) < 0.01, length(a.state().r - b.state().r));
        check("zapis lotu: plan manewru, SAS, paliwo, cel", b.nodes.size() == 1 && b.nodes[0].dv.x == 50.0 && b.controls.sas == SasMode::Prograde &&
              b.vessel().fuel(1) == a.vessel().fuel(1) && b.vessel().activeStage() == 1 && b.targetBody == a.targetBody && b.time() == a.time());
        run(a, 120.0);
        run(b, 120.0);
        check("zapis lotu: po 120 s ten sam tor [m]", length(a.state().r - b.state().r) < 1.0, length(a.state().r - b.state().r));
    }
    // Lądownik stojący na Rdzy: po wczytaniu stoi dalej.
    {
        FlightSim a;
        const DVec3 d = normalize(DVec3{0.3, 0.2, 0.9});
        a.placeAbove(kTarget, d, 3.0, {}, kLanderStage);
        a.toggleLegs();
        run(a, 8.0);
        FlightSim b;
        check("zapis lotu: lądownik stoi przed zapisem", a.landed());
        check("zapis lotu: odtworzenie na ziemi", roundTrip(a, b) && b.landed() && b.refBody() == kTarget && b.vessel().legsDeployed);
        run(b, 8.0);
        check("zapis lotu: po wczytaniu stoi dalej [m]", b.landed() && !b.destroyed() && length(a.state().r - b.state().r) < 0.5, length(a.state().r - b.state().r));
    }
    // Drugi stopień na orbicie obok lądownika: wraca w to samo miejsce.
    {
        FlightSim a;
        a.placeForDocking(kTarget, 38000.0, 250.0);
        run(a, 5.0);
        FlightSim b;
        check("zapis lotu: odtworzenie z czekającym stopniem", roundTrip(a, b) && b.parked().exists);
        run(a, 30.0);
        run(b, 30.0);
        const double da = length(a.parkedState().r - a.state().r), db = length(b.parkedState().r - b.state().r);
        check("zapis lotu: odległość od stopnia jak w oryginale [m]", std::abs(da - db) < 1.0, da - db);
    }
    // Wyrzutnia i zapisy niepoprawne.
    {
        FlightSim a, b;
        b.placeInOrbit(kHome, 48000.0, 1);
        check("zapis lotu: rakieta na wyrzutni", roundTrip(a, b) && !b.launched() && b.landed() && b.refBody() == kHome);
        FlightRecord r;
        check("zapis lotu: zły tekst odrzucony", !flightRecordFromJson("{\"version\": 1}", r) && !flightRecordFromJson("nie json", r));
        r = a.record();
        r.refBody = 42;
        check("zapis lotu: nieistniejące ciało odrzucone (lot bez zmian)", !b.restore(r) && !b.launched());
    }
}

// Stopień czekający na orbicie: rozłączenie, lot własną orbitą, spotkanie, cumowanie.
void dockTests() {
    std::string why;
    {   // Rozłączenie tylko na stałej orbicie i tylko drugiego stopnia.
        FlightSim pad;
        check("na wyrzutni nie można rozłączyć", !pad.canUndock(&why));
        FlightSim low;
        low.placeInOrbit(kTarget, 38000.0, 1);
        low.controls.throttle = 0.5;
        check("z pracującym silnikiem nie można rozłączyć", !low.canUndock(&why));
    }
    FlightSim sim;
    sim.placeInOrbit(kTarget, 38000.0, 1);
    run(sim, 1.0);
    const double mass = sim.vessel().mass(), dv = sim.vessel().totalDeltaV();
    const OrbitElements e0 = computeElements(sim.state(), sim.ref().mu);
    sim.undock();
    run(sim, 1.0);
    const double mp = 1.0 / sim.physics().body(sim.parked().id).invMass, ms = sim.vessel().mass();
    check("rozłączenie dzieli masę", std::abs(mp + ms - mass) < 1.0 && sim.vessel().activeStage() == kLanderStage, mp + ms);
    const OrbitState a = sim.state(), b = sim.parkedState();
    const OrbitElements ec = computeElements({(a.r * ms + b.r * mp) / (ms + mp), (a.v * ms + b.v * mp) / (ms + mp)}, sim.ref().mu);
    check("rozłączenie zachowuje pęd (orbita środka masy) [m]", std::abs(ec.apoapsis - e0.apoapsis) < 5.0, ec.apoapsis - e0.apoapsis);
    // Bez ciągu stopień leci po swojej orbicie Keplera: jako bryła i jako punkt, także po przyspieszeniu czasu.
    const OrbitState p0 = sim.parkedState();
    const double t0 = sim.time();
    run(sim, 200.0);
    double off = length(sim.parkedState().r - propagate(p0, sim.ref().mu, sim.time() - t0).r);
    check("czekający stopień leci orbitą Keplera (bryła) [m]", off < 2.0, off);
    sim.setWarpIndex(5);
    run(sim, 30.0);
    sim.setWarpIndex(0);
    run(sim, 1.0);
    off = length(sim.parkedState().r - propagate(p0, sim.ref().mu, sim.time() - t0).r);
    check("czekający stopień po przyspieszeniu czasu [m]", off < 60.0, off);

    // Obraz: przy klatkach innych niż 1/60 s odległość stopnia od statku zmienia się płynnie (napis i model nie skaczą po osi lotu).
    for (const double distance : {250.0, 9000.0}) {   // bryła fizyki i punkt na orbicie
        FlightSim smooth;
        smooth.placeForDocking(kTarget, 38000.0, distance);
        run(smooth, 1.0);
        double worst = 0.0;
        DVec3 prev{};
        for (int i = 0; i < 300; ++i) {
            smooth.update(1.0 / 75.0);
            const auto& b = smooth.physics().body(smooth.shipBody());
            const DVec3 shipNow = smooth.renderOrigin() + toDouble(b.position) + toDouble(b.linearVelocity) * smooth.renderLead();
            const DVec3 rel = smooth.parkedRenderPosition() - shipNow;
            if (i > 0) worst = std::max(worst, length(rel - prev));
            prev = rel;
        }
        check("stopień na ekranie porusza się płynnie [m na klatkę]", worst < distance * 0.00006 + 0.02, worst);
    }

    // Cumowanie za szybko nie łapie, za krzywo też; zbyt szybkie uderzenie rozbija.
    FlightSim ram;
    ram.placeForDocking(kTarget, 38000.0, 40.0);
    run(ram, 1.0);
    const DockInfo d = ram.dockInfo();
    ram.physics().body(ram.shipBody()).linearVelocity += toFloat(d.velocity * -1.0 + normalize(ram.parkedState().r - ram.state().r) * 12.0);
    run(ram, 10.0);
    check("uderzenie w stopień z dużą prędkością rozbija statek", d.valid && ram.destroyed());

    // Silniczki manewrowe przesuwają bez obracania i zużywają paliwo.
    FlightSim rcs;
    rcs.placeInOrbit(kTarget, 38000.0, 2);
    rcs.controls.sas = SasMode::Hold;
    run(rcs, 2.0);
    const OrbitState r0 = rcs.state();
    const DVec3 nose = rcs.forward();
    const double f0 = rcs.vessel().fuel(2), tr = rcs.time();
    rcs.controls.translation = {1.0f, 0.0f, 0.0f};
    run(rcs, 4.0);
    rcs.controls.translation = {};
    const double gained = length(rcs.state().v - propagate(r0, rcs.ref().mu, rcs.time() - tr).v);
    check("silniczki manewrowe: zmiana prędkości F/m*t [m/s]", std::abs(gained - 4.0 * FlightSim::kRcsForce / rcs.vessel().mass()) < 0.05, gained);
    check("silniczki nie obracają i zużywają paliwo", dot(nose, rcs.forward()) > 0.9999 && rcs.vessel().fuel(2) < f0 - 1.0);

    // Autopilot: cumowanie z bliska, z daleka na tej samej orbicie i z innej orbity.
    for (const double distance : {60.0, 1500.0, 80000.0, -250000.0}) {
        FlightSim s;
        s.placeForDocking(kTarget, 38000.0, distance);
        Autopilot ap(s);
        ap.start(AutoTask::Dock);
        for (int i = 0; i < 60 * 1800 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            s.update(1.0 / 60.0);
        }
        check("autopilot cumuje", !ap.failed() && !s.parked().exists && s.vessel().activeStage() == kOrbiterStage && !s.destroyed(), distance);
    }
    // Rozłączenie i powrót: znów ten sam zestaw (prawie całe paliwo).
    FlightSim back;
    back.placeInOrbit(kTarget, 38000.0, 1);
    back.undock();
    run(back, 30.0);
    Autopilot ap(back);
    ap.start(AutoTask::Dock);
    run(back, 120.0, &ap);
    check("po powrocie zapas prędkości prawie jak przed rozłączeniem [m/s]", back.vessel().activeStage() == kOrbiterStage && back.vessel().totalDeltaV() > dv - 25.0, back.vessel().totalDeltaV() - dv);

    // Cała misja na Rdzę z czekającym stopniem: zapas po cumowaniu dużo większy niż bez.
    FlightSim full;
    full.placeInOrbit(kHome, 45000.0, 1);
    Autopilot mission(full);
    mission.keepStage = true;
    for (const int goal : {kTarget, kHome}) {
        full.targetBody = goal;
        mission.start(AutoTask::Mission);
        double docked = 0.0;
        for (int i = 0; i < 60 * 7200 && mission.active() && !mission.missionDone(); ++i) {
            mission.update(1.0 / 60.0);
            const bool before = full.parked().exists;
            full.update(1.0 / 60.0);
            if (before && !full.parked().exists) docked = full.vessel().totalDeltaV();
        }
        check(goal == kTarget ? "misja z rozłączeniem: lądowanie na Rdzy" : "misja z cumowaniem: powrót na Modrą", mission.missionDone() && full.refBody() == goal && !full.destroyed(),
              full.vessel().totalDeltaV());
        if (goal == kTarget) check("stopień 2 czeka na orbicie z paliwem", full.parked().exists && full.vessel().fuel(kOrbiterStage) > 3000.0, full.vessel().fuel(kOrbiterStage));
        else check("po cumowaniu zapas ponad 3000 m/s", docked > 3000.0, docked);
    }
}

// Orbity nachylone: start autopilotem pod zadanym kątem i zmiana płaszczyzny już na orbicie.
void inclinationTests() {
    const double deg = kPi / 180.0;
    for (const double inc : {90.0, 30.0, 150.0}) {
        FlightSim sim;
        Autopilot ap(sim);
        ap.launchInclination = inc * deg;
        ap.start(AutoTask::Launch);
        const double dv = sim.vessel().totalDeltaV();
        for (int i = 0; i < 60 * 1200 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
        }
        const OrbitElements el = computeElements(sim.state(), sim.ref().mu);
        check("start na orbitę o zadanym nachyleniu [stopnie]", !ap.failed() && std::abs(el.inclination / deg - inc) < 0.5 && el.periapsis > sim.ref().radius + 32000.0,
              el.inclination / deg);
        // Planeta się nie obraca: każdy kierunek startu kosztuje tyle samo.
        check("start biegunowy kosztuje tyle co równikowy [m/s]", std::abs(dv - sim.vessel().totalDeltaV() - 2221.0) < 15.0, dv - sim.vessel().totalDeltaV());
    }
    const OrbitState circle = [] {
        FlightSim sim;
        sim.placeInOrbit(kHome, 48000.0, 1);
        return sim.state();
    }();
    const SolarSystem sys;
    const Planner planner(sys);
    std::string why;
    const double mu = sys.body(kHome).mu, v = length(circle.v);
    for (const double target : {30.0, 90.0, 180.0}) {
        const auto n = planner.changeInclination(circle, kHome, 0.0, target * deg, why);
        OrbitState after = propagate(circle, mu, n ? n->time : 0.0);
        if (n) after.v += nodeDeltaV(*n, after);
        const OrbitElements el = computeElements(after, mu);
        const double formula = 2.0 * v * std::sin(target * deg / 2.0);
        check("zmiana nachylenia: plan zgodny ze wzorem 2 v sin(di/2) [m/s]", n && std::abs(el.inclination / deg - target) < 0.05 && std::abs(length(n->dv) - formula) < 2.0,
              n ? length(n->dv) : -1.0);
    }
    // Z orbity nachylonej z powrotem na równikową: zapłon w węźle (statek przecina tam równik).
    OrbitState tilted = circle;
    tilted.v = rotateAround(circle.v, normalize(circle.r), 40.0 * deg);
    const auto n = planner.changeInclination(tilted, kHome, 0.0, 0.0, why);
    const OrbitState at = propagate(tilted, mu, n ? n->time : 0.0);
    check("zmiana nachylenia w węźle orbity", n && std::abs(at.r.y) < 50.0, n ? at.r.y : -1.0);
    check("niepotrzebna zmiana nachylenia - odmowa", !planner.changeInclination(circle, kHome, 0.0, 0.0, why) && !why.empty());
}

// Planista przelotów: koszt (zapłon + hamowanie przy celu) bliski Hohmannowi, do celów dalej i bliżej gwiazdy.
// Asysta grawitacyjna Perły w drodze na Rdzę: taniej niż przelot bezpośredni, a prawdziwy (nie chwilowy) zapłon z jedną korektą
// przed przelotem doprowadza do strefy Rdzy.
void assistTests() {
    FlightSim sim;
    sim.placeInOrbit(kHome, 60000.0, 1);
    sim.targetBody = kTarget;
    Planner planner(sim.system());
    std::string text;
    const auto plan = planner.assisted(sim.state(), kHome, sim.time(), kTarget, kMoon, text);
    check("asysta Perły tańsza od przelotu bezpośredniego [m/s]", plan && plan->cost < plan->directCost - 15.0, plan ? plan->directCost - plan->cost : 0.0);
    if (!plan) return;
    sim.nodes = {plan->node};
    std::vector<FlybyInfo> flybys = findFlybys(sim.system(), sim.predict());
    check("plan asysty przelatuje obok Perły i zyskuje prędkość [m/s]", flybys.size() == 1 && flybys[0].body == kMoon && flybys[0].gain > 20.0,
          flybys.empty() ? 0.0 : flybys[0].gain);
    auto execute = [&]() {
        Autopilot ap(sim);
        ap.start(AutoTask::ExecuteNode);
        for (int i = 0; i < 60 * 40000 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
        }
        return !ap.failed() && sim.nodes.empty();
    };
    check("autopilot wykonuje zapłon asysty", execute());
    const auto fix = planner.correctionVia(sim.state(), sim.refBody(), sim.time(), kTarget, sim.time() + 240.0);
    check("korekta przed przelotem obok Perły (mała) [m/s]", fix && length(fix->dv) < 15.0, fix ? length(fix->dv) : -1.0);
    if (fix) {
        sim.nodes = {*fix};
        check("autopilot wykonuje korektę", execute());
    }
    const auto path = sim.predict();
    bool reaches = false;
    for (const auto& seg : path) reaches |= seg.body == kTarget;
    flybys = findFlybys(sim.system(), path);
    check("po korekcie tor: przelot obok Perły i strefa Rdzy", reaches && !flybys.empty() && flybys[0].gain > 20.0, flybys.empty() ? 0.0 : flybys[0].gain);
    // Na Żar (bliżej gwiazdy) z tej samej orbity: asysta albo działa, albo planista uczciwie mówi, że się nie opłaca.
    const auto inner = planner.assisted(sim.state(), sim.refBody(), sim.time(), kInner, kMoon, text);
    check("asysta: plan albo wyjaśnienie", inner.has_value() || !text.empty());
    check("asysta odmawia bez księżyca do minięcia", !planner.assisted(sim.state(), sim.refBody(), sim.time(), kInner, kInnerMoon, text) && !text.empty());
}

// Asysta planety: Iskra przez Żar, Szron przez Grom. Planista wybiera właściwą planetę i plan jest wyraźnie tańszy; autopilot
// (prawdziwe zapłony, korekty przed przelotem i w strefie mijanej planety) dolatuje i ląduje, a na orbicie celu ma więcej paliwa
// niż ten sam autopilot lecący wprost.
void planetAssistTests() {
    struct Case {
        int target, flyby;
        double saving;   // ile co najmniej taniej w planie [m/s]
    };
    for (const Case c : {Case{kSpark, kInner, 200.0}, Case{kIce, kGiant, 100.0}}) {
        FlightSim sim;
        sim.placeInOrbit(kHome, 45000.0, 1);
        const std::string name = sim.system().body(c.target).name;
        std::string text;
        const auto plan = Planner(sim.system()).bestAssist(sim.state(), kHome, sim.time(), c.target, text);
        check(("asysta w drodze na " + name + ": właściwa planeta i oszczędność [m/s]").c_str(),
              plan && plan->flyby == c.flyby && plan->cost < plan->directCost - c.saving, plan ? plan->directCost - plan->cost : 0.0);
        double orbitDv[2] = {0.0, 0.0};
        for (const bool assist : {true, false}) {
            FlightSim m;
            m.placeInOrbit(kHome, 45000.0, 1);
            m.targetBody = c.target;
            Autopilot ap(m);
            ap.useAssist = assist;
            ap.asyncPlanning = false;
            ap.start(AutoTask::Mission);
            bool passed = false;
            for (long i = 0; i < 60L * 20000 && ap.active() && !ap.missionDone(); ++i) {
                ap.update(1.0 / 60.0);
                m.update(1.0 / 60.0);
                passed |= m.refBody() == c.flyby;
                if (orbitDv[assist ? 0 : 1] == 0.0 && ap.status() == "Orbita celu osiągnięta") orbitDv[assist ? 0 : 1] = m.vessel().totalDeltaV();
            }
            if (assist) {
                check(("autopilot z asystą: przelot i lądowanie na " + name).c_str(), passed && ap.missionDone() && m.landed() && m.refBody() == c.target,
                      m.time() / 3600.0);
            } else {
                check(("autopilot wprost: lądowanie na " + name).c_str(), ap.missionDone() && m.landed() && m.refBody() == c.target, m.time() / 3600.0);
            }
        }
        check(("na orbicie " + name + " z asystą zostaje więcej paliwa [m/s]").c_str(), orbitDv[0] > orbitDv[1] + 50.0, orbitDv[0] - orbitDv[1]);
    }
}

void transferTests() {
    const struct { int from, to; double limit; } cases[] = {{kHome, kTarget, 740.0}, {kHome, kInner, 740.0}, {kTarget, kHome, 720.0}, {kInner, kHome, 730.0}};
    for (const auto& c : cases) {
        FlightSim sim;
        sim.placeInOrbit(c.from, 45000.0, 1);
        const Planner planner(sim.system());
        std::string why;
        const auto plan = planner.transfer(sim.state(), c.from, sim.time(), c.to, why);
        double total = 1e9;
        if (plan) {
            sim.nodes = {plan->node};
            const CelestialBody& t = sim.system().body(c.to);
            const double peri = planner.safePeriapsis(c.to);
            for (const auto& seg : sim.predict(true, 7)) {
                if (seg.body == c.to) total = plan->node.dv.x + std::sqrt(lengthSq(seg.start.v) + 2.0 * t.mu * (1.0 / peri - 1.0 / t.soi)) - std::sqrt(t.mu / peri);
            }
        }
        check(("przelot " + sim.system().body(c.from).name + " -> " + sim.system().body(c.to).name + ": zapłon + hamowanie [m/s]").c_str(), total < c.limit, total);
    }
    FlightSim sim;
    sim.placeInOrbit(kHome, 45000.0, 1);
    std::string why;
    // Z wysokiej orbity wokół Żaru na Popiół (zgłoszenie gracza: 258 km było odrzucane jako "brak orbity parkingowej").
    for (const double alt : {60000.0, 258000.0}) {
        FlightSim m;
        m.placeInOrbit(kInner, alt, 2);
        std::string reason;
        const auto plan = Planner(m.system()).transfer(m.state(), kInner, m.time(), kInnerMoon, reason);
        bool reaches = false;
        if (plan) {
            m.nodes = {plan->node};
            for (const auto& seg : m.predict(true, 4)) reaches |= seg.body == kInnerMoon;
        }
        check(("przelot Żar -> Popiół z orbity " + std::to_string(static_cast<int>(alt / 1000)) + " km").c_str(), reaches, plan ? plan->node.dv.x : -1.0);
    }
    {
        FlightSim m;
        m.placeInOrbit(kInner, 380000.0, 2);
        std::string reason;
        check("orbita tuż pod Popiołem: planista mówi, ile obniżyć", !Planner(m.system()).transfer(m.state(), kInner, m.time(), kInnerMoon, reason) &&
                                                                     reason.find("obniż") != std::string::npos);
    }
    check("księżyc innej planety: planista każe najpierw lecieć na planetę", !Planner(sim.system()).transfer(sim.state(), kHome, 0.0, kInnerMoon, why) && why.find("Żar") != std::string::npos);
}

// Przewidywanie hamowania (wskaźnik na HUD i autopilot) zgadza się z prawdziwym hamowaniem w fizyce.
void brakeTests() {
    for (const int body : {kTarget, kInner}) {
        FlightSim sim;
        const DVec3 d = normalize(DVec3{0.3, 0.2, 1.0});
        sim.placeAbove(body, d, 5000.0, d * -150.0 + normalize(cross(d, DVec3{0, 1, 0})) * 120.0, kLanderStage);
        run(sim, 0.5);
        const BrakePrediction p = sim.predictBrake(false, 1.0, true);
        sim.controls.sas = SasMode::Retrograde;
        sim.controls.throttle = 1.0;
        double stopHeight = -1.0;
        for (int i = 0; i < 60 * 120 && !sim.destroyed(); ++i) {
            sim.update(1.0 / 60.0);
            if (length(sim.state().v) < 6.0) {
                stopHeight = sim.heightAboveGround();
                break;
            }
        }
        check("przewidywanie hamowania = hamowanie w fizyce [m]", p.stops && stopHeight > 0.0 && std::abs(p.height - stopHeight) < 150.0, p.height - stopHeight);
    }
    FlightSim crash;
    crash.placeAbove(kTarget, normalize(DVec3{0.3, 0.2, 1.0}), 600.0, normalize(DVec3{0.3, 0.2, 1.0}) * -260.0, kLanderStage);
    run(crash, 0.2);
    const BrakePrediction p = crash.predictBrake(false, 1.0, true);
    check("przewidywanie: za nisko na wyhamowanie", !p.stops && p.impactSpeed > 50.0, p.impactSpeed);
}

void landingTests() {
    // Nogi na Rdzy: miękkie opadnięcie z 4 m - lądownik stoi.
    FlightSim sim;
    const DVec3 dir = normalize(-sim.system().absoluteState(kTarget, 0.0).r);
    sim.placeAbove(kTarget, dir, 3.0, {}, 2);
    sim.toggleLegs();
    run(sim, 20.0);
    check("lądownik staje na nogach", sim.landed() && !sim.destroyed(), dot(sim.forward(), sim.up()));
    const DVec3 r0 = sim.state().r;
    run(sim, 30.0);
    check("stojący lądownik nie zsuwa się [m]", length(sim.state().r - r0) < 0.2, length(sim.state().r - r0));
    // Szybki zapis: kopia obiektu leci dokładnie tak samo.
    FlightSim copy = sim;
    sim.controls.throttle = copy.controls.throttle = 1.0;
    run(sim, 3.0);
    run(copy, 3.0);
    check("kopia lotu (szybki zapis) daje ten sam wynik [m]", length(sim.state().r - copy.state().r) < 1e-6, length(sim.state().r - copy.state().r));
    check("start z powierzchni Rdzy [m]", sim.heightAboveGround() > 10.0, sim.heightAboveGround());

    // Za szybko - rozbicie, także przy prędkości, przy której cienką siatkę można by przeskoczyć (CCD).
    for (const double v : {20.0, 400.0}) {
        FlightSim fast;
        fast.placeAbove(kTarget, dir, 300.0, dir * -v, 2);
        fast.toggleLegs();
        run(fast, 30.0);
        check("uderzenie z dużą prędkością rozbija lądownik", fast.destroyed(), v);
    }

    // Spadochron na Modrej: lądownik bez silnika opada powoli.
    FlightSim chute;
    const DVec3 land = chute.terrain(kHome).launchDir();
    const DVec3 side = normalize(land + normalize(cross(land, DVec3{0, 1, 0})) * 0.003);
    chute.placeAbove(kHome, side, 2500.0, side * -60.0, 2);
    chute.toggleLegs();
    chute.deployChute();
    chute.controls.sas = SasMode::SurfaceUp;
    run(chute, 600.0);
    check("lądowanie na spadochronie", chute.landed() && !chute.destroyed(), chute.heightAboveGround());
}

void autopilotTests() {
    for (const int body : {kTarget, kMoon, kInner, kInnerMoon, kSpark, kIce}) {
        FlightSim sim;
        sim.placeInOrbit(body, body == kMoon ? 15000.0 : body == kInnerMoon ? 9500.0 : 38000.0, 2);
        Autopilot ap(sim);
        ap.start(AutoTask::Land);
        for (int i = 0; i < 60 * 3600 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
        }
        const std::string name = "autopilot ląduje: " + sim.system().body(body).name;
        check(name.c_str(), sim.landed() && !sim.destroyed() && !ap.failed(), sim.vessel().totalDeltaV());
        const std::string atBase = "autopilot trafia w bazę na " + sim.system().body(body).name + " [m]";
        check(atBase.c_str(), sim.baseDistance() < 250.0, sim.baseDistance());
        check("przyziemienie miękkie [m/s]", sim.touchdownSpeed() < kSoftTouch, sim.touchdownSpeed());
    }
    // Misja włączona, gdy statek już spada na cel (ćwiczenie lądowania z menu) - ma lądować, a nie planować orbitę.
    {
        FlightSim sim;
        const DVec3 d = normalize(normalize(-sim.system().absoluteState(kTarget, 0.0).r) + DVec3{0.35, 0.25, 0.4});
        sim.placeAbove(kTarget, d, 900.0, d * -35.0, 2);
        Autopilot ap(sim);
        ap.start(AutoTask::Mission);
        run(sim, 120.0, &ap);
        check("misja włączona tuż nad Rdzą kończy się lądowaniem", sim.landed() && !sim.destroyed(), sim.vessel().totalDeltaV());
    }
    // Modra: wejście w atmosferę i spadochron, z każdą ilością paliwa (pełny lądownik musi dohamować silnikiem).
    for (const double fuel : {2300.0, 1200.0, 400.0}) {
        FlightSim sim;
        sim.placeInOrbit(kHome, 48000.0, 2);
        sim.vessel().setFuel(2, fuel);
        Autopilot ap(sim);
        ap.start(AutoTask::Land);
        bool chute = false;
        for (int i = 0; i < 60 * 1800 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
            chute |= sim.vessel().chuteDeployed;
        }
        check("autopilot ląduje na Modrej na spadochronie", chute && sim.landed() && !sim.destroyed() && !ap.failed(), fuel);
        check("lądowisko na lądzie", sim.terrain(kHome).solidHeight(sim.up()) > 0.0, sim.groundHeight());
        check("spadochron niedaleko wyrzutni (do 5 km) [m]", sim.baseDistance() < 5000.0, sim.baseDistance());
    }
    // Powroty: z orbity Perły (także bez paliwa na orbitę Modrej - prosto w atmosferę).
    for (const double fuel : {2000.0, 300.0}) {
        FlightSim sim;
        sim.placeInOrbit(kMoon, 15000.0, 2);
        sim.vessel().setFuel(2, fuel);
        sim.targetBody = kHome;
        Autopilot ap(sim);
        ap.start(AutoTask::Mission);
        for (int i = 0; i < 60 * 3600 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
        }
        check("autopilot wraca z Perły na Modrą", ap.missionDone() && sim.landed() && sim.refBody() == kHome && !sim.destroyed(), fuel);
    }
    // Z Popiołu na Żar (ciasna strefa wpływu małego księżyca) i z Rdzy na Żar (tor nie może zahaczyć o Popiół).
    for (const int from : {kInnerMoon, kTarget}) {
        FlightSim sim;
        sim.placeInOrbit(from, from == kInnerMoon ? 9500.0 : 45000.0, from == kInnerMoon ? 2 : 1);
        sim.targetBody = kInner;
        Autopilot ap(sim);
        ap.start(AutoTask::Mission);
        for (int i = 0; i < 60 * 3600 && ap.active(); ++i) {
            ap.update(1.0 / 60.0);
            sim.update(1.0 / 60.0);
        }
        check(from == kInnerMoon ? "autopilot: Popiół -> Żar" : "autopilot: Rdza -> Żar", ap.missionDone() && sim.landed() && sim.refBody() == kInner && !sim.destroyed(),
              sim.vessel().totalDeltaV());
    }
    // Misja na planetę wewnętrzną i z powrotem.
    {
        FlightSim sim;
        sim.targetBody = kInner;
        Autopilot ap(sim);
        for (const int goal : {kInner, kHome}) {
            sim.targetBody = goal;
            ap.start(AutoTask::Mission);
            for (int i = 0; i < 60 * 7200 && ap.active() && !ap.missionDone(); ++i) {
                ap.update(1.0 / 60.0);
                sim.update(1.0 / 60.0);
            }
            check(goal == kInner ? "cała misja: od wyrzutni do lądowania na Żarze" : "powrót z Żaru i lądowanie na Modrej",
                  ap.missionDone() && sim.landed() && sim.refBody() == goal && !sim.destroyed(), sim.vessel().totalDeltaV());
        }
    }
    // Cała misja: wyrzutnia -> orbita -> Rdza -> lądowanie.
    FlightSim sim;
    Autopilot ap(sim);
    ap.start(AutoTask::Mission);
    for (int i = 0; i < 60 * 7200 && ap.active() && !ap.missionDone(); ++i) {
        ap.update(1.0 / 60.0);
        sim.update(1.0 / 60.0);
    }
    check("cała misja: od wyrzutni do lądowania na Rdzy", ap.missionDone() && sim.landed() && sim.refBody() == kTarget && !sim.destroyed(), sim.time());
    check("po lądowaniu zostało paliwo [m/s]", sim.vessel().totalDeltaV() > 0.0, sim.vessel().totalDeltaV());
    // I z powrotem: start z Rdzy, przelot, orbita Modrej, spadochron.
    ap.start(AutoTask::Mission);
    check("misja do celu, na którym statek stoi, odmawia", ap.failed() && !ap.active());
    sim.targetBody = kHome;
    ap.start(AutoTask::Mission);
    for (int i = 0; i < 60 * 7200 && ap.active() && !ap.missionDone(); ++i) {
        ap.update(1.0 / 60.0);
        sim.update(1.0 / 60.0);
    }
    check("powrót z Rdzy i lądowanie na Modrej", ap.missionDone() && sim.landed() && sim.refBody() == kHome && !sim.destroyed(), sim.vessel().totalDeltaV());
}

} // namespace

int main() {
    keplerTests();
    systemTests();
    vesselTests();
    terrainTests();
    padTests();
    freeFallTests();
    railsTests();
    hohmannTests();
    soiTests();
    transferTests();
    assistTests();
    planetAssistTests();
    inclinationTests();
    recordTests();
    dockTests();
    brakeTests();
    landingTests();
    autopilotTests();
    std::printf("koniec, błędów: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
