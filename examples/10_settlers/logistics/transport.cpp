/**
 * transport.cpp - adapter sieci świata do RoadNetwork i odtwarzanie punktów marszu.
 *
 * Jak płyną towary - opis na górze world_roads.cpp (flagi, drogi, magazyny zostają w World).
 */
#include "logistics/transport.h"

#include "world/world_internal.h"

namespace settlers {

// Adapter świata do grafu: zachowuje ID dróg i kolejność sąsiadów (ważną przy remisach).
void Transport::refreshRoadNetwork() const {
    if (networkSnapshotVersion_ == roadGraphVersion_ && networkFlagSlots_ == w_.flags.size()) return;
    RoadNetwork::Graph graph(w_.flags.size());
    for (size_t flag = 0; flag < w_.flags.size(); ++flag) {
        if (!w_.flags[flag].alive) continue;
        for (int roadId : w_.flags[flag].roads) {
            const Road& road = w_.roads[roadId];
            if (!road.alive) continue;
            const int destination = w_.otherEnd(road, static_cast<int>(flag));
            graph[flag].push_back({destination, roadId, road.length});
        }
    }
    roadNetwork_.replaceGraph(std::move(graph));
    networkSnapshotVersion_ = roadGraphVersion_;
    networkFlagSlots_ = w_.flags.size();
}

// Odległości po drogach od flagi do wszystkich innych (Dijkstra z pamięcią; graf dróg odświeżany po zmianie).
const Transport::NetDistances& Transport::networkFrom(int from) const {
    refreshRoadNetwork();
    const bool alive = from >= 0 && static_cast<size_t>(from) < w_.flags.size() && w_.flags[from].alive;
    return roadNetwork_.from(alive ? from : -1);
}

void Transport::networkDistances(int from, std::vector<float>& dist, std::vector<int>& prevRoad) const {
    const auto& result = networkFrom(from);
    dist = result.dist;
    prevRoad = result.prev;
}

// Trasa po drogach: odtwarzamy łańcuch odcinków od celu do startu i sklejamy ich punkty
// (każdy odcinek w kierunku marszu).
bool Transport::networkPath(int from, int to, std::vector<Vec3>& out) const {
    out.clear();
    if (from == to) {
        if (to >= 0) out.push_back(w_.flags[to].pos);
        return to >= 0;
    }
    const NetDistances& net = networkFrom(from);
    const auto& dist = net.dist;
    const auto& prev = net.prev;
    if (to < 0 || to >= static_cast<int>(w_.flags.size()) || dist[to] >= 1e8f) return false;
    std::vector<int> chain;   // odcinki od celu do startu
    for (int cur = to; cur != from;) {
        const int r = prev[cur];
        chain.push_back(r);
        cur = w_.otherEnd(w_.roads[r], cur);
    }
    int at = from;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const Road& r = w_.roads[*it];
        if (r.flagA == at) {
            out.insert(out.end(), r.points.begin(), r.points.end());
        } else {
            out.insert(out.end(), r.points.rbegin(), r.points.rend());
        }
        at = w_.otherEnd(r, at);
    }
    return true;
}


} // namespace settlers
