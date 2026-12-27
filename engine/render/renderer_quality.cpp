// renderer_quality.cpp - poziom jakości grafiki (graphics_quality.h): dobór do karty, stosowanie w rendererze.
#include "render/renderer_impl.h"

#include <algorithm>
#include <optional>

#include "core/env.h"
#include "core/logger.h"
#include "render/ambient_occlusion.h"
#include "render/bloom.h"

namespace engine3d {

namespace {

// ENGINE_QUALITY=low|medium|high (albo 0..2) - poziom na sztywno, wygrywa z grą i z ustawieniami gracza.
std::optional<GraphicsQuality> qualityFromEnvironment() {
    const auto text = env::string("ENGINE_QUALITY");
    if (!text) return std::nullopt;
    if (*text == "low" || *text == "0") return GraphicsQuality::Low;
    if (*text == "medium" || *text == "1") return GraphicsQuality::Medium;
    if (*text == "high" || *text == "2") return GraphicsQuality::High;
    LOG_WARN("ENGINE_QUALITY={} - nieznany poziom (low, medium, high)", *text);
    return std::nullopt;
}

}  // namespace

// Poziom pasujący do tej karty: jej rodzaj i rozmiar pamięci. Bez ENGINE_QUALITY - gra zapisuje ten wynik w ustawieniach
// gracza, a zmienna ma działać tylko w jednym uruchomieniu (stosuje ją setGraphicsQuality).
GraphicsQuality Renderer::RendererImpl::recommendedQuality() const {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(vulkanContext_->physicalDevice(), &properties);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(vulkanContext_->physicalDevice(), &memory);
    uint64_t videoMemory = 0;
    for (uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            videoMemory = std::max<uint64_t>(videoMemory, memory.memoryHeaps[i].size);
    }
    return recommendGraphicsQuality(properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, videoMemory);
}

// Cały poziom: ustawienia efektów i cienie. Wyłączonych cieni nie włącza - zapamiętuje jakość na później.
void Renderer::RendererImpl::setGraphicsQuality(GraphicsQuality quality) {
    quality = qualityFromEnvironment().value_or(quality);
    graphicsQuality_ = quality;
    const GraphicsQualityPreset preset = graphicsQualityPreset(quality);
    setQualityPreset(preset);
    if (shadowsEnabled()) setShadowQuality(preset.shadows);
    else lastShadowQuality_ = preset.shadows;
    LOG_INFO("[jakość] grafika: {} (scena {:.0f}% rozdzielczości ekranu)", graphicsQualityName(quality), renderScale() * 100.0f);
}

// Ustawienia efektów. Nowa skala rozdzielczości = nowe obrazy sceny (czeka na GPU), reszta działa od następnej klatki.
// Ten sam zestaw drugi raz nic nie robi - gra może wołać to przy każdym ruchu suwaka.
void Renderer::RendererImpl::setQualityPreset(const GraphicsQualityPreset& preset) {
    if (qualityApplied_ && preset == qualityPreset_) return;
    qualityApplied_ = true;
    const float previousScale = renderScale();
    qualityPreset_ = preset;
    // Włączenie zmienną wygrywa z poziomem; ENGINE_AO=0 nie jest pozwoleniem, tylko wyłączeniem.
    ambientOcclusion_->setAllowed(preset.ambientOcclusion || env::flag("ENGINE_AO").value_or(false));
    bloom_->setAllowed(preset.bloom || env::flag("ENGINE_BLOOM").value_or(false));
    meshDetailPixels_ = env::number("ENGINE_MESH_DETAIL").value_or(preset.meshDetailPixels);
    if (!swapchain_ || renderScale() == previousScale) return;
    swapchain_->setRenderScale(renderScale());
    requestSwapChainRebuild();
}

// Skala rozdzielczości sceny; ENGINE_RENDER_SCALE=0.5..1 wygrywa z poziomem jakości.
float Renderer::RendererImpl::renderScale() const {
    static const std::optional<float> fixed = env::number("ENGINE_RENDER_SCALE");
    return std::clamp(fixed.value_or(qualityPreset_.renderScale), kMinRenderScale, kMaxRenderScale);
}

// --- Renderer (interfejs publiczny) ---

void Renderer::setGraphicsQuality(GraphicsQuality quality) { impl_->setGraphicsQuality(quality); }
GraphicsQuality Renderer::graphicsQuality() const { return impl_->graphicsQuality(); }
GraphicsQuality Renderer::recommendedQuality() const { return impl_->recommendedQuality(); }
void Renderer::setQualityPreset(const GraphicsQualityPreset& preset) { impl_->setQualityPreset(preset); }
const GraphicsQualityPreset& Renderer::qualityPreset() const { return impl_->qualityPreset(); }
VkExtent2D Renderer::sceneExtent() const { return impl_->sceneExtent(); }

}  // namespace engine3d
