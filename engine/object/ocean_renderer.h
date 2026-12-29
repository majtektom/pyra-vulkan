#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "core/types.h"
#include "object/ocean_waves.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"
#include "render/render_feature.h"

namespace engine3d {

class Renderer;

// Ocean (doc/3_swiat/06_ocean.md): fale FFT (OceanWaves, liczone w preRender), odbicia sceny w połowie rozdzielczości
// (afterSceneCopy) i tafla rysowana po przezroczystych (render) - shader ocean/ocean.slang.
class OceanRenderer : public IRenderFeature {
public:
    OceanRenderer();
    ~OceanRenderer() override;

    void init(Renderer* renderer) override;
    void preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    void afterSceneCopy(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return enabled_ && ready_; }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::AfterTransparent; }
    bool needsSceneColor() const override { return true; }   // odbicia i załamanie z kopii koloru sceny

    void configure(const OceanConfig& config, const std::string& shaderDir, const std::string& descName);
    void cleanup(VkDevice device);

    void setEnabled(bool e) { enabled_ = e; }
    void setTime(float t) { time_ = t; }
    // Wiatr w trakcie gry: fale, ich kierunek i piana dochodzą do niego płynnie przez kilka sekund.
    // ENGINE_OCEAN_WIND=prędkość[,kierunek[,rozbieg]] wygrywa z grą (zrzuty, porównania).
    void setWind(const OceanWind& wind);
    // Wiatr ustawiony przez grę (cel, do którego dąży morze).
    const OceanWind& wind() const { return config_.wind; }
    // Wiatr, do którego doszło już morze (po setWind fale rosną i słabną przez kilka-kilkanaście sekund).
    const OceanWind& currentWind() const { return waves_.currentWind(); }
    // Wszystkie ustawienia naraz w trakcie gry (np. suwaki): wiatr i poziom wody, kształt i prędkość fal, piana.
    // Można wołać co klatkę - nowe widmo liczy się (w tle) tylko po zmianie. Włączanie oceanu: setEnabled.
    void setConfig(const OceanConfig& config);
    const OceanConfig& config() const { return config_; }
    // Odbicia sceny w wodzie z obrazu ekranu (SSR); wyłączone - odbija się samo niebo. ENGINE_OCEAN_SSR wygrywa z grą.
    // To, czego nie ma na ekranie, dokładają odbicia RT - Renderer::setRayTracedReflections (działają też bez SSR).
    void setReflectionsEnabled(bool enabled);
    bool reflectionsEnabled() const { return ssrEnabled_; }
    bool isReady() const { return ready_; }

private:
    struct PushConstants;
    void createPipelines();
    void destroyPipelines();
    [[nodiscard]] bool screenReflections() const;
    void ensureReflectionTargets();
    void advanceAnimation();
    void readVisibility(uint32_t frameIndex);
    bool nearSurface(const Vec3& cameraPosition) const;
    bool cameraUnderwater(const Vec3& cameraPosition) const;
    void renderUnderwater(VkCommandBuffer cmd, uint32_t frameIndex, const Vec3& cameraPosition);
    PushConstants makePushConstants(const Vec3& cameraPosition, int gridHalfCells) const;
    void drawMesh(VkCommandBuffer cmd, VkPipeline pipeline, VkPipelineLayout layout, uint32_t frameIndex,
                  const PushConstants& push, uint32_t firstIndex, uint32_t count) const;

    std::string name_;
    bool enabled_ = false;
    bool ready_ = false;
    Renderer* renderer_ = nullptr;
    OceanConfig config_;
    std::string shaderDir_;
    std::string descName_;
    float time_ = 0.0f;
    float lastTime_ = -1.0f;
    float waveTime_ = 0.0f;               // czas fal: suma (czas klatki x waveSpeed)
    float foamDrift_[2] = {0.0f, 0.0f};   // o ile wiatr przesunął wzór piany (x, z)
    bool lastWireframe_ = false;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipeline reflectionPipeline_ = VK_NULL_HANDLE;   // ta sama siatka, shader pikseli liczy tylko odbicie (SSR)
    // Odbicia z RT (Renderer::setRayTracedReflections): to samo plus promienie w BVH tam, gdzie SSR nie ma trafienia.
    // Osobny układ, bo potok czyta scenę RT (set 1); na karcie bez RT oba puste.
    VkPipelineLayout reflectionRtLayout_ = VK_NULL_HANDLE;
    VkPipeline reflectionRtPipeline_ = VK_NULL_HANDLE;
    // Kamera pod wodą: tafla od spodu (bez odrzucania tylnych ścian) i mgła wody na cały ekran w dwóch przebiegach
    // (mnożenie przez przepuszczalność, potem dodanie światła rozproszonego w toni).
    VkPipeline underwaterSurfacePipeline_ = VK_NULL_HANDLE;
    VkPipeline underwaterAbsorbPipeline_ = VK_NULL_HANDLE;
    VkPipeline underwaterScatterPipeline_ = VK_NULL_HANDLE;
    std::unique_ptr<VulkanBuffer> vertexBuffer_;
    std::unique_ptr<VulkanBuffer> indexBuffer_;
    uint32_t indexCount_ = 0;
    uint32_t coarseFirstIndex_ = 0;   // początek rzadszej siatki (komórki 2 x większe) w buforze indeksów

    OceanWaves waves_;

    // Zapytanie o widoczność (occlusion query): karta mówi, czy choć jeden piksel tafli przeszedł test głębokości. Wynik
    // znamy po kFramesInFlight klatkach. Wody nie widać (za wzgórzem, za plecami) - nie liczymy fal ani odbić.
    VkQueryPool visibilityPool_ = VK_NULL_HANDLE;
    std::array<bool, kFramesInFlight> visibilityAsked_{};   // czy klatka tego slotu zadała pytanie
    bool surfaceVisible_ = true;

    // Odbicia sceny (SSR, RT) w połowie rozdzielczości: kolor x pewność trafienia i pewność (RGBA16F) + własna głębokość.
    bool ssrEnabled_ = true;
    VkExtent2D reflectionExtent_{0, 0};
    VulkanImage reflectionImage_;
    VulkanImage reflectionDepth_;
    VkImageView reflectionView_ = VK_NULL_HANDLE;
    VkImageView reflectionDepthView_ = VK_NULL_HANDLE;
    VulkanSampler reflectionSampler_;
    uint32_t reflectionIndex_ = 0xFFFFFFFFu;   // numer w bindless; brak - samo niebo
};

}  // namespace engine3d
