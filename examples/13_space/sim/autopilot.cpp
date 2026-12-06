// Komputer pokładowy: start z zakrętem grawitacyjnym, wykonywanie węzłów, cała misja (przeloty, korekty, księżyce po drodze).
#include "sim/autopilot.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "sim/lagrange.h"

namespace space {

// Rozpoczyna zadanie: zeruje liczniki poprzedniego (korekty, próby...) i ustawia pierwszy krok automatu stanów
// zależnie od zadania i sytuacji (np. start z ziemi zaczyna od lotu pionowego, w locie - od dolotu do apocentrum).
void Autopilot::start(AutoTask task) {
    task_ = task;
    failed_ = false;
    missionDone_ = false;
    burning_ = false;
    simStart_ = sim_.time();
    corrections_ = 0;
    captures_ = 0;
    retunes_ = 0;
    keeps_ = 0;
    avoids_ = 0;
    flybyMid_ = 0;
    targetMid_ = 0;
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
    case AutoTask::Lagrange: {
        lastHoldBurn_ = -1e9;
        const int moon = sim_.targetBody, planet = sim_.system().body(moon).parent;
        if (planet < 0 || sim_.system().body(planet).parent < 0) fail("L1: cel to księżyc (Tab - Perła)");
        else if (sim_.landed() || sim_.mode() == MotionMode::Surface) fail("najpierw wejdź na orbitę");
        else if (length(relativeToL1(sim_.system(), sim_.state(), sim_.refBody(), moon, sim_.time()).r) < 300000.0) setStep(Step::L1Hold, "Utrzymanie L1");
        else setStep(Step::L1Plan, "Planowanie przelotu do L1");
        break;
    }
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

// Wyłącza autopilota i oddaje stery graczowi (zwalnia trzymanie kierunku, gasi silnik).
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

// Przejście automatu stanów do kroku s z opisem na HUD; zeruje licznik czasu kroku i stan zapłonu.
void Autopilot::setStep(Step s, const std::string& status) {
    step_ = s;
    status_ = status;
    timer_ = 0.0;
    burning_ = false;
    lastCheck_ = -1e9;
    keepChecked_ = false;
}

// Przerwanie zadania z powodem - ostrzeżenie trafia do zdarzeń lotu (gra pokaże komunikat).
void Autopilot::fail(const std::string& why) {
    stop();
    failed_ = true;
    status_ = "Autopilot: " + why;
    sim_.events().push_back({FlightEventType::Warning, status_, {}, 0.0f});
}

// Zadanie wykonane - wyłącza autopilota i zgłasza sukces.
void Autopilot::finish(const std::string& text) {
    stop();
    status_ = text;
    sim_.events().push_back({FlightEventType::Good, text, {}, 0.0f});
}

// Każe statkowi obrócić się dziobem w kierunek dir (stabilizator FlightSim sam liczy obrót); release() to odwołuje.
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

// Krok "dolot do apocentrum" po starcie: dziób wzdłuż prędkości; w atmosferze lekki ciąg podtrzymuje apocentrum
// (opór je obniża). Po wyjściu z atmosfery planuje okrąg w apocentrum i przechodzi do wykonania manewru.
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
        std::optional<TransferPlan> plan;
        const bool planetTrip = sys.body(target).parent == sim_.ref().parent && target != sim_.refBody();
        const bool wantAssist = useAssist && planetTrip;
        const int body = sim_.refBody();
        // Cały plan (asysta albo wprost, potem dopracowanie w pełnym modelu - refine ok. 0,1 s, asysta kilka sekund) liczy się w
        // osobnym wątku: planista tylko czyta układ planet i kopię stanu, gra w tym czasie płynie. Testy bez okna - od razu.
        auto compute = [this, s, body, now, target, wantAssist]() {
            std::string assistText, why;
            std::optional<TransferPlan> p = wantAssist ? planner_.bestAssist(s, body, now, target, assistText) : std::nullopt;
            if (!p) p = planner_.transfer(s, body, now, target, why);   // bez asysty albo asysta się nie opłaca - wprost
            // Opis dla gracza: plan z asystą - jego porównanie, brak planu - powód.
            planningText_ = p && p->flyby >= 0 ? assistText : why;
            // Plan jest ze stożkowych - dopracowanie w dokładnym modelu grawitacji (Modra hamuje statek także za granicą strefy).
            if (p && !p->refined) {
                p->node = planner_.refine(s, body, now, p->node, p->flyby >= 0 ? p->flyby : target, nullptr, p->flyby >= 0);
                p->refined = true;
            }
            return p;
        };
        if (!asyncPlanning) {
            plan = compute();
        } else if (!planning_.valid()) {
            sim_.warpTo(0.0);
            sim_.setWarpIndex(0);
            status_ = wantAssist ? "Liczę przelot z asystą..." : "Liczę przelot...";
            planning_ = std::async(std::launch::async, compute);
            break;
        } else {
            if (planning_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) break;
            plan = planning_.get();
        }
        const std::string text = planningText_;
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
        // Czekanie na okno startowe bywa długie, a niska orbita małego księżyca blisko planety (Popiół przy Żarze) rozjeżdża się
        // od pływów w kilkanaście minut - gdy prognoza pokazuje upadek przed zapłonem, najpierw okrąg, potem plan od nowa.
        if (!burning_ && !keepChecked_) {
            keepChecked_ = true;
            if (!sim_.nodes.empty() && orbitDecaysBefore(sim_.nodeBurnStart())) {
                if (++keeps_ > 20) {
                    fail("orbita rozpada się szybciej, niż da się ją utrzymać");
                    break;
                }
                sim_.nodes.assign(1, planner_.circularizeAt(s, sim_.refBody(), now, now + 60.0));
                setStep(Step::KeepOrbit, "Utrzymanie orbity (pływy)");
                break;
            }
        }
        // Przelot obok księżyca jeszcze w strefie planety: korekta od razu (im wcześniej, tym taniej) - potem dopiero ucieczka.
        if (updateNode(dt)) setStep(assistBody_ >= 0 ? Step::PlanCorrection : Step::WaitExit, assistBody_ >= 0 ? "Korekta przed przelotem" : "Ucieczka z orbity");
        break;
    case Step::KeepOrbit:
        if (updateNode(dt)) setStep(Step::PlanTransfer, "Planowanie przelotu");
        break;
    case Step::L1Plan:
    case Step::L1Node:
    case Step::L1Hold:
    case Step::L1HoldNode: updateLagrange(dt); break;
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
        const double exit = timeToSoiExit();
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
        // Najpierw korekta liczona wprost w pełnym modelu grawitacji (cały tor, z przelotem po drodze); gdy nie zbiega -
        // plan ze stożkowych dopracowany przez refine.
        auto node = planner_.correctionExact(s, sim_.refBody(), now, target, now + 200.0, planner_.safePeriapsis(target));
        if (!node) {
            node = assistBody_ >= 0 ? assistCorrection(s, now)
                   : flybyAhead()   ? planner_.correctionVia(s, sim_.refBody(), now, target, now + 200.0)
                                    : planner_.correction(s, sim_.refBody(), now, target, now + 200.0, planner_.safePeriapsis(target));
            if (node) node = planner_.refine(s, sim_.refBody(), now, *node, correctionAim(target));
        }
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
            double tuneRadius = peri;
            for (const double factor : {1.0, 1.08, 1.18, 1.35, 1.6, 2.0, 2.6}) {
                tuneRadius = peri * (directEntry_ ? 1.0 : factor);
                tune = planner_.tunePeriapsis(s, target, now + 150.0, now, tuneRadius);
                if (clearOfMoons(s, tune)) break;
            }
            // Do perycentrum lecimy długo, a pływy gwiazdy (przy Żarze silne) przesuwają je o kilometry - dopracowanie w pełnym modelu.
            sim_.nodes.push_back(planner_.refinePeriapsis(s, target, now, tune, tuneRadius));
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
        const TrajectorySegment* first = path.empty() ? nullptr : &path.front();
        if (tIn < 0.0 && first && sim_.warpTarget() <= 0.0 &&
            ((first->end == SegmentEnd::SoiEnter && first->nextBody != target) || first->end == SegmentEnd::SoiExit)) {
            const double tFly = first->tEnd;
            // Asysta jest bardzo czuła na błąd: druga korekta w ok. 60% drogi do przelotu (jak przed celem).
            if (first->end == SegmentEnd::SoiEnter && flybyMid_ == 0 && tFly - now > 1200.0) {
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
        // W połowie drogi druga poprawka (także po kilku pierwszych - gdy pierwsza nie zbiegła od razu).
        if (targetMid_ == 0 && sim_.warpTarget() <= 0.0) {
            const double half = now + (tIn - now) * 0.6;
            targetMid_ = 2;
            if (half > now + 600.0) {
                warpTo(half);
                targetMid_ = 1;
                break;
            }
        }
        if (targetMid_ == 1) {
            if (sim_.warpTarget() > 0.0) break;
            targetMid_ = 2;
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
        // Orbita wystarczy do lądowania: zamknięta, bezpieczna, wyraźnie w strefie (mała strefa Iskry - stąd 0,8, nie 0,5).
        const CelestialBody& rb = sim_.ref();
        const double floor = rb.radius + std::max(rb.atmosphere.height, rb.maxTerrain) + 1000.0;   // jak FlightSim::canUndock
        if (el.closed() && el.apoapsis < rb.soi * 0.8 && el.e < 0.2 && el.periapsis > floor) {
            setStep(Step::Deorbit, "Przygotowanie do lądowania");
            break;
        }
        // Po hamowaniu orbita bywa niedokładna, ale jeśli statek nie ucieknie ze strefy, to wystarczy - zejście (hamowanie na
        // silniku albo atmosfera i spadochron) zaczyna się z każdej orbity, także z perycentrum pod powierzchnią. Wyjątek:
        // lądowanie na silniku - orbita ma być stała, nad atmosferą: stopień 2 może na niej czekać (canUndock), a zejście do bazy
        // liczy się bez oporu powietrza (perycentrum w rzadkiej atmosferze Rdzy przesuwało lądowisko o kilka km).
        // Tor już przecina powierzchnię - nie ma na co czekać (do apocentrum statek by nie doleciał): od razu lądowanie.
        const bool needStableOrbit = !sim_.chuteLands(sim_.refBody()) && el.periapsis > rb.radius;
        if (captures_ > 0 && el.closed() && el.apoapsis < rb.soi * 0.8 && !needStableOrbit) {
            setStep(Step::Deorbit, "Przygotowanie do lądowania");
            break;
        }
        sim_.nodes.clear();
        // Daleko od ciała orbita chwilowa kłamie (pływ gwiazdy, przyciąganie księżyca - przy Modrej perycentrum 47 km wyglądało jak
        // -40 km), więc o perycentrum pytamy prognozę w pełnym modelu. Gdy jest dobre - lecimy bliżej i decydujemy tam.
        double truePeri = el.periapsis;
        bool approach = false;   // perycentrum dobre, ale daleko - podlatujemy
        if (captures_ == 0 && length(s.r) > rb.soi * 0.3) {
            if (sim_.warpTarget() > 0.0) break;
            for (const TrajectorySegment& seg : sim_.predict(true, 2)) {
                double tl = 0.0, dl = 0.0;
                if (seg.body != sim_.refBody() || !lowestPoint(seg, tl, dl)) continue;
                truePeri = dl;
                approach = dl > floor + 2000.0 && tl > now + 900.0;
                if (approach) warpTo(tl - 600.0);
                break;
            }
        }
        if (approach) break;
        // Jeszcze daleko, a perycentrum pod ziemią (korekta perycentrum nie wyszła - pływy przy granicy strefy): poprawiamy je
        // jeszcze raz, zamiast robić drogi okrąg na granicy strefy.
        // (Także perycentrum tuż pod granicą atmosfery: inaczej niżej zostaje tylko okrąg tam, gdzie statek jest - na granicy strefy.)
        const double retuneBelow = std::max(planner_.safePeriapsis(sim_.refBody()) * 0.9, floor + 2000.0);
        if (captures_ == 0 && retunes_ < 3 && length(s.r) > rb.soi * 0.3 && truePeri < retuneBelow) {
            ++retunes_;
            const double radius = planner_.safePeriapsis(sim_.refBody());
            const ManeuverNode tune = planner_.tunePeriapsis(s, sim_.refBody(), now + 150.0, now, radius);
            sim_.nodes.push_back(planner_.refinePeriapsis(s, sim_.refBody(), now, tune, radius));
            setStep(Step::TuneNode, "Korekta perycentrum");
            break;
        }
        // Zwykle okrąg w perycentrum. Po niedokładnym (długim) hamowaniu orbita bywa jeszcze wydłużona, a jej perycentrum w
        // atmosferze / pod powierzchnią albo apocentrum poza małą strefą wpływu (Iskra przy gwieździe) - wtedy okrąg w apocentrum
        // albo od razu.
        if (el.periapsis > floor) sim_.nodes.push_back(planner_.circularize(s, sim_.refBody(), now, false));
        else if (el.closed() && el.apoapsis < rb.soi * 0.8 && el.apoapsis > floor) sim_.nodes.push_back(planner_.circularize(s, sim_.refBody(), now, true));
        else sim_.nodes.push_back(planner_.circularizeAt(s, sim_.refBody(), now, now + 60.0));
        ++captures_;
        if (captures_ > 4) {
            fail("nie mogę wejść na orbitę celu");
            break;
        }
        setStep(Step::CaptureNode, "Hamowanie na orbitę");
        break;
    }
    case Step::CaptureNode:
        // Po zapłonie sprawdzamy orbitę jeszcze raz (WaitCapture) - przy potrzebie drugi, krótki zapłon.
        if (updateNode(dt)) setStep(Step::WaitCapture, "Orbita celu osiągnięta");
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
    if (onPath) {
        if (auto via = planner_.correctionVia(s, ref, now, target, now + 200.0, {}, assistArrival_)) return via;
        // Korekta przez cały tor nie wyszła (przelot obok Gromu jest bardzo czuły) - przynajmniej trafiamy w zaplanowany przelot
        // (perycentrum i strona); cel poprawi korekta po przelocie.
        if (sim_.system().body(assistBody_).parent == ref) return planner_.correction(s, ref, now, assistBody_, now + 200.0, assistPeri_, assistTurn_);
        return std::nullopt;
    }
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

// W co celuje dopracowanie korekty (Planner::refine): zaplanowana asysta przed nami - w ciało przelotu, inaczej w cel.
int Autopilot::correctionAim(int target) const {
    if (assistBody_ >= 0 && assistBody_ != sim_.refBody() && sim_.system().body(assistBody_).parent == sim_.refBody()) return assistBody_;
    return target;
}

// Punkt Lagrange'a L1: przelot (dwa zapłony z Planner::toLagrange), potem utrzymanie - co 10 minut sprawdzamy odchylenie od
// punktu i małym zapłonem (Planner::holdL1) kierujemy statek z powrotem. L1 jest niestabilny, bez tego statek odpływa.
void Autopilot::updateLagrange(double dt) {
    const int moon = sim_.targetBody;
    const double now = sim_.time();
    switch (step_) {
    case Step::L1Plan: {
        std::string text;
        const auto plan = planner_.toLagrange(sim_.state(), sim_.refBody(), now, moon, text);
        if (!plan) {
            fail(text);
            return;
        }
        sim_.nodes = {plan->first, plan->second};
        setStep(Step::L1Node, text);
        return;
    }
    case Step::L1Node:
        if (updateNode(dt)) {
            if (!sim_.nodes.empty()) setStep(Step::L1Node, "Wyrównanie prędkości z L1");
            else setStep(Step::L1Hold, "Utrzymanie L1");
        }
        return;
    case Step::L1HoldNode:
        if (updateNode(dt)) setStep(Step::L1Hold, "Utrzymanie L1");
        return;
    default: break;
    }
    // Utrzymanie: korekta co 10 minut, jeśli statek odpłynął od punktu albo za szybko się od niego oddala.
    release();
    throttleTo(0.0);
    constexpr double kHoldInterval = 600.0;
    const OrbitState rel = relativeToL1(sim_.system(), sim_.state(), sim_.refBody(), moon, now);
    char line[96];
    std::snprintf(line, sizeof(line), "Utrzymanie L1: %.1f km, %.1f m/s", length(rel.r) / 1000.0, length(rel.v));
    status_ = line;
    if (now - lastHoldBurn_ < kHoldInterval) {
        if (allowWarp && sim_.warpTarget() <= 0.0) warpTo(lastHoldBurn_ + kHoldInterval);
        return;
    }
    lastHoldBurn_ = now;
    if (length(rel.r) < 500.0 && length(rel.v) < 0.5) return;   // trzyma się sam
    sim_.nodes = {planner_.holdL1(sim_.state(), sim_.refBody(), now, moon, now + 40.0)};
    setStep(Step::L1HoldNode, "Korekta: powrót do L1");
}

// Czy bez zapłonu orbita zejdzie przed chwilą `time` za nisko (pod góry albo w powierzchnię)? Z prognozy ze wszystkimi ciałami.
bool Autopilot::orbitDecaysBefore(double time) const {
    const CelestialBody& b = sim_.ref();
    const double floor = b.radius + b.maxTerrain + 500.0;
    for (const TrajectorySegment& seg : sim_.predict(false, 2)) {
        if (seg.tStart > time) break;
        if (seg.end == SegmentEnd::Impact && seg.tEnd < time) return true;
        if (seg.body != sim_.refBody()) continue;
        // Wysokość wzdłuż odcinka co 20 s (do zapłonu) - odcinki toru zaburzonego bywają krótsze niż obieg.
        const double end = std::min(seg.tEnd, time);
        for (double t = seg.tStart; t <= end; t += 20.0) {
            if (length(seg.at(t).r) < floor) return true;
        }
    }
    return false;
}

// Za ile sekund statek wyjdzie ze strefy obecnego ciała (< 0 - nie wyjdzie). Z prognozy toru ze wszystkimi ciałami: np. w drodze
// do gwiazdy jej pływy same wyciągają statek ze strefy Modrej, choć według stożkowej orbita byłaby jeszcze zamknięta.
double Autopilot::timeToSoiExit() const {
    // Przeloty przez strefy księżyców po drodze pomijamy (wracamy z nich do tego samego ciała).
    for (const TrajectorySegment& seg : sim_.predict(false, 5)) {
        if (seg.body == sim_.refBody() && seg.end == SegmentEnd::SoiExit) return seg.tEnd - sim_.time();
        if (seg.body != sim_.refBody() && sim_.system().body(seg.body).parent != sim_.refBody()) break;
    }
    return -1.0;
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
        targetMid_ = 0;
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
        auto fix = planner_.correctionExact(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 90.0, planner_.safePeriapsis(sim_.targetBody));
        if (!fix) {
            fix = planner_.correctionVia(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 90.0, {}, flybyBody_ == assistBody_ ? assistArrival_ : 0.0);
            if (fix) fix = planner_.refine(s, sim_.refBody(), sim_.time(), *fix, correctionAim(sim_.targetBody));
        }
        // Tylko mała poprawka: duży zapłon tuż przy planecie (prawdziwy, nie chwilowy) potrafił związać statek z Gromem - resztę
        // poprawi korekta po przelocie.
        constexpr double kMaxFlybyFix = 40.0;
        if (fix && length(fix->dv) > 0.15 && length(fix->dv) < kMaxFlybyFix) {
            sim_.nodes.assign(1, *fix);
            setStep(Step::FlybyNode, "Korekta przelotu obok " + sim_.ref().genitive);
            return;
        }
    }
    const OrbitElements el = computeElements(s, sim_.ref().mu);
    const double safe = sim_.ref().radius + std::max(sim_.ref().maxTerrain, sim_.ref().atmosphere.height) + 2000.0;
    // Perycentrum z prognozy toru (prawdziwe), nie z orbity chwilowej: na granicy wielkiej strefy Gromu pływy gwiazdy są silne i
    // orbita chwilowa pokazywała -350 km, choć po zapłonie omijającym tor był już bezpieczny - autopilot w kółko planował nowe.
    double peri = el.periapsis;
    bool ahead = el.timeToPeriapsis > 0.0;
    const ClosestApproach low = TrajectoryPredictor(sim_.system(), true).closestApproach(sim_.predict(false, 3), sim_.refBody());
    if (low.valid) {
        peri = low.distance;
        ahead = low.time > sim_.time();
    }
    if (peri < safe && ahead && avoids_ < 4) {
        ++avoids_;
        const ManeuverNode avoid = planner_.tunePeriapsis(s, sim_.refBody(), sim_.time() + 25.0, sim_.time(), safe + 1500.0);
        sim_.nodes.assign(1, planner_.refinePeriapsis(s, sim_.refBody(), sim_.time(), avoid, safe + 1500.0));
        setStep(Step::FlybyNode, "Omijam księżyc");
        return;
    }
    release();
    throttleTo(0.0);
    const double exit = timeToSoiExit();
    if (exit >= 0.0) {
        warpTo(sim_.time() + exit + 20.0);
        return;
    }
    // Statek nie wyjdzie sam ze strefy (pływy gwiazdy potrafią zrobić z przelotu obok Gromu chwilowe przechwycenie) - zapłon,
    // który wyprowadza go do celu; dopiero gdy i tego nie ma - porażka.
    auto out = planner_.correctionExact(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 90.0, planner_.safePeriapsis(sim_.targetBody));
    if (!out) out = planner_.correctionVia(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 90.0);
    // Bez gotowej korekty: zapłon prograde w perycentrum (tam statek jest najszybszy, więc mały zapłon dużo daje - efekt
    // Obertha) wyciąga apocentrum daleko za strefę; kurs do celu poprawi korekta po wylocie.
    if (!out && computeElements(s, sim_.ref().mu).closed() && sim_.vessel().totalDeltaV() > 100.0) {
        std::string why;
        out = planner_.setOppositeApsis(s, sim_.refBody(), sim_.time(), false, sim_.ref().soi * 3.0, why);
    }
    if (out) {
        sim_.nodes.assign(1, *out);
        setStep(Step::FlybyNode, "Wylot ze strefy " + sim_.ref().genitive);
        return;
    }
    fail("statek krąży wokół księżyca");
}

// --- Spotkanie i cumowanie ---

} // namespace space
