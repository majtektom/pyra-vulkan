// Edytor manewrów na mapie: węzeł kliknięciem na torze, guziki planisty (okrąg, Hohmann, przelot, spotkanie, nachylenie), edycja składowych.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/map_common.h"
#include "sim/gravity.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"

namespace space {

using namespace engine3d;
using namespace mapdetail;

std::string formatDistance(double m);
std::string formatTime(double s);
std::string formatBurnTime(double s);

// --- Wiele manewrów ---
// sim_.nodes to lista zapłonów posortowana po czasie: autopilot (N) wykonuje je po kolei, prognoza toru stosuje wszystkie.
// Na mapie edytujemy jeden - wybrany (uchwyty, panel); pozostałe mają mniejsze znaczniki, kliknięcie wybiera. Kliknięcie w
// dowolne miejsce obecnej orbity albo zaplanowanego toru dodaje nowy manewr - także za tym, który właśnie się wykonuje.

namespace {
// Przegląd odcinka toru: chwila z [from, to], której punkt na ekranie leży najbliżej myszy (best - odległość w pikselach).
template <typename Project>
void scanSegment(const TrajectorySegment& seg, double from, double to, float mx, float my, float& best, double& bestTime, Project&& project) {
    if (to <= from) return;
    constexpr int kSamples = 600;
    for (int i = 0; i <= kSamples; ++i) {
        const double time = from + (to - from) * i / kSamples;
        float px = 0.0f, py = 0.0f;
        if (!project(seg.at(time).r, time, px, py)) continue;
        const float d = std::hypot(px - mx, py - my);
        if (d < best) {
            best = d;
            bestTime = time;
        }
    }
}
} // namespace

// Chwila na torze najbliższa punktowi ekranu (w promieniu tol pikseli), albo -1: obecna orbita do pierwszego zapłonu (zamknięta -
// jeden obieg) i zaplanowany tor za nim - odcinki w układzie mapy (jak je rysuje drawPath).
double SpaceApp::pathTimeAt(float mx, float my, float tol) const {
    if (path_.empty() || sim_.landed()) return -1.0;
    const double t = sim_.time();
    const int frame = mapFrame();
    float best = tol;
    double bestTime = -1.0;
    auto projector = [this](const TrajectorySegment& seg, bool first) {
        const TrajectorySegment* sp = &seg;
        return [this, sp, first](const DVec3& rel, double time, float& px, float& py) {
            const MapPoint p = mapProject(segmentPoint(*sp, first, rel, time));
            px = p.x;
            py = p.y;
            return p.visible;
        };
    };
    const TrajectorySegment& cur = path_.front();
    if (insideFrame(cur.body, frame)) {
        double end = cur.elements.closed() ? t + cur.elements.period : cur.tEnd;
        if (!sim_.nodes.empty()) end = std::min(end, sim_.nodes.front().time - 5.0);
        scanSegment(cur, t + 5.0, end, mx, my, best, bestTime, projector(cur, true));
    }
    if (!sim_.nodes.empty()) {
        for (size_t k = 0; k < plannedPath_.size(); ++k) {
            const TrajectorySegment& seg = plannedPath_[k];
            if (!insideFrame(seg.body, frame)) break;   // dalej tor wychodzi poza mapę (drawPath też go tu kończy)
            if (seg.tEnd <= sim_.nodes.front().time) continue;   // przed pierwszym zapłonem - to obecna orbita (wyżej)
            double end = seg.tEnd;
            if (seg.end == SegmentEnd::None && seg.elements.closed()) end = std::min(end, seg.tStart + seg.elements.period);
            scanSegment(seg, std::max(seg.tStart, t + 5.0), end, mx, my, best, bestTime, projector(seg, k == 0));
        }
    }
    return bestTime;
}

// Przeciąganie manewru po torze: chwila na torze, po którym statek leci do tego zapłonu (pierwszy - obecna orbita, kolejne - tor
// po poprzednim zapłonie), między sąsiednimi manewrami - kolejność zapłonów zostaje.
double SpaceApp::dragTimeAt(int node, float mx, float my, float tol) const {
    if (node < 0 || node >= static_cast<int>(sim_.nodes.size()) || path_.empty()) return -1.0;
    const double t = sim_.time();
    const double lo = (node > 0 ? sim_.nodes[static_cast<size_t>(node) - 1].time : t) + 5.0;
    const double hi = node + 1 < static_cast<int>(sim_.nodes.size()) ? sim_.nodes[static_cast<size_t>(node) + 1].time - 5.0 : 1e300;
    float best = tol;
    double bestTime = -1.0;
    const TrajectorySegment* seg = &path_.front();
    bool first = true;
    double end = seg->elements.closed() ? t + seg->elements.period : seg->tEnd;
    if (node > 0) {
        const NodeSpot spot = nodeSpot(node);
        if (!spot.valid) return -1.0;
        seg = spot.seg;
        first = spot.first;
        // Za chwilę zapłonu odcinek nie sięga - dalej stożkowa (TrajectorySegment::at), jeden obieg albo drugie tyle co odcinek.
        end = seg->elements.closed() ? seg->tStart + seg->elements.period : seg->tEnd + (seg->tEnd - seg->tStart);
    }
    if (!insideFrame(seg->body, mapFrame())) return -1.0;
    scanSegment(*seg, std::max(lo, seg->tStart), std::min(hi, end), mx, my, best, bestTime, [&](const DVec3& rel, double time, float& px, float& py) {
        const MapPoint p = mapProject(segmentPoint(*seg, first, rel, time));
        px = p.x;
        py = p.y;
        return p.visible;
    });
    return bestTime;
}

// Gdzie jest manewr: odcinek zaplanowanego toru, który kończy się jego zapłonem (n-ty odcinek "Maneuver" = n-ty manewr -
// prognoza stosuje je po kolei; po zmianie chwili prognoza bywa o klatkę starsza, więc nie szukamy po czasie).
SpaceApp::NodeSpot SpaceApp::nodeSpot(int node) const {
    NodeSpot spot;
    int k = 0;
    for (size_t i = 0; i < plannedPath_.size(); ++i) {
        const TrajectorySegment& seg = plannedPath_[i];
        if (seg.end != SegmentEnd::Maneuver) continue;
        if (k++ != node) continue;
        spot.valid = true;
        spot.seg = &seg;
        spot.first = i == 0;
        spot.at = seg.at(seg.tEnd);
        break;
    }
    return spot;
}

// Indeks wybranego węzła manewru albo -1. Wybór pamiętamy po czasie węzła (nie po indeksie), bo po dodaniu
// albo usunięciu innych węzłów indeksy się przesuwają.
int SpaceApp::selectedNode() const {
    if (sim_.nodes.empty()) return -1;
    for (size_t i = 0; i < sim_.nodes.size(); ++i) {
        if (std::abs(sim_.nodes[i].time - selectedNodeTime_) < 1e-6) return static_cast<int>(i);
    }
    return 0;   // wybrany już wykonany (albo plan od planisty) - następny w kolejce
}

// Wybiera węzeł manewru (zapamiętuje jego czas).
void SpaceApp::selectNode(int node) {
    if (node < 0 || node >= static_cast<int>(sim_.nodes.size())) return;
    selectedNodeTime_ = sim_.nodes[static_cast<size_t>(node)].time;
}

// Nowy węzeł manewru w chwili time, wstawiony tak, żeby lista została posortowana po czasie (upper_bound).
// Kliknięcie bliżej niż 2 s od istniejącego tylko go wybiera.
int SpaceApp::addNode(double time) {
    // Tuż obok istniejącego (< 2 s) - tylko go wybieramy.
    for (size_t i = 0; i < sim_.nodes.size(); ++i) {
        if (std::abs(sim_.nodes[i].time - time) < 2.0) {
            selectNode(static_cast<int>(i));
            return static_cast<int>(i);
        }
    }
    ManeuverNode n;
    n.time = time;
    const auto at = std::upper_bound(sim_.nodes.begin(), sim_.nodes.end(), time, [](double v, const ManeuverNode& m) { return v < m.time; });
    const int index = static_cast<int>(at - sim_.nodes.begin());
    sim_.nodes.insert(at, n);
    selectedNodeTime_ = time;
    pathTimer_ = 0.0f;
    return index;
}

// Usuwa wybrany węzeł i wybiera sąsiedni. Pierwszy węzeł usuwa FlightSim::removeNode (zdejmuje też blokadę kierunku zapłonu).
void SpaceApp::removeSelectedNode() {
    const int i = selectedNode();
    if (i < 0) return;
    if (i == 0) sim_.removeNode();   // pierwszy: zwalnia też blokadę kierunku zapłonu w trakcie
    else sim_.nodes.erase(sim_.nodes.begin() + i);
    selectNode(std::min(i, static_cast<int>(sim_.nodes.size()) - 1));
    pathTimer_ = 0.0f;
}

void SpaceApp::sortNodes() {
    std::stable_sort(sim_.nodes.begin(), sim_.nodes.end(), [](const ManeuverNode& a, const ManeuverNode& b) { return a.time < b.time; });
}

// Kliknięcie na tor (obecna orbita albo zaplanowany tor za manewrami): nowy manewr w tym miejscu.
void SpaceApp::pickOrbit() {
    const double time = pathTimeAt(static_cast<float>(engine_.input().mouseX), static_cast<float>(engine_.input().mouseY), 18.0f * ui_);
    if (time < 0.0) return;
    addNode(time);
}

// Znaczniki wszystkich manewrów: wybrany z uchwytami, pozostałe mniejsze - kliknięcie wybiera.
void SpaceApp::drawNodes() {
    if (sim_.nodes.empty() || sim_.landed()) return;
    const float u = ui_, mx = static_cast<float>(engine_.input().mouseX), my = static_cast<float>(engine_.input().mouseY);
    const int frame = mapFrame(), selected = selectedNode(), count = static_cast<int>(sim_.nodes.size());
    selectNode(selected);
    const double t = sim_.time();
    // Najpierw niewybrane (uchwyty wybranego rysują się na wierzchu i mają pierwszeństwo przy kliknięciu).
    int pick = -1;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < count; ++i) {
            if ((i == selected) != (pass == 1)) continue;
            const ManeuverNode& n = sim_.nodes[static_cast<size_t>(i)];
            OrbitState at;
            DVec3 pos;
            if (i == 0) {
                at = sim_.nodeState();   // ruch ze wszystkimi ciałami, zawsze świeży - znacznik leży na rysowanym torze
                pos = framePoint(sim_.refBody(), at.r, insideFrame(sim_.refBody(), frame) ? n.time : t);
            } else {
                const NodeSpot spot = nodeSpot(i);
                if (!spot.valid || !insideFrame(spot.seg->body, frame)) continue;
                at = spot.at;
                pos = segmentPoint(*spot.seg, spot.first, at.r, spot.seg->tEnd);
            }
            const MapPoint p = mapProject(pos);
            if (!p.visible) continue;
            char label[64];
            std::snprintf(label, sizeof(label), "%d", i + 1);
            if (i == selected) {
                shapes_->circle(p.x, p.y, 9 * u, 2.4f, kPlanColor, 28);
                shapes_->disk(p.x, p.y, 3 * u, kPlanColor, 12);
                if (count > 1) text(label, p.x - 16 * u, p.y - 12 * u, 14.0f, kPlanColor);
                nodeHandles(p, at, pos);
            } else {
                const bool hover = std::hypot(mx - p.x, my - p.y) < 11.0f * u;
                const Color c{kPlanColor[0], kPlanColor[1], kPlanColor[2], hover ? 1.0f : 0.6f};
                shapes_->circle(p.x, p.y, 7 * u, 1.8f, c, 24);
                std::snprintf(label, sizeof(label), "%d  za %s  %.0f m/s", i + 1, formatTime(n.time - t).c_str(), length(n.dv));
                text(label, p.x + 11 * u, p.y - 10 * u, 14.0f, c);
                if (hover) {
                    mouseOverUi_ = true;   // nie dodawaj nowego manewru pod istniejącym
                    if (engine_.mousePressed(0) && nodeHandle_ < 0) pick = i;
                }
            }
        }
    }
    if (pick >= 0 && nodeHandle_ < 0) selectNode(pick);
}

// Uchwyty węzła (jak w Kerbalu): sześć symboli kierunków wokół węzła. Przeciągnięcie uchwytu od węzła dodaje prędkość w tym
// kierunku - im dalej odciągniesz mysz, tym szybciej rośnie (kwadratowo: mały ruch = precyzja, duży = setki m/s). Przeciągnięcie
// środka przesuwa węzeł po orbicie. p - węzeł na ekranie, at - stan statku w chwili węzła, pos - węzeł w układzie mapy.
void SpaceApp::nodeHandles(const MapPoint& p, const OrbitState& at, const DVec3& pos) {
    const float u = ui_, mx = static_cast<float>(engine_.input().mouseX), my = static_cast<float>(engine_.input().mouseY);
    const int index = selectedNode();
    ManeuverNode& node = sim_.nodes[static_cast<size_t>(index)];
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
        const double time = dragTimeAt(index, mx, my, 80.0f * u);
        if (time > 0.0 && std::abs(time - node.time) > 0.5) {
            node.time = time;
            selectedNodeTime_ = time;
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

// Panel "Planowanie manewru" na mapie: wybór manewru z listy, gotowe manewry wokół jednego ciała (okrąg w Pe/Ap,
// Hohmann, ustaw Ap/Pe, nachylenie - liczone od obecnej orbity albo od miejsca świeżo klikniętego węzła), przelot,
// korekta, asysta, spotkanie ze stopniem oraz ręczna edycja Δv i chwili wybranego zapłonu (+/- z powtarzaniem).
void SpaceApp::drawNodeEditor() {
    const float u = ui_;
    const float x = 12 * u, w = 330 * u, h = 434 * u, y = screenH_ - h - 12 * u;
    char b0[32];
    panel(x, y, w, h);
    const InputSnapshot& in = engine_.input();
    if (static_cast<float>(in.mouseX) < x + w && static_cast<float>(in.mouseY) > y) mouseOverUi_ = true;
    text("PLANOWANIE MANEWRU", x + 12 * u, y + 24 * u, 17.0f, kPlanColor);
    // Wybór manewru z listy: < 2/3 > (kolejne dodaje kliknięcie na torze).
    const int count = static_cast<int>(sim_.nodes.size()), sel = selectedNode();
    if (count > 1) {
        if (button(x + 222 * u, y + 8 * u, 24 * u, 22 * u, "<")) selectNode((sel + count - 1) % count);
        char nb[32];
        std::snprintf(nb, sizeof(nb), "%d / %d", sel + 1, count);
        textCentered(nb, x + 271 * u, y + 24 * u, 16.0f, kTextColor);
        if (button(x + 296 * u, y + 8 * u, 24 * u, 22 * u, ">")) selectNode((sel + 1) % count);
    }
    const OrbitState s = sim_.state();
    float by = y + 36 * u;
    // Skąd liczą guziki "wokół jednego ciała" (okręgi, Hohmann, Ap/Pe, nachylenie). Zwykle od obecnej orbity, a wynik zastępuje cały
    // plan. Gdy wybrany jest manewr 0 m/s (świeżo kliknięty na torze - "tu chcę manewr"), liczą od jego miejsca na zaplanowanym
    // torze (stan tuż przed nim, w strefie ciała, w której wtedy jest statek); wynik zastępuje ten manewr, wcześniejsze zostają.
    // Np. przelot na Rdzę + klik na torze przy Rdzy + "Okrąg w Pe" = wejście na orbitę Rdzy w perycentrum przelotu.
    struct PlanFrom {
        OrbitState s;
        int body;
        double t;
        int keep;   // ile manewrów przed wybranym zostaje
    };
    PlanFrom from{s, sim_.refBody(), sim_.time(), 0};
    if (sel >= 0 && length(sim_.nodes[static_cast<size_t>(sel)].dv) < 0.05) {
        const NodeSpot spot = nodeSpot(sel);
        if (spot.valid) from = {spot.at, spot.seg->body, spot.seg->tEnd, sel};
        else if (sel == 0) from = {sim_.nodeState(), sim_.refBody(), sim_.nodes.front().time, 0};
        // Kliknięty jeszcze przed strefą celu podróży (np. na torze wokół Zorzy tuż przed Rdzą), a tor za nim w nią wchodzi:
        // liczymy od wejścia w strefę celu - "Okrąg w Pe" ma wprowadzić na orbitę Rdzy, nie robić okręgu wokół gwiazdy.
        const int target = sim_.targetBody;
        if (from.body != target) {
            for (const TrajectorySegment& seg : plannedPath_) {
                if (seg.body != target || seg.tStart < sim_.nodes[static_cast<size_t>(sel)].time) continue;
                from = {seg.start, target, seg.tStart, sel};
                break;
            }
        }
    }
    const CelestialBody& fromBody = sim_.system().body(from.body);
    // Wynik planisty liczonego od `from`: zastępuje wybrany manewr i dalsze (były liczone dla starego toru).
    auto setNode = [&](const ManeuverNode& n) {
        if (from.keep == 0) {
            sim_.removeNode();   // zwalnia też blokadę kierunku trwającego zapłonu
            sim_.nodes.clear();
        } else {
            sim_.nodes.resize(static_cast<size_t>(from.keep));
        }
        sim_.nodes.push_back(n);
        selectNode(from.keep);
        pathTimer_ = 0.0f;
        if (from.keep > 0 || from.body != sim_.refBody()) {
            message("Manewr " + std::to_string(from.keep + 1) + ": w strefie " + fromBody.genitive, {0.75f, 0.88f, 1.0f, 1.0f});
        }
    };
    // Spotkanie, wyrównanie: od obecnej orbity, cały plan od nowa.
    auto setAll = [&](const ManeuverNode& n) {
        sim_.removeNode();
        sim_.nodes.assign(1, n);
        selectNode(0);
        pathTimer_ = 0.0f;
    };
    const bool flying = !sim_.landed() && !sim_.destroyed();
    const OrbitElements el = computeElements(from.s, fromBody.mu);
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Okrąg w Ap") && flying) {
        if (el.closed()) setNode(planner_.circularize(from.s, from.body, from.t, true));
        else message("Tor jest tu otwarty (przelot) - nie ma apocentrum; wejście na orbitę: \"Okrąg w Pe\"", {1.0f, 0.78f, 0.30f, 1.0f});
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Okrąg w Pe") && flying) {
        // Perycentrum pod powierzchnią (przelot celuje prawie w środek ciała): najpierw zapłon podnoszący je na bezpieczną wysokość
        // (zaraz za miejscem manewru), potem okrąg w nowym perycentrum - jak robi to autopilot przy wejściu na orbitę celu.
        const double safe = planner_.safePeriapsis(from.body);
        if (from.body != sim_.refBody() && fromBody.parent >= 0 && el.periapsis < safe * 0.95) {
            const double burn = from.t + 60.0;
            const ManeuverNode tune = planner_.refinePeriapsis(from.s, from.body, from.t, planner_.tunePeriapsis(from.s, from.body, burn, from.t, safe), safe);
            OrbitState after = propagatePerturbed(sim_.system(), from.body, from.s, from.t, tune.time - from.t);
            after.v += nodeDeltaV(tune, after);
            setNode(tune);
            sim_.nodes.push_back(planner_.circularize(after, from.body, tune.time, false));
            message("Perycentrum było pod powierzchnią: zapłon 1 podnosi je, zapłon 2 - okrąg", {0.75f, 0.88f, 1.0f, 1.0f});
        } else {
            setNode(planner_.circularize(from.s, from.body, from.t, false));
        }
    }
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Przelot O")) planTransfer();
    by += 34 * u;
    // Korekta liczy się w tle (planCorrection) - pełny model grawitacji, ok. 0,1 s.
    if (button(x + 12 * u, by, 98 * u, 28 * u, planJob_.valid() ? std::string("Liczę...") : std::string("Korekta"), planJob_.valid()) && flying) planCorrection();
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Wykonaj N", autopilot_.task() == AutoTask::ExecuteNode)) toggleAutopilot(AutoTask::ExecuteNode);
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Usuń")) removeSelectedNode();   // wybrany manewr (pozostałe zostają)
    // Asysta grawitacyjna: przelot do celu obok księżyca albo planety po drodze (planista sam wybiera, kogo minąć).
    by += 34 * u;
    const bool assist = assistPossible();
    if (button(x + 12 * u, by, 150 * u, 28 * u, assistJob_.valid() ? std::string("Liczę...") : std::string("Asysta"), assistJob_.valid())) planAssist();
    text(assist ? "przelot obok księżyca" : "cel: inna planeta", x + 170 * u, by + 12 * u, 13.0f, kDimColor);
    text(assist ? "lub planety = taniej" : "(Tab), start z orbity", x + 170 * u, by + 26 * u, 13.0f, kDimColor);
    // Docelowa wysokość orbity i manewry, które z niej korzystają (Hohmann = dwa węzły naraz).
    by += 36 * u;
    const CelestialBody& ref = fromBody;   // wysokość nad ciałem, przy którym liczą guziki (np. Rdza przy drugim manewrze)
    targetAltitude_ = std::clamp(targetAltitude_, sim_.chuteLands(from.body) ? 5000.0 : std::max(ref.atmosphere.height, ref.maxTerrain) + 1000.0,   // nisko: wejście w atmosferę
                                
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
        if (const auto p = planner_.hohmann(from.s, from.body, from.t, targetRadius, why)) {
            setNode(p->first);
            sim_.nodes.push_back(p->second);
        } else {
            refuse();
        }
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Ustaw Ap") && flying) {
        if (const auto n = planner_.setOppositeApsis(from.s, from.body, from.t, false, targetRadius, why)) setNode(*n);
        else refuse();
    }
    if (button(x + 220 * u, by, 98 * u, 28 * u, "Ustaw Pe") && flying) {
        if (const auto n = planner_.setOppositeApsis(from.s, from.body, from.t, true, targetRadius, why)) setNode(*n);
        else refuse();
    }
    // Spotkanie ze stopniem czekającym na orbicie.
    by += 34 * u;
    const bool canMeet = flying && sim_.parkedHere() && sim_.vessel().activeStage() == kLanderStage;
    if (button(x + 12 * u, by, 98 * u, 28 * u, "Spotkanie")) {
        if (!canMeet) {
            message("Spotkanie: potrzebny stopień 2 na orbicie tego samego ciała", {1.0f, 0.78f, 0.30f, 1.0f});
        } else if (const auto p = planner_.rendezvous(s, sim_.parkedState(), sim_.refBody(), sim_.time(), why)) {
            setAll(p->first);
            if (p->second.time > 0.0) sim_.nodes.push_back(p->second);
            else refuse();
        } else {
            refuse();
        }
    }
    if (button(x + 116 * u, by, 98 * u, 28 * u, "Wyrównaj")) {
        if (canMeet && stageApproach_.valid && sim_.nodes.empty()) setAll(planner_.matchVelocity(s, sim_.parkedState(), sim_.refBody(), sim_.time(), std::max(stageApproach_.time, sim_.time() + 30.0)));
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
        if (const auto n = planner_.changeInclination(from.s, from.body, from.t, targetInclination_ * kPi / 180.0, why)) setNode(*n);
        else refuse();
    }
    by += 44 * u;
    if (sim_.nodes.empty()) {
        text("Kliknij na torze lotu, aby dodać manewr.", x + 12 * u, by, 16.0f, kDimColor);
        text("Kolejne: klik na planowanym torze.", x + 12 * u, by + 20 * u, 16.0f, kDimColor);
        return;
    }
    const int index = selectedNode();
    ManeuverNode& n = sim_.nodes[static_cast<size_t>(index)];
    char b[128];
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
        selectedNodeTime_ = n.time;
        sortNodes();   // zmiana chwili mogła przestawić kolejność zapłonów (wybór idzie za manewrem - po czasie)
        pathTimer_ = 0.0f;
    }
    double total = 0.0;
    for (const ManeuverNode& m : sim_.nodes) total += length(m.dv);
    char zap[48] = "";
    if (const size_t k = sim_.nodes.size(); k > 1) {
        const bool few = k % 10 >= 2 && k % 10 <= 4 && (k % 100 < 12 || k % 100 > 14);   // 2-4 zapłony, 5+ zapłonów
        std::snprintf(zap, sizeof(zap), " (%zu %s)", k, few ? "zapłony" : "zapłonów");
    }
    std::snprintf(b, sizeof(b), "Razem %.1f m/s, silnik %s%s", total, formatBurnTime(sim_.vessel().burnTime(total)).c_str(), zap);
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
