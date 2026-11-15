/**
 * ai_planner.cpp - komputerowy przeciwnik (klasa AiPlanner, ai_planner.h).
 *
 * AI gra na tych samych zasadach co gracz (koszty, budowa przez osadników, tragarze, szkolenie) i bez dochodu
 * biernego - poziom trudności to zapasy startowe i tempo fal.
 *
 * Budowa NIE idzie według sztywnej listy. Co 3 sekundy planista (buildNext) czyta stan gospodarki - te same
 * statystyki i ostrzeżenia, które widzi gracz - i stawia to, czego brakuje:
 *   1. sprzątanie: kamieniarz bez skał i drwal bez drzew (i sadzonek) są burzeni - i tak nic nie wydobędą,
 *   2. pilne: Dom przy limicie ludności, Magazyn przy zapełnionych magazynach / zakorkowanych flagach,
 *   3. proporcje warsztatów (tabela kAiRatios): np. 1 tartak obsługuje 4 drwali, 1 leśniczy wystarcza na 3 drwali -
 *      brakujący przetwórca jest stawiany od razu, a nowy dostawca dopiero, gdy przetwórca ma wolne moce,
 *   4. braki towarów: dostawy czekające na towar ("dostawy czekają na") + zapas poniżej celu (deski, kamień,
 *      żywność, broń). Dla brakującego towaru planFor wybiera producenta, schodząc po łańcuchu
 *      (broń -> kuźnia -> żelazo -> huta -> ruda/węgiel -> kopalnie),
 *   5. rozwój: koszary, wieże (gdy brakuje miejsca albo surowców na terytorium).
 * Producenta danego towaru nie dobudowuje się, gdy inny taki sam jest w budowie, jeszcze nic nie wyprodukował
 * albo stoi z pełną flagą (towar jest, tylko nie ma kto go odebrać) - to chroni przed nadprodukcją budynków.
 *
 * Gdy utility armii (liczebność + zwiad/słaby punkt + bezpieczna gospodarka) przekroczy próg,
 * AI wysyła falę ataku na najbliższy znany budynek przeciwnika - bez sztywnego zegara.
 * Drogi AI buduje automatycznie: każdy budynek łączy z najbliższą flagą sieci (autoConnectFlag).
 */
#include "ai_planner.h"

#include "world_internal.h"

namespace settlers {


// Jeden krok AI frakcji f: co 3 s decyzje (budowa, szkolenie), fale ataku.
void AiPlanner::update(int f, float dt) {
    FactionState& fs = w_.factions[f];
    if (fs.defeated) return;

    // Limity zapasu AI (jak gracz w oknie Gospodarka): deski i broń bez limitu zapełniałyby kolejne magazyny.
    if (fs.stockLimit[static_cast<int>(CarryType::Planks)] >= kNoStockLimit) fs.stockLimit[static_cast<int>(CarryType::Planks)] = 40;
    if (fs.stockLimit[static_cast<int>(CarryType::Weapons)] >= kNoStockLimit) fs.stockLimit[static_cast<int>(CarryType::Weapons)] = 40;

    fs.aiThinkTimer -= dt;
    if (fs.aiThinkTimer <= 0.0f) {
        fs.aiThinkTimer = 3.0f;
        eco_[f] = economyOf(f);   // jeden przegląd świata na krok myślenia - dalsze zapytania korzystają z pamięci
        connectRoads(f);
        buildNext(f);
        trainArmy(f);
    }

    scout(f, dt);
    defendTerritory(f, dt);
    launchAttackWave(f, dt);
}

// Pozycja zamku frakcji (albo pozycja startowa, gdy zamku już nie ma).
Vec3 AiPlanner::homeOf(int f) const {
    const FactionState& fs = w_.factions[f];
    return (fs.castle >= 0 && w_.buildings[fs.castle].alive) ? w_.buildings[fs.castle].pos : w_.startPos[f];
}

// Stan gospodarki frakcji widziany przez AI.
bool AiPlanner::knows(int f, const Vec3& p) const {
    return !w_.aiFogOfWar || w_.exploredBy(f, p) || w_.territoryOwnerAt(p) == f;
}

AiPlanner::Economy AiPlanner::economyOf(int f) const {
    Economy e;
    for (size_t i = 0; i < w_.buildings.size(); ++i) {
        const Building& b = w_.buildings[i];
        if (!b.alive) continue;
        if (b.faction != f) {
            if (knows(f, b.pos)) e.knownEnemyBuildings.push_back(static_cast<int>(i));
            continue;
        }
        const size_t t = static_cast<size_t>(b.type);
        e.total[t]++;
        e.own[t].push_back(static_cast<int>(i));
        ++e.buildingCount;
        if (b.constructed && b.outputBlocked && w_.flagBlockReason(b.flag) == World::FlagBlock::StorageFull) ++e.storageBlocked;
        if (!b.constructed) {
            e.inProgress[t]++;
            ++e.underConstruction;
            continue;
        }
        // "Rozgrzewa się": jeszcze nic nie wyprodukował (świeżo postawiony) - nie oceniamy go jeszcze.
        if (producesGoods(b.type) && b.produced == 0) e.warmingUp[t]++;
        if (b.outputBlocked) e.blocked[t]++;
        if (producesGoods(b.type) && b.flag >= 0 && w_.flagAvailableGoods(w_.flags[b.flag]) >= 4) e.backlog[t]++;
        if (b.inputStarved) e.starved[t]++;
    }
    for (const auto& u : w_.units) e.soldiers += (u.alive && u.faction == f && u.type != UnitType::Settler) ? 1 : 0;
    e.have = w_.spendable(f);
    for (const auto& o : w_.orders) {   // dostawy bez pokrycia w towarze = to, czego brakuje odbiorcom
        if (o.alive && o.faction == f && !o.funded) e.waiting[o.type] += o.amount;
    }
    for (const auto& fl : w_.flags) {
        if (fl.alive && fl.faction == f) e.onFlags += static_cast<int>(fl.goods.size());
    }
    // Ludzie: tragarzy mniej niż połowa potrzebnych albo brak jedzenia na nowych osadników (koszt: 3 żywności).
    const TransportStats ts = w_.transportStats(f);
    e.peopleShort = ts.carriers * 2 < ts.target || e.have.food() < 6;
    return e;
}


void AiPlanner::logDecision(int f, const std::string& text) {
    if (w_.aiLog) LOG_INFO("[ai] t={}s {}: {}", static_cast<int>(w_.gameTime), factionName(f), text);
}


} // namespace settlers

namespace settlers {


} // namespace settlers

namespace settlers {


} // namespace settlers

namespace settlers {


} // namespace settlers
