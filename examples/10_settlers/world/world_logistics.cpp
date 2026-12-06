// Przepływ towarów: potrzeby warsztatów, flagi, zlecenia i diagnostyka transportu.
#include "world/settlers_world.h"
#include "world/world_internal.h"
#include "rules/stock_ledger.h"

namespace settlers {

// =====================================================================================
// Zlecenia dostaw (magazyn -> plac budowy / koszary)
// =====================================================================================

// Zamawia materiały: każda sztuka (po kCarrierLoad tego samego rodzaju) to osobne zlecenie,
// od razu opłacone z najbliższego magazynu, który ma towar.
void World::orderMaterials(int building, const Resources& r) {
    const int faction = buildings[building].faction;
    for (int t = 1; t < kResourceSlots; ++t) {   // także AnyFood - konkretny rodzaj wybiera fundOrder
        const auto type = static_cast<CarryType>(t);
        int left = resourceOf(r, type);
        while (left > 0) {
            TransportOrder o;
            o.alive = true;
            o.faction = faction;
            o.type = type;
            o.amount = std::min(left, kCarrierLoad);
            o.dest = building;
            left -= o.amount;
            transport_.fundOrder(o);
            // Slot po wykonanym zleceniu (Ref<TransportOrder> tragarza rozpozna, że to już inne zlecenie) albo nowy.
            const int id = freeOrders_.allocate(orders, gameTime);
            o.gen = orders[id].gen;
            orders[id] = o;
        }
    }
    refreshFactionResources();
}

// Warsztat z towarami wejściowymi (kopalnia - żywność, tartak - kłody, huta - ruda i węgiel...) zamawia je
// z magazynów, gdy ma ich (razem z zamówionymi w drodze) mniej niż kInputBuffer. Tragarze dowożą zamówienia.
void World::requestInputs(int id) {
    Building& b = buildings[id];
    if (!b.alive || !b.constructed || !flagConnected(b.flag)) return;
    for (CarryType in : productionDef(b.type).inputs) {
        if (in == CarryType::None) continue;
        int have = in == CarryType::AnyFood ? b.delivered.food() : b.delivered[in];
        for (const auto& o : orders) {
            if (!o.alive || o.dest != id) continue;
            const bool match = in == CarryType::AnyFood ? (o.type == CarryType::AnyFood || isFood(o.type)) : o.type == in;
            if (match) have += o.amount;
        }
        if (have < kInputBuffer) orderMaterials(id, Resources{{in, kInputBuffer - have}});
    }
}

// Towary na fladze minus zarezerwowane (do wzięcia przez nowe zlecenia).
int World::flagAvailableGoods(const Flag& fl) const {
    int reserved = 0;
    for (int r : fl.reserved) reserved += r;
    return static_cast<int>(fl.goods.size()) - reserved;
}

// Towary "w drodze do magazynu": zapasy plus to, co niosą tragarze - do porównania z limitem zapasów.
Resources World::storeBound(int faction) const {
    Resources r = factions[faction].res;
    for (const auto& u : units) {
        if (u.alive && u.faction == faction && isCarrierState(u.state) && u.jobFlag >= 0 && u.carry != CarryType::None) {
            resourceRef(r, u.carry) += u.carryCount;
        }
    }
    return r;
}

// Ile towarów z flagi warto zanieść do magazynu (pomija towary, których zapas osiągnął już limit).
int World::pickupableGoods(const Flag& fl, const Resources& bound) const {
    int n = 0;
    for (int t = 1; t <= kGoodTypeCount; ++t) {
        if (bound.v[t] >= factions[fl.faction].stockLimit[t]) continue;
        n += std::max(0, unreservedGoods(fl, static_cast<CarryType>(t)));
    }
    return n;
}

// Przyczyna czekania towarów: brak drogi, wszystkie magazyny pełne, limit zapasu, albo po prostu brak tragarzy.
World::FlagBlock World::flagBlockReason(int flag) const {
    if (flag < 0 || !flags[flag].alive) return FlagBlock::None;
    const Flag& fl = flags[flag];
    if (!fl.connected) return FlagBlock::NoRoad;
    if (flagAvailableGoods(fl) <= 0) return FlagBlock::None;
    if (pickupableGoods(fl, storeBound(fl.faction)) <= 0) return FlagBlock::StockLimit;
    for (const auto& b : buildings) {
        if (b.faction == fl.faction && storeRoom(b) > 0) return FlagBlock::Carriers;
    }
    return FlagBlock::StorageFull;
}

// =====================================================================================
// Ruch towarów
// =====================================================================================

// Co klatkę: towary na flagach magazynów trafiają do środka (poza zarezerwowanymi przez tragarzy).
// Co kTransportDispatchInterval: zlecenia odbiorców, którzy zniknęli, są anulowane (towar wraca do magazynu),
// nieopłacone zlecenia dostają towar, a wolni tragarze - zlecenia.
void World::updateFlags(float dt) {
    if (routingDirty_) updateRouting();
    bool changed = false;
    for (auto& fl : flags) {
        if (!fl.alive || fl.building < 0 || fl.goods.empty()) continue;
        Building& b = buildings[fl.building];
        if (!b.alive || !b.constructed) continue;
        const int cap = storageCapacity(b.type);
        if (cap <= 0) continue;
        for (int t = 1; t <= kGoodTypeCount; ++t) {
            const auto type = static_cast<CarryType>(t);
            int free = static_cast<int>(std::count(fl.goods.begin(), fl.goods.end(), type)) - fl.reserved[t];
            for (auto it = fl.goods.begin(); it != fl.goods.end() && free > 0 && b.stock.total() < cap;) {
                if (*it == type) {
                    resourceRef(b.stock, type) += 1;
                    it = fl.goods.erase(it);
                    --free;
                    changed = true;
                } else {
                    ++it;
                }
            }
        }
    }
    if (changed) refreshFactionResources();

    transportTimer_ -= dt;
    if (transportTimer_ > 0.0f) return;
    transportTimer_ = kTransportDispatchInterval;
    for (auto& o : orders) {
        if (!o.alive) continue;
        const bool destOk = o.dest >= 0 && buildings[o.dest].alive;
        if (!destOk && !o.picked) {
            // Odbiorca zniknął - opłacony towar wraca do magazynu, z którego go zdjęto (albo zwalniamy rezerwację na fladze).
            transport_.unfundOrder(o);
            if (o.carrier >= 0 && units[o.carrier].alive && units[o.carrier].jobOrder >= 0 &&
                &orders[units[o.carrier].jobOrder] == &o) {
                units[o.carrier].jobOrder = -1;
            }
            releaseOrder(o);
            continue;
        }
        if (o.funded && !o.picked) {
            // Magazyn albo flaga zniszczone razem z towarem - trzeba opłacić od nowa.
            const bool storeOk = o.source >= 0 && buildings[o.source].alive;
            const bool flagOk = o.sourceFlag >= 0 && flags[o.sourceFlag].alive;
            if (!storeOk && !flagOk) {
                o.funded = false;
                o.source = -1;
                o.sourceFlag = -1;
            }
        }
        if (o.funded && !o.picked && o.carrier < 0 && o.dest >= 0) {
            // Źródło przestało być osiągalne (zburzona droga) - cofamy opłatę, zlecenie opłaci się z innego miejsca.
            const int dflag = buildings[o.dest].flag;
            const int src = o.source >= 0 ? buildings[o.source].flag : o.sourceFlag;
            if (src < 0 || dflag < 0 || transport_.networkFrom(dflag).dist[src] >= 1e8f) transport_.unfundOrder(o);
        }
        if (!o.funded && !o.picked) transport_.fundOrder(o);
    }
    refreshFactionResources();
    for (int faction = 0; faction < kFactionCount; ++faction) transport_.assignTransportJobs(faction);
}

// Pracownik odkłada wyrób (ProductionDef::outputCount sztuk) na fladze swojego warsztatu.
bool World::depositAtWorkshopFlag(Unit& u, Building& b) {
    if (u.carry == CarryType::None) return true;
    const bool hasFlag = b.flag >= 0 && b.flag < static_cast<int>(flags.size()) && flags[b.flag].alive;
    const int count = productionDef(b.type).outputCount;
    if (hasFlag && flags[b.flag].goods.size() + static_cast<size_t>(count) <= static_cast<size_t>(kFlagCapacity)) {
        for (int k = 0; k < count; ++k) flags[b.flag].goods.push_back(u.carry);
        b.outputBlocked = false;
        return true;
    }
    // Flaga pełna - produkcja stoi, dopóki tragarz nie odbierze towarów.
    if (!b.outputBlocked && b.faction == kPlayer && messageDue(b.outputMsgTime, kProblemMessageInterval)) {
        const char* why = ": towary czekają na tragarzy - produkcja wstrzymana (dodaj tragarzy: I)";
        switch (hasFlag ? flagBlockReason(b.flag) : FlagBlock::NoRoad) {
        case FlagBlock::NoRoad: why = ": brak drogi do magazynu - produkcja wstrzymana (T - buduj drogę)"; break;
        case FlagBlock::StorageFull: why = ": magazyny pełne - produkcja wstrzymana (zbuduj Magazyn albo obniż limity: I)"; break;
        case FlagBlock::StockLimit: why = nullptr; break;   // limit ustawiony przez gracza - to nie problem
        default: break;
        }
        if (why) pushMessage(std::string(buildingDef(b.type).name) + why, MsgKind::Warning);
    }
    b.outputBlocked = true;
    return false;
}

// =====================================================================================
// Tragarze
// =====================================================================================

int World::carrierTargetOf(int faction) const {
    const FactionState& fs = factions[faction];
    if (!fs.carrierAuto) return fs.carrierTarget;
    // Auto: 2 + po jednym na podłączony warsztat + po jednym na 3 dostawy w kolejce
    //       + po jednym na 4 towary czekające na flagach warsztatów.
    //       (liczymy tylko towary, które da się zanieść - limit zapasu albo pełne magazyny nie wymagają tragarzy)
    int producers = 0, waiting = 0;
    const Resources bound = storeBound(faction);
    for (const auto& b : buildings) {
        if (!b.alive || b.faction != faction || !b.constructed || !producesGoods(b.type) || !buildingLinked(b)) continue;
        if (!b.sleeping) ++producers;   // uśpiony nie potrzebuje obsady, ale jego flagę nadal trzeba opróżnić
        waiting += pickupableGoods(flags[b.flag], bound);
    }
    int pending = 0;
    for (const auto& o : orders) {
        if (o.alive && o.faction == faction && o.carrier < 0) ++pending;
    }
    return std::clamp(2 + producers + pending / 3 + waiting / 4, 2, 80);   // duże osady potrzebują wielu tragarzy
}

// Statystyka transportu frakcji (tragarze: ilu, ilu wolnych, ilu niesie; zlecenia) - do HUD i logu autoplay.
TransportStats World::transportStats(int faction) const {
    TransportStats s;
    s.target = carrierTargetOf(faction);
    for (const auto& u : units) {
        if (!u.alive || u.faction != faction || !isCarrierState(u.state)) continue;
        ++s.carriers;
        if (u.jobFlag >= 0 || u.jobOrder >= 0) ++s.busy;
    }
    for (const auto& fl : flags) {
        if (fl.alive && fl.faction == faction && fl.connected) {
            const Building* b = fl.building >= 0 ? &buildings[fl.building] : nullptr;
            const bool storageFlag = b && b->alive && b->constructed && storageCapacity(b->type) > 0;
            if (!storageFlag) s.goodsWaiting += flagAvailableGoods(fl);
        }
    }
    for (const auto& o : orders) {
        if (!o.alive || o.faction != faction) continue;
        if (!o.funded) ++s.ordersUnfunded;
        else if (o.carrier < 0) ++s.ordersWaiting;
    }
    return s;
}

// Zlecenie skończone: slot wraca do puli (ponowne użycie po kwarantannie).
void World::releaseOrder(TransportOrder& o) {
    if (!o.alive) return;
    o.alive = false;
    freeOrders_.release(static_cast<int>(&o - orders.data()), gameTime);
}

} // namespace settlers
