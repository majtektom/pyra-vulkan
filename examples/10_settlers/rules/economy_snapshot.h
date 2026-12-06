#pragma once

#include <array>
#include <vector>
#include "rules/settlers_defs.h"

namespace settlers {

// Migawka jednego kroku myślenia. Nie jest drugim źródłem prawdy o zasobach.
// Indeksy budynków ważne tylko podczas bieżącej sekwencyjnej decyzji AI.
struct EconomySnapshot {
    std::array<int, kBuildingTypeCount> total{}, inProgress{}, warmingUp{}, blocked{}, starved{};
    std::array<int, kBuildingTypeCount> backlog{};   // producenci z zaległymi towarami na fladze (>= 4)
    int underConstruction = 0;
    int onFlags = 0;
    bool peopleShort = false;   // za mało tragarzy / brak jedzenia na nowych osadników
    Resources have;      // magazyny + wolne towary na flagach
    Resources waiting;   // dostawy czekające na towar (brak w magazynach)
    // Pamięć na jeden krok myślenia AI (zamiast przeglądać wszystkie budynki świata w każdym zapytaniu):
    std::array<std::vector<int>, kBuildingTypeCount> own;   // żywe budynki frakcji według typu
    int buildingCount = 0;
    int storageBlocked = 0;     // warsztaty wstrzymane, bo magazyny pełne
    int soldiers = 0;           // żołnierze frakcji (załogi wież)
    std::vector<int> knownEnemyBuildings;   // budynki wroga na terenie odkrytym przez AI

    // Czy można stawiać kolejnego producenta tego typu: żaden nie jest w budowie, nie rozgrzewa się, nie stoi i nie ma zaległości.
    [[nodiscard]] int count(BuildingType type) const { return total[static_cast<size_t>(type)]; }
    [[nodiscard]] int completed(BuildingType type) const { return count(type) - inProgress[static_cast<size_t>(type)]; }
    [[nodiscard]] bool producerReady(BuildingType type) const {
        const auto i = static_cast<size_t>(type);
        return inProgress[i] == 0 && warmingUp[i] == 0 && blocked[i] == 0 && backlog[i] == 0;
    }
};

} // namespace settlers
