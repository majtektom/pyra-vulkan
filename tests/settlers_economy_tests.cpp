#include <cmath>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

#include "rules/ai_economy_rules.h"
#include "rules/production_planner.h"
#include "logistics/road_network.h"
#include "rules/stock_ledger.h"

namespace {
using namespace settlers;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Planista produkcji (ProductionPlanner) zaczyna łańcuch od brakującego dostawcy: deski -> najpierw drwal,
// broń -> najpierw kopalnia węgla, potem rudy.
void productionStartsWithMissingSupplier() {
    EconomySnapshot economy;
    ProductionPlanner planner(economy, false);
    expect(planner.plan(CarryType::Planks) == BuildingType::Woodcutter, "deski wymagają najpierw drwala");
    expect(planner.plan(CarryType::Weapons) == BuildingType::CoalMine, "łańcuch broni potrzebuje źródła węgla");
    economy.total[static_cast<size_t>(BuildingType::CoalMine)] = 1;
    expect(planner.plan(CarryType::Weapons) == BuildingType::OreMine, "huta wymaga też źródła rudy");
}

// Planista dopasowuje liczbę warsztatów do mocy dostawców (4 drwali -> tartak, za mało drwali -> drwal), a budowa,
// rozruch, zator albo zaległości u dostawcy wstrzymują stawianie nowych producentów.
void productionRespectsCapacityAndBackpressure() {
    EconomySnapshot economy;
    economy.total[static_cast<size_t>(BuildingType::Woodcutter)] = 4;
    ProductionPlanner planner(economy, false);
    expect(planner.plan(CarryType::Planks) == BuildingType::Sawmill, "czterech drwali potrzebuje tartaku");
    economy.total[static_cast<size_t>(BuildingType::Sawmill)] = 1;
    expect(planner.plan(CarryType::Planks) == BuildingType::Sawmill, "pełne moce tartaku uzasadniają drugi");
    economy.total[static_cast<size_t>(BuildingType::Woodcutter)] = 3;
    expect(planner.plan(CarryType::Planks) == BuildingType::Woodcutter, "najpierw uzupełniamy dostawców");
    const auto wood = static_cast<size_t>(BuildingType::Woodcutter);
    for (auto* blocking : {&economy.inProgress, &economy.warmingUp, &economy.blocked, &economy.backlog}) {
        (*blocking)[wood] = 1;
        expect(planner.plan(CarryType::Planks) == BuildingType::Count, "budowa, rozruch i zatory wstrzymują nowych producentów");
        (*blocking)[wood] = 0;
    }
}

// Kopalnia kamienia potrzebuje działającego źródła jedzenia (rybak w budowie się nie liczy), a kamieniarz przy
// skałach na powierzchni - nie.
void stoneMiningRequiresFoodButExposedRocksDoNot() {
    EconomySnapshot economy;
    expect(ProductionPlanner(economy, true).plan(CarryType::Stone) == BuildingType::Quarry, "skały umożliwiają kamieniarza");
    expect(ProductionPlanner(economy, false).plan(CarryType::Stone) == BuildingType::Fisher, "kopalnia bez żywności czeka na rybaka");
    const auto fisher = static_cast<size_t>(BuildingType::Fisher);
    economy.total[fisher] = 1;
    economy.inProgress[fisher] = 1;
    expect(ProductionPlanner(economy, false).plan(CarryType::Stone) == BuildingType::Count, "rybak w budowie jeszcze nie karmi kopalni");
    economy.inProgress[fisher] = 0;
    expect(ProductionPlanner(economy, false).plan(CarryType::Stone) == BuildingType::Mine, "działający rybak umożliwia kopalnię");
}

// Minimum AI zaczyna się od drwala, tartaku i kamieniarza (przed żywnością i wieżami); czas pracy kamieniarza = 8 s.
void coreEconomyComesBeforeFoodAndTowers() {
    expect(productionDef(BuildingType::Quarry).workTime == 8.0f, "kamieniarz wydobywa kamień co 8 s");
    expect(kAiMinimum[0].type == BuildingType::Woodcutter && kAiMinimum[1].type == BuildingType::Sawmill &&
           kAiMinimum[2].type == BuildingType::Quarry,
           "drwal, tartak i kamieniarz mają pierwszeństwo przed żywnością i wieżami");
}

// Żywność: najpierw wyrównanie rybaków i myśliwych, po trzech źródłach - farma (chleb); "brak towaru" nie daje planu.
void foodAndUnsupportedGoodsKeepTheirRules() {
    EconomySnapshot economy;
    economy.total[static_cast<size_t>(BuildingType::Fisher)] = 2;
    expect(ProductionPlanner(economy, false).plan(CarryType::AnyFood) == BuildingType::Hunter, "wyrównujemy rybaków i myśliwych");
    economy.total[static_cast<size_t>(BuildingType::Hunter)] = 1;
    expect(ProductionPlanner(economy, false).plan(CarryType::AnyFood) == BuildingType::Farm, "po trzech źródłach żywności rozwijamy chleb");
    expect(ProductionPlanner(economy, false).plan(CarryType::None) == BuildingType::Count, "brak towaru nie tworzy planu");
}

// Graf flag: trójkąt z krawędziami 0-1 (4), 1-2 (3), 0-2 (12) - najkrótsza droga 0->2 idzie przez 1 - i odłączona flaga 3.
RoadNetwork::Graph triangle() {
    return {{{1, 0, 4.0f}, {2, 2, 12.0f}},
            {{0, 0, 4.0f}, {2, 1, 3.0f}},
            {{1, 1, 3.0f}, {0, 2, 12.0f}}, {}};
}

// Płatność z zapasów (StockLedger) jest "wszystko albo nic" i dotyczy tylko magazynów własnej frakcji.
void stockPaymentsAreAtomicAndFactionScoped() {
    std::vector<Building> buildings(3);
    for (auto& building : buildings) {
        building.alive = building.constructed = true;
        building.type = BuildingType::Warehouse;
    }
    buildings[0].stock = Resources{{CarryType::Planks, 2}, {CarryType::Bread, 2}};
    buildings[1].stock = Resources{{CarryType::Planks, 3}, {CarryType::Fish, 4}};
    buildings[2].faction = kEnemy;
    buildings[2].stock = Resources{{CarryType::Planks, 100}};
    std::vector<Flag> flags;
    StockLedger ledger(buildings, flags);
    expect(!ledger.spend(kPlayer, 0, Resources{{CarryType::Planks, 6}}), "nie wydajemy cudzych desek ani części nieopłacalnego kosztu");
    expect(ledger.view().stored(kPlayer)[CarryType::Planks] == 5, "nieudana płatność nie zmienia stanu");
    expect(ledger.spend(kPlayer, 0, Resources{{CarryType::Planks, 4}, {CarryType::AnyFood, 3}}), "płacimy z kilku magazynów");
    expect(buildings[0].stock.total() == 0, "zamek wskazany jako pierwszy jest opróżniany najpierw");
    expect(buildings[1].stock[CarryType::Planks] == 1 && buildings[1].stock[CarryType::Fish] == 3, "reszta kosztu pochodzi z drugiego magazynu");
    expect(buildings[2].stock[CarryType::Planks] == 100, "obca frakcja zachowuje zasoby");
}

// Naprawa bierze tylko wolną (niezarezerwowaną) deskę z flagi połączonej drogą; bez niej czeka na dostawę.
void repairsRespectReservationsAndRoadConnections() {
    std::vector<Building> buildings;
    std::vector<Flag> flags(3);
    for (auto& flag : flags) {
        flag.alive = true;
        flag.connected = true;
        flag.goods = {CarryType::Planks};
    }
    flags[0].reserved[static_cast<size_t>(CarryType::Planks)] = 1;
    flags[1].connected = false;
    StockLedger ledger(buildings, flags);
    expect(ledger.spendRepairPlank(kPlayer, -1), "naprawa pobiera wolną deskę z podłączonej flagi");
    expect(flags[0].goods.size() == 1 && flags[1].goods.size() == 1 && flags[2].goods.empty(), "naprawa nie kradnie rezerwacji ani towaru bez drogi");
    expect(!ledger.spendRepairPlank(kPlayer, -1), "kolejna naprawa czeka na dostawę");
}

// Pojemność dają tylko istniejące, ukończone magazyny; wpłata zwraca liczbę faktycznie przyjętych towarów (bez przepełnienia).
void depositsCountOnlyLiveCompletedStores() {
    std::vector<Building> buildings(3);
    for (auto& building : buildings) {
        building.alive = building.constructed = true;
        building.type = BuildingType::Warehouse;
    }
    buildings[0].stock = Resources{{CarryType::Stone, 199}};
    buildings[1].constructed = false;
    buildings[2].alive = false;
    std::vector<Flag> flags;
    StockLedger ledger(buildings, flags);
    expect(ledger.view().capacity(kPlayer) == 200, "martwe i nieukończone magazyny nie mają pojemności");
    expect(ledger.deposit(kPlayer, 0, Resources{{CarryType::Planks, 3}}) == 1, "wpłata zwraca faktycznie przyjęty towar");
    expect(ledger.view().used(kPlayer) == 200 && ledger.view().stored(kPlayer)[CarryType::Planks] == 1, "nadmiar nie przepełnia magazynu");
}

// Trasy (RoadNetwork) liczą długości dróg, a po zmianie sieci zapominają stare odległości.
void routesUseRoadLengthsAndForgetOldTopology() {
    RoadNetwork network;
    network.replaceGraph(triangle());
    const auto& first = network.from(0);
    expect(std::abs(first.dist[2] - 7.0f) < 0.001f && first.prev[2] == 1, "wybieramy krótszy objazd przez B");
    expect(!first.reachable(3), "odłączona flaga pozostaje nieosiągalna");
    expect(network.from(2).dist[0] == 7.0f, "pamiętamy wyniki dla wielu źródeł");
    expect(network.from(0).dist[2] == 7.0f, "ponowne zapytanie zachowuje wynik");
    auto changed = triangle();
    changed[1].pop_back();
    changed[2].erase(changed[2].begin());
    network.replaceGraph(std::move(changed));
    expect(network.from(0).dist[2] == 12.0f, "usunięcie drogi unieważnia stare wyniki");
    expect(network.from(2).dist[0] == 12.0f, "unieważnienie dotyczy również innych źródeł");
    network.replaceGraph(RoadNetwork::Graph(4));
    expect(!network.from(0).reachable(2), "nowe flagi pod starymi indeksami nie dziedziczą tras");
    expect(!network.from(-1).reachable(0), "nieprawidłowe źródło nie ma tras");
    expect(!network.from(0).reachable(-1) && !network.from(0).reachable(99), "zapytanie poza zakresem jest bezpieczne");
}
} // namespace

// Testy reguł ekonomii Osadników bez okna i bez World (biblioteka settlers_rules).
int main() {
    try {
        productionStartsWithMissingSupplier();
        productionRespectsCapacityAndBackpressure();
        stoneMiningRequiresFoodButExposedRocksDoNot();
        coreEconomyComesBeforeFoodAndTowers();
        foodAndUnsupportedGoodsKeepTheirRules();
        routesUseRoadLengthsAndForgetOldTopology();
        stockPaymentsAreAtomicAndFactionScoped();
        repairsRespectReservationsAndRoadConnections();
        depositsCountOnlyLiveCompletedStores();
        std::cout << "Ekonomia i trasy Osadników: OK\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
