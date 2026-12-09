// Siatka zajętości, A* dróg po komórkach, flagi, podział dróg, sieci (składowe grafu) i trasy po drogach.
#include <algorithm>
#include <cmath>
#include <queue>

#include "world/imp_world.h"

namespace imperium {

// Zapisuje, co leży w komórce (budynek, droga, flaga, poletko, surowiec) i czyj to obiekt.
void World::setOcc(Cell c, Occ o, int id) {
    if (!inMap(c)) return;
    occ_[idx(c)] = o;
    occId_[idx(c)] = o == Free ? -1 : id;
}

// Flaga w komórce (-1 = brak).
int World::flagAt(Cell c) const {
    return inMap(c) && occ_[idx(c)] == OccFlag ? occId_[idx(c)] : -1;
}

// Droga przechodząca przez komórkę (-1 = brak).
int World::roadAt(Cell c) const {
    return inMap(c) && occ_[idx(c)] == OccRoad ? occId_[idx(c)] : -1;
}

// Budynek zajmujący komórkę (-1 = brak).
int World::buildingAt(Cell c) const {
    return inMap(c) && occ_[idx(c)] == OccBuilding ? occId_[idx(c)] : -1;
}

// Czy droga frakcji może przejść przez komórkę: ląd, własny teren, nie w wysokich górach, wolne (cel może być flagą/drogą).
bool World::roadWalkable(Cell c, int faction, Cell goal) const {
    if (!inMap(c) || isWater(c) || ownerAt(c) != faction) return false;
    if (!roadTerrainOk(c)) return false;
    const Occ o = static_cast<Occ>(occ_[idx(c)]);
    if (c == goal) return o == Free || o == OccFlag || o == OccRoad;
    // Przez las da się poprowadzić drogę (drzewa na trasie zostaną wycięte); skały ją blokują.
    if (o == OccNode) return nodes[occId_[idx(c)]].kind == NodeKind::Tree;
    return o == Free;
}

// A* po komórkach (8 kierunków, ukos x1,41, kara za nachylenie). Wynik: komórki od from do to włącznie.
bool World::findRoadPath(Cell from, Cell to, int faction, std::vector<Cell>& out) const {
    out.clear();
    if (!inMap(from) || !inMap(to) || from == to) return false;
    if (!roadWalkable(to, faction, to)) return false;
    // Zakres przeszukiwania ograniczony do prostokąta wokół obu końców (+40 komórek) - szybko i wystarczająco.
    const int pad = 40;
    const int x0 = std::max(0, std::min(from.x, to.x) - pad), z0 = std::max(0, std::min(from.z, to.z) - pad);
    const int x1 = std::min(kMapCells - 1, std::max(from.x, to.x) + pad), z1 = std::min(kMapCells - 1, std::max(from.z, to.z) + pad);
    const int w = x1 - x0 + 1, h = z1 - z0 + 1;
    std::vector<float> g(static_cast<size_t>(w) * h, 1e30f);
    std::vector<int> prev(static_cast<size_t>(w) * h, -1);
    auto local = [&](Cell c) { return (c.z - z0) * w + (c.x - x0); };
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    g[local(from)] = 0.0f;
    open.push({0.0f, local(from)});
    const int dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    while (!open.empty()) {
        const auto [f, li] = open.top();
        open.pop();
        const Cell c{x0 + li % w, z0 + li / w};
        if (c == to) break;
        for (const auto& d : dirs) {
            const Cell nb{c.x + d[0], c.z + d[1]};
            if (nb.x < x0 || nb.z < z0 || nb.x > x1 || nb.z > z1) continue;
            if (!roadWalkable(nb, faction, to)) continue;
            // Ukos nie może przecinać narożnika zajętej komórki (droga nie przechodzi "przez" budynek).
            if (d[0] != 0 && d[1] != 0 &&
                (!roadWalkable({c.x + d[0], c.z}, faction, to) || !roadWalkable({c.x, c.z + d[1]}, faction, to))) continue;
            const bool tree = occ_[idx(nb)] == OccNode;
            const float step = (d[0] != 0 && d[1] != 0 ? 1.414f : 1.0f) * (1.0f + slopeAt(nb) * 2.0f) + (tree ? 1.5f : 0.0f);
            const float ng = g[li] + step;
            const int ni = local(nb);
            if (ng >= g[ni]) continue;
            g[ni] = ng;
            prev[ni] = li;
            const float hx = static_cast<float>(std::abs(nb.x - to.x)), hz = static_cast<float>(std::abs(nb.z - to.z));
            open.push({ng + std::max(hx, hz) + 0.414f * std::min(hx, hz), ni});
        }
    }
    if (prev[local(to)] < 0) return false;
    for (int li = local(to); li >= 0; li = prev[li]) out.push_back({x0 + li % w, z0 + li / w});
    std::reverse(out.begin(), out.end());
    return out.front() == from;
}

// Nowa flaga w komórce (budynek = -1: flaga na drodze).
int World::createFlag(Cell c, int faction, int building) {
    Flag f;
    f.alive = true;
    f.faction = faction;
    f.cell = c;
    f.pos = cellCenter(c);
    f.building = building;
    const int id = static_cast<int>(flags.size());
    flags.push_back(f);
    setOcc(c, OccFlag, id);
    networksDirty_ = true;
    return id;
}

// Odcinek drogi między dwiema flagami po zadanych komórkach (pierwsza i ostatnia to flagi).
int World::createRoad(int flagA, int flagB, const std::vector<Cell>& cells, int faction) {
    Road r;
    r.alive = true;
    r.faction = faction;
    r.flagA = flagA;
    r.flagB = flagB;
    r.cells = cells;
    for (const Cell& c : cells) r.points.push_back(cellCenter(c));
    for (size_t i = 1; i < r.points.size(); ++i) r.length += engine3d::length(r.points[i] - r.points[i - 1]);
    const int id = static_cast<int>(roads.size());
    roads.push_back(r);
    for (size_t i = 1; i + 1 < cells.size(); ++i) {
        // Drzewo na trasie zostaje wycięte (bez drewna - droga to praca ludzi przy budowie, uproszczenie).
        if (occ_[idx(cells[i])] == OccNode) {
            ResourceNode& n = nodes[occId_[idx(cells[i])]];
            if (n.reserved >= 0 && n.reserved < static_cast<int>(people.size())) people[n.reserved].target = -1;
            n.alive = false;
            n.reserved = -1;
        }
        setOcc(cells[i], OccRoad, id);
    }
    flags[flagA].roads.push_back(id);
    flags[flagB].roads.push_back(id);
    networksDirty_ = true;
    ++mapVersion_;
    return id;
}

// Dzieli drogę flagą w komórce `at` (komórka musi leżeć na drodze): powstają dwa odcinki, stary znika.
int World::splitRoad(int roadId, Cell at) {
    Road old = roads[roadId];
    auto it = std::find(old.cells.begin(), old.cells.end(), at);
    if (it == old.cells.end() || it == old.cells.begin() || it + 1 == old.cells.end()) return -1;
    const size_t k = static_cast<size_t>(it - old.cells.begin());
    roads[roadId].alive = false;
    for (int fl : {old.flagA, old.flagB}) {
        auto& list = flags[fl].roads;
        list.erase(std::remove(list.begin(), list.end(), roadId), list.end());
    }
    setOcc(at, Free, -1);
    const int mid = createFlag(at, old.faction, -1);
    std::vector<Cell> a(old.cells.begin(), old.cells.begin() + static_cast<long>(k) + 1);
    std::vector<Cell> b(old.cells.begin() + static_cast<long>(k), old.cells.end());
    const int ra = createRoad(old.flagA, mid, a, old.faction);
    const int rb = createRoad(mid, old.flagB, b, old.faction);
    roads[ra].paved = roads[rb].paved = old.paved;
    return mid;
}

// Flaga gracza/AI w komórce: istniejąca flaga, podział istniejącej drogi albo nowa flaga na wolnym polu.
int World::placeFlag(Cell c, int faction) {
    if (!inMap(c)) return -1;
    const int existing = flagAt(c);
    if (existing >= 0) return flags[existing].faction == faction ? existing : -1;
    const int road = roadAt(c);
    if (road >= 0) return roads[road].faction == faction ? splitRoad(road, c) : -1;
    if (occ_[idx(c)] != Free || isWater(c) || ownerAt(c) != faction || !roadTerrainOk(c)) return -1;
    return createFlag(c, faction, -1);
}

// Podgląd trasy drogi od flagi do komórki (bez budowania).
bool World::previewRoad(int fromFlag, Cell to, int faction, std::vector<Cell>& out) const {
    if (fromFlag < 0 || fromFlag >= static_cast<int>(flags.size()) || !flags[fromFlag].alive) return false;
    return findRoadPath(flags[fromFlag].cell, to, faction, out);
}

// Buduje drogę od flagi do komórki. Koniec: istniejąca flaga, droga (podział flagą) albo nowa flaga.
int World::buildRoad(int fromFlag, Cell to, int faction) {
    std::vector<Cell> cells;
    if (!previewRoad(fromFlag, to, faction, cells) || cells.size() < 2) return -1;
    if (flags[fromFlag].faction != faction) return -1;
    const int endFlag = placeFlag(to, faction);
    if (endFlag < 0 || endFlag == fromFlag) return -1;
    // Droga nie może dublować istniejącego połączenia tych samych flag.
    for (int r : flags[fromFlag].roads) {
        if (roads[r].alive && (roads[r].flagA == endFlag || roads[r].flagB == endFlag)) return -1;
    }
    return createRoad(fromFlag, endFlag, cells, faction);
}

// Łączy flagę z siecią dróg frakcji: najpierw najbliższe flagi (z drogą albo Ratusza), potem najbliższe
// komórki dróg (droga nie może przeciąć innej - kończy się na niej, dzieląc ją flagą).
int World::connectFlag(int flag, int faction) {
    if (flag < 0 || !flags[flag].alive) return -1;
    const Vec3 at = flags[flag].pos;
    const int hallFlag = buildings[factions[faction].townHall].flag;
    std::vector<std::pair<float, Cell>> targets;
    for (size_t i = 0; i < flags.size(); ++i) {
        const Flag& f = flags[i];
        if (!f.alive || f.faction != faction || static_cast<int>(i) == flag) continue;
        if (f.roads.empty() && static_cast<int>(i) != hallFlag) continue;
        targets.push_back({engine3d::distanceXZ(f.pos, at), f.cell});
    }
    for (const Road& r : roads) {
        if (!r.alive || r.faction != faction) continue;
        for (size_t k = 1; k + 1 < r.cells.size(); ++k) {
            const Vec3 p = cellCenter(r.cells[k]);
            targets.push_back({engine3d::distanceXZ(p, at) + 4.0f, r.cells[k]});   // drobna kara: wolimy istniejące flagi
        }
    }
    std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t k = 0; k < targets.size() && k < 8; ++k) {
        const int road = buildRoad(flag, targets[k].second, faction);
        if (road >= 0) return road;
    }
    return -1;
}

// Sprawdza (bez budowania) drogę z komórki do najbliższych flag z drogą / Ratusza albo komórek dróg.
bool World::canConnectCell(Cell cell, int faction) const {
    if (flagAt(cell) >= 0 && !flags[flagAt(cell)].roads.empty()) return true;
    if (roadAt(cell) >= 0) return true;
    const Vec3 at = cellCenter(cell);
    const int hallFlag = buildings[factions[faction].townHall].flag;
    std::vector<std::pair<float, Cell>> targets;
    for (size_t i = 0; i < flags.size(); ++i) {
        const Flag& f = flags[i];
        if (!f.alive || f.faction != faction || f.cell == cell) continue;
        if (f.roads.empty() && static_cast<int>(i) != hallFlag) continue;
        targets.push_back({engine3d::distanceXZ(f.pos, at), f.cell});
    }
    std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Cell> path;
    for (size_t k = 0; k < targets.size() && k < 6; ++k) {
        if (findRoadPath(cell, targets[k].second, faction, path)) return true;
    }
    return false;
}

// Usuwa odcinek drogi (komórki wolne, sieci do przeliczenia). Tragarze w drodze szukają nowej trasy.
void World::removeRoad(int roadId) {
    if (roadId < 0 || roadId >= static_cast<int>(roads.size()) || !roads[roadId].alive) return;
    Road& r = roads[roadId];
    r.alive = false;
    for (size_t i = 1; i + 1 < r.cells.size(); ++i) setOcc(r.cells[i], Free, -1);
    for (int fl : {r.flagA, r.flagB}) {
        auto& list = flags[fl].roads;
        list.erase(std::remove(list.begin(), list.end(), roadId), list.end());
    }
    networksDirty_ = true;
    ++mapVersion_;
}

// Usuwa flagę na drodze (nie flagę budynku) razem z jej drogami; leżące na niej towary wracają do Ratusza.
void World::removeFlag(int flagId) {
    if (flagId < 0 || flagId >= static_cast<int>(flags.size()) || !flags[flagId].alive) return;
    Flag& f = flags[flagId];
    if (f.building >= 0 && buildings[f.building].alive) return;   // flagę budynku usuwa rozbiórka
    for (int r : std::vector<int>(f.roads)) removeRoad(r);
    // Towary z flagi wracają do Ratusza (uproszczenie: bez przenoszenia ich przez tragarzy).
    const int hall = factions[f.faction].townHall;
    for (Good g : f.goods) buildings[hall].stock[g] += 1;
    f.goods.clear();
    f.alive = false;
    setOcc(f.cell, Free, -1);
    networksDirty_ = true;
    ++mapVersion_;
}

// Składowe grafu dróg (sieci) i graf dla RoadNetwork. Wołane leniwie po zmianie dróg.
void World::rebuildNetworks() {
    engine3d::RoadNetwork::Graph graph(flags.size());
    for (size_t i = 0; i < roads.size(); ++i) {
        const Road& r = roads[i];
        if (!r.alive) continue;
        const float len = r.length / (r.paved ? 1.4f : 1.0f);
        graph[static_cast<size_t>(r.flagA)].push_back({r.flagB, static_cast<int>(i), len});
        graph[static_cast<size_t>(r.flagB)].push_back({r.flagA, static_cast<int>(i), len});
    }
    network_.replaceGraph(graph);
    for (Flag& f : flags) f.network = -1;
    int next = 0;
    for (size_t s = 0; s < flags.size(); ++s) {
        if (!flags[s].alive || flags[s].network >= 0) continue;
        std::vector<int> stack{static_cast<int>(s)};
        flags[s].network = next;
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            for (const auto& e : graph[static_cast<size_t>(cur)]) {
                if (flags[e.destination].network < 0) {
                    flags[e.destination].network = next;
                    stack.push_back(e.destination);
                }
            }
        }
        ++next;
    }
    networksDirty_ = false;
}

// Odległości po drogach od flagi (pamięć Dijkstry w RoadNetwork).
const engine3d::RoadNetwork::Distances& World::networkFrom(int flag) const {
    return network_.from(flag);
}

// Trasa po drogach od flagi do flagi: punkty kolejnych odcinków w kolejności marszu. false = brak połączenia.
bool World::networkPath(int fromFlag, int toFlag, std::vector<Vec3>& out) const {
    out.clear();
    if (fromFlag < 0 || toFlag < 0) return false;
    if (fromFlag == toFlag) {
        out.push_back(flags[toFlag].pos);
        return true;
    }
    const auto& d = networkFrom(fromFlag);
    if (!d.reachable(toFlag)) return false;
    std::vector<int> chain;
    for (int node = toFlag; node != fromFlag;) {
        const int r = d.prev[static_cast<size_t>(node)];
        if (r < 0) return false;
        chain.push_back(r);
        node = roads[r].flagA == node ? roads[r].flagB : roads[r].flagA;
    }
    int at = fromFlag;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const Road& r = roads[*it];
        if (r.flagA == at) {
            for (size_t i = 1; i < r.points.size(); ++i) out.push_back(r.points[i]);
            at = r.flagB;
        } else {
            for (size_t i = r.points.size() - 1; i-- > 0;) out.push_back(r.points[i]);
            at = r.flagA;
        }
    }
    return true;
}

// Długość trasy po drogach między flagami (1e9 = brak połączenia).
float World::roadDistance(int fromFlag, int toFlag) const {
    if (fromFlag < 0 || toFlag < 0) return 1e9f;
    const auto& d = networkFrom(fromFlag);
    return d.reachable(toFlag) ? d.dist[static_cast<size_t>(toFlag)] : 1e9f;
}

// Przeliczenie sieci dróg od razu (AI sprawdza długość trasy zaraz po zbudowaniu drogi).
void World::step0Networks() {
    if (networksDirty_) rebuildNetworks();
}

// Najbliższa flaga frakcji w promieniu (w linii prostej), -1 = brak.
int World::nearestFlag(int faction, Vec3 pos, float maxDist) const {
    int best = -1;
    float bestD = maxDist;
    for (size_t i = 0; i < flags.size(); ++i) {
        const Flag& f = flags[i];
        if (!f.alive || f.faction != faction) continue;
        const float d = engine3d::distanceXZ(f.pos, pos);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

} // namespace imperium
