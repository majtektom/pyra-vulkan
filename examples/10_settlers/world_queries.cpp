/**
 * world_queries.cpp - pytania o stan świata (funkcje niczego nie zmieniają).
 *
 * Wskazywanie myszą (pick...), sprawdzanie, czy można postawić budynek (canPlace),
 * terytorium, wyszukiwanie najbliższego surowca / wolnego osadnika / wroga, opis jednostki dla debugu.
 */
#include "world_internal.h"

namespace settlers {

// Wyrównuje punkt do siatki nawigacji (4 jednostki), żeby obrys budynku pokrywał się z komórkami.
Vec3 World::snapToGrid(const Vec3& p) const {
    Vec3 r = p;
    r.x = std::round(p.x / kNavCell) * kNavCell;
    r.z = std::round(p.z / kNavCell) * kNavCell;
    r.y = heightAt(r.x, r.z);
    return r;
}

// Punkt terenu trafiony promieniem; pod wodą zwracamy punkt na powierzchni wody.
bool World::pickGround(const Ray& ray, Vec3& outHit) const {
    if (terrain_ && terrain_->raycast(ray, 5000.0f, outHit)) {
        if (outHit.y < kWaterLevel) {
            Vec3 water;
            if (rayPlaneY(ray, kWaterLevel, water)) outHit = water;
        }
        return true;
    }
    return rayPlaneY(ray, kWaterLevel, outHit);
}

// Jednostka trafiona promieniem (test ze sferą wokół postaci); wybiera najbliższą kamerze.
int World::pickUnit(const Ray& ray) const {
    int best = -1;
    float bestT = std::numeric_limits<float>::max();
    for (size_t i = 0; i < units.size(); ++i) {
        const Unit& u = units[i];
        if (!u.alive || u.state == UnitState::Garrison) continue;
        if (u.faction != kPlayer && !visibleToPlayer(u.pos)) continue;   // mgła wojny
        const UnitDef& def = unitDef(u.type);
        float t;
        if (raySphere(ray, add(u.pos, {0.0f, def.height * 0.5f, 0.0f}), std::max(3.2f, def.radius * 1.5f), t) && t < bestT) {
            bestT = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Budynek trafiony promieniem (przybliżenie budynku sferą).
int World::pickBuilding(const Ray& ray) const {
    int best = -1;
    float bestT = std::numeric_limits<float>::max();
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (!b.alive) continue;
        if (b.faction != kPlayer && !exploredByPlayer(b.pos)) continue;   // mgła wojny
        const BuildingDef& def = buildingDef(b.type);
        float t;
        const float h = def.height * (b.constructed ? 0.4f : 0.15f);
        if (raySphere(ray, add(b.pos, {0.0f, h, 0.0f}), def.halfSize * 1.05f, t) && t < bestT) {
            bestT = t;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Właściciel terenu: spośród ukończonych zamków i wież, w których zasięgu leży punkt, wygrywa ten,
// w którego zasięgu punkt leży najgłębiej (największe "promień - odległość"). Granica dwóch frakcji
// wypada więc w środku pasa, gdzie ich zasięgi się nakładają - nie ma ziemi wspólnej ani niczyjej.
// Dokładnie: spośród źródeł terytorium (zamki, wieże) wygrywa najgłębsze.
int World::territoryOwnerExact(const Vec3& p) const {
    int owner = -1;
    float bestDepth = 0.0f;
    for (const auto& s : territorySources_) {
        const float depth = s.radius - distanceXZ(p, s.pos);
        if (depth > bestDepth) {
            bestDepth = depth;
            owner = s.faction;
        }
    }
    return owner;
}

// Lista źródeł (tylko budynki wojskowe - kilkanaście zamiast setek budynków) i mapa właścicieli komórek.
void World::rebuildTerritoryGrid() const {
    territoryGridDirty_ = false;
    territorySources_.clear();
    for (const auto& b : buildings) {
        if (!b.alive || !b.constructed) continue;
        const float r = buildingDef(b.type).territoryRadius;
        if (r > 0.0f) territorySources_.push_back({b.pos, r, b.faction});
    }
    const float cell = 2.0f * kWorldHalf / static_cast<float>(kFowSize);
    territoryGrid_.assign(static_cast<size_t>(kFowSize) * kFowSize, -1);
    for (int z = 0; z < kFowSize; ++z) {
        for (int x = 0; x < kFowSize; ++x) {
            const Vec3 c{-kWorldHalf + (static_cast<float>(x) + 0.5f) * cell, 0.0f, -kWorldHalf + (static_cast<float>(z) + 0.5f) * cell};
            territoryGrid_[static_cast<size_t>(z) * kFowSize + x] = static_cast<int8_t>(territoryOwnerExact(c));
        }
    }
}

int World::territoryOwnerAt(const Vec3& p) const {
    if (territoryGridDirty_) rebuildTerritoryGrid();
    const float cell = 2.0f * kWorldHalf / static_cast<float>(kFowSize);
    const int x = static_cast<int>((p.x + kWorldHalf) / cell), z = static_cast<int>((p.z + kWorldHalf) / cell);
    if (x < 1 || z < 1 || x >= kFowSize - 1 || z >= kFowSize - 1) return territoryOwnerExact(p);
    const size_t i = static_cast<size_t>(z) * kFowSize + x;
    const int8_t o = territoryGrid_[i];
    // Komórka wewnątrz jednolitego obszaru (sąsiedzi mają tego samego właściciela) - wynik z mapy;
    // przy granicy - dokładne liczenie (granica przecina komórkę).
    if (territoryGrid_[i - 1] == o && territoryGrid_[i + 1] == o && territoryGrid_[i - kFowSize] == o &&
        territoryGrid_[i + kFowSize] == o) {
        return o;
    }
    return territoryOwnerExact(p);
}

// Czy punkt leży na terytorium frakcji. Margines sprawdzamy próbkami na dwóch okręgach wokół punktu:
// margin > 0 - cały krąg musi należeć do frakcji, margin < 0 - wystarczy dowolny jego fragment.
bool World::isInTerritory(int faction, const Vec3& p, float margin) const {
    bool any = territoryOwnerAt(p) == faction;
    bool all = any;
    const float m = std::abs(margin);
    if (m > 0.0f) {
        for (int ring = 1; ring <= 2; ++ring) {
            const float rr = m * static_cast<float>(ring) * 0.5f;
            for (int k = 0; k < 8; ++k) {
                const float a = static_cast<float>(k) * PI * 0.25f + static_cast<float>(ring) * 0.39f;
                const bool o = territoryOwnerAt({p.x + std::cos(a) * rr, 0.0f, p.z + std::sin(a) * rr}) == faction;
                any = any || o;
                all = all && o;
            }
        }
    }
    return margin >= 0.0f ? all : any;
}

// Czy obrys budynku (z marginesem 2) leży na samych wolnych komórkach nawigacji.
bool World::buildingAreaFree(BuildingType type, const Vec3& pos) const {
    const float h = buildingDef(type).halfSize + 2.0f;
    return nav_.isAreaFree(pos.x - h, pos.z - h, pos.x + h, pos.z + h);
}

// Sprawdza po kolei wszystkie warunki postawienia budynku i zwraca pierwszy niespełniony:
// mapa, terytorium własne / wroga, woda, nierówność terenu, zajęte miejsce, wejścia innych budynków,
// drzewa w obrysie, zablokowane własne wejście, dojście z zamku.
bool World::canPlace(BuildingType type, const Vec3& pos, int faction, std::string* reason, float rotY) const {
    auto fail = [&](const char* r) {
        if (reason) *reason = r;
        return false;
    };
    const BuildingDef& def = buildingDef(type);
    const float h = def.halfSize;
    if (std::abs(pos.x) > kWorldHalf - 30.0f || std::abs(pos.z) > kWorldHalf - 30.0f) return fail("Poza mapą");
    if (type == BuildingType::Castle) return fail("Zamek może być tylko jeden");
    if (!isInTerritory(faction, pos, h * 0.5f)) return fail("Poza terytorium");
    for (int f = 0; f < kFactionCount; ++f) {
        if (f != faction && isInTerritory(f, pos, -h)) return fail("Terytorium wroga");
    }

    float minH = 1e9f, maxH = -1e9f;
    for (int i = 0; i < 9; ++i) {
        const float sx = static_cast<float>(i % 3 - 1), sz = static_cast<float>(i / 3 - 1);
        const float y = heightAt(pos.x + sx * h, pos.z + sz * h);
        minH = std::min(minH, y);
        maxH = std::max(maxH, y);
    }
    if (minH < kWaterLevel + 1.5f) return fail("Za blisko wody");
    if (maxH > kSnowLine - 1.0f) return fail("Ośnieżony szczyt - tu nie da się budować");
    if (type == BuildingType::Fisher && !waterNear(pos, buildingDef(type).workRadius * 0.6f)) {
        return fail("Rybaka stawia się nad wodą");
    }
    if (productionDef(type).kind == WorkKind::Mine) {
        // Kopalnia wchodzi w zbocze góry - musi stać w górach i może stać na bardziej nierównym terenie.
        if (heightAt(pos.x, pos.z) < kMountainLevel) return fail("Kopalnię stawia się w górach (szare skały)");
        if (maxH - minH > 11.0f) return fail("Zbocze zbyt strome");
    } else if (maxH - minH > 6.5f) {
        return fail("Teren zbyt nierówny");
    }
    if (!buildingAreaFree(type, pos)) return fail("Miejsce zajęte");
    // Nowy budynek nie może zasłonić wejścia innego budynku
    for (const auto& other : buildings) {
        if (!other.alive) continue;
        const Vec3 d = other.door();
        if (std::abs(d.x - pos.x) < h + kNavCell && std::abs(d.z - pos.z) < h + kNavCell) return fail("Zasłania wejście innego budynku");
    }

    for (const auto& n : nodes) {
        if (!n.alive || n.kind != NodeKind::Tree) continue;
        if (std::abs(n.pos.x - pos.x) < h + 1.5f && std::abs(n.pos.z - pos.z) < h + 1.5f) return fail("Drzewa na drodze");
    }

    // Drogi i flagi: budynek nie może stać na drodze ani na fladze.
    const float hr = h + 1.5f;
    // Drogi w pobliżu wybieramy z mapy komórek dróg (zamiast przeglądać punkty wszystkich dróg), a dokładny test
    // punktów robimy tylko dla nich (komórka 4 j. byłaby zbyt zgrubna - budynek stawia się drzwiami do drogi).
    // Lista bez limitu (wcześniej tablica na 16 dróg - przy gęstej sieci dalsze drogi były po cichu pomijane
    // i budynek dawał się postawić na drodze). Pamięć wektora zostaje między wywołaniami.
    auto& nearRoads = placeRoadScratch_;
    nearRoads.clear();
    for (float z = pos.z - hr; z <= pos.z + hr + kNavCell; z += kNavCell) {
        for (float x = pos.x - hr; x <= pos.x + hr + kNavCell; x += kNavCell) {
            const int r = roadAtCell(std::min(x, pos.x + hr), std::min(z, pos.z + hr));
            if (r < 0 || std::find(nearRoads.begin(), nearRoads.end(), r) != nearRoads.end()) continue;
            nearRoads.push_back(r);
        }
    }
    for (int ri : nearRoads) {
        const Road& r = roads[static_cast<size_t>(ri)];
        if (!r.alive) continue;
        for (const auto& p : r.points) {
            if (std::abs(p.x - pos.x) < hr && std::abs(p.z - pos.z) < hr) return fail("Na drodze - postaw obok drogi");
        }
    }
    for (const auto& fl : flags) {
        if (fl.alive && std::abs(fl.pos.x - pos.x) < hr && std::abs(fl.pos.z - pos.z) < hr) return fail("Na fladze");
    }

    const Vec3 door = add(pos, rotateY({0.0f, 0.0f, h + 3.0f}, rotY));
    if (!nav_.isWalkableWorld(door.x, door.z)) return fail("Wejście zablokowane");
    // Flaga przed wejściem: może to być istniejąca flaga (tuż przy drzwiach), ale nie flaga "prawie" w tym miejscu.
    for (const auto& fl : flags) {
        if (!fl.alive) continue;
        const float d = distanceXZ(fl.pos, door);
        if (d < 2.5f && fl.faction == faction && fl.building < 0) continue;
        if (d < 4.5f) return fail("Wejście za blisko innej flagi");
    }
    // Osadnicy wychodzą z zamku - plac budowy musi leżeć w tym samym spójnym obszarze terenu
    const int castle = factions[faction].castle;
    if (castle >= 0 && buildings[castle].alive && !nav_.sameRegion(buildings[castle].door(), door)) {
        return fail("Brak dojścia - osadnicy nie dotrą tu z zamku");
    }
    return true;
}

// Odległość od punktu do najbliższej ściany prostokątnego obrysu budynku.
float World::distanceToBuilding(const Vec3& p, const Building& b) const {
    const float h = buildingDef(b.type).halfSize;
    const float dx = std::max(0.0f, std::abs(p.x - b.pos.x) - h);
    const float dz = std::max(0.0f, std::abs(p.z - b.pos.z) - h);
    return std::sqrt(dx * dx + dz * dz);
}

// Najbliższy dostępny surowiec danego rodzaju: niewyczerpany, nie przewracający się,
// osiągalny i niezarezerwowany (drzewo - przez 1 drwala, skała - przez 2 kamieniarzy).
int World::findNearestNode(NodeKind kind, const Vec3& from, float radius) const {
    int best = -1;
    float bestD = radius;
    const int maxReserve = kind == NodeKind::Tree ? 1 : 2;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        if (!n.alive || n.kind != kind || n.amount <= 0 || n.fallTimer >= 0.0f || n.reserved >= maxReserve) continue;
        if (n.blockedUntil > gameTime || n.growth < 1.0f) continue;   // nieosiągalne lub sadzonka jeszcze rośnie
        const float d = distanceXZ(from, n.pos);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Liczba dostępnych surowców w zasięgu (do ostrzeżeń 'kończą się drzewa').
int World::countNodesInRange(NodeKind kind, const Vec3& from, float radius) const {
    int count = 0;
    for (const auto& n : nodes) {
        if (!n.alive || n.kind != kind || n.amount <= 0 || n.fallTimer >= 0.0f || n.blockedUntil > gameTime) continue;
        if (n.growth < 1.0f) continue;
        if (distanceXZ(from, n.pos) <= radius) ++count;
    }
    return count;
}

// Czy z punktu da się dojść do któregoś boku budynku - porównanie numerów obszarów nawigacji (bez A*).
bool World::buildingReachableFrom(const Building& b, const Vec3& from) const {
    // Czy któryś bok budynku leży w tym samym spójnym obszarze co punkt startowy
    const float r = buildingDef(b.type).halfSize + 3.0f;
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * PI * 0.25f;
        const Vec3 p{b.pos.x + std::cos(a) * r, 0.0f, b.pos.z + std::sin(a) * r};
        if (nav_.sameRegion(from, p)) return true;
    }
    return nav_.sameRegion(from, b.door());
}

// Rolnik pracujący na polu stoi wewnątrz obrysu swojej farmy - to jedyny dozwolony taki przypadek.
bool World::isWorkerOnFarm(const Unit& u, int id) const {
    if (u.building < 0) return false;
    const Building& b = buildings[u.building];
    return b.alive && b.type == BuildingType::Farm && b.worker == id;
}

// To samo kryterium dla przydziału naprawiacza i znacznika w HUD.
bool World::needsRepair(const Building& b) const {
    return buildingNeedsRepair(b);
}

// Ilu osadników idzie naprawiać / naprawia budynek.
int World::repairersOf(int building) const {
    int n = 0;
    for (const auto& u : units) {
        if (u.alive && u.building == building && (u.state == UnitState::GoBuild || u.state == UnitState::Building)) ++n;
    }
    return n;
}

// Najbliższy bezczynny osadnik frakcji (-1 = brak).
// Liczba rosnących sadzonek w promieniu.
int World::countSaplingsInRange(const Vec3& from, float radius) const {
    int count = 0;
    for (const auto& n : nodes) {
        if (n.alive && n.kind == NodeKind::Tree && n.growth < 1.0f && distanceXZ(from, n.pos) <= radius) ++count;
    }
    return count;
}

// Leśniczy: losuje miejsce na sadzonkę w zasięgu chaty. Miejsce musi być przechodnie, poniżej granicy lasu,
// z dala od innych drzew (6 j.) i budynków (5 j.). Gdy las w okolicy jest już gęsty (45 drzew), nie sadzimy.
// Czy w promieniu radius od punktu jest woda (próbki na kilku okręgach).
bool World::waterNear(const Vec3& p, float radius) const {
    for (float r = 10.0f; r <= radius; r += 10.0f) {
        for (int k = 0; k < 16; ++k) {
            const float a = static_cast<float>(k) * PI / 8.0f;
            if (heightAt(p.x + std::cos(a) * r, p.z + std::sin(a) * r) < kWaterLevel - 0.5f) return true;
        }
    }
    return false;
}

// Rybak: przechodnie miejsce na brzegu (woda w odległości do 7 jednostek) w zasięgu chaty.
bool World::findFishingSpot(const Building& fisher, Vec3& out) {
    const float radius = buildingDef(fisher.type).workRadius;
    for (int attempt = 0; attempt < 60; ++attempt) {
        const float angle = randf(0.0f, 2.0f * PI);
        const float r = randf(10.0f, radius);
        const Vec3 p{fisher.pos.x + std::cos(angle) * r, 0.0f, fisher.pos.z + std::sin(angle) * r};
        if (!nav_.isWalkableWorld(p.x, p.z) || !nav_.sameRegion(p, fisher.door())) continue;
        bool shore = false;
        for (int k = 0; k < 8 && !shore; ++k) {
            const float a = static_cast<float>(k) * PI / 4.0f;
            shore = heightAt(p.x + std::cos(a) * 7.0f, p.z + std::sin(a) * 7.0f) < kWaterLevel - 0.3f;
        }
        if (shore) {
            out = p;
            return true;
        }
    }
    return false;
}

// Las: co najmniej kForestMinTrees dojrzałych drzew w promieniu kForestRadius.
bool World::isForestAt(const Vec3& p, float radius) const {
    int trees = 0;
    for (const auto& n : nodes) {
        if (!n.alive || n.kind != NodeKind::Tree || n.growth < 1.0f) continue;
        if (distanceXZ(p, n.pos) > radius) continue;
        if (++trees >= kForestMinTrees) return true;
    }
    return false;
}

// Myśliwy: miejsce tylko w lesie. Poza lasem nie ma zwierzyny, więc szukamy punktu,
// wokół którego rośnie minimum 5 dojrzałych drzew (sadzonki się nie liczą).
bool World::findHuntingSpot(const Building& hunter, Vec3& out) {
    const float radius = buildingDef(hunter.type).workRadius;
    for (int attempt = 0; attempt < 80; ++attempt) {
        const float angle = randf(0.0f, 2.0f * PI);
        const float r = randf(15.0f, radius);
        const Vec3 p{hunter.pos.x + std::cos(angle) * r, 0.0f, hunter.pos.z + std::sin(angle) * r};
        if (!nav_.isWalkableWorld(p.x, p.z) || !nav_.sameRegion(p, hunter.door())) continue;
        if (heightAt(p.x, p.z) < kWaterLevel + 2.0f) continue;
        if (!isForestAt(p)) continue;
        out = p;
        return true;
    }
    return false;
}

bool World::findPlantingSpot(const Building& forester, Vec3& out) {
    const float radius = buildingDef(BuildingType::Forester).workRadius;
    int treesAround = 0;
    for (const auto& n : nodes) {
        if (n.alive && n.kind == NodeKind::Tree && distanceXZ(forester.pos, n.pos) <= radius) ++treesAround;
    }
    if (treesAround >= 45) return false;

    for (int attempt = 0; attempt < 40; ++attempt) {
        const float angle = randf(0.0f, 2.0f * PI);
        const float r = randf(14.0f, radius);
        const Vec3 p{forester.pos.x + std::cos(angle) * r, 0.0f, forester.pos.z + std::sin(angle) * r};
        if (!nav_.isWalkableWorld(p.x, p.z)) continue;
        const float h = heightAt(p.x, p.z);
        if (h < kWaterLevel + 3.0f || h > kMountainLevel + 6.0f) continue;
        bool free = true;
        for (const auto& n : nodes) {
            if (n.alive && distanceXZ(p, n.pos) < 6.0f + n.radius) {
                free = false;
                break;
            }
        }
        for (const auto& b : buildings) {
            if (!free) break;
            if (b.alive && (distanceToBuilding(p, b) < 5.0f || distanceXZ(p, b.door()) < 6.0f)) free = false;
        }
        if (free) {
            out = p;
            return true;
        }
    }
    return false;
}

int World::findIdleSettler(int faction, const Vec3& near) const {
    int best = -1;
    float bestD = std::numeric_limits<float>::max();
    for (size_t i = 0; i < units.size(); ++i) {
        const auto& u = units[i];
        if (!u.alive || u.faction != faction || u.type != UnitType::Settler || u.state != UnitState::Idle) continue;
        const float d = distanceXZ(u.pos, near);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Najbliższa wroga jednostka w promieniu; żołnierze mają pierwszeństwo przed osadnikami.
int World::findEnemyUnitNear(int faction, const Vec3& p, float radius, bool skipProtectedSettlers,
                             bool skipSettlers) const {
    int best = -1;
    float bestScore = std::numeric_limits<float>::max();
    auto consider = [&](int i) {
        const auto& u = units[static_cast<size_t>(i)];
        if (!u.alive || u.faction == faction || u.state == UnitState::Garrison) return;   // załoga wieży jest w środku
        if (skipSettlers && u.type == UnitType::Settler) return;
        // Wieża nie poluje na cywilów na ich własnej ziemi - tylko żołnierzy albo osadników poza nią.
        if (skipProtectedSettlers && u.type == UnitType::Settler && isInTerritory(u.faction, u.pos)) return;
        const float d = distanceXZ(u.pos, p);
        if (d > radius) return;
        // Żołnierze mają pierwszeństwo przed osadnikami
        const float score = d + (u.type == UnitType::Settler ? 40.0f : 0.0f);
        if (score < bestScore || (score == bestScore && i < best)) {   // remis: mniejszy indeks (jak pełny przegląd)
            bestScore = score;
            best = i;
        }
    };
    // Tylko kubełki w zasięgu (+zapas na ruch od przebudowy kubełków), przeglądane wprost - bez listy kandydatów
    // (w bitwie to setki wywołań na krok, każde z alokacją). Bez kubełków (przed pierwszym krokiem) - wszystkie.
    if (unitBuckets_.empty()) {
        for (size_t i = 0; i < units.size(); ++i) consider(static_cast<int>(i));
        return best;
    }
    const float r = radius + 8.0f;
    const int x0 = std::max(0, static_cast<int>((p.x - r + kWorldHalf) / kUnitBucketSize));
    const int x1 = std::min(kUnitBuckets - 1, static_cast<int>((p.x + r + kWorldHalf) / kUnitBucketSize));
    const int z0 = std::max(0, static_cast<int>((p.z - r + kWorldHalf) / kUnitBucketSize));
    const int z1 = std::min(kUnitBuckets - 1, static_cast<int>((p.z + r + kWorldHalf) / kUnitBucketSize));
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            for (int i : unitBuckets_[static_cast<size_t>(z) * kUnitBuckets + x]) consider(i);
        }
    }
    return best;
}

// Kubełki jednostek - raz na krok symulacji (World::simulate).
void World::rebuildUnitBuckets() {
    unitBuckets_.resize(static_cast<size_t>(kUnitBuckets) * kUnitBuckets);
    for (auto& b : unitBuckets_) b.clear();
    for (size_t i = 0; i < units.size(); ++i) {
        const Unit& u = units[i];
        if (!u.alive) continue;
        const int x = std::clamp(static_cast<int>((u.pos.x + kWorldHalf) / kUnitBucketSize), 0, kUnitBuckets - 1);
        const int z = std::clamp(static_cast<int>((u.pos.z + kWorldHalf) / kUnitBucketSize), 0, kUnitBuckets - 1);
        unitBuckets_[static_cast<size_t>(z) * kUnitBuckets + x].push_back(static_cast<int>(i));
    }
}

// Najbliższy wrogi budynek w promieniu.
// Najbliższy wrogi żołnierz w promieniu (pomija wrogich osadników - nie stanowią zagrożenia).
int World::findEnemySoldierNear(int faction, const Vec3& p, float radius) const {
    int best = -1;
    float bestD = radius + 1.0f;
    auto consider = [&](int i) {
        const auto& u = units[static_cast<size_t>(i)];
        if (!u.alive || u.faction == faction || u.type == UnitType::Settler || u.state == UnitState::Garrison) return;
        const float d = distanceXZ(u.pos, p);
        if (d < bestD || (d == bestD && i < best)) {
            bestD = d;
            best = i;
        }
    };
    if (unitBuckets_.empty()) {
        for (size_t i = 0; i < units.size(); ++i) consider(static_cast<int>(i));
        return best;
    }
    const float r = radius + 8.0f;
    const int x0 = std::max(0, static_cast<int>((p.x - r + kWorldHalf) / kUnitBucketSize));
    const int x1 = std::min(kUnitBuckets - 1, static_cast<int>((p.x + r + kWorldHalf) / kUnitBucketSize));
    const int z0 = std::max(0, static_cast<int>((p.z - r + kWorldHalf) / kUnitBucketSize));
    const int z1 = std::min(kUnitBuckets - 1, static_cast<int>((p.z + r + kWorldHalf) / kUnitBucketSize));
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            for (int i : unitBuckets_[static_cast<size_t>(z) * kUnitBuckets + x]) consider(i);
        }
    }
    return best;
}

int World::findEnemyBuildingNear(int faction, const Vec3& p, float radius) const {
    int best = -1;
    float bestD = radius;
    for (size_t i = 0; i < buildings.size(); ++i) {
        const auto& b = buildings[i];
        if (!b.alive || b.faction == faction) continue;
        const float d = distanceToBuilding(p, b);
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Losuje do 120 punktów w pierścieniu wokół center i zwraca pierwszy, w którym można budować.
// Deterministycznie: pierścienie od minR do maxR (najbliższe miejsce najpierw), na każdym pierścieniu punkty co ~10
// jednostek. Wcześniej 120 losowych prób - wynik zależał od losowania (czasem "nie ma miejsca", choć było),
// a budynki rozrzucało po całym pierścieniu. Pierwszy pasujący punkt = najbliższy środka: zwarta osada, krótkie drogi.
bool World::findPlacementNear(BuildingType type, int faction, const Vec3& center, float minR, float maxR, Vec3& out,
                              const std::function<bool(const Vec3&)>& accept) {
    const float ringStep = std::max(6.0f, (maxR - minR) / 16.0f);
    int ring = 0;
    for (float r = minR; r <= maxR + 0.01f; r += ringStep, ++ring) {
        const int samples = r < 1.0f ? 1 : std::clamp(static_cast<int>(2.0f * PI * r / 10.0f), 8, 48);
        const float start = static_cast<float>(ring) * 2.39996f;   // złoty kąt - punkty kolejnych pierścieni nie w jednej linii
        for (int k = 0; k < samples; ++k) {
            const float a = start + static_cast<float>(k) * 2.0f * PI / static_cast<float>(samples);
            const Vec3 p = snapToGrid({center.x + std::cos(a) * r, 0.0f, center.z + std::sin(a) * r});
            if (canPlace(type, p, faction) && (!accept || accept(p))) {
                out = p;
                return true;
            }
        }
    }
    return false;
}

bool World::landReachable(const Vec3& from, const Vec3& p) const {
    // Oba punkty mogą leżeć na przeszkodzie (zamek, drzewo, skała) - bierzemy najbliższą przechodnią komórkę obok.
    auto walkable = [&](const Vec3& q, Vec3& out) {
        int cx, cz;
        if (!nav_.worldToCell(q.x, q.z, cx, cz)) return false;
        if (nav_.isWalkable(cx, cz)) {
            out = q;
            return true;
        }
        int nx, nz;
        if (!nav_.findNearestWalkable(cx, cz, 12, nx, nz)) return false;
        out = nav_.cellCenter(nx, nz);
        return true;
    };
    Vec3 a, b;
    return walkable(from, a) && walkable(p, b) && nav_.sameRegion(a, b);
}

// Nazwa stanu do debugowania i logów.
const char* World::stateName(UnitState s) {
    static const char* names[] = {"Idle", "Moving", "GoBuild", "Building", "GoToWork", "WorkWait",
                                  "GoGather", "Gathering", "ReturnHome", "Attack",
                                  "GoToRoad", "CarrierWait", "CarrierWalk", "GoGarrison", "Garrison", "Flee",
                                  "GoToBarracks", "Training"};
    return names[static_cast<int>(s)];
}

// Stany, w których jednostka powinna się przemieszczać (do wykrywania zawieszeń).
// Tragarze nie są tu liczeni: czekanie na miejsce na fladze to normalny postój, a z tłumu
// wydostają się sami (przechodzą przez inne jednostki).
bool World::isTravelState(UnitState s) {
    return s == UnitState::Moving || s == UnitState::GoBuild || s == UnitState::GoToWork ||
           s == UnitState::GoGather || s == UnitState::ReturnHome || s == UnitState::GoGarrison ||
           s == UnitState::GoToBarracks || s == UnitState::Flee;
}

// Pełny opis jednostki do logów: stan, pozycja i cel (z informacją o komórkach nawigacji i obszarach),
// postęp ścieżki, czas stania, budynek i odległość do jego drzwi.
std::string World::describeUnit(int id) const {
    static const char* stateNames[] = {"Idle", "Moving", "GoBuild", "Building", "GoToWork", "WorkWait",
                                       "GoGather", "Gathering", "ReturnHome", "Attack",
                                  "GoToRoad", "CarrierWait", "CarrierWalk", "GoGarrison", "Garrison", "Flee",
                                  "GoToBarracks", "Training"};
    const Unit& u = units[id];
    char buf[512];
    int cx = -1, cz = -1;
    nav_.worldToCell(u.pos.x, u.pos.z, cx, cz);
    int gx = -1, gz = -1;
    nav_.worldToCell(u.goal.x, u.goal.z, gx, gz);
    std::snprintf(buf, sizeof(buf),
                  "#%d %s f=%d stan=%s poz=(%.1f,%.1f) kom=(%d,%d,%s) cel=(%.1f,%.1f) kom=(%d,%d,%s) region %d->%d "
                  "sciezka=%zu/%zu stall=%.1fs bud=%d zasob=%d",
                  id, unitDef(u.type).name, u.faction, stateNames[static_cast<int>(u.state)], u.pos.x, u.pos.z, cx, cz,
                  nav_.isWalkable(cx, cz) ? "wolna" : "ZABL", u.goal.x, u.goal.z, gx, gz, nav_.isWalkable(gx, gz) ? "wolna" : "ZABL",
                  nav_.regionAt(u.pos.x, u.pos.z), nav_.regionAt(u.goal.x, u.goal.z), u.pathIndex, u.path.size(), u.stallTime,
                  u.building.get(), u.resourceNode.get());
    std::string out = buf;
    if (u.building >= 0 && u.building < static_cast<int>(buildings.size())) {
        const Building& b = buildings[u.building];
        const Vec3 d = b.door();
        int dx = -1, dz = -1;
        nav_.worldToCell(d.x, d.z, dx, dz);
        std::snprintf(buf, sizeof(buf), " | budynek %s poz=(%.1f,%.1f) rot=%.2f drzwi=(%.1f,%.1f) kom=%s odl.do drzwi=%.1f",
                      buildingDef(b.type).name, b.pos.x, b.pos.z, b.rotY, d.x, d.z, nav_.isWalkable(dx, dz) ? "wolna" : "ZABL",
                      distanceXZ(u.pos, d));
        out += buf;
    }
    return out;
}

} // namespace settlers
