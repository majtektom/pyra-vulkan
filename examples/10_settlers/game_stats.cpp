#include "game_stats.h"

#include "settlers_world.h"

namespace settlers {

StatsSample sampleWorld(const World& world) {
    StatsSample s;
    s.time = world.gameTime;
    const FactionState& fs = world.factions[kPlayer];
    const FactionState& ef = world.factions[kEnemy];
    s.population = fs.population;
    s.popCap = fs.popCap;
    for (const auto& u : world.units) {
        if (!u.alive) continue;
        if (u.faction == kPlayer) {
            if (u.type == UnitType::Settler) {
                ++s.settlers;
                if (u.state == UnitState::Idle) ++s.idleSettlers;
                else if (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait ||
                         u.state == UnitState::CarrierWalk) ++s.carriers;
                else ++s.workers;
            } else if (u.type == UnitType::Swordsman) ++s.swordsmen;
            else if (u.type == UnitType::Archer) ++s.archers;
        } else {
            ++s.enemyPopulation;
            if (u.type != UnitType::Settler) ++s.enemyArmy;
        }
    }
    for (const auto& b : world.buildings) {
        if (!b.alive) continue;
        if (b.faction == kPlayer) {
            ++s.buildings;
            if (b.constructed) ++s.built;
            else ++s.inProgress;
        } else if (b.faction == kEnemy && b.constructed) {
            ++s.enemyBuilt;
        }
    }
    s.food = fs.res.food();
    s.wood = fs.res[CarryType::Wood];
    s.stone = fs.res[CarryType::Stone];
    s.planks = fs.res[CarryType::Planks];
    s.weapons = fs.res[CarryType::Weapons];
    s.enemiesKilled = fs.enemiesKilled;
    s.unitsLost = fs.unitsLost;
    s.buildingsDestroyed = fs.buildingsDestroyed;
    s.towersCaptured = fs.towersCaptured;
    return s;
}


} // namespace settlers
