/**
 * world_movement.cpp - ruch jednostek.
 *
 * Ścieżka: setPath wyznacza trasę (linia prosta albo A* na siatce NavGrid), followPath przesuwa
 * jednostkę wzdłuż niej. Rozpychanie tłumu (kto kogo przepuszcza, kto ustępuje) jest w
 * UnitCrowd (unit_crowd.cpp). recoverStall odblokowuje jednostki, które utknęły.
 */
#include "world/world_internal.h"

#include "profiling/profiler.h"

namespace settlers {

// Wyznacza ścieżkę do celu. Gdy linia prosta jest wolna od przeszkód, wystarcza jeden punkt;
// inaczej szukamy trasy algorytmem A* na siatce NavGrid (z częściową ścieżką, gdy cel nieosiągalny).
void World::setPath(Unit& u, const Vec3& target) {
    u.goal = target;
    u.pathIndex = 0;
    u.path.clear();
    if (nav_.lineWalkable(u.pos, target)) {
        u.path.push_back({target.x, 0.0f, target.z});
        ++debugStats.directPaths;
        return;
    }
    ++debugStats.pathRequests;
    nav_.findPath(u.pos, target, u.path, true, 30000);
}

// Odblokowanie jednostki stojącej w miejscu od kStallSeconds:
//  krok 1 (6 s): nowa ścieżka i chwilowe przeciskanie się przez innych,
//  krok 2 (12 s): wyjście ze stanu - przy budynku zadanie jest zaliczane, daleko od niego zgłaszany jest brak dojścia.
void World::recoverStall(Unit& u, int id) {
    // Krok 1: nowa ścieżka i chwilowe przeciskanie się przez innych
    if (u.stallTime < kStallSeconds * 2.0f) {
        if (u.stallTime - kStallSeconds < 0.05f) {
            setPath(u, u.goal);
            u.ghostTimer = 3.0f;
        }
        return;
    }
    // Krok 2: wyjście ze stanu, który się nie udaje
    ++debugStats.stallsRecovered;
    LOG_WARN("[zawieszenie] odblokowanie: {}", describeUnit(id));
    u.stallTime = 0.0f;
    u.stallPos = u.pos;
    Building* b = (u.building >= 0 && u.building < static_cast<int>(buildings.size()) && buildings[u.building].alive)
                      ? &buildings[u.building] : nullptr;
    const float nearBuilding = b ? distanceToBuilding(u.pos, *b) : 1e9f;
    switch (u.state) {
    case UnitState::ReturnHome:
        if (b && nearBuilding < 14.0f) {
            deliverCarriedResource(u, *b);   // tuż przy budynku - oddajemy surowiec w miejscu
        } else if (b) {
            reportAccessFailure(u.building);
            becomeIdleSettler(u);
        }
        break;
    case UnitState::GoToWork:
        if (b && nearBuilding < 14.0f) {
            u.state = UnitState::WorkWait;
            u.timer = 1.0f;
            u.path.clear();
        } else {
            if (b) reportAccessFailure(u.building);
            becomeIdleSettler(u);
        }
        break;
    case UnitState::GoToBarracks:
        if (b && nearBuilding < 14.0f) {
            u.state = UnitState::Training;
            u.path.clear();
        } else {
            if (b) reportAccessFailure(u.building);
            becomeIdleSettler(u);
        }
        break;
    case UnitState::GoBuild:
        if (b && nearBuilding < 14.0f) {
            u.state = UnitState::Building;
            u.path.clear();
        } else {
            if (b) reportAccessFailure(u.building);
            becomeIdleSettler(u);
        }
        break;
    case UnitState::GoGather:
        markNodeUnreachable(u);
        u.state = UnitState::WorkWait;
        u.timer = 1.0f;
        u.path.clear();
        break;
    case UnitState::Moving:
        u.state = UnitState::Idle;
        u.guardPos = u.pos;
        u.path.clear();
        break;
    default:
        break;
    }
}

// Przesuwa jednostkę wzdłuż ścieżki (na zboczach wolniej) i obraca ją w kierunku marszu.
// Zwraca true, gdy jednostka dotarła do końca ścieżki (z dokładnością reachDist).
bool World::followPath(Unit& u, float dt, float reachDist) {
    if (u.pathIndex >= u.path.size()) return true;
    const UnitDef& def = unitDef(u.type);
    float step = def.speed * dt;
    // Na zboczach jednostki zwalniają, po ubitej drodze idą szybciej.
    const Vec3 nrm = terrain_->getNormal(u.pos.x, u.pos.z);
    step *= std::clamp(0.55f + nrm.y * 0.45f, 0.6f, 1.0f);
    if (roadAtCell(u.pos.x, u.pos.z) >= 0) step *= kRoadSpeedBonus;

    while (step > 0.0f && u.pathIndex < u.path.size()) {
        const Vec3& t = u.path[u.pathIndex];
        const bool last = u.pathIndex + 1 == u.path.size();
        const float dx = t.x - u.pos.x, dz = t.z - u.pos.z;
        const float d = std::sqrt(dx * dx + dz * dz);
        const float stopAt = last ? reachDist : 0.0f;
        if (d <= stopAt + 0.001f) {
            ++u.pathIndex;
            continue;
        }
        const float move = std::min(step, d - stopAt);
        u.pos.x += dx / d * move;
        u.pos.z += dz / d * move;
        u.yaw = angleLerp(u.yaw, std::atan2(dx, dz), std::min(1.0f, dt * 10.0f));
        step -= move;
        u.moving = true;
        if (move >= d - stopAt - 0.001f) ++u.pathIndex;
    }
    u.pos.y = heightAt(u.pos.x, u.pos.z);
    return u.pathIndex >= u.path.size();
}

} // namespace settlers
