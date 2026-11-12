// Wojsko AI: rekrutacja, fale ataku i zwiad.
#include "ai_planner.h"
#include "world_internal.h"

namespace settlers {

// Każde koszary szkolą wojsko (kolejka do 2): dwóch mieczników na jednego łucznika.
void AiPlanner::trainArmy(int f) {
    FactionState& fs = w_.factions[f];
    for (int i : eco_[f].own[static_cast<size_t>(BuildingType::Barracks)]) {
        const Building& b = w_.buildings[i];
        if (!b.alive || !b.constructed || b.trainQueue.size() >= 2) continue;
        const UnitType type = (fs.soldiersTrained % 3 == 2) ? UnitType::Archer : UnitType::Swordsman;
        w_.queueTraining(i, type);
    }
}

// Fala ataku: gdy minie czas i armia jest dość liczna, wszyscy oprócz 2 obrońców
// ruszają na najbliższy budynek przeciwnika. Kolejne fale wymagają większej armii.
void AiPlanner::launchAttackWave(int f, float dt) {
    FactionState& fs = w_.factions[f];
    fs.waveTimer -= dt;
    if (fs.waveTimer > 0.0f) return;

    // Wolni żołnierze (nie walczą i nie są w marszu bojowym).
    std::vector<int> army;
    for (size_t i = 0; i < w_.units.size(); ++i) {
        const Unit& u = w_.units[i];
        if (u.alive && u.faction == f && u.type != UnitType::Settler && static_cast<int>(i) != fs.aiScout &&
            (u.state == UnitState::Idle || (u.state == UnitState::Moving && !u.attackMove))) {
            army.push_back(static_cast<int>(i));
        }
    }
    // Pierwsza fala mała (3 / 4 / 5 wg poziomu), kolejne większe - najwyżej o 4. Obrońców: 1 przy małej armii, 2 przy większej.
    const int minWave = (w_.difficulty == Difficulty::Easy ? 3 : (w_.difficulty == Difficulty::Normal ? 4 : 5)) + std::min(fs.waveNumber, 4);
    const int defenders = army.size() >= 8 ? 2 : 1;
    if (static_cast<int>(army.size()) < minWave + defenders) {
        fs.waveTimer = 20.0f;   // za mało wojska - sprawdzimy za 20 s
        return;
    }

    // Żołnierze najbliżej zamku zostają na obronie.
    const Vec3 home = homeOf(f);
    std::sort(army.begin(), army.end(), [&](int a, int b) { return distanceXZ(w_.units[a].pos, home) < distanceXZ(w_.units[b].pos, home); });
    army.erase(army.begin(), army.begin() + defenders);

    // Cel: ZNANY budynek przeciwnika (na terenie odkrytym przez AI) najbliższy naszemu zamkowi.
    // Nie znamy żadnego - zwiadowca szuka dalej, fala poczeka.
    int target = -1;
    float best = std::numeric_limits<float>::max();
    for (size_t i = 0; i < w_.buildings.size(); ++i) {
        const Building& b = w_.buildings[i];
        if (!b.alive || b.faction == f || !knows(f, b.pos)) continue;
        const float d = distanceXZ(b.pos, home);
        if (d < best) {
            best = d;
            target = static_cast<int>(i);
        }
    }
    if (target < 0) {
        logDecision(f, "armia gotowa, ale nie zna jeszcze żadnego budynku wroga - czeka na zwiad");
        fs.waveTimer = 20.0f;
        return;
    }
    if (target >= 0) {
        w_.commandAttackBuilding(army, target);
        fs.waveNumber++;
        logDecision(f, "fala ataku nr " + std::to_string(fs.waveNumber) + ": " + std::to_string(army.size()) + " żołnierzy na " +
                             buildingDef(w_.buildings[target].type).name);
        w_.pushMessage("Armia wroga wyrusza do ataku! (" + std::to_string(army.size()) + " żołnierzy)",
                    {1.0f, 0.35f, 0.3f, 1.0f});
    }
    fs.waveTimer = w_.difficulty == Difficulty::Easy ? 260.0f : (w_.difficulty == Difficulty::Normal ? 180.0f : 120.0f);
}

// Najbliższy (od zamku) nieodkryty ląd: pierścienie co 40 jednostek, 24 kierunki. Woda i szczyty odpadają.
bool AiPlanner::unexploredTarget(int f, const Vec3& from, Vec3& target) const {
    const Vec3 home = homeOf(f);
    const auto& failed = scoutFailed_[static_cast<size_t>(f)];
    for (float r = 120.0f; r < 2.0f * kWorldHalf; r += 40.0f) {
        for (int k = 0; k < 24; ++k) {
            const float a = static_cast<float>(k) * 2.0f * PI / 24.0f + r * 0.013f;   // przesunięcie: pierścienie nie w jednej linii
            const Vec3 p{home.x + std::cos(a) * r, 0.0f, home.z + std::sin(a) * r};
            if (std::abs(p.x) > kWorldHalf - 10.0f || std::abs(p.z) > kWorldHalf - 10.0f) continue;
            const float h = w_.heightAt(p.x, p.z);
            if (h < kWaterLevel + 2.0f || h > kMountainLevel + 15.0f) continue;
            if (w_.exploredBy(f, p)) continue;
            if (!w_.nav_.sameRegion(from, p)) continue;   // za wodą / w zamkniętej dolinie - pieszo się nie dojdzie
            bool tried = false;
            for (const Vec3& q : failed) tried |= distanceXZ(q, p) < 60.0f;
            if (tried) continue;
            target = p;
            return true;
        }
    }
    return false;
}

// Zwiad (mgła wojny AI): dopóki AI nie zna wroga albo zna mniej niż 40% mapy, jeden żołnierz (najchętniej łucznik -
// widzi najdalej) chodzi na kolejne nieodkryte miejsca. Bez mgły AI zwiad jest zbędny.
void AiPlanner::scout(int f, float dt) {
    if (!w_.aiFogOfWar) return;
    FactionState& fs = w_.factions[f];
    fs.aiScoutTimer -= dt;
    if (fs.aiScoutTimer > 0.0f) return;
    fs.aiScoutTimer = 6.0f;
    const bool enemyKnown = !eco_[f].knownEnemyBuildings.empty();
    if (enemyKnown && w_.exploredFraction(f) >= 0.4f) {
        fs.aiScout.reset();   // zwiad skończony - żołnierz wraca do armii
        return;
    }
    // Zwiadowca żyje i jeszcze idzie - nie przeszkadzamy.
    if (fs.aiScout >= 0 && w_.units[fs.aiScout].alive && w_.units[fs.aiScout].state == UnitState::Moving) return;
    // Stanął, a cel wciąż nieodkryty - nie doszedł (zablokowana droga); następnym razem inny cel.
    auto& failed = scoutFailed_[static_cast<size_t>(f)];
    if (fs.aiScout >= 0 && w_.units[fs.aiScout].alive && !w_.exploredBy(f, scoutGoal_[static_cast<size_t>(f)]) &&
        distanceXZ(scoutGoal_[static_cast<size_t>(f)], Vec3{}) > 0.0f) {
        failed.push_back(scoutGoal_[static_cast<size_t>(f)]);
        if (failed.size() > 64) failed.erase(failed.begin());
    }
    if (fs.aiScout < 0 || !w_.units[fs.aiScout].alive) {
        int best = -1;
        for (size_t i = 0; i < w_.units.size(); ++i) {
            const Unit& u = w_.units[i];
            if (!u.alive || u.faction != f || u.type == UnitType::Settler || u.state != UnitState::Idle) continue;
            if (best < 0 || (u.type == UnitType::Archer && w_.units[best].type != UnitType::Archer)) best = static_cast<int>(i);
        }
        if (best < 0) return;   // nie ma wolnego żołnierza
        fs.aiScout = best;
        logDecision(f, std::string("wysyła zwiadowcę (") + unitDef(w_.units[best].type).name + ") - " +
                             (enemyKnown ? "mało znanej mapy" : "nie wie, gdzie jest wróg"));
    }
    Vec3 target;
    if (!unexploredTarget(f, w_.units[fs.aiScout].pos, target)) {
        fs.aiScout.reset();
        return;
    }
    scoutGoal_[static_cast<size_t>(f)] = target;
    w_.commandMove({fs.aiScout.get()}, target, false);
}

} // namespace settlers
