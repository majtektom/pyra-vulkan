// Skutki zmiany granic: pożar budynków na przejętym terenie, przejęcie dróg i flag, łup dla zdobywcy.
#include "territory/territory.h"

#include "world/world_internal.h"

namespace settlers {

namespace {
// Dopisuje towary z zapasu do listy (tylko prawdziwe towary, bez zbiorczego "dowolna żywność").
void appendGoods(std::vector<CarryType>& out, const Resources& r) {
    for (int t = 1; t <= kGoodTypeCount; ++t) {
        for (int k = 0; k < r.v[t]; ++k) out.push_back(static_cast<CarryType>(t));
    }
}
} // namespace

// Kolejność: pożar budynków (spis łupu z nich), przejęcie dróg i flag poprzedniego właściciela,
// a na końcu łup trafia na flagi zdobywcy - najchętniej na właśnie przejęte. Słupki granic - w present().
void Territory::applyChanges() {
    changed_ = false;
    std::vector<LootPile> loot;
    burnBuildingsOnLostLand(loot);
    takeOverRoadsOnLostLand();
    dropLoot(loot);
    meshDirty_ = true;
}

// Budynki (także w budowie) stojące na terenie, który przejął wróg, płoną - jak w Settlers.
// Ukończone zamki i wieże są chronione: ich własny zasięg zawsze wygrywa tuż przy nich.
// Zdobywca zastaje na miejscu łup: odzysk z kosztu budowy (salvageOf; z placu budowy - z dowiezionych
// materiałów) oraz w całości zapasy budynku (towary wejściowe warsztatu, zapas magazynu, towary z jego flagi).
void Territory::burnBuildingsOnLostLand(std::vector<LootPile>& loot) {
    int burnedPlayer = 0, burnedEnemy = 0;
    for (size_t i = 0; i < w_.buildings.size(); ++i) {
        const Building& b = w_.buildings[i];
        if (!b.alive) continue;
        if (b.constructed && buildingDef(b.type).territoryRadius > 0.0f) continue;
        const int owner = ownerAt(b.pos);
        if (owner < 0 || owner == b.faction) continue;
        (b.faction == kPlayer ? burnedPlayer : burnedEnemy)++;

        LootPile pile{owner, b.door(), {}};
        appendGoods(pile.goods, salvageOf(b.constructed ? buildingDef(b.type).cost : b.delivered));
        if (b.constructed) appendGoods(pile.goods, b.delivered);   // wejścia warsztatu, materiały koszar
        appendGoods(pile.goods, b.stock);                            // zapas magazynu
        // Towary z flagi budynku też idą do łupu: flaga bez dróg zniknie razem z budynkiem.
        if (b.flag >= 0 && w_.flags[b.flag].alive) {
            Flag& bf = w_.flags[b.flag];
            pile.goods.insert(pile.goods.end(), bf.goods.begin(), bf.goods.end());
            bf.goods.clear();
        }
        if (!pile.goods.empty()) loot.push_back(std::move(pile));

        w_.destroyBuilding(static_cast<int>(i), owner);
    }
    if (burnedPlayer > 0) {
        w_.pushMessage("Wróg przejął część terenu - budynki na nim spłonęły (" + std::to_string(burnedPlayer) + ")",
                       MsgKind::Danger);
    }
    if (burnedEnemy > 0) {
        w_.pushMessage("Przejęto teren wroga - jego budynki spłonęły (" + std::to_string(burnedEnemy) + ")", MsgKind::Good);
    }
}

// Flagi na przejętym terenie przechodzą na zdobywcę razem z leżącymi towarami, drogi w całości na jego
// terenie (oba końce i cała trasa) też - zdobywca nie musi budować sieci od nowa. Drogi przecinające nową
// granicę są niszczone. Tragarze i zlecenia poprzedniego właściciela związane z przejętymi flagami są
// przerywane (towar niesiony odkładają na najbliższej własnej fladze).
void Territory::takeOverRoadsOnLostLand() {
    auto& flags = w_.flags;
    std::vector<int> newOwner(flags.size(), -1);
    bool anyTaken = false;
    for (size_t i = 0; i < flags.size(); ++i) {
        const Flag& fl = flags[i];
        if (!fl.alive) continue;
        const int owner = ownerAt(fl.pos);
        if (owner < 0 || owner == fl.faction) continue;
        if (fl.building >= 0 && w_.buildings[fl.building].alive) {
            w_.removeFlag(static_cast<int>(i));   // flaga stojącego budynku: tylko drogi znikają, flaga zostaje
            continue;
        }
        newOwner[i] = owner;
        anyTaken = true;
    }
    for (size_t i = 0; i < w_.roads.size(); ++i) {
        Road& r = w_.roads[i];
        if (!r.alive) continue;
        const int to = newOwner[r.flagA];
        bool whole = to >= 0 && newOwner[r.flagB] == to;   // oba końce przechodzą do tej samej frakcji
        bool lost = false;                                  // część trasy na cudzym terenie
        for (size_t k = 0; k < r.points.size(); k += 3) {
            const int owner = ownerAt(r.points[k]);
            if (owner != to) whole = false;
            if (owner >= 0 && owner != r.faction) lost = true;
        }
        if (whole) {
            r.faction = to;
        } else if (lost || newOwner[r.flagA] >= 0 || newOwner[r.flagB] >= 0) {
            w_.removeRoad(static_cast<int>(i));
        }
    }
    if (!anyTaken) return;

    auto taken = [&](int fl) { return fl >= 0 && fl < static_cast<int>(newOwner.size()) && newOwner[fl] >= 0; };
    // Najpierw zmiana właściciela flag: tragarz z ładunkiem odkłada go już na fladze swojej frakcji.
    for (size_t i = 0; i < flags.size(); ++i) {
        if (newOwner[i] >= 0) w_.transferFlag(static_cast<int>(i), newOwner[i], true);
    }
    for (auto& u : w_.units) {
        if (!u.alive || !World::isCarrierState(u.state)) continue;
        const int src = u.jobOrder >= 0 && w_.orders[u.jobOrder].alive ? static_cast<int>(w_.orders[u.jobOrder].sourceFlag) : -1;
        if (!taken(u.atFlag) && !taken(u.jobFlag) && !taken(src)) continue;
        w_.transport_.releaseCarrierJob(u);
        if (taken(u.atFlag)) u.atFlag = -1;   // czekanie bez flagi = powrót do własnego magazynu
        u.state = UnitState::CarrierWait;
        u.timer = 0.0f;
        u.path.clear();
    }
    for (auto& o : w_.orders) {
        if (o.alive && taken(o.sourceFlag)) w_.releaseOrder(o);   // towar na przejętej fladze należy już do zdobywcy
    }
    w_.transport_.roadGraphChanged();
    w_.markRoadCellsDirty();
    w_.routingDirty_ = true;
}

// Łup trafia na flagi zdobywcy w pobliżu (do kFlagCapacity na flagę): najpierw te połączone z siecią
// dróg, potem najbliższe - zwykle to flagi przejęte razem z drogami wroga. Nowa flaga powstaje dopiero,
// gdy w pobliżu brakuje miejsca. Tragarze zabiorą łup do magazynu po drogach (AI podłącza takie flagi
// sama w connectRoads). Towar, dla którego nie ma miejsca, przepada.
void Territory::dropLoot(const std::vector<LootPile>& loot) {
    if (loot.empty()) return;
    w_.updateRouting();   // aktualne Flag::connected po przejęciu dróg
    int playerGoods = 0;
    for (const auto& pile : loot) {
        size_t next = 0;
        auto fill = [&](int fid) {
            Flag& fl = w_.flags[fid];
            while (next < pile.goods.size() && static_cast<int>(fl.goods.size()) < kFlagCapacity) {
                fl.goods.push_back(pile.goods[next++]);
                if (pile.faction == kPlayer) ++playerGoods;
            }
        };
        std::vector<std::pair<float, int>> nearFlags;   // (ocena, flaga): połączone wcześniej, potem bliższe
        for (size_t i = 0; i < w_.flags.size(); ++i) {
            const Flag& fl = w_.flags[i];
            if (!fl.alive || fl.faction != pile.faction || static_cast<int>(fl.goods.size()) >= kFlagCapacity) continue;
            if (fl.building >= 0 && w_.buildings[fl.building].alive) continue;   // flaga warsztatu - miejsce na jego towary
            const float d = distanceXZ(fl.pos, pile.pos);
            if (d > kLootRadius) continue;
            nearFlags.push_back({d + (fl.connected ? 0.0f : 1000.0f), static_cast<int>(i)});
        }
        std::sort(nearFlags.begin(), nearFlags.end());
        for (const auto& [score, fid] : nearFlags) {
            if (next >= pile.goods.size()) break;
            fill(fid);
        }
        // Brak miejsca na flagach obok: nowe flagi - samo miejsce, potem pierścienie co kFlagMinSpacing.
        if (next < pile.goods.size()) {
            searchRings(pile.pos, 0.0f, 3.0f * kFlagMinSpacing, kFlagMinSpacing, kFlagMinSpacing, [&](const Vec3& p) {
                if (w_.canPlaceFlag(pile.faction, p)) fill(w_.createFlag(pile.faction, p, -1));
                return next >= pile.goods.size();
            });
        }
    }
    if (playerGoods > 0) {
        w_.pushMessage("Łup z przejętego terenu: " + std::to_string(playerGoods) +
                           " towarów na przejętych flagach - tragarze zaniosą je do magazynu, gdy drogi łączą się z naszymi",
                       MsgKind::Good);
    }
}

} // namespace settlers
