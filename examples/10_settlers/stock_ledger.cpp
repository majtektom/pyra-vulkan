#include "stock_ledger.h"

#include <algorithm>

namespace settlers {

int unreservedGoods(const Flag& flag, CarryType good) {
    return static_cast<int>(std::count(flag.goods.begin(), flag.goods.end(), good)) - flag.reserved[static_cast<size_t>(good)];
}

namespace {
bool isStore(const Building& building, int faction) {
    return building.alive && building.constructed && building.faction == faction && storageCapacity(building.type) > 0;
}

} // namespace

bool StockLedger::validCastle(int castle, int faction) const {
    return castle >= 0 && static_cast<size_t>(castle) < buildings_.size() && isStore(buildings_[castle], faction);
}

Resources StockView::stored(int faction) const {
    Resources result;
    for (const auto& building : buildings_) {
        if (isStore(building, faction)) result.add(building.stock);
    }
    return result;
}

int StockView::capacity(int faction) const {
    int result = 0;
    for (const auto& building : buildings_) {
        if (isStore(building, faction)) result += storageCapacity(building.type);
    }
    return result;
}

int StockView::used(int faction) const { return stored(faction).total(); }

void StockLedger::takeFrom(Resources& stock, Resources& remaining) {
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

bool StockLedger::spend(int faction, int castle, const Resources& cost) {
    if (!view().stored(faction).canAfford(cost)) return false;
    Resources remaining = cost;
    if (validCastle(castle, faction)) takeFrom(buildings_[castle].stock, remaining);
    for (auto& building : buildings_) {
        if (remaining.total() <= 0) break;
        if (isStore(building, faction)) takeFrom(building.stock, remaining);
    }
    return true;
}

bool StockView::hasFreePlankOnFlags(int faction) const {
    for (const Flag& flag : flags_) {
        if (flag.alive && flag.faction == faction && flag.connected && unreservedGoods(flag, CarryType::Planks) > 0) return true;
    }
    return false;
}

bool StockLedger::spendRepairPlank(int faction, int castle) {
    if (spend(faction, castle, Resources{{CarryType::Planks, 1}})) return true;
    for (Flag& flag : flags_) {
        if (!flag.alive || flag.faction != faction || !flag.connected || unreservedGoods(flag, CarryType::Planks) <= 0) continue;
        flag.goods.erase(std::find(flag.goods.begin(), flag.goods.end(), CarryType::Planks));
        return true;
    }
    return false;
}

int StockLedger::putInto(Building& building, CarryType good, int amount) {
    const int room = storageCapacity(building.type) - building.stock.total();
    const int accepted = std::clamp(room, 0, amount);
    building.stock[good] += accepted;
    return accepted;
}

int StockLedger::deposit(int faction, int castle, const Resources& goods) {
    int accepted = 0;
    for (int t = 1; t <= kGoodTypeCount; ++t) {
        const auto good = static_cast<CarryType>(t);
        int remaining = goods[good];
        if (validCastle(castle, faction)) remaining -= putInto(buildings_[castle], good, remaining);
        for (auto& building : buildings_) {
            if (remaining <= 0) break;
            if (isStore(building, faction)) remaining -= putInto(building, good, remaining);
        }
        accepted += goods[good] - remaining;
    }
    return accepted;
}
} // namespace settlers
