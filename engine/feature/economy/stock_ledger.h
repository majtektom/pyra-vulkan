#pragma once
/**
 * stock_ledger.h - księgowanie zapasów i płatności (generyczne, na polityce gry).
 *
 * Do czego służy:
 * gry ekonomiczne mają magazyny (budynki) i flagi z towarem. StockView czyta zapasy,
 * StockLedger pobiera koszt, odkłada towar i obsługuje naprawy. Silnik nie zna
 * typów Building/Flag/Resources - dostaje je przez Policy, która definiuje:
 *  - typy Building, Flag, Resource,
 *  - isStore(), capacity(), stock(), add(), total(), canAfford(),
 *  - amount()/addAmount(), takeFrom(), unreservedOnFlag(), removeFromFlag().
 *
 * Dzięki temu logika "najpierw zamek, potem magazyny" i płatności jest wspólna dla gier,
 * a konkretne pola i towary zostają w grze.
 */
#include <algorithm>
#include <span>

namespace engine3d {

template <class Policy>
class StockViewT {
public:
    using Building = typename Policy::Building;
    using Flag = typename Policy::Flag;
    using Resource = typename Policy::Resource;

    StockViewT(std::span<const Building> buildings, std::span<const Flag> flags)
        : buildings_(buildings), flags_(flags) {}

    // Suma zapasów we wszystkich magazynach frakcji.
    [[nodiscard]] Resource stored(int faction) const {
        Resource result{};
        for (const auto& building : buildings_) {
            if (Policy::isStore(building, faction)) Policy::add(result, Policy::stock(building));
        }
        return result;
    }

    // Pojemność wszystkich magazynów frakcji (suma).
    [[nodiscard]] int capacity(int faction) const {
        int result = 0;
        for (const auto& building : buildings_) {
            if (Policy::isStore(building, faction)) result += Policy::capacity(building);
        }
        return result;
    }

    [[nodiscard]] int used(int faction) const { return Policy::total(stored(faction)); }

    // Czy na jakiejś fladze frakcji leży niezarezerwowana deska (budowa może ją wziąć od razu).
    [[nodiscard]] bool hasFreePlankOnFlags(int faction) const {
        for (const auto& flag : flags_) {
            if (Policy::flagUsable(flag, faction) && Policy::unreservedOnFlag(flag, Policy::kPlanks) > 0) return true;
        }
        return false;
    }

private:
    std::span<const Building> buildings_;
    std::span<const Flag> flags_;
};

template <class Policy>
class StockLedgerT {
public:
    using Building = typename Policy::Building;
    using Flag = typename Policy::Flag;
    using Resource = typename Policy::Resource;

    StockLedgerT(std::span<Building> buildings, std::span<Flag> flags)
        : buildings_(buildings), flags_(flags) {}

    [[nodiscard]] StockViewT<Policy> view() const { return {buildings_, flags_}; }

    // Płatność: najpierw wskazany zamek, potem pozostałe magazyny frakcji.
    bool spend(int faction, int castle, const Resource& cost) {
        if (!Policy::canAfford(view().stored(faction), cost)) return false;
        Resource remaining = cost;
        if (validStore(castle, faction)) Policy::takeFrom(Policy::stock(buildings_[static_cast<size_t>(castle)]), remaining);
        for (auto& building : buildings_) {
            if (Policy::total(remaining) <= 0) break;
            if (Policy::isStore(building, faction)) Policy::takeFrom(Policy::stock(building), remaining);
        }
        return true;
    }

    // Naprawa: deska z magazynu albo z wolnej deski na połączonej fladze.
    bool spendRepairPlank(int faction, int castle) {
        if (spend(faction, castle, Policy::plankCost())) return true;
        for (auto& flag : flags_) {
            if (!Policy::flagUsable(flag, faction) || Policy::unreservedOnFlag(flag, Policy::kPlanks) <= 0) continue;
            Policy::removeFromFlag(flag, Policy::kPlanks);
            return true;
        }
        return false;
    }

    // Odkłada towar do magazynów; zwraca liczbę przyjętych sztuk.
    int deposit(int faction, int castle, const Resource& goods) {
        int accepted = 0;
        for (int t = 1; t <= Policy::kGoodCount; ++t) {
            int remaining = Policy::amount(goods, t);
            if (validStore(castle, faction) && remaining > 0) {
                remaining -= putInto(buildings_[static_cast<size_t>(castle)], t, remaining);
            }
            for (auto& building : buildings_) {
                if (remaining <= 0) break;
                if (Policy::isStore(building, faction)) remaining -= putInto(building, t, remaining);
            }
            accepted += Policy::amount(goods, t) - remaining;
        }
        return accepted;
    }

private:
    [[nodiscard]] bool validStore(int index, int faction) const {
        return index >= 0 && static_cast<size_t>(index) < buildings_.size() &&
               Policy::isStore(buildings_[static_cast<size_t>(index)], faction);
    }

    // Wkłada do budynku najwyżej tyle towaru, ile zmieści; zwraca, ile przyjął.
    static int putInto(Building& building, int good, int amount) {
        const int room = Policy::capacity(building) - Policy::total(Policy::stock(building));
        const int accepted = std::clamp(room, 0, amount);
        Policy::addAmount(Policy::stock(building), good, accepted);
        return accepted;
    }

    std::span<Building> buildings_;
    std::span<Flag> flags_;
};

} // namespace engine3d
