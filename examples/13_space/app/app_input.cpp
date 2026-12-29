// Wejście: stery, ciąg, stopnie, stabilizacja, czas, autopilot, szybki zapis.
#include <SDL3/SDL.h>

#include <chrono>
#include <future>

#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "sim/lagrange.h"

namespace space {

using namespace engine3d;

namespace {
constexpr const char *kPitchUp = "ship.pitch_up", *kPitchDown = "ship.pitch_down", *kYawLeft = "ship.yaw_left", *kYawRight = "ship.yaw_right",
                     *kRollLeft = "ship.roll_left", *kRollRight = "ship.roll_right", *kThrottleUp = "ship.throttle_up", *kThrottleDown = "ship.throttle_down";
const Color kInfo{0.75f, 0.88f, 1.0f, 1.0f}, kWarn{1.0f, 0.78f, 0.30f, 1.0f}, kGood{0.5f, 1.0f, 0.6f, 1.0f};
} // namespace

// Przypisanie klawiszy do nazwanych akcji (kod gry pyta o akcję, nie o klawisz - łatwo zmienić układ).
void SpaceApp::setupInput() {
    auto& m = engine_.inputActions();
    m.bindKey(kPitchUp, SDL_SCANCODE_S);
    m.bindKey(kPitchDown, SDL_SCANCODE_W);
    m.bindKey(kYawLeft, SDL_SCANCODE_A);
    m.bindKey(kYawRight, SDL_SCANCODE_D);
    m.bindKey(kRollLeft, SDL_SCANCODE_Q);
    m.bindKey(kRollRight, SDL_SCANCODE_E);
    m.bindKey(kThrottleUp, SDL_SCANCODE_LSHIFT);
    m.bindKey(kThrottleDown, SDL_SCANCODE_LCTRL);
    m.bindKey(kCamLeft, SDL_SCANCODE_LEFT);
    m.bindKey(kCamRight, SDL_SCANCODE_RIGHT);
    m.bindKey(kCamUp, SDL_SCANCODE_UP);
    m.bindKey(kCamDown, SDL_SCANCODE_DOWN);
    m.bindKey(kCamIn, SDL_SCANCODE_PAGEUP);
    m.bindKey(kCamOut, SDL_SCANCODE_PAGEDOWN);

    // Pad: lewa gałka jak drążek samolotu (w przód - dziób w dół), spusty - przepustnica, prawa gałka - kamera.
    m.bindPadAxis(kPitchUp, PadAxis::LeftY, -1.0f);
    m.bindPadAxis(kPitchDown, PadAxis::LeftY, 1.0f);
    m.bindPadAxis(kYawLeft, PadAxis::LeftX, -1.0f);
    m.bindPadAxis(kYawRight, PadAxis::LeftX, 1.0f);
    m.bindPadAxis(kThrottleUp, PadAxis::RT);
    m.bindPadAxis(kThrottleDown, PadAxis::LT);
    m.bindPadAxis(kCamLeft, PadAxis::RightX, -1.0f);
    m.bindPadAxis(kCamRight, PadAxis::RightX, 1.0f);
    m.bindPadAxis(kCamUp, PadAxis::RightY, 1.0f);
    m.bindPadAxis(kCamDown, PadAxis::RightY, -1.0f);
    updatePadLayout();
}

// Układ pada zależy od ekranu: okna menu (kursor), lot (gałka steruje statkiem) albo mapa (kursor i loty). Kursor GUI jest w tej
// grze widoczny zawsze, więc wszystkie trzy podmieniają układ "z kursorem". Lista dla gracza: kPadControls w app_hud.cpp.
void SpaceApp::updatePadLayout() {
    const PadScreen screen = mode_ != Mode::Flight ? PadScreen::Windows : (map_ ? PadScreen::Map : PadScreen::Flight);
    if (screen == padScreen_) return;
    padScreen_ = screen;
    if (screen == PadScreen::Windows) {
        engine_.gamepad().setCursorLayout(GamepadLayout::menu().key(PadButton::B, SDL_SCANCODE_ESCAPE));
        return;
    }
    // Skróty z trzymanym View: polecenia rzadsze niż stery, wspólne dla lotu i mapy.
    constexpr PadButton V = PadButton::View;
    GamepadLayout pad;
    pad.key(PadButton::Menu, SDL_SCANCODE_ESCAPE).key(PadButton::Y, SDL_SCANCODE_M);
    pad.combo(V, PadButton::A, SDL_SCANCODE_J).combo(V, PadButton::X, SDL_SCANCODE_O).combo(V, PadButton::Y, SDL_SCANCODE_N);
    pad.combo(V, PadButton::B, SDL_SCANCODE_P).combo(V, PadButton::Up, SDL_SCANCODE_TAB).combo(V, PadButton::Down, SDL_SCANCODE_K);
    pad.combo(V, PadButton::Left, SDL_SCANCODE_L).combo(V, PadButton::Right, SDL_SCANCODE_V).combo(V, PadButton::Menu, SDL_SCANCODE_H);
    pad.combo(V, PadButton::LB, SDL_SCANCODE_PAGEDOWN).combo(V, PadButton::RB, SDL_SCANCODE_PAGEUP);
    pad.key(PadButton::Up, SDL_SCANCODE_PERIOD).key(PadButton::Down, SDL_SCANCODE_COMMA);
    if (screen == PadScreen::Map) {
        pad.cursor = GamepadLayout::Stick::Left;
        pad.mouse(PadButton::A, 0).key(PadButton::B, SDL_SCANCODE_ESCAPE);
        pad.axisKey(PadAxis::RT, SDL_SCANCODE_PAGEUP).axisKey(PadAxis::LT, SDL_SCANCODE_PAGEDOWN);
    } else {
        pad.key(PadButton::A, SDL_SCANCODE_SPACE).key(PadButton::B, SDL_SCANCODE_X).key(PadButton::X, SDL_SCANCODE_T);
        pad.key(PadButton::LB, SDL_SCANCODE_Q).key(PadButton::RB, SDL_SCANCODE_E);
        pad.key(PadButton::Left, SDL_SCANCODE_2).key(PadButton::Right, SDL_SCANCODE_1);
        pad.key(PadButton::LeftStick, SDL_SCANCODE_G).key(PadButton::RightStick, SDL_SCANCODE_C);
    }
    engine_.gamepad().setCursorLayout(pad);
}

// Włącza zadanie autopilota albo je wyłącza, gdy to samo już działa. Przed startem przekazuje ustawienia gracza
// (zachowanie stopnia, nachylenie orbity startowej w radianach).
void SpaceApp::toggleAutopilot(AutoTask task) {
    if (autopilot_.task() == task) {
        autopilot_.stop();
        message("Autopilot wyłączony", kInfo);
        return;
    }
    autopilot_.stop();
    autopilot_.keepStage = keepStage_;
    autopilot_.launchInclination = targetInclination_ * kPi / 180.0;
    autopilot_.start(task);
    if (autopilot_.active()) message("Autopilot: " + autopilot_.status(), kGood);
}

// Następne ciało jako cel (Tab): po kolei, z pominięciem gwiazdy (indeks 0) i ciała, wokół którego lecimy.
void SpaceApp::cycleTarget() {
    int t = sim_.targetBody;
    do {
        t = t % (sim_.system().count() - 1) + 1;   // bez gwiazdy
    } while (t == sim_.refBody() && sim_.system().count() > 2);
    sim_.targetBody = t;
    approach_ = {};
    pathTimer_ = 0.0f;
    message("Cel: " + sim_.system().body(t).name, kInfo);
}

// Planuje przelot do celu w tle (startPlanJob). Misja L1 ma własny plan: dwa zapłony do punktu albo, blisko niego,
// korekta utrzymania. Zwykły przelot: plan ze stożkowych dopracowany w pełnym modelu grawitacji (refine).
void SpaceApp::planTransfer() {
    if (sim_.landed() || sim_.destroyed()) {
        message("Przelot planuje się z orbity", kWarn);
        return;
    }
    // Wątek dostaje kopię stanu - planista czyta tylko układ planet, sim_ nie jest ruszany poza wątkiem gry.
    const OrbitState s = sim_.state();
    const int body = sim_.refBody(), target = sim_.targetBody;
    const double t = sim_.time();
    const std::string name = sim_.system().body(target).name;
    // Misja L1: z orbity Modrej - przelot do punktu (dwa zapłony), przy punkcie - zapłon, po którym statek wraca do L1 za kwadrans.
    if (mission_ == MissionKind::Lagrange && target == kMoon) {
        const bool near = length(relativeToL1(sim_.system(), s, body, kMoon, t).r) < 300000.0;
        startPlanJob([this, s, body, t, near] {
            if (near) return PlanResult{planner_.holdL1(s, body, t, kMoon, t + 40.0), "Korekta: powrót do L1 za kwadrans", true};
            std::string text;
            const auto plan = planner_.toLagrange(s, body, t, kMoon, text);
            if (!plan) return PlanResult{std::nullopt, text, false};
            PlanResult r{plan->first, text, true};
            r.second = plan->second;
            return r;
        });
        return;
    }
    // Zadanie wątku: przelot ze stożkowych + refine. Działa na kopiach (s, t) - nie dotyka sim_.
    startPlanJob([this, s, body, t, target, name] {
        PlanResult r;
        std::string why;
        const auto plan = planner_.transfer(s, body, t, target, why);
        if (!plan) return PlanResult{std::nullopt, why, false};
        // Plan jest ze stożkowych - dopracowanie w pełnym modelu grawitacji (Planner::refine), jak u autopilota.
        r.node = planner_.refine(s, body, t, plan->node, target);
        r.text = "Zaplanowano przelot: " + name;
        return r;
    });
}

// Korekta toru w tle - próbuje metod od najdokładniejszej: wokół celu - ustawienie perycentrum;
// w drodze - korekta w pełnym modelu, przez przelot obok ciała, a na końcu ze stożkowych + refine.
void SpaceApp::planCorrection() {
    const OrbitState s = sim_.state();
    const int body = sim_.refBody(), target = sim_.targetBody;
    const double t = sim_.time();
    // Zadanie wątku: pierwsza metoda, która da wynik, wygrywa (kolejność ifów = kolejność prób).
    startPlanJob([this, s, body, t, target] {
        const double peri = planner_.safePeriapsis(target);
        PlanResult r;
        r.text = "";
        if (body == target) {
            r.node = planner_.refinePeriapsis(s, body, t, planner_.tunePeriapsis(s, body, t + 180.0, t, peri), peri);
        } else if (auto e = planner_.correctionExact(s, body, t, target, t + 240.0, peri)) {
            // Najpierw korekta wprost w pełnym modelu grawitacji, potem plan ze stożkowych dopracowany przez refine.
            r.node = *e;
        } else if (auto v = planner_.correctionVia(s, body, t, target, t + 240.0)) {
            // Przelot obok innego ciała po drodze (asysta) albo jeszcze w strefie planety: korekta "przez cały tor".
            r.node = planner_.refine(s, body, t, *v, target);
        } else if (auto n = planner_.correction(s, body, t, target, t + 240.0, peri)) {
            r.node = planner_.refine(s, body, t, *n, target);
        } else {
            return PlanResult{std::nullopt, "Korekta możliwa dopiero na torze do celu", false};
        }
        return r;
    });
}

// Plan (przelot, korekta) liczony w osobnym wątku: stożkowe + dopracowanie w pełnym modelu trwa ok. 0,1 s - na wątku gry
// kliknięcie zamrażało obraz. W teście UI od razu (sprawdza wynik kilka klatek po klawiszu).
void SpaceApp::startPlanJob(std::function<PlanResult()> job) {
    if (planJob_.valid()) return;   // już liczy
    if (test_) {
        applyPlan(job());
        return;
    }
    planJob_ = std::async(std::launch::async, std::move(job));
}

// Co klatkę: gdy wątek skończył liczyć plan (wait_for(0) - sprawdzenie bez czekania), przyjmuje wynik.
void SpaceApp::pollPlan() {
    if (!planJob_.valid() || planJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    applyPlan(planJob_.get());
}

// Wstawia policzony plan jako węzły manewru. Odrzuca plan, którego zapłon minął w trakcie liczenia.
void SpaceApp::applyPlan(const PlanResult& r) {
    if (!r.node) {
        message(r.text, kWarn);
        return;
    }
    if (r.node->time < sim_.time() + 5.0) {
        message("Zapłon minął w trakcie liczenia - spróbuj jeszcze raz", kWarn);
        return;
    }
    sim_.removeNode();
    sim_.nodes.assign(1, *r.node);
    if (r.second) sim_.nodes.push_back(*r.second);   // np. przelot do L1: drugi zapłon na miejscu
    pathTimer_ = 0.0f;
    if (!r.text.empty()) message(r.text, r.good ? kGood : kWarn);
}

// Przelot do celu z asystą grawitacyjną (księżyc naszej planety albo planeta po drodze - Planner::bestAssist). Liczenie trwa kilka
// sekund, więc idzie w osobnym wątku: planista tylko czyta układ planet i kopię stanu statku, gra w tym czasie płynie dalej.
void SpaceApp::planAssist() {
    if (assistJob_.valid()) return;   // już liczy
    if (sim_.landed() || sim_.destroyed() || !assistPossible()) {
        message("Asysta: z orbity planety na inną planetę (Tab - cel)", kWarn);
        return;
    }
    const OrbitState s = sim_.state();
    const int body = sim_.refBody(), target = sim_.targetBody;
    const double t = sim_.time();
    sim_.setWarpIndex(0);
    assistJob_ = std::async(std::launch::async, [this, s, body, t, target] {
        auto plan = planner_.bestAssist(s, body, t, target, assistText_);
        if (plan && !plan->refined) plan->node = planner_.refine(s, body, t, plan->node, plan->flyby >= 0 ? plan->flyby : target);   // pełny model
        return plan;
    });
    message("Liczę przelot z asystą...", kInfo);
}

// Co klatkę: odbiera gotowy plan z asystą (jeśli zapłon nie minął w trakcie liczenia).
void SpaceApp::pollAssist() {
    if (!assistJob_.valid() || assistJob_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    const auto plan = assistJob_.get();
    if (!plan) {
        message(assistText_, kWarn);
        return;
    }
    if (plan->node.time < sim_.time() + 10.0) {
        message("Asysta: zapłon minął w trakcie liczenia - spróbuj jeszcze raz", kWarn);
        return;
    }
    sim_.removeNode();
    sim_.nodes.assign(1, plan->node);
    pathTimer_ = 0.0f;
    message(assistText_, kGood);
}

// Asysta ma sens tylko między ciałami o wspólnym rodzicu (np. z planety na planetę wokół gwiazdy).
bool SpaceApp::assistPossible() const {
    const SolarSystem& sys = sim_.system();
    const int body = sim_.refBody();
    return sys.body(body).parent >= 0 && sys.body(sim_.targetBody).parent == sys.body(body).parent && sim_.targetBody != body;
}

// Sterowanie lotem z klawiatury: obrót (W/S, A/D, Q/E), przepustnica, w trybie cumowania - przesuwanie RCS.
// Ruch sterem przejmuje kontrolę od autopilota. Dalej: skróty zapłonu, stopni, nóg, spadochronu, mapy i przyspieszenia.
void SpaceApp::handleFlightInput(float dt) {
    FlightControls& c = sim_.controls;
    auto key = [&](const char* a) { return engine_.actionValue(a); };   // z pada też ułamki - łagodny ruch sterem
    c.rotation = {key(kPitchUp) - key(kPitchDown), key(kRollRight) - key(kRollLeft), key(kYawLeft) - key(kYawRight)};
    c.translation = {};
    if (dockingMode_ && !autopilot_.active()) {
        // Tryb cumowania: te same klawisze przesuwają statek. Na kuli: D/A - prawo/lewo, W/S - góra/dół, Shift/Ctrl - naprzód/w tył.
        c.translation = {-c.rotation.z, key(kThrottleUp) - key(kThrottleDown), -c.rotation.x};
        c.rotation.x = c.rotation.z = 0.0f;
    }
    const bool steering = std::abs(c.rotation.x) + std::abs(c.rotation.y) + std::abs(c.rotation.z) > 0.0f;
    const float th = dockingMode_ ? 0.0f : key(kThrottleUp) - key(kThrottleDown);
    // Ruszenie sterów albo przepustnicy wyłącza autopilota - gracz zawsze może przejąć stery.
    const bool pushing = dockingMode_ && (key(kThrottleUp) + key(kThrottleDown) + key(kPitchUp) + key(kPitchDown) + key(kYawLeft) + key(kYawRight)) > 0.0f;
    if (autopilot_.active() && (steering || th != 0.0f || pushing)) toggleAutopilot(autopilot_.task());
    if (!autopilot_.active()) {
        if (steering && c.sas != SasMode::Off && c.sas != SasMode::Hold) c.sas = SasMode::Hold;
        if (th != 0.0f) c.throttle = std::clamp(c.throttle + th * dt * 0.6, 0.0, 1.0);
        if (engine_.keyPressed(SDL_SCANCODE_Z)) c.throttle = 1.0;
        if (engine_.keyPressed(SDL_SCANCODE_X)) c.throttle = 0.0;
        if (engine_.keyPressed(SDL_SCANCODE_SPACE)) sim_.stage();
        if (engine_.keyPressed(SDL_SCANCODE_T)) c.sas = c.sas == SasMode::Off ? SasMode::Hold : SasMode::Off;
        const SasMode modes[9] = {SasMode::Prograde, SasMode::Retrograde, SasMode::Normal, SasMode::AntiNormal, SasMode::RadialOut,
                                  SasMode::RadialIn, SasMode::Maneuver, SasMode::Target, SasMode::SurfaceUp};
        for (int i = 0; i < 9; ++i) {
            if (engine_.keyPressed(SDL_SCANCODE_1 + i)) c.sas = modes[i];
        }
        if (engine_.keyPressed(SDL_SCANCODE_0)) {
            if (sim_.parkedHere()) c.sas = SasMode::Dock;
            else message("Nie ma stopnia, do którego można cumować", kWarn);
        }
    } else if (engine_.keyPressed(SDL_SCANCODE_X)) {
        toggleAutopilot(autopilot_.task());
        c.throttle = 0.0;
    }
    if (engine_.keyPressed(SDL_SCANCODE_U)) {
        if (autopilot_.active()) toggleAutopilot(autopilot_.task());
        sim_.undock();
    }
    if (engine_.keyPressed(SDL_SCANCODE_V)) {
        dockingMode_ = !dockingMode_;
        if (dockingMode_ && sim_.parkedHere() && !autopilot_.active()) c.sas = SasMode::Dock;
        message(dockingMode_ ? "Tryb cumowania: WASD i Shift/Ctrl przesuwają statek" : "Zwykłe sterowanie", kInfo);
    }
    if (engine_.keyPressed(SDL_SCANCODE_B)) {
        if (sim_.parkedHere()) {
            c.relative = !c.relative;
            message(c.relative ? "Prędkość i kierunki względem stopnia 2" : "Prędkość i kierunki względem planety", kInfo);
        } else {
            message("Nie ma stopnia czekającego na orbicie", kWarn);
        }
    }
    if (engine_.keyPressed(SDL_SCANCODE_Y)) toggleAutopilot(AutoTask::Dock);
    if (engine_.keyPressed(SDL_SCANCODE_G)) sim_.toggleLegs();
    if (engine_.keyPressed(SDL_SCANCODE_P)) sim_.deployChute();
    if (engine_.keyPressed(SDL_SCANCODE_PERIOD)) sim_.setWarpIndex(sim_.warpIndex() + 1);
    if (engine_.keyPressed(SDL_SCANCODE_COMMA)) {
        sim_.warpTo(0.0);
        sim_.setWarpIndex(sim_.warpIndex() - 1);
    }
    if (engine_.keyPressed(SDL_SCANCODE_M)) {
        map_ = !map_;
        if (map_) openMap();
    }
    if (engine_.keyPressed(SDL_SCANCODE_TAB)) cycleTarget();
    if (engine_.keyPressed(SDL_SCANCODE_O)) planTransfer();
    if (engine_.keyPressed(SDL_SCANCODE_N)) toggleAutopilot(AutoTask::ExecuteNode);
    if (engine_.keyPressed(SDL_SCANCODE_L)) toggleAutopilot(AutoTask::Launch);
    if (engine_.keyPressed(SDL_SCANCODE_K)) toggleAutopilot(AutoTask::Land);
    // W misji L1 autopilot leci do punktu i się w nim utrzymuje.
    if (engine_.keyPressed(SDL_SCANCODE_J)) toggleAutopilot(mission_ == MissionKind::Lagrange ? AutoTask::Lagrange : AutoTask::Mission);
    if (engine_.keyPressed(SDL_SCANCODE_C)) camLocked_ = !camLocked_;
    if (engine_.keyPressed(SDL_SCANCODE_F2)) showHud_ = !showHud_;
    if (engine_.keyPressed(SDL_SCANCODE_F3)) showDebug_ = !showDebug_;
    if (engine_.keyPressed(SDL_SCANCODE_F5)) {
        quickSave_ = std::make_unique<FlightSim>(sim_);
        message(saveFlight() ? "Zapisano lot (także na dysk)" : "Zapisano lot", kGood);
    }
    if (engine_.keyPressed(SDL_SCANCODE_F9)) {
        if (quickSave_) {
            autopilot_.stop();
            // Planista w tle czyta układ planet z sim_ - poczekać, zanim go nadpiszemy; wynik dotyczy starego lotu, więc przepada.
            if (planJob_.valid()) planJob_.get();
            if (assistJob_.valid()) assistJob_.get();
            sim_ = *quickSave_;
            prevRef_ = sim_.refBody();   // zmiana strefy przez wczytanie to nie przelot
            pathTimer_ = 0.0f;
            message("Wczytano lot", kGood);
        } else if (loadFlight()) {   // po ponownym uruchomieniu gry - zapis z dysku
            pathTimer_ = 0.0f;
            message("Wczytano lot z dysku", kGood);
        } else {
            message("Brak zapisu (F5)", kWarn);
        }
    }
    if (engine_.keyPressed(SDL_SCANCODE_R)) newGame(tutorial_ ? MissionKind::Tutorial : MissionKind::Full);   // samouczek - od nowa
}

} // namespace space
