// Decyzje gospodarcze AI: priorytety potrzeb, rezerwy i dobór produkcji.
#include "ai_planner.h"
#include "world_internal.h"
#include "ai_economy_rules.h"
#include "production_planner.h"

namespace settlers {

// Adapter mapy do czystych reguł produkcji. Tylko kamień wymaga oceny odkrytych skał.
BuildingType AiPlanner::planFor(int faction, const Economy& economy, CarryType good) {
    Vec3 center;
    const bool rocks = good == CarryType::Stone && resourceCluster(faction, NodeKind::Rock, BuildingType::Quarry, center) >= 3;
    return ProductionPlanner(economy, rocks).plan(good);
}

// Planista budowy. Najwyżej 2 budowy naraz, jeden nowy budynek na krok.
// Reguły pytamy po kolei od najważniejszej; pierwsza, która coś wybierze, wygrywa (Choice::choose).
void AiPlanner::buildNext(int faction) {
    FactionState& fs = w_.factions[faction];
    const Economy& economy = eco_[faction];   // policzone w update na początku kroku myślenia
    defenseTower_ = false;

    if (demolishUseless(faction, economy)) return;

    // Limit ludności: nowi osadnicy (budowniczowie, tragarze) pojawią się dopiero po Domu - Dom może więc powstać
    // ponad limit 2 budów, a innych placów nie zaczynamy (nie byłoby kim ich budować).
    const bool atPopCap = fs.population >= fs.popCap - 1 && fs.popCap < kMaxPopulation;   // przy maksimum domy nic nie dadzą
    const bool houseBuilding = economy.inProgress[static_cast<size_t>(BuildingType::House)] > 0;
    if (economy.underConstruction >= 2 && !(atPopCap && !houseBuilding)) return;
    if (atPopCap && houseBuilding) return;

    Choice choice;
    chooseUrgent(faction, economy, choice);         // 2. domy, wieże, magazyny
    chooseByRatios(economy, choice);                // 3. proporcje warsztatów
    chooseMilitary(economy, choice);                // 3b. łańcuch broni i koszary
    chooseByShortages(faction, economy, choice);    // 4. braki towarów
    chooseBaseAndGrowth(faction, economy, choice);  // 5. minimum gospodarki, wzrost
    if (!choice.chosen()) return;
    if (choice.next != BuildingType::Tower) defenseTower_ = false;
    if (atPopCap && choice.next != BuildingType::House && economy.underConstruction >= 2) return;

    applyMaterialReserve(faction, economy, choice);
    if (!redirectToMaterialProducer(faction, economy, choice)) return;   // czekamy na materiał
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
            if (w_.flagConnected(b.flag) || w_.gameTime - b.placedTime < 90.0f) continue;
            logDecision(faction, std::string("burzy plac ") + buildingDef(b.type).name + " - od 90 s bez drogi");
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

    if (fs.popCap - fs.population <= 2 && fs.popCap < kMaxPopulation && economy.inProgress[static_cast<size_t>(BuildingType::House)] == 0) {
        choice.choose(BuildingType::House, "limit ludności " + std::to_string(fs.population) + "/" + std::to_string(fs.popCap));
    }

    // Brak miejsca / surowców na terytorium (nie udało się postawić potrzebnego budynku) - wieża w tamtą stronę.
    // Mgła wojny AI: gdy AI nie zna żadnego miejsca z tym, czego szuka, stawia najwyżej kilka wież "na ślepo"
    // (odsłaniają teren), a dalej czeka na zwiad - inaczej wieże ciągnęłyby się w nieznane bez końca.
    if (fs.aiPlacementFailures >= 2) {
        Vec3 target;
        bool blind = false;
        const BuildingType wanted = fs.aiExpandFor >= 0 ? static_cast<BuildingType>(fs.aiExpandFor) : BuildingType::Count;
        expansionTarget(faction, wanted, target, &blind);
        if (blind && economy.count(BuildingType::Tower) >= 3 + economy.buildingCount / 10) {
            logDecision(faction, std::string("nie zna miejsca dla: ") + (wanted != BuildingType::Count ? buildingDef(wanted).name : "budynku") +
                                 " - czeka na zwiad zamiast kolejnej wieży w nieznane");
            fs.aiPlacementFailures = 0;
        }
    }
    const bool expansionTowerAllowed = w_.gameTime >= fs.aiNoTowerUntil;   // niedawno nie było gdzie - nie próbujemy w kółko
    if (fs.aiPlacementFailures >= 2 && expansionTowerAllowed && !towerInProgress) {
        choice.choose(BuildingType::Tower, std::string("brak miejsca na terytorium dla: ") +
                                               (fs.aiExpandFor >= 0 ? buildingDef(static_cast<BuildingType>(fs.aiExpandFor)).name : "budynku") +
                                               " - wieża poszerzy teren w tę stronę");
    }

    if (!towerInProgress) chooseDefenseTower(faction, economy, choice);

    if (needsWarehouse(faction, economy)) {
        choice.choose(BuildingType::Warehouse, "magazyny " + std::to_string(w_.storageUsedOf(faction)) + "/" +
                                                   std::to_string(w_.storageCapacityOf(faction)) + ", na flagach " + std::to_string(economy.onFlags));
    }
}

// 3. Proporcje warsztatów: dostawcy bez przetwórcy (np. 5 drwali i 1 tartak) - kAiRatios.
void AiPlanner::chooseByRatios(const Economy& economy, Choice& choice) const {
    for (const ProductionRatio& r : kAiRatios) {
        const int suppliers = economy.count(r.supplier) - economy.inProgress[static_cast<size_t>(r.supplier)];
        const int needed = (suppliers + r.perProcessor - 1) / r.perProcessor;
        if (suppliers > 0 && economy.count(r.processor) < needed && economy.inProgress[static_cast<size_t>(r.processor)] == 0) {
            choice.choose(r.processor, std::string(buildingDef(r.processor).name) + " - 1 na " + std::to_string(r.perProcessor) + " (" +
                                           buildingDef(r.supplier).name + ": " + std::to_string(suppliers) + ", " + buildingDef(r.processor).name +
                                           ": " + std::to_string(economy.count(r.processor)) + ")");
        }
    }
}

// 3b. Wojsko: gdy podstawa gospodarki stoi, łańcuch broni i koszary mają pierwszeństwo przed bieżącymi brakami
//     desek/kamienia/jedzenia (tych brakuje prawie zawsze - wcześniej wojsko z listy minimum nie powstawało przez
//     pół godziny, a AI nie miało kim atakować).
void AiPlanner::chooseMilitary(const Economy& economy, Choice& choice) const {
    const bool baseReady = economy.count(BuildingType::Sawmill) > 0 && economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine) > 0 &&
                           economy.count(BuildingType::Fisher) + economy.count(BuildingType::Hunter) >= 2 && economy.buildingCount >= 8;
    // Brak ludzi zwykle wstrzymuje wojsko (najpierw jedzenie), ale po 15 min gry już nie - inaczej koszary nie powstają nigdy.
    if (!baseReady || (economy.peopleShort && w_.gameTime <= 900.0f)) return;
    for (BuildingType t : {BuildingType::Barracks, BuildingType::CoalMine, BuildingType::OreMine, BuildingType::Smelter,
                           BuildingType::Smithy}) {
        if (economy.count(t) > 0) continue;
        choice.choose(t, std::string("wojsko: ") + buildingDef(t).name + " (łańcuch broni dla koszar)");
        return;
    }
}

// 4. Braki towarów: czekające dostawy + zapas poniżej celu. Kolejność listy = ważność.
void AiPlanner::chooseByShortages(int faction, const Economy& economy, Choice& choice) {
    const bool military = economy.count(BuildingType::Barracks) > 0;
    // Kopalnie zjadają jedzenie - więcej kopalń, wyższy cel zapasu żywności.
    const int foodTarget = kAiStockFood + 5 * (economy.count(BuildingType::Mine) + economy.count(BuildingType::CoalMine) + economy.count(BuildingType::OreMine));
    const int foodNeed = economy.waiting[CarryType::AnyFood] + economy.waiting.food() + std::max(0, foodTarget - economy.have.food());

    // Brak ludzi (tragarzy / jedzenia na osadników) - najpierw żywność, potem materiały.
    if (economy.peopleShort && foodNeed > 0) {
        choice.choose(planFor(faction, economy, CarryType::AnyFood), "brak ludzi: żywność " + std::to_string(economy.have.food()) +
                                                                  " - nowi osadnicy i tragarze kosztują jedzenie");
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
        if (need.amount <= 0 || choice.chosen()) continue;
        const bool food = need.good == CarryType::AnyFood;
        choice.choose(planFor(faction, economy, need.good),
                      std::string("brak: ") + goodName(food ? CarryType::Bread : need.good) + " " + std::to_string(need.amount) +
                          " (w zapasie " + std::to_string(food ? economy.have.food() : economy.have[need.good]) + ")");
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
        const BuildingType t = m.type == BuildingType::Quarry ? planFor(faction, economy, CarryType::Stone)   // kamieniarz albo kopalnia
                                                              : m.type;
        if (t == BuildingType::Count) continue;
        choice.choose(t, std::string("podstawa gospodarki: ") + buildingDef(m.type).name + " " + std::to_string(have) + "/" + std::to_string(m.count));
    }
    // Wzrost: materiałów dość, a ludzi zaraz zabraknie - więcej domów = więcej pracowników i tragarzy.
    if (economy.have[CarryType::Planks] >= 40 && economy.have[CarryType::Stone] >= 25 && fs.population * 10 >= fs.popCap * 7 &&
        fs.popCap < kMaxPopulation && economy.inProgress[static_cast<size_t>(BuildingType::House)] == 0) {
        choice.choose(BuildingType::House, "wzrost: materiały są, ludność " + std::to_string(fs.population) + "/" + std::to_string(fs.popCap));
    }
    int buildingsTotal = 0;
    for (int count : economy.total) buildingsTotal += count;
    if (economy.inProgress[static_cast<size_t>(BuildingType::Tower)] == 0 && w_.gameTime >= fs.aiNoTowerUntil &&
        economy.count(BuildingType::Tower) < buildingsTotal / 10) {
        choice.choose(BuildingType::Tower, "rozwój terytorium (1 wieża na 10 budynków)");
    }
}

// Rezerwa: bez tartaku i źródła kamienia nie da się nic odbudować - dopóki ich nie ma, materiały na nie są
// nietykalne (inaczej AI wydawało startowe deski na domy i zostawało bez desek na tartak).
void AiPlanner::applyMaterialReserve(int faction, const Economy& economy, Choice& choice) {
    const FactionState& fs = w_.factions[faction];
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
    // Wieża po las/skały na start (bez nich nie ma desek ani kamienia) - bez rezerwy.
    const bool bootstrapTower = next == BuildingType::Tower && (fs.aiExpandFor == static_cast<int>(BuildingType::Woodcutter) ||
                                                                fs.aiExpandFor == static_cast<int>(BuildingType::Quarry));
    if (reserved == BuildingType::Count || reserved == next || bootstrapTower) return;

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
    const CarryType lack = economy.have[CarryType::Planks] < cost[CarryType::Planks] ? CarryType::Planks : CarryType::Stone;
    const BuildingType producer = planFor(faction, economy, lack);
    if (producer == BuildingType::Count || producer == choice.next || !economy.have.canAfford(buildingDef(producer).cost)) return false;
    // Producentów tego materiału jest już co najmniej dwóch - brak to kwestia czasu/transportu, nie liczby
    // producentów. Bez tego AI stawiało kopalnię za kopalnią "na wieżę brakuje kamienia" (6 kopalń zjadało
    // jedzenie i deski, osada stawała).
    const int producers = lack == CarryType::Stone ? economy.count(BuildingType::Quarry) + economy.count(BuildingType::Mine)
                                                   : economy.count(BuildingType::Sawmill) + economy.count(BuildingType::Woodcutter) / 2;
    if (producers >= 2) return false;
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
    if (stores >= 1 + total / 8) return false;
    return storeFull > 0 || w_.storageUsedOf(faction) * 10 >= w_.storageCapacityOf(faction) * 9 || (economy.onFlags > 30 && stores < 2);
}

} // namespace settlers
