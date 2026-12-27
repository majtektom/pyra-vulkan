#pragma once

/**
 * ambient_occlusion.h - GTAO: jak bardzo otoczenie piksela zasłania mu światło nieba (kąty, szczeliny, styk z ziemią).
 *
 * Kolejność w klatce: G-Buffer -> [mainAo: surowe zasłonięcie w połowie rozdzielczości -> mainBlur: rozmycie 4 x 4 z wagą
 * odległości] -> oświetlenie deferred. Opis metody: engine/shaders/ao/gtao.slang. Deferred mnoży wynikiem tylko
 * światło otoczenia - bezpośrednie światło słońca i lamp ma już własne cienie.
 *
 * Klasa posiada obrazy, potoki i ustawienia. G-Buffer dostaje w AmbientOcclusionInputs, a wynik udostępnia jako widok -
 * renderer sam wpisuje go do tablicy bindless pod nazwą "gtao" (renderer_effects.cpp).
 */
#include "core/types.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;
struct RenderView;

// Dane klatki: obrazy G-Buffera (układ SHADER_READ_ONLY, dostępne dla compute) i kamera, z którą je narysowano.
struct AmbientOcclusionInputs {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint32_t frame = 0;                        // numer klatki w locie
    VkImageView depthView = VK_NULL_HANDLE;    // G-Buffer 3: głębokość w układzie kamery
    VkImageView normalView = VK_NULL_HANDLE;   // G-Buffer 1: normalna
    const RenderView* view = nullptr;
};

class AmbientOcclusion {
public:
    AmbientOcclusion() = default;
    AmbientOcclusion(const AmbientOcclusion&) = delete;
    AmbientOcclusion& operator=(const AmbientOcclusion&) = delete;

    // Raz przy starcie: ustawienia z ENGINE_AO*, sampler i potoki compute.
    void create(std::shared_ptr<VulkanContext> context);
    // Obrazy zależne od rozmiaru ekranu - razem z G-Bufferem, także po zmianie okna.
    void createImages(VkExtent2D screen);
    void destroyImages();
    // Wszystko, co należy do klasy (zamykanie, GPU bezczynne).
    void destroy();

    // Nagrywa przebiegi compute (mała głębokość, GTAO, rozmycie); wołać tylko, gdy active(). Wynik: view(frame), układ GENERAL.
    void record(const AmbientOcclusionInputs& in);

    // Ustawienie gry: promień szukania przeszkód w jednostkach świata (dopasować do skali gry) i siła przyciemnienia;
    // <= 0 - bez zmiany. Zmienne ENGINE_AO* (porównania, strojenie) wygrywają.
    void setSettings(bool enabled, float radius, float strength);
    // Pozwolenie z poziomu jakości (graphics_quality.h), osobne od wyboru gry.
    void setAllowed(bool allowed) { allowed_ = allowed; }
    [[nodiscard]] bool active() const { return enabled_ && allowed_ && pipeline_ != VK_NULL_HANDLE; }

    [[nodiscard]] VkImageView view(uint32_t frame) const { return frames_[frame].resultView; }
    [[nodiscard]] VkSampler sampler() const { return sampler_.handle(); }
    [[nodiscard]] VkExtent2D size() const { return size_; }

private:
    // Obrazy klatki w locie: surowe (zasłonięcie, odległość) i rozmyty wynik, przed nimi głębokość w połowie rozdzielczości. Stale w układzie GENERAL.
    struct Frame {
        VulkanImage halfDepth, raw, result;
        VkImageView halfDepthView = VK_NULL_HANDLE, rawView = VK_NULL_HANDLE, resultView = VK_NULL_HANDLE;
        bool ready = false;   // obraz był już użyty (pierwsza bariera wychodzi z UNDEFINED)
    };

    std::shared_ptr<VulkanContext> context_;
    std::array<Frame, kFramesInFlight> frames_;
    VkExtent2D screen_{};   // rozmiar G-Buffera
    VkExtent2D size_{};     // rozmiar obrazów AO (połowa ekranu)
    VulkanSampler sampler_;         // odczyt wyniku w deferred (filtr liniowy)
    VulkanSampler gatherSampler_;   // odczyty w przebiegach GTAO (bez filtra)
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline halfDepthPipeline_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipeline blurPipeline_ = VK_NULL_HANDLE;

    bool allowed_ = true;
    bool enabled_ = true;      // ENGINE_AO=0 wyłącza
    float radius_ = 3.0f;      // jednostki świata, ENGINE_AO_RADIUS
    float strength_ = 1.5f;    // wykładnik (więcej = ciemniej), ENGINE_AO_STRENGTH
};

}  // namespace engine3d
