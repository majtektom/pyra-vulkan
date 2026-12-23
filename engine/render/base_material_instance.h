#pragma once

#include <array>
#include "render/render_types.h"
#include "render/material_compiler.h"

namespace engine3d {

class BaseMaterialInstance : public MaterialInstance {
public:
    BaseMaterialInstance(const Material& data, MaterialCompiler* compiler)
        : data_(data), compiler_(compiler), params_(makeShaderParams(data)) {}

    // Pola materiału -> parametry shadera (liczone raz: materiał instancji się nie zmienia, a paczka pyta co klatkę).
    static MaterialShaderParams makeShaderParams(const Material& m) {
        MaterialParamValues v;
        const float k = m.emissionStrength;
        v.emissive = {m.emissionColor[0] * k, m.emissionColor[1] * k, m.emissionColor[2] * k};
        v.emissiveTexture = {m.emissionTextureColor[0] * k, m.emissionTextureColor[1] * k, m.emissionTextureColor[2] * k};
        v.uvScale = m.uvScale;
        v.uvOffset = m.uvOffset;
        v.uvScroll = m.uvScrollSpeed;
        v.transmission = m.transmission;
        v.ior = m.ior;
        v.refractionStrength = m.refractionStrength;
        v.triplanarScale = m.triplanarScale;
        v.dispersion = m.dispersion;
        v.subsurface = m.subsurface;
        v.sheenColor = m.sheenColor;
        v.sheenRoughness = m.sheenRoughness;
        v.iridescence = m.iridescence;
        v.iridescenceThickness = m.iridescenceThickness;
        v.anisotropy = m.anisotropy;
        v.anisotropyRotation = m.anisotropyRotation;
        v.displacementHeight = m.displacementHeight;
        v.displacementMidLevel = m.displacementMidLevel;
        v.tessellationEdgePixels = m.tessellationEdgePixels;
        v.tessellationMaxFactor = m.tessellationMaxFactor;
        MaterialShaderParams p;
        p.packed = packMaterialParams(v);
        p.clearcoat = m.clearcoat;
        p.clearcoatRoughness = m.clearcoatRoughness;
        p.impostorCards = m.impostorCards;
        p.transmissive = m.transmission > 0.0f;
        p.forwardShading = m.subsurface > 0.0f || m.iridescence > 0.0f || m.anisotropy > 0.0f ||
                           m.sheenColor[0] + m.sheenColor[1] + m.sheenColor[2] > 0.0f;
        return p;
    }

    const VulkanPipeline& getPipeline() const override {
        return compiler_->getOrCreatePipeline(data_);
    }
    
    bool isTransparent() const override { 
        return data_.blendMode != BlendMode::Disabled; 
    }

    // Wariant materiału: bez mieszania i bez zapisu koloru, z zapisem głębokości (ten sam shader wierzchołków,
    // więc głębokość jest identyczna jak w przebiegu przezroczystym).
    const VulkanPipeline* getDepthPrepassPipeline() const override {
        if (!data_.depthPrepass || data_.blendMode == BlendMode::Disabled) return nullptr;
        Material depthOnly = data_;
        depthOnly.blendMode = BlendMode::Disabled;
        depthOnly.depthWrite = true;
        depthOnly.colorWrite = false;
        depthOnly.depthPrepass = false;
        return &compiler_->getOrCreatePipeline(depthOnly);
    }

    TextureHandle getDiffuseHandle() const override {
        return data_.textureHandle;
    }

    float getBumpIntensity() const override {
        return data_.bumpIntensity;
    }

    std::array<float,4> getColor() const override {
        return data_.color;
    }

    int getRenderPriority() const override {
        return data_.renderPriority;
    }

    float getMetallicFactor() const override {
        return data_.metallicFactor;
    }

    float getRoughnessFactor() const override {
        return data_.roughnessFactor;
    }

    float getAlphaCutoff() const override { return data_.alphaCutoff; }

    bool isDoubleSided() const override { return data_.cullMode == CullMode::Disabled; }

    TextureHandle getMetallicRoughnessHandle() const override {
        return data_.metallicRoughnessTextureHandle;
    }

    TextureHandle getOcclusionHandle() const override {
        return data_.occlusionTextureHandle;
    }

    TextureHandle getEmissiveHandle() const override {
        return data_.emissiveTextureHandle;
    }

    // Parametry shadera (emisja, UV, szkło, lakier, meszek...) - spakowane raz, w konstruktorze.
    MaterialShaderParams getShaderParams() const override { return params_; }

    TextureHandle getNormalHandle() const override {
        return data_.normalMapHandle;
    }
    // Paralaksa: mapa wysokości i głębokość reliefu (Material::heightMapHandle, parallaxDepth).
    TextureHandle getHeightMapHandle() const override { return data_.heightMapHandle; }
    float getParallaxDepth() const override { return data_.parallaxDepth; }
    // Przemieszczenie tylko z mapą wysokości (bez niej shader nie ma czego czytać).
    float getDisplacementHeight() const override {
        return data_.heightMapHandle.isValid() ? data_.displacementHeight : 0.0f;
    }
    // Teselację ma materiał, któremu MaterialManager::add wybrał program "displacement" (relief lub wygładzanie).
    bool isTessellated() const override { return data_.shaderProgram == "displacement"; }

private:
    Material data_;
    MaterialCompiler* compiler_;
    MaterialShaderParams params_;
};

} // namespace engine3d
