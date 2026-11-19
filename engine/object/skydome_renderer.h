#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "core/types.h"
#include "render/backend/vulkan_resources.h"
#include "render/render_feature.h"

namespace engine3d {

struct SkydomePushConstants {
    float cameraPosition[4];
    float time;
    float domeScale;
    float cloudCoverage;
    float cloudSpeed0;
    float cloudSpeed1;
    float cloudScale0;
    float cloudScale1;
    float sunDirX;
    float sunDirY;
    float sunDirZ;
    float sunSize;
    float _padX;
    float skyTopColor[4];
    float skyHorizonColor[4];
    float sunColor[4];
};

void computeSkyColors(float timeOfDay,
                      std::array<float, 4>& topColor,
                      std::array<float, 4>& horizonColor,
                      std::array<float, 4>& sunColorOut);

class Renderer;

class SkydomeRenderer : public IRenderFeature {
public:
    SkydomeRenderer();
    ~SkydomeRenderer() override;

    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return enabled_ && ready_; }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::BeforeOpaque; }

    // Manual config
    void configure(const SkydomeConfig& config, const std::string& shaderDir, const std::string& descName);
    void cleanup(VkDevice device);
    void setEnabled(bool e) { enabled_ = e; }
    // Czas nieba: przesuwa chmury i jednocześnie wyznacza porę dnia (render() liczy godzinę = 11 + t * 0,05).
    void setTime(float t) { time_ = t; }
    // Ustawia konkretną godzinę (0..24) - przelicza ją na czas nieba z powyższego wzoru, żeby gra z własnym
    // zegarem nie musiała go znać. Chmury płyną wtedy w tempie upływu godzin.
    void setTimeOfDay(float hours) {
        time_ = (hours - 11.0f) / 0.05f;
        config_.timeOfDay = hours;
    }
    // Czas animacji chmur i migotania gwiazd, niezależny od pory dnia (np. sekundy gry). Bez wywołania chmury
    // płyną z czasem setTime / setTimeOfDay - wtedy ich tempo zależy od tego, jak szybko mija doba.
    void setCloudTime(float t) { cloudTime_ = t; }

    bool isSunLightEnabled() const { return config_.enableSunLight; }
    Vec3 getSunDirection() const;
    Vec3 getSunColor() const;
    float getSunIntensity() const;
    float getAmbientStrength() const;
    Vec3 getAmbientColor() const;
    float getTimeOfDay() const { return config_.timeOfDay; }
    const SkydomeConfig& getConfig() const { return config_; }
    void setConfig(const SkydomeConfig& config) { config_ = config; }

    VkPipelineLayout getPipelineLayout() const { return pipelineLayout_; }

private:
    std::string name_;
    bool enabled_ = false;
    bool ready_ = false;
    SkydomeConfig config_;
    std::string shaderDir_;
    std::string descName_;
    float time_ = 0.0f;
    float cloudTime_ = -1.0f;   // < 0 - chmury płyną z time_ (jak dawniej)
    Renderer* renderer_ = nullptr;
    bool lastWireframe_ = false;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    std::unique_ptr<VulkanBuffer> vertexBuffer_;
    std::unique_ptr<VulkanBuffer> indexBuffer_;
    uint32_t indexCount_ = 0;

    void recordDrawCommands(
        VkCommandBuffer commandBuffer,
        const Vec3& cameraPosition,
        float time,
        VkDescriptorSet cloudDescriptorSet,
        const SkydomeConfig& config
    ) const;

    static constexpr int kSegments = 30;
};

}  // namespace engine3d
