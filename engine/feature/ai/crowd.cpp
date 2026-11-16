#include "feature/ai/crowd.h"

#include <algorithm>
#include <cmath>

namespace engine3d {

namespace {
// Odsuwa punkt od zablokowanej pozycji o krok; prawa strona zostaje bez zmian.
void pushAlong(Vec3& pos, float dx, float dz, float distance) {
    pos.x += dx * distance;
    pos.z += dz * distance;
}
} // namespace

void Crowd::resolvePair(Agent& a, Agent& b) {
    if (!a.pos || !b.pos || a.passThrough || b.passThrough) return;

    const float dx = b.pos->x - a.pos->x, dz = b.pos->z - a.pos->z;
    const float minD = (a.radius + b.radius) * 0.9f;
    if (std::abs(dx) > minD || std::abs(dz) > minD) return;
    float d = std::sqrt(dx * dx + dz * dz);
    if (d >= minD) return;

    float nx, nz;
    if (d < 0.01f) {
        nx = 1.0f;
        nz = 0.0f;
        d = 0.0f;
    } else {
        nx = dx / d;
        nz = dz / d;
    }

    const float push = (minD - d) * 0.5f;
    if (a.fixed && b.fixed) return;
    float wa = 1.0f, wb = 1.0f;
    float bx = nx, bz = nz;   // kierunek odsunięcia b; a idzie przeciwnie
    if (a.fixed || b.fixed) {
        wa = a.fixed ? 0.0f : 2.0f;
        wb = b.fixed ? 0.0f : 2.0f;
    } else if (a.walking != b.walking) {
        // Stojący ustępuje drogi idącemu - odsuwa się na bok względem kierunku marszu.
        const Agent& mover = a.walking ? a : b;
        float sx = a.walking ? nx : -nx, sz = a.walking ? nz : -nz;
        if (mover.pathTarget) {
            Vec3 dir{mover.pathTarget->x - mover.pos->x, 0.0f, mover.pathTarget->z - mover.pos->z};
            const float dl = std::sqrt(dir.x * dir.x + dir.z * dir.z);
            if (dl > 0.01f) {
                dir = {dir.x / dl, 0.0f, dir.z / dl};
                const float along = sx * dir.x + sz * dir.z;
                float px = sx - dir.x * along, pz = sz - dir.z * along;
                float pl = std::sqrt(px * px + pz * pz);
                if (pl < 0.2f) {
                    px = -dir.z;   // dokładnie na drodze - w bok
                    pz = dir.x;
                    pl = 1.0f;
                }
                sx = px / pl;
                sz = pz / pl;
            }
        }
        if (a.walking) {
            bx = sx; bz = sz;
            wa = 0.15f; wb = 2.2f;
        } else {
            bx = -sx; bz = -sz;
            wa = 2.2f; wb = 0.15f;
        }
    }
    const Vec3 na{a.pos->x - bx * push * wa, a.pos->y, a.pos->z - bz * push * wa};
    const Vec3 nb{b.pos->x + bx * push * wb, b.pos->y, b.pos->z + bz * push * wb};
    if (nav_.isWalkableWorld(na.x, na.z)) *a.pos = na;
    if (nav_.isWalkableWorld(nb.x, nb.z)) *b.pos = nb;
}

void Crowd::releaseTrapped(float dt, const std::vector<Agent>& agents) {
    for (const Agent& a : agents) {
        if (!a.pos || a.trappedExempt || a.walking) continue;
        if (nav_.isWalkableWorld(a.pos->x, a.pos->z)) continue;
        int cx, cz, wx, wz;
        if (!nav_.worldToCell(a.pos->x, a.pos->z, cx, cz) || !nav_.findNearestWalkable(cx, cz, 10, wx, wz)) continue;
        const Vec3 c = nav_.cellCenter(wx, wz);
        const float dx = c.x - a.pos->x, dz = c.z - a.pos->z;
        const float d = std::sqrt(dx * dx + dz * dz);
        const float step = std::min(d, 25.0f * dt);
        if (d > 0.001f) pushAlong(*a.pos, dx / d, dz / d, step);
    }
}

void Crowd::update(float dt, const GatherAgents& gather) {
    timer_ += dt;
    if (timer_ < kSeparateInterval) return;
    const float separateDt = timer_;
    timer_ = 0.0f;

    std::vector<Agent>& agents = agents_;
    agents.clear();
    gather(agents);
    if (agents.empty()) return;

    // Para koliduje do odległości (ra + rb) * 0.9 <= 2 * maxR, więc komórka >= 2 * maxR gwarantuje,
    // że sąsiad leży w tej samej albo przyległej komórce.
    float maxRadius = 0.0f;
    for (const Agent& a : agents) maxRadius = std::max(maxRadius, a.radius);
    const float cellSize = std::max(cellSize_, 2.0f * maxRadius);
    auto cellOf = [cellSize](float v) { return static_cast<int32_t>(std::floor(v / cellSize)); };
    auto keyOf = [](int32_t cx, int32_t cz) {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(cz));
    };

    keys_.clear();
    for (size_t i = 0; i < agents.size(); ++i) {
        const Agent& a = agents[i];
        if (!a.pos) continue;
        keys_.push_back({keyOf(cellOf(a.pos->x), cellOf(a.pos->z)), static_cast<int>(i)});
    }
    std::sort(keys_.begin(), keys_.end());
    for (const auto& [key, i] : keys_) {
        Agent& a = agents[static_cast<size_t>(i)];
        const int32_t cx = cellOf(a.pos->x), cz = cellOf(a.pos->z);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int64_t k = keyOf(cx + dx, cz + dz);
                auto it = std::lower_bound(keys_.begin(), keys_.end(), std::pair<int64_t, int>{k, -1});
                for (; it != keys_.end() && it->first == k; ++it) {
                    if (it->second <= i) continue;
                    resolvePair(a, agents[static_cast<size_t>(it->second)]);
                }
            }
        }
    }

    releaseTrapped(separateDt, agents);
}

} // namespace engine3d
