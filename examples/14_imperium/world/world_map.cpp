// Generator mapy (wyspy, wysokości, lasy, skały, złoża) i zapytania o teren.
#include <algorithm>
#include <cmath>

#include "core/noise.h"
#include "world/imp_world.h"

namespace imperium {

namespace {

// Wyspa: środek w metrach, promień, wysokość gór.
struct IslandSpec {
    float x, z, radius, mountain;
};

// Układ archipelagu: dwie duże wyspy główne (gracz i rywal) i pięć małych do zasiedlenia.
constexpr IslandSpec kIslands[] = {
    {-260.0f, 150.0f, 250.0f, 38.0f},   // wyspa gracza
    {270.0f, -150.0f, 250.0f, 38.0f},   // wyspa rywala
    {-330.0f, -320.0f, 85.0f, 22.0f},
    {330.0f, 330.0f, 85.0f, 22.0f},
    {0.0f, 0.0f, 70.0f, 18.0f},
    {-30.0f, 420.0f, 65.0f, 16.0f},
    {60.0f, -430.0f, 65.0f, 16.0f},
};

// Wygładzony próg 0..1 (jak smoothstep w shaderach).
float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

// Wysokości narożników komórek: dla każdej wyspy "kopiec" z poszarpanym brzegiem (szum zmienia promień),
// na nim wzgórza i góry w środku. Poza wyspami dno morza. Wynik w metrach, morze = 0.
void World::generateMap(uint32_t seed) {
    const int n = kMapCells;
    heights_.assign(static_cast<size_t>(n) * n, -8.0f);
    engine3d::ValueNoise coast{seed * 7u + 1u};
    engine3d::ValueNoise hills{seed * 13u + 5u};
    engine3d::ValueNoise ridge{seed * 29u + 11u};
    for (int iz = 0; iz < n; ++iz) {
        for (int ix = 0; ix < n; ++ix) {
            const float x = (static_cast<float>(ix) - n * 0.5f) * kCellSize;
            const float z = (static_cast<float>(iz) - n * 0.5f) * kCellSize;
            float best = -8.0f;
            for (const IslandSpec& is : kIslands) {
                const float dx = x - is.x, dz = z - is.z;
                const float d = std::sqrt(dx * dx + dz * dz);
                const float r = is.radius * (1.0f + 0.22f * coast.fbm(x / 90.0f, z / 90.0f, 4));
                const float land = 1.0f - d / r;   // > 0 na lądzie, 1 w środku
                if (land <= -0.15f) continue;
                const float base = smooth01(-0.05f, 0.12f, land);
                const float hill = 6.0f * (0.5f + 0.5f * hills.fbm(x / 60.0f, z / 60.0f, 4));
                // Góry w środkowej części wyspy (złoża rud), grzbiet z szumu.
                const float mountainMask = smooth01(0.35f, 0.75f, land);
                const float mount = is.mountain * mountainMask * (0.55f + 0.45f * ridge.fbm(x / 45.0f, z / 45.0f, 3));
                const float h = -8.0f + base * (10.0f + hill) + mount;
                best = std::max(best, h);
            }
            // Krawędź mapy zawsze morzem.
            const float edge = std::max(std::abs(x), std::abs(z));
            if (edge > kMapHalf - 30.0f) best = std::min(best, -8.0f);
            heights_[static_cast<size_t>(iz) * n + ix] = best;
        }
    }
    water_.assign(static_cast<size_t>(n) * n, 0);
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) water_[static_cast<size_t>(z) * n + x] = cellHeight({x, z}) < kWaterLevel + 0.6f ? 1 : 0;
    }
    occ_.assign(static_cast<size_t>(n) * n, Free);
    occId_.assign(static_cast<size_t>(n) * n, -1);
    owner_.assign(static_cast<size_t>(n) * n, -1);
    bronzeOre.assign(static_cast<size_t>(n) * n, 0);
    ironOre.assign(static_cast<size_t>(n) * n, 0);
}

// Lasy (z szumu), skały (skupiska), złoża rudy brązu i żelaza (plamy na wzgórzach). Przy miejscach startu
// zawsze jest las, skały i złoże brązu w zasięgu - gra musi dać się rozpocząć na każdej mapie.
void World::placeResources() {
    engine3d::ValueNoise forest{seed_ * 3u + 17u};
    auto addNode = [&](NodeKind kind, Cell c, int amount) {
        if (!inMap(c) || isWater(c) || occ_[idx(c)] != Free || slopeAt(c) > 0.7f) return;
        ResourceNode node;
        node.alive = true;
        node.kind = kind;
        node.cell = c;
        node.pos = cellCenter(c);
        node.amount = amount;
        node.variant = static_cast<int>(rng_() % 4u);
        const int id = static_cast<int>(nodes.size());
        nodes.push_back(node);
        setOcc(c, OccNode, id);
    };
    const Vec3 starts[2] = {cellCenter(startCell[0]), cellCenter(startCell[1])};
    auto nearStart = [&](Vec3 p, float r) {
        for (const Vec3& s : starts) {
            if (engine3d::distanceXZ(p, s) < r) return true;
        }
        return false;
    };
    for (int z = 2; z < kMapCells - 2; ++z) {
        for (int x = 2; x < kMapCells - 2; ++x) {
            const Cell c{x, z};
            if (isWater(c)) continue;
            const Vec3 p = cellCenter(c);
            if (nearStart(p, 30.0f)) continue;
            const float h = p.y;
            const float f = forest.fbm(p.x / 70.0f, p.z / 70.0f, 4);
            if (f > 0.12f && h > 1.5f && h < 26.0f && randf(0.0f, 1.0f) < 0.33f) addNode(NodeKind::Tree, c, 1);
            else if (h > 16.0f && randf(0.0f, 1.0f) < 0.03f) addNode(NodeKind::Rock, c, 10);
        }
    }
    // Złoża: plamy na wzgórzach wysp głównych (brąz bliżej startu, żelazo dalej) i na małych wyspach.
    auto orePatch = [&](std::vector<uint8_t>& ore, Vec3 center, float radius) {
        // Środek złoża przesuwamy na najbliższy płaski, suchy teren (kopalnię da się postawić).
        Cell cc = cellAt(center.x, center.z);
        for (int r = 0; r < 8; ++r) {
            bool found = false;
            for (int dz = -r; dz <= r && !found; ++dz) {
                for (int dx = -r; dx <= r && !found; ++dx) {
                    const Cell q{cc.x + dx, cc.z + dz};
                    bool flat = true;
                    for (int z = -2; z <= 2 && flat; ++z) {
                        for (int x = -2; x <= 2 && flat; ++x) flat = !isWater({q.x + x, q.z + z}) && slopeAt({q.x + x, q.z + z}) < 0.35f;
                    }
                    if (flat) {
                        cc = q;
                        found = true;
                    }
                }
            }
            if (found) break;
        }
        center = cellCenter(cc);
        const int r = static_cast<int>(radius / kCellSize) + 1;
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                const Cell c{cc.x + dx, cc.z + dz};
                if (!inMap(c) || isWater(c)) continue;
                if (engine3d::distanceXZ(cellCenter(c), center) <= radius) ore[idx(c)] = 1;
            }
        }
    };
    for (int f = 0; f < kFactionCount; ++f) {
        const Vec3 s = starts[f];
        const Vec3 center{kIslands[f].x, 0.0f, kIslands[f].z};
        const Vec3 toCenter = engine3d::normalize(Vec3{center.x - s.x, 0.0f, center.z - s.z} + Vec3{0.001f, 0.0f, 0.0f});
        // Brąz: 70 m od Ratusza w stronę gór. Żelazo: 140 m, po drugiej stronie gór.
        orePatch(bronzeOre, s + toCenter * 42.0f + Vec3{toCenter.z * 18.0f, 0.0f, -toCenter.x * 18.0f}, 15.0f);
        orePatch(ironOre, s + toCenter * 140.0f, 15.0f);
        // Pewny las i skały przy starcie (30-60 m).
        for (int k = 0; k < 70; ++k) {
            const float a = randf(0.0f, 6.2832f), d = randf(35.0f, 70.0f);
            addNode(NodeKind::Tree, cellAt(s.x + std::cos(a) * d, s.z + std::sin(a) * d), 1);
        }
        // Skały w jednym skupisku (kamieniołom obejmie je zasięgiem) 45-60 m od Ratusza.
        const float rockDir = randf(0.0f, 6.2832f);
        for (int k = 0; k < 16; ++k) {
            const float a = rockDir + randf(-0.35f, 0.35f), d = randf(45.0f, 62.0f);
            addNode(NodeKind::Rock, cellAt(s.x + std::cos(a) * d, s.z + std::sin(a) * d), 10);
        }
    }
    for (size_t i = 2; i < std::size(kIslands); ++i) {
        orePatch(i % 2 ? ironOre : bronzeOre, {kIslands[i].x, 0.0f, kIslands[i].z}, 16.0f);
    }
}

// Ratusz frakcji na płaskim miejscu wyspy (szukanie od punktu bazowego pierścieniami) i mieszkańcy w nim.
void World::createStart(int faction) {
    FactionState& fs = factions[faction];
    fs = FactionState{};
    fs.townHall = -1;
    const Cell c = startCell[faction];
    // Ratusz stoi od razu (wóz osadniczy rozłożony) - bez placu budowy.
    Building b;
    b.alive = true;
    b.type = BuildingType::TownHall;
    b.faction = faction;
    const int size = buildingDef(b.type).size;
    b.cell = {c.x - size / 2, c.z - size / 2};
    b.pos = cellCenter(c);
    b.constructed = true;
    b.progress = 1.0f;
    b.stall = StallReason::None;
    const int id = static_cast<int>(buildings.size());
    buildings.push_back(b);
    for (int dz = 0; dz < size; ++dz) {
        for (int dx = 0; dx < size; ++dx) setOcc({b.cell.x + dx, b.cell.z + dz}, OccBuilding, id);
    }
    buildings[id].flag = createFlag({b.cell.x + size / 2, b.cell.z - 1}, faction, id);
    Building& hall = buildings[id];
    hall.stock[Good::Planks] = 40;
    hall.stock[Good::Stone] = 30;
    hall.stock[Good::Fish] = 15;
    hall.stock[Good::Logs] = 10;
    fs.townHall = id;
    territoryDirty_ = true;
}

// Szuka płaskiego, suchego miejsca na Ratusz w pobliżu (cx, cz) - pierścienie coraz dalej.
static Cell findFlatStart(const World& w, Cell around) {
    for (int r = 0; r < 40; ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const Cell c{around.x + dx, around.z + dz};
                bool ok = true;
                const float h0 = w.cellHeight(c);
                for (int z = -3; z <= 3 && ok; ++z) {
                    for (int x = -3; x <= 3 && ok; ++x) {
                        const Cell q{c.x + x, c.z + z};
                        if (!w.inMap(q) || w.isWater(q) || std::abs(w.cellHeight(q) - h0) > 1.6f) ok = false;
                    }
                }
                if (ok && h0 > 2.0f) return c;
            }
        }
    }
    return around;
}

// Nowa partia: mapa z ziarna, miejsca startu na wyspach głównych, surowce, Ratusze, terytorium.
void World::create(uint32_t seed) {
    *this = World{};
    seed_ = seed;
    rng_.seed(seed);
    generateMap(seed);
    for (int f = 0; f < kFactionCount; ++f) {
        // Start na zachodniej (gracz) / wschodniej (rywal) części wyspy, z dala od gór w środku.
        const float sx = kIslands[f].x + (f == 0 ? -110.0f : 110.0f);
        const float sz = kIslands[f].z + (f == 0 ? 40.0f : -40.0f);
        startCell[f] = findFlatStart(*this, cellAt(sx, sz));
    }
    for (int f = 0; f < kFactionCount; ++f) createStart(f);
    placeResources();
    recomputeTerritory();
    rebuildNetworks();
    pushMessage(kPlayer, "Witaj! Postaw Chatę Drwala i Tartak, połącz je drogą (T) z Ratuszem.", MsgKind::Good);
}

// Wysokość terenu w punkcie - ta sama interpolacja co Terrain::getHeight w silniku (narożniki komórek).
float World::heightAt(float x, float z) const {
    const float gx = x / kCellSize + kMapCells * 0.5f;
    const float gz = z / kCellSize + kMapCells * 0.5f;
    const int ix = static_cast<int>(std::floor(gx)), iz = static_cast<int>(std::floor(gz));
    if (ix < 0 || iz < 0 || ix >= kMapCells - 1 || iz >= kMapCells - 1) return -8.0f;
    const float fx = gx - static_cast<float>(ix), fz = gz - static_cast<float>(iz);
    const auto h = [&](int a, int b) { return heights_[static_cast<size_t>(b) * kMapCells + a]; };
    return (h(ix, iz) * (1 - fx) + h(ix + 1, iz) * fx) * (1 - fz) + (h(ix, iz + 1) * (1 - fx) + h(ix + 1, iz + 1) * fx) * fz;
}

// Wysokość środka komórki.
float World::cellHeight(Cell c) const {
    const Vec3 p = cellCenter(c);
    return heightAt(p.x, p.z);
}

// Środek komórki w metrach (y = wysokość terenu, gdy mapa już istnieje).
Vec3 World::cellCenter(Cell c) const {
    const float x = (static_cast<float>(c.x) + 0.5f - kMapCells * 0.5f) * kCellSize;
    const float z = (static_cast<float>(c.z) + 0.5f - kMapCells * 0.5f) * kCellSize;
    return {x, heights_.empty() ? 0.0f : heightAt(x, z), z};
}

// Komórka zawierająca punkt (x, z).
Cell World::cellAt(float x, float z) const {
    return {static_cast<int>(std::floor(x / kCellSize + kMapCells * 0.5f)),
            static_cast<int>(std::floor(z / kCellSize + kMapCells * 0.5f))};
}

// Czy komórka jest pod wodą (albo poza mapą).
bool World::isWater(Cell c) const {
    if (!inMap(c) || c.x >= kMapCells - 1 || c.z >= kMapCells - 1) return true;
    return water_[idx(c)] != 0;
}

// Nachylenie komórki: największa różnica wysokości narożników na długość komórki (tangens).
float World::slopeAt(Cell c) const {
    if (!inMap(c) || c.x >= kMapCells - 1 || c.z >= kMapCells - 1) return 10.0f;
    const auto h = [&](int a, int b) { return heights_[static_cast<size_t>(b) * kMapCells + a]; };
    const float a = h(c.x, c.z), b = h(c.x + 1, c.z), d = h(c.x, c.z + 1), e = h(c.x + 1, c.z + 1);
    return (std::max({a, b, d, e}) - std::min({a, b, d, e})) / kCellSize;
}

// Czy w promieniu jest woda (rybak, glinianka) - próbki co komórkę.
bool World::nearWater(Vec3 p, float radius) const {
    const Cell c = cellAt(p.x, p.z);
    const int r = static_cast<int>(radius / kCellSize);
    for (int dz = -r; dz <= r; ++dz) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dz * dz > r * r) continue;
            if (isWater({c.x + dx, c.z + dz})) return true;
        }
    }
    return false;
}

// Liczba surowców danego rodzaju w promieniu (grownOnly - bez sadzonek).
int World::countNodesNear(NodeKind kind, Vec3 p, float radius, bool grownOnly) const {
    int n = 0;
    for (const ResourceNode& node : nodes) {
        if (!node.alive || node.kind != kind || (grownOnly && node.growth < 1.0f)) continue;
        if (engine3d::distanceXZ(node.pos, p) <= radius) ++n;
    }
    return n;
}

// Właściciel terenu w komórce (-1 = niczyj).
int World::ownerAt(Cell c) const {
    return inMap(c) ? owner_[idx(c)] : -1;
}

// Liczba losowa z generatora świata (deterministyczna dla ziarna).
float World::randf(float a, float b) {
    return a + (b - a) * static_cast<float>(rng_() % 100000u) / 100000.0f;
}

} // namespace imperium
