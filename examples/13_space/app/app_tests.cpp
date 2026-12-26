// SPACE_TEST=1: najpierw lot ręczny (wstrzyknięte klawisze), potem autopilot wykonuje całą misję w oknie.
// SPACE_TEST=tutorial: "pilot zastępczy" przechodzi samouczek samymi klawiszami, czytając tylko to, co widzi gracz (HUD).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

#include "app/space_app.h"
#include "core/logger.h"
#include "feature/gui/shape_overlay.h"
#include "sim/kepler.h"
#include "core/env.h"

namespace space {

namespace {
// Wstrzykuje do kolejki SDL wciśnięcie albo puszczenie klawisza - test steruje grą jak gracz.
void pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

// Wstrzykuje ruch myszy do punktu (x, y) ekranu.
void pushMouseMove(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

// Wstrzykuje wciśnięcie / puszczenie lewego przycisku myszy.
void pushMouseButton(bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = SDL_BUTTON_LEFT;
    ev.button.down = down;
    SDL_PushEvent(&ev);
}
} // namespace

// Wynik jednego sprawdzenia testu w logu ("[test] nazwa: OK/BŁĄD"); błędy liczymy do podsumowania na końcu.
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
                        engine3d::length(sim_.physics().body(sim_.shipBody()).angularVelocity) < 0.2f);
    tap(542, SDL_SCANCODE_X);
    if (f == 548) check("X - silnik wyłączony", sim_.controls.throttle == 0.0);
    tap(550, SDL_SCANCODE_F9);
    if (f == 560) check("F9 wraca do zapisu na wyrzutni", !sim_.launched() && sim_.landed() && sim_.heightAboveGround() < 10.0);

    // 3. Orbita: kierunek SAS, plan przelotu, przyspieszenie czasu.
    if (f == 564) sim_.placeInOrbit(kHome, 60000.0, 1);
    // Zapis lotu na dysk i wczytanie: ten sam stan (cele misji też), plik testowy - nie zapis gracza.
    if (f == 566) {
        objectives_[0].done = true;
        const DVec3 before = sim_.state().r;
        const bool saved = saveFlight();
        sim_.placeInOrbit(kTarget, 38000.0, 2);
        check("zapis lotu na dysk i wczytanie", saved && loadFlight() && sim_.refBody() == kHome && length(sim_.state().r - before) < 0.01 &&
                                                    sim_.vessel().activeStage() == 1 && objectives_[0].done);
    }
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
    const float mx = (12.0f + 61.0f) * ui_, my = screenH_ - 446.0f * ui_ + (36.0f + 34.0f + 34.0f + 36.0f + 28.0f + 14.0f) * ui_;
    if (f == 690) pushMouseMove(mx, my);
    if (f == 694) pushMouseButton(true);
    if (f == 697) pushMouseButton(false);
    if (f == 710) {
        check("guzik Hohmann tworzy dwa węzły", sim_.nodes.size() == 2);
        const auto path = sim_.predict();
        const double rad = sim_.ref().radius;
        // Orbita zaraz po drugim zapłonie (odcinek za drugim węzłem). Tor z zaburzeniami (Encke) może mieć po drodze odcinki Continue,
        // a dalej orbita powoli pływa - liczy się ta, na którą zapłon wprowadza statek.
        int maneuvers = 0;
        const TrajectorySegment* after = nullptr;
        for (size_t i = 0; i + 1 < path.size(); ++i) {
            if (path[i].end == SegmentEnd::Maneuver && ++maneuvers == 2) after = &path[i + 1];
        }
        // Hohmann liczony na stożkowych: w pełnym modelu pływy Perły i gwiazdy przez 20 min przelotu przesuwają okrąg o ok. 1,5 km.
        const double tolerance = 2500.0;
        check("po Hohmannie orbita 320 km", after && std::abs(after->elements.periapsis - rad - 320000.0) < tolerance &&
                                                std::abs(after->elements.apoapsis - rad - 320000.0) < tolerance);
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
    if (f == 728) pushMouseMove(screenW_ * 0.5f - mapButtonSlot() * 0.5f * static_cast<float>(sim_.system().count() + 2) + mapButtonSlot() * 0.5f - 4.0f * ui_, 29.0f * ui_);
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
    for (int i = 0; i < sim_.system().count() - 2; ++i) tap(767 + i * 4, SDL_SCANCODE_TAB);   // pełny obieg celów (bez gwiazdy i Modrej)
    if (f == 797) check("zmiana celu nie zalicza kursu", sim_.targetBody == kTarget && !objectives_[2].done);
    // Cumowanie: ster przesuwa statek zamiast obracać, U rozłącza, przyrządy widoczne.
    if (f == 798) newGame(MissionKind::Docking);
    if (f == 799) check("ćwiczenie cumowania zaczyna się w trybie cumowania", dockingMode_ && sim_.parkedHere());
    static float spin = 0.0f;
    if (f == 840) before = static_cast<float>(length(sim_.dockInfo().velocity));
    hold(842, 860, SDL_SCANCODE_D);
    if (f == 858) {
        const auto* rcs = effects_.findEmitter("rcs");
        check("silniczki manewrowe widać (cząsteczki)", rcs && rcs->aliveCount() > 0);
    }
    if (f == 864) {
        spin = engine3d::length(sim_.physics().body(sim_.shipBody()).angularVelocity);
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
        sim_.placeInOrbit(kHome, 60000.0, 1);
        sim_.nodes = {{sim_.time() + 900.0, {}}};
    }
    // Guzik SAS nad kulą (myszą): "Retrogr." - trzeci od lewej (Utrzymaj, Prograd, Retrogr.).
    const float sasX = screenW_ - 192.0f * ui_ - (10.0f * 30.0f + 9.0f * 4.0f) * 0.5f * ui_ + 2.0f * 34.0f * ui_ + 15.0f * ui_;
    const float sasY = screenH_ - 126.0f * ui_ - 92.0f * ui_ - 70.0f * ui_ + 15.0f * ui_;
    if (f == 1538) pushMouseMove(sasX, sasY);
    if (f == 1541) pushMouseButton(true);
    if (f == 1544) pushMouseButton(false);
    if (f == 1548) check("guzik SAS nad kulą: przeciwnie do lotu", sim_.controls.sas == SasMode::Retrograde);
    // Uchwyt węzła na mapie (jak w Kerbalu): przeciągnięcie uchwytu "prograd" od węzła dodaje prędkość w tę stronę.
    tap(1550, SDL_SCANCODE_M);
    if (f == 1570) pushMouseMove(handleX_[0], handleY_[0]);
    if (f == 1573) pushMouseButton(true);
    if (f == 1576) pushMouseMove(handleX_[0] + handleDirX_ * 60.0f * ui_, handleY_[0] + handleDirY_ * 60.0f * ui_);
    if (f == 1600) pushMouseButton(false);
    if (f == 1604) check("uchwyt prograd na mapie dodaje prędkość", !sim_.nodes.empty() && sim_.nodes[0].dv.x > 1.0 && std::abs(sim_.nodes[0].dv.y) < 1e-6);
    // Wiele manewrów: klik na torze ZAPLANOWANYM za pierwszym manewrem dodaje drugi (wybrany), "<" wybiera pierwszy,
    // klik w znacznik drugiego - znowu drugi, "Usuń" usuwa tylko wybrany.
    static float clickX = 0.0f, clickY = 0.0f;
    const float panelY = screenH_ - 446.0f * ui_;
    if (f == 1605) {
        for (size_t k = 0; k < plannedPath_.size(); ++k) {
            const TrajectorySegment& seg = plannedPath_[k];
            if (sim_.nodes.empty() || seg.tStart < sim_.nodes[0].time - 1.0 || !seg.elements.closed()) continue;
            const double tc = seg.tStart + seg.elements.period * 0.3;
            const MapPoint p = mapProject(segmentPoint(seg, k == 0, seg.at(tc).r, tc));
            clickX = p.x;
            clickY = p.y;
            break;
        }
        pushMouseMove(clickX, clickY);
    }
    if (f == 1608) pushMouseButton(true);
    if (f == 1611) pushMouseButton(false);
    if (f == 1614) {
        check("klik na planowanym torze dodaje drugi manewr (wybrany, za pierwszym)",
              sim_.nodes.size() == 2 && selectedNode() == 1 && sim_.nodes[1].time > sim_.nodes[0].time && length(sim_.nodes[1].dv) == 0.0);
    }
    if (f == 1616) pushMouseMove((12.0f + 234.0f) * ui_, panelY + 19.0f * ui_);   // "<" w nagłówku panelu
    if (f == 1619) pushMouseButton(true);
    if (f == 1622) pushMouseButton(false);
    if (f == 1625) check("\"<\" wybiera poprzedni manewr", selectedNode() == 0 && sim_.nodes.size() == 2);
    if (f == 1627) {
        if (const NodeSpot spot = nodeSpot(1); spot.valid) {
            const MapPoint p = mapProject(segmentPoint(*spot.seg, spot.first, spot.at.r, spot.seg->tEnd));
            pushMouseMove(p.x, p.y);
        }
    }
    if (f == 1630) pushMouseButton(true);
    if (f == 1633) pushMouseButton(false);
    if (f == 1636) check("klik w znacznik manewru go wybiera", selectedNode() == 1);
    if (f == 1638) pushMouseMove((12.0f + 269.0f) * ui_, panelY + 84.0f * ui_);   // "Usuń"
    if (f == 1641) pushMouseButton(true);
    if (f == 1644) pushMouseButton(false);
    if (f == 1647) check("Usuń kasuje tylko wybrany manewr", sim_.nodes.size() == 1 && sim_.nodes[0].dv.x > 1.0 && selectedNode() == 0);
    // Guziki planisty od wybranego manewru: przelot na Rdzę, drugi manewr kliknięty na torze wokół Zorzy przed strefą Rdzy,
    // "Okrąg w Pe" - przelot zostaje, a manewry przy Rdzy (przelot celuje prawie w jej środek, więc najpierw podniesienie perycentrum,
    // potem okrąg) wprowadzają na orbitę RDZY - nie okrąg wokół Modrej czy gwiazdy.
    static double transferDv = 0.0;
    if (f == 1650) {
        sim_.targetBody = kTarget;
        std::string why;
        sim_.nodes.clear();
        if (const auto plan = planner_.transfer(sim_.state(), sim_.refBody(), sim_.time(), kTarget, why)) {
            sim_.nodes = {planner_.refine(sim_.state(), sim_.refBody(), sim_.time(), plan->node, kTarget)};
            transferDv = sim_.nodes[0].dv.x;
        }
        pathTimer_ = 0.0f;
    }
    if (f == 1653) {
        for (const TrajectorySegment& seg : plannedPath_) {
            if (seg.body == kStar && seg.end == SegmentEnd::SoiEnter && seg.nextBody == kTarget) addNode(seg.tEnd - 3000.0);
        }
        pathTimer_ = 0.0f;
    }
    if (f == 1656) pushMouseMove((12.0f + 165.0f) * ui_, panelY + 50.0f * ui_);   // "Okrąg w Pe"
    if (f == 1659) pushMouseButton(true);
    if (f == 1662) pushMouseButton(false);
    if (f == 1666) {
        bool rustOrbit = false;
        const auto path = sim_.predict(true, 8);
        for (size_t k = 0; k + 1 < path.size(); ++k) {
            const TrajectorySegment& next = path[k + 1];
            if (path[k].end == SegmentEnd::Maneuver && path[k].body == kTarget && next.body == kTarget) {
                rustOrbit = next.elements.closed() && next.elements.apoapsis < sim_.system().body(kTarget).soi * 0.5;
            }
        }
        check("od wybranego manewru: przelot zostaje, \"Okrąg w Pe\" - orbita Rdzy", sim_.nodes.size() >= 2 && sim_.nodes[0].dv.x == transferDv && rustOrbit);
        sim_.nodes.clear();
    }
    // Przytrzymany "+" przy "Wysokość" powtarza: klik (+1 km) i dalej co 0,05 s po pauzie 0,35 s.
    static double altitudeBefore = 0.0;
    if (f == 1668) pushMouseMove((12.0f + 274.0f) * ui_, panelY + 151.0f * ui_);
    if (f == 1671) {
        altitudeBefore = targetAltitude_;
        pushMouseButton(true);
    }
    if (f == 1711) pushMouseButton(false);
    if (f == 1715) check("przytrzymany guzik + powtarza", targetAltitude_ - altitudeBefore > 2500.0);
    // Guzik "Asysta" (cel Iskra): planista wybiera Żar - węzeł, po którym tor mija Żar. (Na Rdzę asysta Perły w pełnej
    // grawitacji się nie opłaca - planista odmawia, więc test używa celu, przy którym asysta naprawdę oszczędza.)
    if (f == 1725) sim_.targetBody = kSpark;
    const float ax = (12.0f + 75.0f) * ui_, ay = screenH_ - 446.0f * ui_ + (36.0f + 34.0f + 34.0f + 14.0f) * ui_;
    if (f == 1726) pushMouseMove(ax, ay);
    if (f == 1729) pushMouseButton(true);
    if (f == 1732) pushMouseButton(false);
    // Plan liczy się w tle kilka sekund - test stoi w miejscu (ta sama klatka), dopóki wynik nie przyjdzie.
    if (f == 1736 && assistJob_.valid()) {
        --testFrame_;
        return;
    }
    if (f == 1736) {
        bool viaInner = false;
        for (const FlybyInfo& fl : findFlybys(sim_.system(), sim_.predict(true, 8), sim_.targetBody)) viaInner |= fl.body == kInner;
        LOG_INFO("[test] planista asysty: {}", assistText_);
        check("guzik Asysta: plan na Iskrę z przelotem obok Żaru", sim_.nodes.size() == 1 && viaInner);
    }
    tap(1738, SDL_SCANCODE_M);
    // Misja z asystą: cel Iskra, pierwszy cel misji to przelot obok Żaru, autopilot (J) leci z asystą.
    if (f == 1745) newGame(MissionKind::AssistSpark);
    if (f == 1746) {
        check("misja Iskra: cel, przelot obok Żaru, autopilot z asystą", sim_.targetBody == kSpark && !objectives_.empty() && objectives_[0].goal == Goal::Flyby &&
                                                                       objectives_[0].body == kInner && autopilot_.useAssist && sim_.refBody() == kHome);
    }
    // Misja L1: cele, O planuje przelot do punktu (dwa zapłony), J włącza autopilota L1.
    if (f == 1747) {
        newGame(MissionKind::Lagrange);
        planTransfer();
        check("misja L1: dwa cele, cel Perła, O planuje przelot do L1 (dwa zapłony)",
              objectives_.size() == 2 && objectives_[0].goal == Goal::ReachL1 && sim_.targetBody == kMoon && sim_.nodes.size() == 2);
    }
    tap(1748, SDL_SCANCODE_J);
    if (f == 1749) {
        check("misja L1: J włącza autopilota L1", autopilot_.task() == AutoTask::Lagrange);
        autopilot_.stop();
    }
    if (f == 1750) {
        newGame();
        if (!engine3d::env::isSet("SPACE_SPEED")) autoSpeed_ = 8.0f;
        autopilot_.start(AutoTask::Mission);
    }
    if (f < 1770) return;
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
        if (!engine3d::env::flag("SPACE_TEST_KEEP").value_or(false)) engine_.requestQuit();
    }
}

// Bot samouczka: w każdej klatce patrzy na bieżący krok i robi to, co mówi panel - jak gracz. Sprawdza, że samouczek da się przejść
// zwykłymi klawiszami, a wynik to prawdziwa orbita. Czasy w sekundach symulacji (klatki trwają różnie).
void SpaceApp::runTutorialTest() {
    const int f = ++testFrame_;
    static TutorialStep seen = TutorialStep::Ignite;
    static double mark = 0.0;          // chwila początku bieżącej czynności (czas symulacji)
    static int phase = 0;              // etap czynności w obrębie kroku
    static SDL_Scancode held = SDL_SCANCODE_UNKNOWN;
    static std::vector<std::pair<int, SDL_Scancode>> releases;   // stuknięcie = wciśnięcie teraz, puszczenie 3 klatki później
    for (size_t i = 0; i < releases.size();) {
        if (releases[i].first <= f) {
            pushKey(releases[i].second, false);
            releases.erase(releases.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    const auto tap = [&](SDL_Scancode sc) {
        pushKey(sc, true);
        releases.emplace_back(f + 3, sc);
    };
    const auto press = [&](SDL_Scancode sc) {   // trzymanie klawisza (puszcza release())
        if (held == sc) return;
        if (held != SDL_SCANCODE_UNKNOWN) pushKey(held, false);
        pushKey(sc, true);
        held = sc;
    };
    const auto release = [&]() {
        if (held != SDL_SCANCODE_UNKNOWN) pushKey(held, false);
        held = SDL_SCANCODE_UNKNOWN;
    };
    if (f < 30) return;   // kafle terenu i HUD
    if (tutorialStep_ != seen) {
        LOG_INFO("[test] samouczek: {} (t={:.0f} s)", tutorialTitle(tutorialStep_), sim_.time());
        seen = tutorialStep_;
        mark = sim_.time();
        phase = 0;
        release();
    }
    const CelestialBody& b = sim_.ref();
    const OrbitElements el = computeElements(sim_.state(), b.mu);
    const double t = sim_.time() - mark;
    const auto everyFew = [&](int frames) { return f % frames == 0; };   // odstęp między stuknięciami (klawisz musi zostać zauważony)
    switch (tutorialStep_) {
    case TutorialStep::Ignite:
        if (phase == 0 && f == 40) check("samouczek: panel widoczny na starcie", tutorial_ && tutorialBottom_ > 50.0f);
        if (phase == 0 && everyFew(20)) {
            tap(SDL_SCANCODE_F5);
            phase = 1;
        } else if (phase == 1 && everyFew(20)) {
            tap(SDL_SCANCODE_SPACE);
            phase = 2;
        }
        break;
    case TutorialStep::Pitch:
        if (phase == 0 && sim_.heightAboveGround() > 500.0) {
            press(SDL_SCANCODE_S);
            mark = sim_.time();
            phase = 1;
        } else if (phase == 1 && sim_.time() - mark > 0.8) {
            release();
            phase = 2;
        }
        break;
    case TutorialStep::Prograde:
        if (t > 6.0 && everyFew(20)) tap(SDL_SCANCODE_1);
        break;
    case TutorialStep::Cutoff:
        if (el.apoapsis - b.radius > 50000.0 && everyFew(10)) tap(SDL_SCANCODE_X);
        if (sim_.vessel().fuel(sim_.vessel().activeStage()) <= 0.0 && everyFew(30)) {   // pusty stopień: odrzucić i dalej
            tap(SDL_SCANCODE_SPACE);
            phase = 1;
        } else if (phase == 1 && everyFew(30)) {
            tap(SDL_SCANCODE_Z);
            phase = 0;
        }
        break;
    case TutorialStep::Coast:
        if (phase < 2 && everyFew(30)) {   // x2, x4
            tap(SDL_SCANCODE_PERIOD);
            ++phase;
        }
        break;
    case TutorialStep::Plan:
        // Mapa jak gracz (M), a guzik "Okrąg w Ap" - kliknięciem myszy w jego miejsce na ekranie.
        if (phase == 0 && everyFew(20)) {
            if (sim_.warpIndex() > 0) tap(SDL_SCANCODE_COMMA);   // najpierw z powrotem x1
            else {
                tap(SDL_SCANCODE_M);
                phase = 1;
            }
        } else if (phase == 1 && map_ && everyFew(20)) {
            const float u = ui_;
            pushMouseMove(24 * u + 49 * u, screenH_ - 446 * u + 36 * u + 14 * u);   // środek guzika (drawNodeEditor)
            phase = 2;
        } else if (phase == 2 && everyFew(10)) {
            pushMouseButton(true);
            phase = 3;
        } else if (phase == 3 && everyFew(5)) {
            pushMouseButton(false);
            phase = 1;
        }
        break;
    case TutorialStep::Point:
        if (phase == 0 && everyFew(20)) {
            if (map_) tap(SDL_SCANCODE_M);
            phase = 1;
        } else if (phase == 1 && everyFew(20)) {
            tap(SDL_SCANCODE_7);
        }
        break;
    case TutorialStep::Burn: {
        const double toBurn = sim_.nodeBurnStart() - sim_.time();
        if (toBurn > 120.0 && sim_.warp() < 50.0 && everyFew(15)) tap(SDL_SCANCODE_PERIOD);   // gra sama zwolni przed manewrem
        if (toBurn <= 0.0 && everyFew(5)) tap(SDL_SCANCODE_Z);
        break;
    }
    case TutorialStep::Trim: {
        const double left = sim_.nodes.empty() ? 0.0 : length(sim_.nodeRemaining());
        if (left < 40.0 && sim_.controls.throttle > 0.3) press(SDL_SCANCODE_LCTRL);
        else if (held == SDL_SCANCODE_LCTRL) release();
        if ((left < 1.0 || sim_.nodes.empty()) && everyFew(5)) tap(SDL_SCANCODE_X);
        break;
    }
    case TutorialStep::Done:
        if (phase == 0) {
            check("samouczek: statek na orbicie", el.closed() && el.periapsis > b.radius + b.atmosphere.height && !sim_.destroyed());
            LOG_INFO("[test] samouczek: Ap {:.1f} km, Pe {:.1f} km, zapas {:.0f} m/s, czas {:.0f} s", (el.apoapsis - b.radius) / 1000.0,
                     (el.periapsis - b.radius) / 1000.0, sim_.vessel().totalDeltaV(), sim_.time());
            for (const Objective& o : objectives_) check(o.text.c_str(), o.done);
            phase = 1;
            mark = sim_.time();
        } else if (phase == 1 && f % 120 == 0) {
            LOG_INFO("[test] koniec, błędów: {}", testErrors_);
            phase = 2;
            if (!engine3d::env::flag("SPACE_TEST_KEEP").value_or(false)) engine_.requestQuit();
        }
        return;
    }
    if (sim_.destroyed() || f > 60 * 60 * 10) {
        check("samouczek: przejście bez katastrofy i w czasie", false);
        LOG_INFO("[test] samouczek zatrzymany na kroku: {}", tutorialTitle(tutorialStep_));
        LOG_INFO("[test] koniec, błędów: {}", testErrors_);
        tutorialTest_ = false;
        if (!engine3d::env::flag("SPACE_TEST_KEEP").value_or(false)) engine_.requestQuit();
    }
}

} // namespace space
