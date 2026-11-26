// Sztuczny horyzont: kula z niebem i ziemią widziana od środka statku, siatka kątów i znaczniki kierunków.
#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "feature/gui/shape_overlay.h"

namespace space {

using namespace engine3d;

namespace {
const Color kGreenMark{0.65f, 1.0f, 0.25f, 1.0f}, kPurple{0.85f, 0.45f, 1.0f, 1.0f}, kCyanMark{0.35f, 0.85f, 1.0f, 1.0f}, kBlue{0.25f, 0.55f, 1.0f, 1.0f},
    kPink{1.0f, 0.45f, 0.75f, 1.0f};
} // namespace

void SpaceApp::drawNavball(float cx, float cy, float r) {
    ShapeOverlay& s = *shapes_;
    s.disk(cx, cy, r + 27 * ui_, {0.004f, 0.008f, 0.016f, 0.7f}, 64);
    if (!sim_.physics().valid(sim_.shipBody())) {
        s.disk(cx, cy, r, {0.12f, 0.12f, 0.13f, 1.0f});
        return;
    }
    const Quaternion q = sim_.physics().body(sim_.shipBody()).orientation;
    const Quaternion inv = conjugate(q);
    // Układ świata w oczach statku: dziób (Y) patrzy w ekran, X w prawo, Z w górę ekranu.
    auto toShip = [&](const DVec3& d) { return rotateVector(inv, toFloat(d)); };
    const DVec3 up = sim_.up();
    DVec3 east = cross(DVec3{0.0, 1.0, 0.0}, up);
    east = length(east) > 1e-6 ? normalize(east) : DVec3{1.0, 0.0, 0.0};
    const DVec3 north = cross(up, east);
    const Vec3 upS = toShip(up), eastS = toShip(east), northS = toShip(north);

    // Kula: siatka biegunowa; kolor z wysokości nad horyzontem punktu kuli.
    constexpr int kRings = 16, kSegs = 44;
    auto shade = [&](const Vec3& d) {   // d w układzie statku
        const float e = engine3d::dot(d, upS);
        Vec3 c = e > 0.0f ? engine3d::lerp({0.05f, 0.20f, 0.52f}, {0.01f, 0.04f, 0.16f}, e) : engine3d::lerp({0.26f, 0.12f, 0.045f}, {0.09f, 0.035f, 0.012f}, -e);
        const float light = 0.45f + 0.55f * std::sqrt(std::max(0.0f, d.y));   // ciemniejszy brzeg - wrażenie kuli
        return Color{c.x * light, c.y * light, c.z * light, 1.0f};
    };
    auto point = [&](float rad, float ang, std::array<float, 2>& p) {
        const float x = rad * std::cos(ang), z = rad * std::sin(ang);
        p = {cx + x * r, cy - z * r};
        return Vec3{x, std::sqrt(std::max(0.0f, 1.0f - rad * rad)), z};
    };
    for (int i = 0; i < kRings; ++i) {
        const float r0 = std::sin(PI * 0.5f * static_cast<float>(i) / kRings), r1 = std::sin(PI * 0.5f * static_cast<float>(i + 1) / kRings);
        for (int k = 0; k < kSegs; ++k) {
            const float a0 = 2.0f * PI * static_cast<float>(k) / kSegs, a1 = 2.0f * PI * static_cast<float>(k + 1) / kSegs;
            std::array<float, 2> p[4];
            const Vec3 d0 = point(r0, a0, p[0]), d1 = point(r1, a0, p[1]), d2 = point(r1, a1, p[2]), d3 = point(r0, a1, p[3]);
            const Color c0 = shade(d0), c1 = shade(d1), c2 = shade(d2), c3 = shade(d3);
            s.triangle(p[0], p[1], p[2], c0, c1, c2);
            s.triangle(p[0], p[2], p[3], c0, c2, c3);
        }
    }
    // Linie siatki: równoleżniki co 30 st. i południki co 30 st. (tylko przednia półkula).
    auto project = [&](const Vec3& d, float& x, float& y) {
        x = cx + d.x * r;
        y = cy - d.z * r;
        return d.y > 0.02f;
    };
    auto dirAt = [&](float heading, float pitch) {
        const float c = std::cos(pitch);
        return (northS * std::cos(heading) + eastS * std::sin(heading)) * c + upS * std::sin(pitch);
    };
    auto curve = [&](auto&& f, int n, float w, const Color& c) {
        float px = 0, py = 0;
        bool prev = false;
        for (int i = 0; i <= n; ++i) {
            float x, y;
            const bool vis = project(f(static_cast<float>(i) / static_cast<float>(n)), x, y);
            if (vis && prev) s.line(px, py, x, y, w, c);
            px = x;
            py = y;
            prev = vis;
        }
    };
    for (int p = -60; p <= 60; p += 30) {
        const float pitch = static_cast<float>(p) * PI / 180.0f;
        curve([&](float t) { return dirAt(t * 2.0f * PI, pitch); }, 72, p == 0 ? 2.4f : 1.0f, p == 0 ? Color{1, 1, 1, 0.95f} : Color{1, 1, 1, 0.32f});
    }
    for (int h = 0; h < 360; h += 30) {
        const float heading = static_cast<float>(h) * PI / 180.0f;
        curve([&](float t) { return dirAt(heading, (t - 0.5f) * PI * 0.94f); }, 24, 1.0f, Color{1, 1, 1, 0.26f});
    }
    const char* names[4] = {"N", "E", "S", "W"};
    for (int h = 0; h < 4; ++h) {
        float x, y;
        if (project(dirAt(static_cast<float>(h) * PI * 0.5f, 0.07f), x, y)) textCentered(names[h], x, y + 5 * ui_, 17.0f, {1, 1, 1, 0.95f});
    }

    // Znaczniki: kierunek lotu (kółko z kreskami), przeciwny (kółko z X), normalna, radialna, cel, manewr.
    const OrbitState st = sim_.state();
    auto marker = [&](const DVec3& d, const Color& c, int kind) {
        float x, y;
        if (!project(toShip(d), x, y)) return;
        const float m = 8.5f * ui_, w = 2.2f;
        switch (kind) {
        case 0:
            s.circle(x, y, m, w, c, 24);
            s.disk(x, y, 1.6f * ui_, c, 10);
            s.line(x, y - m, x, y - m * 1.7f, w, c);
            s.line(x - m, y, x - m * 1.7f, y, w, c);
            s.line(x + m, y, x + m * 1.7f, y, w, c);
            break;
        case 1:
            s.circle(x, y, m, w, c, 24);
            s.line(x - m * 0.7f, y - m * 0.7f, x + m * 0.7f, y + m * 0.7f, w, c);
            s.line(x - m * 0.7f, y + m * 0.7f, x + m * 0.7f, y - m * 0.7f, w, c);
            s.line(x, y - m, x, y - m * 1.7f, w, c);
            break;
        case 2:   // trójkąt (normalna)
        case 3: {
            const float k = kind == 2 ? -1.0f : 1.0f;
            s.line(x - m, y - k * m * 0.6f, x + m, y - k * m * 0.6f, w, c);
            s.line(x - m, y - k * m * 0.6f, x, y + k * m, w, c);
            s.line(x + m, y - k * m * 0.6f, x, y + k * m, w, c);
            break;
        }
        case 4:
        case 5:
            s.circle(x, y, m * 0.8f, w, c, 20);
            for (int i = 0; i < 4; ++i) {
                const float a = PI * (0.25f + 0.5f * static_cast<float>(i)), i0 = kind == 4 ? 0.8f : 0.25f, i1 = kind == 4 ? 1.5f : 0.8f;
                s.line(x + std::cos(a) * m * i0, y + std::sin(a) * m * i0, x + std::cos(a) * m * i1, y + std::sin(a) * m * i1, w, c);
            }
            break;
        case 6:   // manewr
            s.circle(x, y, m * 0.5f, w, c, 18);
            for (int i = 0; i < 3; ++i) {
                const float a = -PI * 0.5f + 2.0f * PI * static_cast<float>(i) / 3.0f;
                s.line(x + std::cos(a) * m * 0.5f, y + std::sin(a) * m * 0.5f, x + std::cos(a) * m * 1.6f, y + std::sin(a) * m * 1.6f, w * 1.2f, c);
            }
            break;
        default:  // cel
            for (int i = 0; i < 4; ++i) {
                const float a = PI * 0.5f * static_cast<float>(i);
                s.line(x + std::cos(a) * m * 0.5f, y + std::sin(a) * m * 0.5f, x + std::cos(a) * m * 1.3f, y + std::sin(a) * m * 1.3f, w, c);
            }
            s.circle(x, y, m, w * 0.7f, c, 22);
            break;
        }
    };
    const bool relative = sim_.controls.relative && sim_.parkedHere();
    if (relative) {   // kierunki względem czekającego stopnia
        const DVec3 rel = st.v - sim_.parkedState().v;
        if (length(rel) > 0.1) {
            marker(normalize(rel), kGreenMark, 0);
            marker(-normalize(rel), kGreenMark, 1);
        }
        marker(normalize(sim_.parkedState().r - st.r), kPink, 7);
    }
    if (sim_.parkedHere() && length(sim_.parkedState().r - st.r) < 5000.0) marker(toDouble(rotateVector(sim_.parkedOrientation(), {0.0f, 1.0f, 0.0f})), {1.0f, 1.0f, 1.0f, 1.0f}, 4);
    if (length(st.v) > 0.8 && !relative) {
        const OrbitFrame f = orbitFrame(st);
        marker(f.prograde, kGreenMark, 0);
        marker(-f.prograde, kGreenMark, 1);
        if (!sim_.landed() && sim_.mode() == MotionMode::FreeFall) {
            marker(f.normal, kPurple, 2);
            marker(-f.normal, kPurple, 3);
            marker(f.radial, kCyanMark, 4);
            marker(-f.radial, kCyanMark, 5);
        }
    }
    if (sim_.targetBody != sim_.refBody() && !relative) {
        const OrbitState a = sim_.system().absoluteState(sim_.refBody(), sim_.time()), t = sim_.system().absoluteState(sim_.targetBody, sim_.time());
        marker(normalize(t.r - a.r - st.r), kPink, 7);
    }
    if (!sim_.nodes.empty() && length(sim_.nodeRemaining()) > 1e-3) marker(normalize(sim_.nodeRemaining()), kBlue, 6);

    // Dziób: stały znak na środku.
    const Color nose{1.0f, 0.72f, 0.15f, 1.0f};
    s.line(cx - 34 * ui_, cy, cx - 12 * ui_, cy, 3.4f, nose);
    s.line(cx + 12 * ui_, cy, cx + 34 * ui_, cy, 3.4f, nose);
    s.line(cx - 12 * ui_, cy, cx, cy + 9 * ui_, 3.4f, nose);
    s.line(cx + 12 * ui_, cy, cx, cy + 9 * ui_, 3.4f, nose);
    s.disk(cx, cy, 2.2f * ui_, nose, 12);
    s.circle(cx, cy, r, 2.5f, {0.55f, 0.65f, 0.75f, 0.9f}, 72);
}

} // namespace space
