// Edytor manewrów na mapie: węzeł kliknięciem na torze, guziki planisty (okrąg, Hohmann, przelot, spotkanie, nachylenie), edycja składowych.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/map_common.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"

namespace space {

using namespace engine3d;
using namespace mapdetail;

std::string formatDistance(double m);
std::string formatTime(double s);

// Chwila na OBECNEJ orbicie statku najbliższa punktowi ekranu (w promieniu tol pikseli), albo -1. Orbita zamknięta - cały obieg
// od teraz (także za istniejącym węzłem), otwarta - do wyjścia ze strefy wpływu.
double SpaceApp::orbitTimeAt(float mx, float my, float tol) const {
    if (path_.empty() || sim_.landed()) return -1.0;
    const TrajectorySegment& seg = path_.front();
    if (!insideFrame(seg.body, mapFrame())) return -1.0;
    const OrbitState now = sim_.state();
    const OrbitElements el = computeElements(now, sim_.ref().mu);
    const double t = sim_.time();
    const double span = el.closed() ? el.period : std::max(0.0, seg.tEnd - t);
    float best = tol;
    double bestTime = -1.0;
    constexpr int kSamples = 720;
    for (int i = 1; i <= kSamples; ++i) {
        const double time = t + span * i / kSamples;
        const MapPoint p = mapProject(segmentPoint(seg, true, propagate(now, el.mu, time - t).r, time));
        const float d = std::hypot(p.x - mx, p.y - my);
        if (p.visible && d < best) {
            best = d;
            bestTime = time;
        }
    }
    return bestTime < t + 5.0 ? -1.0 : bestTime;
}

// Kliknięcie na tor: nowy węzeł manewru w tym miejscu (albo przeniesienie istniejącego razem z jego zmianą prędkości).
void SpaceApp::pickOrbit() {
    const double time = orbitTimeAt(static_cast<float>(engine_.input().mouseX), static_cast<float>(engine_.input().mouseY), 18.0f * ui_);
    if (time < 0.0) return;
    ManeuverNode n;
    n.time = time;
    if (!sim_.nodes.empty()) n.dv = sim_.nodes.front().dv;
    sim_.removeNode();
    sim_.nodes.assign(1, n);
    pathTimer_ = 0.0f;
}

// Uchwyty węzła (jak w Kerbalu): sześć symboli kierunków wokół węzła. Przeciągnięcie uchwytu od węzła dodaje prędkość w tym
// kierunku - im dalej odciągniesz mysz, tym szybciej rośnie (kwadratowo: mały ruch = precyzja, duży = setki m/s). Przeciągnięcie
// środka przesuwa węzeł po orbicie. p - węzeł na ekranie, at - stan statku w chwili węzła, pos - węzeł w układzie mapy.
void SpaceApp::nodeHandles(const MapPoint& p, const OrbitState& at, const DVec3& pos) {
    const float u = ui_, mx = static_cast<float>(engine_.input().mouseX), my = static_cast<float>(engine_.input().mouseY);
    ManeuverNode& node = sim_.nodes.front();
    // Składowa zmiany prędkości węzła: 0 - prograd (x), 1 - normalna (y), 2 - radialna (z).
    const auto component = [](DVec3& v, int axis) -> double& { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; };
    struct Handle {
        int axis;       // 0 prograd, 1 normalna, 2 radialna (składowa dv węzła)
        float sign;
        int icon;
        Color color;
        const char* name;
    };
    static const Handle kHandles[6] = {
        {0, 1.0f, 0, {0.65f, 1.0f, 0.25f, 1.0f}, "Prograd"},    {0, -1.0f, 1, {0.65f, 1.0f, 0.25f, 1.0f}, "Retrogr."},
        {1, 1.0f, 2, {0.85f, 0.45f, 1.0f, 1.0f}, "Normalna"},   {1, -1.0f, 3, {0.85f, 0.45f, 1.0f, 1.0f}, "Antynormalna"},
        {2, 1.0f, 4, {0.35f, 0.85f, 1.0f, 1.0f}, "Radialna +"}, {2, -1.0f, 5, {0.35f, 0.85f, 1.0f, 1.0f}, "Radialna -"},
    };
    const float reach = 52.0f * u, grabRadius = 13.0f * u;
    float hx[6], hy[6], dx[6], dy[6], len[6];
    bool ok[6];
    for (int k = 0; k < 6; ++k) {
        DVec3 unit{};
        component(unit, kHandles[k].axis) = kHandles[k].sign;
        const DVec3 world = nodeDeltaV({node.time, unit}, at);
        const MapPoint q = mapProject(pos + world * (mapDist_ * 0.05));
        dx[k] = q.x - p.x;
        dy[k] = q.y - p.y;
        len[k] = std::hypot(dx[k], dy[k]);
        ok[k] = q.visible;
    }
    const float longest = std::max({len[0], len[2], len[4], 1.0f});
    // Kierunek prawie na wprost kamery (np. normalna, gdy patrzymy na orbitę z góry) ma krótki rzut i wypadłby na innym uchwycie.
    // Taki uchwyt kładziemy na skosie względem progradu (45° i 225°, 135° i 315°) - tam zawsze jest wolne miejsce.
    const float pa = std::atan2(dy[0], dx[0]);
    int hovered = -1;
    for (int k = 0; k < 6; ++k) {
        if (!ok[k] || len[k] < 0.35f * longest) {
            const float diag = (k / 2 == 1 ? 0.25f : 0.75f) * PI + (k % 2 == 0 ? 0.0f : PI);
            dx[k] = std::cos(pa + diag);
            dy[k] = std::sin(pa + diag);
        } else {
            dx[k] /= len[k];
            dy[k] /= len[k];
        }
        // Rozsuwanie: uchwyt zbyt blisko już postawionego obracamy o 45°, aż trafi w wolne miejsce (najwyżej 7 prób).
        for (int turn = 0; turn < 8; ++turn) {
            hx[k] = p.x + dx[k] * reach;
            hy[k] = p.y + dy[k] * reach;
            bool clash = false;
            for (int j = 0; j < k; ++j) clash |= std::hypot(hx[k] - hx[j], hy[k] - hy[j]) < 26.0f * u;
            if (!clash) break;
            const float c = std::cos(PI * 0.25f), sn = std::sin(PI * 0.25f), ox = dx[k];
            dx[k] = ox * c - dy[k] * sn;
            dy[k] = ox * sn + dy[k] * c;
        }
    }
    for (int k = 0; k < 6; ++k) {
        if (std::hypot(mx - hx[k], my - hy[k]) < grabRadius) hovered = k;
    }
    for (int k = 0; k < 6; ++k) {   // do testu UI
        handleX_[k] = hx[k];
        handleY_[k] = hy[k];
    }
    handleDirX_ = dx[0];
    handleDirY_ = dy[0];
    const bool overCenter = std::hypot(mx - p.x, my - p.y) < 11.0f * u;
    if (hovered >= 0 || overCenter || nodeHandle_ >= 0) mouseOverUi_ = true;   // nie obracaj mapy i nie stawiaj nowego węzła
    if (engine_.mousePressed(0) && nodeHandle_ < 0) {
        if (hovered >= 0) nodeHandle_ = hovered;
        else if (overCenter) nodeHandle_ = 6;
        handleGrabX_ = hovered >= 0 ? hx[hovered] : p.x;
        handleGrabY_ = hovered >= 0 ? hy[hovered] : p.y;
    }
    if (!engine_.mouseDown(0)) nodeHandle_ = -1;
    if (nodeHandle_ == 6) {
        const double time = orbitTimeAt(mx, my, 80.0f * u);
        if (time > 0.0 && std::abs(time - node.time) > 0.5) {
            node.time = time;
            pathTimer_ = 0.0f;
        }
    } else if (nodeHandle_ >= 0) {
        const Handle& h = kHandles[nodeHandle_];
        // Odciągnięcie wzdłuż kierunku uchwytu [px]: dodatnie - więcej w tę stronę, ujemne (w stronę węzła) - mniej.
        const float along = (mx - handleGrabX_) * dx[nodeHandle_] + (my - handleGrabY_) * dy[nodeHandle_];
        const double rate = std::copysign(std::min(400.0, 2.0 * std::pow(std::abs(along) / (20.0 * u), 2.0)), static_cast<double>(along));
        if (std::abs(along) > 2.0f * u) {
            component(node.dv, h.axis) += h.sign * rate * frameDt_;
            pathTimer_ = 0.0f;
        }
        shapes_->line(handleGrabX_, handleGrabY_, mx, my, 1.5f, {h.color[0], h.color[1], h.color[2], 0.6f});
    }
    for (int k = 0; k < 6; ++k) {
        const Handle& h = kHandles[k];
        const bool active = nodeHandle_ == k || (nodeHandle_ < 0 && hovered == k);
        const Color c{h.color[0], h.color[1], h.color[2], active ? 1.0f : 0.75f};
        shapes_->line(p.x + dx[k] * 12.0f * u, p.y + dy[k] * 12.0f * u, hx[k] - dx[k] * 15.0f * u, hy[k] - dy[k] * 15.0f * u, 1.0f, {c[0], c[1], c[2], 0.35f});
        shapes_->disk(hx[k], hy[k], 12.0f * u, {0.01f, 0.02f, 0.04f, 0.75f}, 20);
        drawDirectionIcon(*shapes_, hx[k], hy[k], (active ? 7.5f : 6.5f) * u, c, h.icon, active ? 2.2f : 1.6f);
        if (active) {
            char b[64];
            std::snprintf(b, sizeof(b), "%s  %+.1f m/s", h.name, component(node.dv, h.axis));
            text(b, hx[k] + 16.0f * u, hy[k] - 12.0f * u, 15.0f, c);
        }
    }
    if (overCenter || nodeHandle_ == 6) text("przeciągnij - przesuń węzeł po orbicie", p.x + 14.0f * u, p.y + 26.0f * u, 14.0f, kDimColor);
}

void SpaceApp::drawNodeEditor() {
    const float u = ui_;
    const float x = 12 * u, w = 330 * u, h = 434 * u, y = screenH_ - h - 12 * u;
    char b0[32];
    panel(x, y, w, h);
    const InputSnapshot& in = engine_.input();
    if (static_cast<float>(in.mouseX) < x + w && static_cast<float>(in.mouseY) > y) mouseOverUi_ = true;
    text("PLANOWANIE MANEWRU", x + 12 * u, y + 24 * u, 17.0f, kPlanColor);
    const OrbitState s = sim_.state();
    float by = y + 36 * u;
    auto setNode = [&](const ManeuverNode& n) {
        sim_.removeNode();
        sim_.nodes.assign(1, n);
        pathTimer_ = 0.0f;
    };
    const bool flying = !sim_.landed() && !sim_.destroyed();
    const OrbitElements el = computeElements(s, sim_.ref().mu);
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Okrąg w Ap") && flying && el.closed()) setNode(planner_.circularize(s, sim_.refBody(), sim_.time(), true));
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Okrąg w Pe") && flying) setNode(planner_.circularize(s, sim_.refBody(), sim_.time(), false));
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Przelot O")) planTransfer();
    by += 34 * u;
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Korekta") && flying) {
        const double peri = planner_.safePeriapsis(sim_.targetBody);
        if (sim_.refBody() == sim_.targetBody) setNode(planner_.tunePeriapsis(s, sim_.refBody(), sim_.time() + 180.0, sim_.time(), peri));
        // Przelot obok innego ciała po drodze (asysta) albo jeszcze w strefie planety: korekta "przez cały tor" (zachowuje przelot).
        else if (auto v = planner_.correctionVia(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 240.0)) setNode(*v);
        else if (auto n = planner_.correction(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 240.0, peri)) setNode(*n);
        else message("Korekta możliwa dopiero na torze do celu", {1.0f, 0.78f, 0.30f, 1.0f});
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Wykonaj N", autopilot_.task() == AutoTask::ExecuteNode)) toggleAutopilot(AutoTask::ExecuteNode);
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Usuń")) {
        sim_.removeNode();
        pathTimer_ = 0.0f;
    }
    // Asysta grawitacyjna: przelot do celu obok księżyca albo planety po drodze (planista sam wybiera, kogo minąć).
    by += 34 * u;
    const bool assist = assistPossible();
    if (button(x + 12 * u, by, 150 * u, 28 * u, assistJob_.valid() ? std::string("Liczę...") : std::string("Asysta"), assistJob_.valid())) planAssist();
    text(assist ? "przelot obok księżyca" : "cel: inna planeta", x + 170 * u, by + 12 * u, 13.0f, kDimColor);
    text(assist ? "lub planety = taniej" : "(Tab), start z orbity", x + 170 * u, by + 26 * u, 13.0f, kDimColor);
    // Docelowa wysokość orbity i manewry, które z niej korzystają (Hohmann = dwa węzły naraz).
    by += 36 * u;
    const CelestialBody& ref = sim_.ref();
    targetAltitude_ = std::clamp(targetAltitude_, sim_.chuteLands(sim_.refBody()) ? 5000.0 : std::max(ref.atmosphere.height, ref.maxTerrain) + 1000.0,   // nisko: wejście w atmosferę
                                
                                 ref.parent < 0 ? 2.0e8 : ref.soi * 0.6 - ref.radius);
    text("Wysokość", x + 12 * u, by + 15 * u, 16.0f, kDimColor);
    textRight(formatDistance(targetAltitude_), x + 190 * u, by + 15 * u, 17.0f, kTextColor);
    const double km = ref.parent < 0 ? 1.0e5 : 1000.0;   // wokół gwiazdy kroki są sto razy większe
    const struct { const char* label; double step; } altSteps[4] = {{"--", -20.0}, {"-", -1.0}, {"+", 1.0}, {"++", 20.0}};
    for (int i = 0; i < 4; ++i) {
        if (button(x + (198 + 31 * static_cast<float>(i)) * u, by, 28 * u, 22 * u, altSteps[i].label, false, true)) targetAltitude_ += altSteps[i].step * km;
    }
    by += 28 * u;
    const double targetRadius = ref.radius + targetAltitude_;
    std::string why;
    auto refuse = [&]() { message(why, {1.0f, 0.78f, 0.30f, 1.0f}); };
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Hohmann") && flying) {
        if (const auto p = planner_.hohmann(s, sim_.refBody(), sim_.time(), targetRadius, why)) {
            setNode(p->first);
            sim_.nodes.push_back(p->second);
        } else {
            refuse();
        }
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Ustaw Ap") && flying) {
        if (const auto n = planner_.setOppositeApsis(s, sim_.refBody(), sim_.time(), false, targetRadius, why)) setNode(*n);
        else refuse();
    }
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Ustaw Pe") && flying) {
        if (const auto n = planner_.setOppositeApsis(s, sim_.refBody(), sim_.time(), true, targetRadius, why)) setNode(*n);
        else refuse();
    }
    // Spotkanie ze stopniem czekającym na orbicie.
    by += 34 * u;
    const bool canMeet = flying && sim_.parkedHere() && sim_.vessel().activeStage() == kLanderStage;
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Spotkanie")) {
        if (!canMeet) {
            message("Spotkanie: potrzebny stopień 2 na orbicie tego samego ciała", {1.0f, 0.78f, 0.30f, 1.0f});
        } else if (const auto p = planner_.rendezvous(s, sim_.parkedState(), sim_.refBody(), sim_.time(), why)) {
            setNode(p->first);
            if (p->second.time > 0.0) sim_.nodes.push_back(p->second);
            else refuse();
        } else {
            refuse();
        }
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Wyrównaj")) {
        if (canMeet && stageApproach_.valid && sim_.nodes.empty()) setNode(planner_.matchVelocity(s, sim_.parkedState(), sim_.refBody(), sim_.time(), std::max(stageApproach_.time, sim_.time() + 30.0)));
        else message("Wyrównaj: usuń inne manewry i leć w pobliże stopnia 2", {1.0f, 0.78f, 0.30f, 1.0f});
    }
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Zacumuj Y", autopilot_.task() == AutoTask::Dock)) toggleAutopilot(AutoTask::Dock);
    // Nachylenie: cel guzika "Nachylenie" (zmiana płaszczyzny w węźle orbity) i startu autopilotem L.
    by += 36 * u;
    targetInclination_ = std::clamp(targetInclination_, 0.0, 180.0);
    text("Nachylenie", x + 12 * u, by + 15 * u, 16.0f, kDimColor);
    std::snprintf(b0, sizeof(b0), "%.0f°", targetInclination_);
    textRight(b0, x + 130 * u, by + 15 * u, 17.0f, kTextColor);
    const struct { const char* label; double step; } incSteps[4] = {{"--", -15.0}, {"-", -1.0}, {"+", 1.0}, {"++", 15.0}};
    for (int i = 0; i < 4; ++i) {
        if (button(x + (136 + 24 * static_cast<float>(i)) * u, by, 22 * u, 22 * u, incSteps[i].label, false, true)) targetInclination_ += incSteps[i].step;
    }
    if (button(x + 236 * u, by - 3 * u, 82 * u, 28 * u, "Zmień i") && flying) {
        if (const auto n = planner_.changeInclination(s, sim_.refBody(), sim_.time(), targetInclination_ * kPi / 180.0, why)) setNode(*n);
        else refuse();
    }
    by += 44 * u;
    if (sim_.nodes.empty()) {
        text("Kliknij na torze lotu, aby dodać manewr.", x + 12 * u, by, 16.0f, kDimColor);
        return;
    }
    ManeuverNode& n = sim_.nodes.front();
    char b[64];
    bool changed = false;
    auto edit = [&](const char* name, double& value, double small, double large, bool time) {
        text(name, x + 12 * u, by + 15 * u, 16.0f, kDimColor);
        if (time) std::snprintf(b, sizeof(b), "za %s", formatTime(value - sim_.time()).c_str());
        else std::snprintf(b, sizeof(b), "%+.1f m/s", value);
        textRight(b, x + 190 * u, by + 15 * u, 17.0f, kTextColor);
        const float bw = 28 * u, bh = 22 * u;
        float bx = x + 198 * u;
        const struct { const char* label; double step; } steps[4] = {{"--", -large}, {"-", -small}, {"+", small}, {"++", large}};
        for (const auto& st : steps) {
            if (button(bx, by, bw, bh, st.label, false, true)) {
                value += st.step;
                changed = true;
            }
            bx += 31 * u;
        }
        by += 27 * u;
    };
    edit("Prograd", n.dv.x, 0.5, 10.0, false);
    edit("Normalna", n.dv.y, 0.5, 10.0, false);
    edit("Radialna", n.dv.z, 0.5, 10.0, false);
    edit("Czas", n.time, 5.0, 120.0, true);
    if (changed) {
        n.time = std::max(n.time, sim_.time() + 5.0);   // tylko przy edycji - inaczej otwarta mapa odsuwałaby krótkie zapłony
        sim_.nodes.resize(1);   // drugi zapłon Hohmanna był policzony dla niezmienionego pierwszego
        pathTimer_ = 0.0f;
    }
    double total = 0.0;
    for (const ManeuverNode& m : sim_.nodes) total += length(m.dv);
    std::snprintf(b, sizeof(b), "Razem %.1f m/s, silnik %s%s", total, formatTime(sim_.vessel().burnTime(total)).c_str(), sim_.nodes.size() > 1 ? " (2 zapłony)" : "");
    text(b, x + 12 * u, by + 14 * u, 16.0f, kPlanColor);
    // Zapłon trwający dużą część obiegu nie jest "chwilowy": kierunek lotu zmienia się w jego trakcie i wynik rozjedzie się z planem.
    const OrbitElements now = computeElements(s, sim_.ref().mu);
    const double share = now.closed() ? sim_.vessel().burnTime(total) / now.period : 0.0;
    if (share > 0.06) {
        std::snprintf(b, sizeof(b), "Zapłon trwa %.0f%% obiegu - wynik będzie niedokładny", share * 100.0);
        text(b, x + 12 * u, by + 34 * u, 15.0f, {1.0f, 0.55f, 0.3f, 1.0f});
    }
}

} // namespace space
