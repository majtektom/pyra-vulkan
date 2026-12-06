// Adapter gospodarki: księgowanie zasobów i skutki dla świata.
#include "world/settlers_world.h"
#include "world/world_internal.h"
#include "rules/stock_ledger.h"

namespace settlers {

// =====================================================================================
// Magazyny i wydatki
// =====================================================================================

// Surowce frakcji = suma zapasów ukończonych magazynów (zamek, Magazyn).
void World::refreshFactionResources() {
    const StockView ledger(buildings, flags);
    for (int faction = 0; faction < kFactionCount; ++faction) factions[faction].res = ledger.stored(faction);
}

int World::storageCapacityOf(int faction) const {
    return StockView(buildings, flags).capacity(faction);
}

int World::storageUsedOf(int faction) const {
    return StockView(buildings, flags).used(faction);
}

// Płatność: najpierw z zamku, potem z kolejnych magazynów. Zapas, który się zmniejszył, zwalnia
// miejsce w magazynie - routing przeliczamy, bo pełny magazyn mógł znów zacząć przyjmować towary.
bool World::spend(int faction, const Resources& cost) {
    refreshFactionResources();
    if (!StockLedger(buildings, flags).spend(faction, factions[faction].castle, cost)) return false;
    refreshFactionResources();
    routingDirty_ = true;
    return true;
}

// Czy na naprawę są deski: w magazynie albo wolne (niezarezerwowane) na flagach połączonych drogami.
bool World::hasPlanksForRepair(int faction) const {
    return factions[faction].res[CarryType::Planks] > 0 || StockView(buildings, flags).hasFreePlankOnFlags(faction);
}

// Pobiera jedną deskę na naprawę: najpierw z magazynów, potem z wolnych desek na połączonej fladze.
bool World::spendPlankForRepair(int faction) {
    refreshFactionResources();
    if (!StockLedger(buildings, flags).spendRepairPlank(faction, factions[faction].castle)) return false;
    refreshFactionResources();
    routingDirty_ = true;
    return true;
}

// Dodaje surowce do magazynów z wolnym miejscem (zamek pierwszy). Nadmiar przepada.
int World::deposit(int faction, const Resources& r) {
    const int accepted = StockLedger(buildings, flags).deposit(faction, factions[faction].castle, r);
    refreshFactionResources();
    return accepted;
}

// Tryb debug/testy: ustawia zapasy zamku frakcji wprost.
void World::debugSetStock(int faction, const Resources& r) {
    const int castle = factions[faction].castle;
    if (castle >= 0) buildings[castle].stock = r;
    refreshFactionResources();
    routingDirty_ = true;
}

// Towary do wydania: zapasy w magazynach plus niezarezerwowane towary na połączonych flagach (budowa może je wziąć).
Resources World::spendable(int faction) const {
    Resources r = factions[faction].res;
    for (const auto& fl : flags) {
        if (!fl.alive || fl.faction != faction || !fl.connected) continue;
        for (int t = 1; t <= kGoodTypeCount; ++t) {
            const int n = unreservedGoods(fl, static_cast<CarryType>(t));
            r.v[t] += std::max(0, n);
        }
    }
    return r;
}

} // namespace settlers
