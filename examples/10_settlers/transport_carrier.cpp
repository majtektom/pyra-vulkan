// Automat tragarza i porzucanie zadania wraz ze zwolnieniem rezerwacji.
#include "transport.h"
#include "world_internal.h"

namespace settlers {

// Tragarz przerywa zlecenie (śmierć, zwolnienie, zniknięcie drogi).
void Transport::releaseCarrierJob(Unit& u) {
    if (u.state == UnitState::GoToRoad && u.jobFlag >= 0) {
        // Szedł po towar: zwalnia rezerwację na fladze i miejsce w magazynie.
        if (w_.flags[u.jobFlag].alive && u.carry != CarryType::None) {
            int& r = w_.flags[u.jobFlag].reserved[static_cast<int>(u.carry)];
            r = std::max(0, r - u.carryCount);
        }
        if (u.jobDest >= 0) w_.buildings[u.jobDest].incoming = std::max(0, w_.buildings[u.jobDest].incoming - u.carryCount);
    } else if (u.state == UnitState::CarrierWalk) {
        // Niesie towar: zostawia go na najbliższej fladze; inny tragarz zaniesie go do magazynu.
        if (u.jobFlag >= 0 && u.jobDest >= 0) w_.buildings[u.jobDest].incoming = std::max(0, w_.buildings[u.jobDest].incoming - u.carryCount);
        int near = u.atFlag;
        float best = 1e9f;
        for (size_t i = 0; i < w_.flags.size(); ++i) {
            if (!w_.flags[i].alive || w_.flags[i].faction != u.faction) continue;
            const float d = distanceXZ(w_.flags[i].pos, u.pos);
            if (d < best) {
                best = d;
                near = static_cast<int>(i);
            }
        }
        dropCarriedGoods(u, near);
    }
    if (u.jobOrder >= 0 && u.jobOrder < static_cast<int>(w_.orders.size())) {
        TransportOrder& o = w_.orders[u.jobOrder];
        if (o.alive && o.carrier >= 0 && &w_.units[o.carrier] == &u) {
            o.carrier = -1;
            if (o.picked) {
                o.picked = false;   // towar leży na fladze - zlecenie trzeba opłacić od nowa
                o.funded = false;
                o.source = -1;
                o.sourceFlag = -1;
            }
        }
    }
    u.jobFlag = -1;
    u.jobOrder = -1;
    u.jobDest = -1;
    u.carry = CarryType::None;
    u.carryCount = 0;
}

void Transport::dropCarriedGoods(Unit& u, int flag) {
    if (u.carryCount > 0 && u.carry != CarryType::None && flag >= 0 && flag < static_cast<int>(w_.flags.size()) && w_.flags[flag].alive) {
        for (int k = 0; k < u.carryCount; ++k) w_.flags[flag].goods.push_back(u.carry);
    }
    u.carry = CarryType::None;
    u.carryCount = 0;
}

// Tragarz:
//   GoToRoad    - idzie bez ładunku: do flagi warsztatu (odbiór), do magazynu (dostawa) albo wraca do magazynu,
//   CarrierWalk - niesie towar do celu,
//   CarrierWait - czeka przy fladze na zlecenie (gdy stoi nie przy magazynie - po chwili wraca do najbliższego).
void Transport::updateCarrier(Unit& u, int id, float dt) {
    (void)id;
    // Tylko idący tragarz przeciska się przez tłum. Czekający przy fladze muszą się rozpychać
    // (separateUnits), inaczej wszyscy stoją w jednym punkcie i wyglądają jak jeden znikający model.
    if (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWalk) {
        w_.crowd().passThrough(u, 0.2f);
    }
    if (u.atFlag >= 0 && !w_.flags[u.atFlag].alive) u.atFlag = -1;
    switch (u.state) {
    case UnitState::CarrierWait: carrierWait(u, dt); return;
    case UnitState::GoToRoad: carrierGoToRoad(u, dt); return;
    case UnitState::CarrierWalk: carrierWalk(u, dt); return;
    default: finishCarrierJob(u); return;
    }
}

// Koniec zlecenia (wykonanego albo porzuconego): tragarz bez ładunku czeka przy fladze.
void Transport::finishCarrierJob(Unit& u) {
    u.jobFlag = -1;
    u.jobOrder = -1;
    u.jobDest = -1;
    u.carry = CarryType::None;
    u.carryCount = 0;
    u.state = UnitState::CarrierWait;
    u.timer = 0.0f;
    w_.crowd().stopPassingThrough(u);   // po dojściu może się rozepchnąć od innych czekających
    u.path.clear();
}

// Zdejmuje z flagi do maxCount sztuk towaru danego typu; zwraca, ile zdjął.
int Transport::takeGoodsFromFlag(Flag& flag, CarryType type, int maxCount) {
    int taken = 0;
    for (auto it = flag.goods.begin(); it != flag.goods.end() && taken < maxCount;) {
        if (*it == type) {
            it = flag.goods.erase(it);
            ++taken;
        } else {
            ++it;
        }
    }
    return taken;
}

// Czekanie: gdy tragarz nie stoi przy magazynie (albo jego flaga zniknęła), po 3 s wraca do najbliższego magazynu
// (najbliższego po drogach; bez połączenia - w linii prostej).
void Transport::carrierWait(Unit& u, float dt) {
    u.timer += dt;
    // Czekamy lokalnie przy fladze (rozłożeni po mapie), o ile jest w sieci dróg.
    const bool validFlag = u.atFlag >= 0 && w_.flags[u.atFlag].alive && w_.flags[u.atFlag].faction == u.faction &&
                           (w_.flags[u.atFlag].connected || w_.flags[u.atFlag].castleLinked);
    if (validFlag || u.timer <= 3.0f) return;

    int best = -1;
    float bestD = 1e9f;
    const auto& dist = networkFrom(u.atFlag).dist;   // atFlag = -1: wszystkie "bez połączenia"
    for (const auto& b : w_.buildings) {
        if (!b.alive || !b.constructed || b.faction != u.faction || storageCapacity(b.type) <= 0 || b.flag < 0) continue;
        if (!w_.flags[b.flag].connected && !w_.flags[b.flag].castleLinked) continue;
        const float d = u.atFlag >= 0 && dist[b.flag] < 1e8f ? dist[b.flag] : 5000.0f + distanceXZ(u.pos, w_.flags[b.flag].pos);
        if (d < bestD) {
            bestD = d;
            best = b.flag;
        }
    }
    if (best >= 0) {
        if (u.atFlag < 0 || !networkPath(u.atFlag, best, u.path)) w_.setPath(u, w_.flags[best].pos);
        u.pathIndex = 0;
        u.atFlag = best;
        u.state = UnitState::GoToRoad;
    }
    u.timer = 0.0f;
}

// Marsz bez ładunku. Na miejscu: odbiór z flagi warsztatu, odbiór dostawy z magazynu albo koniec powrotu.
void Transport::carrierGoToRoad(Unit& u, float dt) {
    if (!w_.pathFinished(u)) {
        w_.followPath(u, dt, 0.3f);
        return;
    }
    if (u.atFlag < 0) {
        finishCarrierJob(u);
        return;
    }
    if (distanceXZ(u.pos, w_.flags[u.atFlag].pos) > 2.5f) {
        u.stuckTimer += dt;
        if (u.stuckTimer > 6.0f) {   // nie da się dojść - porzuca zlecenie
            u.stuckTimer = 0.0f;
            releaseCarrierJob(u);
            finishCarrierJob(u);
            return;
        }
        w_.setPath(u, w_.flags[u.atFlag].pos);
        return;
    }
    u.stuckTimer = 0.0f;
    if (u.jobFlag >= 0) carrierPickUpFromFlag(u);
    else if (u.jobOrder >= 0) carrierPickUpOrder(u);
    else finishCarrierJob(u);   // powrót do magazynu zakończony
}

// Odbiór z flagi warsztatu: zabiera zarezerwowane towary i niesie je do magazynu jobDest.
void Transport::carrierPickUpFromFlag(Unit& u) {
    Flag& fl = w_.flags[u.jobFlag];
    int& reserved = fl.reserved[static_cast<int>(u.carry)];
    reserved = std::max(0, reserved - u.carryCount);
    const int taken = takeGoodsFromFlag(fl, u.carry, u.carryCount);

    Building& store = w_.buildingOrDead(u.jobDest);   // magazyn mógł zniknąć w trakcie marszu
    store.incoming = std::max(0, store.incoming - (u.carryCount - taken));
    u.carryCount = taken;
    if (taken == 0 || !store.alive || store.flag < 0 || !networkPath(u.jobFlag, store.flag, u.path)) {
        if (taken > 0) dropCarriedGoods(u, u.jobFlag);
        store.incoming = std::max(0, store.incoming - taken);
        finishCarrierJob(u);
        return;
    }
    u.pathIndex = 0;
    u.atFlag = store.flag;
    u.state = UnitState::CarrierWalk;
}

// Dostawa: zabiera opłacony towar (z magazynu albo zarezerwowany na fladze) i niesie go do odbiorcy.
void Transport::carrierPickUpOrder(Unit& u) {
    TransportOrder& o = w_.orders[u.jobOrder];
    if (!o.alive || !o.funded || o.dest < 0 || !w_.buildings[o.dest].alive || w_.buildings[o.dest].flag < 0 ||
        !networkPath(u.atFlag, w_.buildings[o.dest].flag, u.path)) {
        if (o.alive) o.carrier = -1;
        finishCarrierJob(u);
        return;
    }
    if (o.sourceFlag >= 0) {
        // Towar z flagi: zdejmujemy zarezerwowane sztuki.
        Flag& src = w_.flags[o.sourceFlag];
        int& reserved = src.reserved[static_cast<int>(o.type)];
        reserved = std::max(0, reserved - o.amount);
        const int taken = takeGoodsFromFlag(src, o.type, o.amount);
        if (taken < o.amount) {   // towaru zabrakło (nie powinno się zdarzyć) - odkładamy i opłacamy od nowa
            for (int k = 0; k < taken; ++k) src.goods.push_back(o.type);
            o.funded = false;
            o.sourceFlag = -1;
            o.carrier = -1;
            finishCarrierJob(u);
            return;
        }
        o.sourceFlag = -1;
    }
    o.picked = true;
    u.carry = o.type;
    u.carryCount = o.amount;
    u.pathIndex = 0;
    u.atFlag = w_.buildingOrDead(o.dest).flag;   // -1 = odbiorca zniknął (obsłużone w carrierWalk)
    u.state = UnitState::CarrierWalk;
}

// Marsz z ładunkiem. Na miejscu towar trafia do magazynu (nadmiar zostaje na jego fladze) albo do odbiorcy.
void Transport::carrierWalk(Unit& u, float dt) {
    if (!w_.pathFinished(u)) {
        w_.followPath(u, dt, 0.3f);
        return;
    }
    if (u.atFlag < 0) {   // flaga celu zniknęła po drodze
        releaseCarrierJob(u);
        finishCarrierJob(u);
        return;
    }
    if (u.jobFlag >= 0) {
        Building& store = w_.buildingOrDead(u.jobDest);   // zniszczony magazyn - towar zostaje na fladze
        store.incoming = std::max(0, store.incoming - u.carryCount);
        if (store.alive && store.constructed) {
            const int stored = std::max(0, std::min(u.carryCount, storageCapacity(store.type) - store.stock.total()));
            resourceRef(store.stock, u.carry) += stored;
            u.carryCount -= stored;
            w_.refreshFactionResources();
        }
        dropCarriedGoods(u, u.atFlag);
        if (u.faction == kPlayer) w_.emitSound("deliver", u.pos, 0.25f);
    } else if (u.jobOrder >= 0) {
        TransportOrder& o = w_.orders[u.jobOrder];
        Building* dest = (o.dest >= 0 && w_.buildings[o.dest].alive) ? &w_.buildings[o.dest] : nullptr;
        if (dest) {
            resourceRef(dest->delivered, u.carry) += u.carryCount;
            u.carryCount = 0;
        } else {
            dropCarriedGoods(u, u.atFlag);   // odbiorca zniknął - towar wróci do magazynu
        }
        w_.releaseOrder(o);
    }
    finishCarrierJob(u);
}

} // namespace settlers
