#pragma once

#include <array>
#include <string>
#include <vector>

#include "core/asset_registry.h"
#include "core/math.h"

namespace engine3d {

class Engine;
class Entity;
class Scene;

// Część modelu: siatka z własnym materiałem (model 3DS / glTF ma ich zwykle kilka - pień, liście...).
struct StaticModelPart {
    std::string meshName;
    MaterialHandle material;
};

/**
 * @brief Model statyczny wczytany raz (siatki + materiały na GPU), stawiany w scenie w wielu kopiach.
 *
 *   StaticModel oak = loadStaticModel(engine, "assets/models/gLTF/oaktree.gltf");
 *   const float s = 14.0f / oak.height();                 // drzewo ma mieć 14 jednostek wysokości
 *   spawnStaticModel(*scene, oak, "oak_1", pos, {0, yaw, 0}, {s, s, s});
 *
 * boundsMin / boundsMax - prostopadłościan otaczający w jednostkach pliku (przed skalą): pozwala dobrać skalę
 * i podnieść model, którego początek układu nie leży u podstawy (footOffset()).
 */
struct StaticModel {
    std::vector<StaticModelPart> parts;
    Vec3 boundsMin{0.0f, 0.0f, 0.0f};
    Vec3 boundsMax{0.0f, 0.0f, 0.0f};

    [[nodiscard]] bool valid() const { return !parts.empty(); }
    [[nodiscard]] float height() const { return boundsMax.y - boundsMin.y; }
    // O ile podnieść model (przed skalą), żeby jego spód stał na ziemi.
    [[nodiscard]] float footOffset() const { return -boundsMin.y; }
    // Środek podstawy (w układzie pliku): stare modele 3DS mają początek układu daleko od samego obiektu.
    [[nodiscard]] Vec3 baseCenter() const {
        return {(boundsMin.x + boundsMax.x) * 0.5f, boundsMin.y, (boundsMin.z + boundsMax.z) * 0.5f};
    }
};

// Model 3DS: materiały z pliku (tekstury obok modelu), fallbackTexture - gdy model nie ma własnej.
// disableAlpha - model rysowany jako nieprzezroczysty (bez przezroczystości z tekstury).
StaticModel loadStaticModel3ds(Engine& engine, const std::string& path, const std::string& fallbackTexture = {},
                               bool disableAlpha = false);
// Statyczny glTF / GLB: materiały PBR z teksturami z pliku albo osadzonymi.
StaticModel loadStaticModelGltf(Engine& engine, const std::string& path);
// Plik glTF z wieloma osobnymi obiektami (np. zestaw roślin): każda siatka jako osobny model z własnymi granicami.
std::vector<StaticModel> loadStaticModelGltfPieces(Engine& engine, const std::string& path);
// Wybór formatu po rozszerzeniu (.3ds / .gltf / .glb).
StaticModel loadStaticModel(Engine& engine, const std::string& path);

// Kopia modelu z zabarwionymi materiałami (kolor mnożony przez `color`) - np. szary model rośliny bez tekstur
// jako zielony krzew. Siatki są wspólne, nowe są tylko materiały (nazwa + suffix).
StaticModel tintStaticModel(Engine& engine, const StaticModel& model, const std::array<float, 4>& color, const std::string& suffix);

// Instancja modelu: encja-korzeń z transformacją (zwracana) i pod nią po jednej encji na część.
// name musi być unikalna w scenie. castShadows = false dla drobnej roślinności (tańsze cienie).
Entity* spawnStaticModel(Scene& scene, const StaticModel& model, const std::string& name, const Vec3& position,
                         const Vec3& rotation = {0.0f, 0.0f, 0.0f}, const Vec3& scale = {1.0f, 1.0f, 1.0f},
                         bool castShadows = true);

} // namespace engine3d
