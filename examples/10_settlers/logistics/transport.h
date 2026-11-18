#pragma once

#include "core/arg_min.h"
/**
 * transport.h - koordynator przewozu towarów (klasa Transport).
 *
 *   transport.cpp          - adapter świata do RoadNetwork i odtwarzanie punktów trasy,
 *   transport_orders.cpp   - wybór źródła, finansowanie i zwrot rezerwacji,
 *   transport_dispatch.cpp - nabór ludzi i wybór ich zadań,
 *   transport_carrier.cpp  - automat tragarza i porzucanie zadania.
 * Dane (flagi, drogi, zlecenia, jednostki) należą do World - Transport czyta je i zmienia przez referencję
 * (jest "friend" World). RoadNetwork liczy trasy bez zależności od świata i grafiki.
 */
#include <cstdint>
#include "logistics/road_network.h"
#include <vector>

#include "core/math.h"
#include "rules/settlers_defs.h"

namespace settlers {

using engine3d::Vec3;
class World;
struct Unit;
struct Flag;
struct TransportOrder;

class Transport {
public:
    explicit Transport(World& world) : w_(world) {}

    // --- Trasy po drogach ---
    // Odległości po drogach od flagi - z pamięci podręcznej (Dijkstra liczona raz na flagę startową, dopóki
    // sieć dróg się nie zmieni). Wcześniej przydział zleceń liczył Dijkstrę dla każdego tragarza i zlecenia.
    using NetDistances = RoadNetwork::Distances;
    const NetDistances& networkFrom(int fromFlag) const;
    // Kopia wyniku Dijkstry do tablic (np. dla diagnostyki); korzysta z tego samego cache.
    void networkDistances(int fromFlag, std::vector<float>& dist, std::vector<int>& prevRoad) const;
    // Trasa po drogach od flagi do flagi (punkty dróg w kolejności marszu); false = brak połączenia.
    bool networkPath(int fromFlag, int toFlag, std::vector<Vec3>& out) const;
    // Zmiana flag lub dróg - pamięć odległości do przeliczenia.
    void roadGraphChanged() { ++roadGraphVersion_; }

    // --- Zlecenia ---
    // Opłaca zlecenie towarem z najbliższego magazynu albo leżącym na fladze (false = brak towaru).
    bool fundOrder(TransportOrder& o);
    // Cofa opłatę zlecenia: towar wraca do magazynu / zwalnia rezerwację na fladze.
    void unfundOrder(TransportOrder& o);

    // --- Tragarze ---
    // Nabór wolnych osadników do docelowej liczby tragarzy albo zwalnianie nadmiaru.
    void manageCarriers(int faction, int limit);
    // Automat tragarza (jeden krok symulacji).
    void updateCarrier(Unit& u, int id, float dt);
    // Tragarz przerywa zlecenie: zwalnia rezerwacje, niesiony towar zostawia na fladze.
    void releaseCarrierJob(Unit& u);

    // Przydział zleceń (odbiory i dostawy) wolnym tragarzom.
    void assignTransportJobs(int faction);

private:
    // Wybór źródła jest zapytaniem. Rezerwacja / zdjęcie zapasu następuje
    // dopiero w fundOrder, po porównaniu wszystkich dostępnych źródeł.
    enum class SourceKind { Storage, Flag };
    struct FundingSource {
        SourceKind kind = SourceKind::Storage;
        int id = -1;
        CarryType type = CarryType::None;
        float score = 1e9f;
        [[nodiscard]] bool found() const { return id >= 0; }
    };
    [[nodiscard]] FundingSource findFundingSource(const TransportOrder& order) const;

    // Przydział zadań (assignTransportJobs): najlepsza oferta - najniższa ocena (odległość z poprawkami).
    using JobChoice = engine3d::ArgMin<int>;
    [[nodiscard]] JobChoice bestPickup(int faction, const std::vector<float>& dist, const Resources& bound) const;
    [[nodiscard]] JobChoice bestDelivery(int faction, const std::vector<float>& dist) const;
    [[nodiscard]] int orderSourceFlag(const TransportOrder& order) const;
    [[nodiscard]] int nearestStoreWithRoom(int faction, int fromFlag) const;
    void startDelivery(Unit& u, int carrierId, int order);
    void startPickup(Unit& u, int flag, Resources& bound);

    // Stany automatu tragarza: czeka / idzie bez ładunku / niesie towar.
    void carrierWait(Unit& u, float dt);
    void carrierGoToRoad(Unit& u, float dt);
    void carrierWalk(Unit& u, float dt);
    void carrierPickUpFromFlag(Unit& u);
    void carrierPickUpOrder(Unit& u);
    void finishCarrierJob(Unit& u);
    // Odkłada niesiony towar na fladze (gdy cel zniknął) - inny tragarz zaniesie go do magazynu.
    void dropCarriedGoods(Unit& u, int flag);
    // Zdejmuje z flagi do maxCount sztuk towaru danego typu; zwraca, ile zdjął.
    static int takeGoodsFromFlag(Flag& flag, CarryType type, int maxCount);

    World& w_;
    void refreshRoadNetwork() const;
    mutable RoadNetwork roadNetwork_;
    mutable uint64_t networkSnapshotVersion_ = 0;
    mutable size_t networkFlagSlots_ = 0;
    uint64_t roadGraphVersion_ = 1;
};

} // namespace settlers
