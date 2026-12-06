// Misje i cele: lista celów każdej misji z menu, warunki ich spełnienia, odmiana nazw ciał.
#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "sim/lagrange.h"
#include "feature/audio/audio_system.h"

namespace space {

using namespace engine3d;

namespace {
const Color kInfo{0.75f, 0.88f, 1.0f, 1.0f}, kGood{0.5f, 1.0f, 0.6f, 1.0f};
} // namespace

namespace {
// Odmiana nazw do celów misji: kurs na (kogo? co?), orbita (kogo? czego?), lądowanie na (kim? czym?).
struct BodyNames {
    const char *to, *of, *on;
};
// Polskie formy nazw ciał do komunikatów: biernik ("Kurs na Rdzę"), dopełniacz ("Orbita Rdzy"), miejscownik
// ("Lądowanie na Rdzy"). Kolejność jak indeksy ciał w układzie.
const BodyNames& bodyNames(int body) {
    static const BodyNames names[] = {{"Zorzę", "Zorzy", "Zorzy"}, {"Modrą", "Modrej", "Modrej"}, {"Perłę", "Perły", "Perle"},
                                      {"Rdzę", "Rdzy", "Rdzy"},    {"Żar", "Żaru", "Żarze"},      {"Popiół", "Popiołu", "Popiele"},
                                      {"Iskrę", "Iskry", "Iskrze"}, {"Grom", "Gromu", "Gromie"},    {"Szron", "Szronu", "Szronie"}};
    return names[body];
}
} // namespace

// Nowa partia: statek na wyrzutni, cel misji i lista celów (Objective) zależna od rodzaju misji - główne odhacza się
// po kolei, dodatkowe (optional) w dowolnej chwili.
void SpaceApp::newGame(MissionKind mission) {
    autopilot_.stop();
    sim_.resetToPad();
    mission_ = mission;
    missionTarget_ = mission == MissionKind::FullInner || mission == MissionKind::LandInner || mission == MissionKind::LandInnerMoon ? kInner : kTarget;
    if (mission == MissionKind::AssistSpark) missionTarget_ = kSpark;
    if (mission == MissionKind::AssistIce) missionTarget_ = kIce;
    if (mission == MissionKind::Lagrange) missionTarget_ = kMoon;
    l1Hold_ = 0.0;
    l1HoldFrom_ = 0.0;
    const bool assistMission = mission == MissionKind::AssistSpark || mission == MissionKind::AssistIce;
    flybyDone_ = 0;
    prevRef_ = kHome;
    missionMoon_ = missionTarget_ == kInner ? kInnerMoon : kMoon;
    sim_.targetBody = missionTarget_;
    const BodyNames &name = bodyNames(missionTarget_), &moonName = bodyNames(missionMoon_);
    const Objective liftoff{Goal::Liftoff, "Start z wyrzutni"}, homeOrbit{Goal::HomeOrbit, "Orbita Modrej"}, course{Goal::CourseTarget, std::string("Kurs na ") + name.to},
        orbit{Goal::TargetOrbit, std::string("Orbita ") + name.of}, landing{Goal::TargetLanding, std::string("Lądowanie na ") + name.on},
        back{Goal::TargetLiftoff, std::string("Start z ") + name.of}, courseHome{Goal::CourseHome, "Kurs na Modrą"}, home{Goal::HomeLanding, "Lądowanie na Modrej"},
        moon{Goal::MoonLanding, std::string("Lądowanie na ") + moonName.on};
    const Objective undock{Goal::Undock, "Stopień 2 zostaje na orbicie"}, dock{Goal::Dock, "Cumowanie do stopnia 2"};
    // Cel dodatkowy: wylądować przy bazie (jasny plac na równiku, na Modrej - wyrzutnia) - patrz landing_score.h.
    const auto atBase = [&](int body) {
        return Objective{Goal::BaseLanding, "Dodatkowo: przy bazie (do 250 m)", body, true};
    };
    Objective extraMoon = moon;
    extraMoon.text = "Dodatkowo: " + sim_.system().body(missionMoon_).name;
    extraMoon.optional = true;
    switch (mission) {
    case MissionKind::Tutorial: objectives_ = {liftoff, homeOrbit}; break;
    case MissionKind::Full:
    case MissionKind::FullInner: objectives_ = {liftoff, homeOrbit, course, orbit, landing, atBase(missionTarget_), back, courseHome, home, extraMoon}; break;
    case MissionKind::FromOrbit:
        objectives_ = {course, orbit, landing, back, courseHome, home, extraMoon};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        break;
    case MissionKind::ReturnFromTarget: {
        objectives_ = {back, courseHome, home};
        const DVec3 d = normalize(normalize(-sim_.system().absoluteState(kTarget, 0.0).r) + DVec3{0.35, 0.25, 0.4});
        sim_.placeAbove(kTarget, d, 4.0, {}, kLanderStage);
        sim_.toggleLegs();
        sim_.vessel().setFuel(kLanderStage, 1600.0);   // mniej więcej tyle zostaje po lądowaniu
        sim_.targetBody = kHome;
        break;
    }
    case MissionKind::LandTarget:
    case MissionKind::LandInner:
        objectives_ = {landing, atBase(missionTarget_)};
        sim_.placeInOrbit(missionTarget_, missionTarget_ == kInner ? 25000.0 : 38000.0, kLanderStage);
        break;
    case MissionKind::LandMoon:
    case MissionKind::LandInnerMoon:
        objectives_ = {moon, atBase(missionMoon_)};
        sim_.placeInOrbit(missionMoon_, missionMoon_ == kInnerMoon ? 9500.0 : 15000.0, kLanderStage);
        sim_.targetBody = missionMoon_;
        break;
    case MissionKind::LandHome:
        objectives_ = {home, atBase(kHome)};
        sim_.placeInOrbit(kHome, 48000.0, kLanderStage);
        sim_.targetBody = kHome;
        break;
    // Ćwiczenie lądowania precyzyjnego: 2,5 km nad terenem, 1,5 km od bazy Rdzy, opadanie z lekkim dryfem w bok.
    case MissionKind::LandBase: {
        const DVec3 base = sim_.terrain(kTarget).baseDir(), side = normalize(cross(base, DVec3{0.0, 1.0, 0.0}));
        const DVec3 d = normalize(base + side * (1500.0 / sim_.system().body(kTarget).radius));
        sim_.placeAbove(kTarget, d, 2500.0, d * -60.0 - side * 15.0, kLanderStage);
        objectives_ = {{Goal::BaseLanding, "Lądowanie przy bazie (do 250 m)", kTarget}};
        break;
    }
    case MissionKind::PolarOrbit:
        goalInclination_ = 90.0;
        targetInclination_ = 90.0;
        objectives_ = {liftoff, {Goal::Inclination, "Orbita biegunowa (nachylenie 90°)"}};
        break;
    case MissionKind::PlaneChange:
        goalInclination_ = 30.0;
        targetInclination_ = 30.0;
        objectives_ = {{Goal::Inclination, "Orbita o nachyleniu 30°"}};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        sim_.targetBody = kHome;
        break;
    // Lot w jedną stronę z asystą: Żar skręca tor do Iskry (blisko Zorzy), Grom wyrzuca statek do dalekiego Szronu.
    case MissionKind::AssistSpark:
    case MissionKind::AssistIce: {
        const int fly = missionTarget_ == kSpark ? kInner : kGiant;
        objectives_ = {{Goal::Flyby, "Asysta: przelot obok " + sim_.system().body(fly).genitive, fly}, course, orbit, landing, atBase(missionTarget_)};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        break;
    }
    // L1 między Modrą a Perłą: przelot (O planuje oba zapłony, J - autopilot), potem utrzymanie się 10 minut w punkcie.
    case MissionKind::Lagrange:
        objectives_ = {{Goal::ReachL1, "Dolot do L1 (do 25 km, do 10 m/s)"}, {Goal::HoldL1, "10 minut w L1"}};
        sim_.placeInOrbit(kHome, 48000.0, 1);
        sim_.targetBody = kMoon;
        break;
    case MissionKind::Docking:
        objectives_ = {dock};
        sim_.placeForDocking(kTarget, 38000.0, 250.0);
        sim_.targetBody = kHome;
        break;
    }
    // Wybór z menu: drugi stopień czeka na orbicie - dochodzą dwa cele (można je pominąć, odrzucając stopień po staremu).
    if (keepStage_ && objectives_.size() > 3 && mission != MissionKind::ReturnFromTarget && !assistMission) {
        for (size_t i = 0; i < objectives_.size(); ++i) {
            if (objectives_[i].goal == Goal::TargetLanding) objectives_.insert(objectives_.begin() + static_cast<std::ptrdiff_t>(i++), undock);
            else if (objectives_[i].goal == Goal::TargetLiftoff) objectives_.insert(objectives_.begin() + static_cast<std::ptrdiff_t>(++i), dock);
        }
    }
    dockingMode_ = mission == MissionKind::Docking;
    if (dockingMode_) {
        sim_.controls.sas = SasMode::Dock;
        sim_.controls.relative = true;
    }
    autopilot_.keepStage = keepStage_;
    autopilot_.useAssist = assistMission;   // J w tej misji leci z asystą
    stageApproach_ = {};
    sim_.events().clear();
    missionComplete_ = false;
    landingShown_ = 0.0f;
    tutorial_ = mission == MissionKind::Tutorial;
    tutorialStep_ = TutorialStep::Ignite;
    messages_.clear();
    camYaw_ = 2.2f;
    camPitch_ = 0.12f;
    camDist_ = camDistTarget_ = 62.0f;
    camUp_ = toFloat(sim_.up());
    legsShown_ = chuteShown_ = thrustShown_ = 0.0f;
    pathTimer_ = 0.0f;
    map_ = false;
    mapAutoFocus_ = true;
    mapPan_ = mapFocusOffset_ = {};
}

// Statek w punkcie L1 Perły: blisko i prawie bez ruchu względem niego.
bool SpaceApp::inL1() const {
    if (sim_.landed() || sim_.destroyed()) return false;
    const OrbitState rel = relativeToL1(sim_.system(), sim_.state(), sim_.refBody(), kMoon, sim_.time());
    return length(rel.r) < kL1Radius && length(rel.v) < kL1Speed;
}

// Misja L1: czas spędzony w punkcie bez przerwy (wyjście z niego - od nowa).
void SpaceApp::updateL1Hold() {
    if (mission_ != MissionKind::Lagrange) return;
    if (!inL1()) {
        l1Hold_ = 0.0;
        l1HoldFrom_ = sim_.time();
        return;
    }
    l1Hold_ = sim_.time() - l1HoldFrom_;
}

// Przelot: statek był w strefie ciała i wyleciał z niej z powrotem do układu jego "rodzica" (bez lądowania).
void SpaceApp::trackFlybys() {
    const int ref = sim_.refBody();
    if (ref == prevRef_) return;
    if (prevRef_ >= 0 && sim_.system().body(prevRef_).parent == ref) flybyDone_ |= 1u << prevRef_;
    prevRef_ = ref;
}

// Czy cel jest spełniony w tej chwili? orbit - zamknięta orbita ponad atmosferą i górami.
bool SpaceApp::goalReached(const Objective& o, bool orbit) const {
    const Goal g = o.goal;
    const int ref = sim_.refBody();
    const auto onCourse = [&](int body) {
        return ref == body || (sim_.targetBody == body && approachTarget_ == body && sim_.nodes.empty() && approach_.valid && approach_.distance < sim_.system().body(body).soi);
    };
    switch (g) {
    case Goal::Liftoff: return sim_.launched();
    case Goal::HomeOrbit: return ref == kHome && orbit;
    case Goal::CourseTarget: return onCourse(missionTarget_);
    case Goal::TargetOrbit: return ref == missionTarget_ && orbit;
    case Goal::TargetLanding: return ref == missionTarget_ && sim_.landed();
    case Goal::TargetLiftoff: return ref == missionTarget_ && !sim_.landed() && sim_.heightAboveGround() > 300.0;
    case Goal::CourseHome: return onCourse(kHome) && ref != missionTarget_;
    case Goal::HomeLanding: return ref == kHome && sim_.landed() && sim_.launched();
    case Goal::Undock: return sim_.parked().exists && sim_.parked().body == missionTarget_;
    case Goal::Dock: return !sim_.parked().exists && sim_.vessel().activeStage() == kOrbiterStage;
    case Goal::Inclination:
        return ref == kHome && orbit && std::abs(computeElements(sim_.state(), sim_.ref().mu).inclination * 180.0 / kPi - goalInclination_) < 2.0;
    case Goal::MoonLanding: return ref == missionMoon_ && sim_.landed();
    case Goal::BaseLanding: return ref == o.body && sim_.landed() && sim_.launched() && sim_.baseDistance() < kSilverDistance;
    case Goal::Flyby: return (flybyDone_ >> o.body) & 1u;
    case Goal::ReachL1: return inL1();
    case Goal::HoldL1: return l1Hold_ >= kL1HoldTime;
    }
    return false;
}

// Co klatkę sprawdza, czy spełniony jest następny cel główny (orbita = zamknięta, ponad atmosferą i terenem,
// wewnątrz strefy wpływu) albo któryś dodatkowy; za wykonany cel - komunikat i dźwięk.
void SpaceApp::updateObjectives() {
    if (objectives_.empty() || sim_.destroyed()) return;
    const OrbitElements el = computeElements(sim_.state(), sim_.ref().mu);
    const CelestialBody& b = sim_.ref();
    const bool orbit = el.closed() && el.periapsis > b.radius + std::max(b.atmosphere.height, b.maxTerrain) && el.apoapsis < b.soi;
    // Cele główne odhaczamy po kolei ("lądowanie na Modrej" liczy się dopiero po wizycie na Rdzy). Etapy pośrednie można pominąć,
    // np. wylądować bez wchodzenia na orbitę. Cele dodatkowe nie czekają na nic.
    const auto skippable = [&objectives = objectives_](const Objective& o) {
        return o.optional || o.goal == Goal::Flyby || o.goal == Goal::Undock || (o.goal == Goal::Dock && objectives.size() > 1) || o.goal == Goal::HomeOrbit || o.goal == Goal::CourseTarget || o.goal == Goal::TargetOrbit || o.goal == Goal::CourseHome;
    };
    bool blocked = false;
    for (Objective& o : objectives_) {
        if (!o.done && (!blocked || o.optional) && goalReached(o, orbit)) {
            o.done = true;
            if (mode_ == Mode::Flight) {
                message("Cel osiągnięty: " + o.text, kGood);
                engine_.getAudio()->play("good", 0.7f);
            }
            // Po lądowaniu u celu czas wracać: cel podróży przełącza się sam.
            const bool returnTrip = std::any_of(objectives_.begin(), objectives_.end(), [](const Objective& x) { return x.goal == Goal::HomeLanding; });
            if (o.goal == Goal::TargetLanding && sim_.targetBody == missionTarget_ && returnTrip) {
                sim_.targetBody = kHome;
                pathTimer_ = 0.0f;
                if (mode_ == Mode::Flight) message("Pora wracać na Modrą (J - autopilot, L - sam start)", kInfo);
            }
        }
        if (!o.done && !skippable(o)) blocked = true;
    }
    if (!blocked && !missionComplete_) {
        missionComplete_ = true;
        message("MISJA WYKONANA!", kGood);
    }
}

} // namespace space
