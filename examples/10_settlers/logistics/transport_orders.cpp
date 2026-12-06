// Finansowanie dostaw: wybór źródła i zwrot rezerwacji.
#include "logistics/transport.h"
#include "world/world_internal.h"
#include "rules/stock_ledger.h"

namespace settlers {

// Opłaca zlecenie towarem najbliższym odbiorcy:
//  - z magazynu (zapas zdejmowany od razu),
//  - albo leżącym na fladze (np. deski na fladze tartaku) - towar zostaje na fladze, ale jest zarezerwowany.
// Dzięki flagom budowa i warsztaty dostają towar, nawet gdy magazyny są pełne albo towar przekroczył limit zapasu.
// Flagi mają lekką przewagę (x0,8 odległości) - zabranie towaru z flagi odblokowuje warsztat.
Transport::FundingSource Transport::findFundingSource(const TransportOrder& o) const {
    if (o.dest < 0) return {};   // odbiorca zniknął (zlecenie zaraz zostanie zwolnione)
    const Building& dst = w_.buildings[o.dest];
    const Vec3 at = dst.pos;
    // Dowolna żywność: rodzaj, którego jest najwięcej (count zwraca liczbę dostępnych sztuk danego rodzaju).
    auto pickType = [&](auto count) {
        if (o.type != CarryType::AnyFood) return o.type;
        CarryType best = CarryType::Bread;
        for (CarryType fd : kFoods) {
            if (count(fd) > count(best)) best = fd;
        }
        return best;
    };

    // Tylko źródła osiągalne po drogach od odbiorcy - towaru z magazynu bez drogi nikt nie doniesie,
    // a opłacone zlecenie blokowałoby budowę na zawsze. Odbiorca bez drogi: zlecenie poczeka na drogę.
    if (dst.flag < 0 || !w_.flags[dst.flag].alive || !w_.flags[dst.flag].connected) return {};
    const auto& dist = networkFrom(dst.flag).dist;

    FundingSource best;
    for (size_t i = 0; i < w_.buildings.size(); ++i) {
        const Building& b = w_.buildings[i];
        if (!isStore(b, o.faction)) continue;
        if (b.flag < 0 || dist[b.flag] >= 1e8f) continue;
        const CarryType type = pickType([&](CarryType t) { return b.stock[t]; });
        if (b.stock[type] < o.amount) continue;
        const float d = distanceXZ(b.pos, at);
        if (d < best.score) best = {SourceKind::Storage, static_cast<int>(i), type, d};
    }

    // Flagi: tylko osiągalne drogami z flagi odbiorcy.
    for (size_t i = 0; i < w_.flags.size(); ++i) {
        const Flag& fl = w_.flags[i];
        if (!fl.alive || fl.faction != o.faction || static_cast<int>(i) == dst.flag || fl.goods.empty()) continue;
        auto freeOf = [&](CarryType t) {
            return unreservedGoods(fl, t);
        };
        const CarryType type = pickType(freeOf);
        if (freeOf(type) < o.amount) continue;
        const float d = distanceXZ(fl.pos, at) * 0.8f;
        if (d >= best.score || dist[i] >= 1e8f) continue;
        best = {SourceKind::Flag, static_cast<int>(i), type, d};
    }

    return best;
}

// Zlecenie dostaje źródło towaru (magazyn albo flaga): towar zostaje zarezerwowany, żeby inne zlecenie go nie wzięło.
bool Transport::fundOrder(TransportOrder& order) {
    const FundingSource source = findFundingSource(order);
    if (!source.found()) return false;
    order.type = source.type;   // AnyFood od tej chwili oznacza konkretny rodzaj żywności
    order.funded = true;
    if (source.kind == SourceKind::Flag) {
        w_.flags[source.id].reserved[static_cast<int>(source.type)] += order.amount;
        order.sourceFlag = source.id;
        order.source = -1;
        return true;
    }
    w_.buildings[source.id].stock[source.type] -= order.amount;
    order.source = source.id;
    order.sourceFlag = -1;
    w_.routingDirty_ = true;
    return true;
}

// Cofnięcie rezerwacji nieodebranego towaru (zlecenie anulowane) - wraca do magazynu albo zwalnia miejsce na fladze.
void Transport::unfundOrder(TransportOrder& o) {
    if (o.funded && !o.picked) {
        if (o.source >= 0 && w_.buildings[o.source].alive) {
            resourceRef(w_.buildings[o.source].stock, o.type) += o.amount;
        } else if (o.sourceFlag >= 0 && w_.flags[o.sourceFlag].alive) {
            int& r = w_.flags[o.sourceFlag].reserved[static_cast<int>(o.type)];
            r = std::max(0, r - o.amount);
        }
    }
    o.funded = false;
    o.source = -1;
    o.sourceFlag = -1;
}

} // namespace settlers
