// Mapa: orbity planet i statku, prognoza toru przez strefy wpływu, węzły manewru (tworzenie kliknięciem i edycja).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/space_app.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"

namespace space {

using namespace engine3d;

std::string formatDistance(double m);
std::string formatTime(double s);

namespace {
constexpr double kMapFov = 0.8;
const Color kPathColor{0.35f, 0.85f, 1.0f, 0.95f}, kPlanColor{1.0f, 0.72f, 0.25f, 0.95f}, kTextColor{0.92f, 0.95f, 1.0f, 1.0f}, kDimColor{0.62f, 0.69f, 0.78f, 1.0f};
// Kolory kolejnych odcinków toru (po zmianie strefy wpływu inny).
const Color kSegColors[4] = {{0.35f, 0.85f, 1.0f, 0.95f}, {0.65f, 1.0f, 0.45f, 0.95f}, {1.0f, 0.6f, 0.9f, 0.95f}, {1.0f, 0.85f, 0.4f, 0.95f}};

// Anomalia prawdziwa na końcu odcinka, "rozwinięta" (rośnie od początku).
void anomalyRange(const TrajectorySegment& seg, double& nu0, double& nu1) {
    nu0 = seg.elements.trueAnomaly;
    if (seg.elements.closed() && seg.tEnd - seg.tStart >= seg.elements.period * 0.999) {
        nu1 = nu0 + 2.0 * kPi;
        return;
    }
    nu1 = computeElements(seg.at(seg.tEnd), seg.elements.mu).trueAnomaly;
    if (seg.elements.closed()) {
        // Koniec odcinka mógł wypaść o ułamek obiegu dalej; elementy kołowe mają perycentrum nieokreślone - liczymy kąt wprost.
        const DVec3 a = seg.start.r, b = seg.at(seg.tEnd).r;
        double d = std::atan2(dot(cross(a, b), normalize(seg.elements.h)), dot(a, b));
        if (d <= 0.0) d += 2.0 * kPi;
        nu1 = nu0 + d;
    } else if (nu1 < nu0) {
        nu1 = nu0;
    }
}

// Chwila, w której statek jest w punkcie o anomalii nu ("rozwiniętej", rosnącej od początku odcinka).
double timeAtAnomaly(const TrajectorySegment& seg, double nu) {
    const OrbitElements& el = seg.elements;
    double t = -timeFromPeriapsis(el, el.trueAnomaly);
    if (el.closed()) {
        const double part = std::remainder(nu, 2.0 * kPi);
        t += timeFromPeriapsis(el, part) + std::round((nu - part) / (2.0 * kPi)) * el.period;
    } else {
        t += timeFromPeriapsis(el, nu);
    }
    return seg.tStart + t;
}
} // namespace

// UKŁAD ODNIESIENIA MAPY. Planety się poruszają, więc ten sam lot wygląda inaczej względem Modrej i względem gwiazdy. Całą trasę
// rysujemy w jednym układzie - inaczej odcinek ucieczki (wokół Modrej tam, gdzie jest teraz) nie łączyłby się z dalszym (zaczyna
// się tam, gdzie Modra będzie za kilka godzin). Blisko planety układem jest planeta, po oddaleniu widoku - ciało nadrzędne.
int SpaceApp::mapFrame() const {
    int f = mapFocus_ >= 0 ? mapFocus_ : sim_.refBody();
    const double halfView = mapDist_ * std::tan(kMapFov * 0.5);
    while (sim_.system().body(f).parent >= 0 && sim_.system().body(f).soi < halfView * 0.6) f = sim_.system().body(f).parent;
    return f;
}

bool SpaceApp::insideFrame(int body, int frame) const {
    for (int b = body; b >= 0; b = sim_.system().body(b).parent) {
        if (b == frame) return true;
    }
    return false;
}

// Punkt względem ciała w chwili `time` - na mapie: środek układu stoi tam, gdzie jest teraz, reszta porusza się względem niego.
DVec3 SpaceApp::framePoint(int body, const DVec3& rel, double time) const {
    const SolarSystem& sys = sim_.system();
    const int f = mapFrame();
    return sys.absoluteState(body, time).r + rel - sys.absoluteState(f, time).r + sys.absoluteState(f, sim_.time()).r;
}

// Punkt odcinka toru. Orbitę, po której statek krąży bez końca albo do zapłonu, rysujemy wokół ciała w jednym miejscu (inaczej
// w układzie gwiazdy byłaby spiralą): obecną tam, gdzie ciało jest teraz, przyszłą - gdzie będzie na jej początku.
DVec3 SpaceApp::segmentPoint(const TrajectorySegment& seg, bool first, const DVec3& rel, double time) const {
    const bool repeats = seg.elements.closed() && (seg.end == SegmentEnd::None || (first && seg.end == SegmentEnd::Maneuver));
    if (repeats && seg.body != mapFrame()) time = first ? sim_.time() : seg.tStart;
    return framePoint(seg.body, rel, time);
}

// Gdzie ciało będzie w chwili `time`: blade kółko (i strefa wpływu).
void SpaceApp::drawGhost(int body, double time) {
    const CelestialBody& b = sim_.system().body(body);
    const MapPoint p = mapProject(framePoint(body, {}, time));
    if (!p.visible) return;
    const double pixel = 2.0 * std::tan(kMapFov * 0.5) / screenH_;
    const float soi = static_cast<float>(b.soi / (mapDist_ * pixel)), rad = std::max(4.0f * ui_, static_cast<float>(b.radius / (mapDist_ * pixel)));
    shapes_->circle(p.x, p.y, rad, 1.4f, {b.color.x, b.color.y, b.color.z, 0.55f}, 32);
    if (soi > 14.0f * ui_ && soi < 4000.0f) shapes_->circle(p.x, p.y, soi, 1.0f, {b.color.x, b.color.y, b.color.z, 0.18f}, 72);
}

SpaceApp::MapPoint SpaceApp::mapProject(const DVec3& absolute) const {
    const DVec3 dir{std::cos(mapPitch_) * std::cos(mapYaw_), std::sin(mapPitch_), std::cos(mapPitch_) * std::sin(mapYaw_)};
    const DVec3 eye = mapFocusTarget() + mapFocusOffset_ + mapPan_ + dir * mapDist_;
    const DVec3 f = -dir, r = normalize(cross(f, DVec3{0.0, 1.0, 0.0})), u = cross(r, f);
    const DVec3 rel = absolute - eye;
    const double z = dot(rel, f);
    MapPoint p;
    if (z < mapDist_ * 1e-3) return p;
    const double k = screenH_ * 0.5 / std::tan(kMapFov * 0.5) / z;
    p.x = static_cast<float>(screenW_ * 0.5 + dot(rel, r) * k);
    p.y = static_cast<float>(screenH_ * 0.5 - dot(rel, u) * k);
    p.visible = p.x > -20000.0f && p.x < 20000.0f && p.y > -20000.0f && p.y < 20000.0f;
    return p;
}

// Środek mapy: statek albo wybrane ciało.
DVec3 SpaceApp::mapFocusTarget() const {
    if (mapFocus_ >= 0) return sim_.system().absoluteState(mapFocus_, sim_.time()).r;
    return sim_.system().absoluteState(sim_.refBody(), sim_.time()).r + sim_.state().r;
}

void SpaceApp::focusMap(int focus) {
    const DVec3 old = mapFocusTarget() + mapFocusOffset_ + mapPan_;
    mapFocus_ = focus;
    mapPan_ = {};
    mapFocusOffset_ = old - mapFocusTarget();   // zanika w updateMap - widok dojeżdża płynnie
    if (focus == kStar) mapDistTarget_ = 1.9e8;
    else if (focus >= 0) mapDistTarget_ = std::max(sim_.system().body(focus).radius * 5.0, sim_.system().body(focus).soi * 1.1);
    else mapDistTarget_ = sim_.refBody() == kStar ? 1.2e7 : std::max(6.0e5, length(sim_.state().r) * 2.6);
}

void SpaceApp::openMap() {
    pathTimer_ = 0.0f;
    mapFocusOffset_ = {};
    if (!mapAutoFocus_) return;   // gracz ustawił widok sam - zostaje
    focusMap(sim_.refBody() == kStar ? -1 : sim_.refBody());
    mapFocusOffset_ = {};
    mapDist_ = mapDistTarget_ = sim_.refBody() == kStar ? 1.6e8 : std::max(6.0e5, length(sim_.state().r) * 3.2);
}

void SpaceApp::updateMap(float dt) {
    // Prognoza toru kilka razy na sekundę (na mapie i dla HUD: zbliżenie do celu).
    pathTimer_ -= dt;
    if (pathTimer_ <= 0.0f && !sim_.destroyed()) {
        pathTimer_ = map_ ? 0.12f : 0.6f;
        if (sim_.landed()) {
            path_.clear();
            plannedPath_.clear();
            approach_ = {};
        } else {
            path_ = sim_.predict(false, 5);
            plannedPath_ = sim_.nodes.empty() ? std::vector<TrajectorySegment>{} : sim_.predict(true, 7);
            approachTarget_ = sim_.targetBody;
            stageApproach_ = {};
            if (sim_.parkedHere() && sim_.vessel().activeStage() == kLanderStage) {
                stageApproach_ = TrajectoryPredictor(sim_.system()).closestToOrbit(plannedPath_.empty() ? path_ : plannedPath_, sim_.refBody(), sim_.parkedState(), sim_.time());
            }
            approach_ = TrajectoryPredictor(sim_.system()).closestApproach(plannedPath_.empty() ? path_ : plannedPath_, sim_.targetBody);
        }
    }
    if (!map_) return;
    const InputSnapshot& in = engine_.input();
    auto key = [&](const char* a) { return engine_.actionDown(a) ? 1.0 : 0.0; };
    if (dragging_ && engine_.mouseDown(2)) {
        // Przesuwanie: piksel pod kursorem zostaje pod kursorem (w płaszczyźnie środka mapy).
        const double scale = mapDist_ * 2.0 * std::tan(kMapFov * 0.5) / screenH_;
        const DVec3 dir{std::cos(mapPitch_) * std::cos(mapYaw_), std::sin(mapPitch_), std::cos(mapPitch_) * std::sin(mapYaw_)};
        const DVec3 r = normalize(cross(-dir, DVec3{0.0, 1.0, 0.0})), u = cross(r, -dir);
        mapPan_ += (u * static_cast<double>(mouseDY_) - r * static_cast<double>(mouseDX_)) * scale;
        mapAutoFocus_ = false;
    } else if (dragging_ && dragDistance_ > 4.0f) {   // mały ruch to kliknięcie, nie obrót
        mapYaw_ += mouseDX_ * 0.005;
        mapPitch_ += mouseDY_ * 0.005;
    }
    mapYaw_ += (key(kCamLeft) - key(kCamRight)) * dt * 1.4;
    mapPitch_ = std::clamp(mapPitch_ + (key(kCamUp) - key(kCamDown)) * dt * 1.0, -1.5, 1.5);
    mapDistTarget_ *= std::pow(3.0, (key(kCamOut) - key(kCamIn)) * dt);
    if (in.mouseWheelF != 0.0f) mapDistTarget_ *= std::pow(0.85, in.mouseWheelF);
    mapDistTarget_ = std::clamp(mapDistTarget_, 5.0e4, 4.0e8);
    mapFocusOffset_ = mapFocusOffset_ * std::exp(-dt * 7.0);
    mapDist_ *= std::pow(mapDistTarget_ / mapDist_, 1.0 - std::exp(-dt * 8.0));
}

void SpaceApp::mapMarker(const DVec3& absolute, const std::string& label, const Color& color, float size) {
    const MapPoint p = mapProject(absolute);
    if (!p.visible) return;
    shapes_->disk(p.x, p.y, size * ui_, color, 14);
    if (!label.empty()) textCentered(label, p.x, p.y - 8 * ui_ - size * ui_, 15.0f, color);
}

// Planeta na mapie: półkula z wierzchołków - kolor lądu i morza z terenu, dzień i noc z kierunku słońca.
void SpaceApp::drawMapPlanet(int body, float cx, float cy, float rad, const DVec3& sun) {
    const CelestialBody& b = sim_.system().body(body);
    const PlanetTerrain& terr = sim_.terrain(body);
    const DVec3 dir{std::cos(mapPitch_) * std::cos(mapYaw_), std::sin(mapPitch_), std::cos(mapPitch_) * std::sin(mapYaw_)};
    const DVec3 r = normalize(cross(-dir, DVec3{0.0, 1.0, 0.0})), u = cross(r, -dir);
    const bool detail = rad > 30.0f;
    const int rings = detail ? 18 : 6, segs = detail ? 56 : 20;
    std::vector<Color> colors(static_cast<size_t>((rings + 1) * segs));
    std::vector<std::array<float, 2>> pts(colors.size());
    for (int i = 0; i <= rings; ++i) {
        const double k = std::sin(kPi * 0.5 * i / rings);
        for (int s = 0; s < segs; ++s) {
            const double a = 2.0 * kPi * s / segs, x = k * std::cos(a), y = k * std::sin(a);
            const DVec3 d = r * x + u * y + dir * std::sqrt(std::max(0.0, 1.0 - k * k));
            Vec3 c = b.color * 0.32f;
            if (detail) {
                const double h = terr.solidHeight(d);
                if (body == kHome) c = h < 0.0 ? Vec3{0.015f, 0.06f, 0.17f} : engine3d::lerp({0.06f, 0.11f, 0.03f}, {0.30f, 0.25f, 0.16f}, static_cast<float>(std::min(1.0, h / 2200.0)));
                else if (body == kInner || body == kInnerMoon) c = engine3d::lerp(b.color * 0.06f, b.color * 0.30f, static_cast<float>(std::clamp(0.5 + h / (b.maxTerrain * 1.2), 0.0, 1.0)));
                else c = engine3d::lerp(b.color * 0.12f, b.color * 0.5f, static_cast<float>(std::clamp(0.5 + h / (b.maxTerrain * 1.2), 0.0, 1.0)));
            }
            const float light = 0.06f + 1.25f * static_cast<float>(std::max(0.0, dot(d, sun)));
            const size_t idx = static_cast<size_t>(i * segs + s);
            colors[idx] = {std::min(1.0f, c.x * light), std::min(1.0f, c.y * light), std::min(1.0f, c.z * light), 1.0f};
            pts[idx] = {cx + static_cast<float>(x) * rad, cy - static_cast<float>(y) * rad};
        }
    }
    for (int i = 0; i < rings; ++i) {
        for (int s = 0; s < segs; ++s) {
            const size_t a = static_cast<size_t>(i * segs + s), a1 = static_cast<size_t>(i * segs + (s + 1) % segs), c = a + static_cast<size_t>(segs), d = a1 + static_cast<size_t>(segs);
            shapes_->triangle(pts[a], pts[c], pts[d], colors[a], colors[c], colors[d]);
            shapes_->triangle(pts[a], pts[d], pts[a1], colors[a], colors[d], colors[a1]);
        }
    }
}

void SpaceApp::drawOrbitPath(const TrajectorySegment& seg, bool first, const Color& color, bool dashed) {
    double nu0, nu1;
    anomalyRange(seg, nu0, nu1);
    // Punkty co równy kąt (gładko przy planecie) i co równy czas (gładko tam, gdzie planeta pod torem jedzie po swojej orbicie).
    std::vector<std::pair<double, DVec3>> points;
    constexpr int n = 160, m = 80;
    for (int i = 0; i <= n; ++i) {
        const double nu = nu0 + (nu1 - nu0) * i / n;
        if (1.0 + seg.elements.e * std::cos(nu) < 1e-4) continue;
        points.emplace_back(std::min(timeAtAnomaly(seg, nu), std::max(seg.tEnd, seg.tStart + (seg.elements.closed() ? seg.elements.period : 0.0))),
                            stateAtTrueAnomaly(seg.elements, nu).r);
    }
    const bool moving = seg.body != mapFrame() && seg.end != SegmentEnd::None && seg.end != SegmentEnd::Maneuver;
    if (moving) {
        for (int i = 0; i <= m; ++i) {
            const double t = seg.tStart + (seg.tEnd - seg.tStart) * i / m;
            points.emplace_back(t, seg.at(t).r);
        }
        std::sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }
    MapPoint prev;
    float walked = 0.0f;   // długość w pikselach - kreski równej długości także na sklejonych odcinkach
    for (size_t i = 0; i < points.size(); ++i) {
        const MapPoint p = mapProject(segmentPoint(seg, first, points[i].second, points[i].first));
        // Jaśniej przy statku, ciemniej dalej - widać kierunek lotu.
        Color c = color;
        c[3] *= 1.0f - 0.6f * static_cast<float>(i) / static_cast<float>(points.size());
        if (p.visible && prev.visible) {
            const float len = std::hypot(p.x - prev.x, p.y - prev.y), dash = 9.0f * ui_;
            if (!dashed) {
                shapes_->line(prev.x, prev.y, p.x, p.y, 2.0f, c);
            } else if (len < 6000.0f) {
                for (float at = 0.0f; at < len;) {
                    const float phase = std::fmod(walked + at, 2.0f * dash);
                    const float step = std::min(len - at, (phase < dash ? dash - phase : 2.0f * dash - phase) + 0.01f);
                    if (phase < dash) {
                        const float k0 = at / len, k1 = (at + step) / len;
                        shapes_->line(prev.x + (p.x - prev.x) * k0, prev.y + (p.y - prev.y) * k0, prev.x + (p.x - prev.x) * k1, prev.y + (p.y - prev.y) * k1, 2.0f, c);
                    }
                    at += step;
                }
            }
            walked += len;
        }
        prev = p;
    }
}

void SpaceApp::drawBodyOrbit(int body, const Color& color) {
    const CelestialBody& b = sim_.system().body(body);
    const DVec3 center = sim_.system().absoluteState(b.parent, sim_.time()).r;
    const double phase = b.phase0 + b.angularSpeed * sim_.time();
    MapPoint prev;
    constexpr int n = 220;
    for (int i = 0; i <= n; ++i) {
        const double a = phase - 2.0 * kPi * i / n;   // ślad ciągnie się za planetą i blednie
        const MapPoint p = mapProject(center + DVec3{std::cos(a), 0.0, -std::sin(a)} * b.orbitRadius);
        Color c = color;
        c[3] = 0.65f - 0.5f * static_cast<float>(i) / n;
        if (p.visible && prev.visible) shapes_->line(prev.x, prev.y, p.x, p.y, 1.3f, c);
        prev = p;
    }
}

void SpaceApp::drawMap() {
    const float u = ui_;
    shapes_->rect(0, 0, screenW_, screenH_, {0.0008f, 0.0016f, 0.005f, 0.99f});
    for (int i = 0; i < 260; ++i) {   // gwiazdy tła
        const float x = std::fmod(std::sin(static_cast<float>(i) * 12.9898f) * 43758.5f, 1.0f), y = std::fmod(std::sin(static_cast<float>(i) * 78.233f) * 12543.7f, 1.0f);
        shapes_->disk(std::abs(x) * screenW_, std::abs(y) * screenH_, 0.8f + 0.7f * std::abs(x * y), {0.8f, 0.85f, 1.0f, 0.25f + 0.3f * std::abs(y)}, 6);
    }
    const double t = sim_.time();
    const SolarSystem& sys = sim_.system();
    for (int i = 0; i < sys.count(); ++i) {
        if (sys.body(i).parent < 0) continue;
        const Vec3 c = sys.body(i).color;
        drawBodyOrbit(i, {c.x, c.y, c.z, 1.0f});
    }
    // Ciała: tarcza oświetlona od gwiazdy, krąg strefy wpływu.
    const double pixel = 2.0 * std::tan(kMapFov * 0.5) / screenH_;   // rozmiar piksela na jednostkę odległości
    for (int i = 0; i < sys.count(); ++i) {
        const CelestialBody& b = sys.body(i);
        const DVec3 pos = sys.absoluteState(i, t).r;
        const MapPoint p = mapProject(pos);
        if (!p.visible) continue;
        const float rad = std::max(4.0f * u, static_cast<float>(b.radius / (mapDist_ * pixel)));
        const Vec3 c = b.color;
        if (b.atmosphere.height > 0.0) {
            const float ra = rad * static_cast<float>(1.0 + b.atmosphere.height / b.radius);
            shapes_->disk(p.x, p.y, ra, {c.x, c.y, c.z, 0.05f}, 64);
        }
        if (i == kStar) {
            shapes_->disk(p.x, p.y, rad, {1.0f, 0.93f, 0.65f, 1.0f}, 64);
            shapes_->disk(p.x, p.y, rad * 1.8f, {1.0f, 0.8f, 0.4f, 0.12f}, 64);
        } else {
            drawMapPlanet(i, p.x, p.y, rad, normalize(-pos));
        }
        const float soiPx = static_cast<float>(b.soi / (mapDist_ * pixel));
        if (i != kStar && soiPx > 24.0f * u && soiPx < 4000.0f) shapes_->circle(p.x, p.y, soiPx, 1.0f, {c.x, c.y, c.z, 0.22f}, 96);
        const bool target = i == sim_.targetBody;
        // Z daleka księżyc zlewa się z planetą - wtedy podpis ma tylko planeta (chyba że księżyc jest celem).
        if (b.parent > 0 && !target) {
            const MapPoint pp = mapProject(sys.absoluteState(b.parent, t).r);
            if (std::hypot(p.x - pp.x, p.y - pp.y) < 26.0f * u) continue;
        }
        textCentered(b.name, p.x, p.y + rad + 20 * u, target ? 20.0f : 17.0f, {c.x, c.y, c.z, 1.0f});
        if (target) shapes_->circle(p.x, p.y, rad + 7 * u, 1.6f, {1.0f, 0.45f, 0.75f, 0.9f}, 40);
    }

    const DVec3 shipPos = sys.absoluteState(sim_.refBody(), t).r + sim_.state().r;
    const int frame = mapFrame();
    // Stopień czekający na orbicie: jego orbita i położenie.
    if (sim_.parked().exists && insideFrame(sim_.parked().body, frame)) {
        const ParkedStage& ps = sim_.parked();
        TrajectorySegment orbit;
        orbit.body = ps.body;
        orbit.start = sim_.parkedState();
        orbit.tStart = t;
        orbit.elements = computeElements(orbit.start, sys.body(ps.body).mu);
        orbit.tEnd = t + (orbit.elements.closed() ? orbit.elements.period : 0.0);
        const Color stageColor{0.80f, 0.70f, 1.0f, 0.8f};
        if (orbit.elements.closed()) drawOrbitPath(orbit, true, {stageColor[0], stageColor[1], stageColor[2], 0.5f}, false);
        const bool large = ps.body == frame || sys.body(ps.body).soi / (mapDist_ * pixel) > 60.0 * u;
        if (large) mapMarker(framePoint(ps.body, orbit.start.r, t), "Stopień 2", stageColor, 4.5f);
        // Spotkanie: gdzie będzie statek, a gdzie stopień.
        if (large && stageApproach_.valid && !sim_.landed()) {
            for (const auto& seg : plannedPath_.empty() ? path_ : plannedPath_) {
                if (seg.body != ps.body || stageApproach_.time < seg.tStart || (stageApproach_.time > seg.tEnd && seg.end != SegmentEnd::None)) continue;
                const DVec3 a = framePoint(ps.body, seg.at(stageApproach_.time).r, t);
                const DVec3 b = framePoint(ps.body, propagate(orbit.start, orbit.elements.mu, stageApproach_.time - t).r, t);
                mapMarker(a, "spotkanie " + formatDistance(stageApproach_.distance) + " za " + formatTime(stageApproach_.time - t), stageColor, 3.5f);
                mapMarker(b, "", stageColor, 3.5f);
                break;
            }
        }
    }
    auto drawPath = [&](const std::vector<TrajectorySegment>& path, bool planned) {
        int k = 0;
        bool afterNode = false;
        for (size_t i = 0; i < path.size(); ++i) {
            const TrajectorySegment& seg = path[i];
            const bool first = i == 0;
            if (!insideFrame(seg.body, frame)) break;   // tor opuszcza układ mapy - dalszą część widać po oddaleniu
            auto place = [&](const DVec3& rel, double time) { return segmentPoint(seg, first, rel, time); };
            Color col = planned && afterNode ? kPlanColor : kSegColors[std::min(k, 3)];
            if (!planned && !sim_.nodes.empty()) col[3] *= 0.35f;
            if (!planned || afterNode) drawOrbitPath(seg, first, col, planned);
            if (planned && seg.end == SegmentEnd::Maneuver) {
                // Do zapłonu statek krąży razem z planetą: pokazujemy drogę planety do tego miejsca.
                if (first && seg.body != frame) {
                    MapPoint prev;
                    for (int j = 0; j <= 60; ++j) {
                        const MapPoint p = mapProject(framePoint(seg.body, {}, t + (seg.tEnd - t) * j / 60.0));
                        if (p.visible && prev.visible) shapes_->line(prev.x, prev.y, p.x, p.y, 1.6f, {kPlanColor[0], kPlanColor[1], kPlanColor[2], 0.45f});
                        prev = p;
                    }
                    drawGhost(seg.body, seg.tEnd);
                }
                // Drugi i dalsze węzły (pierwszy ma większy znacznik niżej).
                if (afterNode) mapMarker(place(seg.at(seg.tEnd).r, seg.tEnd), "manewr 2 za " + formatTime(seg.tEnd - t), kPlanColor, 5.0f);
                afterNode = true;
                continue;
            }
            // Apsydy (przy małych na ekranie ciałach tylko by się zlewały).
            const bool mainPath = planned ? afterNode : sim_.nodes.empty();
            if (mainPath) {
                const double R = sys.body(seg.body).radius;
                const double tp = seg.elements.timeToPeriapsis, ta = seg.elements.timeToApoapsis;
                const bool large = seg.body == frame || sys.body(seg.body).soi / (mapDist_ * pixel) > 60.0 * u;
                if (large && tp >= 0.0 && seg.tStart + tp <= seg.tEnd + 1.0 && seg.elements.periapsis > R) {
                    mapMarker(place(stateAtTrueAnomaly(seg.elements, 0.0).r, seg.tStart + tp), "Pe " + formatDistance(seg.elements.periapsis - R), col, 3.5f);
                }
                // Węzły orbity: tu statek przecina równik (płaszczyznę, w której krążą planety) - tu zmienia się nachylenie.
                if (large && seg.elements.closed() && seg.elements.inclination > 0.5 * kPi / 180.0 && seg.elements.inclination < 179.5 * kPi / 180.0) {
                    for (const double side : {1.0, -1.0}) {
                        const DVec3 dir = seg.elements.ascendingNode * side;
                        const double nu = std::atan2(dot(dir, seg.elements.qDir), dot(dir, seg.elements.eDir));
                        char label[48];
                        std::snprintf(label, sizeof(label), side > 0.0 ? "węzeł wstępujący %.0f°" : "węzeł zstępujący", seg.elements.inclination * 180.0 / kPi);
                        mapMarker(place(stateAtTrueAnomaly(seg.elements, nu).r, t), label, {0.85f, 0.55f, 1.0f, 0.9f}, 3.0f);
                    }
                }
                if (large && seg.elements.closed() && seg.tStart + ta <= seg.tEnd + 1.0) {
                    mapMarker(place(stateAtTrueAnomaly(seg.elements, kPi).r, seg.tStart + ta), "Ap " + formatDistance(seg.elements.apoapsis - R), col, 3.5f);
                }
                const Color red{1.0f, 0.4f, 0.3f, 1.0f};
                const DVec3 last = place(seg.at(seg.tEnd).r, seg.tEnd);
                if (seg.end == SegmentEnd::Impact) mapMarker(last, "uderzenie za " + formatTime(seg.tEnd - t), red, 4.5f);
                if (seg.end == SegmentEnd::SoiExit) {
                    // W szerszym układzie tor biegnie dalej bez przerwy; podpis tylko tam, gdzie linia naprawdę się kończy.
                    if (seg.body == frame) mapMarker(last, "dalej za strefą - oddal widok", col, 3.0f);
                    else drawGhost(seg.body, seg.tEnd);
                }
                if (seg.end == SegmentEnd::SoiEnter) {
                    drawGhost(seg.nextBody, seg.tEnd);
                    mapMarker(last, sys.body(seg.nextBody).name + " za " + formatTime(seg.tEnd - t), {0.6f, 1.0f, 0.5f, 1.0f}, 4.5f);
                }
            }
            ++k;
        }
    };
    if (!sim_.landed() && !sim_.destroyed()) {
        drawPath(path_, false);
        if (!plannedPath_.empty()) drawPath(plannedPath_, true);
        // Zbliżenie do celu: gdzie będzie statek i gdzie cel.
        if (approach_.valid && approach_.distance > sys.body(sim_.targetBody).soi && approach_.distance < sys.body(sim_.targetBody).orbitRadius * 0.5) {
            const auto& path = plannedPath_.empty() ? path_ : plannedPath_;
            for (const auto& seg : path) {
                if (seg.body != sys.body(sim_.targetBody).parent || approach_.time < seg.tStart || approach_.time > seg.tEnd) continue;
                if (!insideFrame(seg.body, frame)) break;
                const DVec3 a = framePoint(seg.body, seg.at(approach_.time).r, approach_.time), b = framePoint(sim_.targetBody, {}, approach_.time);
                const MapPoint pa = mapProject(a), pb = mapProject(b);
                const Color pink{1.0f, 0.45f, 0.75f, 0.9f};
                if (pa.visible && pb.visible) shapes_->line(pa.x, pa.y, pb.x, pb.y, 1.2f, pink);
                mapMarker(b, "cel: " + formatDistance(approach_.distance), pink, 4.0f);
                mapMarker(a, "", pink, 3.0f);
                break;
            }
        }
    }
    // Węzeł manewru na torze.
    if (!sim_.nodes.empty() && !sim_.landed()) {
        const OrbitState at = propagate(sim_.state(), sim_.ref().mu, sim_.nodes.front().time - t);
        const DVec3 pos = framePoint(sim_.refBody(), at.r, insideFrame(sim_.refBody(), frame) ? sim_.nodes.front().time : t);
        const MapPoint p = mapProject(pos);
        if (p.visible) {
            shapes_->circle(p.x, p.y, 9 * u, 2.4f, kPlanColor, 28);
            shapes_->disk(p.x, p.y, 3 * u, kPlanColor, 12);
            // Kierunek zapłonu.
            const DVec3 dv = nodeDeltaV(sim_.nodes.front(), at);
            if (length(dv) > 0.01) {
                const MapPoint q = mapProject(pos + normalize(dv) * mapDist_ * 0.05);
                if (q.visible) shapes_->line(p.x, p.y, q.x, q.y, 2.0f, kPlanColor);
            }
        }
    }
    // Statek: trójkąt w kierunku lotu.
    const MapPoint sp = mapProject(shipPos);
    if (sp.visible) {
        const MapPoint sv = mapProject(shipPos + normalize(sim_.state().v + DVec3{1e-9, 0, 0}) * mapDist_ * 0.01);
        const float ang = std::atan2(sv.y - sp.y, sv.x - sp.x), m = 10 * u;
        auto pt = [&](float a, float k) { return std::array<float, 2>{sp.x + std::cos(ang + a) * m * k, sp.y + std::sin(ang + a) * m * k}; };
        shapes_->triangle(pt(0.0f, 1.2f), pt(2.5f, 1.0f), pt(-2.5f, 1.0f), {1.0f, 1.0f, 1.0f, 1.0f});
        // Dziób: pomarańczowa kreska (trójkąt pokazuje kierunek lotu, kreska - dokąd statek jest obrócony).
        const MapPoint nose = mapProject(shipPos + sim_.forward() * mapDist_ * 0.035);
        if (nose.visible) shapes_->line(sp.x, sp.y, nose.x, nose.y, 2.4f, {1.0f, 0.72f, 0.15f, 1.0f});
    }

    // Wybór środka mapy.
    float x = screenW_ * 0.5f - 49.0f * static_cast<float>(sys.count() + 2) * u;   // Statek, ciała, Zamknij
    const float y = 14 * u;
    if (button(x, y, 90 * u, 30 * u, "Statek", mapFocus_ < 0)) {
        mapAutoFocus_ = false;
        focusMap(-1);
    }
    x += 98 * u;
    for (int i = 0; i < sys.count(); ++i) {
        if (button(x, y, 90 * u, 30 * u, sys.body(i).name, mapFocus_ == i)) {
            mapAutoFocus_ = false;
            focusMap(i);
        }
        x += 98 * u;
    }
    if (button(x, y, 90 * u, 30 * u, "Zamknij M")) map_ = false;
    drawNodeEditor();
    textCentered("przeciąganie myszą / strzałki - obrót     środkowy przycisk - przesuwanie     kółko / PageUp, PageDown - odległość", screenW_ * 0.5f, 62 * u, 15.0f, kDimColor);
    // Kliknięcie (bez przeciągania) na torze dodaje węzeł.
    if (engine_.mouseReleased(0) && dragging_ && dragDistance_ <= 4.0f && !mouseOverUi_) pickOrbit();
}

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
