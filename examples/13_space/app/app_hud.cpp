// HUD lotu: przyrządy, paliwo, orbita, cele, komunikaty, pomoc; przyciski w trybie natychmiastowym.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/space_app.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"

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

const std::vector<ControlHelp>& controlsList() {
    static const std::vector<ControlHelp> list = {
        {"W / S, A / D, Q / E", "pochylenie, odchylenie, obrót statku"},
        {"Shift / Ctrl", "ciąg więcej / mniej"},
        {"Z / X", "pełny ciąg / silnik stop"},
        {"Spacja", "zapłon na wyrzutni, potem odrzucenie stopnia"},
        {"T", "stabilizacja: utrzymuj / wyłącz"},
        {"1 / 2", "dziób: zgodnie z lotem / przeciwnie do lotu"},
        {"3 / 4 / 5 / 6", "dziób: w górę orbity, w dół, od planety, do planety"},
        {"7 / 8 / 9", "dziób: na manewr, na cel, pionowo"},
        {"G / P", "nogi lądownika / spadochron (lądownik)"},
        {"M", "mapa orbit i planowanie manewrów"},
        {", / .", "czas wolniej / szybciej"},
        {"Tab", "zmiana celu podróży"},
        {"O", "zaplanuj przelot do celu (węzeł manewru)"},
        {"N", "autopilot: wykonaj manewr"},
        {"L / K", "autopilot: start na orbitę / lądowanie"},
        {"J", "autopilot: cała misja"},
        {"F5 / F9", "szybki zapis / wczytanie lotu"},
        {"Mysz (przeciąganie)", "obrót kamery i mapy; kółko - odległość; środkowy - przesuwa mapę"},
        {"Strzałki, PgUp / PgDn", "to samo klawiaturą: obrót, odległość"},
        {"C", "kamera przy planecie / przypięta do statku"},
        {"F2 / F3 / H", "ukryj HUD / debuger fizyki / pomoc"},
        {"R / Esc", "nowy lot z wyrzutni / menu"},
    };
    return list;
}

// --- Pomocnicze ---

void SpaceApp::text(const std::string& s, float x, float y, float size, const Color& c) { gui_->addOverlayText(s, x, y, size * ui_ / 32.0f, c, 0.4f); }
float SpaceApp::textWidth(const std::string& s, float size) const { return gui_->measureText(s, size * ui_ / 32.0f); }
void SpaceApp::textCentered(const std::string& s, float cx, float y, float size, const Color& c) { text(s, cx - textWidth(s, size) * 0.5f, y, size, c); }
void SpaceApp::textRight(const std::string& s, float x, float y, float size, const Color& c) { text(s, x - textWidth(s, size), y, size, c); }

void SpaceApp::panel(float x, float y, float w, float h) {
    shapes_->rect(x, y, w, h, kPanel);
    shapes_->line(x, y, x + w, y, 1.4f, kEdge);
    shapes_->line(x, y + h, x + w, y + h, 1.0f, {kEdge[0], kEdge[1], kEdge[2], 0.25f});
}

bool SpaceApp::button(float x, float y, float w, float h, const std::string& label, bool active, bool repeat) {
    const InputSnapshot& in = engine_.input();
    const float mx = static_cast<float>(in.mouseX), my = static_cast<float>(in.mouseY);
    const bool hover = mx >= x && mx <= x + w && my >= y && my <= y + h;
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
    if (repeat && engine_.mouseDown(0) && repeatTimer_ <= 0.0f) {
        repeatTimer_ = 0.05f;
        return true;
    }
    return false;
}

// --- Rysowanie ---

void SpaceApp::drawHud() {
    if (mode_ == Mode::Menu) {
        const float cx = screenW_ * 0.5f;
        textCentered("SZLAK ORBITALNY", cx, screenH_ * 0.17f, 62.0f, {1.0f, 0.97f, 0.9f, 1.0f});
        textCentered("z Modrej na Rdzę, na Żar i z powrotem", cx, screenH_ * 0.17f + 40.0f * ui_, 24.0f, kCyan);
        return;
    }
    if (map_) drawMap();
    if (showHud_ || map_) drawFlightHud();
    drawMessages();
    if (showHelp_) drawHelp();
}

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
    panel(px, py, 250 * u, (54 + 46 * static_cast<float>(kStageCount - v.activeStage())) * u);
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
        textRight(formatTime(v.burnTime(left)), px + 240 * u, py, 17.0f, kText);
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

    if (map_) return;
    drawObjectives(12 * u, 456 * u);
    drawBodyLabels();
}

// Gdzie są planety: kółko z nazwą w kierunku każdego ciała, o ile nie zasłania go to, przy którym leci statek.
void SpaceApp::drawBodyLabels() {
    const SolarSystem& sys = sim_.system();
    const DVec3 me = sys.absoluteState(sim_.refBody(), view_.time).r + view_.eyeBody;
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

void SpaceApp::drawObjectives(float x, float y) {
    const float u = ui_;
    panel(x, y, 250 * u, (34 + 23 * static_cast<float>(objectives_.size())) * u);
    text("CELE MISJI", x + 12 * u, y + 22 * u, 16.0f, kCyan);
    y += 24 * u;
    for (const Objective& o : objectives_) {
        y += 22 * u;
        const float bx = x + 18 * u, by = y - 6 * u;
        shapes_->circle(bx, by, 5.5f * u, 1.4f, o.done ? kGreen : kDim, 20);
        if (o.done) shapes_->disk(bx, by, 3.2f * u, kGreen, 14);
        text(o.text, x + 32 * u, y, 16.0f, o.done ? kGreen : kText);
    }
}

void SpaceApp::drawMessages() {
    float y = 118 * ui_;
    for (const HudMessage& m : messages_) {
        Color c = m.color;
        c[3] = std::clamp(m.time, 0.0f, 1.0f);
        textCentered(m.text, screenW_ * 0.5f, y, 23.0f, c);
        y += 28 * ui_;
    }
}

void SpaceApp::drawHelp() {
    const float u = ui_;
    const auto& list = controlsList();
    const float w = 800 * u, h = (58 + 25 * static_cast<float>(list.size())) * u;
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

} // namespace space
