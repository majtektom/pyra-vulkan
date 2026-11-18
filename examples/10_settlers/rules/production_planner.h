#pragma once

#include "rules/economy_snapshot.h"

namespace settlers {

// Wybiera brakujące ogniwo produkcji, nie wykonuje żadnych poleceń świata.
// Odkryte skały dostarcza adapter AI; reguły nie pytają mapy ani renderera.
class ProductionPlanner {
public:
    ProductionPlanner(const EconomySnapshot& economy, bool uncoveredRocks)
        : economy_(economy), uncoveredRocks_(uncoveredRocks) {}
    [[nodiscard]] BuildingType plan(CarryType good) const;

private:
    [[nodiscard]] BuildingType plan(CarryType good, int depth) const;
    [[nodiscard]] BuildingType chain(BuildingType processor, CarryType input, int depth) const;
    [[nodiscard]] BuildingType stone(int depth) const;
    [[nodiscard]] BuildingType food(int depth) const;
    [[nodiscard]] BuildingType expand(BuildingType type) const;

    const EconomySnapshot& economy_;
    bool uncoveredRocks_;
};
} // namespace settlers
