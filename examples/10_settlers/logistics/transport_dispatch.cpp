// Przydział ludzi i ładunków; nie wykonuje automatu marszu.
#include "logistics/transport.h"
#include "world/world_internal.h"
#include "rules/stock_ledger.h"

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

// Przydział zleceń: każdy wolny tragarz (czekający przy fladze) bierze najlepsze po drogach zadanie:
//  - odbiór towaru z flagi (cel: najbliższy magazyn z miejscem),
//  - dostawę opłaconego zlecenia (z magazynu albo flagi do odbiorcy) - przy remisie dostawa wygrywa.
void Transport::assignTransportJobs(int f) {
    Resources bound = w_.storeBound(f);   // limity zapasu: magazyny + towary już niesione do magazynów
    bool anyStoreRoom = false;
    for (const auto& b : w_.buildings) anyStoreRoom |= b.faction == f && storeRoom(b) > 0;

    for (size_t ci = 0; ci < w_.units.size(); ++ci) {
        Unit& u = w_.units[ci];
        if (!u.alive || u.faction != f || u.state != UnitState::CarrierWait) continue;
        if (u.atFlag < 0 || !w_.flags[u.atFlag].alive) continue;
        const auto& dist = networkFrom(u.atFlag).dist;

        const JobChoice pickup = anyStoreRoom ? bestPickup(f, dist, bound) : JobChoice(-1);
        const JobChoice delivery = bestDelivery(f, dist);
        if (delivery.found() && delivery.score < pickup.score) {
            startDelivery(u, static_cast<int>(ci), delivery.value);
        } else if (pickup.found()) {
            startPickup(u, pickup.value, bound);
        }
    }
}

// Najlepszy odbiór: blisko, a przy dużej liczbie towarów na fladze - chętniej.
Transport::JobChoice Transport::bestPickup(int f, const std::vector<float>& dist, const Resources& bound) const {
    JobChoice best(-1);
    for (size_t i = 0; i < w_.flags.size(); ++i) {
        const Flag& fl = w_.flags[i];
        if (!fl.alive || fl.faction != f || dist[i] >= 1e8f) continue;
        // Flaga magazynu z wolnym miejscem rozładowuje się sama.
        if (fl.building >= 0 && storeRoom(w_.buildings[fl.building]) > 0) continue;
        const int avail = w_.pickupableGoods(fl, bound);
        if (avail <= 0) continue;
        best.offer(static_cast<int>(i), dist[i] - static_cast<float>(avail) * 8.0f);
    }
    return best;
}

// Najlepsza dostawa: odległość do źródła towaru; dostawy odrobinę ważniejsze (stoją place budowy).
Transport::JobChoice Transport::bestDelivery(int f, const std::vector<float>& dist) const {
    JobChoice best(-1);
    for (size_t i = 0; i < w_.orders.size(); ++i) {
        const TransportOrder& o = w_.orders[i];
        if (!o.alive || o.faction != f || !o.funded || o.carrier >= 0) continue;
        const int src = orderSourceFlag(o);
        const int dst = w_.buildingOrDead(o.dest).flag;
        if (src < 0 || dst < 0 || dist[src] >= 1e8f) continue;
        if (networkFrom(src).dist[dst] >= 1e8f) continue;   // odbiorca nie ma drogi do źródła
        best.offer(static_cast<int>(i), dist[src] - 20.0f);
    }
    return best;
}

// Flaga, z której tragarz zabiera towar zlecenia: flaga magazynu źródłowego albo flaga z towarem.
int Transport::orderSourceFlag(const TransportOrder& o) const {
    return o.source >= 0 ? static_cast<int>(w_.buildings[o.source].flag) : static_cast<int>(o.sourceFlag);
}

// Tragarz przyjmuje zlecenie: idzie po towar do źródła, potem niesie go do celu.
void Transport::startDelivery(Unit& u, int carrierId, int order) {
    TransportOrder& o = w_.orders[order];
    o.carrier = carrierId;
    u.jobOrder = order;
    u.jobFlag = -1;
    u.jobDest = o.dest;
    u.carry = CarryType::None;
    u.carryCount = 0;
    const int src = orderSourceFlag(o);
    networkPath(u.atFlag, src, u.path);
    u.pathIndex = 0;
    u.atFlag = src;
    u.state = UnitState::GoToRoad;
}

// Odbiór z flagi: magazyn docelowy (najbliższy po drogach z miejscem) i rodzaj towaru (ten, którego
// najwięcej czeka); rezerwuje towar na fladze i miejsce w magazynie. Brak magazynu albo towaru = tragarz czeka.
void Transport::startPickup(Unit& u, int flag, Resources& bound) {
    const int f = u.faction;
    const int store = nearestStoreWithRoom(f, flag);
    if (store < 0) return;   // wszystkie magazyny pełne - towar poczeka
    Flag& fl = w_.flags[flag];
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
    if (type == CarryType::None) return;
    const int load = std::min({kCarrierLoad, bestAvail, storeRoom(w_.buildings[store]),
                               w_.factions[f].stockLimit[static_cast<int>(type)] - bound[type]});
    resourceRef(bound, type) += load;
    fl.reserved[static_cast<int>(type)] += load;
    w_.buildings[store].incoming += load;
    u.jobFlag = flag;
    u.jobOrder = -1;
    u.jobDest = store;
    u.carry = type;          // rodzaj, po który idzie (model postaci pokazuje go dopiero po podniesieniu)
    u.carryCount = load;
    networkPath(u.atFlag, flag, u.path);
    u.pathIndex = 0;
    u.atFlag = flag;
    u.state = UnitState::GoToRoad;
}

// Najbliższy po drogach magazyn frakcji z wolnym miejscem (-1 - brak).
int Transport::nearestStoreWithRoom(int f, int fromFlag) const {
    const auto& d = networkFrom(fromFlag).dist;
    JobChoice best(-1);
    for (size_t i = 0; i < w_.buildings.size(); ++i) {
        const Building& b = w_.buildings[i];
        if (b.faction != f || storeRoom(b) <= 0 || b.flag < 0 || d[b.flag] >= 1e8f) continue;
        best.offer(static_cast<int>(i), d[b.flag]);
    }
    return best.value;
}

} // namespace settlers
