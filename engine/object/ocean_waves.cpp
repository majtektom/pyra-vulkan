#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>
#include "core/logger.h"
#include "render/renderer.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/descriptor_layouts.h"
#include "object/ocean_waves.h"

namespace engine3d {

namespace {

// Układ = OceanFftPush w ocean/ocean_fft.slang (48 B).
struct FftPush {
    float cascadeLength[4];
    float time;
    float repeatPeriod;
    float choppiness;
    float deltaTime;
    uint32_t firstFrame;
    uint32_t pad[3];
};
static_assert(sizeof(FftPush) == 48);

// Układ = OceanProbePush w ocean/ocean_probe.slang (32 B).
struct ProbePush {
    float cascadeLength[4];
    float camera[2];
    float pad[2];
};
static_assert(sizeof(ProbePush) == 32);

constexpr uint32_t kN = OceanWaves::kResolution;
// W tym czasie morze pokonuje ok. 63% drogi do nowego wiatru [s].
constexpr float kWindResponseSeconds = 4.0f;

}  // namespace

// Zwalnia zasoby GPU fal.
OceanWaves::~OceanWaves() {
    destroy();
}

// Wszystko, co potrzebne do liczenia fal: widmo startowe (CPU -> VRAM), bufor roboczy, obrazy wyników i potoki.
void OceanWaves::create(Renderer* renderer, const std::string& shaderDir, const OceanConfig& config) {
    renderer_ = renderer;
    config_ = config;
    targetWind_ = currentWind_ = builtWind_ = clampedWind(config.wind);
    const SeaState sea = seaStateFor(currentWind_);
    const OceanSpectrum initial = buildOceanSpectrum(config_, currentWind_, cascadeLengthsFor(sea.peakLength));
    applySpectrum(initial);
    LOG_INFO("Ocean: wiatr {:.1f} m/s, rozbieg {:.0f} km - fala szczytowa {:.1f} m, wysokość znacząca {:.2f} m",
             currentWind_.speed, currentWind_.fetchKm, sea.peakLength, 4.0f * heightDeviation_);
    for (uint32_t c = 0; c < kCascades; ++c) {
        LOG_INFO("Ocean FFT: kaskada {} ({:.1f} m) - wysokość {:.3f} m, nachylenie {:.3f}", c, cascadeLength_[c],
                 initial.cascadeDeviation[c], initial.cascadeSlope[c]);
    }
    initialSpectrum_ = VulkanBuffer::createDeviceLocal(renderer_->context(), initial.amplitudes.data(),
        sizeof(float) * initial.amplitudes.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    initialSpectrum_->setName("ocean_fft_initial_spectrum");
    spectrum_ = std::make_unique<VulkanBuffer>(renderer_->context(),
        VkDeviceSize(sizeof(float) * 4) * kN * kN * kCascades * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    spectrum_->setName("ocean_fft_spectrum");
    surfaceHeight_ = previousSurfaceHeight_ = 0.0f;
    for (auto& result : probeResult_) {
        result = std::make_unique<VulkanBuffer>(renderer_->context(), sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                VK_MEMORY_PROPERTY_HOST_CACHED_BIT);   // czyta CPU
        result->setName("ocean_surface_height");
        result->upload(&surfaceHeight_, sizeof(float));   // zanim karta coś policzy - spokojna woda
    }
    createImages();
    createPipelines(shaderDir);
    lastTime_ = -1.0f;
    imagesInitialized_ = false;
}

// Przejmuje parametry fal z gotowego widma (boki łat, wysokość, ostrość grzbietów). Razem z nimi musi trafić na GPU
// bufor amplitud - inaczej jedna klatka miałaby fale rozciągnięte do złych łat.
void OceanWaves::applySpectrum(const OceanSpectrum& spectrum) {
    cascadeLength_ = spectrum.cascadeLength;
    heightDeviation_ = spectrum.heightDeviation;
    choppiness_ = spectrum.choppiness;
    slopeDeviation_ = std::hypot(spectrum.cascadeSlope[0], spectrum.cascadeSlope[1], spectrum.cascadeSlope[2]);
    // Ściśnięcie tafli (1 - J) to w przybliżeniu suma k x wysokość x ostrość, czyli tyle co nachylenie x ostrość. Waga
    // średniej kaskady i pominięcie najmniejszej - jak kCascadeFoamWeight w ocean.slang.
    squeezeDeviation_ = choppiness_ * std::hypot(spectrum.cascadeSlope[0], 0.8f * spectrum.cascadeSlope[1]);
}

// Zapamiętuje nowy kształt fal; widmo zleci followWind w najbliższej klatce. Ta sama wartość nic nie kosztuje.
void OceanWaves::setShape(float waveHeightScale, float peakEnhancement) {
    if (waveHeightScale == config_.waveHeightScale && peakEnhancement == config_.peakEnhancement) return;
    config_.waveHeightScale = waveHeightScale;
    config_.peakEnhancement = peakEnhancement;
    shapeChanged_ = true;
}

// Przybliża wiatr morza do wiatru z gry i zleca nowe widmo, gdy zmienił się zauważalnie. Skok wiatru od razu dałby
// skok fal; prawdziwe morze też reaguje z opóźnieniem (tam trwa to godziny, tu kilka sekund).
void OceanWaves::followWind(float deltaTime) {
    const float blend = 1.0f - std::exp(-deltaTime / kWindResponseSeconds);
    currentWind_.speed += (targetWind_.speed - currentWind_.speed) * blend;
    // Rozbieg zmienia się o rzędy wielkości (jezioro - ocean), więc płynnie idzie jego logarytm.
    currentWind_.fetchKm *= std::pow(targetWind_.fetchKm / currentWind_.fetchKm, blend);
    // Kierunek krótszą drogą: z 350 na 10 stopni to +20, nie -340.
    const float turn = std::remainder(targetWind_.directionDegrees - currentWind_.directionDegrees, 360.0f);
    currentWind_.directionDegrees += turn * blend;

    const bool changed = shapeChanged_ || std::fabs(currentWind_.speed - builtWind_.speed) > 0.05f ||
                         std::fabs(std::log(currentWind_.fetchKm / builtWind_.fetchKm)) > 0.02f ||
                         std::fabs(std::remainder(currentWind_.directionDegrees - builtWind_.directionDegrees, 360.0f)) > 0.5f;
    if (changed && !pendingSpectrum_.valid()) startSpectrumBuild();
}

// Liczy widmo dla bieżącego wiatru w osobnym wątku (kilkanaście ms - w wątku gry byłoby zacięcie). Łaty zostają te same,
// dopóki mieszczą fale: zmiana ich boków przesuwa cały wzór fal (widoczny przeskok).
void OceanWaves::startSpectrumBuild() {
    builtWind_ = currentWind_;
    shapeChanged_ = false;
    const float peakLength = seaStateFor(currentWind_).peakLength;
    const auto lengths = cascadesFit(cascadeLength_, peakLength) ? cascadeLength_ : cascadeLengthsFor(peakLength);
    pendingSpectrum_ = std::async(std::launch::async, [config = config_, wind = currentWind_, lengths] {
        return buildOceanSpectrum(config, wind, lengths);
    });
}

// Gotowe widmo z wątku w tle -> bufor pośredni tej klatki -> kopia do VRAM w poleceniach klatki (bez czekania na GPU:
// bufor klatki frameIndex jest wolny, bo renderer poczekał na jej poprzednie użycie). Zwraca true, gdy widmo jest nowe.
bool OceanWaves::uploadFinishedSpectrum(VkCommandBuffer cmd, uint32_t frameIndex) {
    if (!pendingSpectrum_.valid() || pendingSpectrum_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
    const OceanSpectrum spectrum = pendingSpectrum_.get();
    applySpectrum(spectrum);
    const VkDeviceSize size = sizeof(float) * spectrum.amplitudes.size();
    auto& staging = spectrumStaging_[frameIndex];
    if (!staging) {
        staging = std::make_unique<VulkanBuffer>(renderer_->context(), size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        staging->setName("ocean_fft_spectrum_staging");
    }
    staging->upload(spectrum.amplitudes.data(), size);

    // Poprzednia klatka mogła jeszcze czytać stare widmo.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
                      VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    const VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(cmd, staging->handle(), initialSpectrum_->handle(), 1, &region);
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    return true;
}

// Obrazy wyników (RGBA16F z mipmapami) - cały czas w układzie GENERAL: zapisuje je compute (FFT i mipmapy), czyta
// ocean (widok wszystkich poziomów, sampler z powtarzaniem - łata kafelkuje cały ocean). Do zapisu każdy poziom ma
// osobny widok (obraz do zapisu w shaderze widzi jeden poziom).
void OceanWaves::createImages() {
    VkDevice device = renderer_->device();
    for (uint32_t i = 0; i < kCascades * 2; ++i) {
        images_[i] = VulkanImage::create2D(renderer_->context(), kN, kN, kMipLevels, VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        images_[i].setName(i < kCascades ? "ocean_displacement" : "ocean_slope");
        sampledViews_[i] = images_[i].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        for (uint32_t level = 0; level < kMipLevels; ++level) {
            VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
            info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
            storageViews_[i][level] = images_[i].createView(info);
        }
    }
    // Element tablicy bindless musi mieć sampler, ale shadery czytają ją samplerem sceny (globalSampler = element 0):
    // o filtrowaniu map fal decyduje sampleWaveMap w ocean.slang, nie to ustawienie.
    sampler_ = VulkanSampler(renderer_->context(),
        vk::createSampler(device, renderer_->physicalDevice(), kMipLevels, TextureFilter::Trilinear, AddressMode::Repeat));
}

// Potoki compute: widmo + FFT wierszy, FFT kolumn + zapis map (wspólny układ), mipmapy i wysokość tafli nad kamerą.
void OceanWaves::createPipelines(const std::string& shaderDir) {
    VkDevice device = renderer_->device();
    setLayout_ = createPushSetLayout(device,
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
         VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
        VK_SHADER_STAGE_COMPUTE_BIT, "ocean_fft");
    pipelineLayout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(FftPush), VK_SHADER_STAGE_COMPUTE_BIT,
                                               "ocean_fft");
    rowsPipeline_ = vk::createComputePipeline(device, pipelineLayout_, shaderDir + "/ocean_fft_rows.comp.spv",
                                              "mainFftRows");
    columnsPipeline_ = vk::createComputePipeline(device, pipelineLayout_, shaderDir + "/ocean_fft_columns.comp.spv",
                                                 "mainFftColumns");

    mipSetLayout_ = createPushSetLayout(device,
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
        VK_SHADER_STAGE_COMPUTE_BIT, "ocean_mips");
    mipLayout_ = vk::createPipelineLayout(device, {mipSetLayout_}, sizeof(uint32_t) * 4, VK_SHADER_STAGE_COMPUTE_BIT,
                                          "ocean_mips");
    mipPipeline_ = vk::createComputePipeline(device, mipLayout_, shaderDir + "/ocean_mips.comp.spv", "mainDownsample");

    probeSetLayout_ = createPushSetLayout(device,
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, VK_SHADER_STAGE_COMPUTE_BIT, "ocean_probe");
    probeLayout_ = vk::createPipelineLayout(device, {probeSetLayout_}, sizeof(ProbePush), VK_SHADER_STAGE_COMPUTE_BIT,
                                            "ocean_probe");
    probePipeline_ = vk::createComputePipeline(device, probeLayout_, shaderDir + "/ocean_probe.comp.spv", "mainSurfaceHeight");
}

// Niszczy potoki, bufory i obrazy (wołać, gdy GPU już ich nie używa).
void OceanWaves::destroy() {
    if (pendingSpectrum_.valid()) pendingSpectrum_.get();   // wątek w tle nie może przeżyć obiektu
    if (!renderer_) return;
    VkDevice device = renderer_->device();
    vk::destroyPipeline(device, rowsPipeline_, columnsPipeline_, mipPipeline_, probePipeline_);
    vk::destroyPipelineLayout(device, pipelineLayout_, mipLayout_, probeLayout_);
    vk::destroyDescriptorSetLayout(device, setLayout_, mipSetLayout_, probeSetLayout_);
    for (auto& image : images_) image.reset();
    sampledViews_ = {};
    storageViews_ = {};
    sampler_.reset();
    initialSpectrum_.reset();
    for (auto& staging : spectrumStaging_) staging.reset();
    for (auto& result : probeResult_) result.reset();
    spectrum_.reset();
    renderer_ = nullptr;
}

// Mipmapy wszystkich 6 obrazów compute (ocean_mips.slang): poziom 0 -> 1..4, potem 4 -> 5..8. Dispatche różnych
// obrazów są niezależne (GPU liczy je równolegle), bariera tylko między dwiema rundami.
void OceanWaves::generateMipmaps(VkCommandBuffer cmd) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, mipPipeline_);
    for (uint32_t sourceLevel : {0u, 4u}) {
        if (sourceLevel != 0) {
            // Druga runda tylko czyta poziom 4, ale ten sam shader umie też do niego pisać (w pierwszej) i walidacja nie wie,
            // którą gałęzią pójdzie - stąd także zapis.
            vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                              VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                              VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        }
        const uint32_t push[4] = {sourceLevel, 0, 0, 0};
        vkCmdPushConstants(cmd, mipLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
        for (uint32_t i = 0; i < kCascades * 2; ++i) {
            std::array<VkDescriptorImageInfo, kMipLevels> infos{};
            std::array<VkWriteDescriptorSet, kMipLevels> writes{};
            for (uint32_t level = 0; level < kMipLevels; ++level) {
                infos[level] = {VK_NULL_HANDLE, storageViews_[i][level], VK_IMAGE_LAYOUT_GENERAL};
                writes[level] = vk::imageWrite(level, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &infos[level]);
            }
            vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, mipLayout_, 0, kMipLevels, writes.data());
            const uint32_t groups = (kN >> sourceLevel) / 16;   // kafle 16 x 16 poziomu wejściowego
            vkCmdDispatch(cmd, groups, groups, 1);
        }
    }
}

// Wysokość tafli nad kamerą w tej klatce: ostatni odczyt + tyle, o ile zmieni się przez kFramesInFlight klatek. Granica
// chroni przed skokiem prognozy po zacięciu klatki albo przeniesieniu kamery.
float OceanWaves::surfaceHeight() const {
    const float change = (surfaceHeight_ - previousSurfaceHeight_) * float(kFramesInFlight);
    return surfaceHeight_ + std::clamp(change, -0.5f, 0.5f);
}

// Wysokość tafli, którą karta policzyła przy poprzednim użyciu bufora klatki frameIndex (renderer już na nią poczekał).
void OceanWaves::readSurfaceHeight(uint32_t frameIndex) {
    previousSurfaceHeight_ = surfaceHeight_;
    surfaceHeight_ = *static_cast<const float*>(probeResult_[frameIndex]->map());
}

// Zleca policzenie wysokości tafli nad kamerą (ocean_probe.slang) z map fal tej klatki. Także gdy same mapy stoją -
// kamera mogła się przesunąć.
void OceanWaves::probeSurfaceHeight(VkCommandBuffer cmd, uint32_t frameIndex, const Vec3& camera) {
    ProbePush push{};
    for (uint32_t c = 0; c < kCascades; ++c) push.cascadeLength[c] = cascadeLength_[c];
    push.camera[0] = camera.x;
    push.camera[1] = camera.z;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, probePipeline_);
    const VkDescriptorBufferInfo resultInfo{probeResult_[frameIndex]->handle(), 0, VK_WHOLE_SIZE};
    std::array<VkDescriptorImageInfo, kCascades> imageInfos{};
    std::array<VkWriteDescriptorSet, kCascades + 1> writes{};
    for (uint32_t c = 0; c < kCascades; ++c) {
        imageInfos[c] = {VK_NULL_HANDLE, storageViews_[c][0], VK_IMAGE_LAYOUT_GENERAL};
        writes[c] = vk::imageWrite(c, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imageInfos[c]);
    }
    writes[kCascades] = vk::bufferWrite(kCascades, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &resultInfo);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, probeLayout_, 0, uint32_t(writes.size()), writes.data());
    vkCmdPushConstants(cmd, probeLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, 1, 1, 1);
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
}

// Czy mapy z poprzedniej klatki są nadal dobre: tafla stoi (pauza gry, waveSpeed 0) albo jest zupełnie płaska (wiatr 0).
// Piana pamięta poprzednie klatki i gaśnie jeszcze chwilę po zatrzymaniu fal, więc gdy czas gry płynie, liczymy dalej
// przez kFoamSettleSeconds.
bool OceanWaves::mapsUpToDate(float deltaTime, float waveTime, bool newSpectrum) {
    constexpr float kFoamSettleSeconds = 10.0f;
    const bool flat = heightDeviation_ < 1e-4f && slopeDeviation_ < 1e-4f;
    const bool still = imagesInitialized_ && !newSpectrum && (flat || waveTime == lastWaveTime_);
    lastWaveTime_ = waveTime;
    stillSeconds_ = still ? stillSeconds_ + deltaTime : 0.0f;
    return still && (deltaTime == 0.0f || stillSeconds_ > kFoamSettleSeconds);
}

// Jedna klatka fal: nowy wiatr i widmo, mapy fal (computeWaves - gdy tafla się rusza i ją widać), potem wpis obrazów do
// tablicy bindless tej klatki (numery są stałe, ale set każdej klatki w locie trzeba uzupełnić osobno).
void OceanWaves::update(VkCommandBuffer cmd, uint32_t frameIndex, float time, float waveTime, const Vec3& camera, bool needed) {
    if (!ready()) return;
    const float deltaTime = lastTime_ < 0.0f ? 0.0f : std::clamp(time - lastTime_, 0.0f, 0.1f);
    lastTime_ = time;
    followWind(deltaTime);
    const bool newSpectrum = uploadFinishedSpectrum(cmd, frameIndex);
    if (!needed && imagesInitialized_) {
        skippedSeconds_ += deltaTime;
        mapsSkipped_ = true;
    } else if (!mapsUpToDate(deltaTime, waveTime, newSpectrum || mapsSkipped_)) {
        computeWaves(cmd, waveTime, skippedSeconds_ + deltaTime);   // piana gaśnie także za czas, gdy nikt nie patrzył
        skippedSeconds_ = 0.0f;
        mapsSkipped_ = false;
    }
    readSurfaceHeight(frameIndex);
    probeSurfaceHeight(cmd, frameIndex, camera);

    static const char* kDisplacementNames[kCascades] = {"ocean_displacement0", "ocean_displacement1", "ocean_displacement2"};
    static const char* kSlopeNames[kCascades] = {"ocean_slope0", "ocean_slope1", "ocean_slope2"};
    for (uint32_t c = 0; c < kCascades; ++c) {
        displacementIndex_[c] = renderer_->bindFeatureImage(kDisplacementNames[c], frameIndex, sampledViews_[c],
            sampler_.handle(), VK_IMAGE_LAYOUT_GENERAL);
        slopeIndex_[c] = renderer_->bindFeatureImage(kSlopeNames[c], frameIndex, sampledViews_[kCascades + c],
            sampler_.handle(), VK_IMAGE_LAYOUT_GENERAL);
    }
}

// Mapy fal w chwili waveTime: widmo i FFT wierszy -> FFT kolumn i obrazy -> mipmapy.
void OceanWaves::computeWaves(VkCommandBuffer cmd, float waveTime, float deltaTime) {
    const bool firstFrame = !imagesInitialized_;

    if (!imagesInitialized_) {
        // Pierwsza klatka: obrazy bez treści -> układ GENERAL na stałe (zapis z compute i odczyt w oceanie).
        std::array<vk::ImageBarrier, kCascades * 2> barriers{};
        for (uint32_t i = 0; i < kCascades * 2; ++i) {
            barriers[i] = {.image = images_[i].handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_NONE, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
        }
        vk::imageBarriers(cmd, barriers.data(), kCascades * 2);
        imagesInitialized_ = true;
    }
    // Poprzednia klatka mogła jeszcze czytać obrazy (ocean) i bufor roboczy (FFT kolumn) - nadpisujemy je dopiero potem.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

    FftPush push{};
    for (uint32_t c = 0; c < kCascades; ++c) push.cascadeLength[c] = cascadeLength_[c];
    push.time = std::fmod(std::max(waveTime, 0.0f), kRepeatPeriod);
    push.repeatPeriod = kRepeatPeriod;
    push.choppiness = choppiness_;
    push.deltaTime = deltaTime;
    push.firstFrame = firstFrame ? 1u : 0u;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rowsPipeline_);
    // Deskryptory wpisane raz - drugi potok ma ten sam układ, więc zostają.
    const VkDescriptorBufferInfo initialInfo{initialSpectrum_->handle(), 0, VK_WHOLE_SIZE};
    const VkDescriptorBufferInfo spectrumInfo{spectrum_->handle(), 0, VK_WHOLE_SIZE};
    std::array<VkDescriptorImageInfo, kCascades * 2> imageInfos{};
    std::array<VkWriteDescriptorSet, 2 + kCascades * 2> writes{};
    writes[0] = vk::bufferWrite(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &initialInfo);
    writes[1] = vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &spectrumInfo);
    for (uint32_t i = 0; i < kCascades * 2; ++i) {
        imageInfos[i] = {VK_NULL_HANDLE, storageViews_[i][0], VK_IMAGE_LAYOUT_GENERAL};
        writes[2 + i] = vk::imageWrite(2 + i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &imageInfos[i]);
    }
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout_, 0, uint32_t(writes.size()), writes.data());
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, 1, kN, kCascades);   // grupa = jeden wiersz jednej kaskady (widmo + FFT wzdłuż X)

    // Wiersze gotowe -> FFT kolumn je czyta.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, columnsPipeline_);
    vkCmdDispatch(cmd, 1, kN, kCascades);   // grupa = jedna kolumna jednej kaskady (FFT wzdłuż Z + zapis map)
    // Poziom 0 gotowy -> mipmapy go czytają.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    generateMipmaps(cmd);
    // Wszystkie poziomy gotowe -> odczyt w shaderach wierzchołków i pikseli oceanu (poziom 0 - też w ocean_probe).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

}  // namespace engine3d
