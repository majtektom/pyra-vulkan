#pragma once

#include <array>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vulkan/vulkan.h>

#include "core/math.h"
#include "core/types.h"
#include "object/ocean_spectrum.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

namespace engine3d {

class Renderer;

// Fale oceanu metodą Tessendorfa (FFT) liczone co klatkę na GPU (shader ocean/ocean_fft.slang).
//
// Morze to suma tysięcy fal o losowych fazach i amplitudach z widma JONSWAP
// (rozkład energii fal wzbudzonych wiatrem - ocean_spectrum.h).
// Liczenie tej sumy wprost w każdym pikselu byłoby za drogie - odwrotna FFT liczy ją naraz dla całej siatki
// 256 x 256 punktów łaty L x L metrów, która powtarza się na całym oceanie. Trzy łaty ("kaskady") różnej wielkości
// - długie, średnie i krótkie fale - nakładają się, więc powtórzeń nie widać.
//
// Wynik: dla każdej kaskady dwa obrazy RGBA16F z mipmapami, w tablicy bindless:
//  - przesunięcie: (x, wysokość, z, piana) - shader wierzchołków przesuwa nim siatkę oceanu,
//  - nachylenie: (dY/dx, dY/dz, ściśnięcie x, ściśnięcie z) - shader pikseli liczy z niego normalną.
class OceanWaves {
public:
    static constexpr uint32_t kCascades = OceanSpectrum::kCascades;
    static constexpr uint32_t kResolution = OceanSpectrum::kResolution;   // = kSize w ocean_fft.slang
    static constexpr uint32_t kMipLevels = 9;      // 256 -> 1
    // Animacja powtarza się co tyle sekund (czas w shaderze nie rośnie bez końca). Pulsacje fal są zaokrąglane do
    // wielokrotności 2 pi / okres, więc krótki okres zmieniałby prędkość długich fal (przy 300 s - o kilka procent).
    static constexpr float kRepeatPeriod = 1200.0f;

    OceanWaves() = default;
    ~OceanWaves();
    OceanWaves(const OceanWaves&) = delete;
    OceanWaves& operator=(const OceanWaves&) = delete;

    // Widmo startowe z ustawień oceanu (wiatr), bufory, obrazy i potoki compute.
    void create(Renderer* renderer, const std::string& shaderDir, const OceanConfig& config);
    void destroy();

    // Nagrywa obliczenie fal (FFT i mipmapy) i wpisuje obrazy do tablicy bindless klatki frameIndex.
    // Wołać z preRender - przed wszystkimi przebiegami, które rysują ocean.
    // time - czas gry (zanik piany, zmiana wiatru), waveTime - czas samych fal (płynie szybciej albo wolniej: waveSpeed).
    // camera - miejsce, w którym ma być znana wysokość tafli (surfaceHeight). needed = false - wody nie widać: mapy zostają
    // z ostatniej klatki, w której była potrzebna (wiatr i czas płyną dalej).
    void update(VkCommandBuffer cmd, uint32_t frameIndex, float time, float waveTime, const Vec3& camera, bool needed);

    // Nowy wiatr: morze dochodzi do niego płynnie przez kilka sekund (widmo liczy się w tle, bez zacięcia klatki).
    void setWind(const OceanWind& wind) { targetWind_ = clampedWind(wind); }
    // Nowy kształt fal: mnożnik wysokości i gamma JONSWAP (OceanConfig). Widmo liczy się w tle, fazy fal zostają.
    void setShape(float waveHeightScale, float peakEnhancement);
    // Wiatr, któremu odpowiadają fale w tej chwili (w trakcie zmiany - między starym a nowym).
    const OceanWind& currentWind() const { return currentWind_; }

    bool ready() const { return pipelineLayout_ != VK_NULL_HANDLE; }
    float cascadeLength(uint32_t cascade) const { return cascadeLength_[cascade]; }
    uint32_t displacementIndex(uint32_t cascade) const { return displacementIndex_[cascade]; }
    uint32_t slopeIndex(uint32_t cascade) const { return slopeIndex_[cascade]; }
    // Odchylenie standardowe wysokości tafli [m] (typowa wysokość fal: grzbiety do ok. 2-3 x tyle).
    float heightDeviation() const { return heightDeviation_; }
    // Wysokość tafli nad kamerą względem spokojnej wody [m], z falami. Liczy ją karta, a CPU czyta wynik sprzed
    // kFramesInFlight klatek i przedłuża go do teraz według ostatniej zmiany (najwyżej o pół metra).
    float surfaceHeight() const;
    // Typowe (RMS) nachylenie tafli od wszystkich fal - szerokość odblasku słońca.
    float slopeDeviation() const { return slopeDeviation_; }
    // Typowe (RMS) ściśnięcie tafli długich i średnich fal - skala progu piany.
    float squeezeDeviation() const { return squeezeDeviation_; }

private:
    void followWind(float deltaTime);
    void startSpectrumBuild();
    bool uploadFinishedSpectrum(VkCommandBuffer cmd, uint32_t frameIndex);
    bool mapsUpToDate(float deltaTime, float waveTime, bool newSpectrum);
    void computeWaves(VkCommandBuffer cmd, float waveTime, float deltaTime);
    void applySpectrum(const OceanSpectrum& spectrum);
    void createImages();
    void createPipelines(const std::string& shaderDir);
    void generateMipmaps(VkCommandBuffer cmd);
    void readSurfaceHeight(uint32_t frameIndex);
    void probeSurfaceHeight(VkCommandBuffer cmd, uint32_t frameIndex, const Vec3& camera);

    Renderer* renderer_ = nullptr;
    OceanConfig config_;
    OceanWind targetWind_;    // wiatr z gry
    OceanWind currentWind_;   // wiatr, do którego doszło morze
    OceanWind builtWind_;     // wiatr ostatnio zleconego widma
    bool shapeChanged_ = false;   // nowy kształt fal czeka na przeliczenie widma
    std::future<OceanSpectrum> pendingSpectrum_;   // widmo liczone w tle (puste - nic się nie liczy)
    float choppiness_ = 1.0f;
    float heightDeviation_ = 0.0f;
    float slopeDeviation_ = 0.0f;
    float squeezeDeviation_ = 0.0f;
    float surfaceHeight_ = 0.0f;           // ostatni odczyt wysokości tafli nad kamerą
    float previousSurfaceHeight_ = 0.0f;   // odczyt z klatki wcześniej
    std::array<float, kCascades> cascadeLength_{};
    float lastTime_ = -1.0f;
    float lastWaveTime_ = -1.0f;    // czas fal, dla którego policzone są mapy
    float stillSeconds_ = 0.0f;     // od kiedy tafla stoi (mapsUpToDate)
    float skippedSeconds_ = 0.0f;   // ile czasu gry minęło bez liczenia map (wody nie było widać)
    bool mapsSkipped_ = false;      // pominięto choć jedną klatkę - mapy trzeba policzyć, nawet gdy tafla stoi
    bool imagesInitialized_ = false;

    std::unique_ptr<VulkanBuffer> initialSpectrum_;   // h0(k) i sprzężone h0(-k) wszystkich kaskad (nowe po zmianie wiatru)
    std::array<std::unique_ptr<VulkanBuffer>, kFramesInFlight> spectrumStaging_;   // bufor pośredni klatki (przy zmianie wiatru)
    std::unique_ptr<VulkanBuffer> spectrum_;          // widma po FFT wierszy (wejście FFT kolumn)
    std::array<std::unique_ptr<VulkanBuffer>, kFramesInFlight> probeResult_;   // wysokość tafli nad kamerą (pamięć hosta)
    std::array<VulkanImage, kCascades * 2> images_;   // 0..2 - przesunięcie, 3..5 - nachylenie
    std::array<VkImageView, kCascades * 2> sampledViews_{};   // wszystkie mipmapy (odczyt w oceanie)
    std::array<std::array<VkImageView, kMipLevels>, kCascades * 2> storageViews_{};   // każdy poziom osobno (zapis z compute)
    VulkanSampler sampler_;   // wpis do bindless go wymaga, ale shadery czytają mapy wspólnym globalSampler
    std::array<uint32_t, kCascades> displacementIndex_{};
    std::array<uint32_t, kCascades> slopeIndex_{};

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline rowsPipeline_ = VK_NULL_HANDLE;      // widmo w chwili t + FFT wierszy
    VkPipeline columnsPipeline_ = VK_NULL_HANDLE;   // FFT kolumn + zapis map przesunięcia i nachylenia
    VkDescriptorSetLayout mipSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout mipLayout_ = VK_NULL_HANDLE;
    VkPipeline mipPipeline_ = VK_NULL_HANDLE;       // mipmapy compute (ocean_mips.slang)
    VkDescriptorSetLayout probeSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout probeLayout_ = VK_NULL_HANDLE;
    VkPipeline probePipeline_ = VK_NULL_HANDLE;     // wysokość tafli nad kamerą (ocean_probe.slang)
};

}  // namespace engine3d
