// SPACE_TEST=1: najpierw lot ręczny (wstrzyknięte klawisze), potem autopilot wykonuje całą misję w oknie.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "app/space_app.h"
#include "core/logger.h"
#include "feature/gui/shape_overlay.h"

namespace space {

namespace {
void pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

void pushMouseMove(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

void pushMouseButton(bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = SDL_BUTTON_LEFT;
    ev.button.down = down;
    SDL_PushEvent(&ev);
}
} // namespace

void SpaceApp::check(const char* name, bool ok) {
    LOG_INFO("[test] {}: {}", name, ok ? "OK" : "BŁĄD");
    if (!ok) ++testErrors_;
}

// Scenariusz klatka po klatce. Klawisz wciśnięty w klatce f działa w f + 1, puszczamy go po 3 klatkach.
void SpaceApp::runTestStep() {
    const int f = ++testFrame_;
    auto tap = [&](int frame, SDL_Scancode sc) {
        if (f == frame) pushKey(sc, true);
        if (f == frame + 3) pushKey(sc, false);
    };
    auto hold = [&](int from, int to, SDL_Scancode sc) {
        if (f == from) pushKey(sc, true);
        if (f == to) pushKey(sc, false);
    };

    // 1. Wyrzutnia: grafika, HUD, mapa.
    if (f == 60) {
        check("kafle planety narysowane", planets_.visibleTiles() > 20);
        check("HUD rysuje kształty (sztuczny horyzont)", shapes_->vertexCount() > 2000);
    }
    tap(64, SDL_SCANCODE_M);
    if (f == 90) check("M otwiera mapę z orbitami", map_ && shapes_->vertexCount() > 4000);
    tap(94, SDL_SCANCODE_M);

    // 2. Lot ręczny: zapis, pełny ciąg, start, pochylenie sterem, wczytanie zapisu.
    tap(100, SDL_SCANCODE_F5);
    tap(106, SDL_SCANCODE_Z);
    if (f == 112) check("Z - pełny ciąg", sim_.controls.throttle == 1.0);
    if (f == 400) check("rakieta wystartowała ręcznie", sim_.launched() && sim_.verticalSpeed() > 5.0);
    hold(402, 470, SDL_SCANCODE_D);
    if (f == 540) check("ster D pochyla rakietę, a SAS ją zatrzymuje", dot(sim_.forward(), sim_.up()) < 0.999 && !sim_.destroyed() &&
                        engine3d::physics::length(sim_.physics().body(sim_.shipBody()).angularVelocity) < 0.2f);
    tap(542, SDL_SCANCODE_X);
    if (f == 548) check("X - silnik wyłączony", sim_.controls.throttle == 0.0);
    tap(550, SDL_SCANCODE_F9);
    if (f == 560) check("F9 wraca do zapisu na wyrzutni", !sim_.launched() && sim_.landed() && sim_.heightAboveGround() < 10.0);

    // 3. Orbita: kierunek SAS, plan przelotu, przyspieszenie czasu.
    if (f == 564) sim_.placeInOrbit(kHome, 60000.0, 1);
    tap(566, SDL_SCANCODE_2);
    if (f == 572) check("2 - SAS przeciwnie do lotu", sim_.controls.sas == SasMode::Retrograde);
    tap(576, SDL_SCANCODE_O);
    if (f == 590) check("O planuje przelot na Rdzę", sim_.nodes.size() == 1 && length(sim_.nodes[0].dv) > 100.0);
    if (f == 592) {
        // Cała trasa narysowana w układzie gwiazdy: koniec każdego odcinka leży tam, gdzie początek następnego.
        const int focus = mapFocus_;
        const double dist = mapDist_;
        mapFocus_ = kStar;
        mapDist_ = 1.6e8;
        const auto path = sim_.predict(true, 7);
        double worst = 0.0;
        for (size_t i = 1; i + 1 < path.size(); ++i) {
            const DVec3 a = segmentPoint(path[i], false, path[i].at(path[i].tEnd).r, path[i].tEnd);
            worst = std::max(worst, length(a - segmentPoint(path[i + 1], false, path[i + 1].start.r, path[i + 1].tStart)));
        }
        check("trasa na mapie jest ciągła (Modra - Zorza - Rdza)", path.size() >= 4 && worst < 10.0);
        mapFocus_ = focus;
        mapDist_ = dist;
    }
    for (int i = 0; i < 4; ++i) tap(594 + i * 6, SDL_SCANCODE_PERIOD);
    if (f == 630) check("kropka przyspiesza czas (szyny)", sim_.warp() > 4.0 && sim_.onRails());
    for (int i = 0; i < 4; ++i) tap(634 + i * 6, SDL_SCANCODE_COMMA);
    if (f == 670) check("przecinek zwalnia do x1", sim_.warp() == 1.0);

    // Mapa: guzik "Hohmann" (kliknięcie myszą) - dwa węzły, po nich okrąg na wybranej wysokości.
    if (f == 672) targetAltitude_ = 320000.0;
    tap(674, SDL_SCANCODE_M);
    const float mx = (12.0f + 61.0f) * ui_, my = screenH_ - 412.0f * ui_ + (36.0f + 34.0f + 36.0f + 28.0f + 14.0f) * ui_;
    if (f == 690) pushMouseMove(mx, my);
    if (f == 694) pushMouseButton(true);
    if (f == 697) pushMouseButton(false);
    if (f == 710) {
        check("guzik Hohmann tworzy dwa węzły", sim_.nodes.size() == 2);
        const auto path = sim_.predict();
        const double rad = sim_.ref().radius;
        check("po Hohmannie orbita 320 km", path.size() == 3 && std::abs(path.back().elements.periapsis - rad - 320000.0) < 500.0 &&
                                                std::abs(path.back().elements.apoapsis - rad - 320000.0) < 500.0);
    }
    // Mapa: przeciąganie obraca widok, guzik "Statek" ustawia środek na statku.
    static float before = 0.0f;
    const float px = screenW_ * 0.6f, py = screenH_ * 0.45f;
    const auto drag = [&](int from) {   // lewy przycisk, ruch o 120 pikseli w prawo
        if (f == from) pushMouseMove(px, py);
        if (f == from + 3) pushMouseButton(true);
        if (f == from + 6) pushMouseMove(px + 60.0f, py + 10.0f);
        if (f == from + 8) pushMouseMove(px + 120.0f, py + 20.0f);
        if (f == from + 11) pushMouseButton(false);
    };
    if (f == 712) before = static_cast<float>(mapYaw_);
    drag(712);
    if (f == 726) check("przeciąganie obraca mapę", std::abs(static_cast<float>(mapYaw_) - before) > 0.3f);
    if (f == 728) pushMouseMove(screenW_ * 0.5f - (49.0f * static_cast<float>(sim_.system().count() + 2) - 45.0f) * ui_, 29.0f * ui_);
    if (f == 731) pushMouseButton(true);
    if (f == 734) pushMouseButton(false);
    if (f == 740) {
        const DVec3 ship = sim_.system().absoluteState(sim_.refBody(), sim_.time()).r + sim_.state().r;
        check("guzik Statek ustawia mapę na statku, nie na słońcu", mapFocus_ == -1 && length(mapFocusTarget() - ship) < 1.0);
    }
    tap(744, SDL_SCANCODE_M);
    if (f == 752) before = camYaw_;
    drag(752);
    if (f == 766) check("przeciąganie obraca kamerę lotu", std::abs(camYaw_ - before) > 0.3f);
    if (f == 768) before = camYaw_;
    hold(769, 785, SDL_SCANCODE_LEFT);
    if (f == 790) check("strzałka obraca kamerę lotu", std::abs(camYaw_ - before) > 0.1f);
    // Zmiana celu Perła -> Rdza nie może zaliczyć kursu na Rdzę (stare zbliżenie dotyczyło Perły).
    if (f == 766) sim_.nodes.clear();
    for (int i = 0; i < sim_.system().count() - 2; ++i) tap(767 + i * 5, SDL_SCANCODE_TAB);   // pełny obieg celów (bez gwiazdy i Modrej)
    if (f == 790) check("zmiana celu nie zalicza kursu", sim_.targetBody == kTarget && !objectives_[2].done);
    // Cumowanie: ster przesuwa statek zamiast obracać, U rozłącza, przyrządy widoczne.
    if (f == 791) newGame(MissionKind::Docking);
    if (f == 792) check("ćwiczenie cumowania zaczyna się w trybie cumowania", dockingMode_ && sim_.parkedHere());
    static float spin = 0.0f;
    if (f == 840) before = static_cast<float>(length(sim_.dockInfo().velocity));
    hold(842, 860, SDL_SCANCODE_D);
    if (f == 858) {
        const auto* rcs = effects_.findEmitter("rcs");
        check("silniczki manewrowe widać (cząsteczki)", rcs && rcs->aliveCount() > 0);
    }
    if (f == 864) {
        spin = engine3d::physics::length(sim_.physics().body(sim_.shipBody()).angularVelocity);
        check("D w trybie cumowania przesuwa statek", std::abs(static_cast<float>(length(sim_.dockInfo().velocity)) - before) > 0.02f && spin < 0.8f);
        autoSpeed_ = 20.0f;   // cumowanie trwa ok. 100-150 s gry
    }
    tap(866, SDL_SCANCODE_Y);
    if (f == 1500) {
        check("Y - autopilot cumuje w oknie", !sim_.parked().exists && sim_.vessel().activeStage() == kOrbiterStage);
        autoSpeed_ = 1.0f;
    }
    tap(1504, SDL_SCANCODE_U);
    // Wskaźnik hamowania przy opadaniu nad Rdzą (zaraz potem nowy lot - R).
    if (f == 1520) {
        const DVec3 d = normalize(DVec3{0.3, 0.2, 1.0});
        sim_.placeAbove(kTarget, d, 6000.0, d * -200.0, kLanderStage);
    }
    if (f == 1523) check("wskaźnik hamowania przy opadaniu", brakeShown_ && brake_.stops && brake_.height > 100.0);
    if (f == 1512) check("U rozłącza - stopień 2 zostaje na orbicie", sim_.parked().exists && sim_.vessel().activeStage() == kLanderStage);
    tap(1524, SDL_SCANCODE_R);
    if (f == 1536) {
        check("R - nowy lot z wyrzutni", !sim_.launched() && sim_.refBody() == kHome && sim_.nodes.empty());
        if (!std::getenv("SPACE_SPEED")) autoSpeed_ = 8.0f;
        autopilot_.start(AutoTask::Mission);
    }
    if (f < 1556) return;
    camPitch_ = 0.12f;   // stała kamera, żeby prawdziwa mysz użytkownika nie zmieniała wyniku
    camDistTarget_ = 62.0f;
    camLocked_ = false;

    // 4. Cała misja autopilota: na Rdzę, a potem z powrotem na Modrą.
    static bool returning = false;
    const bool done = autopilot_.missionDone();
    if (done && !returning) {
        check("autopilot wylądował na Rdzy", sim_.landed() && sim_.refBody() == kTarget && !sim_.destroyed());
        LOG_INFO("[test] kafle: widoczne {}, w kolejce {}, kamera {:.0f} m, pochylenie {:.2f}", planets_.visibleTiles(), planets_.pending(), camDist_, camPitch_);
        check("w polu widzenia teren celu", planets_.visibleTiles() > 20);
        check("raport lądowania: autopilot przy bazie Rdzy", landingBody_ == sim_.ref().name && landing_.medal >= Medal::Silver);
        for (const Objective& o : objectives_) {
            if (o.goal == Goal::BaseLanding) check("cel dodatkowy: lądowanie przy bazie", o.done);
        }
        if (sim_.targetBody != kHome) return;   // cel przełącza się w najbliższej klatce
        returning = true;
        autopilot_.start(AutoTask::Mission);
        return;
    }
    if (done || autopilot_.failed() || f > 60 * 900) {
        check("autopilot wykonał całą misję z powrotem", done && returning);
        check("statek stoi na Modrej", sim_.landed() && sim_.refBody() == kHome && !sim_.destroyed());
        for (const Objective& o : objectives_) {
            if (!o.optional) check(o.text.c_str(), o.done);
        }
        check("misja wykonana", missionComplete_);
        LOG_INFO("[test] koniec, błędów: {}", testErrors_);
        test_ = false;
        if (!std::getenv("SPACE_TEST_KEEP")) engine_.requestQuit();
    }
}

} // namespace space
