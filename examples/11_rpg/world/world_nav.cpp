// Nawigacja: siatka A* z silnika (NavGrid) nad obszarem gry i podążanie trasą.
//
// Komórka jest zablokowana na stałe, gdy nie da się na niej stanąć (woda, urwisko, brzeg mapy - standable),
// a przeszkodą, gdy stoi na niej rekwizyt (dom, namiot, drzewo, głaz...). Przeszkodę powiększamy o promień
// postaci - trasa prowadzi środkiem postaci, więc musi trzymać się tyle od ściany, by bark jej nie zahaczył.
// Ruchome przedmioty (skrzynie, beczki) nie są przeszkodami - postać je rozpycha.
#include "world/rpg_world.h"

#include <algorithm>
#include <cmath>

namespace rpg {

using namespace engine3d;

// Siatka nawigacji A* na obszarze wioska-obóz-skład z marginesem: komórki zablokowane przez wodę, strome zbocza i rekwizyty.
void World::buildNavGrid() {
    float minX = std::min({village.x, camp.x, depot.x}) - kNavMargin;
    float maxX = std::max({village.x, camp.x, depot.x}) + kNavMargin;
    float minZ = std::min({village.z, camp.z, depot.z}) - kNavMargin;
    float maxZ = std::max({village.z, camp.z, depot.z}) + kNavMargin;
    minX = std::max(minX, terrain_.minXZ);
    minZ = std::max(minZ, terrain_.minXZ);
    maxX = std::min(maxX, terrain_.maxXZ);
    maxZ = std::min(maxZ, terrain_.maxXZ);
    const int w = std::max(1, static_cast<int>((maxX - minX) / kNavCellSize));
    const int h = std::max(1, static_cast<int>((maxZ - minZ) / kNavCellSize));
    nav_.init(w, h, kNavCellSize, {minX, 0.0f, minZ});
    for (int cz = 0; cz < h; ++cz) {
        for (int cx = 0; cx < w; ++cx) {
            const Vec3 c = nav_.cellCenter(cx, cz);
            if (!standable(c.x, c.z)) nav_.setStaticBlocked(cx, cz, true);
        }
    }
    for (const Prop& p : props) {
        if (p.radius <= 0.0f) continue;
        const float r = p.radius + kRadius * 0.7f;
        nav_.addObstacle(p.pos.x - r, p.pos.z - r, p.pos.x + r, p.pos.z + r);
    }
}

// Kierunek ruchu. Najpierw najtańsze: prosta droga wolna (sprawdzenie komórek na odcinku) - idziemy wprost.
// Inaczej trasa A*: szukana od nowa co kRepathSeconds albo gdy cel odjechał (pościg), punkty trasy
// odhaczamy po dojściu na odległość komórki.
Vec3 World::steer(PathFollower& f, const Vec3& from, const Vec3& goal, float dt) const {
    auto toward = [&](const Vec3& p) {
        const Vec3 d{p.x - from.x, 0.0f, p.z - from.z};
        const float len = std::sqrt(d.x * d.x + d.z * d.z);
        return len > 0.01f ? d * (1.0f / len) : Vec3{};
    };
    if (nav_.width() == 0 || nav_.lineWalkable(from, goal)) {
        f.points.clear();
        f.next = 0;
        return toward(goal);
    }
    f.repathTimer -= dt;
    if (f.points.empty() || f.repathTimer <= 0.0f || distanceXZ(goal, f.goal) > 8.0f) {
        nav_.findPath(from, goal, f.points);
        f.next = 0;
        f.goal = goal;
        f.repathTimer = kRepathSeconds;
    }
    while (f.next < f.points.size() && distanceXZ(from, f.points[f.next]) < kNavCellSize * 1.2f) ++f.next;
    // Skrót: jeśli dalszy punkt trasy widać wprost, nie trzeba iść przez bliższe (płynniejszy ruch).
    while (f.next + 1 < f.points.size() && nav_.lineWalkable(from, f.points[f.next + 1])) ++f.next;
    if (f.next >= f.points.size()) return toward(goal);
    return toward(f.points[f.next]);
}

} // namespace rpg
