#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <vector>
#include "render/renderer.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/descriptor_layouts.h"
#include "core/math.h"
#include "core/types.h"
#include "object/skydome_renderer.h"

namespace engine3d {

SkydomeRenderer::SkydomeRenderer() : name_("SkydomeRenderer") {}
// Zwalnia potoki nieba i chmur.
SkydomeRenderer::~SkydomeRenderer() {
    if (renderer_) {
        cleanup(renderer_->device());
    }
}

void SkydomeRenderer::configure(const SkydomeConfig& config, const std::string& shaderDir, const std::string& descName) {
    config_ = config;
    config_.enabled = true;
    shaderDir_ = shaderDir;
    descName_ = descName;
}

// Potoki nieba (trójkąt na cały ekran za sceną) i chmur przed terenem (czytają głębokość sceny), tekstury chmur.
void SkydomeRenderer::init(Renderer* renderer) {
    renderer_ = renderer;
    if (!enabled_) {
        ready_ = false;
        return;
    }

    VkDevice device = renderer_->device();
    VkDescriptorSetLayout descriptorSetLayout = renderer_->descriptorSetLayout();
    VkFormat colorFormat = renderer_->colorFormat();
    VkFormat depthFormat = renderer_->depthFormat();

    // Trójkąt na cały ekran: bez cullingu, głębokość tylko testowana (LEQUAL) - niebo zostaje w tle.
    const vk::ShaderModule vert(device, shaderDir_ + "/skydome.vert.spv");
    const vk::ShaderModule frag(device, shaderDir_ + "/skydome.frag.spv");

    pipelineLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout}, sizeof(SkydomePushConstants),
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "skydome");
    vk::GraphicsPipelineBuilder skyBuilder;
    skyBuilder.shaders(vert, frag)
        .polygonMode(renderer_->isWireframeEnabled() ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL)
        .cull(VK_CULL_MODE_NONE, VK_FRONT_FACE_CLOCKWISE)
        .depth(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
        .colorFormat(colorFormat)
        .depthFormat(depthFormat);
    if (vk::fragmentShadingRateEnabled()) pipelineFine_ = skyBuilder.build(device, pipelineLayout_, "skydome_fine");
    // Niebo w dzień zmienia się łagodnie - jeden kolor na blok 2 x 2 piksele (VRS, ok. 4x mniej pracy). Granica z
    // terenem zostaje ostra, bo test głębokości robi sprzęt dla każdego piksela. ENGINE_VRS=0 - porównanie.
    pipeline_ = skyBuilder.coarseShading(2, 2).build(device, pipelineLayout_, "skydome");
    // Przebieg 2: chmury przed obiektami - bez testu głębokości (shader sam porównuje odległość chmur z głębokością
    // sceny), mieszanie premultiplied: obraz * (1 - krycie) + światło chmur.
    const vk::ShaderModule cloudsFrag(device, shaderDir_ + "/skydome_clouds.frag.spv");
    cloudsPipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, cloudsFrag, "fragmentClouds")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(colorFormat, vk::BlendMode::Premultiplied)
        .depthFormat(depthFormat)
        .build(device, pipelineLayout_, "skydome_clouds");

    // Tablica nieba przeżywa przebudowę potoków (tryb siatki) - klatka w trakcie nagrywania już jej użyła.
    if (skyLutPipeline_ == VK_NULL_HANDLE) createSkyLut(device);

    ready_ = true;
    // Raz: dołączamy przebieg chmur do renderera (gry nie muszą o nim wiedzieć).
    if (!cloudsPass_ && !renderer_->getFeature("SkydomeClouds")) {
        cloudsPass_ = std::make_shared<SkydomeCloudsPass>(weak_from_this());
        renderer_->addFeature(cloudsPass_);
    }
}

// Tablica nieba: mały obraz RGBA16F (kolor nieba po ekspozycji) i potok compute mainSkyLut z tymi samymi push
// constants co niebo. Obraz trafia do tablicy bindless (bindFeatureImage w preRender), shader nieba czyta go po indeksie.
void SkydomeRenderer::createSkyLut(VkDevice device) {
    if (const char* v = std::getenv("ENGINE_SKY_LUT")) useSkyLut_ = v[0] != '0';
    if (!useSkyLut_) return;
    skyLutImage_ = VulkanImage::create2D(renderer_->context(), kSkyLutWidth, kSkyLutHeight, 1,
                                         VK_FORMAT_R16G16B16A16_SFLOAT,
                                         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    skyLutView_ = skyLutImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    skyLutSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(device, VK_FILTER_LINEAR));
    skyLutSetLayout_ = createStorageImageSetLayout(device);
    skyLutLayout_ = vk::createPipelineLayout(device, {renderer_->descriptorSetLayout(), skyLutSetLayout_},
                                             sizeof(SkydomePushConstants), VK_SHADER_STAGE_COMPUTE_BIT, "skydome_lut");
    skyLutPipeline_ = vk::createComputePipeline(device, skyLutLayout_, shaderDir_ + "/skydome_lut.comp.spv", "mainSkyLut");
    skyLutInitialized_ = false;
}

// Pora dnia (cykl dnia i nocy z time_) oraz wysokość i kierunek słońca na niebie.
void SkydomeRenderer::updateSun() {
    config_.timeOfDay = std::fmod(11.0f + time_ * 0.05f, 24.0f);
    if (config_.timeOfDay < 0.0f) config_.timeOfDay += 24.0f;
    config_.timeOfDay = hour();

    float hourAngle = (config_.timeOfDay - 6.0f) / 12.0f * PI;
    float tiltRad = 35.0f * PI / 180.0f;
    float y = std::sin(hourAngle) * std::cos(tiltRad);
    config_.sunElevation = std::asin(y) * 180.0f / PI;
    config_.sunAzimuth = std::atan2(std::sin(hourAngle) * std::sin(tiltRad), -std::cos(hourAngle)) * 180.0f / PI;
}

// Przed przebiegami klatki: słońce i wysokość kamery tej klatki, potem compute liczy tablicę nieba (256 x 128 tekseli
// po 24 kroki rozpraszania - ułamek pracy w porównaniu z liczeniem każdego piksela nieba na ekranie).
void SkydomeRenderer::preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!enabled_ || !ready_) return;
    updateSun();
    cameraHeight_ = std::max(0.0f, view.cameraPosition.y) * atmosphere_.metersPerUnit;
    if (skyLutPipeline_ == VK_NULL_HANDLE) return;

    // Poprzednia klatka mogła jeszcze czytać tablicę (niebo, chmury, mapa otoczenia) - zapis dopiero po tych odczytach.
    vk::imageBarrier(cmd, {.image = skyLutImage_.handle(),
                           .oldLayout = skyLutInitialized_ ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});
    skyLutInitialized_ = true;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skyLutPipeline_);
    VkDescriptorSet frameSet = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skyLutLayout_, 0, 1, &frameSet, 0, nullptr);
    VkDescriptorImageInfo storageInfo{VK_NULL_HANDLE, skyLutView_, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    write.descriptorCount = 1;
    write.pImageInfo = &storageInfo;
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skyLutLayout_, 1, 1, &write);

    const SkydomePushConstants push =
        makePushConstants(view.cameraPosition, cloudTime_ >= 0.0f ? cloudTime_ : time_, config_, -1, 0);
    vkCmdPushConstants(cmd, skyLutLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, (kSkyLutWidth + 7) / 8, (kSkyLutHeight + 7) / 8, 1);

    vk::imageBarrier(cmd, {.image = skyLutImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    // Set bindless tej klatki GPU już nie używa (renderer czekał na koniec poprzedniego użycia slotu).
    skyLutIndex_ = renderer_->bindFeatureImage("skydome_lut", frameIndex, skyLutView_, skyLutSampler_.handle(),
                                               VK_IMAGE_LAYOUT_GENERAL);
}

// Chmury przed terenem: ten sam shader nieba w trybie chmur, z głębokością sceny (chmura zakrywa tylko to, co dalej niż ona).
void SkydomeRenderer::renderClouds(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!enabled_ || !ready_ || cloudsPipeline_ == VK_NULL_HANDLE) return;
    const int depthIndex = static_cast<int>(renderer_->getTextureIndex("ocean_scene_depth"));
    VkDescriptorSet set = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    recordDrawCommands(cmd, view.cameraPosition, cloudTime_ >= 0.0f ? cloudTime_ : time_, set, config_, cloudsPipeline_, depthIndex);
}

// Rysuje niebo; po przełączeniu trybu siatki odtwarza potoki.
void SkydomeRenderer::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!enabled_ || !renderer_) return;

    bool currentWireframe = renderer_->isWireframeEnabled();
    if (currentWireframe != lastWireframe_) {
        lastWireframe_ = currentWireframe;
        if (ready_) {
            renderer_->waitIdle();
            destroyDrawPipelines(renderer_->device());   // bez tablicy nieba - ta klatka już ją nagrała (preRender)
        }
        init(renderer_);
    }

    if (!ready_) return;

    // Upływ pory dnia i wysokość słońca (cykl dnia i nocy) - to samo co w preRender, wynik zależy tylko od czasu.
    updateSun();
    cameraHeight_ = std::max(0.0f, view.cameraPosition.y) * atmosphere_.metersPerUnit;
    VkDescriptorSet cloudDescSet = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    recordDrawCommands(cmd, view.cameraPosition, cloudTime_ >= 0.0f ? cloudTime_ : time_, cloudDescSet, config_, skyPipeline(), -1);
}

// Potok nieba dla tej klatki: zgrubny, gdy słońce jest nad horyzontem (gwiazd nie widać), nocą i o zmierzchu pełny.
VkPipeline SkydomeRenderer::skyPipeline() const {
    const bool starsVisible = sunElevationDegrees() < 2.0f && starBrightness_ > 0.0f;
    const bool fine = starsVisible || !vk::coarseShadingActive();   // panel debugowania może wyłączyć VRS w locie
    return fine && pipelineFine_ != VK_NULL_HANDLE ? pipelineFine_ : pipeline_;
}

// Jedna ściana mapy otoczenia: to samo niebo (bez przebiegu chmur przed terenem), kierunki pikseli z numeru ściany.
// Stan pory dnia i wysokość kamery są z ostatniego render() - mapa odświeża się co kilka klatek, więc to wystarcza.
void SkydomeRenderer::renderEnvironmentFace(VkCommandBuffer cmd, uint32_t frameIndex, const EnvironmentFace& face) {
    if (!enabled_ || !ready_ || !renderer_) return;
    VkDescriptorSet set = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    recordDrawCommands(cmd, face.cameraPosition, cloudTime_ >= 0.0f ? cloudTime_ : time_, set, config_, pipeline_, -1,
                       face.face + 1);
}

// Niszczy potoki rysowania nieba i chmur (przebudowa po przełączeniu trybu siatki); tablica nieba zostaje.
void SkydomeRenderer::destroyDrawPipelines(VkDevice device) {
    if (pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device, pipeline_, nullptr);
        pipeline_ = VK_NULL_HANDLE;
    }
    if (pipelineFine_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device, pipelineFine_, nullptr);
        pipelineFine_ = VK_NULL_HANDLE;
    }
    if (cloudsPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device, cloudsPipeline_, nullptr);
        cloudsPipeline_ = VK_NULL_HANDLE;
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device, pipelineLayout_, nullptr);
        pipelineLayout_ = VK_NULL_HANDLE;
    }
    ready_ = false;
}

// Niszczy wszystko: potoki rysowania, potok i obraz tablicy nieba (zamykanie - GPU już skończyło pracę).
void SkydomeRenderer::cleanup(VkDevice device) {
    destroyDrawPipelines(device);
    if (skyLutPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device, skyLutPipeline_, nullptr);
    if (skyLutLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, skyLutLayout_, nullptr);
    if (skyLutSetLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, skyLutSetLayout_, nullptr);
    skyLutPipeline_ = VK_NULL_HANDLE;
    skyLutLayout_ = VK_NULL_HANDLE;
    skyLutSetLayout_ = VK_NULL_HANDLE;
    // Obraz zostaje wpisany w sety bindless, ale nic go już nie odczyta (zamykanie albo dodatek wyłączony).
    skyLutView_ = VK_NULL_HANDLE;
    skyLutImage_.reset();
    skyLutSampler_.reset();
    skyLutIndex_ = kSkyLutMissing;
    ready_ = false;
}

void SkydomeRenderer::recordDrawCommands(VkCommandBuffer commandBuffer, const Vec3& cameraPosition, float time,
                                         VkDescriptorSet cloudDescriptorSet, const SkydomeConfig& config, VkPipeline pipeline,
                                         int depthIndex, uint32_t captureFace) const {
    if (!ready_ || !enabled_) return;

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipelineLayout_, 0, 1, &cloudDescriptorSet, 0, nullptr);

    const SkydomePushConstants push = makePushConstants(cameraPosition, time, config, depthIndex, captureFace);

    vkCmdPushConstants(commandBuffer, pipelineLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(SkydomePushConstants), &push);

    vkCmdDraw(commandBuffer, 3, 1, 0, 0);   // jeden trójkąt na cały ekran (wierzchołki z SV_VertexID)
}

// Push constants nieba: kamera (z ekspozycją), czas chmur, słońce, parametry powietrza, chmury, ściana mapy otoczenia
// i indeks tablicy nieba. depthIndex >= 0 - przebieg chmur przed terenem (tekstura głębokości sceny).
SkydomePushConstants SkydomeRenderer::makePushConstants(const Vec3& cameraPosition, float time, const SkydomeConfig& config,
                                                        int depthIndex, uint32_t captureFace) const {
    const Vec3 sunDir = getSunDirection();
    const SkyAtmosphere& air = atmosphere_;

    SkydomePushConstants push{};
    push.cameraPosition[0] = cameraPosition.x;
    push.cameraPosition[1] = cameraPosition.y;
    push.cameraPosition[2] = cameraPosition.z;
    push.cameraPosition[3] = air.exposure;
    push.time = time;
    push.domeScale = config.domeScale;
    push.cloudCoverage = config.cloudCoverage;
    push.cloudCoverage = cloudCoverage();
    push.cloudSpeed0 = config.cloudSpeed0;
    push.cloudSpeed1 = config.cloudSpeed1;
    push.cloudScale0 = config.cloudScale0;
    push.cloudScale1 = config.cloudScale1;
    push.sunDirX = sunDir.x;
    push.sunDirY = sunDir.y;
    push.sunDirZ = sunDir.z;
    push.sunRadius = 0.012f;
    push.sunIntensity = air.sunIntensity;
    push.atmosphere[0] = air.radius;
    push.atmosphere[1] = air.height;
    push.atmosphere[2] = air.scaleHeight;
    push.atmosphere[3] = air.mie;
    push.rayleighG[0] = air.rayleigh.x;
    push.rayleighG[1] = air.rayleigh.y;
    push.rayleighG[2] = air.rayleigh.z;
    push.rayleighG[3] = air.mieG;
    push.skyMisc[0] = starBrightness_;
    push.skyMisc[1] = cameraHeight_;
    push.skyMisc[2] = milkyWay_;
    push.skyMisc[3] = atmosphere_.metersPerUnit;
    push.cloudParams[0] = getStorminess();
    push.cloudParams[1] = config.cirrus;
    push.cloudParams[2] = config.cloudHeight;
    push.cloudParams[3] = static_cast<float>(std::max(depthIndex, 0));   // przebieg chmur: tekstura głębokości sceny
    push.captureFace = captureFace;
    push.skyLutIndex = skyLutIndex_;
    return push;
}

// Pora dnia; ENGINE_SKY_HOUR=<godzina> ustawia ją na stałe w każdej grze (porównania zrzutów nieba).
float SkydomeRenderer::hour() const {
    static const char* fixedHour = std::getenv("ENGINE_SKY_HOUR");
    return fixedHour ? static_cast<float>(std::atof(fixedHour)) : config_.timeOfDay;
}

// Zachmurzenie; ENGINE_SKY_CLOUDS=<0..1> ustawia je na stałe (porównania zrzutów nieba, razem z ENGINE_SKY_HOUR).
float SkydomeRenderer::cloudCoverage() const {
    static const char* fixedClouds = std::getenv("ENGINE_SKY_CLOUDS");
    return fixedClouds ? static_cast<float>(std::atof(fixedClouds)) : config_.cloudCoverage;
}

// Burza: z konfiguracji albo (storminess < 0) sama narasta przy dużym zachmurzeniu. ENGINE_SKY_STORM=<0..1> - na stałe.
float SkydomeRenderer::getStorminess() const {
    static const char* fixedStorm = std::getenv("ENGINE_SKY_STORM");
    if (fixedStorm) return std::clamp(static_cast<float>(std::atof(fixedStorm)), 0.0f, 1.0f);
    if (config_.storminess >= 0.0f) return std::min(config_.storminess, 1.0f);
    const float t = std::clamp((cloudCoverage() - 0.6f) / 0.35f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Wysokość słońca nad horyzontem [stopnie] - z tego samego kierunku, z którego rysowane jest niebo.
float SkydomeRenderer::sunElevationDegrees() const {
    return std::asin(std::clamp(getSunDirection().y, -1.0f, 1.0f)) * 180.0f / PI;
}

// Kierunek do słońca z godziny: kąt godzinny (6:00 - wschód, 12:00 - najwyżej, 18:00 - zachód) po okręgu nachylonym
// o 35 stopni (słońce w południe nie stoi w zenicie).
Vec3 SkydomeRenderer::getSunDirection() const {
    float hourAngle = (hour() - 6.0f) / 12.0f * PI;
    float tiltRad = 35.0f * PI / 180.0f;
    float x = -std::cos(hourAngle);
    float y = std::sin(hourAngle) * std::cos(tiltRad);
    float z = std::sin(hourAngle) * std::sin(tiltRad);
    return Vec3{x, y, z};
}

// Barwa słońca z modelu atmosfery (ta sama, w jakiej rysowana jest tarcza): biała w południe, pomarańczowa i czerwona
// przy horyzoncie. Znormalizowana do jasności 1 - o sile światła decyduje getSunIntensity() (wysokość słońca).
Vec3 SkydomeRenderer::getSunColor() const {
    const Vec3 t = skySunTransmittance(atmosphere_, cameraHeight_, std::max(getSunDirection().y, -0.05f));
    const float m = std::max({t.x, t.y, t.z});
    if (m < 1e-4f) return Vec3{1.0f, 0.25f, 0.02f};   // noc: barwa zachodu (siła i tak bliska zeru)
    return Vec3{t.x / m, t.y / m, t.z / m};
}

// Siła słońca zależy od jego wysokości nad horyzontem: pełna od ~18°, łagodnie słabnie aż do horyzontu
// (-2°). Wcześniej siła szła za godziną z tabeli i spadała 7x między 16 a 17 (słońce wciąż ~12° nad
// horyzontem) - cienie gasły długo przed zachodem.
float SkydomeRenderer::getSunIntensity() const {
    constexpr float kDayIntensity = 4.5f;
    float k = std::clamp((sunElevationDegrees() + 2.0f) / 20.0f, 0.0f, 1.0f);
    k = k * k * (3.0f - 2.0f * k);   // smoothstep
    return kDayIntensity * k * (1.0f - 0.65f * getStorminess());   // gęste chmury burzowe zasłaniają słońce
}

// Siła światła otoczenia wg wysokości słońca: płynnie (smoothstep) od nocnej poświaty do dziennej wartości.
float SkydomeRenderer::getAmbientStrength() const {
    // Światło otoczenia gaśnie, gdy słońce schodzi z +10 do -12 stopni
    float ambientFactor = std::clamp((sunElevationDegrees() + 12.0f) / 22.0f, 0.0f, 1.0f);
    ambientFactor = ambientFactor * ambientFactor * (3.0f - 2.0f * ambientFactor); // Smoothstep
    
    // W nocy delikatna poświata (SkydomeConfig::nightAmbient) - dawniej 0,065 razy ciemny granat i scena była czarna.
    float nightStrength = config_.nightAmbient;
    float dayStrength = 0.28f;
    return nightStrength + (dayStrength - nightStrength) * ambientFactor;
}

// Barwa otoczenia: kolor nieba w zenicie z modelu atmosfery (błękit w dzień, róż i fiolet o zmierzchu), w nocy chłodny
// granat. Znormalizowana tak, żeby najjaśniejsza składowa wynosiła ok. 0,45 - siłę daje getAmbientStrength().
Vec3 SkydomeRenderer::getAmbientColor() const {
    float ambientFactor = std::clamp((sunElevationDegrees() + 12.0f) / 22.0f, 0.0f, 1.0f);
    ambientFactor = ambientFactor * ambientFactor * (3.0f - 2.0f * ambientFactor);   // smoothstep
    const Vec3 nightColor{0.20f, 0.25f, 0.42f};   // chłodne światło księżyca (dawniej 0,08/0,10/0,18 - prawie czerń)
    const Vec3 zenith = skyRadiance(atmosphere_, Vec3{0.0f, 1.0f, 0.0f}, getSunDirection(), cameraHeight_, 12);
    const float m = std::max({zenith.x, zenith.y, zenith.z});
    Vec3 day = m > 1e-4f ? Vec3{zenith.x / m * 0.45f, zenith.y / m * 0.45f, zenith.z / m * 0.45f} : nightColor;
    day = lerp(day, Vec3{0.30f, 0.32f, 0.35f}, getStorminess());   // pod chmurami burzowymi światło szare
    return lerp(nightColor, day, ambientFactor);
}

Vec3 SkydomeRenderer::getHorizonColor() const {
    const Vec3 sun = getSunDirection();
    Vec3 flat{sun.x, 0.0f, sun.z};
    if (flat.x * flat.x + flat.z * flat.z < 1e-6f) flat = {1.0f, 0.0f, 0.0f};
    flat = normalize(flat);
    const Vec3 a = skyRadiance(atmosphere_, Vec3{flat.x, 0.04f, flat.z}, sun, cameraHeight_, 12);
    const Vec3 b = skyRadiance(atmosphere_, Vec3{-flat.x, 0.04f, -flat.z}, sun, cameraHeight_, 12);
    return Vec3{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f};
}

}  // namespace engine3d
