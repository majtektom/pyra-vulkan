#pragma once
#include <cstdlib>
#include <algorithm>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

#include "core/env.h"
#include "core/math.h"
#include "render/render_feature.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

namespace engine3d {

class Renderer;

struct LocalFogVolume {
    Vec3 center{0.0f, 0.0f, 0.0f};
    float density = 0.004f;
    Vec3 halfExtents{100.0f, 20.0f, 100.0f};
    float edgeFade = 0.25f;
};

class VolumetricFogRenderer : public IRenderFeature {
public:
    // Kolumny i wiersze siatki to te liczby podzielone przez GraphicsQualityPreset::fogGridDivisor (wysoka: 160 x 90).
    static constexpr uint32_t kFroxelBaseX = 320;
    static constexpr uint32_t kFroxelBaseY = 180;
    static constexpr uint32_t kFroxelZ = 64;
    static constexpr uint32_t kMaxLocalVolumes = 32;

    VolumetricFogRenderer();
    ~VolumetricFogRenderer() override;

    void init(Renderer* renderer) override;
    void preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    // Obliczenie wolumenu po cieniach i G-Bufferze: froxele czytają mapę cieni słońca (promienie słońca), a głębokość sceny
    // mówi, jak daleko w głąb trzeba je liczyć.
    void beforeLighting(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return enabled_ && ready_; }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::AfterTransparent; }

    void configure(const std::string& shaderDir);
    void cleanup(VkDevice device);
    void setEnabled(bool e) { enabled_ = e; }
    void setFogDensity(float d) { fogDensity_ = d; }
    void setHeightFalloff(float f) { fogHeightFalloff_ = f; }
    void setSeaLevel(float s) { seaLevel_ = s; }
    void setFogRadius(float r) { fogRadius_ = r; }
    // Tafla ogranicza długość promienia mgły bez nadpisywania głębi dna potrzebnej oceanowi.
    void setWaterLevel(float level) { waterLevel_ = level; hasWater_ = true; }
    void setFogColor(const Vec3& color) { fogColor_ = color; }
    // Kierunek promieni słońca (od słońca do sceny), jak SceneLight::direction światła kierunkowego.
    void setSunDirection(const Vec3& direction) { sunDirection_ = normalize(direction); }
    // Promienie słońca: mgła w cieniu (drzew, gór) dostaje tylko światło nieba, oświetlona - też słońce.
    // ENGINE_FOG_SHADOWS=0 wyłącza przy starcie (porównania).
    void setSunShadows(bool enabled) { sunShadows_ = enabled; }
    // Poświata świateł lokalnych (lampy, ogniska) w mgle - z list klastrów świateł, bez cieni. 1 = rozpraszanie
    // fizyczne (w rzadkiej mgle prawie niewidoczne), więcej - wyraźniejsze kule światła; 0 wyłącza.
    // ENGINE_FOG_LIGHTS=<siła> wygrywa z grą (porównania).
    void setLocalLightGlow(float strength) { if (!env::isSet("ENGINE_FOG_LIGHTS")) localLightGlow_ = std::max(strength, 0.0f); }
    [[nodiscard]] float localLightGlow() const { return localLightGlow_; }
    bool sunShadows() const { return sunShadows_; }
    void setLocalVolumes(std::vector<LocalFogVolume> volumes);
    const std::vector<LocalFogVolume>& localVolumes() const { return localVolumes_; }
    const Vec3& getSunDirection() const { return sunDirection_; }

private:
    void createVolumeTexture(VkDevice device);
    void createLocalVolumeBuffers();
    void createComputePipelines(VkDevice device);
    void createCompositePipeline(VkDevice device);
    void createDescriptorSet(VkDevice device);
    void writeVolumeDescriptor(VkDevice device);
    [[nodiscard]] VkExtent2D wantedGrid() const;
    void ensureVolumeSize();

    std::string name_;
    bool enabled_ = false;
    bool ready_ = false;
    Renderer* renderer_ = nullptr;
    std::string shaderDir_;

    VkPipelineLayout computePipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline computePipeline_ = VK_NULL_HANDLE;
    VkPipeline columnDepthPipeline_ = VK_NULL_HANDLE, columnSpreadPipeline_ = VK_NULL_HANDLE;   // zasięg sceny w kolumnach
    VkDescriptorSetLayout computeDescriptorSetLayout_ = VK_NULL_HANDLE;

    VkPipelineLayout compositePipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline compositePipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout compositeDescriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet compositeDescriptorSet_ = VK_NULL_HANDLE;

    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;

    VulkanImage volumeImage_;
    VkImageView volumeImageView_ = VK_NULL_HANDLE;
    VulkanImage columnDepthImage_;   // 2 x froxelX_ na froxelY_, zawsze w układzie GENERAL (columnDepth w fog_volume.slang)
    VkImageView columnDepthView_ = VK_NULL_HANDLE;
    uint32_t gbufferDepthIndex_ = 0;
    uint32_t froxelX_ = 0, froxelY_ = 0;   // rozmiar obrazu froxeli
    VulkanSampler volumeSampler_;
    std::array<std::unique_ptr<VulkanBuffer>, kFramesInFlight> localVolumeBuffers_;

    float fogDensity_ = 0.002f;
    float fogHeightFalloff_ = 0.004f;
    float seaLevel_ = 0.0f;
    float fogRadius_ = 1500.0f;
    float waterLevel_ = 0.0f;
    bool hasWater_ = false;
    bool sunShadows_ = true;
    float localLightGlow_ = 1.0f;
    Vec3 fogColor_{0.575f, 0.68f, 0.88f};
    Vec3 sunDirection_ = normalize(Vec3{0.32f, -0.77f, 0.56f}); // ~50° nad horyzontem
    std::vector<LocalFogVolume> localVolumes_;
    uint64_t localVolumesVersion_ = 1;                           // rośnie przy setLocalVolumes
    std::array<uint64_t, kFramesInFlight> localVolumesUploaded_{}; // wersja w buforze każdej klatki
};

} // namespace engine3d
