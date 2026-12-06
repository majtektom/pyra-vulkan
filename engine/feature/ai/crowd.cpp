// Rozpychanie tłumu metodą Jacobiego na drzewie AABB silnika fizyki (opis w crowd.h).
#include "feature/ai/crowd.h"

#include <algorithm>
#include <cmath>

namespace engine3d {

namespace {
constexpr float kFar = 1.0e6f;   // tu odkładamy nieużywane kule (poza zasięgiem zapytań)
} // namespace

Crowd::Crowd(NavGrid& nav, float cellSize) : nav_(nav) {
    (void)cellSize;
    space_.setGravity({0.0f, 0.0f, 0.0f});   // kroku fizyki nie ma - świat służy za drzewo AABB i kształty kul
}

// Kula agenta w drzewie AABB fizyki (ciało kinematyczne - fizyka go nie przesuwa), pozycja z gry.
void Crowd::syncBody(int index, const Agent& a) {
    using namespace physics;
    const float radius = std::max(0.05f, a.radius * kOverlap);
    if (index >= static_cast<int>(bodies_.size())) {
        bodies_.push_back(kInvalidBody);
        bodyRadius_.push_back(-1.0f);
    }
    BodyId& id = bodies_[static_cast<size_t>(index)];
    if (id == kInvalidBody || bodyRadius_[static_cast<size_t>(index)] != radius) {
        if (id != kInvalidBody) space_.destroyBody(id);
        BodyDesc d;
        d.type = BodyType::Kinematic;
        d.shape = Shape::sphere(radius);
        d.position = {a.pos->x, 0.0f, a.pos->z};
        d.userId = index;
        id = space_.createBody(d);
        bodyRadius_[static_cast<size_t>(index)] = radius;
    }
    if (space_.body(id).layer != 1u) space_.setCollisionFilter(id, 1u, 1u);
    const Vec3& p = space_.body(id).position;
    if (p.x != a.pos->x || p.z != a.pos->z) space_.setTransform(id, {a.pos->x, 0.0f, a.pos->z}, {0.0f, 0.0f, 0.0f, 1.0f});
}

// Odwrotność masy agenta: im mniejsza, tym mniej ustępuje (pracujący 0 - wcale).
float Crowd::inverseMass(const Agent& a) { return a.fixed ? 0.0f : (a.walking ? 1.0f / kWalkerMass : 1.0f); }

// Agent stojący w komórce zablokowanej (np. postawiono na nim budynek) zostaje przeniesiony do najbliższej wolnej
// komórki (szukanie do 10 komórek wokół) - inaczej utknąłby na zawsze.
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
        if (d > 0.001f) {
            a.pos->x += dx / d * step;
            a.pos->z += dz / d * step;
        }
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
    agents.erase(std::remove_if(agents.begin(), agents.end(), [](const Agent& a) { return a.pos == nullptr; }), agents.end());

    // 1. Kule agentów: nowe (jednostek przybyło) i inna kolejność listy - na miejsce. Pozostałe kule leżą tam, gdzie
    //    jednostki były w poprzednim wywołaniu (0,05 s temu) - sąsiadów szukamy z zapasem kQueryMargin, a odległość
    //    liczymy na bieżących pozycjach, więc nie trzeba przesuwać wszystkich kul dwa razy na wywołanie.
    //    Nieużywane (jednostek ubyło) - daleko i bez kolizji.
    for (int i = 0; i < static_cast<int>(agents.size()); ++i) {
        const Agent& a = agents[static_cast<size_t>(i)];
        if (i >= static_cast<int>(bodies_.size()) || bodyRadius_[static_cast<size_t>(i)] != std::max(0.05f, a.radius * kOverlap) ||
            space_.body(bodies_[static_cast<size_t>(i)]).layer != 1u) {
            syncBody(i, a);
            continue;
        }
        const Vec3& p = space_.body(bodies_[static_cast<size_t>(i)]).position;
        if (std::abs(p.x - a.pos->x) > kQueryMargin * 0.5f || std::abs(p.z - a.pos->z) > kQueryMargin * 0.5f) syncBody(i, a);
    }
    for (size_t i = agents.size(); i < bodies_.size(); ++i) {
        if (space_.body(bodies_[i]).layer == 0u) continue;   // już odłożona
        space_.setCollisionFilter(bodies_[i], 0u, 0u);
        space_.setTransform(bodies_[i], {kFar + static_cast<float>(i) * 10.0f, 0.0f, kFar}, {0.0f, 0.0f, 0.0f, 1.0f});
    }
    activeCount_ = static_cast<int>(agents.size());
    if (agents.empty()) return;

    // 2. Jacobi: każdy agent osobno sumuje, o ile wypychają go sąsiedzi, i zapisuje TYLKO swoje przesunięcie.
    //    Sąsiadów zna drzewo AABB fizyki. Zapisy się nie krzyżują, więc agenci liczą się równolegle na wszystkich
    //    wątkach (w przeciwieństwie do solvera Sequential Impulses, który od razu zmienia prędkości obu ciał pary).
    //    Wypchnięcie dzielone jak masą: lżejszy (stojący) bierze większą część, pracujący nie rusza się wcale.
    float maxRadius = 0.0f;
    for (const Agent& a : agents) maxRadius = std::max(maxRadius, a.radius * kOverlap);
    pushes_.assign(agents.size(), Vec3{});
    // Mały tłum na jednym wątku - rozdanie zadań kosztowałoby więcej niż samo liczenie.
    const int chunk = agents.size() < kParallelFrom ? static_cast<int>(agents.size()) : 32;
    space_.prepareQueries();   // zapytanie na każdego agenta - szerokie drzewo (SIMD) się opłaca
    space_.runParallel(static_cast<int>(agents.size()), chunk, [&](int begin, int end) {
        for (int i = begin; i < end; ++i) {
            const Agent& a = agents[static_cast<size_t>(i)];
            const float wa = inverseMass(a);
            if (wa == 0.0f || a.passThrough) continue;
            const float ra = a.radius * kOverlap, reach = ra + maxRadius + kQueryMargin;
            const float ax = a.pos->x, az = a.pos->z;
            Vec3 push{};
            space_.broadphaseTree().query({ax - reach, -reach, az - reach}, {ax + reach, reach, az + reach}, [&](int bodyIndex) {
                const int j = space_.body(bodyIndex).userId;
                if (j == i || j < 0 || j >= static_cast<int>(agents.size())) return true;
                const Agent& b = agents[static_cast<size_t>(j)];
                if (b.passThrough) return true;
                const float wb = inverseMass(b);
                float dx = ax - b.pos->x, dz = az - b.pos->z;
                const float minD = ra + b.radius * kOverlap;
                if (std::abs(dx) >= minD || std::abs(dz) >= minD) return true;
                float d = std::sqrt(dx * dx + dz * dz);
                if (d >= minD) return true;
                if (d < 0.01f) {   // w jednym punkcie: rozsuwamy wzdłuż X, kierunek z kolejności (obaj w przeciwne strony)
                    dx = i < j ? -1.0f : 1.0f;
                    dz = 0.0f;
                    d = 1.0f;
                }
                const float share = wa / (wa + wb);
                const float amount = (minD - std::min(d, minD)) * share * kRelax / d;
                push.x += dx * amount;
                push.z += dz * amount;
                return true;
            });
            pushes_[static_cast<size_t>(i)] = push;
        }
    });

    // 3. Przesunięcia do gry - tylko na przechodnią komórkę siatki nawigacji (każdy agent zmienia tylko siebie).
    space_.runParallel(static_cast<int>(agents.size()), std::max(chunk, 64), [&](int begin, int end) {
        for (int i = begin; i < end; ++i) {
            Agent& a = agents[static_cast<size_t>(i)];
            const Vec3& p = pushes_[static_cast<size_t>(i)];
            if (p.x == 0.0f && p.z == 0.0f) continue;
            const float nx = a.pos->x + p.x, nz = a.pos->z + p.z;
            if (nav_.isWalkableWorld(nx, nz)) {
                a.pos->x = nx;
                a.pos->z = nz;
            }
        }
    });
    releaseTrapped(separateDt, agents);
    // Kule tam, gdzie teraz stoją jednostki (zapytania forEachNear widzą prawdziwe położenie; drzewo przebudowuje
    //    się tylko dla kul, które wyszły poza swój "gruby" AABB).
    for (int i = 0; i < static_cast<int>(agents.size()); ++i) syncBody(i, agents[static_cast<size_t>(i)]);
    space_.prepareQueries();   // dla forEachNear gry do następnej aktualizacji
}

void Crowd::forEachNear(const Vec3& center, float radius, float margin, const std::function<void(int)>& fn) const {
    if (activeCount_ == 0) return;
    const float r = radius + margin;
    space_.broadphaseTree().query({center.x - r, -r, center.z - r}, {center.x + r, r, center.z + r}, [&](int bodyIndex) {
        const auto& b = space_.body(bodyIndex);
        if (b.alive && b.userId >= 0 && b.userId < activeCount_ && b.layer != 0u) fn(b.userId);
        return true;
    });
}

} // namespace engine3d
