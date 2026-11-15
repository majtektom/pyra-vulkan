// Przydział ludzi i ładunków; nie wykonuje automatu marszu.
#include "transport.h"
#include "world_internal.h"
#include "stock_ledger.h"

namespace settlers {

// Nabór tragarzy spośród wolnych osadników (najwyżej limit naraz) albo zwalnianie wolnych, gdy jest ich za dużo.
// Nowy tragarz idzie do flagi zamku i tam czeka na zlecenia.
void Transport::manageCarriers(int f, int limit) {
    const int target = std::min(limit, w_.carrierTargetOf(f));
    int count = 0;
    for (const auto& u : w_.units) {
        if (u.alive && u.faction == f && w_.isCarrierState(u.state)) ++count;
    }
    const int castle = w_.factions[f].castle;
    if (castle < 0 || !w_.buildings[castle].alive) return;
    const int home = w_.buildings[castle].flag;
    if (home < 0 || !w_.flags[home].alive) return;
    // Nowy tragarz czeka przy najbliższej połączonej fladze, a nie zawsze pod zamkiem.
    // Bezczynni osadnicy są rozłożeni po mapie, więc obsługę dostaje najbliższy człowiek.
    auto nearestConnectedFlag = [&](const Vec3& pos) {
        int best = home;
        float bestD = distanceXZ(pos, w_.flags[home].pos);
        for (size_t i = 0; i < w_.flags.size(); ++i) {
            const Flag& fl = w_.flags[i];
            if (!fl.alive || fl.faction != f) continue;
            if (!fl.connected && !fl.castleLinked) continue;
            const float d = distanceXZ(pos, fl.pos);
            if (d < bestD) {
                bestD = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    };
    while (count < target) {
        // Losowy wolny osadnik z całej mapy (reservoir) - nie tylko ten stojący przy zamku.
        int s = -1, idle = 0;
        for (size_t i = 0; i < w_.units.size(); ++i) {
            const Unit& c = w_.units[i];
            if (!c.alive || c.faction != f || c.type != UnitType::Settler || c.state != UnitState::Idle) continue;
            ++idle;
            if (w_.randf(0.0f, static_cast<float>(idle)) < 1.0f) s = static_cast<int>(i);
        }
        if (s < 0) return;
        Unit& u = w_.units[s];
        const int post = nearestConnectedFlag(u.pos);
        u.state = UnitState::GoToRoad;
        u.atFlag = post;
        u.jobFlag = -1;
        u.jobOrder = -1;
        u.jobDest = -1;
        u.carryCount = 0;
        w_.setPath(u, w_.flags[post].pos);
        ++count;
    }
    // Za dużo tragarzy (gracz zmniejszył liczbę) - wolni wracają do zwykłych prac.
    if (limit >= 1000) {
        const int wanted = w_.carrierTargetOf(f);
        for (auto& u : w_.units) {
            if (count <= wanted) break;
            if (u.alive && u.faction == f && u.state == UnitState::CarrierWait) {
                w_.becomeIdleSettler(u);
                --count;
            }
        }
    }
}

// Przydział zleceń: każdy wolny tragarz (czekający przy fladze) bierze najbliższe po drogach zadanie:
//  - odbiór towaru z flagi warsztatu (cel: najbliższy magazyn z miejscem),
//  - dostawę opłaconego zlecenia (z magazynu do odbiorcy).
void Transport::assignTransportJobs(int f) {
    Resources bound = w_.storeBound(f);   // limity zapasu: magazyny + towary już niesione do magazynów
    bool anyStoreRoom = false;
    for (const auto& b : w_.buildings) {
        anyStoreRoom |= b.alive && b.constructed && b.faction == f && storageCapacity(b.type) > 0 &&
                        b.stock.total() + b.incoming < storageCapacity(b.type);
    }
    for (size_t ci = 0; ci < w_.units.size(); ++ci) {
        Unit& u = w_.units[ci];
        if (!u.alive || u.faction != f || u.state != UnitState::CarrierWait) continue;
        if (u.atFlag < 0 || !w_.flags[u.atFlag].alive) continue;
        const auto& dist = networkFrom(u.atFlag).dist;

        // Najlepszy odbiór: blisko, a przy dużej liczbie towarów na fladze - chętniej.
        int bestFlag = -1;
        float bestScore = 1e9f;
        for (size_t i = 0; i < w_.flags.size(); ++i) {
            const Flag& fl = w_.flags[i];
            if (!fl.alive || fl.faction != f || dist[i] >= 1e8f) continue;
            if (fl.building >= 0) {
                const Building& b = w_.buildings[fl.building];
                // Flaga magazynu z wolnym miejscem rozładowuje się sama.
                if (b.alive && b.constructed && storageCapacity(b.type) > 0 && b.stock.total() + b.incoming < storageCapacity(b.type)) continue;
            }
            const int avail = anyStoreRoom ? w_.pickupableGoods(fl, bound) : 0;
            if (avail <= 0) continue;
            const float score = dist[i] - static_cast<float>(avail) * 8.0f;
            if (score < bestScore) {
                bestScore = score;
                bestFlag = static_cast<int>(i);
            }
        }
        // Najlepsza dostawa: odległość do magazynu źródłowego.
        int bestOrder = -1;
        for (size_t i = 0; i < w_.orders.size(); ++i) {
            const TransportOrder& o = w_.orders[i];
            if (!o.alive || o.faction != f || !o.funded || o.carrier >= 0) continue;
            const int src = o.source >= 0 ? w_.buildings[o.source].flag : o.sourceFlag;
            const int dst = w_.buildingOrDead(o.dest).flag;
            if (src < 0 || dst < 0 || dist[src] >= 1e8f) continue;
            if (networkFrom(src).dist[dst] >= 1e8f) continue;   // odbiorca nie ma drogi do magazynu
            const float score = dist[src] - 20.0f;   // dostawy odrobinę ważniejsze (stoją place budowy)
            if (score < bestScore) {
                bestScore = score;
                bestOrder = static_cast<int>(i);
                bestFlag = -1;
            }
        }

        if (bestOrder >= 0) {
            TransportOrder& o = w_.orders[bestOrder];
            o.carrier = static_cast<int>(ci);
            u.jobOrder = bestOrder;
            u.jobFlag = -1;
            u.jobDest = o.dest;
            u.carry = CarryType::None;
            u.carryCount = 0;
            const int src = o.source >= 0 ? w_.buildings[o.source].flag : o.sourceFlag;
            networkPath(u.atFlag, src, u.path);
            u.pathIndex = 0;
            u.atFlag = src;
            u.state = UnitState::GoToRoad;
            continue;
        }
        if (bestFlag < 0) continue;

        // Magazyn docelowy dla odbioru: najbliższy po drogach z wolnym miejscem.
        Flag& fl = w_.flags[bestFlag];
        const auto& d2 = networkFrom(bestFlag).dist;
        int store = -1;
        float storeD = 1e9f;
        for (size_t i = 0; i < w_.buildings.size(); ++i) {
            const Building& b = w_.buildings[i];
            if (!b.alive || !b.constructed || b.faction != f || storageCapacity(b.type) <= 0 || b.flag < 0) continue;
            if (b.stock.total() + b.incoming >= storageCapacity(b.type) || d2[b.flag] >= 1e8f) continue;
            if (d2[b.flag] < storeD) {
                storeD = d2[b.flag];
                store = static_cast<int>(i);
            }
        }
        if (store < 0) continue;   // wszystkie magazyny pełne - towar poczeka
        // Rodzaj towaru: ten, którego najwięcej czeka (niezarezerwowany).
        CarryType type = CarryType::None;
        int bestAvail = 0;
        for (int t = 1; t <= kGoodTypeCount; ++t) {
            if (bound.v[t] >= w_.factions[f].stockLimit[t]) continue;   // limit zapasu osiągnięty - towar zostaje na fladze
            const int avail = unreservedGoods(fl, static_cast<CarryType>(t));
            if (avail > bestAvail) {
                bestAvail = avail;
                type = static_cast<CarryType>(t);
            }
        }
        if (type == CarryType::None) continue;
        const int load = std::min({kCarrierLoad, bestAvail, storageCapacity(w_.buildings[store].type) - w_.buildings[store].stock.total() -
                                                               w_.buildings[store].incoming,
                                   w_.factions[f].stockLimit[static_cast<int>(type)] - bound[type]});
        resourceRef(bound, type) += load;
        fl.reserved[static_cast<int>(type)] += load;
        w_.buildings[store].incoming += load;
        u.jobFlag = bestFlag;
        u.jobOrder = -1;
        u.jobDest = store;
        u.carry = type;          // rodzaj, po który idzie (model postaci pokazuje go dopiero po podniesieniu)
        u.carryCount = load;
        networkPath(u.atFlag, bestFlag, u.path);
        u.pathIndex = 0;
        u.atFlag = bestFlag;
        u.state = UnitState::GoToRoad;
    }
}

} // namespace settlers
