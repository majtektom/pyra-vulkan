#pragma once
/**
 * stock_ledger.h - adapter Osadników do silnikowego księgowania zapasów.
 *
 * Generyczne StockViewT/StockLedgerT są w engine/feature/economy/stock_ledger.h.
 * Tutaj jest tylko polityka: jak czytać Building/Flag/Resources i co znaczy "magazyn".
 */
#include <algorithm>
#include <span>

#include "feature/economy/stock_ledger.h"
#include "rules/settlers_defs.h"
#include "model/world_state.h"

namespace engine3d {
template <class T> class StockViewT;
template <class T> class StockLedgerT;
}

namespace settlers {

// Ile sztuk towaru leży na fladze bez rezerwacji (wolne do wzięcia).
[[nodiscard]] inline int unreservedGoods(const Flag& flag, CarryType good) {
    return static_cast<int>(std::count(flag.goods.begin(), flag.goods.end(), good)) -
           flag.reserved[static_cast<size_t>(good)];
}

// Polityka dla silnikowego StockView/StockLedger: mapuje pojęcia gry na wymagane operacje.
struct StockPolicy {
    using Building = settlers::Building;
    using Flag = settlers::Flag;
    using Resource = settlers::Resources;

    static constexpr int kGoodCount = kGoodTypeCount;
    static constexpr CarryType kPlanks = CarryType::Planks;

    // Czy budynek jest ukończonym magazynem tej frakcji (ma pojemność).
    static bool isStore(const Building& building, int faction) {
        return building.alive && building.constructed && building.faction == faction &&
               storageCapacity(building.type) > 0;
    }
    static int capacity(const Building& building) { return storageCapacity(building.type); }
    static const Resource& stock(const Building& building) { return building.stock; }
    static Resource& stock(Building& building) { return building.stock; }
    static void add(Resource& target, const Resource& source) { target.add(source); }
    static int total(const Resource& r) { return r.total(); }
    static bool canAfford(const Resource& have, const Resource& cost) { return have.canAfford(cost); }
    static int amount(const Resource& r, int index) { return r[static_cast<CarryType>(index)]; }
    static void addAmount(Resource& r, int index, int amount) { r[static_cast<CarryType>(index)] += amount; }

    static Resource plankCost() { return Resources{{CarryType::Planks, 1}}; }

    static bool flagUsable(const Flag& flag, int faction) {
        return flag.alive && flag.faction == faction && flag.connected;
    }
    static int unreservedOnFlag(const Flag& flag, CarryType good) { return unreservedGoods(flag, good); }
    static void removeFromFlag(Flag& flag, CarryType good) {
        flag.goods.erase(std::find(flag.goods.begin(), flag.goods.end(), good));
    }

    // Zabiera koszt z jednego magazynu; resztę (w tym dowolną żywność) zostawia w `remaining`.
    static void takeFrom(Resource& stock, Resource& remaining) {
        for (int t = 1; t <= kGoodTypeCount; ++t) {
            const auto good = static_cast<CarryType>(t);
            const int count = std::min(stock[good], remaining[good]);
            stock[good] -= count;
            remaining[good] -= count;
        }
        while (remaining[CarryType::AnyFood] > 0 && stock.food() > 0) {
            CarryType best = CarryType::Bread;
            for (CarryType food : kFoods) {
                if (stock[food] > stock[best]) best = food;
            }
            --stock[best];
            --remaining[CarryType::AnyFood];
        }
    }
};

// Magazyn frakcji (zamek albo Magazyn): żywy, ukończony, z pojemnością. Jedno miejsce tej reguły dla całej gry.
[[nodiscard]] inline bool isStore(const Building& b, int faction) { return StockPolicy::isStore(b, faction); }

// Ile towarów zmieści się jeszcze w magazynie, licząc te już niesione do niego (Building::incoming).
// 0 = pełny, w budowie albo to nie magazyn.
[[nodiscard]] inline int storeRoom(const Building& b) {
    if (!b.alive || !b.constructed) return 0;
    const int cap = storageCapacity(b.type);
    return cap > 0 ? std::max(0, cap - b.stock.total() - b.incoming) : 0;
}

using StockView = engine3d::StockViewT<StockPolicy>;
using StockLedger = engine3d::StockLedgerT<StockPolicy>;

} // namespace settlers
