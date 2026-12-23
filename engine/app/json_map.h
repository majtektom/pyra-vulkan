#pragma once

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "core/math.h"
#include "core/types.h"
#include "object/model_md2.h"

namespace engine3d {

class Engine;
class Scene;
class SkydomeRenderer;
class OceanRenderer;
class VolumetricFogRenderer;
class GltfSkinnedModel;
class GltfSkinnedInstance;

/**
 * Mapa z pliku JSON: wczytuje ją do sceny i trzyma to, co mapa wnosi poza encjami - niebo, ocean, mgłę wolumetryczną
 * i modele animowane. Silnik ma jedną (Engine::map); wczytanie następnej mapy usuwa elementy poprzedniej.
 *
 * Ustawienia mgły (włączona, poświata lamp) należą do gry, nie do mapy - zostają po wczytaniu następnej.
 * Opis sekcji pliku: json_map.cpp.
 */
class JsonMap {
public:
    explicit JsonMap(Engine& engine);
    ~JsonMap();
    JsonMap(const JsonMap&) = delete;
    JsonMap& operator=(const JsonMap&) = delete;

    // Wczytuje mapę do sceny. false - nie ma pliku albo jest błędny (powód w logu).
    bool load(const std::string& path, Scene* scene);
    // Usuwa elementy mapy (niebo, ocean, mgłę, modele animowane). Encje zostają - należą do sceny.
    void clear();
    // Animacje modeli mapy (szkielety glTF i klatki MD2) - raz na klatkę, na wątkach silnika.
    void animate(float dt);

    // Niebo i ocean mapy; puste, gdy mapa ich nie ma.
    [[nodiscard]] std::shared_ptr<SkydomeRenderer> skydome() const { return skydome_; }
    [[nodiscard]] std::shared_ptr<OceanRenderer> ocean() const { return ocean_; }

    // Mgła wolumetryczna mapy (pas przy ziemi i w dolinach) - osobno od odległościowej (Renderer::setFogEnabled).
    void setVolumetricFogEnabled(bool enabled);
    [[nodiscard]] bool isVolumetricFogEnabled() const { return fogEnabled_; }
    // Siła poświaty lamp i ognisk w mgle (mapa JSON: fog.lightGlow).
    void setVolumetricFogLightGlow(float strength);
    // Barwa mgły i kierunek słońca, które ona rozprasza - podaje je silnik.
    void setVolumetricFogColor(const Vec3& color);
    void setSunDirection(const Vec3& direction);

private:
    // Postać MD2: siatka liczona co klatkę z modelu (klatki kluczowe) i stanu animacji.
    struct Md2Character {
        std::string meshName;
        Md2ModelData model;
        Md2AnimationState animation;
        MeshData result;   // wynik z bieżącej klatki; pole, bo pamięć wierzchołków zostaje między klatkami
    };

    // Sekcje pliku mapy.
    void loadAtmosphere(const nlohmann::json& root);
    void loadSky(const nlohmann::json& root, Scene& scene);
    void loadOcean(const nlohmann::json& root);
    void loadVolumetricFog(const nlohmann::json& root);
    void loadCamera(const nlohmann::json& root, Scene& scene);
    void load3dsModels(const nlohmann::json& root, Scene& scene);
    void loadMd2Characters(const nlohmann::json& root, Scene& scene);
    void loadGltfModels(const nlohmann::json& root, Scene& scene);
    void loadSkinnedModels(const nlohmann::json& root, Scene& scene);

    Engine& engine_;
    std::shared_ptr<SkydomeRenderer> skydome_;
    std::shared_ptr<OceanRenderer> ocean_;
    std::shared_ptr<VolumetricFogRenderer> fog_;
    bool fogEnabled_ = true;
    float fogLightGlow_ = 1.0f;
    std::vector<Md2Character> md2Characters_;
    // Instancje trzymają wskaźnik do modelu - modele przed instancjami (niszczone po nich).
    std::vector<std::unique_ptr<GltfSkinnedModel>> skinnedModels_;
    std::vector<std::unique_ptr<GltfSkinnedInstance>> skinnedInstances_;
};

} // namespace engine3d
