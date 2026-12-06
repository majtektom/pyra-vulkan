// Wojsko AI: rekrutacja, fale ataku i zwiad.
#include "ai/ai_planner.h"
#include "world/world_internal.h"
#include "rules/ai_economy_rules.h"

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

// Obrona terytorium: po ataku na dowolny budynek/jednostkę AI wysyła wolnych żołnierzy
// w rejon ataku (attackMove), zamiast czekać, aż wróg podejdzie pod zamek.
void AiPlanner::defendTerritory(int f) {
    FactionState& fs = w_.factions[f];
    if (w_.gameTime - fs.lastAttackTime > kDefenseRecentSeconds) return;
    if (w_.gameTime - defenseOrderTime_[static_cast<size_t>(f)] < kDefenseOrderCooldown) return;
    defenseOrderTime_[static_cast<size_t>(f)] = w_.gameTime;

    const Vec3 home = homeOf(f);
    const Vec3 threat = fs.lastAttackPos;
    // Ktoś już stoi/idzie w rejonie ataku - nie resetuj mu rozkazu w cooldownie.
    for (const auto& u : w_.units) {
        if (!u.alive || u.faction != f || u.type == UnitType::Settler) continue;
        if (distanceXZ(u.pos, threat) > kDefenseAlreadyThereRadius) continue;
        if (u.state == UnitState::Idle || (u.state == UnitState::Moving && u.attackMove)) return;
    }
    std::vector<int> freeSoldiers;
    for (size_t i = 0; i < w_.units.size(); ++i) {
        const Unit& u = w_.units[i];
        if (!u.alive || u.faction != f || u.type == UnitType::Settler || static_cast<int>(i) == fs.aiScout) continue;
        if (u.homeTower >= 0) continue;   // załoga wieży zostaje na miejscu
        if (u.state != UnitState::Idle && !(u.state == UnitState::Moving && !u.attackMove)) continue;
        freeSoldiers.push_back(static_cast<int>(i));
    }
    const int defenders = static_cast<int>(freeSoldiers.size()) >= kArmyDefendersLargeFrom
                              ? kArmyDefendersLarge : kArmyDefendersSmall;
    if (static_cast<int>(freeSoldiers.size()) <= defenders) return;

    // Najbliżsi zamkowi zostają jako minimalna osłona; reszta idzie w rejon ataku.
    std::sort(freeSoldiers.begin(), freeSoldiers.end(), [&](int a, int b) {
        return distanceXZ(w_.units[a].pos, home) < distanceXZ(w_.units[b].pos, home);
    });
    std::vector<int> defendersToSend(freeSoldiers.begin() + defenders, freeSoldiers.end());
    if (defendersToSend.empty()) return;
    w_.commandMove(defendersToSend, threat, true);
    const size_t n = defendersToSend.size();
    logDecision(f, "obrona: " + std::to_string(n) + (n == 1 ? " żołnierza" : " żołnierzy") + " w rejon ataku (" +
                       std::to_string(static_cast<int>(distanceXZ(threat, home))) + " od zamku)");
}

// Wymagana liczebność fali: rośnie z numerem fali i karą po porażce. To nie jest zegar -
// ten wynik zasila utility armii (im mniej brakuje, tym wyższa ocena wojska).
int AiPlanner::waveArmyBase(int /*f*/) const {
    return w_.difficulty == Difficulty::Easy ? kArmyRequiredEasy
         : (w_.difficulty == Difficulty::Normal ? kArmyRequiredNormal : kArmyRequiredHard);
}

// Limit z ludności: najwyżej kArmyMaxPopulationShare osadników frakcji idzie w fali, ale nigdy
// mniej niż baza poziomu (mała osada na trudnym poziomie nie atakuje mniejszą armią niż zwykle).
int AiPlanner::waveArmyLimit(int f) const {
    const int fromPopulation = static_cast<int>(static_cast<float>(w_.factions[f].population) * kArmyMaxPopulationShare);
    return std::max(waveArmyBase(f), fromPopulation);
}

// Ile żołnierzy AI zbiera przed kolejną falą ataku (rośnie z numerem fali i porażkami, do limitu z ludności).
int AiPlanner::requiredWaveArmy(int f) const {
    const FactionState& fs = w_.factions[f];
    // Każda kolejna fala i każda porażka zwiększają wymaganą armię - aż do limitu z ludności.
    return std::min(waveArmyBase(f) + fs.waveNumber + fs.wavePenalty, waveArmyLimit(f));
}

// Cel ataku: najbliższy znany budynek wroga, ale słaby punkt (w budowie, niskie PŻ, pusta wieża)
// dostaje premię do oceny, więc zwiad ma realny wpływ na wybór kierunku.
int AiPlanner::pickAttackTarget(int f, const Vec3& home, bool& weak) const {
    int target = -1;
    float best = std::numeric_limits<float>::max();
    weak = false;
    for (int i : eco_[f].knownEnemyBuildings) {
        if (i < 0 || i >= static_cast<int>(w_.buildings.size())) continue;
        const Building& b = w_.buildings[static_cast<size_t>(i)];
        if (!b.alive || b.faction == f || !knows(f, b.pos)) continue;
        const float maxHp = buildingDef(b.type).maxHp;
        const bool weakPoint = !b.constructed || b.hp < maxHp * 0.5f ||
                               (b.type == BuildingType::Tower && w_.garrisonOf(i) == 0);
        const float score = distanceXZ(b.pos, home) - (weakPoint ? 100.0f : 0.0f);
        if (score < best) {
            best = score;
            target = i;
            weak = weakPoint;
        }
    }
    return target;
}

// CalculateArmyUtility: 0-50 za liczebność, +20 za znany cel, +10 za słaby punkt, +20 za bezpieczną gospodarkę.
// Próg ataku jest w kArmyUtilityThreshold - armia rusza, gdy suma przekroczy go organicznie, bez zegara.
float AiPlanner::calculateArmyUtility(int f, int attackers, int required, int target, bool weak, bool safe) const {
    if (attackers < kArmyMinimumAttackers) return 0.0f;
    float score = std::min(kArmyUtilityArmyMax,
                           static_cast<float>(attackers) / static_cast<float>(std::max(1, required)) * kArmyUtilityArmyMax);
    if (target >= 0) score += kArmyUtilityIntelKnown;
    if (target >= 0 && weak) score += kArmyUtilityIntelWeak;
    if (safe) score += kArmyUtilityEconomy;
    return score;
}

// Fala ataku: decyduje utility, nie odliczanie 180 s. Po fali jest tylko krótka przerwa na przegrupowanie.
void AiPlanner::launchAttackWave(int f, float dt) {
    FactionState& fs = w_.factions[f];

    // Fala już trwa: czekamy na wynik. Sukces = zniszczony budynek wroga albo zdobyta wieża.
    // Porażka (armia wybita albo walka utknęła) zwiększa wymaganą armię na następną falę.
    if (fs.waveActive) {
        const bool success = fs.buildingsDestroyed > fs.waveDestroyedAtStart ||
                             fs.towersCaptured > fs.waveCapturedAtStart;
        // Liczą się tylko żołnierze tej fali (aiWave) - obrońcy wysłani przez defendTerritory też mają
        // attackMove, ale ich walka nie powinna przedłużać fali do timeoutu.
        bool engaged = false;
        if (!success) {
            for (const auto& u : w_.units) {
                if (!u.alive || u.faction != f || !u.aiWave) continue;
                if (u.state == UnitState::Attack || u.state == UnitState::Moving) { engaged = true; break; }
            }
        }
        const float elapsed = w_.gameTime - fs.waveStartTime;
        if (success || (!engaged && elapsed > kArmyWaveIdleSeconds) || elapsed > kArmyWaveTimeoutSeconds) {
            for (auto& u : w_.units) {
                if (u.faction == f) u.aiWave = false;   // fala skończona - żołnierze wracają do puli armii
            }
        }
        if (success) {
            fs.waveActive = false;
            fs.wavePenalty = 0;
            fs.waveTimer = kArmyRegroupSeconds;
            logDecision(f, "fala ataku nr " + std::to_string(fs.waveNumber) +
                                 " zakończona sukcesem - budynek zniszczony lub wieża zdobyta");
        } else if ((!engaged && elapsed > kArmyWaveIdleSeconds) || elapsed > kArmyWaveTimeoutSeconds) {
            fs.waveActive = false;
            // Kara rośnie stopniowo (+3), ale tylko do limitu z ludności: dalsze porażki nie mogą
            // wymagać armii, której osada nie jest w stanie wystawić (AI przestałoby atakować).
            const int headroom = std::max(0, waveArmyLimit(f) - waveArmyBase(f) - fs.waveNumber);
            fs.wavePenalty = std::min(fs.wavePenalty + kArmyPenaltyStep, headroom);
            fs.waveTimer = kArmyRegroupSeconds;
            logDecision(f, "fala ataku nr " + std::to_string(fs.waveNumber) + " nieudana - następna wymaga " +
                                 std::to_string(requiredWaveArmy(f)) + " żołnierzy (limit z ludności " +
                                 std::to_string(waveArmyLimit(f)) + ")");
        }
        return;
    }

    // Krótkie odliczanie po fali / nieudanej próbie - nie jest to warunek ataku, tylko oszczędność zapytań.
    if (fs.waveTimer > 0.0f) {
        fs.waveTimer -= dt;
        if (fs.waveTimer > 0.0f) return;
    }

    // Wolni żołnierze (nie walczą i nie są w marszu bojowym; zwiadowca zostaje na zwiadzie).
    std::vector<int> army;
    for (size_t i = 0; i < w_.units.size(); ++i) {
        const Unit& u = w_.units[i];
        if (u.alive && u.faction == f && u.type != UnitType::Settler && static_cast<int>(i) != fs.aiScout &&
            (u.state == UnitState::Idle || (u.state == UnitState::Moving && !u.attackMove))) {
            army.push_back(static_cast<int>(i));
        }
    }
    const int defenders = static_cast<int>(army.size()) >= kArmyDefendersLargeFrom ? kArmyDefendersLarge : kArmyDefendersSmall;
    if (static_cast<int>(army.size()) <= defenders) {
        fs.waveTimer = kArmyRecheckSeconds;
        return;
    }
    const int attackers = static_cast<int>(army.size()) - defenders;
    const int required = requiredWaveArmy(f);
    const Vec3 home = homeOf(f);
    bool weak = false;
    const int target = pickAttackTarget(f, home, weak);

    // Brak znanego celu: atak bez zwiadu byłby strzelaniem na oślep. Sprawdzamy to jawnie, a nie
    // przez próg utility - zmiana stałych utility nie może doprowadzić do ataku na budynek -1.
    if (target < 0) {
        if (attackers >= required) logDecision(f, "armia gotowa, ale nie zna jeszcze żadnego budynku wroga - czeka na zwiad");
        fs.waveTimer = kArmyNoTargetRecheckSeconds;
        return;
    }

    const bool recentlyAttacked = w_.gameTime - fs.lastAttackTime < kArmyUtilitySafeSeconds;
    const bool safe = !recentlyAttacked && !eco_[f].peopleShort && eco_[f].have.food() >= kAiStockFood;
    const float utility = calculateArmyUtility(f, attackers, required, target, weak, safe);
    if (utility < kArmyUtilityThreshold) {
        fs.waveTimer = kArmyRecheckSeconds;   // jeszcze nie teraz - sprawdzimy później
        return;
    }

    // Żołnierze najbliżej zamku zostają na obronie.
    std::sort(army.begin(), army.end(), [&](int a, int b) { return distanceXZ(w_.units[a].pos, home) < distanceXZ(w_.units[b].pos, home); });
    army.erase(army.begin(), army.begin() + defenders);

    w_.commandAttackBuilding(army, target);
    for (int i : army) w_.units[static_cast<size_t>(i)].aiWave = true;
    fs.waveActive = true;
    fs.waveTarget = target;
    fs.waveStartTime = w_.gameTime;
    fs.waveArmySize = static_cast<int>(army.size());
    fs.waveDestroyedAtStart = fs.buildingsDestroyed;
    fs.waveCapturedAtStart = fs.towersCaptured;
    fs.waveNumber++;
    fs.waveTimer = kArmyRegroupSeconds;
    logDecision(f, "atak (utility " + std::to_string(static_cast<int>(utility)) + "): " + std::to_string(army.size()) +
                         " żołnierzy na " + buildingDef(w_.buildings[target].type).name +
                         (weak ? " (słaby punkt)" : "") + (safe ? "; gospodarka bezpieczna" : "; gospodarka pod presją"));
    w_.pushMessage("Armia wroga wyrusza do ataku! (" + std::to_string(army.size()) + " żołnierzy)",
                MsgKind::Danger);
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

// Utility zwiadu: (1 - odkryta mapa) * 40 + 30 za brak wiedzy o wrogu + 10/15 za potrzebę celu ataku.
// Zagrożenie zamku zeruje zwiad - wtedy żołnierz ma bronić, a nie chodzić po mapie.
float AiPlanner::scoutUtility(int f) const {
    const FactionState& fs = w_.factions[f];
    if (w_.gameTime - fs.lastAttackTime < kScoutThreatSeconds) return 0.0f;
    const float explored = std::clamp(w_.exploredFraction(f), 0.0f, 1.0f);
    const bool enemyKnown = !eco_[f].knownEnemyBuildings.empty();
    if (enemyKnown && explored >= kScoutMapEnough) return 0.0f;
    float score = (1.0f - explored) * kScoutExploreMax;
    score += enemyKnown ? kScoutEnemyKnownBonus : kScoutEnemyUnknownBonus;
    if (!enemyKnown && eco_[f].soldiers >= kScoutAttackIntelArmy) score += kScoutAttackIntelBonus;
    return score;
}

// Zwiad (mgła wojny AI): dopóki utility zwiadu jest powyżej progu, jeden żołnierz (najchętniej łucznik -
// widzi najdalej) chodzi na kolejne nieodkryte miejsca. Bez mgły AI zwiad jest zbędny.
void AiPlanner::scout(int f, float dt) {
    if (!w_.aiFogOfWar) return;
    FactionState& fs = w_.factions[f];
    fs.aiScoutTimer -= dt;
    if (fs.aiScoutTimer > 0.0f) return;
    fs.aiScoutTimer = kScoutInterval;

    const float utility = scoutUtility(f);
    if (utility < kScoutUtilityThreshold) {
        // Koniec zwiadu albo zagrożenie: żołnierz wraca do zamku i armii.
        if (fs.aiScout >= 0 && w_.units[fs.aiScout].alive && w_.units[fs.aiScout].state == UnitState::Moving) {
            w_.commandMove({fs.aiScout.get()}, homeOf(f), false);
        }
        fs.aiScout.reset();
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
    const bool enemyKnown = !eco_[f].knownEnemyBuildings.empty();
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
                             (enemyKnown ? "mało znanej mapy" : "nie wie, gdzie jest wróg") +
                             " [utility " + std::to_string(static_cast<int>(utility)) + "]");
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
