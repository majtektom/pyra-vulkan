// Planety: wybór kafli (LOD), budowa siatek na wątkach, skala względem kamery, atmosfery.
#include "app/planet_renderer.h"

#include "core/noise.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/logger.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "feature/space/space_sky.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace space {

using namespace engine3d;

namespace {
constexpr int kMaxUploadsPerFrame = 14;
constexpr double kSplitFactor = 2.6;        // kafel dzielimy, gdy jest bliżej niż tyle swoich boków
constexpr double kScaleStart = 1800.0;      // skalowana planeta zaczyna się nie bliżej niż tyle metrów od kamery

// Szara, kafelkowalna tekstura szczegółów (mnoży kolor wierzchołków) - z bliska grunt nie jest gładką plamą.
std::vector<uint8_t> detailTexture(int size) {
    // Kafelkowalny szum wartości z silnika (core/noise.h): okresy 16..128 dzielą rozmiar, więc tekstura łączy się na brzegach.
    std::vector<float> h(static_cast<size_t>(size) * size, 0.0f);
    const ValueNoise noise{974711u};
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const float v = noise.fbmTiled(static_cast<float>(x) / size, static_cast<float>(y) / size, 16, 4, 0.72f);
            h[static_cast<size_t>(y) * size + x] = v * 0.5f + 0.5f;   // -1..1 -> 0..1
        }
    }
    const float norm = 1.0f;
    std::vector<uint8_t> out(h.size() * 4);
    auto at = [&](int x, int y) { return h[static_cast<size_t>((y + size) % size) * size + (x + size) % size] / norm; };
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            const size_t i = (static_cast<size_t>(y) * size + x) * 4;
            const float v = std::clamp(0.80f + (at(x, y) - 0.5f) * 0.5f, 0.0f, 1.0f);
            out[i] = out[i + 1] = out[i + 2] = static_cast<uint8_t>(v * 255.0f);
            out[i + 3] = 255;
        }
    }
    return out;
}
} // namespace

PlanetRenderer::~PlanetRenderer() { shutdown(); }

// Zatrzymanie wątków budujących kafle: flaga stop_ pod muteksem, wybudzenie wszystkich (notify_all) i join.
void PlanetRenderer::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    for (std::thread& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

// Tekstura szczegółów, teren (PlanetTerrain) i materiał lądu dla każdego ciała, wspólny materiał wody oraz
// pula wątków roboczych (połowa rdzeni, 2..6) budujących siatki kafli w tle.
void PlanetRenderer::initialize(Engine& engine, Scene& scene, const FlightSim& sim) {
    engine_ = &engine;
    scene_ = &scene;
    sim_ = &sim;
    const auto detail = detailTexture(256);
    const TextureHandle detailTex = engine.getRenderer()->loadTextureFromRgba8("space_detail", detail, 256, 256);
    for (int i = 0; i < sim.system().count(); ++i) {
        terrains_.push_back(std::make_shared<PlanetTerrain>(sim.system().body(i)));
        Material m;
        m.name = "space_land_" + std::to_string(i);
        m.textureHandle = detailTex;
        m.bumpIntensity = 0.0f;
        m.roughnessFactor = 0.96f;
        m.color = {1.25f, 1.25f, 1.25f, 1.0f};   // tekstura szczegółów ma średnią ~0,8
        landMaterial_.push_back(engine.getMaterialManager()->add(m));
    }
    Material water;
    water.name = "space_water";
    water.roughnessFactor = 0.32f;
    waterMaterial_ = engine.getMaterialManager()->add(water);
    bodies_.resize(static_cast<size_t>(sim.system().count()));
    const unsigned threads = std::clamp(std::thread::hardware_concurrency() / 2, 2u, 6u);
    for (unsigned i = 0; i < threads; ++i) workers_.emplace_back([this] { worker(); });
}

// --- Wątki robocze ---

void PlanetRenderer::worker() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stop_ || !jobs_.empty(); });
            if (stop_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        Result r = build(job);
        std::lock_guard<std::mutex> lock(mutex_);
        results_.push_back(std::move(r));
    }
}

// Wątek roboczy: z wysokości terenu buduje siatki kafla (ląd i woda osobno), promień kuli obejmującej (do odrzucania)
// i "spódnicę" - pas trójkątów w dół wzdłuż brzegu kafla, który zasłania szczeliny między kaflami różnych poziomów.
PlanetRenderer::Result PlanetRenderer::build(const Job& job) {
    const PlanetTerrain& terr = *job.terrain;
    const TileGeometry g = terr.buildTile(job.key);
    Result r;
    r.body = job.body;
    r.key = job.key;
    r.center = g.center;
    r.radius = 0.0f;
    for (const Vec3& p : g.positions) r.radius = std::max(r.radius, engine3d::dot(p, p));
    r.radius = std::sqrt(r.radius);
    constexpr int n = PlanetTerrain::kQuads + 1;
    // Tekstura szczegółów: ok. 12 m na powtórzenie na najdrobniejszym poziomie, na grubszych tyle samo metrów.
    const float repeats = static_cast<float>(4 << std::max(0, terr.maxLevel() - job.key.level));
    const bool water = terr.hasWater();
    const Vec3 down = toFloat(normalize(g.center) * -1.0);
    const float skirt = static_cast<float>(terr.tileSize(job.key.level)) * 0.035f + 1.0f;

    // Woda i ląd to osobne siatki (inna chropowatość); trójkąt jest wodą, gdy choć jeden róg leży głęboko pod wodą,
    // a żaden nie wystaje wyraźnie - linia brzegu wychodzi przy dnie płytkim.
    auto emit = [&](MeshData& m, bool wantWater) {
        std::vector<int> remap(static_cast<size_t>(n) * n, -1);
        auto vertexOf = [&](int i) {
            if (remap[static_cast<size_t>(i)] >= 0) return static_cast<uint32_t>(remap[static_cast<size_t>(i)]);
            Vertex v{};
            const Vec3 &p = g.positions[static_cast<size_t>(i)], &nrm = g.normals[static_cast<size_t>(i)], &c = g.colors[static_cast<size_t>(i)];
            v.position = {p.x, p.y, p.z};
            v.normal = {nrm.x, nrm.y, nrm.z};
            v.color = {c.x, c.y, c.z};
            v.texCoord = {static_cast<float>(i % n) / PlanetTerrain::kQuads * repeats, static_cast<float>(i / n) / PlanetTerrain::kQuads * repeats};
            remap[static_cast<size_t>(i)] = static_cast<int>(m.vertices.size());
            m.vertices.push_back(v);
            return static_cast<uint32_t>(m.vertices.size() - 1);
        };
        auto isWater = [&](int a, int b, int c) {
            return water && g.heights[static_cast<size_t>(a)] < 0.0f && g.heights[static_cast<size_t>(b)] < 0.0f && g.heights[static_cast<size_t>(c)] < 0.0f;
        };
        auto tri = [&](int a, int b, int c) {
            if (isWater(a, b, c) != wantWater) return;
            m.indices.push_back(vertexOf(a));
            m.indices.push_back(vertexOf(b));
            m.indices.push_back(vertexOf(c));
        };
        for (int y = 0; y + 1 < n; ++y) {
            for (int x = 0; x + 1 < n; ++x) {
                const int a = y * n + x, b = a + 1, c = a + n, d = c + 1;
                tri(a, b, c);
                tri(b, d, c);
            }
        }
        // Spódniczka: pasek w dół na brzegu kafla zasłania szczeliny między kaflami o różnej szczegółowości.
        auto skirtEdge = [&](int a, int b) {
            const int inner = a;   // rodzaj (woda/ląd) wg pierwszego wierzchołka
            const bool w = water && g.heights[static_cast<size_t>(inner)] < 0.0f;
            if (w != wantWater) return;
            const uint32_t ia = vertexOf(a), ib = vertexOf(b);
            Vertex va = m.vertices[ia], vb = m.vertices[ib];
            va.position = {va.position[0] + down.x * skirt, va.position[1] + down.y * skirt, va.position[2] + down.z * skirt};
            vb.position = {vb.position[0] + down.x * skirt, vb.position[1] + down.y * skirt, vb.position[2] + down.z * skirt};
            const auto base = static_cast<uint32_t>(m.vertices.size());
            m.vertices.push_back(va);
            m.vertices.push_back(vb);
            m.indices.insert(m.indices.end(), {ia, base, ib, ib, base, base + 1});
        };
        for (int i = 0; i + 1 < n; ++i) {
            skirtEdge(i, i + 1);                                        // dół
            skirtEdge((n - 1) * n + i + 1, (n - 1) * n + i);            // góra
            skirtEdge((i + 1) * n, i * n);                              // lewo
            skirtEdge(i * n + n - 1, (i + 1) * n + n - 1);              // prawo
        }
    };
    emit(r.land, false);
    if (water) emit(r.water, true);
    return r;
}

// --- Kafle ---

Entity* PlanetRenderer::takeEntity(const std::string& mesh, MaterialHandle material) {
    Entity* e = nullptr;
    if (!freeEntities_.empty()) {
        e = freeEntities_.back();
        freeEntities_.pop_back();
    } else {
        e = scene_->createEntity("space_tile_" + std::to_string(++entityCounter_));
        e->addComponent<MeshComponent>(mesh);
    }
    auto* mc = e->getComponent<MeshComponent>();
    mc->meshName = mesh;
    mc->materialHandle = material;
    mc->materialInstance.reset();
    mc->castShadows = false;
    e->setActive(false);
    return e;
}

// Oddaje encję kafla do puli wolnych (ukryta, gotowa do ponownego użycia) zamiast ją usuwać ze sceny.
void PlanetRenderer::releaseEntity(Entity*& e) {
    if (!e) return;
    e->setActive(false);
    freeEntities_.push_back(e);
    e = nullptr;
}

// Kafel potrzebny w tej klatce: jeśli go nie ma - wpis "w budowie" i zadanie dla wątków; zawsze odnotowuje
// klatkę użycia (stare, nieużywane kafle są potem zwalniane).
PlanetRenderer::Tile* PlanetRenderer::request(int body, const TileKey& key) {
    auto& tiles = bodies_[static_cast<size_t>(body)].tiles;
    auto it = tiles.find(key.packed());
    if (it == tiles.end()) {
        Tile t;
        t.key = key;
        it = tiles.emplace(key.packed(), t).first;
        std::lock_guard<std::mutex> lock(mutex_);
        jobs_.push_back({body, key, terrains_[static_cast<size_t>(body)]});
        wake_.notify_one();
    }
    it->second.lastUsed = frame_;
    return &it->second;
}

// Wątek gry: gotowa siatka kafla trafia do GPU (loadMesh pod stałą nazwą kafla) i dostaje encję z puli.
void PlanetRenderer::upload(Result& r) {
    auto& tiles = bodies_[static_cast<size_t>(r.body)].tiles;
    const auto it = tiles.find(r.key.packed());
    if (it == tiles.end()) return;
    Tile& t = it->second;
    t.center = r.center;
    t.radius = r.radius;
    t.state = Tile::State::Ready;
    t.name = "space_t" + std::to_string(r.body) + "_" + std::to_string(r.key.packed());
    if (!r.land.indices.empty()) {
        engine_->getMeshManager()->loadMesh(t.name + "_l", r.land);
        t.land = takeEntity(t.name + "_l", landMaterial_[static_cast<size_t>(r.body)]);
    }
    if (!r.water.indices.empty()) {
        engine_->getMeshManager()->loadMesh(t.name + "_w", r.water);
        t.water = takeEntity(t.name + "_w", waterMaterial_);
    }
}

// Za horyzontem albo poza kadrem? Kula obejmująca kafel kontra stożek widzenia i krzywizna planety.
bool PlanetRenderer::visible(int body, const TileKey& key, const Tile* tile, const ViewState& view) const {
    const Body& b = bodies_[static_cast<size_t>(body)];
    const CelestialBody& cb = sim_->system().body(body);
    const PlanetTerrain& terr = *terrains_[static_cast<size_t>(body)];
    const DVec3 dir = terr.tileDir(key, 0.5, 0.5);
    const double size = terr.tileSize(key.level);
    const double rad = tile && tile->state == Tile::State::Ready ? tile->radius : size * 0.8 + cb.maxTerrain;
    const double camR = length(b.camera);
    const double camAngle = std::acos(std::clamp(dot(dir, b.camera) / camR, -1.0, 1.0));
    const double horizon = std::acos(std::clamp(cb.radius * 0.995 / std::max(camR, cb.radius), 0.0, 1.0)) +
                           std::acos(cb.radius / (cb.radius + std::max(1.0, cb.maxTerrain)));
    if (camAngle - rad / cb.radius > horizon) return false;
    const DVec3 center = tile && tile->state == Tile::State::Ready ? tile->center : dir * (cb.radius + cb.maxTerrain * 0.3);
    const DVec3 rel = center - b.camera;
    const double z = dot(rel, toDouble(view.forward)), x = dot(rel, toDouble(view.right)), y = dot(rel, toDouble(view.up));
    if (z < -rad) return false;
    const double ty = std::tan(view.fovY * 0.5), tx = ty * view.aspect;
    const double kx = std::sqrt(1.0 + tx * tx), ky = std::sqrt(1.0 + ty * ty);
    if (std::abs(x) - z * tx > rad * kx || std::abs(y) - z * ty > rad * ky) return false;
    return true;
}

bool PlanetRenderer::select(int body, const TileKey& key, const ViewState& view) {
    Body& b = bodies_[static_cast<size_t>(body)];
    const PlanetTerrain& terr = *terrains_[static_cast<size_t>(body)];
    Tile* t = request(body, key);
    if (!visible(body, key, t, view)) return true;   // niewidoczny - nic do rysowania, ale "załatwiony"
    const bool ready = t->state == Tile::State::Ready;
    const double size = terr.tileSize(key.level);
    const DVec3 center = ready ? t->center : terr.tileDir(key, 0.5, 0.5) * terr.radius();
    const double dist = std::max(1.0, length(center - b.camera) - size * 0.72);
    if (ready && key.level < terr.maxLevel() && dist < size * kSplitFactor) {
        // Dzieci: rysujemy je tylko, gdy wszystkie widoczne są gotowe; inaczej zostaje rodzic.
        bool all = true;
        TileKey children[4];
        for (int c = 0; c < 4; ++c) {
            children[c] = {key.face, static_cast<int8_t>(key.level + 1), key.x * 2 + (c & 1), key.y * 2 + (c >> 1)};
            Tile* ct = request(body, children[c]);
            if (ct->state != Tile::State::Ready && visible(body, children[c], ct, view)) all = false;
        }
        if (all) {
            for (const TileKey& c : children) select(body, c, view);
            return true;
        }
    }
    if (!ready) return false;
    b.draw.push_back(t);
    return true;
}

// Planety są za duże i za daleko dla bufora głębokości, więc każdą rysujemy pomniejszoną wokół kamery (scale):
// pomniejszona i bliższa planeta wygląda dokładnie tak samo (ten sam kąt widzenia). Najbliższa dostaje skalę od
// wysokości nad terenem, dalsze - kolejne "półki" odległości za nią (zoneEnd), żeby się nie przenikały.
void PlanetRenderer::computeScales(const ViewState& view) {
    std::vector<int> order;
    for (int i = 0; i < static_cast<int>(bodies_.size()); ++i) {
        Body& b = bodies_[static_cast<size_t>(i)];
        const OrbitState a = sim_->system().absoluteState(view.refBody, view.time), o = sim_->system().absoluteState(i, view.time);
        b.camera = view.eyeBody + a.r - o.r;
        b.distance = std::max(1.0, length(b.camera) - sim_->system().body(i).radius);
        if (sim_->system().body(i).terrain != TerrainKind::None) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return bodies_[static_cast<size_t>(a)].distance < bodies_[static_cast<size_t>(b)].distance; });
    double shelf = 0.0;
    for (size_t k = 0; k < order.size(); ++k) {
        Body& b = bodies_[static_cast<size_t>(order[k])];
        const CelestialBody& cb = sim_->system().body(order[k]);
        // Wysokość nad faktycznym terenem (góra tuż pod kamerą nie może znaleźć się "za blisko").
        const double alt = std::max(1.0, b.distance - cb.maxTerrain);
        const double start = k == 0 ? kScaleStart : shelf * 1.15;
        b.scale = k == 0 ? std::min(1.0, start / alt) : start / b.distance;
        const double r = cb.radius, c = length(b.camera), top = r + cb.maxTerrain;
        const double far = std::sqrt(std::max(0.0, c * c - r * r)) + std::sqrt(top * top - r * r) + 2000.0;
        b.zoneEnd = std::min(far, c + top) * b.scale * 1.03;
        shelf = b.zoneEnd;
    }
}

// Co klatkę: przyjmuje gotowe siatki z wątków (najwyżej kMaxUploadsPerFrame), liczy skale, wybiera kafle do
// rysowania (drzewo czwórkowe na 6 ścianach sześcianu - select) i ustawia ich encje: pozycja względem kamery
// w double, pomniejszona, dopiero potem float. Na końcu sprzątanie nieużywanych kafli.
void PlanetRenderer::update(const ViewState& view) {
    ++frame_;
    // Gotowe siatki z wątków.
    for (int i = 0; i < kMaxUploadsPerFrame; ++i) {
        Result r;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (results_.empty()) break;
            r = std::move(results_.front());
            results_.pop_front();
        }
        upload(r);
    }
    computeScales(view);
    visible_ = 0;
    for (int i = 0; i < static_cast<int>(bodies_.size()); ++i) {
        Body& b = bodies_[static_cast<size_t>(i)];
        if (sim_->system().body(i).terrain == TerrainKind::None) continue;
        for (Tile* t : b.draw) {
            if (t->land) t->land->setActive(false);
            if (t->water) t->water->setActive(false);
        }
        b.draw.clear();
        for (int f = 0; f < 6; ++f) select(i, {static_cast<int8_t>(f), 0, 0, 0}, view);
        const float s = static_cast<float>(b.scale);
        for (Tile* t : b.draw) {
            // Pozycja kafla względem kamery (double), pomniejszona wokół kamery, dopiero potem float.
            const Vec3 p = view.eye + toFloat((t->center - b.camera) * b.scale);
            for (Entity* e : {t->land, t->water}) {
                if (!e) continue;
                e->setActive(true);
                e->transform().position = p;
                e->transform().scale = {s, s, s};
                ++visible_;
            }
        }
    }
    collectGarbage();
    std::lock_guard<std::mutex> lock(mutex_);
    pendingCount_ = static_cast<int>(jobs_.size() + results_.size());
}

// Co 60 klatek zwalnia kafle nieużywane od 600 klatek (siatki z MeshManager, encje do puli). Dwa najgrubsze poziomy
// zostają zawsze - z nich rysujemy planetę z daleka i podczas budowy drobniejszych.
void PlanetRenderer::collectGarbage() {
    if (frame_ % 60 != 0) return;
    for (Body& b : bodies_) {
        for (auto it = b.tiles.begin(); it != b.tiles.end();) {
            Tile& t = it->second;
            if (t.state == Tile::State::Queued || t.key.level <= 1 || frame_ - t.lastUsed < 600) {
                ++it;
                continue;
            }
            if (t.land) engine_->getMeshManager()->removeMesh(t.name + "_l");
            if (t.water) engine_->getMeshManager()->removeMesh(t.name + "_w");
            b.draw.erase(std::remove(b.draw.begin(), b.draw.end(), &t), b.draw.end());
            releaseEntity(t.land);
            releaseEntity(t.water);
            it = b.tiles.erase(it);
        }
    }
}

void PlanetRenderer::applyAtmosphere(AtmosphereFeature& air, const ViewState& view) const {
    (void)view;
    std::vector<int> order;
    for (int i = 0; i < static_cast<int>(bodies_.size()); ++i) {
        if (sim_->system().body(i).terrain != TerrainKind::None) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) { return bodies_[static_cast<size_t>(a)].distance < bodies_[static_cast<size_t>(b)].distance; });
    std::vector<AtmospherePlanet> planets;
    for (int k = static_cast<int>(order.size()) - 1; k >= 0; --k) {
        const int i = order[static_cast<size_t>(k)];
        const CelestialBody& cb = sim_->system().body(i);
        if (cb.atmosphere.height <= 0.0 || bodies_[static_cast<size_t>(i)].distance > cb.radius * 400.0) continue;
        AtmospherePlanet p;
        p.center = toFloat(-bodies_[static_cast<size_t>(i)].camera);
        p.radius = static_cast<float>(cb.radius);
        p.height = static_cast<float>(cb.atmosphere.height * 1.35);
        p.scaleHeight = static_cast<float>(cb.atmosphere.scaleHeight);
        if (cb.terrain == TerrainKind::Home) {
            p.rayleigh = {1.05e-5f, 2.45e-5f, 6.0e-5f};
            p.mie = 4.0e-6f;
            p.mieG = 0.78f;
        } else if (cb.terrain == TerrainKind::Storm) {   // olbrzym: zielononiebieska mgła
            p.rayleigh = {0.9e-5f, 2.2e-5f, 2.6e-5f};
            p.mie = 9.0e-6f;
            p.mieG = 0.75f;
        } else {
            p.rayleigh = {4.6e-5f, 2.5e-5f, 1.15e-5f};
            p.mie = 4.0e-6f;
            p.mieG = 0.70f;
        }
        planets.push_back(p);
    }
    air.setPlanets(planets);
    const Body& b0 = bodies_[static_cast<size_t>(order[0])];
    const double z2 = order.size() > 1 ? bodies_[static_cast<size_t>(order[1])].zoneEnd : b0.zoneEnd;
    const double s2 = order.size() > 1 ? bodies_[static_cast<size_t>(order[1])].scale : 1.0;
    air.setScaleZones(b0.scale < 1.0 ? static_cast<float>(kScaleStart * 0.9) : 1e9f, static_cast<float>(b0.zoneEnd),
                      static_cast<float>(1.0 / b0.scale), static_cast<float>(z2), static_cast<float>(1.0 / s2));
}

} // namespace space
