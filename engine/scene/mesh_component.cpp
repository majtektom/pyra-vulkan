#include "scene/mesh_component.h"

#include <algorithm>
#include <cmath>
#include "core/entity.h"
#include "render/mesh_manager.h"

namespace engine3d {

MeshComponent::MeshComponent() : Component("Mesh") {}

MeshComponent::MeshComponent(const std::string& meshName)
    : Component("Mesh"), meshName(meshName) {}

MeshComponent::MeshComponent(const MeshData& meshData)
    : Component("Mesh"), meshData(meshData) {}

// Wybór poziomu szczegółów wg odległości: poziom k zaczyna się od lods[k].fromDistance (razy lodScale). Wokół każdej
// granicy jest strefa przejścia (lodFadeFraction granicy) - w niej `fade` rośnie 0..1 i shader miesza dwa poziomy
// ditheringiem (część pikseli z jednego, część z drugiego) zamiast nagłego przeskoku.
MeshComponent::LodChoice MeshComponent::chooseLod(float distance, float lodScale, bool allowFade) const {
    LodChoice choice;
    for (size_t k = 0; k < lods.size(); ++k) {
        const float boundary = lods[k].fromDistance * lodScale;
        const float width = allowFade ? boundary * lodFadeFraction : 0.0f;
        const float start = boundary - 0.5f * width;
        if (distance >= start + width) {   // za strefą przejścia - cały następny poziom
            choice.from = k + 1;
            continue;
        }
        if (width > 0.0f && distance > start) choice.fade = (distance - start) / width;   // w strefie przejścia
        break;
    }
    return choice;
}

void MeshComponent::collectRenderPackets(std::vector<RenderPacket>& packets, MeshManager& meshManager,
                                         const Vec3* viewPoint, float lodScale, bool lodFade) {
    if (!isActive() || !owner) return;
    if (!viewPoint || lods.empty()) {
        emitPacket(packets, meshManager, 0, 0.0f, castShadows);
        return;
    }
    // LOD: odległość od początku układu obiektu (np. podstawy drzewa) - ten sam poziom dostaje ekran i mapy cieni.
    const Matrix4& world = owner->transform().getWorldMatrix();
    const Vec3 d = Vec3{world.values[12], world.values[13], world.values[14]} - *viewPoint;
    LodChoice lod = chooseLod(std::sqrt(dot(d, d)), lodScale, lodFade);
    // Postęp przejścia w 32 krokach: paczki tej samej siatki z tym samym krokiem mają identyczne push constants,
    // więc renderer łączy je instancingiem (inaczej każde przechodzące drzewo to osobne rysowanie).
    lod.fade = std::round(lod.fade * 32.0f) / 32.0f;
    if (lod.fade >= 1.0f) {
        lod = {lod.from + 1, 0.0f};
    }
    if (lod.fade <= 0.0f) {
        emitPacket(packets, meshManager, lod.from, 0.0f, castShadows);
        return;
    }
    // Strefa przejścia: oba poziomy, dopełniające się wzory ditheringu (shared/object/lod_fade.slang). Cień rzuca tylko
    // jeden z nich (przełączenie w połowie) - dithering w mapie cieni dałby migoczący, dziurawy cień.
    emitPacket(packets, meshManager, lod.from, -lod.fade, castShadows && lod.fade < 0.5f);
    emitPacket(packets, meshManager, lod.from + 1, lod.fade, castShadows && lod.fade >= 0.5f);
}

void MeshComponent::emitPacket(std::vector<RenderPacket>& packets, MeshManager& meshManager, size_t level,
                               float lodFade, bool shadows) {
    const std::string& name = lodMeshName(level);
    if (name.empty()) return;   // poziom "nie rysuj" (obiekt za granicą widoczności)
    const GpuMesh* gpuMesh = meshManager.findMesh(name);   // bez kopii shared_ptr (wątki ekstrakcji)
    if (!gpuMesh) return;
    // Siatka instancjonowana bez instancji (np. emiter cząsteczek, który akurat nic nie wyrzuca) - nic do
    // narysowania. Bez tego rysowanie z liczbą instancji 1 pokazałoby starą cząsteczkę z bufora.
    if (gpuMesh->instanceBuffer && gpuMesh->instanceCount == 0) return;

    RenderPacket packet;
    packet.vertexBuffer = gpuMesh->vertexBuffer ? gpuMesh->vertexBuffer->handle() : VK_NULL_HANDLE;
    packet.vertexCount = gpuMesh->vertexBuffer ? static_cast<uint32_t>(gpuMesh->vertexBuffer->size() / sizeof(Vertex)) : 0u;
    packet.indexBuffer = gpuMesh->indexBuffer ? gpuMesh->indexBuffer->handle() : VK_NULL_HANDLE;
    packet.indexCount = gpuMesh->indexCount;

    // Uzywamy world matrix wyliczonej przez TransformSystem,
    // aby poprawnie wspierac hierarchie parent-child.
    packet.transform = owner->transform().getWorldMatrix();
    packet.castShadows = shadows;
    packet.lodFade = lodFade;
    // Granice: postać z kośćmi ma je z bieżącej pozy, zwykła siatka - z wierzchołków. Instancje rozsiane po świecie
    // nie mają wiarygodnych granic.
    const bool skinned = skinVertexBuffer != VK_NULL_HANDLE;
    packet.closedMesh = gpuMesh->closed;
    if (!gpuMesh->instanceBuffer && (skinned ? hasPoseBounds : gpuMesh->hasBounds)) {
        packet.hasBounds = true;
        transformBounds(packet.transform, skinned ? poseBoundsMin : gpuMesh->boundsMin,
                        skinned ? poseBoundsMax : gpuMesh->boundsMax, packet.boundsMin, packet.boundsMax);
        packet.detail = gpuMesh->detail;
        packet.detailErrorScale = maxAxisScale(packet.transform) * (skinned ? poseScale : 1.0f);
    }
    // Poziom z własnym materiałem (impostor) - jego materiał, inaczej materiał komponentu.
    const MeshLod* lod = level > 0 ? &lods[level - 1] : nullptr;
    const bool ownMaterial = lod && lod->material.isValid();
    packet.materialHandle = ownMaterial ? lod->material : materialHandle;
    const std::shared_ptr<MaterialInstance>& instance = ownMaterial ? lod->materialInstance : materialInstance;

    if (instance) {
        packet.material = instance;
        // Przemieszczenie z teselacją wypycha powierzchnię poza siatkę - granice większe o wysokość reliefu,
        // inaczej odrzucanie poza kadrem / zasłonięte ucinałoby wystające fragmenty.
        // Samo wygładzanie Phonga też lekko wybrzusza powierzchnię - zapas 5% rozmiaru granic.
        float d = instance->getDisplacementHeight();
        if (instance->isTessellated() && packet.hasBounds) {
            const Vec3 size = packet.boundsMax - packet.boundsMin;
            d += 0.05f * std::max(size.x, std::max(size.y, size.z));
        }
        if (d > 0.0f && packet.hasBounds) {
            packet.boundsMin = packet.boundsMin - Vec3{d, d, d};
            packet.boundsMax = packet.boundsMax + Vec3{d, d, d};
        }
        packet.bumpIntensity = instance->getBumpIntensity();
        packet.materialColor = instance->getColor();
        packet.renderPriority = instance->getRenderPriority();
        packet.metallicFactor = instance->getMetallicFactor();
        packet.roughnessFactor = instance->getRoughnessFactor();
        packet.doubleSided = instance->isDoubleSided();
        packet.shaderParams = instance->getShaderParams();
    }
    packet.skinVertexBuffer = skinVertexBuffer;
    packet.boneBuffer = boneBuffer;
    packet.boneOffset = boneOffset;
    packet.boneRange = boneRange;
    packet.instanceBuffer = gpuMesh->instanceBuffer ? gpuMesh->instanceBuffer->handle() : VK_NULL_HANDLE;
    packet.instanceCount = gpuMesh->instanceCount;
    if (layerBlendEnabled) {
        // Siatka z warstwami tekstur (np. teren z jednej siatki) - dane warstw we wspólnej strukturze.
        if (!surface_) surface_ = std::make_shared<TerrainSurface>();
        surface_->layerBlendEnabled = true;
        surface_->layerCount = std::min(layerCount, kMaxTerrainLayers);
        surface_->layerTextureHandles = layerTextureHandles;
        surface_->layerMaskHandles = layerMaskHandles;
        surface_->layerWorldSize = layerWorldSize;
        packet.terrain = surface_;
    }

    packets.push_back(std::move(packet));
}

} // namespace engine3d
