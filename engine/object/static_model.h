#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "core/asset_registry.h"
#include "core/math.h"
#include "scene/mesh_component.h"
#include "core/mesh_lod.h"

namespace engine3d {

class Engine;
class Entity;
class Scene;

// Część modelu: siatka z własnym materiałem (model 3DS / glTF ma ich zwykle kilka - pień, liście...).
struct StaticModelPart {
    std::string meshName;
    MaterialHandle material;
    std::shared_ptr<const MeshData> cpuMesh;   // kopia siatki w pamięci (budowa LOD); wspólna dla kopii modelu
    std::vector<MeshLod> lods;                 // poziomy szczegółów (addStaticModelLods), kopiowane do MeshComponent
};

// Poziom szczegółów modelu: od odległości `distance` od kamery siatki uproszczone ustawieniami `mesh`
// (mesh_lod.h). clusterCell podaje się jako ułamek wysokości modelu - te same ustawienia pasują do modeli
// w różnej skali pliku. hide = true: od tej odległości modelu nie rysujemy (mesh pomijane).
struct StaticModelLodLevel {
    float distance = 0.0f;
    MeshLodSettings mesh{};
    float clusterCellOfHeight = 0.0f;   // bok komórki grupowania = ułamek wysokości modelu (0 - bez grupowania)
    bool hide = false;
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

// Dodaje poziomy szczegółów do wszystkich części modelu (rosnąco po distance): buduje uproszczone siatki
// (buildMeshLod) i ładuje je do MeshManager pod nazwą części + "_lodN". Odległości są w jednostkach świata -
// dobiera je gra (zależą od skali, w jakiej stawia model). Wypisuje do logu liczbę trójkątów poziomów.
void addStaticModelLods(Engine& engine, StaticModel& model, const std::vector<StaticModelLodLevel>& levels);

// Instancja modelu: encja-korzeń z transformacją i pierwszą częścią modelu (zwracana), kolejne części to jej dzieci.
// Części są oznaczone MeshComponent::stationary (renderer grupuje je w komórki) - przesunięcie korzenia jest
// dozwolone (obiekt wraca wtedy do zwykłej ścieżki renderu), ale nie podmiana siatki części.
// name musi być unikalna w scenie. castShadows = false dla drobnej roślinności (tańsze cienie).
Entity* spawnStaticModel(Scene& scene, const StaticModel& model, const std::string& name, const Vec3& position,
                         const Vec3& rotation = {0.0f, 0.0f, 0.0f}, const Vec3& scale = {1.0f, 1.0f, 1.0f},
                         bool castShadows = true);

} // namespace engine3d
