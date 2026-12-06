#include <algorithm>
#include <array>
#include <stdexcept>
#include "feature/font/text_overlay_renderer.h"
#include "render/descriptor_layouts.h"
#include "render/renderer.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "feature/font/utf8.h"

namespace engine3d {

TextOverlayRenderer::TextOverlayRenderer() = default;
TextOverlayRenderer::~TextOverlayRenderer() { cleanup(); }

// Potok napisów: prostokąty znaków z UV w atlasie, mieszanie alfa, bez zapisu głębokości (napisy na wierzchu).
void TextOverlayRenderer::init(Renderer* renderer) {
    renderer_ = renderer;
    VkDevice device = renderer_->device();
    VkFormat colorFormat = renderer_->overlayColorFormat();   // nakładka - po tonemapowaniu
    VkFormat depthFormat = renderer_->depthFormat();

    device_ = device;

    std::string shaderDir = "bin/assets/shaders/text_overlay/";
    const vk::ShaderModule vert(device, shaderDir + "text.vert.spv");
    const vk::ShaderModule frag(device, shaderDir + "text.frag.spv");

    // Set 0: atlas znaków (jeden sampler obrazu), podawany push descriptorem przy rysowaniu.
    descriptorSetLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT);

    // Napisy: przezroczystość alfa, bez cullingu, głębokość LEQUAL (etykiety w świecie chowają się za obiektami).
    pipelineLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_}, 0, 0, "text_overlay");
    pipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .vertexInput(TextVertex::bindingDescription(), TextVertex::attributeDescriptions())
        .cull(VK_CULL_MODE_NONE)
        .depth(true, true, VK_COMPARE_OP_LESS_OR_EQUAL)
        .colorFormat(colorFormat, vk::BlendMode::Alpha)
        .depthFormat(depthFormat)
        .build(device, pipelineLayout_, "text_overlay");
    ready_ = true;
}

// Co klatkę: sprzątanie starych atlasów, budowa wierzchołków ze wszystkich napisów klatki, rysowanie, wyczyszczenie listy.
void TextOverlayRenderer::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) {
    if (!ready_ || !fontLoaded_) return;
    collectRetiredFontResources();
    buildTexts(frameIndex);
    recordDrawCommands(cmd, frameIndex);
    clearTexts();
}

// Wczytuje czcionkę (SDL3_ttf rysuje znaki do atlasu) i wysyła atlas na GPU.
void TextOverlayRenderer::loadFont(const FontAsset& fontAsset) {
    fontAsset_ = fontAsset;
    fontAtlas_ = FontAtlasLoader::load(fontAsset, {});
    uploadFontAtlas();
    fontLoaded_ = true;
}

// Atlas znaków (fontAtlas_) -> obraz GPU + widok + sampler + descriptor set. Wspólne dla pierwszego wczytania
// i przebudowy po pojawieniu się nowych znaków. Piksele idą z CPU prosto do obrazu (hostImageCopy, Vulkan 1.4).
void TextOverlayRenderer::uploadFontAtlas() {
    fontImage_ = VulkanImage::create2D(renderer_->context(), fontAtlas_.atlasWidth, fontAtlas_.atlasHeight, 1,
        fontAtlas_.format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_HOST_TRANSFER_BIT);
    vk::hostTransitionToCopyLayout(device_, fontImage_.handle());
    vk::hostCopyToImage(device_, fontImage_.handle(), fontAtlas_.pixelBytes.data(), fontAtlas_.atlasWidth, fontAtlas_.atlasHeight);
    fontImageView_ = fontImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    fontSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(device_));
}

// Zwalnia bufor wierzchołków napisów jednej klatki w locie.
void TextOverlayRenderer::deleteVertexBuffer(uint32_t fi) {
    vertexBuffer_[fi].reset();
    vertexBufferCapacity_[fi] = 0;
}

// Dodaje napis do narysowania w tej klatce (tryb immediate - co klatkę od nowa). x, y w pikselach, depth - kolejność
// nakładek (mniejsza = bliżej).
void TextOverlayRenderer::addText(const std::string& text, float x, float y, float scale,
                                   const std::array<float, 4>& color,
                                   float screenWidth, float screenHeight, float depth) {
    if (!fontLoaded_ || fontAtlas_.glyphs.empty()) return;
    labels_.push_back({text, x, y, scale, color, screenWidth, screenHeight, depth});
}

float TextOverlayRenderer::measureText(const std::string& text, float scale) const {
    if (!fontLoaded_) return 0.0f;
    float width = 0.0f;
    float lineWidth = 0.0f;
    const float fallbackAdvance = static_cast<float>(fontAtlas_.lineHeight) * 0.5f;
    for (uint32_t cp : utf8::decode(text)) {
        if (cp == '\n') {
            width = std::max(width, lineWidth);
            lineWidth = 0.0f;
            continue;
        }
        auto it = fontAtlas_.glyphs.find(cp);
        lineWidth += (it != fontAtlas_.glyphs.end() ? static_cast<float>(it->second.advanceX) : fallbackAdvance) * scale;
    }
    return std::max(width, lineWidth);
}

void TextOverlayRenderer::clearTexts() {
    labels_.clear();
}

void TextOverlayRenderer::buildTexts(uint32_t fi) {
    if (!fontLoaded_ || labels_.empty()) { vertexCount_ = 0; return; }

    wantedCodepoints_.clear();
    for (const auto& label : labels_) {
        for (auto cp : utf8::decode(label.text)) wantedCodepoints_.insert(cp);
    }
    ensureGlyphs();
    if (!fontLoaded_ || fontAtlas_.glyphs.empty()) { vertexCount_ = 0; return; }

    vertices_.clear();

    for (const auto& label : labels_) {
        float cursorX = label.x;
        float baselineY = label.y;

        auto codepoints = utf8::decode(label.text);
        for (uint32_t cp : codepoints) {
            if (cp == '\n') {
                cursorX = label.x;
                baselineY += fontAtlas_.lineHeight * label.scale;
                continue;
            }
            auto it = fontAtlas_.glyphs.find(cp);
            if (it == fontAtlas_.glyphs.end()) {
                it = fontAtlas_.glyphs.find(static_cast<uint32_t>('?'));
                if (it == fontAtlas_.glyphs.end()) continue;
            }

            const auto& g = it->second;
            float gx = cursorX + g.bearingX * label.scale;
            float gy = baselineY - g.bearingY * label.scale;
            float gw = g.width * label.scale;
            float gh = g.height * label.scale;

            float ndcX0 = (gx      / label.screenWidth)  * 2.0f - 1.0f;
            float ndcX1 = ((gx+gw) / label.screenWidth)  * 2.0f - 1.0f;
            float ndcY0 = (gy      / label.screenHeight) * 2.0f - 1.0f;
            float ndcY1 = ((gy+gh) / label.screenHeight) * 2.0f - 1.0f;

            TextVertex v0, v1, v2, v3;
            v0.pos[0] = ndcX0; v0.pos[1] = ndcY0; v0.pos[2] = label.depth; v0.texCoord[0] = g.u0; v0.texCoord[1] = g.v0;
            v1.pos[0] = ndcX1; v1.pos[1] = ndcY0; v1.pos[2] = label.depth; v1.texCoord[0] = g.u1; v1.texCoord[1] = g.v0;
            v2.pos[0] = ndcX1; v2.pos[1] = ndcY1; v2.pos[2] = label.depth; v2.texCoord[0] = g.u1; v2.texCoord[1] = g.v1;
            v3.pos[0] = ndcX0; v3.pos[1] = ndcY1; v3.pos[2] = label.depth; v3.texCoord[0] = g.u0; v3.texCoord[1] = g.v1;

            for (int i = 0; i < 4; ++i) {
                v0.color[i] = v1.color[i] = v2.color[i] = v3.color[i] = label.color[i];
            }

            vertices_.push_back(v0); vertices_.push_back(v1); vertices_.push_back(v2);
            vertices_.push_back(v2); vertices_.push_back(v3); vertices_.push_back(v0);

            cursorX += g.advanceX * label.scale;
        }
    }

    if (vertices_.empty()) { vertexCount_ = 0; return; }

    vertexCount_ = static_cast<uint32_t>(vertices_.size());
    VkDeviceSize requiredSize = sizeof(TextVertex) * vertices_.size();

    if (!vertexBuffer_[fi] || requiredSize > vertexBufferCapacity_[fi]) {
        vertexBufferCapacity_[fi] = requiredSize;
        vertexBuffer_[fi] = std::make_unique<VulkanBuffer>(
            renderer_->context(), requiredSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
    vertexBuffer_[fi]->upload(vertices_.data(), requiredSize);
}

// Napis użył znaku spoza atlasu (np. rzadka litera): budujemy atlas od nowa z dodatkowymi znakami, a stary obraz
// idzie do kolejki zwalniania (klatki w locie mogą go jeszcze czytać).
void TextOverlayRenderer::ensureGlyphs() {
    if (!fontLoaded_ || fontAsset_.path.empty()) return;

    bool needRebuild = false;
    for (auto cp : wantedCodepoints_) {
        if (!fontAtlas_.glyphs.count(cp)) { needRebuild = true; break; }
    }
    if (!needRebuild) return;

    // Stary atlas zostaje w kolejce retirementu - zniknie, gdy GPU skończy klatki, które go czytają.
    retireFontResources();

    std::vector<uint32_t> allGlyphs(wantedCodepoints_.begin(), wantedCodepoints_.end());
    fontAtlas_ = FontAtlasLoader::load(fontAsset_, allGlyphs);

    uploadFontAtlas();
}

// Natychmiastowe zwolnienie atlasu (tylko gdy GPU już nie pracuje - przy sprzątaniu).
void TextOverlayRenderer::releaseFontResources() {
    fontSampler_.reset();
    fontImage_.reset();
    fontImageView_ = VK_NULL_HANDLE;
}

// Stary atlas do kolejki zwalniania - zniszczony, gdy GPU skończy klatki wysłane do tej chwili (wartość timeline).
void TextOverlayRenderer::retireFontResources() {
    if (fontSampler_.handle() != VK_NULL_HANDLE || fontImage_) {
        retiredFontResources_.push_back({std::move(fontImage_), std::move(fontSampler_),
            vk::ResourceRetirement(renderer_->context()->graphicsTimeline().submittedValue())});
    }
    fontImageView_ = VK_NULL_HANDLE;
}

// Niszczy stare atlasy, których klatki GPU już skończyło.
void TextOverlayRenderer::collectRetiredFontResources() {
    const uint64_t completed = renderer_->context()->graphicsTimeline().completedValue();
    std::erase_if(retiredFontResources_, [&](const RetiredFontResources& retired) {
        return retired.retirement.ready(completed);
    });
}

// Nagrywa rysowanie napisów: potok, atlas jako push descriptor, bufor wierzchołków tej klatki, jedno vkCmdDraw.
void TextOverlayRenderer::recordDrawCommands(VkCommandBuffer commandBuffer, uint32_t fi) const {
    if (!ready_ || !fontLoaded_ || vertexCount_ == 0) return;

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkDescriptorImageInfo atlas{fontSampler_.handle(), fontImageView_, vk::hostCopyLayout()};
    vk::pushImageSamplers(commandBuffer, pipelineLayout_, 0, &atlas, 1);

    VkBuffer vb[] = {vertexBuffer_[fi]->handle()};
    VkDeviceSize offsets[] = {0};
    vkCmdBindVertexBuffers(commandBuffer, 0, 1, vb, offsets);
    vkCmdDraw(commandBuffer, vertexCount_, 1, 0, 0);
}

// Zwalnia wszystko (bufory, atlas, potok) przy zamknięciu.
void TextOverlayRenderer::cleanup() {
    for (uint32_t i = 0; i < kTxtMaxFrames; i++) {
        deleteVertexBuffer(i);
    }
    releaseFontResources();
    retiredFontResources_.clear();
    if (pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
        pipeline_ = VK_NULL_HANDLE;
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
    if (descriptorSetLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, descriptorSetLayout_, nullptr);
        descriptorSetLayout_ = VK_NULL_HANDLE;
    }
    ready_ = false;
    fontLoaded_ = false;
}

} // namespace engine3d
