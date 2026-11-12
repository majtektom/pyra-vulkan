#pragma once

#include <span>
#include "world_state.h"

namespace settlers {

// Zapytania gospodarki przyjmują tylko dane do odczytu (także z const World).
class StockView {
public:
    StockView(std::span<const Building> buildings, std::span<const Flag> flags)
        : buildings_(buildings), flags_(flags) {}
    [[nodiscard]] Resources stored(int faction) const;
    [[nodiscard]] int capacity(int faction) const;
    [[nodiscard]] int used(int faction) const;
    [[nodiscard]] bool hasFreePlankOnFlags(int faction) const;

private:
    std::span<const Building> buildings_;
    std::span<const Flag> flags_;
};

// Księgowanie istniejących zapasów: jedna odpowiedzialność, bez tras, AI, GUI i Engine.
// Widoki nie posiadają danych. Twórz księgę na czas operacji; nie przechowuj jej
// przez zmianę rozmiaru wektorów świata (span nie śledzi realokacji).
class StockLedger {
public:
    StockLedger(std::span<Building> buildings, std::span<Flag> flags)
        : buildings_(buildings), flags_(flags) {}

    [[nodiscard]] StockView view() const { return {buildings_, flags_}; }
    bool spend(int faction, int castle, const Resources& cost);
    bool spendRepairPlank(int faction, int castle);
    int deposit(int faction, int castle, const Resources& goods);

private:
    [[nodiscard]] bool validCastle(int castle, int faction) const;
    static void takeFrom(Resources& stock, Resources& remainingCost);
    static int putInto(Building& building, CarryType good, int amount);

    std::span<Building> buildings_;
    std::span<Flag> flags_;
};

// Dostępne sztuki danego towaru: fizyczny stan flagi minus zobowiązania.
// Zwraca różnicę bez ukrywania błędnej nadrezerwacji. Decyzja o clampowaniu
// należy do wywołującego (diagnostyka może chcieć zobaczyć wartość ujemną).
[[nodiscard]] int unreservedGoods(const Flag& flag, CarryType good);

} // namespace settlers
