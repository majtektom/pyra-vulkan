// Komputer pokładowy: start z zakrętem grawitacyjnym, wykonywanie węzłów, cała misja (przeloty, korekty, księżyce po drodze).
#include "sim/autopilot.h"

#include <algorithm>
#include <cmath>

namespace space {

void Autopilot::start(AutoTask task) {
    task_ = task;
    failed_ = false;
    missionDone_ = false;
    burning_ = false;
    simStart_ = sim_.time();
    corrections_ = 0;
    flybyMid_ = 0;
    assistBody_ = -1;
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
    if (travelling && task_ == AutoTask::Mission && inForeignBody()) {
        sim_.warpTo(0.0);
        sim_.setWarpIndex(0);
        sim_.nodes.clear();
        flybyFixed_ = false;
        flybyBody_ = sim_.refBody();
        setStep(Step::MoonFlyby, "Przelot obok " + sim_.ref().genitive);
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
        std::optional<TransferPlan> plan;
        const bool planetTrip = sys.body(target).parent == sim_.ref().parent && target != sim_.refBody();
        if (useAssist && planetTrip) {
            // Asysta: kilka sekund liczenia w osobnym wątku (planista tylko czyta układ planet i kopię stanu), gra w tym czasie płynie.
            if (!asyncPlanning) {
                plan = planner_.bestAssist(s, sim_.refBody(), now, target, planningText_);
            } else if (!planning_.valid()) {
                sim_.warpTo(0.0);
                sim_.setWarpIndex(0);
                const int body = sim_.refBody();
                status_ = "Liczę przelot z asystą...";
                planning_ = std::async(std::launch::async, [this, s, body, now, target] { return planner_.bestAssist(s, body, now, target, planningText_); });
                break;
            } else {
                if (planning_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) break;
                plan = planning_.get();
            }
            if (plan) text = planningText_;
            else plan = planner_.transfer(s, sim_.refBody(), now, target, text);   // asysta się nie opłaca - lecimy wprost
        } else {
            plan = planner_.transfer(s, sim_.refBody(), now, target, text);
        }
        if (!plan || plan->node.time < now + 20.0) {
            fail(plan ? "plan przelotu się spóźnił" : text);
            break;
        }
        originBody_ = sim_.refBody();
        sim_.nodes.clear();
        sim_.nodes.push_back(plan->node);
        assistBody_ = -1;
        if (plan->flyby >= 0) {
            for (const FlybyInfo& f : findFlybys(sys, sim_.predict(true, 8), target)) {
                if (f.body != plan->flyby) continue;
                assistBody_ = f.body;
                assistPeri_ = f.periapsis;
                assistArrival_ = plan->arrival;
                assistTurn_ = f.turn;
            }
        }
        setStep(Step::TransferNode, plan->flyby >= 0 ? text : std::string("Czekam na okno startowe"));
        break;
    }
    case Step::TransferNode:
        // Przelot obok księżyca jeszcze w strefie planety: korekta od razu (im wcześniej, tym taniej) - potem dopiero ucieczka.
        if (updateNode(dt)) setStep(assistBody_ >= 0 ? Step::PlanCorrection : Step::WaitExit, assistBody_ >= 0 ? "Korekta przed przelotem" : "Ucieczka z orbity");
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
        // Z przelotem po drodze (asysta) poprawiamy cały tor naraz - zwykła korekta celowałaby prosto w cel i zgubiła przelot.
        const auto node = assistBody_ >= 0 ? assistCorrection(s, now)
                          : flybyAhead()   ? planner_.correctionVia(s, sim_.refBody(), now, target, now + 200.0)
                                           : planner_.correction(s, sim_.refBody(), now, target, now + 200.0, planner_.safePeriapsis(target));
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
        // Najpierw przelot obok innego ciała (asysta): lecimy do jego strefy, resztę zrobi krok MoonFlyby. Po korekcie jeszcze
        // w strefie planety startu - najpierw do jej granicy.
        if (tIn < 0.0 && !path.empty() && sim_.warpTarget() <= 0.0 &&
            ((path.front().end == SegmentEnd::SoiEnter && path.front().nextBody != target) || path.front().end == SegmentEnd::SoiExit)) {
            const double tFly = path.front().tEnd;
            // Asysta jest bardzo czuła na błąd: druga korekta w ok. 60% drogi do przelotu (jak przed celem).
            if (path.front().end == SegmentEnd::SoiEnter && flybyMid_ == 0 && tFly - now > 1200.0) {
                warpTo(now + (tFly - now) * 0.6);
                flybyMid_ = 1;
                break;
            }
            if (flybyMid_ == 1) {
                flybyMid_ = 2;
                setStep(Step::PlanCorrection, "Korekta przed przelotem");
                break;
            }
            warpTo(tFly + 30.0);
            break;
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

bool Autopilot::inForeignBody() const {
    const int ref = sim_.refBody();
    return ref != kStar && ref != sim_.targetBody && ref != originBody_;
}

std::optional<ManeuverNode> Autopilot::assistCorrection(const OrbitState& s, double now) {
    const int ref = sim_.refBody(), target = sim_.targetBody;
    bool onPath = false;
    for (const FlybyInfo& f : findFlybys(sim_.system(), sim_.predict(false, 8), target)) onPath |= f.body == assistBody_ && f.turn == assistTurn_;
    if (onPath) return planner_.correctionVia(s, ref, now, target, now + 200.0, {}, assistArrival_);
    // Prawdziwy zapłon wyszedł trochę inaczej i tor mija strefę planety przelotu: najpierw celujemy w nią samą (na zaplanowane
    // perycentrum), potem dostrajamy cały tor od tego punktu.
    if (sim_.system().body(assistBody_).parent == ref) {
        if (const auto aim = planner_.correction(s, ref, now, assistBody_, now + 200.0, assistPeri_, assistTurn_)) {
            if (const auto all = planner_.correctionVia(s, ref, now, target, now + 200.0, aim->dv, assistArrival_)) return all;
            return aim;
        }
    }
    // Planeta przelotu krąży wokół gwiazdy, a my jeszcze w strefie planety startu: wycelujemy po wyjściu ze strefy.
    if (ref == originBody_ && sim_.system().body(assistBody_).parent == sim_.ref().parent) return std::nullopt;
    status_ = "Asysta stracona - lecę wprost";
    assistBody_ = -1;
    return planner_.correction(s, ref, now, target, now + 200.0, planner_.safePeriapsis(target));
}

bool Autopilot::flybyAhead() const {
    return !findFlybys(sim_.system(), sim_.predict(false, 8), sim_.targetBody).empty();
}

void Autopilot::updateFlyby(double dt) {
    const OrbitState s = sim_.state();
    if (!inForeignBody()) {   // wyszliśmy - wracamy do planu
        sim_.nodes.clear();
        corrections_ = 0;   // nowy odcinek lotu: znowu korekta zaraz i w połowie drogi
        flybyMid_ = 0;
        if (flybyBody_ == assistBody_) assistBody_ = -1;   // zaplanowany przelot za nami
        if (sim_.refBody() == sim_.targetBody) setStep(Step::WaitEncounter, "Lot do celu");
        else if (sim_.refBody() == originBody_) setStep(Step::WaitExit, "Ucieczka z orbity");
        else setStep(Step::PlanCorrection, "Korekta kursu");
        return;
    }
    if (step_ == Step::FlybyNode) {
        if (updateNode(dt)) setStep(Step::MoonFlyby, "Przelot obok " + sim_.ref().genitive);
        return;
    }
    // Zaplanowana asysta: zaraz po wejściu w strefę poprawiamy przelot (perycentrum i kierunek wylotu) - tu każdy metr się liczy.
    if (useAssist && !flybyFixed_) {
        flybyFixed_ = true;
        const auto fix = planner_.correctionVia(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 90.0, {},
                                                flybyBody_ == assistBody_ ? assistArrival_ : 0.0);
        if (fix && length(fix->dv) > 0.15) {
            sim_.nodes.assign(1, *fix);
            setStep(Step::FlybyNode, "Korekta przelotu obok " + sim_.ref().genitive);
            return;
        }
    }
    const OrbitElements el = computeElements(s, sim_.ref().mu);
    const double safe = sim_.ref().radius + std::max(sim_.ref().maxTerrain, sim_.ref().atmosphere.height) + 2000.0;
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

} // namespace space
