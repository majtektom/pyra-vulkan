#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "core/types.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"
#include "object/sky_atmosphere.h"
#include "render/render_feature.h"

namespace engine3d {

namespace vk { class ShaderModule; }

// Układ = blok SkydomePushConstants w engine/shaders/skydome/skydome.slang.
struct SkydomePushConstants {
    float cameraPosition[4];   // w - ekspozycja
    float time;
    uint32_t cloudDetail;      // dokładność chmur 0..2 (GraphicsQualityPreset::cloudDetail)
    float cloudCoverage;
    float cloudDrift;          // droga chmur z wiatrem: suma cloudSpeed0 x czas
    float cloudSpeed1;
    float cloudScale0;
    float cloudScale1;
    float sunDirX;
    float sunDirY;
    float sunDirZ;
    float sunRadius;           // promień kątowy tarczy [rad]
    float sunIntensity;        // natężenie słońca w rachunku rozpraszania
    float atmosphere[4];       // promień planety, grubość atmosfery, skala wysokości, Mie
    float rayleighG[4];        // Rayleigh RGB, kierunkowość Mie
    float skyMisc[4];          // jasność gwiazd, wysokość kamery [m], jasność drogi mlecznej, metry na jednostkę świata
    float cloudParams[4];      // burza 0..1, ilość cirrusów, wysokość warstwy chmur [jednostki], -
    uint32_t captureFace;      // 0 - zwykły widok kamery, 1..6 - ściana mapy otoczenia (IBL) o numerze captureFace - 1
    uint32_t skyLutIndex;      // tablica nieba w textures[] (kSkyLutMissing - brak, shader liczy niebo wprost)
    uint32_t cloudLatticeIndex;   // tekstury szumu chmur w textures[] (cloud_noise.h)
    uint32_t cloudCellsIndex;
};
// 144 B - ponad dawne minimum Vulkana (128 B); Vulkan 1.4, który silnik wymaga, gwarantuje 256 B.
static_assert(sizeof(SkydomePushConstants) == 144, "układ musi się zgadzać z blokiem w skydome.slang");

class Renderer;

class SkydomeCloudsPass;

// Tablica nieba (sky-view LUT): kolor nieba dla kierunków względem słońca, liczony raz na klatkę compute zamiast
// dla każdego piksela. Rozmiar = kSkyLutWidth/kSkyLutHeight w skydome.slang.
inline constexpr uint32_t kSkyLutWidth = 256;
inline constexpr uint32_t kSkyLutHeight = 128;
inline constexpr uint32_t kSkyLutMissing = 0xFFFFFFFFu;

/**
 * Niebo: rozpraszanie w atmosferze, gwiazdy, słońce i chmury (engine/shaders/skydome/skydome.slang). Mimo nazwy nie ma
 * siatki kopuły - niebo to kierunki patrzenia (trójkąt na cały ekran), a chmury leżą na zakrzywionych warstwach.
 * Dwa przebiegi: niebo jako tło sceny (przed obiektami) i - dodawany automatycznie - SkydomeCloudsPass, który po scenie
 * dorysowuje chmury bliższe niż teren (widziane z góry albo przed szczytem wysokiej góry).
 */
class SkydomeRenderer : public IRenderFeature, public std::enable_shared_from_this<SkydomeRenderer> {
public:
    SkydomeRenderer();
    ~SkydomeRenderer() override;

    void init(Renderer* renderer) override;
    // Przed rysowaniem: pora dnia i słońce tej klatki, potem compute wypełnia tablicę nieba (ENGINE_SKY_LUT=0 - bez niej).
    void preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    // Karta bez VRS: niebo (bez gwiazd i tarczy słońca) do obrazu w połowie rozdzielczości, tylko tam, gdzie nie zasłania go geometria.
    void beforeLighting(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return enabled_ && ready_; }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::BeforeOpaque; }
    // Odbicia otoczenia (IBL): niebo rysuje się też do 6 ścian mapy sześciennej (renderer_ibl.cpp).
    bool drawsEnvironment() const override { return true; }
    void renderEnvironmentFace(VkCommandBuffer cmd, uint32_t frameIndex, const EnvironmentFace& face) override;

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
    void setCloudTime(float t) {
        if (cloudTime_ < 0.0f) lastCloudClock_ = t;   // zmiana zegara to nie droga chmur - bez skoku nieba
        cloudTime_ = t;
    }

    bool isSunLightEnabled() const { return config_.enableSunLight; }
    Vec3 getSunDirection() const;
    Vec3 getSunColor() const;
    float getSunIntensity() const;
    float getAmbientStrength() const;
    Vec3 getAmbientColor() const;
    float getTimeOfDay() const { return hour(); }
    // Kolor nieba przy horyzoncie (średnia od strony słońca i przeciwnej) - np. na kolor mgły, żeby teren w oddali
    // zlewał się z niebem.
    Vec3 getHorizonColor() const;
    // Siła burzy 0..1 (z SkydomeConfig::storminess albo z zachmurzenia); przyciemnia też słońce i otoczenie.
    float getStorminess() const;
    // Parametry powietrza (barwa nieba, zachody, jasność). Domyślne jak na Modrej z 13_space.
    const SkyAtmosphere& atmosphere() const { return atmosphere_; }
    void setAtmosphere(const SkyAtmosphere& a) { atmosphere_ = a; }
    // Jasność gwiazd i drogi mlecznej w nocy (0 - bez gwiazd).
    void setStarBrightness(float stars, float milkyWay = 1.0f) {
        starBrightness_ = stars;
        milkyWay_ = milkyWay;
    }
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
    // Czas animacji chmur: własny (setCloudTime) albo czas nieba.
    float cloudClock() const { return cloudTime_ >= 0.0f ? cloudTime_ : time_; }
    void advanceClouds();
    float lastCloudClock_ = 0.0f;
    float cloudDrift_ = 0.0f;   // droga chmur z wiatrem (advanceClouds)
    SkyAtmosphere atmosphere_;
    float starBrightness_ = 1.0f, milkyWay_ = 1.0f;
    float cameraHeight_ = 0.0f;   // wysokość kamery z ostatniej klatki (barwa słońca liczona z tej wysokości)
    Renderer* renderer_ = nullptr;
    bool lastWireframe_ = false;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;           // pełnia dnia: bez kodu gwiazd
    VkPipeline pipelineTwilight_ = VK_NULL_HANDLE;   // jak pipeline_, ale z gwiazdami (słońce nisko)
    // To samo niebo cieniowane piksel po pikselu - nocą na karcie z VRS (gwiazdy w bloku 2 x 2 robią się kwadratowe i większe).
    VkPipeline pipelineFine_ = VK_NULL_HANDLE;
    [[nodiscard]] VkPipeline coarsePipeline() const;
    [[nodiscard]] VkPipeline skyPipeline() const;
    [[nodiscard]] bool starsVisible() const;
    [[nodiscard]] bool fullDay() const;

    // Niebo w połowie rozdzielczości (zastępuje VRS na karcie, która go nie ma): obraz wspólny dla klatek w locie, potoki
    // kroku 1 i kroku 2, który rozciąga obraz na ekran i dokłada ostre gwiazdy oraz tarczę słońca (w pełni dnia oba bez kodu gwiazd).
    VulkanImage halfSkyImage_;
    VkImageView halfSkyView_ = VK_NULL_HANDLE;
    VkExtent2D halfSkyExtent_{};
    uint32_t halfSkyIndex_ = 0, gbufferDepthIndex_ = 0;
    bool halfSkyActive_ = false;   // w tej klatce niebo idzie przez mały obraz
    VkPipeline halfPipeline_ = VK_NULL_HANDLE, halfTwilightPipeline_ = VK_NULL_HANDLE, upscalePipeline_ = VK_NULL_HANDLE,
               upscaleNightPipeline_ = VK_NULL_HANDLE;
    void createHalfSkyPipelines(VkDevice device, const vk::ShaderModule& vert);
    void ensureHalfSkyImage();
    VkPipeline cloudsPipeline_ = VK_NULL_HANDLE;   // przebieg 2: chmury przed obiektami (czyta głębokość sceny)
    std::shared_ptr<SkydomeCloudsPass> cloudsPass_;

    // Tablica nieba: obraz (zawsze w układzie GENERAL - zapis compute, odczyt w shaderze nieba), potok compute.
    bool useSkyLut_ = true;
    bool skyLutInitialized_ = false;   // pierwsze przejście obrazu z UNDEFINED
    uint32_t skyLutIndex_ = kSkyLutMissing;
    VulkanImage skyLutImage_;
    VkImageView skyLutView_ = VK_NULL_HANDLE;
    VulkanSampler skyLutSampler_;
    VkDescriptorSetLayout skyLutSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout skyLutLayout_ = VK_NULL_HANDLE;
    VkPipeline skyLutPipeline_ = VK_NULL_HANDLE;
    void createSkyLut(VkDevice device);
    // Tekstury szumu chmur (cloud_noise.h): losowe wartości siatki i gładki szum komórkowy. Stałe - liczone raz.
    VulkanImage cloudLatticeImage_, cloudCellsImage_;
    VkImageView cloudLatticeView_ = VK_NULL_HANDLE, cloudCellsView_ = VK_NULL_HANDLE;
    uint32_t cloudLatticeIndex_ = 0, cloudCellsIndex_ = 0;
    VulkanSampler cloudNoiseSampler_;
    void createCloudNoise(VkDevice device);
    void destroyDrawPipelines(VkDevice device);
    // Pora dnia i położenie słońca z time_ (render i preRender - wynik zależy tylko od czasu, można wołać dwa razy).
    void updateSun();
    // Wypełnia push constants nieba (kamera, słońce, powietrze, chmury) - wspólne dla rysowania i tablicy nieba.
    SkydomePushConstants makePushConstants(const Vec3& cameraPosition, float time, const SkydomeConfig& config,
                                           int textureIndex, uint32_t captureFace) const;

    friend class SkydomeCloudsPass;
    void renderClouds(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view);
    // Czy kamera i wszystko w kadrze leży pod spodem chmur (wtedy żadna chmura nie zasłania obiektu).
    [[nodiscard]] bool sceneBelowClouds(const Vec3& cameraPosition) const;
    // textureIndex < 0 - zwykłe niebo, inaczej tekstura, którą czyta shader danego przebiegu (głębokość albo małe niebo).
    // captureFace: 0 - widok kamery, 1..6 - ściana mapy otoczenia.
    void recordDrawCommands(VkCommandBuffer commandBuffer, const Vec3& cameraPosition, float time, VkDescriptorSet descriptorSet,
                            const SkydomeConfig& config, VkPipeline pipeline, int textureIndex, uint32_t captureFace = 0) const;

    [[nodiscard]] float hour() const;
    [[nodiscard]] float cloudCoverage() const;
    [[nodiscard]] float sunElevationDegrees() const;

};

// Przebieg 2 nieba: po scenie dorysowuje chmury leżące między kamerą a obiektami. Tworzy go i dodaje do renderera sam
// SkydomeRenderer (nazwa "SkydomeClouds"); gdy niebo zniknie, przebieg nic nie robi.
class SkydomeCloudsPass : public IRenderFeature {
public:
    explicit SkydomeCloudsPass(std::weak_ptr<SkydomeRenderer> sky) : sky_(std::move(sky)) {}
    void init(Renderer*) override {}
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override {
        if (auto sky = sky_.lock()) sky->renderClouds(cmd, frameIndex, view);
    }
    // Przebieg chmur działa tylko razem z niebem (słabe odwołanie - usunięte niebo wyłącza też chmury).
    bool isActive() const override {
        auto sky = sky_.lock();
        return sky && sky->isActive();
    }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::AfterTransparent; }

private:
    std::weak_ptr<SkydomeRenderer> sky_;
    std::string name_ = "SkydomeClouds";
};

}  // namespace engine3d
