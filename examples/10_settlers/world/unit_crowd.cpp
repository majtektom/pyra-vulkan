#include "world/unit_crowd.h"

#include <algorithm>
#include <vector>

#include "world/settlers_world.h"

namespace settlers {

UnitCrowd::UnitCrowd(World& world) : w_(world), movement_(world.nav_) {}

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

void UnitCrowd::update(float dt) {
    movement_.update(dt, [this](std::vector<engine3d::Crowd::Agent>& agents) {
        agents.reserve(w_.units.size());
        agentUnit_.clear();
        for (size_t i = 0; i < w_.units.size(); ++i) {
            Unit& u = w_.units[i];
            if (!u.alive || u.state == UnitState::Garrison) continue;   // załoga wieży jest w środku
            const bool walking = isWalking(u);
            agents.push_back({&u.pos, unitDef(u.type).radius, isFixed(u), walking,
                              walking ? &u.path[u.pathIndex] : nullptr, passesThrough(u),
                              w_.isWorkerOnFarm(u, static_cast<int>(i))});
            agentUnit_.push_back(static_cast<int>(i));
        }
    });
}

} // namespace settlers
