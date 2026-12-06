#pragma once

#include "model/world_state.h"

namespace settlers {

// Odejmowanie kredytu naprawy i dodawanie PŻ mają osobne zaokrąglenia float.
// Tolerancja w PŻ usuwa tylko resztę numeryczną (np. 319,99664 / 320).
inline bool buildingNeedsRepair(const Building& building) {
    return building.alive && building.constructed &&
           building.hp < buildingDef(building.type).maxHp - kBuildingHpEpsilon;
}

// Ukończony budynek bez potrzeby naprawy: pełne PŻ i zdjęta blokada naprawy (porządkuje stan po wczytaniu/zmianach).
inline void normalizeBuildingRepairState(Building& building) {
    if (!building.alive || !building.constructed || buildingNeedsRepair(building)) return;
    building.hp = buildingDef(building.type).maxHp;
    building.repairBlocked = false;
}

} // namespace settlers
