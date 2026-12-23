#pragma once

#include <vector>

namespace engine3d {
class Engine;
class Entity;
class Scene;
class Terrain;
struct LightComponent;
}

namespace ocean_demo {

/**
 * Lampy na brzegu zatoki: migoczące pochodnie tuż przy wodzie i halogeny na masztach skierowane na taflę. Pokazują, jak
 * woda zachowuje się przy światłach innych niż słońce: odblaski na falach, rozświetlona toń, odbicie samej lampy.
 */
class ShoreLamps {
public:
    // Szuka brzegu wokół zatoki i stawia lampy (siatki, materiały, światła).
    ShoreLamps(engine3d::Engine& engine, engine3d::Scene& scene, const engine3d::Terrain& terrain);

    // Zapala albo gasi wszystkie lampy (słupy zostają).
    void setEnabled(bool enabled);
    // Migotanie pochodni.
    void update(float time);

private:
    std::vector<engine3d::Entity*> glowing_;             // światła i świecące części (płomień, szyba halogenu)
    std::vector<engine3d::LightComponent*> torches_;
};

}  // namespace ocean_demo
