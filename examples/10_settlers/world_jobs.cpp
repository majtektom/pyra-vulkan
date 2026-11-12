// Ludność i obsada prac: rekrutacja osadników, priorytety i ratowanie transportu.
#include "settlers_world.h"
#include "world_internal.h"

namespace settlers {

// Dla każdej frakcji: liczy populację i limit ludności, zamek przyjmuje nowych osadników
// (za żywność; za darmo, gdy osadników prawie nie ma), a co 0,5 s przydzielane są prace.
void World::updateFactions(float dt) {
    for (int faction = 0; faction < kFactionCount; ++faction) {
        FactionState& fs = factions[faction];
        fs.population = 0;
        fs.popCap = 0;
        int idleSettlers = 0;
        int settlerCount = 0;
        for (const auto& u : units) {
            if (!u.alive || u.faction != faction) continue;
            ++fs.population;
            if (u.type == UnitType::Settler) ++settlerCount;
            if (u.type == UnitType::Settler && u.state == UnitState::Idle) ++idleSettlers;
        }
        for (const auto& b : buildings) {
            if (b.alive && b.faction == faction && b.constructed) fs.popCap += buildingDef(b.type).popBonus;
        }
        fs.popCap = std::min(fs.popCap, kMaxPopulation);

        // Zamek przyjmuje nowych osadników, gdy brakuje rąk do pracy
        if (fs.castle >= 0 && buildings[fs.castle].alive) {
            Building& castle = buildings[fs.castle];
            castle.settlerTimer += dt;
            int jobs = 0;
            for (const auto& b : buildings) {
                if (!b.alive || b.faction != faction || b.sleeping) continue;
                if (!b.constructed) jobs += b.delivered.total() > 0 || buildingDef(b.type).cost.total() == 0 ? 1 : 0;
                else if (buildingDef(b.type).needsWorker && b.worker < 0) jobs += 1;
                else if (needsRepair(b) && gameTime - b.lastDamagedTime > kRecoveryDelay && !b.repairBlocked) jobs += 1;
            }
            int carriers = 0;
            for (const auto& u : units) {
                if (u.alive && u.faction == faction && isCarrierState(u.state)) ++carriers;
            }
            const int carrierTarget = carrierTargetOf(faction);
            jobs += std::max(0, carrierTarget - carriers);
            const int wantedIdle = std::max(2, jobs + 1);
            // Darmowy osadnik, gdy osadników prawie nie ma albo po wybiciu tragarzy (nawet bez żywności
            // w magazynie) - inaczej brak rąk do noszenia towarów blokuje całą gospodarkę na zawsze.
            const bool carrierEmergency = carrierTarget >= 2 && carriers < 2;
            const int settlerCost = (settlerCount < 3 || carrierEmergency) ? 0 : 3;
            if (castle.settlerTimer >= 7.0f && idleSettlers < wantedIdle && fs.population < fs.popCap &&
                fs.res.food() >= settlerCost) {
                castle.settlerTimer = 0.0f;
                spend(faction, Resources{{CarryType::AnyFood, settlerCost}});
                const int id = spawnUnit(UnitType::Settler, faction, castle.door());
                units[id].timer = 0.5f;
                if (faction == kPlayer) {
                    pushMessage("Nowy osadnik przybył do zamku", {0.8f, 0.9f, 1.0f, 1.0f});
                    emitSound("settler", castle.door(), 0.5f, false);
                }
            } else if (faction == kPlayer && fs.population >= fs.popCap && idleSettlers < wantedIdle && jobs > 0 &&
                       gameTime - fs.popCapMsgTime > 45.0f) {
                fs.popCapMsgTime = gameTime;
                pushMessage(fs.popCap >= kMaxPopulation
                                ? "Osiągnięto maksymalną ludność (" + std::to_string(kMaxPopulation) + ") - kolejne domy nie zwiększą limitu"
                                : std::string("Limit populacji osiągnięty - zbuduj Dom"),
                            {1.0f, 0.85f, 0.4f, 1.0f});
            }
        }

        // Puste wieże dostają załogę z wolnych żołnierzy.
        fs.garrisonTimer -= dt;
        if (fs.garrisonTimer <= 0.0f) {
            fs.garrisonTimer = 2.0f;
            autoGarrison(faction);
        }

        fs.jobTimer -= dt;
        if (fs.jobTimer <= 0.0f) {
            fs.jobTimer = 0.5f;
            dispatchJobs(faction);
        }
    }
}

// Osadnik do pracy przy budynku: wolny, a gdy takiego nie ma - czekający tragarz (zostaje co najmniej
// dwóch tragarzy). Dzięki temu pula tragarzy nie zabiera ludzi potrzebnych na budowach i w warsztatach.
int World::takeSettlerForJob(int faction, const Vec3& near) {
    const int idle = findIdleSettler(faction, near);
    if (idle >= 0) return idle;
    int carriers = 0, best = -1;
    float bestD = 1e9f;
    for (size_t i = 0; i < units.size(); ++i) {
        const Unit& u = units[i];
        if (!u.alive || u.faction != faction || !isCarrierState(u.state)) continue;
        ++carriers;
        if (u.state != UnitState::CarrierWait) continue;
        const float d = distanceXZ(u.pos, near);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    if (carriers <= 2 || best < 0) return -1;
    becomeIdleSettler(units[best]);
    return best;
}

// Ratunek gospodarki po stracie tragarzy: gdy wszyscy żywi osadnicy są zajęci, a warsztaty mają pełne flagi
// (nie ma komu odebrać towarów), jeden taki pracownik wraca do puli tragarzy. Bez tego po wybiciu tragarzy
// produkcja stoi, dopóki gracz nie zburzy budynku, żeby zwolnić ludzi. Nadmiar tragarzy wróci do warsztatów
// sam, gdy tylko transport odblokuje flagi (manageCarriers zwalnia wolnych ponad cel).
void World::recoverCarrierShortage(int faction) {
    int carriers = 0;
    for (const auto& u : units) {
        if (u.alive && u.faction == faction && isCarrierState(u.state)) ++carriers;
    }
    if (carriers >= carrierTargetOf(faction)) return;

    const int castle = factions[faction].castle;
    if (castle < 0 || !buildings[castle].alive) return;
    // Wolny osadnik wystarczy - zwykły nabór zajmie się nim bez ruszania warsztatów.
    if (findIdleSettler(faction, buildings[castle].door()) >= 0) return;

    // Bierzemy pracownika warsztatu, którego flaga jest pełna (i tak nie może już produkować).
    int best = -1;
    float bestScore = 1e9f;
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (!b.alive || b.faction != faction || !b.constructed || !b.outputBlocked || b.flag < 0) continue;
        if (!buildingDef(b.type).needsWorker || b.worker < 0 || !units[b.worker].alive) continue;
        // Zwolnij pracownika tylko wtedy, gdy flaga jest NAPRAWDĘ pełna i to brak tragarzy ją blokuje.
        // Sam znacznik outputBlocked bywa nieaktualny (np. flagę opróżniono) - wtedy odebranie pracownika
        // blokowałoby warsztat na zawsze (pracownik wracałby na chwilę i znowu był zabierany).
        if (flagBlockReason(b.flag) != FlagBlock::Carriers) continue;
        const float score = distanceXZ(b.pos, buildings[castle].pos);
        if (score < bestScore) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    if (best < 0) return;

    Unit& worker = units[buildings[best].worker];
    becomeIdleSettler(worker);
    transport_.manageCarriers(faction, carriers + 1);
}

// Gdy nie ma nikogo wolnego, naprawę może przejąć pracownik warsztatu z pełną flagą (i tak nie produkuje).
int World::takeWorkerFromBlockedWorkshop(int faction, const Vec3& near) {
    int best = -1;
    float bestD = 1e9f;
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (!b.alive || b.faction != faction || !b.constructed || !buildingDef(b.type).needsWorker) continue;
        if (!b.outputBlocked || b.worker < 0 || !units[b.worker].alive) continue;
        if (b.flag < 0 || !flags[b.flag].alive) continue;
        if (flagBlockReason(b.flag) != FlagBlock::Carriers) continue;   // flaga naprawdę pełna z braku tragarzy
        const float d = distanceXZ(b.pos, near);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    if (best < 0) return -1;
    const int worker = buildings[best].worker;
    becomeIdleSettler(units[worker]);
    return worker;
}

// Przydział prac dla wolnych osadników, w kolejności ważności:
//  1. pierwsi dwaj tragarze (bez nich nic nie dotrze do magazynu ani na budowę),
//  2. place budowy, na które dowieziono już materiały (do 2 budowniczych),
//  3. warsztaty bez pracownika,
//  4. pozostali tragarze (do liczby ustawionej w oknie gospodarki),
//  5. naprawy budynków, przy których od 8 s nie ma walki.
// Przed wysłaniem sprawdzamy, czy do budynku w ogóle da się dojść.
void World::dispatchJobs(int faction) {
    transport_.manageCarriers(faction, 2);
    recoverCarrierShortage(faction);
    for (size_t bi = 0; bi < buildings.size(); ++bi) {
        Building& b = buildings[bi];
        if (!b.alive || b.faction != faction) continue;
        if (b.sleeping) continue;   // uśpiony: bez budowniczych, pracowników i napraw
        const BuildingDef& def = buildingDef(b.type);
        if (b.unreachable && gameTime - b.unreachableTime < 30.0f) continue;   // ponowna próba co 30 s
        if (!b.constructed) {
            // Budowniczowie idą dopiero, gdy tragarze dowiozą część materiałów. Dojście sprawdzamy od razu
            // (od bramy zamku) - na plac bez dojścia materiały i tak nigdy nie dotrą.
            if (def.cost.total() > 0 && b.delivered.total() <= 0) {
                const int castle = factions[faction].castle;
                if (castle >= 0 && buildings[castle].alive && !b.unreachable && !buildingReachableFrom(b, buildings[castle].door())) {
                    markUnreachable(static_cast<int>(bi));
                }
                continue;
            }
            int builders = 0;
            for (const auto& u : units) {
                if (u.alive && u.building == static_cast<int>(bi) &&
                    (u.state == UnitState::GoBuild || u.state == UnitState::Building)) ++builders;
            }
            if (builders < 2) {
                const int s = takeSettlerForJob(faction, b.pos);
                if (s >= 0 && !buildingReachableFrom(b, units[s].pos)) {
                    markUnreachable(static_cast<int>(bi));
                } else if (s >= 0) {
                    Unit& u = units[s];
                    u.state = UnitState::GoBuild;
                    u.building = static_cast<int>(bi);
                    u.path.clear();
                }
            }
        } else if (def.needsWorker && (b.worker < 0 || !units[b.worker].alive)) {
            const int s = takeSettlerForJob(faction, b.pos);
            if (s >= 0 && !buildingReachableFrom(b, units[s].pos)) {
                markUnreachable(static_cast<int>(bi));
            } else if (s >= 0) {
                Unit& u = units[s];
                u.state = UnitState::GoToWork;
                u.building = static_cast<int>(bi);
                u.path.clear();
                b.worker = s;
            }
        }
    }

    transport_.manageCarriers(faction, 1000);

    // Naprawy: uszkodzone budynki, przy których od 8 s nie ma walki (budowa i pracownicy mają pierwszeństwo)
    for (size_t bi = 0; bi < buildings.size(); ++bi) {
        Building& b = buildings[bi];
        if (b.faction != faction || b.sleeping || !needsRepair(b) || gameTime - b.lastDamagedTime < kRecoveryDelay) continue;
        if (b.repairBlocked) {
            if (b.repairCredit <= 0.0f && !hasPlanksForRepair(faction)) continue;
            b.repairBlocked = false;
        }
        const int limit = b.type == BuildingType::Castle ? 3 : 2;
        if (repairersOf(static_cast<int>(bi)) >= limit) continue;
        int s = takeSettlerForJob(faction, b.pos);
        if (s < 0) s = takeWorkerFromBlockedWorkshop(faction, b.pos);
        if (s < 0) continue;
        Unit& u = units[s];
        u.state = UnitState::GoBuild;
        u.building = static_cast<int>(bi);
        u.path.clear();
    }
}

} // namespace settlers
