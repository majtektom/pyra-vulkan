// Transport jak w 10_settlers: zlecenia z rezerwacją (opłacone towarem z magazynu albo z flagi), wspólna
// pula tragarzy, tragarz niesie towar całą trasą po drogach od źródła do celu, odbiory wyrobów z flag
// do najbliższego magazynu. Flagi są tylko miejscami odbioru i odkładania.
#include <algorithm>
#include <cmath>
#include <limits>

#include "world/imp_world.h"

namespace imperium {

namespace {
constexpr float kFar = 1e8f;
constexpr int kMaxOrdersPerGood = 6;     // najwięcej sztuk jednego towaru zamówionych naraz do jednego budynku
}

// Czy budynek jest magazynem frakcji (gotowy Ratusz / Skład).
bool World::isStore(const Building& b, int faction) const {
    return b.alive && b.faction == faction && b.constructed && buildingDef(b.type).kind == BuildingKind::Store;
}

// Wolne miejsce w magazynie (pojemność - zapas - towary w drodze).
int World::storeRoom(const Building& b) const {
    if (!b.alive || !b.constructed || buildingDef(b.type).kind != BuildingKind::Store) return 0;
    return std::max(0, buildingDef(b.type).capacity - b.stock.total() - b.storeIncoming);
}

// Towary danego rodzaju na fladze, których nikt jeszcze nie zarezerwował.
int World::unreservedOnFlag(const Flag& f, Good g) const {
    int n = 0;
    for (Good x : f.goods) n += x == g ? 1 : 0;
    return std::max(0, n - f.reserved[gi(g)]);
}

// Zamawia `wanted` sztuk towaru do budynku: zlecenia po 2 sztuki (ostatnie 1). Zwraca liczbę zamówionych sztuk.
int World::requestGoods(int building, Good g, int wanted, OrderPurpose purpose) {
    Building& b = buildings[building];
    wanted = std::min(wanted, kMaxOrdersPerGood - b.incoming[gi(g)]);
    int made = 0;
    while (wanted > 0) {
        Order o;
        o.alive = true;
        o.faction = b.faction;
        o.good = g;
        o.amount = std::min(2, wanted);
        wanted -= o.amount;
        o.purpose = purpose;
        o.dest = building;
        o.created = gameTime;
        int slot = -1;
        for (size_t k = 0; k < orders.size(); ++k) {
            if (!orders[k].alive) {
                slot = static_cast<int>(k);
                break;
            }
        }
        if (slot < 0) {
            slot = static_cast<int>(orders.size());
            orders.push_back(o);
        } else {
            orders[slot] = o;
        }
        b.incoming[gi(g)] += o.amount;
        made += o.amount;
    }
    return made;
}

// Zapotrzebowanie wszystkich budynków frakcji: materiały budowy i ulepszeń, wejścia warsztatów, zapas targów,
// tabliczki do biblioteki, włócznia i jedzenie dla strażnicy.
void World::createOrders(int faction) {
    const int epoch = factions[faction].epoch;
    for (size_t i = 0; i < buildings.size(); ++i) {
        Building& b = buildings[i];
        if (!b.alive || b.faction != faction || !b.enabled) continue;
        if (b.flag < 0 || !flags[b.flag].alive || flags[b.flag].roads.empty()) continue;   // bez drogi nikt nie doniesie
        const BuildingDef& d = buildingDef(b.type);
        const int id = static_cast<int>(i);
        auto need = [&](Good g, int target, GoodCounts& have, OrderPurpose purpose) {
            const int missing = target - have[g] - b.incoming[gi(g)];
            if (missing > 0) requestGoods(id, g, missing, purpose);
        };
        if (!b.constructed) {
            for (int g = 1; g < kGoodCount; ++g) {
                if (d.cost.v[g] > 0) need(static_cast<Good>(g), d.cost.v[g], b.delivered, OrderPurpose::Construction);
            }
            continue;
        }
        if (b.upgrading) {
            const GoodCounts& up = buildingDef(BuildingType::Townhouse).cost;
            const GoodCounts& base = buildingDef(BuildingType::Hut).cost;
            for (int g = 1; g < kGoodCount; ++g) {
                const int extra = std::max(0, up.v[g] - base.v[g]);
                if (extra > 0) need(static_cast<Good>(g), extra, b.delivered, OrderPurpose::Upgrade);
            }
        }
        switch (d.kind) {
        case BuildingKind::Workshop:
        case BuildingKind::SiteProducer:
        case BuildingKind::Service: {
            if (b.workers.empty() && d.workers > 0) break;   // bez załogi nie zamawiamy
            // Limit zapasu wyrobu (np. włócznie): gdy jest go dość, warsztat nie zabiera wspólnych surowców.
            bool enough = false;
            for (const auto& out : d.recipe.outputs) {
                const int cap = goodDef(out.first).stockCap;
                if (cap > 0 && storedGood(faction, out.first) >= cap) enough = true;
            }
            if (enough) break;
            const auto& ins = d.recipe.inputs;
            for (size_t k = 0; k < ins.size(); ++k) {
                Good g = ins[k].first;
                // Receptura zastępcza (kopalnia: chleb albo mięso) - zamawiamy to, czego jest więcej w magazynach.
                if (k < d.recipe.altInputs.size() && storedGood(faction, d.recipe.altInputs[k].first) > storedGood(faction, g)) {
                    g = d.recipe.altInputs[k].first;
                }
                need(g, ins[k].second * 3, b.input, OrderPurpose::Input);
            }
            break;
        }
        case BuildingKind::Market: {
            // Targ trzyma zapas wszystkich towarów potrzeb klas obecnych w tej epoce.
            std::vector<Good> wanted;
            for (int cls = 1; cls <= std::min(epoch, kClassCount); ++cls) {
                for (const GoodNeed& n : classDef(cls).goods) {
                    for (Good g : n.goods) {
                        if (goodDef(g).epoch <= epoch && std::find(wanted.begin(), wanted.end(), g) == wanted.end()) wanted.push_back(g);
                    }
                }
            }
            const int per = std::max(2, d.capacity / std::max<int>(1, static_cast<int>(wanted.size())));
            // Zamawiamy od razu - zlecenie opłaci się też towarem z flagi producenta (ryba prosto od rybaka,
            // bez noszenia przez Ratusz, co podwajało pracę tragarzy).
            for (Good g : wanted) need(g, per, b.input, OrderPurpose::Market);
            break;
        }
        case BuildingKind::Library:
            if (storedGood(faction, Good::Tablet) > 0 || goodsOnFlags(faction) > 0) need(Good::Tablet, 4, b.input, OrderPurpose::Science);
            if (epoch >= 2) need(Good::Book, 4, b.input, OrderPurpose::Science);
            break;
        case BuildingKind::Watchtower:
            if (!b.manned) {
                need(Good::Spear, 1, b.input, OrderPurpose::Input);
                const Good food = storedGood(faction, Good::Meat) > storedGood(faction, Good::Fish) ? Good::Meat : Good::Fish;
                if (b.input[Good::Fish] + b.input[Good::Meat] + b.incoming[gi(Good::Fish)] + b.incoming[gi(Good::Meat)] == 0) {
                    need(food, 1, b.input, OrderPurpose::Input);
                }
            }
            break;
        default: break;
        }
    }
}

// Zlecenie dostaje źródło: najbliższy (w linii prostej) magazyn z towarem albo flaga z wolnym towarem,
// w tej samej sieci dróg co odbiorca. Towar jest zdejmowany z magazynu / rezerwowany na fladze.
bool World::fundOrder(Order& o) {
    const Building& dst = buildings[o.dest];
    if (dst.flag < 0 || !flags[dst.flag].alive) return false;
    const int net = flags[dst.flag].network;
    int bestStore = -1, bestFlag = -1;
    float bestD = std::numeric_limits<float>::max();
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& s = buildings[i];
        if (static_cast<int>(i) == o.dest || !isStore(s, o.faction) || s.stock[o.good] < o.amount || s.flag < 0) continue;
        if (flags[s.flag].network != net) continue;
        const float d = engine3d::distanceXZ(s.pos, dst.pos);
        if (d < bestD) {
            bestD = d;
            bestStore = static_cast<int>(i);
            bestFlag = -1;
        }
    }
    for (size_t i = 0; i < flags.size(); ++i) {
        const Flag& f = flags[i];
        if (!f.alive || f.faction != o.faction || f.network != net || static_cast<int>(i) == dst.flag) continue;
        if (unreservedOnFlag(f, o.good) < o.amount) continue;
        const float d = engine3d::distanceXZ(f.pos, dst.pos) * 0.8f;   // zabranie z flagi odblokowuje warsztat
        if (d < bestD) {
            bestD = d;
            bestFlag = static_cast<int>(i);
            bestStore = -1;
        }
    }
    if (bestStore >= 0) {
        buildings[bestStore].stock[o.good] -= o.amount;
        o.sourceStore = bestStore;
        o.sourceFlag = -1;
    } else if (bestFlag >= 0) {
        flags[bestFlag].reserved[gi(o.good)] += o.amount;
        o.sourceFlag = bestFlag;
        o.sourceStore = -1;
    } else {
        return false;
    }
    o.funded = true;
    return true;
}

// Cofnięcie opłaty nieodebranego towaru: wraca do magazynu albo zwalnia rezerwację na fladze.
void World::unfundOrder(Order& o) {
    if (o.funded && !o.picked) {
        if (o.sourceStore >= 0 && buildings[o.sourceStore].alive) buildings[o.sourceStore].stock[o.good] += o.amount;
        else if (o.sourceStore >= 0) buildings[factions[o.faction].townHall].stock[o.good] += o.amount;
        if (o.sourceFlag >= 0 && flags[o.sourceFlag].alive) {
            int& r = flags[o.sourceFlag].reserved[gi(o.good)];
            r = std::max(0, r - o.amount);
        }
    }
    o.funded = false;
    o.sourceStore = -1;
    o.sourceFlag = -1;
}

// Zamknięcie zlecenia (wykonane albo anulowane): rezerwacje wracają, tragarz zostaje bez zlecenia.
void World::releaseOrder(int id) {
    Order& o = orders[id];
    if (!o.alive) return;
    unfundOrder(o);
    if (o.dest >= 0) {
        int& inc = buildings[o.dest].incoming[gi(o.good)];
        inc = std::max(0, inc - o.amount);
    }
    if (o.carrier >= 0 && people[o.carrier].alive && people[o.carrier].order == id) people[o.carrier].order = -1;
    o.alive = false;
}

// Najbliższy po drogach magazyn z wolnym miejscem (-1 = brak).
int World::nearestStoreWithRoom(int faction, int fromFlag) const {
    const auto& d = networkFrom(fromFlag).dist;
    int best = -1;
    float bestD = kFar;
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (!isStore(b, faction) || storeRoom(b) <= 0 || b.flag < 0) continue;
        const float dist = d[static_cast<size_t>(b.flag)];
        if (dist < bestD) {
            bestD = dist;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Docelowa liczba tragarzy (automatycznie: od liczby flag i czekających zleceń) i nabór / zwalnianie.
void World::manageCarriers(int faction) {
    FactionState& fs = factions[faction];
    int target = fs.carrierTarget;
    if (fs.carrierAuto) {
        int flagCount = 0;
        for (const Flag& f : flags) flagCount += f.alive && f.faction == faction && !f.roads.empty() ? 1 : 0;
        // Tragarze nie mogą zabrać ludzi potrzebnych do budowy i pracy: najwyżej 2/5 mieszkańców klasy 1.
        const int cap = std::max(3, populationOfClass(faction, 1) * 2 / 5);
        target = std::clamp(2 + flagCount / 5 + waitingOrders(faction) / 6, 2, std::min(120, cap));
        fs.carrierTarget = target;
    }
    int count = carrierCount(faction);
    const int free1 = populationOfClass(faction, 1) - employed(faction, 1);
    const Building& hall = buildings[fs.townHall];
    for (int k = 0; count < target && k < std::min(free1, 2); ++k, ++count) {
        const int id = spawnPerson(faction, Role::Carrier, 1, doorOf(hall));
        people[id].state = PersonState::CarrierWait;
        people[id].atFlag = hall.flag;
    }
    if (count > target) {
        for (Person& p : people) {
            if (count <= target) break;
            if (p.alive && p.faction == faction && p.role == Role::Carrier && p.state == PersonState::CarrierWait) {
                p.alive = false;   // wraca do zwykłych mieszkańców
                --count;
            }
        }
    }
}

// Przydział: każdy czekający tragarz bierze najlepsze zadanie w swojej sieci - dostawę opłaconego zlecenia
// (bliskie źródło) albo odbiór towarów z flagi warsztatu do magazynu (dużo towarów = chętniej).
void World::assignCarriers(int faction) {
    // Towary, na które czeka nieopłacone zlecenie, nie idą do magazynu - zlecenie opłaci się nimi prosto z flagi.
    std::array<int, kGoodCount> unfundedDemand{};
    for (const Order& o : orders) {
        if (o.alive && o.faction == faction && !o.funded) unfundedDemand[gi(o.good)] += o.amount;
    }
    for (size_t ci = 0; ci < people.size(); ++ci) {
        Person& p = people[ci];
        if (!p.alive || p.faction != faction || p.role != Role::Carrier || p.state != PersonState::CarrierWait) continue;
        if (p.atFlag < 0 || !flags[p.atFlag].alive) {
            p.atFlag = buildings[factions[faction].townHall].flag;
            setStraightPath(p, flags[p.atFlag].pos);
            p.state = PersonState::CarrierToSource;
            continue;
        }
        const auto& dist = networkFrom(p.atFlag).dist;
        int bestOrder = -1, bestPickup = -1;
        float bestOrderScore = kFar, bestPickupScore = kFar;
        for (size_t i = 0; i < orders.size(); ++i) {
            const Order& o = orders[i];
            if (!o.alive || o.faction != faction || !o.funded || o.carrier >= 0) continue;
            const int src = o.sourceStore >= 0 ? buildings[o.sourceStore].flag : o.sourceFlag;
            if (src < 0 || dist[static_cast<size_t>(src)] >= kFar) continue;
            // Dostawy ważniejsze od odbiorów, a im dłużej czeka zlecenie, tym ważniejsze (place budowy nie mogą
            // stać, gdy tragarze w kółko odnoszą kłody z flagi drwala).
            const float age = gameTime - o.created;
            const float score = dist[static_cast<size_t>(src)] - 20.0f - age * 0.6f -
                                (o.purpose == OrderPurpose::Construction ? 15.0f : 0.0f);
            if (score < bestOrderScore) {
                bestOrderScore = score;
                bestOrder = static_cast<int>(i);
            }
        }
        for (size_t i = 0; i < flags.size(); ++i) {
            const Flag& f = flags[i];
            if (!f.alive || f.faction != faction || f.goods.empty() || dist[i] >= kFar) continue;
            if (f.building >= 0 && isStore(buildings[f.building], faction)) continue;   // flaga magazynu rozładowuje się sama
            int avail = 0;
            for (int g = 1; g < kGoodCount; ++g) {
                if (unfundedDemand[g] == 0) avail += unreservedOnFlag(f, static_cast<Good>(g));
            }
            if (avail <= 0) continue;
            // Pełniejsza flaga chętniej (prawie pełna wstrzymuje warsztat).
            const float score = dist[i] - static_cast<float>(avail) * 4.0f - (avail >= kFlagCapacity - 2 ? 30.0f : 0.0f);
            if (score < bestPickupScore) {
                bestPickupScore = score;
                bestPickup = static_cast<int>(i);
            }
        }
        if (bestOrder >= 0 && bestOrderScore <= bestPickupScore) {
            Order& o = orders[bestOrder];
            o.carrier = static_cast<int>(ci);
            p.order = bestOrder;
            p.pickupFlag = -1;
            const int src = o.sourceStore >= 0 ? buildings[o.sourceStore].flag : o.sourceFlag;
            networkPath(p.atFlag, src, p.path);
            p.pathIndex = 0;
            p.onRoad = true;
            p.atFlag = src;
            p.state = PersonState::CarrierToSource;
        } else if (bestPickup >= 0) {
            const int store = nearestStoreWithRoom(faction, bestPickup);
            if (store < 0) continue;
            Flag& f = flags[bestPickup];
            Good type = Good::None;
            int bestAvail = 0;
            for (int g = 1; g < kGoodCount; ++g) {
                if (unfundedDemand[g] > 0) continue;
                const int a = unreservedOnFlag(f, static_cast<Good>(g));
                if (a > bestAvail) {
                    bestAvail = a;
                    type = static_cast<Good>(g);
                }
            }
            if (type == Good::None) continue;
            // Jak w Osadnikach: z flagi tragarz bierze do 2 sztuk tego samego towaru (jeśli magazyn ma miejsce).
            const int load = std::min({2, bestAvail, storeRoom(buildings[store])});
            f.reserved[gi(type)] += load;
            buildings[store].storeIncoming += load;
            p.order = -1;
            p.pickupFlag = bestPickup;
            p.pickupStore = store;
            p.carry = type;          // rodzaj, po który idzie
            p.carryCount = 0;
            p.pickupLoad = load;
            networkPath(p.atFlag, bestPickup, p.path);
            p.pathIndex = 0;
            p.onRoad = true;
            p.atFlag = bestPickup;
            p.state = PersonState::CarrierToSource;
        }
    }
}

// Tragarz przy źródle: zabiera towar zlecenia (z magazynu - już zdjęty, z flagi - zarezerwowany) albo
// towar do odbioru i rusza do celu po drogach.
void World::carrierArrivedAtSource(Person& p) {
    if (p.order >= 0) {
        Order& o = orders[p.order];
        const Building& dst = buildings[o.dest];
        std::vector<Vec3> route;
        if (!o.alive || !dst.alive || dst.flag < 0 || !networkPath(p.atFlag, dst.flag, route)) {
            if (o.alive) o.carrier = -1;
            finishCarrierJob(p);
            return;
        }
        if (o.sourceFlag >= 0) {
            Flag& src = flags[o.sourceFlag];
            int& r = src.reserved[gi(o.good)];
            r = std::max(0, r - o.amount);
            int present = 0;
            for (Good g : src.goods) present += g == o.good ? 1 : 0;
            if (present < o.amount) {   // towaru zabrakło - zlecenie do ponownego opłacenia
                o.funded = false;
                o.sourceFlag = -1;
                o.carrier = -1;
                finishCarrierJob(p);
                return;
            }
            int taken = 0;
            for (auto it = src.goods.begin(); it != src.goods.end() && taken < o.amount;) {
                if (*it == o.good) {
                    it = src.goods.erase(it);
                    ++taken;
                } else {
                    ++it;
                }
            }
            o.sourceFlag = -1;
        }
        o.picked = true;
        p.carry = o.good;
        p.carryCount = o.amount;
        p.path = std::move(route);
        p.pathIndex = 0;
        p.atFlag = dst.flag;
        p.state = PersonState::CarrierWalk;
        return;
    }
    if (p.pickupFlag >= 0) {
        Flag& f = flags[p.pickupFlag];
        Building& store = buildings[p.pickupStore];
        int& r = f.reserved[gi(p.carry)];
        r = std::max(0, r - p.pickupLoad);
        std::vector<Vec3> route;
        int taken = 0;
        if (store.alive && store.flag >= 0 && networkPath(p.pickupFlag, store.flag, route)) {
            for (auto it = f.goods.begin(); it != f.goods.end() && taken < p.pickupLoad;) {
                if (*it == p.carry) {
                    it = f.goods.erase(it);
                    ++taken;
                } else {
                    ++it;
                }
            }
        }
        store.storeIncoming = std::max(0, store.storeIncoming - (p.pickupLoad - taken));
        if (taken == 0) {
            finishCarrierJob(p);
            return;
        }
        p.pickupLoad = taken;
        p.carryCount = taken;
        p.path = std::move(route);
        p.pathIndex = 0;
        p.atFlag = store.flag;
        p.state = PersonState::CarrierWalk;
        return;
    }
    finishCarrierJob(p);
}

// Dostarczony towar trafia do budynku zgodnie z celem zlecenia.
void World::deliverToBuilding(Building& b, Order& o, int count) {
    switch (o.purpose) {
    case OrderPurpose::Construction:
    case OrderPurpose::Upgrade: b.delivered[o.good] += count; break;
    case OrderPurpose::Input:
    case OrderPurpose::Market: b.input[o.good] += count; break;
    case OrderPurpose::Science:
        addSciencePoints(b.faction, static_cast<float>(count) * (o.good == Good::Book ? kBookPoints : kTabletPoints));
        factions[b.faction].consumedTotal[gi(o.good)] += count;
        break;
    }
}

// Tragarz u celu: towar do magazynu (odbiór) albo do odbiorcy zlecenia (dostawa). Potem czeka przy tej fladze.
void World::carrierArrivedAtTarget(Person& p) {
    if (p.pickupFlag >= 0) {
        Building& store = buildings[p.pickupStore];
        store.storeIncoming = std::max(0, store.storeIncoming - p.pickupLoad);
        if (store.alive) store.stock[p.carry] += p.carryCount;
        else dropCarried(p, p.atFlag);
        p.carryCount = 0;
        finishCarrierJob(p);
        return;
    }
    if (p.order >= 0) {
        Order& o = orders[p.order];
        Building& dst = buildings[o.dest];
        if (o.alive && dst.alive) {
            deliverToBuilding(dst, o, p.carryCount);
            p.carryCount = 0;
            releaseOrder(p.order);
        } else {
            dropCarried(p, p.atFlag);
        }
    } else {
        dropCarried(p, p.atFlag);   // zlecenie anulowane w drodze - towar zostaje na fladze
    }
    finishCarrierJob(p);
}

// Odkłada niesiony towar na flagę (zawsze - flaga może chwilowo mieć więcej niż 8 towarów, nic nie ginie).
void World::dropCarried(Person& p, int flag) {
    if (p.carryCount > 0 && p.carry != Good::None) {
        if (flag >= 0 && flag < static_cast<int>(flags.size()) && flags[flag].alive) {
            for (int k = 0; k < p.carryCount; ++k) flags[flag].goods.push_back(p.carry);
        } else {
            buildings[factions[p.faction].townHall].stock[p.carry] += p.carryCount;
        }
    }
    p.carryCount = 0;
    p.carry = Good::None;
}

// Koniec zadania tragarza: czeka przy fladze, na której stoi.
void World::finishCarrierJob(Person& p) {
    p.order = -1;
    p.pickupFlag = -1;
    p.pickupStore = -1;
    if (p.carryCount == 0) p.carry = Good::None;
    p.state = PersonState::CarrierWait;
    p.path.clear();
    p.pathIndex = 0;
    p.timer = 0.0f;
}

// Tragarz przerywa zadanie (np. zwolniony): rezerwacje wracają, niesiony towar zostaje na najbliższej fladze.
void World::releaseCarrier(Person& p) {
    if (p.state == PersonState::CarrierToSource && p.pickupFlag >= 0) {
        int& r = flags[p.pickupFlag].reserved[gi(p.carry)];
        r = std::max(0, r - p.pickupLoad);
        buildings[p.pickupStore].storeIncoming = std::max(0, buildings[p.pickupStore].storeIncoming - p.pickupLoad);
        p.carry = Good::None;
    }
    if (p.carryCount > 0) {
        if (p.pickupFlag >= 0) buildings[p.pickupStore].storeIncoming = std::max(0, buildings[p.pickupStore].storeIncoming - p.pickupLoad);
        dropCarried(p, nearestFlag(p.faction, p.pos, 1e9f));
    }
    if (p.order >= 0 && orders[p.order].alive) {
        Order& o = orders[p.order];
        o.carrier = -1;
        if (o.picked) {   // towar leży już na fladze - zlecenie trzeba opłacić od nowa
            o.picked = false;
            o.funded = false;
            o.sourceStore = -1;
            o.sourceFlag = -1;
        }
    }
    p.order = -1;
    p.pickupFlag = -1;
    p.pickupStore = -1;
}

// Automat tragarza (jeden krok).
void World::updateCarrier(Person& p, int id) {
    (void)id;
    switch (p.state) {
    case PersonState::CarrierWait:
        return;
    case PersonState::CarrierToSource:
        if (walk(p, kCarrierSpeed)) {
            if (p.order < 0 && p.pickupFlag < 0) finishCarrierJob(p);   // tylko dojście do flagi
            else carrierArrivedAtSource(p);
        }
        return;
    case PersonState::CarrierWalk:
        if (walk(p, kCarrierLoadedSpeed)) carrierArrivedAtTarget(p);
        return;
    default:
        finishCarrierJob(p);
        return;
    }
}

// Transport frakcji w jednym kroku: co sekundę zlecenia i tragarze, w każdym kroku przydział i marsz.
void World::updateTransport(int faction) {
    for (size_t i = 0; i < orders.size(); ++i) {
        Order& o = orders[i];
        if (!o.alive || o.faction != faction) continue;
        if (o.dest < 0 || !buildings[o.dest].alive) {
            releaseOrder(static_cast<int>(i));
            continue;
        }
        if (!o.funded) fundOrder(o);
    }
    assignCarriers(faction);
}

// Liczba tragarzy frakcji.
int World::carrierCount(int faction) const {
    int n = 0;
    for (const Person& p : people) n += p.alive && p.faction == faction && p.role == Role::Carrier ? 1 : 0;
    return n;
}

// Opłacone zlecenia czekające na tragarza (wąskie gardło transportu).
int World::waitingOrders(int faction) const {
    int n = 0;
    for (const Order& o : orders) n += o.alive && o.faction == faction && o.carrier < 0 ? 1 : 0;
    return n;
}

// Wszystkie towary leżące na flagach frakcji.
int World::goodsOnFlags(int faction) const {
    int n = 0;
    for (const Flag& f : flags) n += f.alive && f.faction == faction ? static_cast<int>(f.goods.size()) : 0;
    return n;
}

// Zapas towaru w magazynach frakcji.
int World::storedGood(int faction, Good g) const {
    int n = 0;
    for (const Building& b : buildings) n += isStore(b, faction) ? b.stock[g] : 0;
    return n;
}

} // namespace imperium
