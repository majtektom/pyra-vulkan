#pragma once

/**
 * final_pass.h - przebieg końcowy klatki: scena HDR + poświata (bloom) + warstwa GUI -> obraz ekranu.
 *
 * Kroki w shaderze (post/tonemap.slang): FXAA, ekspozycja, dodanie bloomu, krzywa tonemapowania (ekran SDR) albo
 * kodowanie w nitach (ekran HDR), na końcu GUI z jasnością bieli papieru. W podglądach danych (panel F6) wartości idą na
 * ekran wprost, bez tych kroków.
 *
 * Klasa posiada potok i ustawienia obrazu; obrazy wejściowe i cel dostaje w FinalPassInputs. Swapchainem (włączenie HDR,
 * zmiana rozmiaru) zajmuje się renderer - renderer_tonemap.cpp.
 */
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_swapchain.h"
#include "render/display_types.h"

#include <cstdint>
#include <memory>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;

// Obrazy klatki (wszystkie wejścia w układzie SHADER_READ_ONLY, cel - COLOR_ATTACHMENT) i dane ekranu.
struct FinalPassInputs {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkImageView target = VK_NULL_HANDLE;   // obraz swapchaina
    VkExtent2D size{};                     // ekran
    VkExtent2D sceneSize{};                // obraz sceny; mniejszy od ekranu - shader go powiększa
    OutputColorSpace colorSpace = OutputColorSpace::Sdr;
    VkImageView scene = VK_NULL_HANDLE;
    VkImageView ui = VK_NULL_HANDLE;       // GUI: kolor przemnożony przez alfę
    bool uiDrawn = false;                  // false - w tej klatce nie było GUI, obrazu ui nie czytamy
    VkImageView bloom = VK_NULL_HANDLE;
    float bloomStrength = 0.0f;
    VkImageView shadowMaps = VK_NULL_HANDLE;   // tablica map cieni (podgląd ShadowMap)
    uint32_t shadowCascades = 0;
    float paperWhiteNits = 0.0f, peakNits = 0.0f;   // hdr_luminance.h
    RenderDebugView debugView = RenderDebugView::None;
};

class FinalPass {
public:
    FinalPass() = default;
    FinalPass(const FinalPass&) = delete;
    FinalPass& operator=(const FinalPass&) = delete;

    // Raz przy starcie: ustawienia z ENGINE_TONEMAP / ENGINE_EXPOSURE / ENGINE_FXAA, samplery i układy.
    void create(std::shared_ptr<VulkanContext> context);
    // Potok dla formatu obrazu ekranu - po utworzeniu swapchaina i po każdej jego zmianie (HDR ma inny format).
    void setTargetFormat(VkFormat format);
    // Zwalnia wszystko (zamykanie, GPU bezczynne).
    void destroy();

    void record(const FinalPassInputs& in) const;

    // Ustawienia gry; zmienne środowiskowe wygrywają (porównania zrzutów). exposure <= 0 - bez zmiany.
    void setToneMapping(ToneMapping mode, float exposure);
    void setAntialiasing(bool enabled);
    [[nodiscard]] ToneMapping toneMapping() const { return toneMapping_; }
    [[nodiscard]] float exposure() const { return exposure_; }
    [[nodiscard]] bool antialiasing() const { return antialiasing_; }

private:
    std::shared_ptr<VulkanContext> context_;
    VulkanSampler linearSampler_;    // scena, GUI, bloom
    VulkanSampler nearestSampler_;   // mapy cieni w podglądzie - bez porównywania głębokości
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    // Warianty (shared/frame/shader_variant.slang): zwykły obraz w rozdzielczości ekranu, powiększany oraz pełny - podglądy i ekran HDR.
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipeline upscalePipeline_ = VK_NULL_HANDLE;
    VkPipeline rarePipeline_ = VK_NULL_HANDLE;
    VkFormat targetFormat_ = VK_FORMAT_UNDEFINED;   // format, dla którego zbudowano potok

    ToneMapping toneMapping_ = ToneMapping::None;
    float exposure_ = 1.0f;
    bool antialiasing_ = true;   // FXAA
};

}  // namespace engine3d
