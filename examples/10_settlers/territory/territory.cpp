// Terytorium: właściciel punktu (mapa właścicieli + dokładne liczenie przy granicy) i słupki granic.
#include "territory/territory.h"

#include "world/world_internal.h"

namespace settlers {

namespace {
constexpr int kGridSize = World::kFowSize;   // mapa właścicieli ma rozdzielczość mgły wojny (komórki po 4 j.)
constexpr float kGridCell = 2.0f * kWorldHalf / static_cast<float>(kGridSize);
} // namespace

// Dokładnie: spośród źródeł terytorium (zamki, wieże) wygrywa to, w którego zasięgu punkt leży najgłębiej
// (największe "promień - odległość"). Granica dwóch frakcji wypada więc w środku pasa, gdzie ich zasięgi
// się nakładają - nie ma ziemi wspólnej ani niczyjej.
int Territory::ownerExact(const Vec3& p) const {
    if (gridDirty_) rebuildGrid();
    int owner = -1;
    float bestDepth = 0.0f;
    for (const auto& s : sources_) {
        const float depth = s.radius - distanceXZ(p, s.pos);
        if (depth > bestDepth) {
            bestDepth = depth;
            owner = s.faction;
        }
    }
    return owner;
}

// Lista źródeł (tylko budynki wojskowe - kilkanaście zamiast setek budynków) i mapa właścicieli komórek.
void Territory::rebuildGrid() const {
    gridDirty_ = false;
    sources_.clear();
    for (const auto& b : w_.buildings) {
        if (!b.alive || !b.constructed) continue;
        const float r = buildingDef(b.type).territoryRadius;
        if (r > 0.0f) sources_.push_back({b.pos, r, b.faction});
    }
    grid_.assign(static_cast<size_t>(kGridSize) * kGridSize, -1);
    for (int z = 0; z < kGridSize; ++z) {
        for (int x = 0; x < kGridSize; ++x) {
            const Vec3 c{-kWorldHalf + (static_cast<float>(x) + 0.5f) * kGridCell, 0.0f,
                         -kWorldHalf + (static_cast<float>(z) + 0.5f) * kGridCell};
            grid_[static_cast<size_t>(z) * kGridSize + x] = static_cast<int8_t>(ownerExact(c));
        }
    }
}

int Territory::ownerAt(const Vec3& p) const {
    if (gridDirty_) rebuildGrid();
    const int x = static_cast<int>((p.x + kWorldHalf) / kGridCell), z = static_cast<int>((p.z + kWorldHalf) / kGridCell);
    if (x < 1 || z < 1 || x >= kGridSize - 1 || z >= kGridSize - 1) return ownerExact(p);
    const size_t i = static_cast<size_t>(z) * kGridSize + x;
    const int8_t o = grid_[i];
    // Komórka wewnątrz jednolitego obszaru (sąsiedzi mają tego samego właściciela) - wynik z mapy;
    // przy granicy - dokładne liczenie (granica przecina komórkę).
    if (grid_[i - 1] == o && grid_[i + 1] == o && grid_[i - kGridSize] == o && grid_[i + kGridSize] == o) return o;
    return ownerExact(p);
}

// Margines sprawdzamy próbkami na dwóch okręgach wokół punktu.
bool Territory::contains(int faction, const Vec3& p, float margin) const {
    bool any = ownerAt(p) == faction;
    bool all = any;
    const float m = std::abs(margin);
    if (m > 0.0f) {
        for (int ring = 1; ring <= 2; ++ring) {
            const float rr = m * static_cast<float>(ring) * 0.5f;
            for (int k = 0; k < 8; ++k) {
                const float a = static_cast<float>(k) * PI * 0.25f + static_cast<float>(ring) * 0.39f;
                const bool o = ownerAt({p.x + std::cos(a) * rr, 0.0f, p.z + std::sin(a) * rr}) == faction;
                any = any || o;
                all = all && o;
            }
        }
    }
    return margin >= 0.0f ? all : any;
}

// =====================================================================================
// Cykl świata
// =====================================================================================

void Territory::createEntities() {
    for (int f = 0; f < kFactionCount; ++f) {
        entities_[f] = w_.makeEntity("territory", "");
        entities_[f]->getComponent<MeshComponent>()->castShadows = false;
    }
}

void Territory::simulate() {
    if (changed_) applyChanges();
}

void Territory::present() {
    if (meshDirty_) rebuildMesh();
}

void Territory::rebuildAll() {
    applyChanges();
    rebuildMesh();
}

// =====================================================================================
// Słupki granic
// =====================================================================================

// Dwa rodzaje granic:
//  1. zewnętrzna - punkty na okręgach zasięgu, które nie leżą w zasięgu żadnego innego źródła,
//  2. granica z wrogiem - linia, na której własność terenu zmienia się z frakcji f na wrogą.
//     Szukamy jej na siatce co 4 jednostki, a dokładne miejsce na krawędzi siatki - bisekcją.
//     Każda frakcja stawia słupki po swojej stronie linii, więc widać podwójną, dwukolorową granicę.
// Wszystkie słupki frakcji to jedna siatka (jedna encja). Granicę wroga pokazujemy tylko na odkrytym terenie.
void Territory::rebuildMesh() {
    meshDirty_ = false;
    if (gridDirty_) rebuildGrid();   // ta sama lista źródeł co mapa właścicieli
    auto* mm = w_.engine_.getMeshManager();

    constexpr float kPostSpacing = 8.0f;
    constexpr float kGridStep = 4.0f;
    for (int f = 0; f < kFactionCount; ++f) {
        MeshBuilder mb;
        const Vec3 fc = factionColor(f);
        std::vector<Vec3> posts;
        // Słupek nie stoi w wodzie ani bliżej niż kPostSpacing od innego słupka tej frakcji.
        auto addPost = [&](float x, float z) {
            if (f != kPlayer && !w_.exploredByPlayer({x, 0.0f, z})) return;   // granica wroga tylko na odkrytym terenie
            for (const auto& q : posts) {
                if ((q.x - x) * (q.x - x) + (q.z - z) * (q.z - z) < kPostSpacing * kPostSpacing) return;
            }
            const float h = w_.heightAt(x, z);
            if (h < kWaterLevel) return;
            posts.push_back({x, h, z});
            mb.cylinder({x, h - 0.5f, z}, 0.4f, 3.4f, 5, {0.45f, 0.32f, 0.2f});
            mb.box({x, h + 3.2f, z}, {1.0f, 0.8f, 1.0f}, fc);
        };

        // 1. Zewnętrzna granica.
        float minX = 1e9f, minZ = 1e9f, maxX = -1e9f, maxZ = -1e9f;
        for (size_t i = 0; i < sources_.size(); ++i) {
            const auto& s = sources_[i];
            if (s.faction != f) continue;
            minX = std::min(minX, s.pos.x - s.radius);
            maxX = std::max(maxX, s.pos.x + s.radius);
            minZ = std::min(minZ, s.pos.z - s.radius);
            maxZ = std::max(maxZ, s.pos.z + s.radius);
            const int count = std::max(12, static_cast<int>(2.0f * PI * s.radius / 10.0f));
            for (int k = 0; k < count; ++k) {
                const float a = 2.0f * PI * static_cast<float>(k) / static_cast<float>(count);
                const Vec3 p{s.pos.x + std::cos(a) * s.radius, 0.0f, s.pos.z + std::sin(a) * s.radius};
                bool inside = false;
                for (size_t j = 0; j < sources_.size() && !inside; ++j) {
                    if (j != i && distanceXZ(p, sources_[j].pos) < sources_[j].radius - 2.0f) inside = true;
                }
                if (!inside) addPost(p.x, p.z);
            }
        }
        if (posts.empty() && minX > maxX) {
            entities_[f]->setActive(false);
            continue;
        }

        // 2. Granica z wrogiem: siatka właścicieli w prostokącie obejmującym zasięgi frakcji.
        const int nx = static_cast<int>((maxX - minX) / kGridStep) + 2;
        const int nz = static_cast<int>((maxZ - minZ) / kGridStep) + 2;
        std::vector<int> owner(static_cast<size_t>(nx) * nz);
        for (int iz = 0; iz < nz; ++iz) {
            for (int ix = 0; ix < nx; ++ix) {
                owner[iz * nx + ix] = ownerAt({minX + ix * kGridStep, 0.0f, minZ + iz * kGridStep});
            }
        }
        for (int iz = 0; iz < nz; ++iz) {
            for (int ix = 0; ix < nx; ++ix) {
                if (owner[iz * nx + ix] != f) continue;
                const int nbr[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& d : nbr) {
                    const int jx = ix + d[0], jz = iz + d[1];
                    if (jx < 0 || jz < 0 || jx >= nx || jz >= nz) continue;
                    const int o = owner[jz * nx + jx];
                    if (o < 0 || o == f) continue;
                    // Bisekcja na odcinku: t=0 nasz punkt, t=1 punkt wroga.
                    const float ax = minX + ix * kGridStep, az = minZ + iz * kGridStep;
                    float lo = 0.0f, hi = 1.0f;
                    for (int it = 0; it < 6; ++it) {
                        const float mid = (lo + hi) * 0.5f;
                        const Vec3 q{ax + d[0] * kGridStep * mid, 0.0f, az + d[1] * kGridStep * mid};
                        (ownerAt(q) == f ? lo : hi) = mid;
                    }
                    // Słupek 1,2 jednostki od linii granicy, po naszej stronie.
                    const float t = std::max(0.0f, lo - 1.2f / kGridStep);
                    addPost(ax + d[0] * kGridStep * t, az + d[1] * kGridStep * t);
                }
            }
        }

        auto* mc = entities_[f]->getComponent<MeshComponent>();
        if (!posts.empty()) {
            const std::string name = w_.meshPrefix_ + "territory_" + std::to_string(f);
            mm->loadMesh(name, mb.build());
            mc->meshName = name;
            entities_[f]->setActive(true);
        } else {
            entities_[f]->setActive(false);
        }
    }
}

} // namespace settlers
