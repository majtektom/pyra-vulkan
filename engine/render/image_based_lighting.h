#pragma once

/**
 * image_based_lighting.h - odbicia i światło otoczenia z prawdziwego nieba (IBL - image based lighting), wydzielone
 * z renderera.
 *
 * Co kilka klatek (interval, domyślnie 30):
 *   1. Przechwycenie: niebo (feature z drawsEnvironment - SkydomeRenderer, SkyboxRenderer) rysuje się 6 razy, raz na
 *      ścianę sześcianu 128 x 128. Potem mipmapy blitami - źródło dla rozmycia.
 *   2. Filtrowanie (compute, ibl/ibl_prefilter.slang): każdy poziom mip mapy otoczenia to niebo rozmyte dla innej
 *      chropowatości (0 - lustro, ostatni - 1). Pod horyzontem wstawiamy jasność ziemi (niebo nie ma terenu).
 *   3. Światło otoczenia (compute mainSh): to samo niebo streszczone do 9 harmonik sferycznych (shared/math/sh9.slang).
 *   4. Oświetlenie (environmentSpecular / ambientLight w shared/lighting/environment_lighting.slang) czyta wyniki.
 *
 * Klasa posiada obrazy, potoki i ustawienia IBL. O rendererze wie tylko tyle, ile dostanie w parametrach (kontekst
 * Vulkana, formaty, IblCaptureInputs). Wyniki udostępnia jako widoki - renderer sam wpisuje mapę otoczenia do
 * bindingu 4 setu klatki, a harmoniki do tablicy bindless (renderer_ibl.cpp), tak jak wyniki RayTracer.
 * Pliki: image_based_lighting.cpp (ta klasa), renderer_ibl.cpp (połączenie z rendererem).
 */
#include "core/math.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

#include <cstdint>
#include <memory>
#include <vulkan/vulkan.h>

namespace engine3d {

class IRenderFeature;
class VulkanContext;

// To, czego przechwycenie nieba potrzebuje od renderera w danej klatce (po cieniach, przed G-Bufferem).
struct IblCaptureInputs {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint32_t frame = 0;                // numer klatki w locie (dla renderEnvironmentFace)
    IRenderFeature* sky = nullptr;     // aktywne niebo z drawsEnvironment; nullptr - mapa przestaje być używana
    Vec3 cameraPosition{};
    Vec3 sunRadiance{};                // barwa x natężenie słońca x jego wysokość nad horyzontem (0 - brak słońca)
    Vec3 skyAmbient{};                 // światło otoczenia sceny (ambientColor x ambientStrength)
    Vec3 groundColor{1.0f, 1.0f, 1.0f};  // barwa gruntu (ambientGroundColor) - odcień ziemi pod horyzontem
};

class ImageBasedLighting {
public:
    static constexpr uint32_t kFaceSize = 128;
    static constexpr uint32_t kMipLevels = 6;   // 128 .. 4 pikseli

    ImageBasedLighting() = default;
    ImageBasedLighting(const ImageBasedLighting&) = delete;
    ImageBasedLighting& operator=(const ImageBasedLighting&) = delete;

    // Obrazy, sampler i potoki (raz przy starcie). colorFormat - format sceny HDR (potoki nieba rysują do niego bez
    // zmian), depthFormat - głębokość do rysowania nieba. Mapa i harmoniki od razu czarne, w układzie GENERAL.
    void create(std::shared_ptr<VulkanContext> context, VkFormat colorFormat, VkFormat depthFormat);
    // Wszystko, co należy do IBL (zamykanie, GPU bezczynne).
    void destroy();
    // Co interval klatek: niebo -> 6 ścian -> mipmapy -> rozmycie i harmoniki. Bez nieba mapa przestaje być używana.
    void capture(const IblCaptureInputs& in);

    // Ustawienie gry (Renderer::setImageBasedLighting) - zmienne ENGINE_IBL* wygrywają. intensity/updateInterval <= 0
    // - bez zmiany.
    void setSettings(bool enabled, float intensity, int updateInterval);
    // Światło otoczenia z harmonik (panel F6) - ENGINE_AMBIENT_SH wygrywa.
    void setAmbientSh(bool enabled);
    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] bool ambientShEnabled() const { return ambientShEnabled_; }
    // Odbicia z mapy w tej klatce: włączone i mapa choć raz wypełniona przez niebo.
    [[nodiscard]] bool active() const { return enabled_ && filled_; }
    // Światło otoczenia z nieba w harmonikach (zamiast dwóch barw góra/dół) - gdy mapa jest wypełniona.
    [[nodiscard]] bool ambientShActive() const { return active() && ambientShEnabled_ && shPipeline_; }
    [[nodiscard]] float intensity() const { return intensity_; }
    [[nodiscard]] float maxLod() const { return static_cast<float>(kMipLevels - 1); }

    // Wyniki (układ GENERAL): mapa otoczenia jako sześcian z mipmapami i harmoniki (obraz 9 x 1, odczyt Load).
    [[nodiscard]] VkImageView environmentView() const { return envCubeView_; }
    [[nodiscard]] VkImageView ambientShView() const { return shSampledView_; }
    [[nodiscard]] VkSampler sampler() const { return sampler_.handle(); }

private:
    void createImages(VkFormat colorFormat, VkFormat depthFormat);
    void clearResults();
    void renderFaces(const IblCaptureInputs& in);
    void buildCaptureMips(VkCommandBuffer cmd);
    void filter(const IblCaptureInputs& in);

    std::shared_ptr<VulkanContext> context_;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    // Przechwycone niebo (6 warstw = ściany, mipmapy z blitów) i głębokość do jego rysowania.
    VulkanImage captureImage_;
    VkImageView captureFaceViews_[6] = {};
    VkImageView captureCubeView_ = VK_NULL_HANDLE;
    VulkanImage depthImage_;
    VkImageView depthView_ = VK_NULL_HANDLE;
    // Rozmyta mapa otoczenia (6 warstw, poziom mip = chropowatość), stale w układzie GENERAL. Jedna kopia: zapis
    // compute czeka barierą na odczyty poprzednich klatek (ta sama kolejka).
    VulkanImage envImage_;
    VkImageView envCubeView_ = VK_NULL_HANDLE;
    VkImageView envMipViews_[kMipLevels] = {};
    // Światło otoczenia: 9 współczynników harmonik sferycznych nieba (mainSh) w pikselach obrazu 9 x 1 (RGBA16F,
    // stale GENERAL). Widok tablicowy do zapisu compute, zwykły 2D do tablicy bindless.
    VulkanImage shImage_;
    VkImageView shStorageView_ = VK_NULL_HANDLE;
    VkImageView shSampledView_ = VK_NULL_HANDLE;
    VulkanSampler sampler_;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline prefilterPipeline_ = VK_NULL_HANDLE;
    VkPipeline shPipeline_ = VK_NULL_HANDLE;

    bool enabled_ = true;            // Renderer::setImageBasedLighting / ENGINE_IBL
    bool ambientShEnabled_ = true;   // ENGINE_AMBIENT_SH=0 - stare otoczenie hemisferyczne (porównania)
    bool filled_ = false;            // mapa zawiera niebo (inaczej shader używa przybliżenia)
    float intensity_ = 1.0f;         // ENGINE_IBL_INTENSITY
    int interval_ = 30;              // co ile klatek odświeżać (pora dnia, chmury) - ENGINE_IBL_INTERVAL
    uint64_t frameCounter_ = 0;
};

}  // namespace engine3d
