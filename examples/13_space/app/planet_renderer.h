#pragma once
/**
 * planet_renderer.h - rysowanie planet: kafle terenu o szczegółowości zależnej od odległości (LOD, quadtree).
 *
 * Każda planeta to 6 ścian sześcianu; ściana dzieli się na 4, te znów na 4... tak długo, jak kafel jest blisko kamery w
 * stosunku do swojej wielkości. Geometrię kafli liczą wątki robocze (PlanetTerrain::buildTile), gotowe siatki trafiają do
 * GPU po kilkanaście na klatkę. Dopóki cztery dzieci nie są gotowe, rysujemy rodzica - nigdy nie ma dziury.
 *
 * SKALA: planeta ma 200 km promienia, a bufor głębokości float starcza na kilkadziesiąt. Gdy kamera jest wysoko, cała
 * planeta jest rysowana zmniejszona WZGLĘDEM KAMERY (bliżej i tyle samo razy mniejsza) - na ekranie wygląda identycznie.
 * Dalsze ciała dostają kolejne "półki" odległości, w kolejności od najbliższego.
 */
#include <array>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/engine.h"
#include "sim/flight_sim.h"

namespace engine3d {
class AtmosphereFeature;
class Entity;
class Scene;
class SpaceSkyFeature;
} // namespace engine3d

namespace space {

using engine3d::Engine;
using engine3d::Entity;
using engine3d::MaterialHandle;
using engine3d::Scene;

// Kamera w układzie bańki (float) i w double względem ciała odniesienia.
struct ViewState {
    Vec3 eye{}, forward{}, right{}, up{};
    float fovY = 1.0f, aspect = 1.6f;
    DVec3 eyeBody{};      // położenie kamery względem środka refBody
    int refBody = kHome;
    double time = 0.0;
};

class PlanetRenderer {
public:
    PlanetRenderer() = default;
    ~PlanetRenderer();

    void initialize(Engine& engine, Scene& scene, const FlightSim& sim);
    void update(const ViewState& view);
    // Ile kafli jeszcze czeka na policzenie (ekran ładowania, testy).
    [[nodiscard]] int pending() const { return pendingCount_; }
    [[nodiscard]] int visibleTiles() const { return visible_; }
    // Strefy skali i atmosfery bieżącej klatki (dla AtmosphereFeature).
    void applyAtmosphere(engine3d::AtmosphereFeature& air, const ViewState& view) const;
    void shutdown();

private:
    struct Tile {
        TileKey key;
        enum class State { Queued, Ready, Empty } state = State::Queued;
        DVec3 center{};
        float radius = 0.0f;         // promień kuli obejmującej (do obcinania)
        Entity* land = nullptr;
        Entity* water = nullptr;
        std::string name;
        uint64_t lastUsed = 0;
    };
    struct Job {
        int body;
        TileKey key;
        std::shared_ptr<const PlanetTerrain> terrain;
    };
    struct Result {
        int body;
        TileKey key;
        DVec3 center;
        float radius;
        engine3d::MeshData land, water;
    };
    struct Body {
        std::unordered_map<uint64_t, Tile> tiles;
        double scale = 1.0, zoneEnd = 0.0, distance = 0.0;
        DVec3 camera{};              // kamera względem środka ciała
        std::vector<Tile*> draw;
    };

    void worker();
    static Result build(const Job& job);
    Tile* request(int body, const TileKey& key);
    bool select(int body, const TileKey& key, const ViewState& view);   // true - ten obszar jest narysowany
    [[nodiscard]] bool visible(int body, const TileKey& key, const Tile* tile, const ViewState& view) const;
    void upload(Result& r);
    void collectGarbage();
    void computeScales(const ViewState& view);
    Entity* takeEntity(const std::string& mesh, MaterialHandle material);
    void releaseEntity(Entity*& e);

    Engine* engine_ = nullptr;
    Scene* scene_ = nullptr;
    const FlightSim* sim_ = nullptr;
    std::vector<std::shared_ptr<const PlanetTerrain>> terrains_;
    std::vector<Body> bodies_;
    std::vector<Entity*> freeEntities_;
    std::vector<MaterialHandle> landMaterial_;
    MaterialHandle waterMaterial_{}, starMaterial_{};
    uint64_t frame_ = 0;
    int pendingCount_ = 0, visible_ = 0, entityCounter_ = 0;

    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    std::deque<Result> results_;
    bool stop_ = false;
};

} // namespace space
