#pragma once

#include <array>
#include "settlers_defs.h"

namespace settlers {

// Kolejność jest częścią polityki AI: wcześniejszy brak przetwórcy ma pierwszeństwo.
// Te same proporcje służą wyborowi brakującego ogniwa i wyrównywaniu warsztatów.
struct ProductionRatio {
    BuildingType processor;
    BuildingType supplier;
    int perProcessor;
};
inline constexpr std::array kAiRatios = {
    ProductionRatio{BuildingType::Forester, BuildingType::Woodcutter, 3},
    ProductionRatio{BuildingType::Sawmill, BuildingType::Woodcutter, 4},
    ProductionRatio{BuildingType::Mill, BuildingType::Farm, 3},
    ProductionRatio{BuildingType::Bakery, BuildingType::Mill, 1},
    ProductionRatio{BuildingType::Smelter, BuildingType::OreMine, 1},
    ProductionRatio{BuildingType::Smithy, BuildingType::Smelter, 1},
};

struct MinimumBuildingCount {
    BuildingType type;
    int count;
};
inline constexpr std::array<MinimumBuildingCount, 14> kAiMinimum = {{
    MinimumBuildingCount{BuildingType::Woodcutter, 1}, {BuildingType::Sawmill, 1}, {BuildingType::Hunter, 1},
    {BuildingType::Quarry, 1}, {BuildingType::Fisher, 1}, {BuildingType::Woodcutter, 2},
    {BuildingType::House, 2}, {BuildingType::Barracks, 1}, {BuildingType::CoalMine, 1},
    {BuildingType::OreMine, 1}, {BuildingType::Smelter, 1}, {BuildingType::Smithy, 1},
    {BuildingType::Farm, 2}, {BuildingType::Tower, 1},
}};

inline constexpr int kAiStockPlanks = 25;
inline constexpr int kAiStockStone = 20;
inline constexpr int kAiStockFood = 15;
inline constexpr int kAiStockWeapons = 6;

} // namespace settlers
