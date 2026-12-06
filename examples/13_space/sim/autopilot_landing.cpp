// Autopilot: zejście z orbity, hamowanie na silniku, podejście i przyziemienie, wejście w atmosferę i spadochron.
#include "sim/autopilot.h"

#include <algorithm>
#include <cmath>

#include "sim/gravity.h"

namespace space {

namespace {
// Drugi stopień hamuje do tej wysokości nad terenem, potem odpada (nie ma nóg). Spada przed lądownik, który dalej zwalnia.
constexpr double kStageDropHeight = 1200.0;
constexpr double kBrakeMargin = 260.0;       // hamowanie celuje w zatrzymanie tyle metrów nad terenem (plus zapas na start)
constexpr double kBaseTrackWidth = 3000.0;   // baza tak blisko pod torem orbity - celujemy w nią
} // namespace

// Czy orbita przechodzi nad bazą: odległość bazy od płaszczyzny orbity (rzut na normalną h) mniejsza niż kBaseTrackWidth.
bool Autopilot::baseUnderTrack() const {
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    if (!aimAtBase || !terr.hasBase()) return false;
    const OrbitElements el = computeElements(sim_.state(), sim_.ref().mu);
    return std::abs(dot(terr.baseDir(), normalize(el.h))) * sim_.ref().radius < kBaseTrackWidth;
}

// Lot po zejściu z orbity: kiedy zacząć hamować (bisekcja po czasie - im później, tym niżej się zatrzymamy) i gdzie się zatrzymamy.
bool Autopilot::landingPoint(const ManeuverNode& node, DVec3& where, bool exact) const {
    const double mu = sim_.ref().mu;
    // Stożkowa (szybko, do przeglądu 48 chwil zapłonu) albo tor ze wszystkimi ciałami - przy Perle przyciąganie Modrej
    // przesuwa lądowisko po pół obiegu o kilka kilometrów.
    const auto fly = [&](const OrbitState& from, double t0, double dt) { return exact ? sim_.coast(from, t0, dt) : propagate(from, mu, dt); };
    OrbitState at = fly(sim_.state(), sim_.time(), node.time - sim_.time());
    at.v += nodeDeltaV(node, at);
    double impact = timeToRadius(at, mu, sim_.ref().radius, false);
    if (exact) {
        // Chwila zejścia do poziomu 0 w prawdziwym ruchu: przy płytkim zejściu (Popiół, pływy Żaru) wypada wyraźnie inaczej
        // niż na stożkowej, a to górna granica szukania chwili hamowania.
        const double limit = impact > 0.0 ? impact * 1.5 + 120.0 : computeElements(at, mu).period;
        OrbitState x = at;
        impact = -1.0;
        for (double t = 0.0; t < limit; t += 10.0) {
            const OrbitState next = sim_.coast(x, node.time + t, 10.0);
            if (length(next.r) < sim_.ref().radius) {
                impact = t + 10.0;
                break;
            }
            x = next;
        }
    }
    if (impact < 0.0) return false;
    const auto stopAt = [&](double t) { return sim_.predictBrakeFrom(fly(at, node.time, t), sim_.vessel(), 0.94, false, kStageDropHeight); };
    double lo = 0.0, hi = impact;
    for (int i = 0; i < 16; ++i) {
        const double mid = 0.5 * (lo + hi);
        const BrakePrediction p = stopAt(mid);
        ((p.stops && p.height > kBrakeMargin + 120.0) ? lo : hi) = mid;
    }
    const BrakePrediction p = stopAt(lo);
    where = p.stopDir;
    return p.stops;
}

// Początek lądowania: wybór kroku zależnie od stanu (stoi, tor już przecina grunt, spadochron, zostawienie stopnia).
// Z orbity szuka chwili zapłonu zejścia (48 prób w ciągu obiegu): najlepiej z końcem toru przy bazie, inaczej nad
// oświetlonym i równym terenem.
void Autopilot::startDescent() {
    const OrbitState s = sim_.state();
    const CelestialBody& b = sim_.ref();
    const OrbitElements el = computeElements(s, b.mu);
    if (sim_.landed()) {
        finish("Statek już stoi");
        return;
    }
    // Tor już przecina powierzchnię - tylko hamowanie.
    const bool chute = sim_.chuteLands(sim_.refBody());
    if (keepStage && !chute && sim_.canUndock()) {
        sim_.undock();
        setStep(Step::Deorbit, "Rozłączenie - stopień 2 czeka na orbicie");
        return;
    }
    if (chute && el.periapsis < b.radius + b.atmosphere.height * 0.75) {
        setStep(Step::Entry, "Opadanie");
        return;
    }
    if (el.periapsis < b.radius) {
        setStep(Step::Braking, "Opadanie");
        return;
    }
    if (!el.closed()) {
        fail("najpierw wejdź na orbitę");
        return;
    }
    // Zejście z orbity: zapłon wstecz obniża perycentrum pod powierzchnię. Wybieramy chwilę, w której tor kończy się przy bazie
    // (gdy orbita nad nią przechodzi), a w innym razie nad oświetlonym i możliwie równym terenem.
    const double mu = b.mu;
    const bool aimBase = baseUnderTrack();
    double bestScore = -1e30;
    ManeuverNode best;
    // Perycentrum toru zejścia: zwykle 0,9 promienia (płytkie zejście, mało paliwa). Gdy inne ciało silnie zaburza ruch (Popiół
    // tuż przy Żarze - pływy to kilka % jego grawitacji), płytki tor potrafi ominąć grunt - schodzimy głębiej.
    const double tide = length(perturbingAcceleration(sim_.system(), sim_.refBody(), s.r, sim_.time())) / (b.mu / lengthSq(s.r));
    const double deorbitDepth = tide > 0.01 ? 0.8 : 0.9;
    const DVec3 sun = normalize(-sim_.system().absoluteState(sim_.refBody(), sim_.time()).r);
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    for (int i = 0; i < 48; ++i) {
        ManeuverNode n;
        n.time = sim_.time() + 150.0 + el.period * i / 48.0;
        // Stan w chwili zapłonu z prawdziwego ruchu (przy Popiele pływy Żaru wydłużają niską orbitę w kilka minut).
        const OrbitState at = sim_.coast(s, sim_.time(), n.time - sim_.time());
        const double r = length(at.r);
        const double lowPeri = chute ? entryPeriapsis(sim_.refBody()) : b.radius * deorbitDepth;
        n.dv.x = std::sqrt(mu * (2.0 / r - 2.0 / (r + lowPeri))) - length(at.v);
        OrbitState after = at;
        after.v += nodeDeltaV(n, at);
        DVec3 d;
        if (chute) {
            if (!predictEntry(after, d, n.time)) continue;   // lot do atmosfery ze wszystkimi ciałami - jak przy dostrajaniu
        } else {
            const double dt = timeToRadius(after, mu, b.radius + 1500.0, false);
            if (dt < 0.0) continue;
            d = normalize(propagate(after, mu, dt).r);
        }
        const double h = terr.height(d);
        double rough = 0.0;
        const DVec3 side = normalize(cross(d, DVec3{0.3, 1.0, 0.2}));
        for (int k = 0; k < 8; ++k) rough += std::abs(terr.height(normalize(d + rotateAround(side, d, k * 0.785) * (1500.0 / b.radius))) - h);
        bool water = terr.hasWater() && terr.solidHeight(d) < 0.0;
        // Opór zmienia lądowisko o 2-3 km wzdłuż lotu - ląd ma być w całym tym pasie.
        if (chute && terr.hasWater()) {
            const DVec3 along = normalize(rejectFrom(at.v, normalize(after.r)));
            const DVec3 axis = normalize(cross(normalize(after.r), along));
            for (int k = -4; k <= 4; ++k) water |= terr.solidHeight(rotateAround(d, axis, k * 1500.0 / b.radius)) < 0.0;
        }
        double score = std::min(0.5, dot(d, sun)) * 3000.0 - rough - std::max(0.0, h) * 0.2 - (water ? 5000.0 : 0.0);
        if (aimBase) {
            DVec3 stop = d;
            if (!chute && !landingPoint(n, stop)) continue;
            score = -sim_.baseDistance(stop);
        }
        if (score > bestScore) {
            bestScore = score;
            best = n;
        }
    }
    // Przy bazie: chwilę zapłonu dostrajamy złotym podziałem - lądowisko przesuwa się wzdłuż toru płynnie z czasem zapłonu.
    if (aimBase && bestScore > -1e29) {
        const double lowPeri = chute ? entryPeriapsis(sim_.refBody()) : b.radius * deorbitDepth;
        const auto withTime = [&](double time) {
            ManeuverNode n = best;
            n.time = time;
            const OrbitState at = sim_.coast(s, sim_.time(), time - sim_.time());
            n.dv.x = std::sqrt(mu * (2.0 / length(at.r) - 2.0 / (length(at.r) + lowPeri))) - length(at.v);
            return n;
        };
        // Dostrajanie już w dokładnym modelu grawitacji (stożkowa wybrała tylko okolicę chwili zapłonu).
        const auto miss = [&](double time) {
            const ManeuverNode n = withTime(time);
            DVec3 stop;
            if (!chute) return landingPoint(n, stop, true) ? sim_.baseDistance(stop) : 1e30;
            OrbitState after = sim_.coast(s, sim_.time(), time - sim_.time());
            after.v += nodeDeltaV(n, after);
            return predictEntry(after, stop, time) ? sim_.baseDistance(stop) : 1e30;
        };
        // Najpierw przegląd w dokładnym modelu (pływy przesuwają lądowisko nawet o kilkanaście km), potem złoty podział wokół
        // najlepszej próbki.
        // Cały obieg (32 próbki) - niska orbita przy Popiele obraca się pod wpływem Żaru tak szybko, że najlepsza chwila bywa
        // zupełnie gdzie indziej niż na stożkowej.
        const double step = el.period / 32.0;
        double bestTime = best.time, bestMiss = miss(best.time);
        for (double tt = sim_.time() + 120.0; tt < sim_.time() + 120.0 + el.period; tt += step) {
            const double m = miss(tt);
            if (m < bestMiss) {
                bestMiss = m;
                bestTime = tt;
            }
        }
        double lo = std::max(sim_.time() + 120.0, bestTime - step), hi = bestTime + step;
        for (int k = 0; k < 24; ++k) {
            const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
            if (miss(m1) < miss(m2)) hi = m2;
            else lo = m1;
        }
        best = withTime(0.5 * (lo + hi));
    }
    sim_.nodes.clear();
    sim_.nodes.push_back(best);
    setStep(Step::DeorbitNode, aimBase ? "Zejście z orbity - cel: baza" : "Zejście z orbity");
}

// --- Lądowanie na planecie z gęstą atmosferą ---

double Autopilot::entryPeriapsis(int body) const {
    const CelestialBody& b = sim_.system().body(body);
    return b.radius + b.atmosphere.height * 0.4;   // Modra: ok. 13 km - jeden przelot przez powietrze wystarcza
}

// Symulacja wejścia w atmosferę (kroki 0,5 s, grawitacja + opór lądownika): true, gdy statek opadnie do 2 km nad
// teren (dalej spadochron), false - gdy wyleci z powrotem w kosmos. dir = kierunek punktu przyziemienia.
bool Autopilot::predictEntry(const OrbitState& start, DVec3& dir, double startTime) const {
    const CelestialBody& b = sim_.ref();
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    const double top = timeToRadius(start, b.mu, b.radius + b.atmosphere.height, false);
    if (top < 0.0) return false;
    // startTime >= 0: lot do atmosfery w dokładnym modelu grawitacji (chwila startu potrzebna do położenia innych ciał).
    OrbitState s = startTime >= 0.0 ? sim_.coast(start, startTime, top) : propagate(start, b.mu, top);
    const StageDef& d = stageDefs()[kLanderStage];
    const double mass = d.dryMass + sim_.vessel().fuel(kLanderStage), area = FlightSim::landerDragArea();
    const double dt = 0.5;
    for (int i = 0; i < 4000; ++i) {
        const double r = length(s.r), h = r - b.radius, speed = length(s.v);
        dir = s.r / r;
        if (h > b.atmosphere.height + 500.0) return false;   // wyleciał z powrotem w kosmos
        if (h - terr.height(dir) < 2000.0) return true;      // niżej opada prawie pionowo na spadochronie
        s.v += (s.r * (-b.mu / (r * r * r)) - s.v * (0.5 * b.density(h) * speed * area / mass)) * dt;
        s.r += s.v * dt;
    }
    return false;
}

// Tyłem do lotu przez atmosferę; spadochron otwiera się, gdy ciśnienie dynamiczne na to pozwala. Ciężki lądownik spada za
// szybko (q zależy od masy, nie od wysokości) - wtedy nisko pomaga silnik.
void Autopilot::updateEntry(double dt) {
    const OrbitState s = sim_.state();
    const CelestialBody& b = sim_.ref();
    const double alt = sim_.altitude(), ground = sim_.heightAboveGround(), q = sim_.dynamicPressure();
    const bool falling = sim_.verticalSpeed() < 0.0;
    timer_ += dt;
    point(length(s.v) > 3.0 ? s.v * -1.0 : sim_.up());
    if (alt > b.atmosphere.height + 4000.0) {
        throttleTo(0.0);
        status_ = "Lot do atmosfery";
        const double top = timeToRadius(s, b.mu, b.radius + b.atmosphere.height + 3000.0, false);
        if (top > 60.0) warpTo(sim_.time() + top);
        else if (top < 0.0) fail("tor omija atmosferę");
        return;
    }
    status_ = "Hamowanie w atmosferze";
    if (sim_.vessel().activeStage() < kLanderStage) {
        throttleTo(0.0);
        if (falling && timer_ > 1.5) {   // stopnie po kolei, z przerwą na rozejście się
            sim_.stage();
            timer_ = 0.0;
        }
        return;
    }
    // Czekanie w powietrzu przyspieszamy (pełna fizyka), tuż przed otwarciem czaszy wracamy do x1.
    if (allowWarp && sim_.warpTarget() <= 0.0 && !sim_.onRails()) sim_.setWarpIndex(ground > 9000.0 ? 2 : 0);
    if (!falling || ground > 6000.0) {
        throttleTo(0.0);
        return;
    }
    if (!sim_.vessel().legsDeployed) sim_.toggleLegs();
    if (ground > 2800.0) return;
    const bool fuel = sim_.vessel().fuel(kLanderStage) > 0.0;
    if (q < FlightSim::kChuteOpenPressure * 0.9) {
        throttleTo(0.0);
        if (ground < 2000.0) sim_.deployChute();   // nie wyżej: pod czaszą opada się długo
        if (sim_.vessel().chuteDeployed) setStep(Step::Chute, "Spadochron");
    } else if (fuel && alignment(s.v * -1.0) > 0.95) {
        status_ = "Dohamowanie silnikiem";
        throttleTo(1.0);
    }
}

// Pod czaszą: pionowo w dół, tuż nad ziemią krótki ciąg łagodzi przyziemienie.
void Autopilot::updateChute() {
    const double ground = sim_.heightAboveGround(), vv = sim_.verticalSpeed();
    point(sim_.up());
    status_ = "Opadanie na spadochronie";
    if (!sim_.vessel().chuteDeployed && !sim_.landed()) {   // zerwany - ratuje silnik
        spot_ = flatSpot(200.0);
        setStep(Step::Descent, "Podejście do lądowania");
        return;
    }
    if (allowWarp && sim_.warpTarget() <= 0.0 && !sim_.onRails()) sim_.setWarpIndex(ground > 250.0 ? 2 : 0);
    const double full = sim_.vessel().availableThrust(sim_.pressure());
    double throttle = 0.0;
    if (ground < 25.0 && ground > 0.5 && full > 0.0) throttle = std::clamp((-2.5 - vv) * 1.2 * sim_.vessel().mass() / full, 0.0, 0.6);
    throttleTo(throttle);
    if (ground < 0.5 || sim_.landed() || (ground < 4.0 && std::abs(vv) < 0.4)) setStep(Step::Touchdown, "Przyziemienie");
}

// Hamuje cały zestaw: drugi stopień spala swoje paliwo, zanim odpadnie (oszczędza paliwo lądownika na powrót).
double Autopilot::brakeStopHeight(double& stopTime) const {
    const BrakePrediction p = sim_.predictBrake(false, 0.94, false, kStageDropHeight);
    stopTime = p.time;
    return p.stops ? p.height : -1000.0;
}

// Hamowanie silnikiem przed lądowaniem: dziób wstecz, zapłon dopiero, gdy prognoza (brakeStopHeight) mówi, że
// dłużej czekać nie można; po drodze odrzucenie stopnia 2, nogi, a przy małej prędkości - wybór miejsca przyziemienia.
void Autopilot::updateBraking() {
    const OrbitState s = sim_.state();
    const double speed = length(s.v);
    const double ground = sim_.heightAboveGround();
    status_ = burning_ ? "Hamowanie" : "Opadanie - czekam na hamowanie";
    point(s.v * -1.0);
    if (!burning_ && ground > 60000.0 && dot(s.v, s.r) < 0.0) {
        // Długi lot po zejściu z orbity: przyspieszamy do wysokości 40 km.
        const double dt = timeToRadius(s, sim_.ref().mu, sim_.ref().radius + 45000.0, false);
        if (dt > 30.0) warpTo(sim_.time() + dt);
        return;
    }
    if (sim_.time() - lastCheck_ > 0.2 || lastCheck_ < 0.0) {
        double stop = 0.0;
        stopHeight_ = brakeStopHeight(stop);
        lastCheck_ = sim_.time();
    }
    const double margin = kBrakeMargin;
    if (!burning_) {
        throttleTo(0.0);
        if (stopHeight_ < margin + 120.0 && dot(s.v, s.r) < 0.0) burning_ = true;
        return;
    }
    // Drugi stopień nie ląduje (nie ma nóg): tuż nad ziemią odpada, nawet z resztką paliwa - spada przed lądownik, który dalej hamuje.
    if (sim_.vessel().activeStage() < kLanderStage && ground < kStageDropHeight) {
        sim_.stage();
        return;
    }
    if (!sim_.vessel().legsDeployed && ground < 6000.0 && sim_.vessel().activeStage() == kLanderStage) sim_.toggleLegs();
    if (speed < 22.0 || (ground < 400.0 && speed < 40.0)) {
        spot_ = aimAtBase && sim_.baseDistance() < 2500.0 ? sim_.terrain(sim_.refBody()).baseDir() : flatSpot(260.0);
        setStep(Step::Descent, "Podejście do lądowania");
        return;
    }
    const double aligned = alignment(s.v * -1.0);
    // Pełny ciąg, gdy przewidywane zatrzymanie jest nisko; wyżej - odpuszczamy (oszczędność paliwa).
    throttleTo(aligned > 0.95 ? std::clamp(1.0 - (stopHeight_ - margin) / 500.0, 0.0, 1.0) : 0.0);
    if (autoStage()) return;   // wypalony drugi stopień odpada, hamowanie przejmuje lądownik
    if (sim_.vessel().fuel(sim_.vessel().activeStage()) <= 0.0) fail("brak paliwa do hamowania");
}

// --- Księżyc na drodze ---

DVec3 Autopilot::flatSpot(double radius) const {
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    const DVec3 d = sim_.up();
    const DVec3 side = normalize(cross(std::abs(d.y) < 0.9 ? DVec3{0, 1, 0} : DVec3{1, 0, 0}, d)), fwd = cross(d, side);
    DVec3 best = d;
    double bestScore = 1e30;
    for (int i = -6; i <= 6; ++i) {
        for (int j = -6; j <= 6; ++j) {
            const double x = radius * i / 6.0, y = radius * j / 6.0;
            const DVec3 p = normalize(d + (side * x + fwd * y) * (1.0 / terr.radius()));
            const DVec3 n = terr.normal(p, 6.0), n2 = terr.normal(p, 14.0);
            double score = (1.0 - dot(n, p)) * 900.0 + (1.0 - dot(n2, p)) * 900.0 + std::hypot(x, y) / radius * 1.2;
            if (terr.hasWater() && terr.solidHeight(p) < 1.0) score += 1000.0;
            if (score < bestScore) {
                bestScore = score;
                best = p;
            }
        }
    }
    return best;
}

// Końcówka: regulator prędkości. Poziomo leci nad wybrane równe miejsce i tam zeruje prędkość, pionowo schodzi tym
// wolniej, im niżej (z wysokości h da się wyhamować z sqrt(2 a h)).
void Autopilot::updateDescent(double dt) {
    const OrbitState s = sim_.state();
    const DVec3 up = sim_.up();
    const double ground = sim_.heightAboveGround();
    const double g = sim_.ref().mu / lengthSq(s.r);
    const double full = sim_.vessel().availableThrust(sim_.pressure());
    if (full <= 0.0) {
        fail("brak paliwa do lądowania");
        return;
    }
    if (sim_.vessel().activeStage() < kLanderStage) {
        sim_.stage();
        return;
    }
    if (!sim_.vessel().legsDeployed) sim_.toggleLegs();
    const double aMax = full / sim_.vessel().mass();
    const DVec3 offset = rejectFrom(spot_ * length(s.r) - s.r, up);
    const double dist = length(offset);
    const DVec3 vh = rejectFrom(s.v, up);
    const double vv = dot(s.v, up);
    // Nad miejsce: prędkość rośnie z odległością; nad samym punktem zero.
    DVec3 wantH = dist > 0.5 ? offset / dist * std::min(dist > 300.0 ? 30.0 : 14.0, dist * 0.22) : DVec3{};   // daleko od celu - szybciej
    double wantV = -std::clamp(std::sqrt(2.0 * 0.30 * std::max(0.1, aMax - g) * std::max(0.0, ground - 1.5)), 0.9, 28.0);
    if (dist > 12.0 && ground < 60.0) wantV = std::max(wantV, -0.5 + (60.0 - ground) * 0.05);   // najpierw nad punkt, potem w dół
    if (ground < 12.0) wantH = {};
    if (length(vh) > 9.0) wantV = std::max(wantV, ground < 150.0 ? -2.0 : -12.0);
    DVec3 a = (wantH - vh) * 0.9 + up * ((wantV - vv) * 1.6 + g);
    // Przechył najwyżej ok. 25 st. (przy ziemi 8 st.).
    // Wyjątek: duża prędkość w bok (pagórki skróciły hamowanie) - wtedy najpierw ją gasimy, mocno przechyleni, nie tracąc wysokości.
    const bool fast = length(vh) > 9.0 && ground > 8.0;
    const double av = std::max((fast ? 1.0 : 0.25) * g, dot(a, up));
    DVec3 ah = rejectFrom(a, up);
    double ahMax = av * std::tan((ground > 25.0 ? 25.0 : 8.0) * kPi / 180.0);
    if (fast) ahMax = std::min(av * std::tan(72.0 * kPi / 180.0), std::sqrt(std::max(0.0, 0.81 * aMax * aMax - av * av)));
    if (length(ah) > ahMax) ah = normalize(ah) * ahMax;
    a = up * av + ah;
    point(a);
    throttleTo(std::clamp(dot(up * dot(a, up) + ah, sim_.forward()) / aMax, 0.0, 1.0));
    status_ = ground > 12.0 ? "Podejście do lądowania" : "Przyziemienie";
    timer_ += dt;
    const bool slow = length(s.v) < 0.35;
    if ((ground < 0.35 && length(vh) < 4.0) || (ground < 2.5 && slow && timer_ > 3.0)) {
        throttleTo(0.0);
        setStep(Step::Touchdown, "Wyłączenie silnika");
    }
}

} // namespace space
