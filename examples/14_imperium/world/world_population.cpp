// Mieszkańcy: domy, targi, potrzeby towarowe i usługi, wzrost i spadek ludności, awans Chata -> Kamienica.
#include <algorithm>
#include <cmath>

#include "world/imp_world.h"

namespace imperium {

namespace {
constexpr float kGrowSeconds = 24.0f;     // nowy mieszkaniec przy pełnym zadowoleniu (wolniej przy mniejszym)
constexpr float kDeclineSeconds = 90.0f;  // odejście mieszkańca przy braku podstawowej potrzeby
constexpr float kGrowthGap = 6.0f;        // najkrótszy odstęp między nowymi mieszkańcami frakcji (s)
constexpr float kNeedOk = 0.4f;           // zaspokojenie, od którego potrzeba podstawowa "jest"
} // namespace

// Mieszkańcy danej klasy: domy tej klasy + (klasa 1) ludzie bez domu w Ratuszu.
int World::populationOfClass(int faction, int cls) const {
    int n = cls == 1 ? factions[faction].shelter : 0;
    for (const Building& b : buildings) {
        if (b.alive && b.faction == faction && b.constructed && buildingDef(b.type).kind == BuildingKind::House && b.cls == cls) n += b.residents;
    }
    return n;
}

// Wszyscy mieszkańcy frakcji.
int World::population(int faction) const {
    return populationOfClass(faction, 1) + populationOfClass(faction, 2);
}

// Miejsca w domach + Ratusz (do HUD).
int World::housing(int faction) const {
    int n = factions[faction].shelter;
    for (const Building& b : buildings) {
        if (b.alive && b.faction == faction && b.constructed && buildingDef(b.type).kind == BuildingKind::House) {
            n += buildingDef(b.type).capacity;
        }
    }
    return n;
}

// Zatrudnieni danej klasy (tragarze, pracownicy, budowniczy - wszyscy żywi ludzie na mapie).
int World::employed(int faction, int cls) const {
    int n = 0;
    for (const Person& p : people) n += p.alive && p.faction == faction && p.cls == cls ? 1 : 0;
    return n;
}

// Dom traci mieszkańca; gdy zatrudnionych tej klasy jest więcej niż mieszkańców - ktoś rzuca pracę
// (najpierw czekający tragarz, potem pracownik).
void World::loseResident(Building& b) {
    if (b.residents <= 0) return;
    --b.residents;
    const int cls = b.cls;
    if (employed(b.faction, cls) <= populationOfClass(b.faction, cls)) return;
    // Kto rzuca pracę: najpierw czekający tragarz, potem pracownik najmniej ważnego budynku. Targ i żywność
    // na końcu - ich zwolnienie pogłębiłoby głód (spirala wyludniania).
    // Tragarzy poniżej minimum nie zwalniamy - bez transportu osada nie wyjdzie z głodu.
    const bool carriersScarce = carrierCount(b.faction) <= std::max(3, population(b.faction) / 5);
    auto importance = [&](const Person& p) {
        if (p.role == Role::Carrier) return carriersScarce ? 7 : (p.state == PersonState::CarrierWait ? 0 : 3);
        if (p.building < 0) return 0;
        const Building& wb = buildings[p.building];
        if (buildingDef(wb.type).kind == BuildingKind::Market) return 6;
        if (wb.type == BuildingType::Fisher || wb.type == BuildingType::Hunter || wb.type == BuildingType::Bakery ||
            wb.type == BuildingType::Mill || buildingDef(wb.type).kind == BuildingKind::Farm) return 5;
        if (p.role == Role::Builder) return 2;
        return 1;
    };
    for (int level = 0; level <= 7; ++level) {
        for (size_t i = 0; i < people.size(); ++i) {
            Person& p = people[i];
            if (!p.alive || p.faction != b.faction || p.cls != cls) continue;
            if (importance(p) != level) continue;
            if (p.role == Role::Carrier) {
                releaseCarrier(p);
                p.alive = false;
            } else if (p.building >= 0) {
                auto& list = buildings[p.building].workers;
                list.erase(std::remove(list.begin(), list.end(), static_cast<int>(i)), list.end());
                if (p.target >= 0 && buildingDef(buildings[p.building].type).kind != BuildingKind::Farm && nodes[p.target].reserved == static_cast<int>(i)) {
                    nodes[p.target].reserved = -1;
                }
                if (p.target >= 0 && buildingDef(buildings[p.building].type).kind == BuildingKind::Farm && plots[p.target].reserved == static_cast<int>(i)) {
                    plots[p.target].reserved = -1;
                }
                p.alive = false;
            } else {
                p.alive = false;
            }
            return;
        }
    }
}

// Dom (co sekundę): usługi w zasięgu, zużycie towarów z targów, zaspokojenie, wzrost/spadek, ulepszenie.
void World::updateHouse(Building& b, int id) {
    (void)id;
    const ClassDef& cd = classDef(b.cls);
    const BuildingDef& d = buildingDef(b.type);
    if (b.needSat.size() != cd.goods.size()) b.needSat.assign(cd.goods.size(), 0.5f);
    if (b.needAcc.size() != cd.goods.size()) b.needAcc.assign(cd.goods.size(), 0.0f);
    // Usługi: budynek usługi gotowy, obsadzony i (tawerna) zaopatrzony, dom w jego zasięgu.
    b.services.fill(false);
    for (const Building& s : buildings) {
        if (!s.alive || !s.constructed || s.faction != b.faction || !s.enabled) continue;
        const BuildingDef& sd = buildingDef(s.type);
        if (sd.kind != BuildingKind::Service || sd.service == Service::None) continue;
        if (sd.workers > 0 && static_cast<int>(s.workers.size()) < sd.workers) continue;
        if (!sd.recipe.inputs.empty() && s.stall != StallReason::None) continue;
        if (engine3d::distanceXZ(s.pos, b.pos) <= sd.range) b.services[static_cast<int>(sd.service)] = true;
    }
    // Targi w zasięgu domu.
    std::vector<int> markets;
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& m = buildings[i];
        if (!m.alive || !m.constructed || m.faction != b.faction || buildingDef(m.type).kind != BuildingKind::Market) continue;
        if (m.workers.empty()) continue;
        if (engine3d::distanceXZ(m.pos, b.pos) <= buildingDef(m.type).range) markets.push_back(static_cast<int>(i));
    }
    const bool winter = winterFreeze && season() == Season::Winter;
    bool basicOk = b.services[static_cast<int>(Service::Water)];
    bool basicFail = false;
    float devScore = 0.0f;
    int devCount = 0;
    int foodBuffer = 0;   // zapas jedzenia na targach w zasięgu (wzrost tylko przy zapasie)
    for (size_t k = 0; k < cd.goods.size(); ++k) {
        const GoodNeed& n = cd.goods[k];
        if (n.winterOnly && !winter) {
            b.needSat[k] = 1.0f;
            b.needAcc[k] = 0.0f;
            continue;
        }
        // Czy któryś targ ma któryś z towarów potrzeby.
        int bestMarket = -1;
        Good bestGood = Good::None;
        int bestStock = 0;
        for (int m : markets) {
            for (Good g : n.goods) {
                if (buildings[m].input[g] > bestStock) {
                    bestStock = buildings[m].input[g];
                    bestMarket = m;
                    bestGood = g;
                }
            }
        }
        const float avail = bestMarket >= 0 ? 1.0f : 0.0f;
        if (k == 0) {
            for (int m : markets) {
                for (Good g : n.goods) foodBuffer += buildings[m].input[g];
            }
        }
        b.needSat[k] += (avail - b.needSat[k]) * 0.05f;
        b.needAcc[k] = std::min(2.0f, b.needAcc[k] + static_cast<float>(b.residents) * n.perResidentPerMinute / 60.0f);
        while (b.needAcc[k] >= 1.0f && bestMarket >= 0 && buildings[bestMarket].input[bestGood] > 0) {
            buildings[bestMarket].input[bestGood] -= 1;
            factions[b.faction].consumedTotal[gi(bestGood)] += 1;
            b.needAcc[k] -= 1.0f;
        }
        if (n.basic) {
            if (b.needSat[k] < kNeedOk) basicOk = false;
            // Brak opału zimą wstrzymuje wzrost, ale nie wyludnia (śmiertelny jest tylko brak jedzenia).
            if (b.needSat[k] < 0.15f && !n.winterOnly) basicFail = true;
        } else {
            devScore += b.needSat[k] > 0.5f ? 1.0f : 0.0f;
            ++devCount;
        }
    }
    for (Service s : cd.services) {
        devScore += b.services[static_cast<int>(s)] ? 1.0f : 0.0f;
        ++devCount;
    }
    const float happiness = devCount > 0 ? devScore / static_cast<float>(devCount) : 1.0f;
    FactionState& fs = factions[b.faction];
    const int capacity = d.capacity;
    if (basicOk && b.residents < capacity) {
        b.growTimer = std::min(kGrowSeconds, b.growTimer + 0.5f + happiness);
        // Przybysze po kolei (cała frakcja najwyżej jeden na kGrowthGap s): ludność nie skacze skokowo
        // szybciej, niż rośnie produkcja żywności.
        if (b.growTimer >= kGrowSeconds && fs.growthCooldown <= 0.0f && foodBuffer >= 4) {
            fs.growthCooldown = kGrowthGap;
            b.growTimer = 0.0f;
            // Najpierw wprowadzają się ludzie z Ratusza (klasa 1), potem nowi przybysze.
            if (b.cls == 1 && fs.shelter > 0) --fs.shelter;
            ++b.residents;
        }
    } else {
        b.growTimer = 0.0f;
    }
    if (basicFail && b.residents > 0) {
        b.declineTimer += 1.0f;
        if (b.declineTimer >= kDeclineSeconds) {
            b.declineTimer = 0.0f;
            loseResident(b);
            // Odchodzący wracają do Ratusza (bez domu), dopóki osada ma mniej niż startowa liczba ludzi -
            // zima nie może wyludnić osady do zera.
            if (b.cls == 1 && population(b.faction) < kStartSettlers) ++fs.shelter;
            if (b.faction == kPlayer) pushMessage(kPlayer, "Mieszkańcy odchodzą - brak jedzenia, wody albo opału", MsgKind::Danger);
        }
    } else {
        b.declineTimer = 0.0f;
    }
    // Awans Chata -> Kamienica (Ep. II): pełna chata, wszystkie potrzeby i usługi Osadników zaspokojone.
    if (b.type == BuildingType::Hut && fs.epoch >= 2 && fs.researched[ti(Tech::Brickmaking)]) {
        if (!b.upgrading && b.residents >= capacity && happiness >= 0.99f && basicOk) b.upgrading = true;
        if (b.upgrading) {
            const GoodCounts& up = buildingDef(BuildingType::Townhouse).cost;
            const GoodCounts& base = buildingDef(BuildingType::Hut).cost;
            bool done = true;
            for (int g = 1; g < kGoodCount; ++g) done &= b.delivered.v[g] >= std::max(0, up.v[g] - base.v[g]);
            if (done) {
                b.type = BuildingType::Townhouse;
                b.cls = 2;
                b.upgrading = false;
                for (int g = 1; g < kGoodCount; ++g) fs.consumedTotal[g] += b.delivered.v[g];
                b.delivered = GoodCounts{};
                b.needSat.assign(classDef(2).goods.size(), 0.5f);
                b.needAcc.assign(classDef(2).goods.size(), 0.0f);
                // Pracujący mieszkańcy tej chaty stają się Mieszczanami (nikt nie traci pracy przez awans).
                int convert = b.residents;
                for (Person& p : people) {
                    if (convert <= 0) break;
                    if (p.alive && p.faction == b.faction && p.cls == 1) {
                        p.cls = 2;
                        --convert;
                    }
                }
                ++mapVersion_;
                if (b.faction == kPlayer) pushMessage(kPlayer, "Chata awansowała w Kamienicę - Mieszczanie!", MsgKind::Good);
            }
        }
    }
}

// Mieszkańcy frakcji (co sekundę): wszystkie domy.
void World::updatePopulation(int faction) {
    factions[faction].growthCooldown = std::max(0.0f, factions[faction].growthCooldown - 1.0f);
    for (size_t i = 0; i < buildings.size(); ++i) {
        Building& b = buildings[i];
        if (b.alive && b.faction == faction && b.constructed && buildingDef(b.type).kind == BuildingKind::House) updateHouse(b, static_cast<int>(i));
    }
}

} // namespace imperium
