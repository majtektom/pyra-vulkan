// HUD lotu: przyrządy, paliwo, orbita, cele, komunikaty, pomoc; przyciski w trybie natychmiastowym.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/space_app.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"
#include "sim/lagrange.h"

namespace space {

using namespace engine3d;

namespace {
const Color kText{0.92f, 0.95f, 1.0f, 1.0f}, kDim{0.62f, 0.69f, 0.78f, 1.0f}, kCyan{0.40f, 0.86f, 1.0f, 1.0f}, kGreen{0.45f, 1.0f, 0.55f, 1.0f},
    kAmber{1.0f, 0.78f, 0.30f, 1.0f}, kRed{1.0f, 0.38f, 0.30f, 1.0f}, kPanel{0.004f, 0.008f, 0.016f, 0.66f}, kEdge{0.25f, 0.42f, 0.58f, 0.55f};
} // namespace

// Liczby z jednostką: metry, kilometry, tysiące km.
std::string formatDistance(double m) {
    char b[48];
    const double a = std::abs(m);
    if (!std::isfinite(m)) return "-";
    if (a < 10000.0) std::snprintf(b, sizeof(b), "%.0f m", m);
    else if (a < 1.0e6) std::snprintf(b, sizeof(b), "%.1f km", m / 1000.0);
    else if (a < 1.0e8) std::snprintf(b, sizeof(b), "%.0f km", m / 1000.0);
    else std::snprintf(b, sizeof(b), "%.2f mln km", m / 1.0e9);
    return b;
}

// Czas jako tekst: "mm:ss", "h:mm:ss" albo "Nd hh:mm:ss" (dni przy długich przelotach); nieskończoność -> "-".
std::string formatTime(double s) {
    if (!std::isfinite(s)) return "-";
    char b[48];
    const char* sign = s < 0.0 ? "-" : "";
    long t = static_cast<long>(std::abs(s));
    const long d = t / 86400, h = t % 86400 / 3600, m = t % 3600 / 60, sec = t % 60;
    if (d > 0) std::snprintf(b, sizeof(b), "%s%ldd %02ld:%02ld:%02ld", sign, d, h, m, sec);
    else if (h > 0) std::snprintf(b, sizeof(b), "%s%ld:%02ld:%02ld", sign, h, m, sec);
    else std::snprintf(b, sizeof(b), "%s%02ld:%02ld", sign, m, sec);
    return b;
}

// Czas pracy silnika: krótkie zapłony (korekty po ułamku m/s trwają ułamek sekundy) z dziesiątymi częściami sekundy - w formacie
// mm:ss wyglądałyby jak "00:00", czyli jakby nie było czego palić.
std::string formatBurnTime(double s) {
    if (!std::isfinite(s) || s >= 10.0) return formatTime(s);
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f s", std::max(0.0, s));
    return b;
}

// Lista klawiszy i ich działania - jedna tabela dla okna pomocy (F1) i menu "Sterowanie".
const std::vector<ControlHelp>& controlsList() {
    static const std::vector<ControlHelp> list = {
        {"W / S, A / D, Q / E", "pochylenie, odchylenie, obrót statku"},
        {"Shift / Ctrl", "ciąg więcej / mniej"},
        {"Z / X", "pełny ciąg / silnik stop"},
        {"Spacja", "zapłon na wyrzutni, potem odrzucenie stopnia"},
        {"T", "stabilizacja: utrzymuj / wyłącz"},
        {"1 / 2", "dziób: zgodnie z lotem / przeciwnie do lotu"},
        {"3 / 4 / 5 / 6", "dziób: w górę orbity, w dół, od planety, do planety"},
        {"7 / 8 / 9", "dziób: na manewr, na cel, pionowo (też guziki nad kulą)"},
        {"U / V", "rozłącz (stopień 2 zostaje na orbicie) / tryb cumowania: stery przesuwają"},
        {"B / 0 / Y", "prędkość względem stopnia / oś złącza / autopilot cumowania"},
        {"Mapa: Nachylenie", "\"Zmień i\" - zmiana płaszczyzny w węźle; L startuje z tym nachyleniem"},
        {"G / P", "nogi lądownika / spadochron (lądownik)"},
        {"Wejście w atmosferę", "dnem do przodu (2) - osłona termiczna; dziobem poszycie grzeje się ok. 2,4 razy mocniej"},
        {"M", "mapa; klik w tor - nowy manewr (też za innymi), klik w znacznik - wybór, < > w panelu"},
        {", / .", "czas wolniej / szybciej"},
        {"Tab", "zmiana celu podróży"},
        {"O", "zaplanuj przelot do celu (węzeł manewru); w misji L1 - do punktu, przy nim - korekta"},
        {"Mapa: Asysta", "przelot na planetę obok księżyca albo innej planety (Iskra - Żar, Szron - Grom)"},
        {"N", "autopilot: wykonaj manewry (po kolei)"},
        {"L / K", "autopilot: start na orbitę / lądowanie (celuje w bazę - żółte kółko)"},
        {"J", "autopilot: cała misja (w misji L1 - lot do punktu i utrzymanie)"},
        {"F5 / F9", "zapis lotu (także na dysk) / wczytanie"},
        {"Mysz (przeciąganie)", "obrót kamery i mapy; kółko - odległość; środkowy - przesuwa mapę"},
        {"Strzałki, PgUp / PgDn", "to samo klawiaturą: obrót, odległość"},
        {"C", "kamera przy planecie / przypięta do statku"},
        {"F2 / F3 / H", "ukryj HUD / debuger fizyki / pomoc (na padzie View + Menu - układ pada)"},
        {"R / Esc", "nowy lot z wyrzutni / menu"},
    };
    return list;
}

// --- Pomocnicze ---

void SpaceApp::text(const std::string& s, float x, float y, float size, const Color& c) { gui_->addOverlayText(s, x, y, size * ui_ / 32.0f, c, 0.4f); }
float SpaceApp::textWidth(const std::string& s, float size) const { return gui_->measureText(s, size * ui_ / 32.0f); }
void SpaceApp::textCentered(const std::string& s, float cx, float y, float size, const Color& c) { text(s, cx - textWidth(s, size) * 0.5f, y, size, c); }
void SpaceApp::textRight(const std::string& s, float x, float y, float size, const Color& c) { text(s, x - textWidth(s, size), y, size, c); }

// Tło panelu HUD: półprzezroczysty prostokąt z jasną kreską u góry i słabszą u dołu.
void SpaceApp::panel(float x, float y, float w, float h) {
    shapes_->rect(x, y, w, h, kPanel);
    shapes_->line(x, y, x + w, y, 1.4f, kEdge);
    shapes_->line(x, y + h, x + w, y + h, 1.0f, {kEdge[0], kEdge[1], kEdge[2], 0.25f});
}

// Przycisk HUD w trybie "immediate": rysuje się co klatkę i zwraca true w klatce kliknięcia. repeat = przytrzymany
// przycisk powtarza akcję (najpierw pauza 0,35 s, potem co 0,05 s) - wygodne dla "+"/"-" w edytorze zapłonu. Powtarza tylko
// guzik, na którym zaczęło się wciśnięcie: kursor, który przeciąga uchwyt manewru nad panel, nie może uruchomić guzika pod sobą.
bool SpaceApp::button(float x, float y, float w, float h, const std::string& label, bool active, bool repeat) {
    const InputSnapshot& in = engine_.input();
    const float mx = static_cast<float>(in.mouseX), my = static_cast<float>(in.mouseY);
    const auto inside = [&](float px, float py) { return px >= x && px <= x + w && py >= y && py <= y + h; };
    const bool hover = inside(mx, my);
    if (hover) mouseOverUi_ = true;
    const Color bg = active ? Color{0.02f, 0.18f, 0.30f, 0.94f} : hover ? Color{0.03f, 0.09f, 0.16f, 0.95f} : Color{0.008f, 0.018f, 0.034f, 0.90f};
    shapes_->rect(x, y, w, h, bg);
    shapes_->line(x, y, x + w, y, 1.0f, kEdge);
    shapes_->line(x, y + h, x + w, y + h, 1.0f, kEdge);
    textCentered(label, x + w * 0.5f, y + h * 0.5f + 5.5f * ui_, 16.0f, hover ? Color{1, 1, 1, 1} : kText);
    if (!hover) return false;
    if (mouseClicked_) {
        repeatTimer_ = 0.35f;
        return true;
    }
    if (repeat && engine_.mouseDown(0) && inside(pressX_, pressY_) && repeatTimer_ <= 0.0f) {
        repeatTimer_ = 0.05f;
        return true;
    }
    return false;
}

// --- Rysowanie ---

void SpaceApp::drawHud() {
    if (mode_ == Mode::Menu) {
        const float cx = screenW_ * 0.5f;
        textCentered("SZLAK ORBITALNY", cx, screenH_ * 0.11f, 62.0f, {1.0f, 0.97f, 0.9f, 1.0f});
        textCentered("z Modrej na Rdzę i Żar, a z asystą - na Iskrę i Szron", cx, screenH_ * 0.11f + 40.0f * ui_, 24.0f, kCyan);
        return;
    }
    if (map_) drawMap();
    if (showHud_ || map_) drawFlightHud();
    const float tutorialBottom = drawTutorial();
    tutorialBottom_ = map_ ? 0.0f : tutorialBottom;
    drawMessages();
    if (showHelp_) drawHelp();
}

// Cały HUD lotu: czas i przyspieszenie, orbita i prędkość, zapas Δv, cel (odległość, zbliżenie), zaplanowany zapłon,
// zaparkowany stopień, nagrzewanie (poszycie, osłona), paliwo, kula nawigacyjna, cele misji i raport lądowania.
void SpaceApp::drawFlightHud() {
    const float u = ui_;
    const OrbitState s = sim_.state();
    const OrbitElements el = computeElements(s, sim_.ref().mu);
    char b[160];

    // --- Góra: czas i przyspieszenie ---
    panel(12 * u, 12 * u, 250 * u, 66 * u);
    text("T+ " + formatTime(sim_.time()), 24 * u, 36 * u, 22.0f, kText);
    const auto& rates = FlightSim::warpRates();
    for (int i = 0; i < static_cast<int>(rates.size()); ++i) {   // "strzałki" przyspieszenia
        const float x = (24 + 15.0f * static_cast<float>(i)) * u, y = 50 * u;
        const bool on = i <= sim_.warpIndex();
        const Color c = on ? (rates[static_cast<size_t>(i)] > 4.0 ? kAmber : kGreen) : Color{0.3f, 0.36f, 0.44f, 0.8f};
        shapes_->triangle({x, y}, {x + 11 * u, y + 7 * u}, {x, y + 14 * u}, c);
    }
    std::snprintf(b, sizeof(b), "x%.0f", sim_.warp());
    textRight(b, 252 * u, 64 * u, 19.0f, sim_.warp() > 1.0 ? kAmber : kDim);

    // --- Lewa: lot ---
    float y = 96 * u;
    panel(12 * u, y, 250 * u, 190 * u);
    auto row = [&](const char* name, const std::string& value, const Color& c = {0.92f, 0.95f, 1.0f, 1.0f}) {
        y += 24 * u;
        text(name, 24 * u, y, 17.0f, {0.62f, 0.69f, 0.78f, 1.0f});
        textRight(value, 252 * u, y, 19.0f, c);
    };
    const double hag = sim_.heightAboveGround();
    row(sim_.ref().name.c_str(), sim_.landed() ? "na powierzchni" : sim_.mode() == MotionMode::Surface ? "przy powierzchni" : sim_.onRails() ? "lot (czas)" : "lot", kCyan);
    row("Wysokość", formatDistance(sim_.altitude()));
    row("Nad terenem", formatDistance(hag), hag < 300.0 && sim_.verticalSpeed() < -15.0 ? kRed : kText);
    std::snprintf(b, sizeof(b), "%.1f m/s", length(s.v));
    row("Prędkość", b);
    std::snprintf(b, sizeof(b), "%+.1f m/s", sim_.verticalSpeed());
    row("Pionowa", b, sim_.verticalSpeed() < -8.0 && hag < 100.0 ? kRed : kText);
    std::snprintf(b, sizeof(b), "%.1f m/s", sim_.horizontalSpeed());
    row("Pozioma", b);
    std::snprintf(b, sizeof(b), "%.1f g   q %.1f kPa", sim_.gForce(), sim_.dynamicPressure() / 1000.0);
    row("Przeciążenie", b, sim_.gForce() > 5.0 ? kAmber : kText);

    // --- Lewa: orbita ---
    y = 300 * u;
    panel(12 * u, y, 250 * u, 142 * u);
    const double R = sim_.ref().radius;
    const bool crash = el.periapsis < R;
    row("Apocentrum", el.closed() ? formatDistance(el.apoapsis - R) : "ucieczka", el.closed() ? kText : kAmber);
    row("  za", el.closed() ? formatTime(el.timeToApoapsis) : "-", kDim);
    row("Perycentrum", crash ? "pod ziemią" : formatDistance(el.periapsis - R), crash ? kRed : el.periapsis - R < sim_.ref().atmosphere.height ? kAmber : kGreen);
    row("  za", formatTime(el.timeToPeriapsis), kDim);
    std::snprintf(b, sizeof(b), "e %.3f   i %.1f°", el.e, el.inclination * 180.0 / kPi);
    row("Orbita", b, kDim);

    const Vessel& v = sim_.vessel();
    // --- Prawa: stopnie i zapas prędkości ---
    const float px = screenW_ - 262 * u;
    float py = 12 * u;
    panel(px, py, 250 * u, (61 + 46 * static_cast<float>(kStageCount - v.activeStage())) * u);
    py += 26 * u;
    std::snprintf(b, sizeof(b), "%.0f m/s", v.totalDeltaV());
    text("Zapas zmiany prędkości", px + 12 * u, py, 16.0f, kDim);
    textRight(b, px + 240 * u, py, 19.0f, kText);
    for (int i = kStageCount - 1; i >= v.activeStage(); --i) {
        py += 46 * u;
        const bool active = i == v.activeStage();
        const float f = static_cast<float>(v.fuelFraction(i));
        text(v.def(i).name, px + 12 * u, py - 14 * u, 17.0f, active ? kGreen : kDim);
        std::snprintf(b, sizeof(b), "%.0f m/s", v.stageDeltaV(i, 0.0));
        textRight(b, px + 240 * u, py - 14 * u, 17.0f, active ? kText : kDim);
        shapes_->rect(px + 12 * u, py - 6 * u, 228 * u, 9 * u, {0.02f, 0.03f, 0.05f, 0.85f});
        shapes_->rect(px + 12 * u, py - 6 * u, 228 * u * f, 9 * u, active ? (f < 0.1f ? kRed : kCyan) : Color{0.3f, 0.45f, 0.55f, 0.9f});
    }
    const double full = v.availableThrust(sim_.pressure());
    py += 26 * u;
    if (full > 0.0) {
        const double g = sim_.ref().mu / lengthSq(s.r);
        std::snprintf(b, sizeof(b), "masa %.1f t   ciąg/ciężar %.2f", v.mass() / 1000.0, full / (v.mass() * g));
        text(b, px + 12 * u, py - 2 * u, 15.0f, kDim);
    }

    // --- Prawa: cel i manewr ---
    py += 16 * u;
    const CelestialBody& t = sim_.system().body(sim_.targetBody);
    const bool hasNode = !sim_.nodes.empty();
    panel(px, py, 250 * u, (hasNode ? 168 : 74) * u);
    float rightBottom = py + (hasNode ? 168.0f : 74.0f) * u;   // dół prawej kolumny (panel nagrzewania pod nią)
    py += 24 * u;
    text("Cel [Tab]", px + 12 * u, py, 16.0f, kDim);
    textRight(t.name, px + 240 * u, py, 20.0f, {t.color.x, t.color.y, t.color.z, 1.0f});
    py += 22 * u;
    if (sim_.refBody() != sim_.targetBody) {
        const OrbitState a = sim_.system().absoluteState(sim_.refBody(), sim_.time()), o = sim_.system().absoluteState(sim_.targetBody, sim_.time());
        text("Odległość", px + 12 * u, py, 16.0f, kDim);
        textRight(formatDistance(length(a.r + s.r - o.r) - t.radius), px + 240 * u, py, 17.0f, kText);
        py += 21 * u;
        if (approach_.valid && approach_.distance < t.orbitRadius * 0.5) {
            text("Zbliżenie", px + 12 * u, py, 16.0f, kDim);
            const bool hit = approach_.distance < t.soi;
            textRight(approach_.distance < t.radius ? std::string("kurs na zderzenie") : formatDistance(approach_.distance - t.radius), px + 240 * u, py, 17.0f, approach_.distance < t.radius ? kRed : hit ? kGreen : kAmber);
        } else if (!hasNode) {
            text("O - zaplanuj przelot", px + 12 * u, py, 16.0f, kDim);
        }
    } else {
        text("Jesteś w strefie wpływu celu", px + 12 * u, py, 16.0f, kGreen);
        py += 21 * u;
    }
    if (hasNode) {
        py += 30 * u;
        const double left = length(sim_.nodeRemaining()), total = std::max(1.0, length(sim_.nodes.front().dv));
        text(sim_.nodes.size() > 1 ? "MANEWR 1 z " + std::to_string(sim_.nodes.size()) : std::string("MANEWR"), px + 12 * u, py, 17.0f, kCyan);
        std::snprintf(b, sizeof(b), "%.1f m/s", left);
        textRight(b, px + 240 * u, py, 19.0f, kCyan);
        shapes_->rect(px + 12 * u, py + 7 * u, 228 * u, 9 * u, {0.02f, 0.03f, 0.05f, 0.85f});
        shapes_->rect(px + 12 * u, py + 7 * u, 228 * u * static_cast<float>(std::min(1.0, left / total)), 9 * u, kCyan);
        py += 38 * u;
        const double toBurn = sim_.nodeBurnStart() - sim_.time();
        text(toBurn > 0.0 ? "Zapłon za" : "ZAPŁON!", px + 12 * u, py, 16.0f, toBurn > 0.0 ? kDim : kAmber);
        textRight(formatTime(toBurn), px + 240 * u, py, 18.0f, toBurn < 30.0 ? kAmber : kText);
        py += 21 * u;
        text("Czas pracy silnika", px + 12 * u, py, 16.0f, kDim);
        textRight(formatBurnTime(v.burnTime(left)), px + 240 * u, py, 17.0f, kText);
    }

    // --- Czekający stopień ---
    if (sim_.parkedHere()) {
        py += (hasNode ? 46.0f : 34.0f) * u;
        panel(px, py, 250 * u, 98 * u);
        rightBottom = py + 98 * u;
        const OrbitState ps = sim_.parkedState();
        const bool lander = v.activeStage() == kLanderStage;
        text("STOPIEŃ 2 NA ORBICIE", px + 12 * u, py + 22 * u, 16.0f, kCyan);
        text("Odległość", px + 12 * u, py + 44 * u, 16.0f, kDim);
        textRight(formatDistance(length(ps.r - s.r)), px + 240 * u, py + 44 * u, 17.0f, kText);
        text("Prędkość wzgl.", px + 12 * u, py + 65 * u, 16.0f, kDim);
        std::snprintf(b, sizeof(b), "%.1f m/s", length(ps.v - s.v));
        textRight(b, px + 240 * u, py + 65 * u, 17.0f, kText);
        text("Spotkanie", px + 12 * u, py + 86 * u, 16.0f, kDim);
        if (lander && stageApproach_.valid && !sim_.landed()) {
            textRight(formatDistance(stageApproach_.distance) + " za " + formatTime(stageApproach_.time - sim_.time()), px + 240 * u, py + 86 * u, 15.0f,
                      stageApproach_.distance < 3000.0 ? kGreen : kAmber);
        } else {
            textRight("-", px + 240 * u, py + 86 * u, 15.0f, kDim);
        }
    }

    // --- Prawa: nagrzewanie (tylko gdy poszycie jest ciepłe albo osłona zużyta) ---
    const HeatState& heat = sim_.heat();
    if (heat.hottest() > 400.0 || heat.shield < 1.0) {
        const float hy = rightBottom + 12 * u;
        panel(px, hy, 250 * u, 100 * u);
        const float frac = static_cast<float>(std::clamp(heatFraction(heat), 0.0, 1.0));
        const Color hot = frac > heat::kWarnFraction ? kRed : frac > 0.5f ? kAmber : kGreen;
        text("Poszycie", px + 12 * u, hy + 24 * u, 16.0f, kDim);
        std::snprintf(b, sizeof(b), "%.0f K / %.0f K", heat.hottest(), heat::kHullLimit);
        textRight(b, px + 240 * u, hy + 24 * u, 19.0f, hot);
        shapes_->rect(px + 12 * u, hy + 32 * u, 228 * u, 9 * u, {0.02f, 0.03f, 0.05f, 0.85f});
        shapes_->rect(px + 12 * u, hy + 32 * u, 228 * u * frac, 9 * u, hot);
        std::snprintf(b, sizeof(b), "dno %.0f K   dziób %.0f K", heat.bottom, heat.nose);
        text(b, px + 12 * u, hy + 62 * u, 15.0f, kDim);
        text("Osłona dna", px + 12 * u, hy + 86 * u, 16.0f, kDim);
        std::snprintf(b, sizeof(b), "%.0f%%", heat.shield * 100.0);
        textRight(b, px + 240 * u, hy + 86 * u, 18.0f, heat.shield < 0.25 ? kRed : heat.shield < 0.6 ? kAmber : kText);
    }

    // --- Autopilot i ostrzeżenia na dole ekranu ---
    const float mid = screenW_ * 0.5f;
    float my = screenH_ - 24 * u;
    const float fuel = static_cast<float>(v.fuelFraction(v.activeStage()));
    if (autopilot_.active()) {
        textCentered("AUTOPILOT: " + autopilot_.status(), mid, my, 20.0f, kGreen);
    } else if (!sim_.launched()) {
        textCentered("Spacja - zapłon     Z - pełny ciąg     L - autopilot startu     J - cała misja", mid, my, 19.0f, kAmber);
    } else if (sim_.destroyed()) {
        textCentered("STATEK ZNISZCZONY     F9 - wczytaj zapis     R - nowy lot", mid, my, 22.0f, kRed);
    } else if (fuel <= 0.0f && v.activeStage() < kLanderStage) {
        textCentered("Brak paliwa - Spacja odrzuca stopień", mid, my, 20.0f, kAmber);
    } else if (sim_.landed() && sim_.targetBody != sim_.refBody()) {
        textCentered("Tab - cel podróży     Z - start     L - autopilot startu     J - lot do celu z lądowaniem", mid, my, 18.0f, kAmber);
    }

    // --- Prawy dół: sztuczny horyzont, przepustnica, paliwo (także na mapie - widać położenie statku) ---
    const float r = 92.0f * u, cx = screenW_ - r - 100.0f * u, cy = screenH_ - r - 34.0f * u;
    drawNavball(cx, cy, r);
    drawSasButtons(cx, cy - r - 70.0f * u);
    // Przepustnica (łuk z lewej).
    const float th = static_cast<float>(sim_.controls.throttle);
    shapes_->arc(cx, cy, r + 17 * u, PI * 0.72f, PI * 1.28f, 9 * u, {0.02f, 0.03f, 0.05f, 0.85f});
    if (th > 0.0f) shapes_->arc(cx, cy, r + 17 * u, PI * 0.72f, PI * (0.72f + 0.56f * th), 9 * u, sim_.currentThrust() > 0.0 ? kGreen : kAmber);
    std::snprintf(b, sizeof(b), "%.0f%%", th * 100.0f);
    textRight(b, cx - r - 30 * u, cy + 6 * u, 19.0f, kText);
    textRight("CIĄG", cx - r - 30 * u, cy - 16 * u, 15.0f, kDim);
    // Paliwo stopnia (łuk z prawej).
    shapes_->arc(cx, cy, r + 17 * u, -PI * 0.28f, PI * 0.28f, 9 * u, {0.02f, 0.03f, 0.05f, 0.85f});
    shapes_->arc(cx, cy, r + 17 * u, PI * 0.28f, PI * (0.28f - 0.56f * fuel), 9 * u, fuel < 0.1f ? kRed : kCyan);
    std::snprintf(b, sizeof(b), "%.0f%%", fuel * 100.0f);
    text(b, cx + r + 30 * u, cy + 6 * u, 19.0f, fuel < 0.1f ? kRed : kText);
    text("PALIWO", cx + r + 30 * u, cy - 16 * u, 15.0f, kDim);
    const std::string sas = sim_.controls.useDirection ? "autopilot" : sasModeName(sim_.controls.sas);
    textCentered("SAS: " + sas, cx, screenH_ - 9 * u, 16.0f, sim_.controls.sas == SasMode::Off ? kAmber : kGreen);

    if (dockingMode_) textCentered("TRYB CUMOWANIA", cx, cy - r - 38 * u, 16.0f, kAmber);
    if (sim_.controls.relative && sim_.parkedHere()) textCentered("względem stopnia 2", cx, cy - r - 22 * u, 15.0f, kCyan);

    if (map_) return;
    drawDocking();
    drawBrakeGauge();
    drawLandingReport();
    drawObjectives(12 * u, 456 * u);
    drawBodyLabels();
    drawBaseMarker();
}

// Wskaźnik hamowania: gdzie statek się zatrzyma, jeśli TERAZ zapali silnik na pełny ciąg przeciwnie do lotu. Przy ręcznym lądowaniu
// zastępuje tabelę prędkości: hamuj, zanim liczba spadnie poniżej kilkuset metrów.
void SpaceApp::drawBrakeGauge() {
    const CelestialBody& body = sim_.ref();
    const OrbitElements el = computeElements(sim_.state(), body.mu);
    const double ground = sim_.heightAboveGround();
    const bool falling = !sim_.landed() && !sim_.destroyed() && body.terrain != TerrainKind::None && sim_.verticalSpeed() < -2.0 &&
                         ground < 40000.0 && ground > 2.0 && el.periapsis < body.radius + body.maxTerrain && !sim_.vessel().chuteDeployed;
    if (!falling) {
        brakeShown_ = false;
        return;
    }
    if (clock_ - brakeTimer_ > 0.15f || !brakeShown_) {   // kilka razy na sekundę wystarczy
        brakeTimer_ = clock_;
        brake_ = sim_.predictBrake(false, 1.0, true);
        brakeShown_ = true;
    }
    // Ile od bazy wypadnie miejsce zatrzymania - przy lądowaniu precyzyjnym (do 30 km od lądowiska).
    const double toBase = brake_.stops ? sim_.baseDistance(brake_.stopDir) : 1e30;
    const bool nearBase = toBase < 30000.0;
    const float u = ui_, w = 420 * u, h = (nearBase ? 72 : 52) * u, x = screenW_ * 0.5f - w * 0.5f, y = screenH_ - h - 52 * u;
    panel(x, y, w, h);
    if (nearBase) {
        const Color bc = toBase < kGoldDistance ? kGreen : toBase < kSilverDistance ? kCyan : toBase < kBronzeDistance ? kAmber : kDim;
        // Przed czy za bazą: rzut przesunięcia (miejsce zatrzymania - baza) na kierunek lotu w poziomie.
        const DVec3 base = sim_.terrain(sim_.refBody()).baseDir();
        const DVec3 flat = rejectFrom(sim_.state().v, sim_.up());
        const double along = length(flat) > 0.5 ? dot(normalize(brake_.stopDir) - base, normalize(flat)) : 0.0;
        const char* where = toBase < kGoldDistance ? " od bazy" : along < 0.0 ? " przed bazą" : " za bazą";
        textCentered("Stop " + formatDistance(toBase) + where, x + w * 0.5f, y + h - 10 * u, 15.0f, bc);
    }
    char b[128];
    Color c = kGreen;
    if (!brake_.stops) {
        std::snprintf(b, sizeof(b), "Nie zdążysz wyhamować - uderzenie z %.0f m/s", brake_.impactSpeed);
        c = kRed;
    } else {
        std::snprintf(b, sizeof(b), "Pełne hamowanie: stop %s nad terenem, %.0f s", formatDistance(brake_.height).c_str(), brake_.time);
        c = brake_.height < 150.0 ? kRed : brake_.height < 600.0 ? kAmber : kGreen;
    }
    textCentered(b, x + w * 0.5f, y + 21 * u, 16.0f, c);
    // Pasek: 0-3 km nad terenem, kreska na 300 m (dobry moment na pełny ciąg).
    const float bx = x + 14 * u, bw = w - 28 * u, by = y + 32 * u;
    const float frac = brake_.stops ? static_cast<float>(std::clamp(brake_.height / 3000.0, 0.0, 1.0)) : 0.0f;
    shapes_->rect(bx, by, bw, 8 * u, {0.02f, 0.03f, 0.05f, 0.85f});
    shapes_->rect(bx, by, bw * frac, 8 * u, c);
    shapes_->line(bx + bw * 0.1f, by - 2 * u, bx + bw * 0.1f, by + 10 * u, 1.5f, kText);
    if (sim_.vessel().activeStage() < kLanderStage && ground < 4000.0) {
        textCentered("Stopień 2 nie ma nóg - odrzuć go (Spacja) przed przyziemieniem", x + w * 0.5f, y - 8 * u, 15.0f, kAmber);
    } else if ((!brake_.stops || brake_.height < 300.0) && sim_.currentThrust() <= 0.0) {
        textCentered("HAMUJ!", x + w * 0.5f, y - 8 * u, 20.0f, std::fmod(clock_, 0.5f) < 0.25f ? kRed : kAmber);
    }
}

// Przyrządy cumowania (bliżej niż 1,5 km): celownik widziany wzdłuż osi złącza - gdzie w bok od osi jest dół lądownika - i liczby.
void SpaceApp::drawDocking() {
    const DockInfo d = sim_.dockInfo();
    if (!d.valid || d.distance > 1500.0) return;
    const float u = ui_, w = 330 * u, h = 150 * u, x = screenW_ * 0.5f - w * 0.5f, y = screenH_ - h - 52 * u;
    panel(x, y, w, h);
    const float cx = x + 75 * u, cy = y + 78 * u, rad = 58 * u;
    shapes_->circle(cx, cy, rad, 1.4f, kDim, 48);
    shapes_->circle(cx, cy, rad * 0.5f, 1.0f, {kDim[0], kDim[1], kDim[2], 0.5f}, 40);
    shapes_->line(cx - rad, cy, cx + rad, cy, 1.0f, {kDim[0], kDim[1], kDim[2], 0.5f});
    shapes_->line(cx, cy - rad, cx, cy + rad, 1.0f, {kDim[0], kDim[1], kDim[2], 0.5f});
    // Kierunki na celowniku jak na kuli: x statku w prawo, z w górę. Krzyżyk = oś złącza, skala logarytmiczna (cały krąg: 100 m).
    const Quaternion inv = conjugate(sim_.physics().body(sim_.shipBody()).orientation);
    const Vec3 off = rotateVector(inv, toFloat(d.lateral * -1.0)), vel = rotateVector(inv, toFloat(d.velocity));
    const float len = std::hypot(off.x, off.z);
    const bool good = len < 0.3f && d.angle < FlightSim::kDockAngle;
    const float k = len > 1e-4f ? rad * std::min(1.0f, std::log10(1.0f + len * 9.0f) / std::log10(901.0f)) / len : 0.0f;
    const float tx = cx + off.x * k, ty = cy - off.z * k;
    const Color mark = good ? kGreen : kAmber;
    shapes_->circle(tx, ty, 9 * u, 2.0f, mark, 24);
    shapes_->line(tx - 13 * u, ty, tx + 13 * u, ty, 1.6f, mark);
    shapes_->line(tx, ty - 13 * u, tx, ty + 13 * u, 1.6f, mark);
    // Prędkość w bok: kreska od środka (1 m/s = połowa kręgu).
    const float vk = rad * 0.5f;
    shapes_->line(cx, cy, cx + std::clamp(vel.x * vk, -rad, rad), cy - std::clamp(vel.z * vk, -rad, rad), 2.2f, kCyan);
    shapes_->disk(cx, cy, 2.5f * u, kText, 12);
    char b[96];
    float ty2 = y + 24 * u;
    const float tx2 = x + 150 * u;
    text("CUMOWANIE", tx2, ty2, 16.0f, kCyan);
    const auto line = [&](const char* name, const std::string& value, const Color& c) {
        ty2 += 22 * u;
        text(name, tx2, ty2, 15.0f, kDim);
        textRight(value, x + w - 12 * u, ty2, 16.0f, c);
    };
    std::snprintf(b, sizeof(b), "%.1f m", d.gap);
    line("Wzdłuż osi", b, d.gap < 0.0 ? kRed : kText);
    std::snprintf(b, sizeof(b), "%.2f m", length(d.lateral));
    line("W bok", b, length(d.lateral) < 0.3 ? kGreen : kAmber);
    std::snprintf(b, sizeof(b), "%.1f°", d.angle);
    line("Odchylenie", b, d.angle < FlightSim::kDockAngle ? kGreen : kAmber);
    std::snprintf(b, sizeof(b), "%+.2f m/s", d.closing);
    line("Zbliżanie", b, d.closing > FlightSim::kDockSpeed && d.gap < 5.0 ? kRed : kText);
    if (sim_.vessel().legsDeployed) line("Schowaj nogi (G)", "", kRed);
    else line(dockingMode_ ? "Tryb cumowania (V)" : "V - tryb cumowania", "", dockingMode_ ? kGreen : kAmber);
}

// Gdzie są planety: kółko z nazwą w kierunku każdego ciała, o ile nie zasłania go to, przy którym leci statek.
void SpaceApp::drawBodyLabels() {
    const SolarSystem& sys = sim_.system();
    const DVec3 me = sys.absoluteState(sim_.refBody(), view_.time).r + view_.eyeBody;
    // Stopień czekający na orbicie: romb z odległością.
    if (sim_.parkedHere()) {
        const DVec3 to = sim_.parkedRenderPosition() - view_.eyeBody;   // ta sama chwila co kamera - inaczej napis skacze
        const Vec3 f = toFloat(normalize(to));
        const float z = dot(f, view_.forward), ty = std::tan(view_.fovY * 0.5f);
        const double along = dot(view_.eyeBody, normalize(to)), off2 = lengthSq(view_.eyeBody) - along * along;
        const bool hidden = along < 0.0 && off2 < sim_.ref().radius * sim_.ref().radius && length(to) > -along;
        if (z > 0.05f && !hidden && length(to) > 25.0) {
            const float x = screenW_ * 0.5f * (1.0f + dot(f, view_.right) / (z * ty * view_.aspect)), y = screenH_ * 0.5f * (1.0f - dot(f, view_.up) / (z * ty));
            const Color c{0.80f, 0.70f, 1.0f, 0.9f};
            const float m = 9.0f * ui_;
            shapes_->line(x - m, y, x, y - m, 1.6f, c);
            shapes_->line(x, y - m, x + m, y, 1.6f, c);
            shapes_->line(x + m, y, x, y + m, 1.6f, c);
            shapes_->line(x, y + m, x - m, y, 1.6f, c);
            textCentered("Stopień 2  " + formatDistance(length(sim_.parkedState().r - sim_.state().r)), x, y + m + 15 * ui_, 14.0f, c);
        }
    }
    const float tanY = std::tan(view_.fovY * 0.5f), tanX = tanY * view_.aspect;
    for (int i = 0; i < sys.count(); ++i) {
        if (i == sim_.refBody()) continue;
        const DVec3 to = sys.absoluteState(i, view_.time).r - me;
        const double dist = length(to);
        const DVec3 d = to / dist;
        const double b = dot(view_.eyeBody, d), c = lengthSq(view_.eyeBody) - b * b;   // najbliższe przejście promienia obok środka
        if (b < 0.0 && c < sim_.ref().radius * sim_.ref().radius) continue;
        const Vec3 f = toFloat(d);
        const float z = dot(f, view_.forward);
        if (z < 0.05f) continue;
        const float x = screenW_ * 0.5f * (1.0f + dot(f, view_.right) / (z * tanX)), y = screenH_ * 0.5f * (1.0f - dot(f, view_.up) / (z * tanY));
        if (x < 0.0f || x > screenW_ || y < 0.0f || y > screenH_) continue;
        const Vec3 col = sys.body(i).color;
        const float size = std::max(7.0f * ui_, static_cast<float>(sys.body(i).radius / dist) / tanY * screenH_ * 0.5f + 4.0f * ui_);
        const Color color{col.x, col.y, col.z, i == sim_.targetBody ? 0.95f : 0.6f};
        shapes_->circle(x, y, size, 1.4f, color, 28);
        textCentered(sys.body(i).name, x, y + size + 16 * ui_, 15.0f, color);
        textCentered(formatDistance(dist - sys.body(i).radius), x, y + size + 31 * ui_, 13.0f, {color[0], color[1], color[2], 0.55f});
    }
}

// Panel celów misji: lista z odhaczeniem wykonanych (w misji L1 dwa dodatkowe wiersze stanu).
void SpaceApp::drawObjectives(float x, float y) {
    const float u = ui_;
    const bool l1 = mission_ == MissionKind::Lagrange;
    panel(x, y, 250 * u, (34 + 23 * static_cast<float>(objectives_.size() + (l1 ? 2 : 0))) * u);
    text("CELE MISJI", x + 12 * u, y + 22 * u, 16.0f, kCyan);
    y += 24 * u;
    for (const Objective& o : objectives_) {
        y += 22 * u;
        const float bx = x + 18 * u, by = y - 6 * u;
        shapes_->circle(bx, by, 5.5f * u, 1.4f, o.done ? kGreen : kDim, 20);
        if (o.done) shapes_->disk(bx, by, 3.2f * u, kGreen, 14);
        text(o.text, x + 32 * u, y, 16.0f, o.done ? kGreen : kText);
    }
    // Misja L1: odległość i prędkość względem punktu oraz czas w nim (bez przerwy).
    if (l1 && !sim_.destroyed()) {
        const OrbitState rel = relativeToL1(sim_.system(), sim_.state(), sim_.refBody(), kMoon, sim_.time());
        const bool in = inL1();
        char line[96];
        std::snprintf(line, sizeof(line), "L1: %s, %.1f m/s", formatDistance(length(rel.r)).c_str(), length(rel.v));
        text(line, x + 32 * u, y += 24 * u, 16.0f, in ? kGreen : kText);
        std::snprintf(line, sizeof(line), "w punkcie: %.0f / %.0f s", in ? l1Hold_ : 0.0, kL1HoldTime);
        text(line, x + 32 * u, y += 22 * u, 16.0f, in ? kGreen : kDim);
    }
}

// Komunikaty pod panelem samouczka; ostatnią sekundę życia wygaszają się przez kanał alfa.
void SpaceApp::drawMessages() {
    float y = std::max(118 * ui_, tutorialBottom_ + 30 * ui_);   // pod panelem samouczka
    for (const HudMessage& m : messages_) {
        Color c = m.color;
        c[3] = std::clamp(m.time, 0.0f, 1.0f);
        textCentered(m.text, screenW_ * 0.5f, y, 23.0f, c);
        y += 28 * ui_;
    }
}

// Okno pomocy (F1) na środku ekranu - tabela z controlsList().
void SpaceApp::drawHelp() {
    static constexpr GamepadHelpRow kPadControls[] = {
        {"lewa gałka", "pochylenie (w przód - dziób w dół) i odchylenie"},
        {"LB / RB", "obrót statku"},
        {"RT / LT", "ciąg więcej / mniej"},
        {"A / B", "zapłon i odrzucenie stopnia / silnik stop"},
        {"X", "stabilizacja: utrzymuj / wyłącz"},
        {"krzyżak prawo / lewo", "dziób: zgodnie z lotem / przeciwnie"},
        {"krzyżak góra / dół", "czas szybciej / wolniej"},
        {"prawa gałka", "obrót kamery i mapy (View + RB / LB - odległość)"},
        {"wciśnięta lewa / prawa", "nogi lądownika / kamera przypięta do statku"},
        {"Y", "mapa: lewa gałka - kursor, A - klik, RT / LT - przybliżenie, B - zamknij"},
        {"View + A", "autopilot: cała misja"},
        {"View + X / View + Y", "zaplanuj przelot do celu / autopilot: wykonaj manewry"},
        {"View + lewo / w dół", "autopilot: start na orbitę / lądowanie"},
        {"View + w górę / prawo", "zmiana celu / tryb cumowania"},
        {"View + B", "spadochron"},
        {"Menu / View + Menu", "pauza / ta pomoc"},
    };
    if (padHelp_) {
        drawGamepadHelp(*gui_, kPadControls, screenW_, screenH_);
        return;
    }
    const float u = ui_;
    const auto& list = controlsList();
    float longest = 0.0f;   // okno na szerokość najdłuższego opisu
    for (const ControlHelp& c : list) longest = std::max(longest, textWidth(c.text, 18.0f));
    const float w = 245 * u + longest, h = (58 + 25 * static_cast<float>(list.size())) * u;
    const float x = (screenW_ - w) * 0.5f, y = std::max(90 * u, (screenH_ - h) * 0.42f);
    shapes_->rect(x, y, w, h, {0.02f, 0.035f, 0.06f, 0.93f});
    shapes_->line(x, y, x + w, y, 2.0f, kCyan);
    text("STEROWANIE  (H zamyka)", x + 20 * u, y + 30 * u, 21.0f, kCyan);
    float ty = y + 58 * u;
    for (const ControlHelp& c : list) {
        text(c.keys, x + 20 * u, ty, 18.0f, kAmber);
        text(c.text, x + 225 * u, ty, 18.0f, kText);
        ty += 25 * u;
    }
}

// Po przyziemieniu: ocena (landing_score.h) - odległość od środka bazy, prędkość dotknięcia gruntu i zapas Δv.
void SpaceApp::reportLanding() {
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    if (!terr.hasBase()) return;
    landing_ = scoreLanding(sim_.baseDistance(), sim_.touchdownSpeed(), sim_.vessel().totalDeltaV());
    landingBody_ = sim_.ref().name;
    landingShown_ = 12.0f;
}

// Ocena lądowania (medal za odległość od bazy, prędkość przyziemienia, zapas Δv) - widoczna, dopóki landingShown_ > 0.
void SpaceApp::drawLandingReport() {
    if (landingShown_ <= 0.0f) return;
    const float u = ui_, w = 360 * u, h = 132 * u, x = screenW_ * 0.5f - w * 0.5f, y = screenH_ * 0.5f + 90 * u;
    panel(x, y, w, h);
    const Color medal = landing_.medal == Medal::Gold     ? Color{1.0f, 0.82f, 0.25f, 1.0f}
                        : landing_.medal == Medal::Silver ? Color{0.82f, 0.86f, 0.92f, 1.0f}
                        : landing_.medal == Medal::Bronze ? Color{0.85f, 0.55f, 0.30f, 1.0f}
                                                          : kDim;
    textCentered("LĄDOWANIE: " + landingBody_ + "  -  " + medalName(landing_.medal), x + w * 0.5f, y + 26 * u, 18.0f, medal);
    char b[64];
    float ty = y + 32 * u;
    const auto line = [&](const char* name, const std::string& value, const Color& c) {
        ty += 23 * u;
        text(name, x + 18 * u, ty, 15.0f, kDim);
        textRight(value, x + w - 18 * u, ty, 16.0f, c);
    };
    line("Od środka bazy", formatDistance(landing_.baseDistance),
         landing_.baseDistance < kSilverDistance ? kGreen : landing_.baseDistance < kBronzeDistance ? kAmber : kText);
    std::snprintf(b, sizeof(b), "%.1f m/s", landing_.touchSpeed);
    line("Przyziemienie", b, landing_.touchSpeed <= kSoftTouch ? kGreen : kAmber);
    std::snprintf(b, sizeof(b), "%.0f m/s", landing_.deltaV);
    line("Zapas Δv", b, kText);
    std::snprintf(b, sizeof(b), "złoto < %.0f m, srebro < %.0f m, brąz < %.0f m", kGoldDistance, kSilverDistance, kBronzeDistance);
    textCentered(b, x + w * 0.5f, y + h - 10 * u, 13.0f, kDim);
}

// Lądowisko na powierzchni: romb z odległością, widoczny z niskiej orbity (do 300 km). Na Modrej baza to wyrzutnia.
void SpaceApp::drawBaseMarker() {
    const PlanetTerrain& terr = sim_.terrain(sim_.refBody());
    // Tylko przy opadaniu - przy starcie i na orbicie baza nic nie mówi.
    if (!terr.hasBase() || sim_.landed() || sim_.heightAboveGround() > 300000.0 || sim_.verticalSpeed() > -1.0) return;
    const DVec3 dir = terr.baseDir();
    const DVec3 pos = dir * (sim_.ref().radius + terr.solidHeight(dir));
    const DVec3 to = pos - view_.eyeBody;
    const double dist = length(to);
    if (dist < 150.0) return;
    // Zasłonięte przez planetę? Promień od oka do bazy przechodzi przez kulę, jeśli baza leży po drugiej stronie horyzontu.
    const DVec3 d = to / dist;
    const double along = -dot(view_.eyeBody, d), off2 = lengthSq(view_.eyeBody) - along * along;
    if (along > 0.0 && along < dist - 50.0 && off2 < sim_.ref().radius * sim_.ref().radius * 0.999) return;
    const Vec3 f = toFloat(d);
    const float z = dot(f, view_.forward), ty = std::tan(view_.fovY * 0.5f);
    const Color c{1.0f, 0.85f, 0.35f, 0.9f};
    const std::string label = "Baza  " + formatDistance(sim_.baseDistance());
    const float m = 8.0f * ui_;
    float x = 0.0f, y = 0.0f;
    if (z > 0.05f) {
        x = screenW_ * 0.5f * (1.0f + dot(f, view_.right) / (z * ty * view_.aspect));
        y = screenH_ * 0.5f * (1.0f - dot(f, view_.up) / (z * ty));
    }
    const float margin = 60.0f * ui_;
    if (z > 0.05f && x > margin && x < screenW_ - margin && y > margin && y < screenH_ - margin) {
        shapes_->circle(x, y, m * 1.4f, 1.6f, c, 24);
        shapes_->line(x - m * 2.2f, y, x - m * 0.7f, y, 1.6f, c);
        shapes_->line(x + m * 0.7f, y, x + m * 2.2f, y, 1.6f, c);
        shapes_->disk(x, y, 2.5f * ui_, c, 12);
        textCentered(label, x, y + m * 1.4f + 16 * ui_, 14.0f, c);
        return;
    }
    // Baza poza kadrem: strzałka przy krawędzi ekranu w jej stronę (kierunek z rzutu na płaszczyznę ekranu).
    float sx = dot(f, view_.right), sy = -dot(f, view_.up);
    const float len = std::hypot(sx, sy);
    if (len < 1e-4f) return;
    sx /= len;
    sy /= len;
    // Ramka strzałek kończy się nad dolnymi przyrządami (wskaźnik hamowania, kula).
    const float top = margin, bottom = screenH_ - 190.0f * ui_, cy = (top + bottom) * 0.5f;
    const float hw = screenW_ * 0.5f - margin, hh = (bottom - top) * 0.5f;
    const float k = std::min(hw / std::max(std::abs(sx), 1e-4f), hh / std::max(std::abs(sy), 1e-4f));
    x = screenW_ * 0.5f + sx * k;
    y = cy + sy * k;
    const float px = -sy, py = sx;   // prostopadła do kierunku
    const float tipX = x + sx * m * 1.5f, tipY = y + sy * m * 1.5f;
    shapes_->line(tipX, tipY, x - sx * m + px * m, y - sy * m + py * m, 2.0f, c);
    shapes_->line(tipX, tipY, x - sx * m - px * m, y - sy * m - py * m, 2.0f, c);
    textCentered(label, x - sx * m * 3.0f, y - sy * m * 3.0f + 5 * ui_, 14.0f, c);
}

} // namespace space
