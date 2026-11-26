// Komputer pokładowy: start z zakrętem grawitacyjnym, wykonywanie węzłów, cała misja, lądowanie na silniku.
#include "sim/autopilot.h"

#include <algorithm>
#include <cmath>

namespace space {

namespace {
// Drugi stopień hamuje do tej wysokości nad terenem, potem odpada (nie ma nóg). Spada przed lądownik, który dalej zwalnia.
constexpr double kStageDropHeight = 1200.0;
} // namespace

void Autopilot::start(AutoTask task) {
    task_ = task;
    failed_ = false;
    missionDone_ = false;
    burning_ = false;
    simStart_ = sim_.time();
    corrections_ = 0;
    fixedOrbit_ = false;
    directEntry_ = false;
    rendezvousTries_ = 0;
    switch (task) {
    case AutoTask::None: stop(); break;
    case AutoTask::Launch:
        ascentNormal_ = launchNormal(launchInclination);
        if (!sim_.launched() || sim_.landed() || sim_.mode() == MotionMode::Surface) setStep(Step::Ascent, "Start: lot pionowy");
        else setStep(Step::Coast, "Lot do apocentrum");
        break;
    case AutoTask::ExecuteNode:
        if (sim_.nodes.empty()) fail("Brak zaplanowanego manewru");
        else setStep(Step::Node, "Manewr: ustawianie");
        break;
    case AutoTask::Land: startDescent(); break;
    case AutoTask::Dock:
        if (!sim_.parkedHere()) fail("nie ma do czego cumować w tej strefie");
        else if (sim_.landed() || sim_.mode() == MotionMode::Surface) fail("najpierw wejdź na orbitę");
        else setStep(Step::Rendezvous, "Spotkanie");
        break;
    case AutoTask::Mission:
        ascentNormal_ = launchNormal(0.0);
        if (sim_.launched() && sim_.landed() && sim_.refBody() == sim_.targetBody) fail("statek stoi już u celu - wybierz inny (Tab)");
        else if (!sim_.launched() || sim_.landed()) setStep(Step::Ascent, "Start: lot pionowy");
        else if (const OrbitElements el = computeElements(sim_.state(), sim_.ref().mu);
                 sim_.refBody() == sim_.targetBody && el.energy < 0.0 && el.periapsis < sim_.ref().radius) startDescent();   // już spada - ląduj
        else if (keepStage && sim_.parkedHere() && sim_.refBody() != sim_.targetBody) setStep(Step::Rendezvous, "Spotkanie ze stopniem 2");
        else if (sim_.refBody() == sim_.targetBody) setStep(Step::WaitCapture, "Przy celu");
        else if (sim_.system().body(sim_.targetBody).parent == sim_.refBody()) {
            // Na orbicie parkingowej (tor nie dochodzi do księżyca) trzeba dopiero zaplanować przelot; w drodze - poprawić kurs.
            bool onCourse = sim_.refBody() == kStar;
            for (const TrajectorySegment& seg : sim_.predict(false, 3)) onCourse |= seg.body == sim_.targetBody;
            if (onCourse) setStep(Step::PlanCorrection, "Korekta kursu");
            else setStep(Step::PlanTransfer, "Planowanie przelotu");
        } else setStep(Step::PlanTransfer, "Planowanie przelotu");
        break;
    }
}

void Autopilot::stop() {
    if (task_ == AutoTask::None) return;
    task_ = AutoTask::None;
    step_ = Step::Idle;
    release();
    throttleTo(0.0);
    sim_.controls.translation = {};
    sim_.warpTo(0.0);
    sim_.controls.sas = SasMode::Hold;
}

void Autopilot::setStep(Step s, const std::string& status) {
    step_ = s;
    status_ = status;
    timer_ = 0.0;
    burning_ = false;
    lastCheck_ = -1e9;
}

void Autopilot::fail(const std::string& why) {
    stop();
    failed_ = true;
    status_ = "Autopilot: " + why;
    sim_.events().push_back({FlightEventType::Warning, status_, {}, 0.0f});
}

void Autopilot::finish(const std::string& text) {
    stop();
    status_ = text;
    sim_.events().push_back({FlightEventType::Good, text, {}, 0.0f});
}

void Autopilot::point(const DVec3& dir) {
    sim_.controls.useDirection = true;
    sim_.controls.direction = dir;
}
void Autopilot::release() { sim_.controls.useDirection = false; }
double Autopilot::alignment(const DVec3& dir) const { return dot(sim_.forward(), normalize(dir)); }

void Autopilot::warpTo(double t) {
    if (allowWarp && t > sim_.time() + 5.0 && sim_.warpTarget() <= 0.0 && sim_.canUseRails()) sim_.warpTo(t);
}

bool Autopilot::autoStage() {
    if (!sim_.launched() || sim_.vessel().fuel(sim_.vessel().activeStage()) > 0.0) return false;
    if (sim_.vessel().activeStage() >= kLanderStage) return false;
    sim_.stage();
    return true;
}

// --- Start ---

// Płaszczyzna orbity: musi zawierać kierunek "w górę" z miejsca startu, a jej normalna ma z osią północy kąt równy nachyleniu.
// Z szerokości geograficznej phi nie da się wejść na nachylenie mniejsze niż phi - wtedy najbliższe możliwe.
DVec3 Autopilot::launchNormal(double inclination) const {
    const DVec3 up = sim_.up();
    const DVec3 north = rejectFrom(DVec3{0.0, 1.0, 0.0}, up);
    const double cosLat = length(north);
    if (cosLat < 1e-6) return normalize(cross(up, DVec3{1.0, 0.0, 0.0}));   // na biegunie każdy kierunek jest dobry
    const DVec3 n = north / cosLat, w = cross(up, n);   // w: na zachód
    const double a = std::clamp(std::cos(inclination) / cosLat, -1.0, 1.0), c = std::sqrt(1.0 - a * a);
    // Z dwóch płaszczyzn wybieramy tę, w której start leci na północ (jak z równika na orbitę biegunową).
    const DVec3 n1 = n * a + w * c, n2 = n * a - w * c;
    return dot(cross(n1, up), n) >= dot(cross(n2, up), n) ? n1 : n2;
}

// Mały księżyc ma ciasną strefę wpływu - orbita parkingowa musi być niżej niż zwykle.
double Autopilot::parkingAltitude() const {
    const CelestialBody& b = sim_.ref();
    return std::min(orbitAltitude, std::max(b.maxTerrain + 4500.0, b.soi * 0.45 - b.radius));
}

void Autopilot::updateAscent() {
    const OrbitState s = sim_.state();
    const DVec3 up = sim_.up();
    // Kierunek "w poziomie" wzdłuż płaszczyzny docelowej orbity (dla nachylenia 0 - na wschód).
    const DVec3 east = normalize(cross(ascentNormal_, up));
    const CelestialBody& b = sim_.ref();
    const OrbitElements el = computeElements(s, b.mu);
    if (!sim_.launched() || sim_.landed()) {
        throttleTo(1.0);
        point(up);
        return;
    }
    if (autoStage()) return;
    if (sim_.vessel().legsDeployed && sim_.heightAboveGround() > 60.0) sim_.toggleLegs();   // start z innej planety
    const double target = b.radius + parkingAltitude();
    if (el.apoapsis >= target && el.energy < 0.0) {
        throttleTo(0.0);
        setStep(Step::Coast, "Lot bezwładny do apocentrum");
        return;
    }
    // Zakręt grawitacyjny: kąt nad horyzontem maleje z wysokością (od 90 st. do prawie 0 przy granicy atmosfery).
    const double ground = sim_.heightAboveGround();
    double pitch = 90.0;
    const double top = std::max(b.atmosphere.height, 12000.0);
    if (ground > 350.0) pitch = 90.0 * (1.0 - std::sqrt(std::clamp((ground - 350.0) / (top * 1.05), 0.0, 1.0)));
    pitch = std::max(pitch, 2.0);
    if (s.v.x == 0.0 && s.v.y == 0.0 && s.v.z == 0.0) pitch = 90.0;
    DVec3 dir = normalize(up * std::sin(pitch * kPi / 180.0) + east * std::cos(pitch * kPi / 180.0));
    // W gęstym powietrzu nie odchylamy dzioba od kierunku lotu o więcej niż kilka stopni (siły boczne).
    if (sim_.dynamicPressure() > 4000.0 && length(s.v) > 60.0) {
        const DVec3 v = normalize(s.v);
        const double maxAngle = 7.0 * kPi / 180.0;
        const double ang = std::acos(std::clamp(dot(dir, v), -1.0, 1.0));
        if (ang > maxAngle) dir = normalize(lerp(v, dir, maxAngle / ang));
    }
    point(dir);
    // Ograniczenie przeciążenia i ciśnienia dynamicznego.
    const double full = sim_.vessel().availableThrust(sim_.pressure());
    double throttle = 1.0;
    if (full > 0.0) throttle = std::min(throttle, 3.2 * kG0 * sim_.vessel().mass() / full);
    if (sim_.dynamicPressure() > 22000.0) throttle *= std::clamp(1.0 - (sim_.dynamicPressure() - 22000.0) / 12000.0, 0.35, 1.0);
    // Tuż przed docelowym apocentrum ciąg maleje - dokładniejsze odcięcie.
    if (el.energy < 0.0 && el.apoapsis > target - 4000.0) throttle *= std::clamp((target - el.apoapsis) / 4000.0, 0.08, 1.0);
    throttleTo(throttle);
    status_ = ground < 350.0 ? "Start: lot pionowy" : "Zakręt grawitacyjny";
}

void Autopilot::updateCoast() {
    const OrbitState s = sim_.state();
    const CelestialBody& b = sim_.ref();
    const OrbitElements el = computeElements(s, b.mu);
    point(s.v);
    const double alt = sim_.altitude();
    if (alt < b.atmosphere.height) {
        // Opór obniża apocentrum - lekko podtrzymujemy.
        if (autoStage()) return;
        throttleTo(el.apoapsis < b.radius + parkingAltitude() - 300.0 && alignment(s.v) > 0.98 ? 0.15 : 0.0);
        return;
    }
    throttleTo(0.0);
    sim_.nodes.clear();
    sim_.nodes.push_back(planner_.circularize(s, sim_.refBody(), sim_.time(), true));
    setStep(Step::Node, "Wejście na orbitę");
}

// --- Manewr ---

bool Autopilot::updateNode(double dt) {
    if (sim_.nodes.empty()) return true;
    const DVec3 rem = sim_.nodeRemaining();
    const double left = length(rem);
    const double start = sim_.nodeBurnStart();
    if (!burning_) {
        point(rem);
        const double wait = start - sim_.time();
        if (wait > 60.0) {
            warpTo(start - 45.0);
            status_ = "Czekam na manewr";
            return false;
        }
        status_ = "Ustawianie do manewru";
        if (wait > 0.0) return false;
        burning_ = true;
        nodeDir_ = normalize(rem);
    }
    status_ = "Manewr: zapłon";
    if (autoStage()) return false;
    if (left < 0.12 || dot(rem, nodeDir_) <= 0.0) {
        throttleTo(0.0);
        sim_.removeNode();
        return true;
    }
    // Przy końcu kierunek reszty szybko się zmienia - trzymamy początkowy.
    point(left > 3.0 ? rem : nodeDir_);
    if (alignment(left > 3.0 ? rem : nodeDir_) < 0.985) {
        throttleTo(0.0);
        timer_ += dt;
        if (timer_ > 120.0) fail("nie mogę ustawić statku do manewru");
        return false;
    }
    const double full = sim_.vessel().availableThrust(sim_.pressure());
    if (full <= 0.0) {
        if (sim_.vessel().activeStage() >= kLanderStage) fail("brak paliwa");
        return false;
    }
    const double accel = full / sim_.vessel().mass();
    throttleTo(std::clamp(left / (accel * 0.7), 0.01, 1.0));
    return false;
}

// --- Cała misja i lądowanie ---

void Autopilot::update(double dt) {
    if (task_ == AutoTask::None) return;
    if (sim_.destroyed()) {
        fail("statek zniszczony");
        return;
    }
    const double now = sim_.time();
    const OrbitState s = sim_.state();
    const SolarSystem& sys = sim_.system();
    const int target = sim_.targetBody;
    const bool travelling = step_ == Step::WaitExit || step_ == Step::WaitEncounter || step_ == Step::CorrectionNode || step_ == Step::TuneNode ||
                            step_ == Step::WaitCapture || step_ == Step::CaptureNode;
    if (travelling && task_ == AutoTask::Mission && inForeignMoon()) {
        sim_.warpTo(0.0);
        sim_.setWarpIndex(0);
        sim_.nodes.clear();
        setStep(Step::MoonFlyby, "Przelot obok księżyca");
    }
    switch (step_) {
    case Step::Idle:
    case Step::Done: break;
    case Step::Ascent: updateAscent(); break;
    case Step::Coast: updateCoast(); break;
    case Step::Node:
        if (updateNode(dt)) {
            if (task_ == AutoTask::Launch) finish("Orbita osiągnięta");
            else if (task_ == AutoTask::ExecuteNode && !sim_.nodes.empty()) setStep(Step::Node, "Następny manewr");   // np. drugi zapłon Hohmanna
            else if (task_ == AutoTask::ExecuteNode) finish("Manewr wykonany");
            else if (keepStage && sim_.parkedHere()) setStep(Step::Rendezvous, "Spotkanie ze stopniem 2");
            else setStep(Step::PlanTransfer, "Planowanie przelotu");
        }
        break;
    case Step::MoonFlyby:
    case Step::FlybyNode: updateFlyby(dt); break;
    case Step::Rendezvous:
    case Step::Docking: updateDocking(dt); break;
    case Step::PlanTransfer: {
        std::string text;
        const auto plan = planner_.transfer(s, sim_.refBody(), now, target, text);
        if (!plan) {
            fail(text);
            break;
        }
        originBody_ = sim_.refBody();
        sim_.nodes.clear();
        sim_.nodes.push_back(plan->node);
        setStep(Step::TransferNode, "Czekam na okno startowe");
        break;
    }
    case Step::TransferNode:
        if (updateNode(dt)) setStep(Step::WaitExit, "Ucieczka z orbity");
        break;
    case Step::WaitExit: {
        release();
        throttleTo(0.0);
        timer_ += dt;
        if (sys.body(target).parent == sim_.refBody()) {
            setStep(Step::PlanCorrection, "Korekta kursu");
            break;
        }
        if (sim_.refBody() == target) {   // powrót z księżyca: od razu jesteśmy w strefie celu
            setStep(Step::WaitEncounter, "Lot do celu");
            break;
        }
        const double exit = timeToRadius(s, sim_.ref().mu, sim_.ref().soi, true);
        if (exit < 0.0) {
            fail("orbita nie opuszcza strefy wpływu");
            break;
        }
        status_ = "Lecę do granicy strefy wpływu";
        warpTo(now + exit + 60.0);
        break;
    }
    case Step::PlanCorrection: {
        // Druga poprawka (bliżej celu) jest dokładniejsza - pierwsza usuwa największy błąd.
        const auto node = planner_.correction(s, sim_.refBody(), now, target, now + 200.0, planner_.safePeriapsis(target));
        ++corrections_;
        if (!node) {
            if (corrections_ > 3) fail("nie mogę policzyć korekty kursu");
            else setStep(Step::WaitEncounter, "Lot do celu");
            break;
        }
        sim_.nodes.clear();
        if (length(node->dv) > 0.15) {
            sim_.nodes.push_back(*node);
            setStep(Step::CorrectionNode, "Korekta kursu");
        } else {
            setStep(Step::WaitEncounter, "Lot do celu");
        }
        break;
    }
    case Step::CorrectionNode:
        if (updateNode(dt)) setStep(Step::WaitEncounter, "Lot do celu");
        break;
    case Step::WaitEncounter: {
        release();
        // Gęsta prognoza co klatkę nie jest potrzebna - lecimy na szynach.
        if (sim_.refBody() != target && sim_.warpTarget() > 0.0) break;
        if (sim_.refBody() == target) {
            // Na wejście na orbitę potrzeba paliwa; gdy go brak, a powietrze jest gęste - prosto w atmosferę.
            double peri = planner_.safePeriapsis(target);
            const OrbitElements in = computeElements(s, sim_.ref().mu);
            const double vPeri = std::sqrt(2.0 * (in.energy + sim_.ref().mu / peri)), vCircle = std::sqrt(sim_.ref().mu / peri);
            directEntry_ = sim_.chuteLands(target) && sim_.vessel().totalDeltaV() < vPeri - vCircle + 250.0;
            if (directEntry_) peri = entryPeriapsis(target);
            sim_.warpTo(0.0);
            sim_.nodes.clear();
            // Tor do perycentrum nie może zahaczyć o księżyc celu - wtedy próbujemy trochę wyższego perycentrum.
            ManeuverNode tune;
            for (const double factor : {1.0, 1.08, 1.18, 1.35, 1.6, 2.0, 2.6}) {
                tune = planner_.tunePeriapsis(s, target, now + 150.0, now, peri * (directEntry_ ? 1.0 : factor));
                if (clearOfMoons(s, tune)) break;
            }
            sim_.nodes.push_back(tune);
            setStep(Step::TuneNode, "Korekta perycentrum");
            break;
        }
        const auto path = sim_.predict(false, 2);
        double tIn = -1.0;
        for (const auto& seg : path) {
            if (seg.body == sim_.refBody() && seg.end == SegmentEnd::SoiEnter && seg.nextBody == target) tIn = seg.tEnd;
        }
        if (tIn < 0.0) {
            timer_ += dt;   // tuż przed granicą strefy prognoza bywa chwilowo pusta
            if (timer_ < 3.0) break;
            if (corrections_ < 4) setStep(Step::PlanCorrection, "Korekta kursu");
            else fail("tor omija cel");
            break;
        }
        // W połowie drogi druga poprawka.
        if (corrections_ == 1 && sim_.warpTarget() <= 0.0) {
            const double half = now + (tIn - now) * 0.6;
            if (half > now + 600.0) {
                warpTo(half);
                corrections_ = 100;
                break;
            }
        }
        if (corrections_ == 100) {
            if (sim_.warpTarget() > 0.0) break;
            corrections_ = 2;
            setStep(Step::PlanCorrection, "Druga korekta kursu");
            break;
        }
        warpTo(tIn + 30.0);
        break;
    }
    case Step::TuneNode:
        if (updateNode(dt)) {
            if (directEntry_) setStep(Step::Entry, "Lot do atmosfery");
            else setStep(Step::WaitCapture, "Lot do perycentrum");
        }
        break;
    case Step::WaitCapture: {
        const OrbitElements el = computeElements(s, sim_.ref().mu);
        if (el.closed() && el.apoapsis < sim_.ref().soi * 0.5 && el.e < 0.12) {
            setStep(Step::Deorbit, "Przygotowanie do lądowania");
            break;
        }
        sim_.nodes.clear();
        sim_.nodes.push_back(planner_.circularize(s, sim_.refBody(), now, false));
        setStep(Step::CaptureNode, "Hamowanie na orbitę");
        break;
    }
    case Step::CaptureNode:
        if (updateNode(dt)) setStep(Step::Deorbit, "Orbita celu osiągnięta");
        break;
    case Step::Deorbit:
        timer_ += dt;
        if (timer_ > 1.0) startDescent();
        break;
    case Step::DeorbitNode:
        if (updateNode(dt)) setStep(sim_.chuteLands(sim_.refBody()) ? Step::Entry : Step::Braking, "Opadanie");
        break;
    case Step::Entry: updateEntry(dt); break;
    case Step::Chute: updateChute(); break;
    case Step::Braking: updateBraking(); break;
    case Step::Descent: updateDescent(dt); break;
    case Step::Touchdown:
        throttleTo(0.0);
        sim_.controls.sas = SasMode::Hold;
        point(sim_.up());
        timer_ += dt;
        if (sim_.landed()) {
            missionDone_ = true;
            finish("Lądowanie zakończone");
        } else if (timer_ > 60.0) {
            fail("statek nie może się ustabilizować");
        }
        break;
    }
}

// Czy po manewrze statek doleci do perycentrum, nie wpadając po drodze w strefę wpływu żadnego księżyca?
bool Autopilot::clearOfMoons(const OrbitState& s, const ManeuverNode& node) const {
    const int body = sim_.refBody();
    const auto path = TrajectoryPredictor(sim_.system()).predict(s, body, sim_.time(), {node}, 3);
    for (size_t i = 0; i < path.size() && i < 2; ++i) {
        if (path[i].end != SegmentEnd::SoiEnter) continue;
        const double peri = path[i].elements.timeToPeriapsis;
        if (i == 0 || peri < 0.0 || path[i].tEnd < path[i].tStart + peri) return false;
    }
    return true;
}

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
    // Zejście z orbity: zapłon wstecz obniża perycentrum pod powierzchnię. Wybieramy chwilę, w której tor kończy się nad
    // oświetlonym i możliwie równym terenem.
    const double mu = b.mu;
    double bestScore = -1e30;
    ManeuverNode best;
    const DVec3 sun = normalize(-sim_.system().absoluteState(sim_.refBody(), sim_.time()).r);
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    for (int i = 0; i < 48; ++i) {
        ManeuverNode n;
        n.time = sim_.time() + 150.0 + el.period * i / 48.0;
        const OrbitState at = propagate(s, mu, n.time - sim_.time());
        const double r = length(at.r);
        const double lowPeri = chute ? entryPeriapsis(sim_.refBody()) : b.radius * 0.90;
        n.dv.x = std::sqrt(mu * (2.0 / r - 2.0 / (r + lowPeri))) - length(at.v);
        OrbitState after = at;
        after.v += nodeDeltaV(n, at);
        DVec3 d;
        if (chute) {
            if (!predictEntry(after, d)) continue;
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
        const double score = std::min(0.5, dot(d, sun)) * 3000.0 - rough - std::max(0.0, h) * 0.2 - (water ? 5000.0 : 0.0);
        if (score > bestScore) {
            bestScore = score;
            best = n;
        }
    }
    sim_.nodes.clear();
    sim_.nodes.push_back(best);
    setStep(Step::DeorbitNode, "Zejście z orbity");
}

// --- Lądowanie na planecie z gęstą atmosferą ---

double Autopilot::entryPeriapsis(int body) const {
    const CelestialBody& b = sim_.system().body(body);
    return b.radius + b.atmosphere.height * 0.4;   // Modra: ok. 13 km - jeden przelot przez powietrze wystarcza
}

bool Autopilot::predictEntry(const OrbitState& start, DVec3& dir) const {
    const CelestialBody& b = sim_.ref();
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    const double top = timeToRadius(start, b.mu, b.radius + b.atmosphere.height, false);
    if (top < 0.0) return false;
    OrbitState s = propagate(start, b.mu, top);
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
    const double margin = 260.0;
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
        spot_ = flatSpot(260.0);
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

bool Autopilot::inForeignMoon() const {
    const int ref = sim_.refBody();
    const int parent = sim_.ref().parent;
    return parent > kStar && ref != sim_.targetBody && ref != originBody_;
}

void Autopilot::updateFlyby(double dt) {
    const OrbitState s = sim_.state();
    if (!inForeignMoon()) {   // wyszliśmy - wracamy do planu
        sim_.nodes.clear();
        if (sim_.refBody() == sim_.targetBody) setStep(Step::WaitEncounter, "Lot do celu");
        else if (sim_.refBody() == originBody_) setStep(Step::WaitExit, "Ucieczka z orbity");
        else setStep(Step::PlanCorrection, "Korekta kursu");
        return;
    }
    if (step_ == Step::FlybyNode) {
        if (updateNode(dt)) setStep(Step::MoonFlyby, "Przelot obok księżyca");
        return;
    }
    const OrbitElements el = computeElements(s, sim_.ref().mu);
    const double safe = sim_.ref().radius + sim_.ref().maxTerrain + 2000.0;
    if (el.periapsis < safe && el.timeToPeriapsis > 0.0) {
        sim_.nodes.assign(1, planner_.tunePeriapsis(s, sim_.refBody(), sim_.time() + 25.0, sim_.time(), safe + 1500.0));
        setStep(Step::FlybyNode, "Omijam księżyc");
        return;
    }
    release();
    throttleTo(0.0);
    const double exit = timeToRadius(s, sim_.ref().mu, sim_.ref().soi, true);
    if (exit < 0.0) fail("statek krąży wokół księżyca");
    else warpTo(sim_.time() + exit + 20.0);
}

// --- Spotkanie i cumowanie ---

void Autopilot::translateTo(const DVec3& wantVelocity, const DVec3& velocity) {
    const DVec3 dv = wantVelocity - velocity;
    const double aMax = FlightSim::kRcsForce / sim_.vessel().mass();
    const Quaternion inv = engine3d::conjugate(sim_.physics().body(sim_.shipBody()).orientation);
    Vec3 cmd = engine3d::rotateVector(inv, toFloat(dv * (1.0 / (aMax * 0.5))));   // pełny ciąg, gdy brakuje więcej niż pół sekundy
    const float len = length(cmd);
    if (len > 1.0f) cmd = cmd * (1.0f / len);
    sim_.controls.translation = len < 0.04f ? Vec3{} : cmd;
}

// Z daleka: dwa zapłony (spotkanie i wyrównanie prędkości). Blisko: silniczkami, dołem do złącza - najpierw na oś złącza, potem wzdłuż niej.
void Autopilot::updateDocking(double dt) {
    if (!sim_.parkedHere()) {   // zniknął = zacumowaliśmy
        sim_.controls.translation = {};
        if (sim_.vessel().activeStage() != kOrbiterStage) {
            fail("stopień 2 jest niedostępny");
        } else if (task_ == AutoTask::Mission) {
            release();
            setStep(Step::PlanTransfer, "Planowanie przelotu");
        } else {
            finish("Zacumowano");
        }
        return;
    }
    const DockInfo d = sim_.dockInfo();
    if (!d.valid) {
        fail("do cumowania potrzebny jest sam lądownik");
        return;
    }
    if (step_ == Step::Rendezvous) {
        sim_.controls.translation = {};
        if (!sim_.nodes.empty()) {
            if (updateNode(dt)) {
                if (!sim_.nodes.empty()) {
                    // Po pierwszym zapłonie (nigdy idealnym) przeliczamy chwilę i wielkość wyrównania.
                    const OrbitState s = sim_.state(), q = sim_.parkedState();
                    const auto near = TrajectoryPredictor(sim_.system()).closestToOrbit(sim_.predict(false, 1), sim_.refBody(), q, sim_.time());
                    if (near.valid && near.time > sim_.time() + 20.0) sim_.nodes.assign(1, planner_.matchVelocity(s, q, sim_.refBody(), sim_.time(), near.time));
                }
                burning_ = false;
                timer_ = 0.0;
            }
            return;
        }
        if (d.distance < 4000.0 && length(d.velocity) < 15.0) {
            setStep(Step::Docking, "Podejście do cumowania");
            return;
        }
        if (++rendezvousTries_ > 7) {
            fail("nie mogę dolecieć do stopnia 2");
            return;
        }
        std::string text;
        const auto plan = planner_.rendezvous(sim_.state(), sim_.parkedState(), sim_.refBody(), sim_.time(), text);
        if (!plan) {
            fail(text);
            return;
        }
        sim_.nodes = {plan->first};
        if (plan->second.time > 0.0) sim_.nodes.push_back(plan->second);
        status_ = "Lot na spotkanie";
        return;
    }
    // --- Podejście ---
    throttleTo(0.0);
    sim_.warpTo(0.0);
    if (sim_.onRails()) sim_.setWarpIndex(0);
    if (sim_.vessel().legsDeployed) sim_.toggleLegs();
    if (d.distance > 8000.0) {
        setStep(Step::Rendezvous, "Ponowne spotkanie");
        return;
    }
    point(d.axis);
    const double aMax = FlightSim::kRcsForce / sim_.vessel().mass();
    const double side = length(d.lateral);
    const DVec3 sideDir = side > 0.05 ? d.lateral / side : normalize(cross(d.axis, std::abs(d.axis.x) < 0.8 ? DVec3{1, 0, 0} : DVec3{0, 1, 0}));
    DVec3 goal;   // dokąd ma dojść złącze statku (względem złącza stopnia)
    double limit = 20.0;
    if (d.gap < 12.0 && side > 1.2) {
        goal = d.axis * 25.0 + sideDir * (d.gap < 4.0 ? std::max(side, 25.0) : 0.0);   // z boku albo od dołu: łukiem nad złącze
        if (d.gap < 4.0 && side < 14.0) goal = d.axis * d.gap + sideDir * 25.0;         // za blisko kadłuba - najpierw w bok
        status_ = "Obchodzę stopień";
        limit = 3.0;
    } else if (side > 0.35 || d.angle > 4.0) {
        goal = d.axis * std::min(std::max(d.gap * 0.9, 8.0), 25.0);                     // na oś, w bezpiecznej odległości
        status_ = "Ustawianie na osi złącza";
        limit = d.distance > 100.0 ? 20.0 : 1.5;
    } else {
        goal = d.axis * 0.05;
        status_ = "Cumowanie";
        limit = d.gap > 8.0 ? 0.8 : 0.22;
    }
    const DVec3 to = goal - d.offset;
    const double dist = length(to);
    // Prędkość, z której silniczki zdążą wyhamować (połowa możliwości), a blisko - proporcjonalna do odległości.
    double speed = std::min({limit, std::sqrt(2.0 * 0.4 * aMax * dist), dist * 0.2 + 0.03});
    translateTo(dist > 0.01 ? to * (speed / dist) : DVec3{}, d.velocity);
    if (allowWarp) sim_.setWarpIndex(d.distance > 150.0 && sim_.warpIndex() <= 2 ? 2 : 0);
    timer_ += dt;
    if (timer_ > 3600.0) fail("cumowanie trwa za długo");
}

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
    DVec3 wantH = dist > 0.5 ? offset / dist * std::min(14.0, dist * 0.22) : DVec3{};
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
