#include "app/game_stats.h"

#include <nlohmann/json.hpp>

#include "world/settlers_world.h"

namespace settlers {

nlohmann::json statsToJson(const std::deque<StatsSample>& samples) {
    nlohmann::json out = nlohmann::json::array();
    for (StatsSample s : samples) {   // kopia: fields() przyjmuje referencję niestałą (wspólna z odczytem)
        nlohmann::json j;
        auto write = [&j](const char* name, const auto& v) { j[name] = v; };
        fields(write, s);
        out.push_back(std::move(j));
    }
    return out;
}

// Próbki statystyk partii (wykresy) z tablicy JSON zapisu.
std::deque<StatsSample> statsFromJson(const nlohmann::json& array) {
    std::deque<StatsSample> out;
    if (!array.is_array()) return out;
    for (const auto& j : array) {
        if (!j.is_object()) continue;
        StatsSample s;
        auto read = [&j](const char* name, auto& v) {
            auto it = j.find(name);
            if (it != j.end() && it->is_number()) v = it->get<std::remove_reference_t<decltype(v)>>();
        };
        fields(read, s);
        out.push_back(s);
    }
    return out;
}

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
