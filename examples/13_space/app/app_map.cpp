// Mapa: orbity planet i statku, prognoza toru przez strefy wpływu, układ odniesienia, znaczniki. Edytor manewrów: app_node_editor.cpp.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "app/map_common.h"
#include "core/noise.h"
#include "feature/gui/gui.h"
#include "feature/gui/shape_overlay.h"
#include "sim/lagrange.h"

namespace space {

using namespace engine3d;
using namespace mapdetail;

std::string formatDistance(double m);
std::string formatTime(double s);

// UKŁAD ODNIESIENIA MAPY. Planety się poruszają, więc ten sam lot wygląda inaczej względem Modrej i względem gwiazdy. Całą trasę
// rysujemy w jednym układzie - inaczej odcinek ucieczki (wokół Modrej tam, gdzie jest teraz) nie łączyłby się z dalszym (zaczyna
// się tam, gdzie Modra będzie za kilka godzin). Blisko planety układem jest planeta, po oddaleniu widoku - ciało nadrzędne.
int SpaceApp::mapFrame() const {
    int f = mapFocus_ >= 0 ? mapFocus_ : sim_.refBody();
    const double halfView = mapDist_ * std::tan(kMapFov * 0.5);
    while (sim_.system().body(f).parent >= 0 && sim_.system().body(f).soi < halfView * 0.6) f = sim_.system().body(f).parent;
    return f;
}

// Czy ciało leży w układzie "frame" - idziemy w górę po rodzicach (księżyc -> planeta -> gwiazda) aż do korzenia.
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
    const float soi = static_cast<float>(b.soi / (p.depth * pixel)), rad = std::max(4.0f * ui_, static_cast<float>(b.radius / (p.depth * pixel)));
    shapes_->circle(p.x, p.y, rad, 1.4f, {b.color.x, b.color.y, b.color.z, 0.55f}, 32);
    if (soi > 14.0f * ui_ && soi < 4000.0f) shapes_->circle(p.x, p.y, soi, 1.0f, {b.color.x, b.color.y, b.color.z, 0.18f}, 72);
}

// Rzut perspektywiczny punktu (współrzędne bezwzględne, double) na ekran mapy. Kamera mapy krąży wokół środka
// (mapYaw_/mapPitch_/mapDist_); budujemy jej bazę (przód f, prawo r, góra u) i dzielimy przez głębokość z.
// Wszystko w double, bo odległości mapy sięgają setek milionów metrów - float zgubiłby szczegóły przy statku.
SpaceApp::MapPoint SpaceApp::mapProject(const DVec3& absolute) const {
    const DVec3 dir{std::cos(mapPitch_) * std::cos(mapYaw_), std::sin(mapPitch_), std::cos(mapPitch_) * std::sin(mapYaw_)};
    const DVec3 eye = mapFocusTarget() + mapFocusOffset_ + mapPan_ + dir * mapDist_;
    const DVec3 f = -dir, r = normalize(cross(f, DVec3{0.0, 1.0, 0.0})), u = cross(r, f);
    const DVec3 rel = absolute - eye;
    const double z = dot(rel, f);
    MapPoint p;
    p.depth = z;
    if (z < mapDist_ * 1e-3) return p;   // za kamerą (albo tuż przy niej) - nie rysujemy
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

// Zmiana środka mapy na ciało (albo statek: -1). Różnicę położeń zapamiętujemy w mapFocusOffset_, która potem
// zanika - widok dojeżdża płynnie zamiast skakać.
void SpaceApp::focusMap(int focus) {
    const DVec3 old = mapFocusTarget() + mapFocusOffset_ + mapPan_;
    mapFocus_ = focus;
    mapPan_ = {};
    mapFocusOffset_ = old - mapFocusTarget();   // zanika w updateMap - widok dojeżdża płynnie
    if (focus == kStar) mapDistTarget_ = 1.9e8;
    else if (focus >= 0) mapDistTarget_ = std::max(sim_.system().body(focus).radius * 5.0, sim_.system().body(focus).soi * 1.1);
    else mapDistTarget_ = sim_.refBody() == kStar ? 1.2e7 : std::max(6.0e5, length(sim_.state().r) * 2.6);
}

// Otwarcie mapy: od razu nowa prognoza toru; jeśli gracz nie ustawił widoku sam, środkiem jest ciało, wokół którego lecimy.
void SpaceApp::openMap() {
    pathTimer_ = 0.0f;
    mapFocusOffset_ = {};
    if (!mapAutoFocus_) return;   // gracz ustawił widok sam - zostaje
    focusMap(sim_.refBody() == kStar ? -1 : sim_.refBody());
    mapFocusOffset_ = {};
    mapDist_ = mapDistTarget_ = sim_.refBody() == kStar ? 1.6e8 : std::max(6.0e5, length(sim_.state().r) * 3.2);
}

// Co klatkę: odświeża prognozę toru (z mapą częściej, dla HUD rzadziej; czas liczenia ograniczony do ok. 10% czasu gry)
// i zbliżenia do celu, a na otwartej mapie - przesuwanie (prawy przycisk), obrót, oddalanie i płynne dojazdy kamery.
void SpaceApp::updateMap(float dt) {
    // Prognoza toru kilka razy na sekundę (na mapie i dla HUD: zbliżenie do celu).
    pathTimer_ -= dt;
    if (pathTimer_ <= 0.0f && !sim_.destroyed()) {
        pathTimer_ = map_ ? 0.12f : 0.6f;
        const auto started = std::chrono::steady_clock::now();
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
        // Daleki cel (lot do Szronu: dwie prognozy po ok. 20 ms) - rzadziej, żeby prognoza brała najwyżej ok. 10% czasu gry.
        const float spent = std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count();
        pathTimer_ = std::max(pathTimer_, spent * 10.0f);
    }
    if (!map_) return;
    const InputSnapshot& in = engine_.input();
    auto key = [&](const char* a) { return static_cast<double>(engine_.actionValue(a)); };
    if (dragging_ && engine_.mouseDown(2)) {
        // Przesuwanie: piksel pod kursorem zostaje pod kursorem (w płaszczyźnie środka mapy).
        const double scale = mapDist_ * 2.0 * std::tan(kMapFov * 0.5) / screenH_;
        const DVec3 dir{std::cos(mapPitch_) * std::cos(mapYaw_), std::sin(mapPitch_), std::cos(mapPitch_) * std::sin(mapYaw_)};
        const DVec3 r = normalize(cross(-dir, DVec3{0.0, 1.0, 0.0})), u = cross(r, -dir);
        mapPan_ += (u * static_cast<double>(mouseDY_) - r * static_cast<double>(mouseDX_)) * scale;
        mapAutoFocus_ = false;
    } else if (dragging_ && dragDistance_ > 6.0f) {   // mały ruch to kliknięcie, nie obrót
        mapYaw_ += mouseDX_ * 0.005;
        mapPitch_ += mouseDY_ * 0.005;
    }
    mapYaw_ += (key(kCamLeft) - key(kCamRight)) * dt * 1.4;
    mapPitch_ = std::clamp(mapPitch_ + (key(kCamUp) - key(kCamDown)) * dt * 1.0, -1.5, 1.5);
    mapDistTarget_ *= std::pow(3.0, (key(kCamOut) - key(kCamIn)) * dt);
    if (in.mouseWheelF != 0.0f) mapDistTarget_ *= std::pow(0.85, in.mouseWheelF);
    // Najdalej: cała orbita najdalszego ciała mieści się w kadrze (Szron krąży 450 mln m od Zorzy).
    double farthest = 0.0;
    for (const CelestialBody& b : sim_.system().bodies()) farthest = std::max(farthest, b.orbitRadius);
    mapDistTarget_ = std::clamp(mapDistTarget_, 5.0e4, std::max(4.0e8, farthest * 3.5));
    mapFocusOffset_ = mapFocusOffset_ * std::exp(-dt * 7.0);
    mapDist_ *= std::pow(mapDistTarget_ / mapDist_, 1.0 - std::exp(-dt * 8.0));
}

// Znacznik na mapie: kropka i podpis nad nią (pomijany, gdy punkt jest za kamerą).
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

// Rysuje odcinek prognozowanego toru jako łamaną: z próbek toru zaburzonego (co któraś, najwyżej ok. 600) albo
// z elipsy stożkowej. Każdy punkt (czas, położenie względem ciała odcinka) przechodzi przez segmentPoint na mapę;
// tor gaśnie z dala od statku, a linia przerywana (plan) liczy fazę kresek wzdłuż całej długości w pikselach.
void SpaceApp::drawOrbitPath(const TrajectorySegment& seg, bool first, const Color& color, bool dashed) {
    std::vector<std::pair<double, DVec3>> points;
    if (seg.samples.size() >= 2) {
        // Tor zaburzony: punkty prosto z próbek prognozy (najwyżej ok. 600 na odcinek - co któraś).
        const size_t stride = std::max<size_t>(1, seg.samples.size() / 600);
        for (size_t i = 0; i < seg.samples.size(); i += stride) points.emplace_back(seg.samples[i].t, seg.samples[i].r);
        points.emplace_back(seg.samples.back().t, seg.samples.back().r);
    }
    double nu0 = 0.0, nu1 = 0.0;
    anomalyRange(seg, nu0, nu1);
    // Stożkowa: punkty co równy kąt (gładko przy planecie) i co równy czas (gładko tam, gdzie planeta pod torem jedzie po orbicie).
    const int n = points.empty() ? 160 : -1, m = points.empty() ? 80 : -1;
    for (int i = 0; i <= n; ++i) {
        const double nu = nu0 + (nu1 - nu0) * i / n;
        if (1.0 + seg.elements.e * std::cos(nu) < 1e-4) continue;
        points.emplace_back(std::min(timeAtAnomaly(seg, nu), std::max(seg.tEnd, seg.tStart + (seg.elements.closed() ? seg.elements.period : 0.0))),
                            stateAtTrueAnomaly(seg.elements, nu).r);
    }
    const bool moving = m > 0 && seg.body != mapFrame() && seg.end != SegmentEnd::None && seg.end != SegmentEnd::Maneuver;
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

// Orbita planety/księżyca jako łamana z prawdziwych położeń z ostatniego obiegu (efemeryda), przesuniętych do
// obecnego położenia rodzica - orbita w pełnej grawitacji nie jest idealną elipsą.
void SpaceApp::drawBodyOrbit(int body, const Color& color) {
    const CelestialBody& b = sim_.system().body(body);
    const DVec3 center = sim_.system().absoluteState(b.parent, sim_.time()).r;
    // Prawdziwe położenia z ostatniego obiegu (efemeryda - orbity to lekko zmienne elipsy), względem obecnego położenia rodzica.
    const double period = 2.0 * kPi / b.angularSpeed;
    MapPoint prev;
    constexpr int n = 220;
    for (int i = 0; i <= n; ++i) {
        const double when = sim_.time() - period * i / n;   // ślad ciągnie się za planetą i blednie
        const MapPoint p = mapProject(center + sim_.system().relativeState(body, when).r);
        Color c = color;
        c[3] = 0.65f - 0.5f * static_cast<float>(i) / n;
        if (p.visible && prev.visible) shapes_->line(prev.x, prev.y, p.x, p.y, 1.3f, c);
        prev = p;
    }
}

// Szerokość miejsca na jeden guzik w pasku ciał nad mapą.
float SpaceApp::mapButtonSlot() const {
    return std::min(98.0f * ui_, (screenW_ - 560.0f * ui_) / static_cast<float>(sim_.system().count() + 2));
}

// Mapa układu: tło z gwiazdami, orbity ciał, ciała z podpisami, tor statku (obecny i po zaplanowanych zapłonach),
// punkty zbliżenia do celu, węzły manewrów i edytor zapłonu.
void SpaceApp::drawMap() {
    const float u = ui_;
    shapes_->rect(0, 0, screenW_, screenH_, {0.0008f, 0.0016f, 0.005f, 0.99f});
    for (int i = 0; i < 260; ++i) {   // gwiazdy tła
        const float x = static_cast<float>(noise::random01(i, 0, 0, 7)), y = static_cast<float>(noise::random01(i, 1, 0, 7));
        shapes_->disk(std::abs(x) * screenW_, std::abs(y) * screenH_, 0.8f + 0.7f * std::abs(x * y), {0.8f, 0.85f, 1.0f, 0.25f + 0.3f * std::abs(y)}, 6);
    }
    const double t = sim_.time();
    const SolarSystem& sys = sim_.system();
    for (int i = 0; i < sys.count(); ++i) {
        if (sys.body(i).parent < 0) continue;
        const Vec3 c = sys.body(i).color;
        drawBodyOrbit(i, {c.x, c.y, c.z, 1.0f});
    }
    // Ciała: tarcza oświetlona od gwiazdy, krąg strefy wpływu. Rozmiar z odległości OD KAMERY (perspektywa: dalsze mniejsze),
    // rysowane od najdalszego - bliższe przykrywa dalsze. Ciała za kamerą pomija mapProject.
    const double pixel = 2.0 * std::tan(kMapFov * 0.5) / screenH_;   // rozmiar piksela na jednostkę odległości
    std::vector<std::pair<double, int>> order;
    for (int i = 0; i < sys.count(); ++i) order.push_back({mapProject(sys.absoluteState(i, t).r).depth, i});
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (const auto& [depth, i] : order) {
        const CelestialBody& b = sys.body(i);
        const DVec3 pos = sys.absoluteState(i, t).r;
        const MapPoint p = mapProject(pos);
        if (!p.visible || p.depth < b.radius * 1.02) continue;   // kamera w środku ciała - nie zasłaniamy nim całego ekranu
        const float rad = std::max(4.0f * u, static_cast<float>(b.radius / (p.depth * pixel)));
        if (rad > 4.0f * screenH_) continue;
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
        const float soiPx = static_cast<float>(b.soi / (p.depth * pixel));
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
    // Punkt L1 między Modrą a Perłą (misja L1 albo cel Perła): tam przyciąganie obu ciał i obieg z Perłą się równoważą.
    if ((mission_ == MissionKind::Lagrange || sim_.targetBody == kMoon) && insideFrame(kHome, frame)) {
        const Color l1Color{1.0f, 0.85f, 0.35f, 0.95f};
        mapMarker(framePoint(kHome, lagrangeL1(sys, kMoon, t).r, t), "L1", l1Color, 4.0f);
        // Przelot do L1 zaplanowany (dwa zapłony): gdzie punkt będzie w chwili drugiego zapłonu - tam ma dojść tor.
        if (mission_ == MissionKind::Lagrange && sim_.nodes.size() >= 2) {
            const double ta = sim_.nodes[1].time;
            mapMarker(framePoint(kHome, lagrangeL1(sys, kMoon, ta).r, ta), "L1", l1Color, 4.0f);
        }
    }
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
        const std::vector<FlybyInfo> flybys = findFlybys(sys, path);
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
                afterNode = true;
                continue;
            }
            // Apsydy (przy małych na ekranie ciałach tylko by się zlewały).
            const bool mainPath = planned ? afterNode : sim_.nodes.empty();
            if (mainPath) {
                const double R = sys.body(seg.body).radius;
                const double tp = seg.elements.timeToPeriapsis, ta = seg.elements.timeToApoapsis;
                const bool large = seg.body == frame || sys.body(seg.body).soi / (mapDist_ * pixel) > 60.0 * u;
                // Tor zaburzony (próbki): najbliższe perycentrum i apocentrum PRAWDZIWEGO toru - pierwsze minimum / maksimum
                // odległości między próbkami, doprecyzowane złotym podziałem. Orbita chwilowa z początku długiego odcinka przy
                // silnych pływach pokazywałaby je w innym miejscu niż rysowana linia.
                const auto extremum = [&seg](bool highest, double& when, double& dist) {
                    const auto& p = seg.samples;
                    for (size_t i = 1; i + 1 < p.size(); ++i) {
                        const double d = length(p[i].r), a = length(p[i - 1].r), b = length(p[i + 1].r);
                        if (highest ? (d < a || d < b) : (d > a || d > b)) continue;
                        double lo = p[i - 1].t, hi = p[i + 1].t;
                        for (int k = 0; k < 40; ++k) {
                            const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
                            const double d1 = length(seg.at(m1).r), d2 = length(seg.at(m2).r);
                            const bool firstBetter = highest ? d1 > d2 : d1 < d2;
                            if (firstBetter) hi = m2;
                            else lo = m1;
                        }
                        when = 0.5 * (lo + hi);
                        dist = length(seg.at(when).r);
                        return true;
                    }
                    return false;
                };
                const bool sampled = seg.samples.size() >= 3;
                double peT = 0.0, peD = 0.0, apT = 0.0, apD = 0.0;
                const bool hasPe = sampled ? extremum(false, peT, peD)
                                           : tp >= 0.0 && seg.tStart + tp <= seg.tEnd + 1.0 && (peT = seg.tStart + tp, peD = seg.elements.periapsis, true);
                const bool hasAp = sampled ? extremum(true, apT, apD)
                                           : seg.elements.closed() && seg.tStart + ta <= seg.tEnd + 1.0 && (apT = seg.tStart + ta, apD = seg.elements.apoapsis, true);
                if (large && hasPe && peD > R) mapMarker(place(seg.at(peT).r, peT), "Pe " + formatDistance(peD - R), col, 3.5f);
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
                if (large && hasAp) mapMarker(place(seg.at(apT).r, apT), "Ap " + formatDistance(apD - R), col, 3.5f);
                const Color red{1.0f, 0.4f, 0.3f, 1.0f};
                const DVec3 last = place(seg.at(seg.tEnd).r, seg.tEnd);
                if (seg.end == SegmentEnd::Impact) mapMarker(last, "uderzenie za " + formatTime(seg.tEnd - t), red, 4.5f);
                // Przelot obok księżyca: ile prędkości (względem planety) statek zyska albo straci - podpowiedź do asysty grawitacyjnej.
                for (const FlybyInfo& f : flybys) {
                    if (f.body != seg.body || f.time < seg.tStart || f.time > seg.tEnd) continue;
                    if (mission_ == MissionKind::Lagrange && f.body == kMoon) continue;   // L1 leży w strefie Perły - to nie asysta
                    char label[64];
                    std::snprintf(label, sizeof(label), "asysta %+.0f m/s", f.gain);
                    const Color c = f.gain >= 0.0 ? Color{0.45f, 1.0f, 0.55f, 1.0f} : Color{1.0f, 0.62f, 0.35f, 1.0f};
                    // Pod podpisem perycentrum przy księżycu (tam tor zakręca).
                    const MapPoint mp = mapProject(place(seg.at(f.time).r, f.time));
                    if (mp.visible) textCentered(label, mp.x, mp.y + 20.0f * u, 15.0f, c);
                }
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
    // Manewry na torze: wybrany z uchwytami, pozostałe - znaczniki (app_node_editor.cpp).
    drawNodes();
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
    // Statek, ciała, Zamknij - między panelami po bokach (przy wielu ciałach guziki się zwężają).
    const float slot = mapButtonSlot(), bw = slot - 8 * u;
    float x = screenW_ * 0.5f - slot * 0.5f * static_cast<float>(sys.count() + 2);
    const float y = 14 * u;
    if (button(x, y, bw, 30 * u, "Statek", mapFocus_ < 0)) {
        mapAutoFocus_ = false;
        focusMap(-1);
    }
    x += slot;
    for (int i = 0; i < sys.count(); ++i) {
        if (button(x, y, bw, 30 * u, sys.body(i).name, mapFocus_ == i)) {
            mapAutoFocus_ = false;
            focusMap(i);
        }
        x += slot;
    }
    if (button(x, y, bw, 30 * u, "Zamknij")) map_ = false;
    drawNodeEditor();
    textCentered("przeciąganie myszą / strzałki - obrót     środkowy przycisk - przesuwanie     kółko / PageUp, PageDown - odległość", screenW_ * 0.5f, 62 * u, 15.0f, kDimColor);
    // Kliknięcie (bez przeciągania) na torze dodaje manewr - także na torze zaplanowanym za innymi manewrami.
    if (mapClick_ && !mouseOverUi_) pickOrbit();
}

} // namespace space
