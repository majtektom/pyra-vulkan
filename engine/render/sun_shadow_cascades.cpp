#include "render/sun_shadow_cascades.h"

#include "core/env.h"
#include "render/render_types.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace engine3d {

namespace {

// Zapas casterów świeżo rysowanej dalekiej kaskady (clip; 0,04 = ok. 40 tekseli): kamera może się trochę przesunąć,
// a mapa dalej obejmuje wszystkich odbiorców (bez niego przy ruchu kamery prawie nigdy się nie mieściła).
constexpr float kReuseMargin = 0.04f;
// Słońce obrócone o więcej niż 0,1 stopnia (przyspieszony czas) - stara mapa zmieniłaby kierunek cieni skokiem.
constexpr float kMaxSunTurnCos = 0.9999985f;
// Shader miesza ostatnie 10% kaskady z następną (shadow_pcf.slang), więc następna ma odbiorców już od 90% poprzedniej.
constexpr float kBlendStart = 0.9f;
constexpr float kTexelClip = 2.0f / static_cast<float>(kShadowMapSize);   // teksel mapy w jednostkach clip

// Szerokość kaskady w świecie: wiersz x macierzy ortogonalnej ma długość 2 / szerokość.
float cascadeWidth(const Matrix4& m) {
    return 2.0f / std::max(length(Vec3{m.values[0], m.values[4], m.values[8]}), 1e-6f);
}

// Zapas dalekiej kaskady w głębokości (jednostki świata).
float depthSlackOf(const Matrix4& m) { return 0.5f * kReuseMargin * cascadeWidth(m); }

// Macierz widok-rzut jednej kaskady: rzut ortogonalny (promienie słońca są równoległe) obejmujący kulę opisaną na
// wycinku widoku kamery między splitNear a splitFar (ułamki odcinka między płaszczyznami narożników).
Matrix4 cascadeMatrix(const std::array<Vec3, 8>& corners, const Vec3& towardSun, float splitNear, float splitFar) {
    std::array<Vec3, 8> slice{};
    for (int i = 0; i < 4; ++i) {
        slice[i] = lerp(corners[i], corners[i + 4], splitNear);
        slice[i + 4] = lerp(corners[i], corners[i + 4], splitFar);
    }
    Vec3 center{};
    for (const Vec3& p : slice) center = center + p;
    center = center * (1.0f / static_cast<float>(slice.size()));

    // Kula nie zmienia rozmiaru przy obrocie kamery, więc skala mapy cieni jest stała (zaokrąglenie do 1/16 - drobne
    // zmiany promienia też jej nie zmieniają).
    float radius = 8.0f;
    for (const Vec3& p : slice) radius = std::max(radius, length(p - center));
    radius = std::ceil(radius * 16.0f) / 16.0f;

    // Osie układu światła. Gdy słońce jest prawie w zenicie, pomocnicza oś "góra" musi być inna niż Y, inaczej iloczyn
    // wektorowy da zero.
    const Vec3 up = std::abs(towardSun.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const Vec3 lightForward = normalize(towardSun * -1.0f);
    const Vec3 lightRight = normalize(cross(lightForward, up));
    const Vec3 lightUp = cross(lightRight, lightForward);
    // Stabilizacja: środek przesuwamy tylko o całe teksele. Bez tego przy każdym ruchu kamery krawędzie cieni padałyby
    // na inne teksele i "pełzały".
    const float texel = (radius * 2.0f) / static_cast<float>(kShadowMapSize);
    const float x = dot(center, lightRight), y = dot(center, lightUp);
    center = center + lightRight * (std::round(x / texel) * texel - x) + lightUp * (std::round(y / texel) * texel - y);

    // "Kamera" słońca: cofnięta od środka kaskady w stronę słońca i patrząca na środek. Zakres głębokości: narożniki
    // wycinka plus zapas - góra między słońcem a kamerą też musi trafić do mapy.
    const Matrix4 lightView = lookAt(center + towardSun * (radius * 2.0f), center, up);
    float minZ = std::numeric_limits<float>::max();
    float maxZ = std::numeric_limits<float>::lowest();
    for (const Vec3& p : slice) {
        const float z = transformPoint(lightView, p).z;
        minZ = std::min(minZ, z);
        maxZ = std::max(maxZ, z);
    }
    const float padding = std::max(80.0f, radius);
    const float nearPlane = std::max(0.5f, -maxZ - padding);
    const float farPlane = std::max(nearPlane + 1.0f, -minZ + padding);
    return multiply(ortho(-radius, radius, -radius, radius, nearPlane, farPlane), lightView);
}

// Odbiorcy kaskady: 8 narożników wycinka widoku [tNear, tFar] rzucone na płaszczyznę mapy cieni -> otoczka wypukła
// (łańcuch monotoniczny: punkty po kolei wzdłuż x, najpierw dolny brzeg, potem górny z powrotem).
CascadeReceivers cascadeReceivers(const std::array<Vec3, 8>& corners, float tNear, float tFar, const Matrix4& lightViewProj,
                                  const Vec3& towardSun) {
    using Point = std::pair<float, float>;
    CascadeReceivers out;
    out.towardLight = towardSun;
    out.minLightDistance = std::numeric_limits<float>::max();
    std::array<Point, 8> pts{};
    const auto& m = lightViewProj.values;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 2; ++j) {
            const Vec3 p = lerp(corners[i], corners[i + 4], j == 0 ? tNear : tFar);
            pts[i * 2 + j] = {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]};
            out.minLightDistance = std::min(out.minLightDistance, dot(p, towardSun));
        }
    }
    std::sort(pts.begin(), pts.end());
    std::array<Point, 16> hull{};
    int k = 0;
    // > 0: punkt b leży na lewo od kierunku o -> a (skręt w lewo - otoczka jest wypukła).
    auto turn = [](const Point& o, const Point& a, const Point& b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    for (int i = 0; i < 8; ++i) {
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], pts[i]) <= 0.0f) --k;
        hull[k++] = pts[i];
    }
    for (int i = 6, lower = k + 1; i >= 0; --i) {
        while (k >= lower && turn(hull[k - 2], hull[k - 1], pts[i]) <= 0.0f) --k;
        hull[k++] = pts[i];
    }
    const int count = k - 1;   // ostatni punkt = pierwszy
    if (count < 3 || count > 8) return out;
    for (int i = 0; i < count; ++i) {
        out.hull[2 * i] = hull[i].first;
        out.hull[2 * i + 1] = hull[i].second;
    }
    out.count = count;
    return out;
}

}  // namespace

std::optional<DepthRange> visibleDepthRange(std::span<const RenderPacket> packets, const RenderView& view) {
    const float sx = std::abs(view.projection.values[0]), sy = std::abs(view.projection.values[5]);
    DepthRange range{1e30f, 0.0f};
    for (const RenderPacket& p : packets) {
        if (!p.hasBounds) continue;
        float nearest = 1e30f, farthest = -1e30f;
        bool behind = false;
        int outL = 0, outR = 0, outT = 0, outB = 0;
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner{(i & 1) ? p.boundsMax.x : p.boundsMin.x, (i & 2) ? p.boundsMax.y : p.boundsMin.y,
                              (i & 4) ? p.boundsMax.z : p.boundsMin.z};
            const Vec3 v = transformPoint(view.view, corner);
            const float depth = -v.z;   // odległość przed kamerą
            nearest = std::min(nearest, depth);
            farthest = std::max(farthest, depth);
            if (depth <= 0.01f) {
                behind = true;
                continue;
            }
            outR += (v.x * sx > depth) ? 1 : 0;
            outL += (-v.x * sx > depth) ? 1 : 0;
            outT += (v.y * sy > depth) ? 1 : 0;
            outB += (-v.y * sy > depth) ? 1 : 0;
        }
        if (farthest <= 0.0f) continue;   // cały za kamerą
        if (!behind && (outR == 8 || outL == 8 || outT == 8 || outB == 8)) continue;   // cały za jedną krawędzią kadru
        range.nearest = std::min(range.nearest, std::max(nearest, 0.0f));
        range.farthest = std::max(range.farthest, farthest);
    }
    if (range.farthest <= 0.0f) return std::nullopt;
    return range;
}

// Narożniki sześcianu NDC (-1..1, głębokość 0..1) przemnożone przez odwrotność macierzy widok-rzut i podzielone przez w.
std::array<Vec3, 8> cameraFrustumCorners(const Matrix4& invViewProj) {
    std::array<Vec3, 8> corners{};
    for (int i = 0; i < 8; ++i) {
        corners[i] = projectPoint(invViewProj, {(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : 0.0f});
    }
    return corners;
}

SunShadowCascades::SunShadowCascades()
    : farInterval_(static_cast<uint32_t>(std::max(1, env::integer("ENGINE_SHADOW_FAR_INTERVAL").value_or(2)))),
      receiverCull_(env::flag("ENGINE_SHADOW_RECEIVER_CULL").value_or(true)) {}

void SunShadowCascades::configure(float reach, float startDistance, float splitLambda) {
    reach_ = std::max(1.0f, reach);
    startDistance_ = std::max(0.0f, startDistance);
    splitLambda_ = std::clamp(splitLambda, 0.0f, 1.0f);
}

// Inna liczba kaskad = inne macierze i inna mapa cieni. Stare mapy przestają być ważne od razu - po zmianie tam i z powrotem
// (4 -> 2 -> 4 przed rysowaniem) liczba znów by się zgadzała, a zawartość map już nie.
void SunShadowCascades::setCount(uint32_t count) {
    count = std::clamp(count, 1u, kShadowCascades);
    if (count != count_) skip();
    count_ = count;
}

// Wygładzanie: zakres zmienia się skokowo, gdy węzły terenu wchodzą w kadr lub zmieniają LOD - bez niego kaskady
// (a z nimi ostrość cieni) przeskakiwałyby. Dużą zmianę (teleport kamery, nowa scena) przyjmujemy od razu.
void SunShadowCascades::setVisibleRange(const std::optional<DepthRange>& range) {
    visibleValid_ = range.has_value();
    if (!range) return;
    auto jumped = [](float now, float before) { return std::abs(now - before) > 0.5f * std::max(before, 50.0f); };
    const bool jump = !visibleSmoothed_ || jumped(range->nearest, visible_.nearest) || jumped(range->farthest, visible_.farthest);
    const float k = jump ? 1.0f : 0.08f;
    visible_.nearest += (range->nearest - visible_.nearest) * k;
    visible_.farthest += (range->farthest - visible_.farthest) * k;
    visibleSmoothed_ = true;
}

void SunShadowCascades::beginFrame(const RenderView& view, const std::array<Vec3, 8>& corners) {
    corners_ = corners;
    nearDepth_ = std::abs(transformPoint(view.view, corners[0]).z);
    const float cameraFar = std::abs(transformPoint(view.view, corners[4]).z);
    float start = startDistance_;
    float end = std::min(cameraFar, reach_);
    if (startDistance_ <= 0.0f && visibleValid_) {
        // Gra nie podała początku kaskad: od najbliższej widocznej geometrii, a zasięg liczony od niej, nie od kamery -
        // kamera wysoko nad ziemią nie marnuje kaskad na pusty odcinek i nie "wypycha" terenu poza zasięg cieni.
        start = std::max(nearDepth_, visible_.nearest);
        end = std::max(std::min({cameraFar, visible_.farthest, start + reach_}), start + 1.0f);
    }

    // Narożniki dalekiej płaszczyzny przycięte do końca zasięgu - miarą głębokości widoku, bo nią wybiera kaskadę shader.
    for (int i = 4; i < 8; ++i) {
        const float depth = std::abs(transformPoint(view.view, corners_[i]).z);
        if (depth > end) corners_[i] = view.cameraPosition + (corners_[i] - view.cameraPosition) * (end / depth);
    }
    farDepth_ = std::abs(transformPoint(view.view, corners_[4]).z);

    // Granice (Practical Split Scheme): mieszanka podziału logarytmicznego (gęsto blisko kamery) i równego.
    splitStart_ = std::max(nearDepth_, std::min(start, end - 1.0f));
    const float last = std::max(splitStart_ + 1.0f, end);
    const float logStart = std::max(splitStart_, 0.1f);
    for (uint32_t i = 0; i < count_; ++i) {
        const float p = static_cast<float>(i + 1) / static_cast<float>(count_);
        const float logSplit = logStart * std::pow(last / logStart, p);
        const float uniformSplit = splitStart_ + (last - splitStart_) * p;
        splits_[i] = splitLambda_ * logSplit + (1.0f - splitLambda_) * uniformSplit;
    }
    splits_[count_ - 1] = last;
    reused_.fill(false);
}

// Punkt na promieniu narożnika z parametrem t ma głębokość nearDepth_ + t * (farDepth_ - nearDepth_); tu odwrotnie.
float SunShadowCascades::depthToT(float depth) const {
    return std::clamp((depth - nearDepth_) / std::max(farDepth_ - nearDepth_, 0.001f), 0.0f, 1.0f);
}

void SunShadowCascades::aim(const Vec3& towardSun) {
    const Vec3 sun = normalize(towardSun);
    std::array<float, kShadowCascades> receiverNears{};
    for (uint32_t c = 0; c < count_; ++c) {
        const float sliceNear = depthToT(c == 0 ? splitStart_ : splits_[c - 1]);
        const float sliceFar = depthToT(splits_[c]);
        matrices_[c] = freshMatrices_[c] = cascadeMatrix(corners_, sun, sliceNear, sliceFar);
        // Odbiorcy (shadow_pcf.slang): kaskada 0 - od samej kamery (bliżej niż start też jej używa), dalsze - od miejsca,
        // w którym shader zaczyna mieszać poprzednią z tą.
        float& receiverNear = receiverNears[c];
        if (c > 0) {
            const float previousNear = c >= 2 ? splits_[c - 2] : 0.0f;
            receiverNear = depthToT(previousNear + (splits_[c - 1] - previousNear) * kBlendStart);
        }
        receivers_[c] = cascadeReceivers(corners_, receiverNear, sliceFar, matrices_[c], sun);
    }
    // Od najdalszej: bliższa sprawdza, czy dalsza jest w tej klatce rysowana (tryReuse).
    for (uint32_t c = count_; c-- > 0;) tryReuse(c, sun, receiverNears[c]);
}

void SunShadowCascades::skip() {
    reused_.fill(false);
    for (FarMap& map : farMaps_) map.valid = false;
}

// Daleka kaskada obejmuje duży obszar w małej rozdzielczości: przesunięcie kamery albo słońca o klatkę zmienia w niej
// mniej niż teksel, a rysowanie (wszystkie dalekie drzewa) to sporo pracy GPU. Mapy używamy ponownie tylko, gdy wszyscy
// odbiorcy z nowego widoku leżą w obszarze, dla którego ją narysowano - inaczej na jej skraju zabrakłoby cieni.
void SunShadowCascades::tryReuse(uint32_t cascade, const Vec3& towardSun, float receiverNear) {
    FarMap& map = farMaps_[cascade];
    if (farInterval_ <= 1 || !canReuse(cascade)) {
        map.valid = false;
        return;
    }
    // Dwie dalekie kaskady rysujemy na zmianę, żeby klatki kosztowały po równo. Gdy obie powstały w tej samej klatce
    // (start gry, skok kamery), bliższa rysuje się raz wcześniej i odtąd idzie o klatkę obok dalszej.
    const FarMap* farther = cascade + 1 < count_ ? &farMaps_[cascade + 1] : nullptr;
    const bool inStep = farther && reused_[cascade + 1] && farther->age == map.age + 1;
    if (map.valid && map.cascadeCount == count_ && map.age + 1 < farInterval_ && !inStep &&
        dot(map.towardSun, towardSun) > kMaxSunTurnCos) {
        const CascadeReceivers now = cascadeReceivers(corners_, receiverNear, depthToT(splits_[cascade]), map.matrix, towardSun);
        bool insideMap = now.count >= 3;
        for (int k = 0; k < 2 * now.count; ++k) insideMap = insideMap && std::abs(now.hull[k]) <= 1.0f - 2.0f * kTexelClip;
        // Nowi odbiorcy mogą sięgać o połowę zapasu głębokości dalej od słońca niż dawni.
        CascadeReceivers covered = map.receivers;
        covered.minLightDistance -= 0.5f * depthSlackOf(map.matrix);
        if (insideMap && receiversInside(now, covered, kReuseMargin + 8.0f * kTexelClip)) {
            matrices_[cascade] = map.matrix;
            ++map.age;
            reused_[cascade] = true;
            return;
        }
    }
    map = {true, count_, 0, matrices_[cascade], receivers_[cascade], towardSun};
}

const CascadeReceivers& SunShadowCascades::receivers(uint32_t cascade) const {
    static const CascadeReceivers kNone{};
    return receiverCull_ ? receivers_[cascade] : kNone;
}

float SunShadowCascades::reuseMargin(uint32_t cascade) const {
    return farMaps_[cascade].valid ? kReuseMargin : 0.0f;
}

float SunShadowCascades::reuseDepthSlack(uint32_t cascade) const {
    return reuseMargin(cascade) > 0.0f ? depthSlackOf(matrices_[cascade]) : 0.0f;
}

}  // namespace engine3d
