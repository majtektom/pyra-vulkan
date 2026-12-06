#include "rules/production_planner.h"

#include "rules/ai_economy_rules.h"

namespace settlers {
namespace {
constexpr int kMaxProductionDepth = 4;

struct Producer {
    CarryType good;
    BuildingType building;
};
constexpr Producer kDirectProducers[] = {
    {CarryType::Wood, BuildingType::Woodcutter}, {CarryType::Grain, BuildingType::Farm},
    {CarryType::Coal, BuildingType::CoalMine}, {CarryType::Ore, BuildingType::OreMine},
};
struct ProcessingChain {
    CarryType output;
    BuildingType processor;
    CarryType input;
};
constexpr ProcessingChain kProcessingChains[] = {
    {CarryType::Planks, BuildingType::Sawmill, CarryType::Wood},
    {CarryType::Flour, BuildingType::Mill, CarryType::Grain},
    {CarryType::Bread, BuildingType::Bakery, CarryType::Flour},
    {CarryType::Iron, BuildingType::Smelter, CarryType::Ore},
    {CarryType::Weapons, BuildingType::Smithy, CarryType::Iron},
};
}

BuildingType ProductionPlanner::plan(CarryType good) const { return plan(good, 0); }

BuildingType ProductionPlanner::expand(BuildingType type) const {
    return economy_.producerReady(type) ? type : BuildingType::Count;
}

// Jaki budynek postawić, żeby zdobyć towar: bezpośredni producent albo (rekurencyjnie, do kMaxProductionDepth)
// budynek wyżej w łańcuchu, którego brakuje. Count - nic nie trzeba / nie da się teraz.
BuildingType ProductionPlanner::plan(CarryType good, int depth) const {
    if (depth > kMaxProductionDepth) return BuildingType::Count;
    if (good == CarryType::Stone) return stone(depth);
    if (good == CarryType::AnyFood || good == CarryType::Fish || good == CarryType::Meat) return food(depth);
    if (good == CarryType::Iron && economy_.count(BuildingType::CoalMine) == 0) return plan(CarryType::Coal, depth + 1);
    for (const auto& producer : kDirectProducers) {
        if (producer.good == good) return expand(producer.building);
    }
    for (const auto& processing : kProcessingChains) {
        if (processing.output == good) return chain(processing.processor, processing.input, depth);
    }
    return BuildingType::Count;
}

// Łańcuch przetwórca <- dostawca: brak dostawców - planuj surowiec; za mało przetwórców wg proporcji kAiRatios -
// postaw przetwórcę.
BuildingType ProductionPlanner::chain(BuildingType processor, CarryType input, int depth) const {
    for (const auto& ratio : kAiRatios) {
        if (ratio.processor != processor) continue;
        const int suppliers = economy_.count(ratio.supplier);
        const int processors = economy_.count(processor);
        if (suppliers == 0) return plan(input, depth + 1);
        if (processors == 0 || suppliers >= processors * ratio.perProcessor) return expand(processor);
        return plan(input, depth + 1);
    }
    return BuildingType::Count;   // brak reguły proporcji: nie indeksujemy tabeli typem Count
}

// Kamień: kamieniołom, gdy są nieobjęte skały, inaczej kopalnia (która potrzebuje jedzenia - najpierw rybak/myśliwy).
BuildingType ProductionPlanner::stone(int depth) const {
    if (!economy_.producerReady(BuildingType::Quarry) || !economy_.producerReady(BuildingType::Mine)) return BuildingType::Count;
    if (uncoveredRocks_) return BuildingType::Quarry;
    if (economy_.completed(BuildingType::Fisher) + economy_.completed(BuildingType::Hunter) == 0) {
        return plan(CarryType::AnyFood, depth + 1);
    }
    return BuildingType::Mine;
}

// Jedzenie: najpierw rybacy i myśliwi na zmianę (po równo), od 3 - chleb (łańcuch farma-młyn-piekarnia).
BuildingType ProductionPlanner::food(int depth) const {
    const int fishers = economy_.count(BuildingType::Fisher);
    const int hunters = economy_.count(BuildingType::Hunter);
    if (fishers + hunters >= 3) return plan(CarryType::Bread, depth + 1);
    if (!economy_.producerReady(BuildingType::Fisher) || !economy_.producerReady(BuildingType::Hunter)) return BuildingType::Count;
    return fishers <= hunters ? BuildingType::Fisher : BuildingType::Hunter;
}
} // namespace settlers
