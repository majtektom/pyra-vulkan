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

// Kliknięcie na tor: nowy węzeł manewru w tym miejscu (albo przeniesienie istniejącego).
void SpaceApp::pickOrbit() {
    if (path_.empty() || sim_.landed()) return;
    const TrajectorySegment& seg = path_.front();
    if (!insideFrame(seg.body, mapFrame())) return;
    double nu0, nu1;
    anomalyRange(seg, nu0, nu1);
    const float mx = static_cast<float>(engine_.input().mouseX), my = static_cast<float>(engine_.input().mouseY);
    float best = 16.0f * ui_;
    double bestTime = -1.0;
    for (int i = 0; i <= 720; ++i) {
        const double nu = nu0 + (nu1 - nu0) * i / 720.0;
        const double time = timeAtAnomaly(seg, nu);
        const MapPoint p = mapProject(segmentPoint(seg, true, stateAtTrueAnomaly(seg.elements, nu).r, time));
        const float d = std::hypot(p.x - mx, p.y - my);
        if (p.visible && d < best) {
            best = d;
            bestTime = time;
        }
    }
    if (bestTime < sim_.time() + 5.0) return;
    ManeuverNode n;
    n.time = bestTime;
    if (!sim_.nodes.empty()) n.dv = sim_.nodes.front().dv;
    sim_.removeNode();
    sim_.nodes.assign(1, n);
    pathTimer_ = 0.0f;
}

void SpaceApp::drawNodeEditor() {
    const float u = ui_;
    const float x = 12 * u, w = 330 * u, h = 400 * u, y = screenH_ - h - 12 * u;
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
        else if (auto n = planner_.correction(s, sim_.refBody(), sim_.time(), sim_.targetBody, sim_.time() + 240.0, peri)) setNode(*n);
        else message("Korekta możliwa dopiero na torze do celu", {1.0f, 0.78f, 0.30f, 1.0f});
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Wykonaj N", autopilot_.task() == AutoTask::ExecuteNode)) toggleAutopilot(AutoTask::ExecuteNode);
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Usuń")) {
        sim_.removeNode();
        pathTimer_ = 0.0f;
    }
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
