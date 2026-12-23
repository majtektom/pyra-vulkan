#pragma once

#include <string>
#include <vector>
#include <memory>

#include "core/component.h"
#include "core/types.h"
#include "render/render_types.h"

namespace engine3d {

// Poziom szczegółów siatki (LOD): od odległości fromDistance od kamery rysujemy meshName zamiast siatki głównej.
// Pusta nazwa = od tej odległości obiektu nie rysujemy wcale (np. trawa w oddali).
// material - własny materiał poziomu (impostor: atlas zamiast tekstur modelu); pusty = materiał komponentu.
struct MeshLod {
    std::string meshName;
    float fromDistance = 0.0f;
    MaterialHandle material{};
    std::shared_ptr<MaterialInstance> materialInstance;   // ustawia ekstrakcja z `material` (jak w komponencie)
};

class MeshComponent : public Component {
public:
    MeshComponent();
    explicit MeshComponent(const std::string& meshName);
    explicit MeshComponent(const MeshData& meshData);

    // viewPoint - pozycja kamery do wyboru poziomu LOD (nullptr: zawsze siatka główna);
    // lodScale mnoży odległości poziomów (ustawienie jakości, ENGINE_LOD_SCALE);
    // lodFade = false - przeskok poziomów bez płynnego przejścia (ENGINE_LOD_FADE=0).
    void collectRenderPackets(std::vector<RenderPacket>& packets, MeshManager& meshManager,
                              const Vec3* viewPoint = nullptr, float lodScale = 1.0f, bool lodFade = true);

    // Wybrany poziom szczegółów: siatka `from` (0 - główna, k - lods[k-1]), a w strefie przejścia (fade > 0)
    // także następna; fade = postęp przejścia 0..1.
    struct LodChoice {
        size_t from = 0;
        float fade = 0.0f;
    };
    [[nodiscard]] LodChoice chooseLod(float distance, float lodScale, bool allowFade) const;
    // Nazwa siatki poziomu (0 - główna, k - lods[k-1]; pusta - nie rysować).
    [[nodiscard]] const std::string& lodMeshName(size_t level) const {
        return level == 0 ? meshName : lods[level - 1].meshName;
    }

    std::string meshName;
    std::vector<MeshLod> lods;   // dalsze poziomy szczegółów, rosnąco po fromDistance (core/mesh_lod.h buduje siatki)
    // Szerokość strefy płynnego przejścia jako ułamek odległości poziomu (0,15: poziom od 100 przechodzi na
    // odcinku 92,5..107,5). 0 - przeskok.
    float lodFadeFraction = 0.15f;
    MeshData meshData;
    MaterialHandle materialHandle{};
    bool castShadows = true;
    // Obiekt stoi w miejscu i nie zmienia siatki (drzewo, skała, dom z mapy): renderer może trzymać go w komórce
    // i odrzucać całą grupą (scene/render_cells.h). Przesunięcie jest wykrywane - obiekt wraca wtedy do zwykłej
    // ścieżki - ale zmiana meshName/lods w komórce nie (stare granice). spawnStaticModel ustawia true.
    bool stationary = false;
    bool layerBlendEnabled = false;
    uint32_t layerCount = 0;
    std::array<TextureHandle, kMaxTerrainLayers> layerTextureHandles{};
    std::array<TextureHandle, kMaxTerrainLayers> layerMaskHandles{};
    float layerWorldSize = 1.0f;

    std::shared_ptr<MaterialInstance> materialInstance;
    VkBuffer skinVertexBuffer = VK_NULL_HANDLE;
    VkBuffer boneBuffer = VK_NULL_HANDLE;
    VkDeviceSize boneOffset = 0;
    VkDeviceSize boneRange = 0;
    // Postać z kośćmi: pudełko siatki w bieżącej pozie (układ encji) i największa skala kości. Ustawia je
    // GltfSkinnedInstance::setJointMatrices; bez nich postać jest rysowana zawsze, także poza kadrem.
    bool hasPoseBounds = false;
    Vec3 poseBoundsMin{}, poseBoundsMax{};
    float poseScale = 1.0f;

private:
    // Jedna paczka poziomu `level` (0 - siatka główna; lodFade, shadows - jak w RenderPacket).
    void emitPacket(std::vector<RenderPacket>& packets, MeshManager& meshManager, size_t level, float lodFade,
                    bool shadows);

    std::shared_ptr<TerrainSurface> surface_;   // warstwy tekstur dla paczek (gdy layerBlendEnabled)
};

} // namespace engine3d
