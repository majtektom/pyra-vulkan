// Kontroler postaci: wypychanie z przeszkód, ślizg wzdłuż ścian, stopnie, ziemia.
#include "physics/character_controller.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

namespace {
constexpr Quaternion kUpright{0.0f, 0.0f, 0.0f, 1.0f};

struct Context {
    const PhysicsWorld& world;
    const CharacterSettings& s;
    Shape capsule;
    float cosSlope;
};

bool walkable(const Context& c, const Vec3& n) { return !c.s.wallsOnly && n.y >= c.cosSlope; }

// Podparcie pod kapsułą: płaska powierzchnia (walkable) ALBO krawędź stopnia. Zaokrąglony dół kapsuły
// wchodzący na stopień opiera się najpierw o jego krawędź - normalna styku jest tam pochylona (np. 50 st.),
// choć postać stoi na płaskim stopniu. Rozpoznajemy to krótkim promieniem w dół tuż za krawędzią (na
// stopniu, czyli z dala od osi kapsuły): promień zwraca prawdziwą normalną ściany - płaska góra stopnia =
// podparcie, stroma rampa = nie. Teren (funkcja wysokości) nie ma krawędzi - tam liczy się tylko nachylenie.
// casterCenter - środek kapsuły w chwili styku.
bool supported(const Context& c, const ShapeCastHit& hit, const Vec3& casterCenter) {
    if (!hit.hit) return false;
    if (walkable(c, hit.normal)) return true;
    if (c.s.wallsOnly || hit.body == kTerrainBody) return false;
    const Vec3 foot{casterCenter.x, casterCenter.y - c.s.halfHeight, casterCenter.z};   // środek dolnej półkuli
    if (hit.point.y >= foot.y) return false;                                            // styk z boku, nie od spodu
    Vec3 away{hit.point.x - foot.x, 0.0f, hit.point.z - foot.z};   // od osi kapsuły w stronę przeszkody
    const float len = length(away);
    away = len > 1e-4f ? away * (1.0f / len) : Vec3{};
    const Vec3 from = hit.point + away * 0.03f + Vec3{0.0f, 0.1f, 0.0f};
    const RaycastHit probe = c.world.raycast(from, {0.0f, -1.0f, 0.0f}, 0.3f, c.s.collidesWith, false, c.s.ignoreBody);
    return probe.hit && walkable(c, probe.normal);
}

ShapeCastHit cast(const Context& c, const Vec3& from, const Vec3& motion) {
    return c.world.shapeCast(c.capsule, from, kUpright, motion, c.s.collidesWith, c.s.ignoreBody, c.s.includeTerrain);
}

// 1. Wypchnięcie z przeszkód: kilka rund, w każdej przesunięcie o (normalna * głębokość) najgłębszego
// przenikania. W trybie "tylko ściany" wypychamy wyłącznie w poziomie (wysokość należy do gry).
Vec3 depenetrate(const Context& c, Vec3 pos) {
    for (int round = 0; round < 4; ++round) {
        const auto pens = c.world.penetrations(c.capsule, pos, kUpright, c.s.collidesWith, c.s.ignoreBody, c.s.includeTerrain);
        const Penetration* deepest = nullptr;
        for (const auto& p : pens) {
            if (p.depth > c.s.skinWidth * 0.5f && (!deepest || p.depth > deepest->depth)) deepest = &p;
        }
        if (!deepest) break;
        Vec3 n = deepest->normal;
        if (c.s.wallsOnly) {
            n.y = 0.0f;
            const float len = length(n);
            if (len < 1e-4f) break;
            n = n * (1.0f / len);
        }
        pos += n * (deepest->depth + c.s.skinWidth);
    }
    return pos;
}

struct SlideResult {
    Vec3 position;
    bool hitWall = false;
    int collisions = 0;
};

// 2. Ślizg: rzut kapsuły po drodze; przy trafieniu podchodzimy na odległość skinWidth, a pozostałą część
// ruchu rzutujemy na płaszczyznę przeszkody (odejmujemy składową w głąb). Ściana (stroma albo tryb
// "tylko ściany") ma normalną spłaszczoną do poziomu - na ścianę nie da się "wjechać" w górę.
SlideResult slide(const Context& c, Vec3 pos, Vec3 motion) {
    SlideResult r;
    for (int i = 0; i < 4; ++i) {
        const float len = length(motion);
        if (len < 1e-5f) break;
        const ShapeCastHit hit = cast(c, pos, motion);
        if (!hit.hit) {
            pos += motion;
            break;
        }
        ++r.collisions;
        const Vec3 dir = motion * (1.0f / len);
        const float advance = std::max(0.0f, hit.distance - c.s.skinWidth);
        pos += dir * advance;
        Vec3 n = hit.normal;
        if (!walkable(c, n)) {
            r.hitWall = true;
            n.y = 0.0f;
            const float nl = length(n);
            if (nl < 1e-4f) break;
            n = n * (1.0f / nl);
        }
        Vec3 rest = dir * (len - advance);
        rest -= n * dot(rest, n);
        if (c.s.wallsOnly) rest.y = 0.0f;
        motion = rest;
    }
    r.position = pos;
    return r;
}
} // namespace

// Ruch postaci-kapsuły o zadane przesunięcie: 1) wypchnięcie z przenikania, 2-3) ruch poziomy ze ślizganiem po
// ścianach i próbą wejścia na stopień, 4) ruch pionowy (grawitacja, skok) i przyklejenie do ziemi na zboczu.
// Zwraca nową pozycję i czy postać stoi na ziemi. Kroki opisane w środku.
CharacterMove moveCharacter(const PhysicsWorld& world, const CharacterSettings& s, const Vec3& center, const Vec3& displacement) {
    Context c{world, s, Shape::capsule(s.radius, s.halfHeight), std::cos(s.maxSlopeDegrees * 0.01745329f)};
    CharacterMove out;
    Vec3 pos = depenetrate(c, center);
    const Vec3 horizontal{displacement.x, 0.0f, displacement.z};

    // 2-3. Poziomo, z próbą wejścia na stopień. Próba przy każdym kontakcie, nie tylko z normalną ściany:
    // zaokrąglony dół kapsuły trafia krawędź stopnia pochyłą normalną (walkable), po której ślizg potrafi
    // wejść w głąb stopnia - wtedy postać zaklinowuje się na krawędzi zamiast na nią wejść (zależne od FPS,
    // bo przy małym kroku poziomym kapsuła staje dokładnie na krawędzi).
    SlideResult flat = slide(c, pos, horizontal);
    out.collisions = flat.collisions;
    if (flat.collisions > 0 && !s.wallsOnly && s.stepHeight > 0.0f) {
        const ShapeCastHit up = cast(c, pos, {0.0f, s.stepHeight, 0.0f});
        const float lift = up.hit ? std::max(0.0f, up.distance - s.skinWidth) : s.stepHeight;
        SlideResult stepped = slide(c, pos + Vec3{0.0f, lift, 0.0f}, horizontal);
        const Vec3 downMotion{0.0f, -(lift + s.skinWidth * 2.0f), 0.0f};
        const ShapeCastHit down = cast(c, stepped.position, downMotion);
        const bool landed = supported(c, down, stepped.position + downMotion * down.fraction);
        const auto progress = [&](const Vec3& p) { return std::hypot(p.x - pos.x, p.z - pos.z); };
        if (landed && progress(stepped.position) > progress(flat.position) + 0.01f) {
            stepped.position.y -= std::max(0.0f, down.distance - s.skinWidth);
            flat = stepped;
            flat.hitWall = false;
        }
    }
    pos = flat.position;
    out.hitWall = flat.hitWall;

    // 4. Pionowo: w górę do sufitu, w dół do ziemi (z dociągnięciem groundSnap).
    if (!s.wallsOnly) {
        if (displacement.y > 0.0f) {
            const ShapeCastHit up = cast(c, pos, {0.0f, displacement.y, 0.0f});
            pos.y += up.hit ? std::max(0.0f, up.distance - s.skinWidth) : displacement.y;
        }
        const float fall = std::max(0.0f, -displacement.y);
        const float probe = fall + s.groundSnap + s.skinWidth;
        const ShapeCastHit down = cast(c, pos, {0.0f, -probe, 0.0f});
        const bool ground = supported(c, down, pos + Vec3{0.0f, -probe * down.fraction, 0.0f});
        if (ground && down.distance <= fall + s.groundSnap + s.skinWidth) {
            pos.y -= std::max(0.0f, down.distance - s.skinWidth);
            out.onGround = true;
            out.groundNormal = down.normal;
            // Prędkość platformy w punkcie kontaktu - gra doliczy ją do ruchu (jazda na platformie).
            if (down.body >= 0 && world.valid(down.body)) {
                out.groundBody = down.body;
                const RigidBody& p = world.body(down.body);
                out.groundVelocity = p.linearVelocity + cross(p.angularVelocity, down.point - p.position);
            }
        } else if (down.hit && !ground) {
            // Stromizna pod nogami: postać zsuwa się (pełny spadek, ślizg po powierzchni).
            SlideResult sliding = slide(c, pos, {0.0f, -fall, 0.0f});
            pos = sliding.position;
        } else {
            pos.y -= fall;   // swobodny spadek - nic pod spodem w zasięgu
        }
    }
    out.position = pos;
    return out;
}

} // namespace engine3d::physics
