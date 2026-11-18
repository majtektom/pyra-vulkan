#pragma once

#include <array>
#include "rules/settlers_defs.h"

namespace settlers {

// Kolejność jest tylko remisem w utility score: wcześniejszy brak przetwórcy ma pierwszeństwo,
// gdy oba kandydaci mają ten sam wynik. Te same proporcje służą wyborowi ogniwa i wyrównywaniu warsztatów.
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
    // Najpierw rdzeń gospodarki: drwal -> tartak -> kamieniarz. Dopiero potem żywność i rozwój.
    MinimumBuildingCount{BuildingType::Woodcutter, 1}, {BuildingType::Sawmill, 1}, {BuildingType::Quarry, 1},
    {BuildingType::Hunter, 1}, {BuildingType::Fisher, 1}, {BuildingType::Woodcutter, 2},
    {BuildingType::House, 2}, {BuildingType::Barracks, 1}, {BuildingType::CoalMine, 1},
    {BuildingType::OreMine, 1}, {BuildingType::Smelter, 1}, {BuildingType::Smithy, 1},
    {BuildingType::Farm, 2}, {BuildingType::Tower, 1},
}};

inline constexpr int kAiStockPlanks = 25;
inline constexpr int kAiStockStone = 20;
inline constexpr int kAiStockFood = 15;
inline constexpr int kAiStockWeapons = 6;

// --- Utility score: każda reguła zgłasza kandydata, wygrywa najwyższy wynik ---
// Bazowe wartości zachowują dotychczasową kolejność (pilne > rdzeń > proporcje > wojsko > braki > podstawa),
// a progi krytyczne podnoszą wynik ponad kolejne reguły (np. deski < 5 podnoszą tartak do ~95).
inline constexpr float kAiScoreCriticalHouse = 110.0f;
inline constexpr float kAiScoreExpansionTower = 85.0f;
inline constexpr float kAiScoreDefenseTower = 90.0f;
inline constexpr float kAiScoreWarehouse = 80.0f;
inline constexpr float kAiScoreCore = 70.0f;
inline constexpr float kAiScoreRatio = 60.0f;
inline constexpr float kAiScoreMilitary = 58.0f;
inline constexpr float kAiScoreGrowthHouse = 55.0f;
inline constexpr float kAiScoreBase = 50.0f;
inline constexpr float kAiScoreShortage = 40.0f;
inline constexpr float kAiScoreDevelopmentTower = 25.0f;

// Bonusy utility: im mniejszy zapas, tym większa pilność.
inline constexpr float kAiScoreCriticalShortage = 30.0f;
inline constexpr float kAiScoreCoreCritical = 25.0f;
inline constexpr float kAiScoreCoreLow = 15.0f;
inline constexpr float kAiScoreWaiting = 10.0f;
inline constexpr float kAiScoreFoodShortage = 15.0f;
inline constexpr float kAiScoreWarehouseFull = 15.0f;

// Progi zapasów i decyzji (wcześniej magiczne liczby w ai_economy.cpp).
inline constexpr int kAiCriticalPlanks = 5;
inline constexpr int kAiCriticalStone = 3;
inline constexpr int kAiCriticalGoods = 5;
inline constexpr int kAiCriticalFood = 5;
inline constexpr int kAiMineFoodStockBonus = 5;
inline constexpr int kAiHouseEmergencySlots = 2;
inline constexpr int kAiMaxConcurrentBuilds = 2;
inline constexpr int kAiPlacementFailuresForTower = 2;
inline constexpr int kAiBlindTowerBase = 3;
inline constexpr int kAiBlindTowerPerBuildings = 10;
inline constexpr int kAiMilitaryFoodSources = 2;
inline constexpr int kAiMilitaryMinBuildings = 8;
inline constexpr float kAiMilitaryFoodGraceSeconds = 900.0f;
inline constexpr int kAiGrowthMinPlanks = 40;
inline constexpr int kAiGrowthMinStone = 25;
inline constexpr float kAiGrowthPopRatio = 0.7f;          // 7/10 ludności jako float
inline constexpr int kAiTowerPerBuildings = 10;
inline constexpr int kAiWarehouseBase = 1;
inline constexpr int kAiWarehousePerBuildings = 8;
inline constexpr int kAiWarehouseFlagCrowd = 30;
inline constexpr float kAiStorageFullRatio = 0.9f;
inline constexpr int kAiFrontTowerBase = 1;
inline constexpr int kAiFrontTowerPerBuildings = 8;
inline constexpr int kAiFrontTowerMax = 5;
inline constexpr float kAiFrontTowerCos = 0.82f;          // równowartość cos(35°)
inline constexpr float kAiResourceCoverRatio = 0.5f;
inline constexpr float kAiStaleSiteSeconds = 90.0f;
inline constexpr int kAiProducersBeforeWait = 2;          // tylu producentów materiału wystarczy
inline constexpr int kAiRoadConnectionsPerStep = 2;       // limit łączenia dróg w jednym kroku
inline constexpr int kAiMinRockCluster = 3;               // kamieniarz potrzebuje min. 3 skał
inline constexpr int kAiMinTreeCluster = 3;               // drwal potrzebuje min. 3 drzew
inline constexpr int kAiThreatRecentAttack = 2;           // poziom zagrożenia: niedawny atak

// --- Utility wojska: atak zamiast "minęło 180 s" ---
// Wojsko 0-50 pkt, zwiad/znany słaby punkt do +30, bezpieczna gospodarka +20, próg ataku 80.
inline constexpr float kArmyUtilityThreshold = 80.0f;
inline constexpr float kArmyUtilityArmyMax = 50.0f;
inline constexpr float kArmyUtilityIntelKnown = 20.0f;
inline constexpr float kArmyUtilityIntelWeak = 10.0f;
inline constexpr float kArmyUtilityEconomy = 20.0f;
inline constexpr float kArmyUtilitySafeSeconds = 60.0f;
inline constexpr float kDefenseRecentSeconds = 60.0f;   // przez tyle sekund po ataku AI broni rejonu
inline constexpr float kDefenseOrderCooldown = 15.0f;   // nie wydawaj nowego rozkazu obrony co klatkę
inline constexpr float kDefenseAlreadyThereRadius = 80.0f; // jeśli ktoś już jest w rejonie, nie resetuj rozkazów
inline constexpr int kArmyMinimumAttackers = 3;
inline constexpr float kArmyRecheckSeconds = 5.0f;
inline constexpr float kArmyNoTargetRecheckSeconds = 20.0f;
inline constexpr float kArmyRegroupSeconds = 10.0f;
inline constexpr float kArmyWaveTimeoutSeconds = 180.0f;
inline constexpr float kArmyWaveIdleSeconds = 10.0f;
inline constexpr int kArmyDefendersSmall = 1;
inline constexpr int kArmyDefendersLarge = 2;
inline constexpr int kArmyDefendersLargeFrom = 8;
inline constexpr int kArmyRequiredEasy = 3;
inline constexpr int kArmyRequiredNormal = 10;
inline constexpr int kArmyRequiredHard = 15;
// Wzrost wymaganej armii po porażkach ogranicza ludność: fala nie może wymagać więcej niż
// taka część osadników frakcji (reszta musi utrzymać gospodarkę). Bez tego kara rosła ponad to,
// co AI w ogóle mogło wystawić, i AI przestawało atakować do końca gry.
inline constexpr float kArmyMaxPopulationShare = 0.5f;
inline constexpr int kArmyPenaltyStep = 3;   // tylu żołnierzy więcej po każdej nieudanej fali

// --- Utility zwiadu: czy warto jeszcze odkrywać mapę ---
inline constexpr float kScoutUtilityThreshold = 25.0f;
inline constexpr float kScoutExploreMax = 40.0f;
inline constexpr float kScoutEnemyUnknownBonus = 30.0f;
inline constexpr float kScoutEnemyKnownBonus = 10.0f;
inline constexpr float kScoutAttackIntelBonus = 15.0f;
inline constexpr int kScoutAttackIntelArmy = 3;
inline constexpr float kScoutThreatSeconds = 60.0f;
inline constexpr float kScoutMapEnough = 0.4f;
inline constexpr float kScoutInterval = 6.0f;

// --- Forester Synergy: brak miejsca na drwala -> leśniczy sadzi las ---
inline constexpr int kAiForesterSynergyFailures = 1;
inline constexpr float kAiScoreForesterSynergy = 86.0f;
inline constexpr int kAiForesterPerWoodcutters = 3;

} // namespace settlers
