// Decyzje gospodarcze AI: priorytety potrzeb, rezerwy i dobór produkcji.
#include "ai/ai_planner.h"
#include "world/world_internal.h"
#include "rules/ai_economy_rules.h"
#include "rules/production_planner.h"

namespace settlers {

// Adapter mapy do czystych reguł produkcji. Tylko kamień wymaga oceny odkrytych skał.
BuildingType AiPlanner::planFor(int faction, const Economy& economy, CarryType good) {
    Vec3 center;
    const bool rocks = good == CarryType::Stone &&
                       resourceCluster(faction, NodeKind::Rock, BuildingType::Quarry, center) >= kAiMinRockCluster;
    return ProductionPlanner(economy, rocks).plan(good);
}

// Planista budowy. Najwyżej 2 budowy naraz, jeden nowy budynek na krok.
// Reguły nie wygrywają już "pierwszeństwem w kodzie": każda zgłasza kandydata z utility score,
// a wybierana jest najwyższa użyteczność (krytyczny brak desek może przebić wojsko itd.).
void AiPlanner::buildNext(int faction) {
    FactionState& fs = w_.factions[faction];
    const Economy& economy = eco_[faction];   // policzone w update na początku kroku myślenia
    defenseTower_ = false;

    if (demolishUseless(faction, economy)) return;

    // Limit ludności: nowi osadnicy (budowniczowie, tragarze) pojawią się dopiero po Domu - Dom może więc powstać
    // ponad limit 2 budów, a innych placów nie zaczynamy (nie byłoby kim ich budować).
    const bool atPopCap = fs.population >= fs.popCap - 1 && fs.popCap < kMaxPopulation;   // przy maksimum domy nic nie dadzą
    const bool houseBuilding = economy.inProgress[static_cast<size_t>(BuildingType::House)] > 0;
    if (economy.underConstruction >= kAiMaxConcurrentBuilds && !(atPopCap && !houseBuilding)) return;
    if (atPopCap && houseBuilding) return;

    Choice choice;
    chooseUrgent(faction, economy, choice);         // 2. domy, wieże, magazyny
    chooseCoreEconomy(faction, economy, choice);    // 2b. najpierw drwal, tartak, kamieniarz
    chooseByRatios(economy, choice);                // 3. proporcje warsztatów
    chooseMilitary(economy, choice);                // 3b. łańcuch broni i koszary
    chooseByShortages(faction, economy, choice);    // 4. braki towarów
    chooseBaseAndGrowth(faction, economy, choice);  // 5. minimum gospodarki, wzrost
    if (!choice.chosen()) return;
    defenseTower_ = choice.next == BuildingType::Tower && choice.defenseTower;
    if (atPopCap && choice.next != BuildingType::House && economy.underConstruction >= kAiMaxConcurrentBuilds) return;

    applyMaterialReserve(faction, economy, choice);
    if (!redirectToMaterialProducer(faction, economy, choice)) return;   // czekamy na materiał
    if (choice.next != BuildingType::Tower) defenseTower_ = false;
    placeChosen(faction, choice);
}

// 1. Sprzątanie: wyczerpany kamieniarz / drwal bez drzew i sadzonek oraz plac budowy, który od 90 s nie ma drogi
//    do magazynu (materiały nigdy nie dotrą, a blokuje limit 2 budów) - burzymy. Zwraca true, gdy coś zburzyło.
bool AiPlanner::demolishUseless(int faction, const Economy& economy) {
    for (BuildingType gatherer : {BuildingType::Quarry, BuildingType::Woodcutter}) {
        for (int i : economy.own[static_cast<size_t>(gatherer)]) {
            const Building& b = w_.buildings[i];
            if (!b.constructed || b.resourcesInRange != 0) continue;
            const bool exhausted = b.type == BuildingType::Quarry ||
                                   w_.saplingsNear(b.pos, buildingDef(b.type).workRadius) == 0;
            if (!exhausted) continue;
            logDecision(faction, std::string("burzy ") + buildingDef(b.type).name + " - nie ma już czego wydobywać");
            w_.demolish(i);
            return true;
        }
    }
    for (const auto& list : economy.own) {
        for (int i : list) {
            const Building& b = w_.buildings[i];
            if (b.constructed || b.type == BuildingType::Castle) continue;
            if (w_.flagConnected(b.flag) || w_.gameTime - b.placedTime < kAiStaleSiteSeconds) continue;
            logDecision(faction, std::string("burzy plac ") + buildingDef(b.type).name + " - od " +
                                     std::to_string(static_cast<int>(kAiStaleSiteSeconds)) + " s bez drogi");
            w_.demolish(i);
            return true;
        }
    }
    return false;
}

// 2. Pilne: mieszkańcy, wieża poszerzająca teren, gdy nie było gdzie postawić budynku, wieże obronne, magazyny.
void AiPlanner::chooseUrgent(int faction, const Economy& economy, Choice& choice) {
    FactionState& fs = w_.factions[faction];
    const bool towerInProgress = economy.inProgress[static_cast<size_t>(BuildingType::Tower)] > 0;

    if (fs.popCap - fs.population <= kAiHouseEmergencySlots && fs.popCap < kMaxPopulation &&
        economy.inProgress[static_cast<size_t>(BuildingType::House)] == 0) {
        choice.consider(BuildingType::House, kAiScoreCriticalHouse,
                        "limit ludności " + std::to_string(fs.population) + "/" + std::to_string(fs.popCap));
    }

    // Brak miejsca / surowców na terytorium (nie udało się postawić potrzebnego budynku) - wieża w tamtą stronę.
    // Mgła wojny AI: gdy AI nie zna żadnego miejsca z tym, czego szuka, stawia najwyżej kilka wież "na ślepo"
    // (odsłaniają teren), a dalej czeka na zwiad - inaczej wieże ciągnęłyby się w nieznane bez końca.
    if (fs.aiPlacementFailures >= kAiPlacementFailuresForTower) {
        Vec3 target;
        bool blind = false;
        const BuildingType wanted = fs.aiExpandFor >= 0 ? static_cast<BuildingType>(fs.aiExpandFor) : BuildingType::Count;
        expansionTarget(faction, wanted, target, &blind);
        if (blind && economy.count(BuildingType::Tower) >=
                        kAiBlindTowerBase + economy.buildingCount / kAiBlindTowerPerBuildings) {
            logDecision(faction, std::string("nie zna miejsca dla: ") + (wanted != BuildingType::Count ? buildingDef(wanted).name : "budynku") +
                                 " - czeka na zwiad zamiast kolejnej wieży w nieznane");
            fs.aiPlacementFailures = 0;
        }
    }
    const bool expansionTowerAllowed = w_.gameTime >= fs.aiNoTowerUntil;   // niedawno nie było gdzie - nie próbujemy w kółko
    // Wieża kosztuje 40 kamienia - bez własnego źródła kamienia zabierała startowe zasoby i AI nie mogło
    // już postawić kamieniarza ani tartaku. Najpierw rdzeń gospodarki (drwal/tartak/kamieniarz), potem ekspansja.
    const bool hasStoneSource = economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine) > 0;
    if (fs.aiPlacementFailures >= kAiPlacementFailuresForTower && expansionTowerAllowed && !towerInProgress && hasStoneSource) {
        const float score = kAiScoreExpansionTower + std::min(10.0f, static_cast<float>(fs.aiPlacementFailures) * 2.0f);
        choice.consider(BuildingType::Tower, score,
                        std::string("brak miejsca na terytorium dla: ") +
                            (fs.aiExpandFor >= 0 ? buildingDef(static_cast<BuildingType>(fs.aiExpandFor)).name : "budynku") +
                            " - wieża poszerzy teren w tę stronę");
    }

    if (!towerInProgress) chooseDefenseTower(faction, economy, choice);

    // Forester Synergy: brak miejsca na drwala nie musi od razu oznaczać wieży ekspansyjnej.
    // Leśniczy posadzi drzewa w wolnym terenie, a po ich wyrośnięciu drwal będzie miał gdzie pracować.
    if (fs.aiExpandFor == static_cast<int>(BuildingType::Woodcutter) &&
        fs.aiPlacementFailures >= kAiForesterSynergyFailures &&
        economy.count(BuildingType::Forester) <
            std::max(1, economy.count(BuildingType::Woodcutter) / kAiForesterPerWoodcutters)) {
        Vec3 spot;
        if (findSpot(faction, BuildingType::Forester, spot)) {
            const float score = kAiScoreForesterSynergy + std::min(4.0f, static_cast<float>(fs.aiPlacementFailures) * 2.0f);
            choice.consider(BuildingType::Forester, score,
                            "brak miejsca na drwala - Leśniczy posadzi drzewa w wolnym terenie");
        }
    }

    if (needsWarehouse(faction, economy)) {
        const bool full = static_cast<float>(w_.storageUsedOf(faction)) >=
                          static_cast<float>(w_.storageCapacityOf(faction)) * kAiStorageFullRatio;
        choice.consider(BuildingType::Warehouse, kAiScoreWarehouse + (full ? kAiScoreWarehouseFull : 0.0f),
                        "magazyny " + std::to_string(w_.storageUsedOf(faction)) + "/" +
                            std::to_string(w_.storageCapacityOf(faction)) + ", na flagach " + std::to_string(economy.onFlags));
    }
}

// 2b. Rdzeń gospodarki: drwal -> tartak -> kamieniarz (albo kopalnia). Budynek, na który nie ma
//     miejsca, nie blokuje kolejnych - AI próbuje następnego z listy zamiast od razu stawiać wieżę.
void AiPlanner::chooseCoreEconomy(int faction, const Economy& economy, Choice& choice) {
    const FactionState& fs = w_.factions[faction];
    struct CoreNeed {
        BuildingType type;
        int count;
    };
    static constexpr CoreNeed kCore[] = {
        {BuildingType::Woodcutter, 1}, {BuildingType::Sawmill, 1}, {BuildingType::Quarry, 1},
    };
    for (const CoreNeed& need : kCore) {
        int have = economy.count(need.type);
        if (need.type == BuildingType::Quarry) have += economy.count(BuildingType::Mine);
        if (have >= need.count) continue;

        BuildingType t = need.type == BuildingType::Quarry ? planFor(faction, economy, CarryType::Stone) : need.type;
        if (t == BuildingType::Count) continue;
        if (static_cast<int>(t) == fs.aiExpandFor && fs.aiPlacementFailures > 0) continue;   // niedawno nie było miejsca

        Vec3 spot;
        if (!findSpot(faction, t, spot)) {
            if (t == BuildingType::Quarry && findSpot(faction, BuildingType::Mine, spot)) {
                t = BuildingType::Mine;
            } else {
                continue;
            }
        }
        // Krytyczne braki materiału podnoszą rdzeń gospodarki ponad inne reguły.
        float score = kAiScoreCore;
        if (t == BuildingType::Woodcutter) {
            if (economy.have[CarryType::Wood] < kAiCriticalGoods) score += kAiScoreCoreLow;
        } else if (t == BuildingType::Sawmill) {
            // Tartak bez drwala nie ma czym pracować - najpierw drwal, dopiero potem przetwórca.
            if (economy.count(BuildingType::Woodcutter) == 0) score -= kAiScoreCoreCritical;
            if (economy.have[CarryType::Planks] < kAiCriticalPlanks) score += kAiScoreCoreCritical;
            else if (economy.have[CarryType::Planks] < kAiStockPlanks) score += kAiScoreCoreLow;
        } else if (t == BuildingType::Quarry || t == BuildingType::Mine) {
            if (economy.have[CarryType::Stone] < kAiCriticalStone) score += kAiScoreCoreCritical;
            else if (economy.have[CarryType::Stone] < kAiStockStone) score += kAiScoreCoreLow;
        }
        choice.consider(t, score, std::string("rdzeń gospodarki: ") + buildingDef(t).name + " " + std::to_string(have) + "/" +
                                       std::to_string(need.count));
    }
}

// 3. Proporcje warsztatów: dostawcy bez przetwórcy (np. 5 drwali i 1 tartak) - kAiRatios.
void AiPlanner::chooseByRatios(const Economy& economy, Choice& choice) const {
    for (const ProductionRatio& r : kAiRatios) {
        const int suppliers = economy.count(r.supplier) - economy.inProgress[static_cast<size_t>(r.supplier)];
        const int needed = (suppliers + r.perProcessor - 1) / r.perProcessor;
        if (suppliers > 0 && economy.count(r.processor) < needed && economy.inProgress[static_cast<size_t>(r.processor)] == 0) {
            float score = kAiScoreRatio;
            const CarryType out = productionDef(r.processor).output;
            if (out != CarryType::None && economy.have[out] < kAiCriticalGoods) score += kAiScoreCoreLow;
            choice.consider(r.processor, score,
                            std::string(buildingDef(r.processor).name) + " - 1 na " + std::to_string(r.perProcessor) + " (" +
                                buildingDef(r.supplier).name + ": " + std::to_string(suppliers) + ", " +
                                buildingDef(r.processor).name + ": " + std::to_string(economy.count(r.processor)) + ")");
        }
    }
}

// 3b. Wojsko: gdy podstawa gospodarki stoi, łańcuch broni i koszary mają pierwszeństwo przed bieżącymi brakami
//     desek/kamienia/jedzenia (tych brakuje prawie zawsze - wcześniej wojsko z listy minimum nie powstawało przez
//     pół godziny, a AI nie miało kim atakować).
void AiPlanner::chooseMilitary(const Economy& economy, Choice& choice) const {
    const bool baseReady = economy.count(BuildingType::Sawmill) > 0 && economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine) > 0 &&
                           economy.count(BuildingType::Fisher) + economy.count(BuildingType::Hunter) >= kAiMilitaryFoodSources &&
                           economy.buildingCount >= kAiMilitaryMinBuildings;
    // Brak ludzi zwykle wstrzymuje wojsko (najpierw jedzenie), ale po 15 min gry już nie - inaczej koszary nie powstają nigdy.
    if (!baseReady || (economy.peopleShort && w_.gameTime <= kAiMilitaryFoodGraceSeconds)) return;
    for (BuildingType t : {BuildingType::Barracks, BuildingType::CoalMine, BuildingType::OreMine, BuildingType::Smelter,
                           BuildingType::Smithy}) {
        if (economy.count(t) > 0) continue;
        choice.consider(t, kAiScoreMilitary, std::string("wojsko: ") + buildingDef(t).name + " (łańcuch broni dla koszar)");
        return;
    }
}

// 4. Braki towarów: czekające dostawy + zapas poniżej celu; utility rośnie z wielkością braku.
void AiPlanner::chooseByShortages(int faction, const Economy& economy, Choice& choice) {
    const FactionState& fs = w_.factions[faction];
    const bool military = economy.count(BuildingType::Barracks) > 0;
    // Kopalnie zjadają jedzenie - więcej kopalń, wyższy cel zapasu żywności.
    const int foodTarget = kAiStockFood + kAiMineFoodStockBonus *
                                                (economy.count(BuildingType::Mine) + economy.count(BuildingType::CoalMine) +
                                                 economy.count(BuildingType::OreMine));
    const int foodNeed = economy.waiting[CarryType::AnyFood] + economy.waiting.food() + std::max(0, foodTarget - economy.have.food());

    // Rybak bez wody albo myśliwy bez lasu (min. 5 drzew obok siebie) nic nie zbiorą - spróbuj drugiego źródła.
    auto placeableFood = [&](BuildingType planned) -> BuildingType {
        if (planned != BuildingType::Fisher && planned != BuildingType::Hunter) return planned;
        Vec3 spot;
        if (findSpot(faction, planned, spot)) return planned;
        const BuildingType alternative = planned == BuildingType::Fisher ? BuildingType::Hunter : BuildingType::Fisher;
        return findSpot(faction, alternative, spot) ? alternative : BuildingType::Count;
    };

    // Brak ludzi (tragarzy / jedzenia na osadników) - najpierw żywność, potem materiały.
    if (economy.peopleShort && foodNeed > 0) {
        const BuildingType foodSource = placeableFood(planFor(faction, economy, CarryType::AnyFood));
        if (foodSource != BuildingType::Count && !(static_cast<int>(foodSource) == fs.aiExpandFor && fs.aiPlacementFailures > 0)) {
            float score = kAiScoreShortage + std::min(30.0f, static_cast<float>(foodNeed) * 2.0f);
            if (economy.have.food() <= kAiCriticalFood) score += kAiScoreFoodShortage;
            score += kAiScoreFoodShortage;   // brak ludzi: żywność jest wyjątkowo pilna
            choice.consider(foodSource, score, "brak ludzi: żywność " + std::to_string(economy.have.food()) +
                                                   " - nowi osadnicy i tragarze kosztują jedzenie");
        }
    }
    struct Need {
        CarryType good;
        int amount;
    };
    const Need needs[] = {
        {CarryType::Planks, economy.waiting[CarryType::Planks] + std::max(0, kAiStockPlanks - economy.have[CarryType::Planks])},
        {CarryType::Stone, economy.waiting[CarryType::Stone] + std::max(0, kAiStockStone - economy.have[CarryType::Stone])},
        {CarryType::AnyFood, foodNeed},
        {CarryType::Wood, economy.waiting[CarryType::Wood]},
        {CarryType::Coal, economy.waiting[CarryType::Coal]},
        {CarryType::Ore, economy.waiting[CarryType::Ore]},
        {CarryType::Iron, economy.waiting[CarryType::Iron]},
        {CarryType::Grain, economy.waiting[CarryType::Grain]},
        {CarryType::Flour, economy.waiting[CarryType::Flour]},
        {CarryType::Weapons, military ? economy.waiting[CarryType::Weapons] + std::max(0, kAiStockWeapons - economy.have[CarryType::Weapons]) : 0},
    };
    for (const Need& need : needs) {
        if (need.amount <= 0) continue;
        const bool food = need.good == CarryType::AnyFood;
        const BuildingType planned = placeableFood(planFor(faction, economy, need.good));
        if (planned == BuildingType::Count) continue;
        if (static_cast<int>(planned) == fs.aiExpandFor && fs.aiPlacementFailures > 0) continue;
        if (planned == BuildingType::Woodcutter) {
            Vec3 spot;
            if (!findSpot(faction, planned, spot)) {
                // Brak miejsca na drwala: zamiast pętli niepowodzeń postaw leśniczego, który posadzi las.
                if (economy.count(BuildingType::Forester) <
                    std::max(1, economy.count(BuildingType::Woodcutter) / kAiForesterPerWoodcutters)) {
                    Vec3 foresterSpot;
                    if (findSpot(faction, BuildingType::Forester, foresterSpot)) {
                        choice.consider(BuildingType::Forester, kAiScoreForesterSynergy,
                                        "brak miejsca na drwala - Leśniczy posadzi drzewa w wolnym terenie");
                    }
                }
                continue;
            }
        }
        float score = kAiScoreShortage + std::min(30.0f, static_cast<float>(need.amount) * 2.0f);
        if (need.good == CarryType::Planks && economy.have[CarryType::Planks] < kAiCriticalPlanks) score += kAiScoreCriticalShortage;
        if (need.good == CarryType::Stone && economy.have[CarryType::Stone] < kAiCriticalStone) score += kAiScoreCoreCritical;
        if (economy.waiting[need.good] > 0) score += kAiScoreWaiting;
        if (food && economy.peopleShort) score += kAiScoreFoodShortage;
        choice.consider(planned, score, std::string("brak: ") + goodName(food ? CarryType::Bread : need.good) + " " +
                                         std::to_string(need.amount) + " (w zapasie " +
                                         std::to_string(food ? economy.have.food() : economy.have[need.good]) + ")");
    }
}

// 5. Minimalna gospodarka (kAiMinimum), wzrost (domy, gdy materiałów dość) i wieże rozwoju terytorium.
void AiPlanner::chooseBaseAndGrowth(int faction, const Economy& economy, Choice& choice) {
    const FactionState& fs = w_.factions[faction];
    // Kamieniarz liczy się razem z kopalnią kamienia, rybak z myśliwym (bez wody rybaka nie da się postawić).
    for (const MinimumBuildingCount& m : kAiMinimum) {
        int have = economy.count(m.type);
        if (m.type == BuildingType::Quarry) have += economy.count(BuildingType::Mine);
        if (m.type == BuildingType::Fisher && economy.count(BuildingType::Hunter) > 1) have += 1;
        if (have >= m.count) continue;
        BuildingType t = m.type == BuildingType::Quarry ? planFor(faction, economy, CarryType::Stone)   // kamieniarz albo kopalnia
                                                        : m.type;
        if (t == BuildingType::Count) continue;
        if (static_cast<int>(t) == fs.aiExpandFor && fs.aiPlacementFailures > 0) continue;
        float score = kAiScoreBase + std::min(20.0f, static_cast<float>(m.count - have) * 5.0f);
        if (m.type == BuildingType::House) score += 10.0f;
        else if (m.type == BuildingType::Fisher || m.type == BuildingType::Hunter) score += 5.0f;
        if (score <= choice.score) continue;   // bez szukania miejsca, i tak nie przebije obecnego kandydata
        // Nie blokuj całej listy na jednym nieosiągalnym budynku: gdy nie ma miejsca na drwala/tartak,
        // spróbuj kamieniarza (albo kopalni), a nie od razu wieży.
        if (t == BuildingType::Woodcutter || t == BuildingType::Sawmill || t == BuildingType::Quarry ||
            t == BuildingType::Mine || t == BuildingType::Fisher || t == BuildingType::Hunter) {
            Vec3 spot;
            if (!findSpot(faction, t, spot)) {
                if (t == BuildingType::Quarry && findSpot(faction, BuildingType::Mine, spot)) {
                    t = BuildingType::Mine;
                } else {
                    continue;
                }
            }
        }
        choice.consider(t, score, std::string("podstawa gospodarki: ") + buildingDef(t).name + " " + std::to_string(have) + "/" +
                                       std::to_string(m.count));
    }
    // Wzrost: materiałów dość, a ludzi zaraz zabraknie - więcej domów = więcej pracowników i tragarzy.
    if (economy.have[CarryType::Planks] >= kAiGrowthMinPlanks && economy.have[CarryType::Stone] >= kAiGrowthMinStone &&
        static_cast<float>(fs.population) >= static_cast<float>(fs.popCap) * kAiGrowthPopRatio &&
        fs.popCap < kMaxPopulation && economy.inProgress[static_cast<size_t>(BuildingType::House)] == 0) {
        choice.consider(BuildingType::House, kAiScoreGrowthHouse,
                        "wzrost: materiały są, ludność " + std::to_string(fs.population) + "/" + std::to_string(fs.popCap));
    }
    int buildingsTotal = 0;
    for (int count : economy.total) buildingsTotal += count;
    const bool hasStoneSource = economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine) > 0;
    if (hasStoneSource && economy.inProgress[static_cast<size_t>(BuildingType::Tower)] == 0 && w_.gameTime >= fs.aiNoTowerUntil &&
        economy.count(BuildingType::Tower) < buildingsTotal / kAiTowerPerBuildings) {
        choice.consider(BuildingType::Tower, kAiScoreDevelopmentTower,
                        "rozwój terytorium (1 wieża na " + std::to_string(kAiTowerPerBuildings) + " budynków)");
    }
}

// Rezerwa: bez tartaku i źródła kamienia nie da się nic odbudować - dopóki ich nie ma, materiały na nie są
// nietykalne (inaczej AI wydawało startowe deski na domy i zostawało bez desek na tartak).
void AiPlanner::applyMaterialReserve(int faction, const Economy& economy, Choice& choice) {
    const BuildingType next = choice.next;
    const bool stoneMaker = next == BuildingType::Quarry || next == BuildingType::Mine;
    const bool plankMaker = next == BuildingType::Sawmill || next == BuildingType::Woodcutter;
    // Kolejno: tartak, źródło kamienia, magazyn - pierwszy brakujący, na który odkładamy materiały.
    BuildingType reserved = BuildingType::Count;
    if (economy.count(BuildingType::Sawmill) == 0 && !plankMaker) {
        reserved = BuildingType::Sawmill;
    } else if (economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine) == 0 && !stoneMaker) {
        reserved = planFor(faction, economy, CarryType::Stone);
    } else if (needsWarehouse(faction, economy) && next != BuildingType::Warehouse) {
        // Magazyny pełne: bez nowego magazynu warsztaty staną (deski nie będą miały gdzie trafić).
        reserved = BuildingType::Warehouse;
    }
    if (reserved == BuildingType::Count || reserved == next) return;

    // Rezerwa działa tylko, gdy wybrany budynek dałoby się opłacić, ale zjadłby materiał odłożony na "reserved".
    const Resources& cost = buildingDef(next).cost;
    const Resources& keep = buildingDef(reserved).cost;
    if (economy.have.canAfford(cost) && (economy.have[CarryType::Planks] - cost[CarryType::Planks] < keep[CarryType::Planks] ||
                                   economy.have[CarryType::Stone] - cost[CarryType::Stone] < keep[CarryType::Stone])) {
        choice.why = std::string("najpierw ") + buildingDef(reserved).name + " (rezerwa materiałów; odłożone: " + buildingDef(next).name + ")";
        choice.next = reserved;
    }
}

// Brakuje materiału na wybrany budynek - zamiast czekać, produkujemy go (deski / kamień).
// Zwraca false, gdy lepiej poczekać (nic nie budujemy w tym kroku).
bool AiPlanner::redirectToMaterialProducer(int faction, const Economy& economy, Choice& choice) {
    const Resources& cost = buildingDef(choice.next).cost;
    if (economy.have.canAfford(cost)) return true;
    // Wieża poczeka na deski/kamień z istniejącej produkcji. Wcześniej AI zamieniało ją na drwala,
    // którego nie dało się postawić (brak drzew na terytorium), i wpadało w pętlę "nie ma gdzie".
    if (choice.next == BuildingType::Tower) return false;
    const CarryType lack = economy.have[CarryType::Planks] < cost[CarryType::Planks] ? CarryType::Planks : CarryType::Stone;
    const BuildingType producer = planFor(faction, economy, lack);
    if (producer == BuildingType::Count || producer == choice.next || !economy.have.canAfford(buildingDef(producer).cost)) return false;
    // Producentów tego materiału jest już co najmniej dwóch - brak to kwestia czasu/transportu, nie liczby
    // producentów. Bez tego AI stawiało kopalnię za kopalnią "na wieżę brakuje kamienia" (6 kopalń zjadało
    // jedzenie i deski, osada stawała).
    const int producers = lack == CarryType::Stone ? economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine)
                                                   : economy.count(BuildingType::Sawmill) + economy.count(BuildingType::Woodcutter) / 2;
    if (producers >= kAiProducersBeforeWait) return false;
    // Nie zamieniaj wyboru na producenta, którego i tak nie ma gdzie postawić - lepiej poczekać na towar.
    Vec3 producerSpot;
    if (!findSpot(faction, producer, producerSpot)) return false;
    choice.why = std::string("na ") + buildingDef(choice.next).name + " brakuje: " + goodName(lack);
    choice.next = producer;
    return true;
}

// Nowy Magazyn: tylko gdy warsztaty stoją, bo magazyny są pełne (albo zakorkowane flagi przy małej liczbie magazynów),
// i najwyżej 1 magazyn na 8 budynków - inaczej deski bez limitu zapełniałyby kolejne magazyny w nieskończoność.
bool AiPlanner::needsWarehouse(int faction, const Economy& economy) const {
    if (economy.inProgress[static_cast<size_t>(BuildingType::Warehouse)] > 0) return false;
    const int total = economy.buildingCount, storeFull = economy.storageBlocked;
    const int stores = economy.total[static_cast<size_t>(BuildingType::Warehouse)];
    if (stores >= kAiWarehouseBase + total / kAiWarehousePerBuildings) return false;
    const bool full = static_cast<float>(w_.storageUsedOf(faction)) >=
                      static_cast<float>(w_.storageCapacityOf(faction)) * kAiStorageFullRatio;
    return storeFull > 0 || full || (economy.onFlags > kAiWarehouseFlagCrowd && stores < 2);
}

} // namespace settlers
