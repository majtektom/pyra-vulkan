#include "unit_crowd.h"

#include <algorithm>
#include <cmath>

#include "settlers_world.h"

#include "core/profiler.h"

namespace settlers {

bool UnitCrowd::isFixed(const Unit& u) {
    return u.state == UnitState::Building || u.state == UnitState::Gathering || u.state == UnitState::Training;
}

bool UnitCrowd::isWalking(const Unit& u) {
    return u.pathIndex < u.path.size();
}

void UnitCrowd::beginStep(float dt) {
    for (auto& u : w_.units) {
        if (u.alive) u.ghostTimer = std::max(0.0f, u.ghostTimer - dt);
    }
}

// Rozpychanie jednostek, które na siebie nachodzą:
//  - pracujący (budują, zbierają) stoją w miejscu, inni ich omijają,
//  - stojący ustępują idącym, odsuwając się na bok względem kierunku marszu,
//  - przeciskający się (ghostTimer) nie zderzają się wcale.
void UnitCrowd::resolvePair(Unit& a, Unit& b) {
    if (passesThrough(a) || passesThrough(b)) return;   // przeciskający się ignoruje tłum

    const float ra = unitDef(a.type).radius;
    const float rb = unitDef(b.type).radius;
    const float dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z;
    const float minD = (ra + rb) * 0.9f;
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
    const bool aFixed = isFixed(a);
    const bool bFixed = isFixed(b);
    if (aFixed && bFixed) return;
    const bool aMoving = isWalking(a);
    const bool bMoving = isWalking(b);

    float wa = 1.0f, wb = 1.0f;
    float bx = nx, bz = nz;      // kierunek odsunięcia b (a przesuwa się przeciwnie)
    if (aFixed || bFixed) {
        // Pracujący stoją w miejscu, inni ich omijają
        wa = aFixed ? 0.0f : 2.0f;
        wb = bFixed ? 0.0f : 2.0f;
    } else if (aMoving != bMoving) {
        // Stojący ustępuje drogi idącemu - odsuwa się na bok względem kierunku marszu
        Unit& mover = aMoving ? a : b;
        const Vec3& target = mover.path[mover.pathIndex];
        Vec3 dir{target.x - mover.pos.x, 0.0f, target.z - mover.pos.z};
        const float dl = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        // n: od idącego do stojącego
        float sx = aMoving ? nx : -nx, sz = aMoving ? nz : -nz;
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
        if (aMoving) {
            bx = sx; bz = sz;
            wa = 0.15f; wb = 2.2f;
        } else {
            bx = -sx; bz = -sz;     // a jest stojącym: a przesuwa się o -b, więc odwracamy
            wa = 2.2f; wb = 0.15f;
        }
    }
    const Vec3 na{a.pos.x - bx * push * wa, a.pos.y, a.pos.z - bz * push * wa};
    const Vec3 nb{b.pos.x + bx * push * wb, b.pos.y, b.pos.z + bz * push * wb};
    if (w_.nav_.isWalkableWorld(na.x, na.z)) a.pos = na;
    if (w_.nav_.isWalkableWorld(nb.x, nb.z)) b.pos = nb;
}

// Jednostki uwięzione w zablokowanej komórce (np. budynek postawiony na nich) wychodzą na zewnątrz.
// Wyjątek: rolnik pracujący na polu wewnątrz obrysu swojej farmy.
void UnitCrowd::releaseTrapped(float dt) {
    for (size_t i = 0; i < w_.units.size(); ++i) {
        Unit& u = w_.units[i];
        if (!u.alive || u.state == UnitState::Garrison || w_.nav_.isWalkableWorld(u.pos.x, u.pos.z) ||
            w_.isWorkerOnFarm(u, static_cast<int>(i))) continue;
        // Idących nie wypychamy: ścieżka w linii prostej może ściąć róg zablokowanej komórki,
        // a wypychanie walczyłoby z ruchem (jednostka dreptałaby w miejscu).
        if (u.pathIndex < u.path.size()) continue;
        int cx, cz, wx, wz;
        if (!w_.nav_.worldToCell(u.pos.x, u.pos.z, cx, cz) || !w_.nav_.findNearestWalkable(cx, cz, 10, wx, wz)) continue;
        const Vec3 c = w_.nav_.cellCenter(wx, wz);
        const float dx = c.x - u.pos.x, dz = c.z - u.pos.z;
        const float d = std::sqrt(dx * dx + dz * dz);
        const float step = std::min(d, 25.0f * dt);
        if (d > 0.001f) {
            u.pos.x += dx / d * step;
            u.pos.z += dz / d * step;
        }
    }
}

void UnitCrowd::update(float dt) {
    timer_ += dt;
    if (timer_ < kSeparateInterval) return;
    const float separateDt = timer_;
    timer_ = 0.0f;

    // Siatka przestrzenna: zamiast porównywać każdą jednostkę z każdą (n^2 par - przy 500 jednostkach i x24
    // ponad 8 ms na klatkę), dzielimy mapę na komórki o boku większym niż największy zasięg odpychania
    // i sprawdzamy tylko jednostki z tej samej i sąsiednich komórek (3x3).
    auto cellOf = [](float v) { return static_cast<int32_t>(std::floor(v / kCellSize)); };
    auto keyOf = [](int32_t cx, int32_t cz) {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(cz));
    };

    {
    PROFILE_SCOPE("świat.rozpychanie.pary");
    keys_.clear();
    for (size_t i = 0; i < w_.units.size(); ++i) {
        const Unit& u = w_.units[i];
        if (!u.alive || u.state == UnitState::Garrison) continue;   // załoga wieży jest w środku
        keys_.push_back({keyOf(cellOf(u.pos.x), cellOf(u.pos.z)), static_cast<int>(i)});
    }
    std::sort(keys_.begin(), keys_.end());
    for (const auto& [key, i] : keys_) {
        Unit& a = w_.units[i];
        const int32_t cx = cellOf(a.pos.x), cz = cellOf(a.pos.z);   // pozycja mogła się zmienić - liczymy na nowo
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int64_t k = keyOf(cx + dx, cz + dz);
                auto it = std::lower_bound(keys_.begin(), keys_.end(), std::pair<int64_t, int>{k, -1});
                for (; it != keys_.end() && it->first == k; ++it) {
                    if (it->second <= i) continue;   // każda para raz
                    resolvePair(a, w_.units[it->second]);
                }
            }
        }
    }
    }

    PROFILE_SCOPE("świat.rozpychanie.uwięzione");
    releaseTrapped(separateDt);
}

} // namespace settlers
