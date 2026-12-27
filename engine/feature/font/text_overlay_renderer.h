#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

#include "render/renderer.h"
#include "core/types.h"
#include "feature/font/font_atlas_loader.h"
#include "render/overlay_vertex.h"
#include "render/render_feature.h"

#include "render/backend/vulkan_image.h"
#include "render/backend/resource_retirement.h"
#include "render/backend/vulkan_resources.h"

namespace engine3d {

class Renderer;

using TextVertex = OverlayVertex;

static constexpr uint32_t kTxtMaxFrames = Renderer::kMaxFrames;

class TextOverlayRenderer : public IRenderFeature {
public:
    struct Label {
        std::string text;
        float x, y, scale;
        std::array<float, 4> color;
        float screenWidth, screenHeight;
        float depth = 0.0f;
    };

    TextOverlayRenderer();
    ~TextOverlayRenderer() override;

    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return ready_ && fontLoaded_; }
    const std::string& getName() const override { static std::string name = "TextOverlayRenderer"; return name; }
    Stage getStage() const override { return Stage::Overlay; }

    void cleanup();
    void loadFont(const FontAsset& fontAsset);

    void addText(const std::string& text, float x, float y, float scale,
                 const std::array<float, 4>& color, float screenWidth, float screenHeight, float depth = 0.0f);
    void clearTexts();
    // Szerokość napisu w pikselach (dla glifów jeszcze nie w atlasie - szacunek).
    [[nodiscard]] float measureText(const std::string& text, float scale) const;
    // Wysokość wczytanej czcionki w pikselach (z loadFont); 0 - brak czcionki.
    [[nodiscard]] float fontHeight() const { return fontLoaded_ ? static_cast<float>(fontAtlas_.pixelHeight) : 0.0f; }
    void buildTexts(uint32_t frameIndex);
    void recordDrawCommands(VkCommandBuffer commandBuffer, uint32_t frameIndex) const;

    [[nodiscard]] VkPipelineLayout getPipelineLayout() const { return pipelineLayout_; }
    [[nodiscard]] bool isReady() const { return ready_ && fontLoaded_; }
    [[nodiscard]] bool isPipelineReady() const { return ready_; }

private:
    void ensureGlyphs();
    void deleteVertexBuffer(uint32_t frameIndex);
    void uploadFontAtlas();
    void releaseFontResources();
    void retireFontResources();
    void collectRetiredFontResources();

    bool ready_ = false;
    bool fontLoaded_ = false;
    std::vector<Label> labels_;
    std::vector<TextVertex> vertices_;   // pamięć między klatkami - bez alokacji na każdy napis
    Renderer* renderer_ = nullptr;

    VkDevice device_ = VK_NULL_HANDLE;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;

    VulkanImage fontImage_;
    VkImageView fontImageView_ = VK_NULL_HANDLE;
    VulkanSampler fontSampler_;
    struct RetiredFontResources {
        VulkanImage image;
        VulkanSampler sampler;
        vk::ResourceRetirement retirement;
    };
    std::vector<RetiredFontResources> retiredFontResources_;

    std::array<std::unique_ptr<VulkanBuffer>, kTxtMaxFrames> vertexBuffer_{};
    std::array<VkDeviceSize, kTxtMaxFrames> vertexBufferCapacity_{};
    uint32_t vertexCount_ = 0;

    FontAtlasData fontAtlas_;
    FontAsset fontAsset_;
    std::set<uint32_t> wantedCodepoints_;
};

} // namespace engine3d
