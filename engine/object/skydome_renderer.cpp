#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>
#include "core/env.h"
#include "render/renderer.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/descriptor_layouts.h"
#include "core/math.h"
#include "core/types.h"
#include "object/cloud_noise.h"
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
    pipelineFine_ = skyBuilder.build(device, pipelineLayout_, "skydome_fine");
    // Niebo w dzień zmienia się łagodnie - jeden kolor na blok 2 x 2 piksele (VRS, ok. 4x mniej pracy). Granica z
    // terenem zostaje ostra, bo test głębokości robi sprzęt dla każdego piksela. ENGINE_VRS=0 - porównanie.
    pipelineTwilight_ = skyBuilder.coarseShading(2, 2).build(device, pipelineLayout_, "skydome_twilight");
    // W pełni dnia gwiazd nie ma - potok bez ich kodu (kNightSky, shared/frame/shader_variant.slang).
    pipeline_ = skyBuilder.fragmentConstant(vk::kShaderConstantNightSky, false).build(device, pipelineLayout_, "skydome");
    createHalfSkyPipelines(device, vert);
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

    if (!cloudLatticeImage_.handle()) createCloudNoise(device);
    // Tablica nieba przeżywa przebudowę potoków (tryb siatki) - klatka w trakcie nagrywania już jej użyła.
    if (skyLutPipeline_ == VK_NULL_HANDLE) createSkyLut(device);

    ready_ = true;
    // Raz: dołączamy przebieg chmur do renderera (gry nie muszą o nim wiedzieć).
    if (!cloudsPass_ && !renderer_->getFeature("SkydomeClouds")) {
        cloudsPass_ = std::make_shared<SkydomeCloudsPass>(weak_from_this());
        renderer_->addFeature(cloudsPass_);
    }
}

// Potoki nieba w połowie rozdzielczości - tylko gdy karta nie ma VRS (z nim to samo robi sprzęt). Krok 1 rysuje do małego
// obrazu bez głębokości, krok 2 na scenę z tym samym testem głębokości co zwykłe niebo.
void SkydomeRenderer::createHalfSkyPipelines(VkDevice device, const vk::ShaderModule& vert) {
    if (vk::fragmentShadingRateEnabled() || renderer_->isWireframeEnabled()) return;
    const vk::ShaderModule half(device, shaderDir_ + "/skydome_half.frag.spv");
    vk::GraphicsPipelineBuilder halfBuilder;
    halfBuilder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, half, "fragmentHalf")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(VK_FORMAT_R16G16B16A16_SFLOAT);
    halfTwilightPipeline_ = halfBuilder.build(device, pipelineLayout_, "skydome_half_twilight");
    halfPipeline_ = halfBuilder.fragmentConstant(vk::kShaderConstantNightSky, false).build(device, pipelineLayout_, "skydome_half");

    const vk::ShaderModule upscale(device, shaderDir_ + "/skydome_upscale.frag.spv");
    vk::GraphicsPipelineBuilder upscaleBuilder;
    upscaleBuilder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, upscale, "fragmentUpscale")
        .cull(VK_CULL_MODE_NONE)
        .depth(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
        .colorFormat(renderer_->colorFormat())
        .depthFormat(renderer_->depthFormat());
    upscaleNightPipeline_ = upscaleBuilder.build(device, pipelineLayout_, "skydome_upscale_night");
    upscalePipeline_ = upscaleBuilder.fragmentConstant(vk::kShaderConstantNightSky, false)
        .build(device, pipelineLayout_, "skydome_upscale");
}

// Mały obraz nieba: pół boku sceny (w górę, żeby nieparzysty brzeg też miał swój piksel). Po zmianie rozmiaru okna albo
// skali rozdzielczości - od nowa.
void SkydomeRenderer::ensureHalfSkyImage() {
    const VkExtent2D full = renderer_->sceneExtent();
    const VkExtent2D half{(full.width + 1) / 2, (full.height + 1) / 2};
    if (halfSkyView_ != VK_NULL_HANDLE && half.width == halfSkyExtent_.width && half.height == halfSkyExtent_.height) return;
    if (halfSkyView_ != VK_NULL_HANDLE) renderer_->waitIdle();   // klatki w locie mogą czytać stary obraz
    halfSkyExtent_ = half;
    halfSkyImage_ = VulkanImage::create2D(renderer_->context(), half.width, half.height, 1, VK_FORMAT_R16G16B16A16_SFLOAT,
                                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    halfSkyImage_.setName("niebo (połowa rozdzielczości)");
    halfSkyView_ = halfSkyImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
}

// Szum chmur z CPU do dwóch małych tekstur (hostImageCopy - bez bufora pośredniego). Shader czyta je z tablicy bindless.
void SkydomeRenderer::createCloudNoise(VkDevice device) {
    const auto upload = [&](const char* name, uint32_t size, VkFormat format, const void* pixels, VkImageView& view) {
        VulkanImage image = VulkanImage::create2D(renderer_->context(), size, size, 1, format,
                                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_HOST_TRANSFER_BIT);
        vk::hostTransitionToCopyLayout(device, image.handle());
        vk::hostCopyToImage(device, image.handle(), pixels, size, size);
        view = image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        image.setName(name);
        return image;
    };
    cloudLatticeImage_ = upload("szum chmur: siatka", kCloudLatticeSize, VK_FORMAT_R8_UNORM, buildCloudLattice().data(), cloudLatticeView_);
    cloudCellsImage_ = upload("szum chmur: komórki", kCloudCellSize, VK_FORMAT_R16_SFLOAT, buildCloudCells().data(), cloudCellsView_);
    // Wymaga go deskryptor (obraz + sampler); shader czyta tablicę bindless wspólnym globalSampler (powtarzanie) - do niego
    // dopasowane są tablice szumu.
    cloudNoiseSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(device, VK_FILTER_LINEAR));
}

// Tablica nieba: mały obraz RGBA16F (kolor nieba po ekspozycji) i potok compute mainSkyLut z tymi samymi push
// constants co niebo. Obraz trafia do tablicy bindless (bindFeatureImage w preRender), shader nieba czyta go po indeksie.
void SkydomeRenderer::createSkyLut(VkDevice device) {
    useSkyLut_ = env::flag("ENGINE_SKY_LUT").value_or(useSkyLut_);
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

// Przesuwa chmury o drogę przebytą od poprzedniej klatki. Suma, a nie prędkość x czas gry: po zmianie prędkości w trakcie
// gry iloczyn przeskoczyłby razem z całym niebem.
void SkydomeRenderer::advanceClouds() {
    cloudDrift_ += (cloudClock() - lastCloudClock_) * config_.cloudSpeed0;
    lastCloudClock_ = cloudClock();
}

// Przed przebiegami klatki: słońce i wysokość kamery tej klatki, potem compute liczy tablicę nieba (256 x 128 tekseli
// po 24 kroki rozpraszania - ułamek pracy w porównaniu z liczeniem każdego piksela nieba na ekranie).
void SkydomeRenderer::preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!enabled_ || !ready_) return;
    updateSun();
    advanceClouds();
    cameraHeight_ = std::max(0.0f, view.cameraPosition.y) * atmosphere_.metersPerUnit;
    cloudLatticeIndex_ = renderer_->bindFeatureImage("cloud_lattice", frameIndex, cloudLatticeView_, cloudNoiseSampler_.handle(),
                                                     vk::hostCopyLayout());
    cloudCellsIndex_ = renderer_->bindFeatureImage("cloud_cells", frameIndex, cloudCellsView_, cloudNoiseSampler_.handle(),
                                                   vk::hostCopyLayout());
    // Niebo przez mały obraz (beforeLighting; gwiazdy i tarcza słońca osobno, ostre) - tu, bo set bindless tej klatki GPU już nie używa.
    halfSkyActive_ = halfPipeline_ != VK_NULL_HANDLE && vk::coarseShadingWanted() && !renderer_->isWireframeEnabled();
    if (halfSkyActive_) {
        gbufferDepthIndex_ = renderer_->bindGBufferDepth(frameIndex);
        halfSkyActive_ = gbufferDepthIndex_ != Renderer::kNoGBufferDepth;
    }
    if (halfSkyActive_) {
        ensureHalfSkyImage();
        halfSkyIndex_ = renderer_->bindFeatureImage("skydome_half", frameIndex, halfSkyView_, cloudNoiseSampler_.handle(),
                                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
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
    const VkWriteDescriptorSet write = vk::imageWrite(0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &storageInfo);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skyLutLayout_, 1, 1, &write);

    const SkydomePushConstants push =
        makePushConstants(view.cameraPosition, cloudClock(), config_, -1, 0);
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

// Krok 1 nieba w połowie rozdzielczości: cały mały obraz, shader sam pomija miejsca zasłonięte przez geometrię.
void SkydomeRenderer::beforeLighting(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!halfSkyActive_ || !ready_) return;
    vk::imageBarrier(cmd, {.image = halfSkyImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           // poprzednia klatka czytała obraz w kroku 2
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = halfSkyView_;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // trójkąt nadpisuje całość
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    const VkRect2D area{{0, 0}, halfSkyExtent_};
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = area;
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{0.0f, 0.0f, float(halfSkyExtent_.width), float(halfSkyExtent_.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &area);
    recordDrawCommands(cmd, view.cameraPosition, cloudClock(), renderer_->getTextureDescriptorSet(descName_, frameIndex), config_,
                       fullDay() ? halfPipeline_ : halfTwilightPipeline_, static_cast<int>(gbufferDepthIndex_));
    vkCmdEndRendering(cmd);
    vk::imageBarrier(cmd, {.image = halfSkyImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
}

// Warstwa chmur to powłoka kuli o środku pod kamerą (cloudLayerHit w skydome.slang, krzywizna 60 x wysokość chmur). Kula jest
// wypukła: gdy leży w niej i kamera, i obiekt, odcinek między nimi nie przecina powłoki - chmury są w całości dalej niż obiekt,
// a wtedy cały przebieg nic nie rysuje i szkoda pytać o to każdy piksel (typowy widok z ziemi).
bool SkydomeRenderer::sceneBelowClouds(const Vec3& cameraPosition) const {
    Vec3 lo, hi;
    if (!renderer_->visibleSceneBounds(lo, hi)) return false;
    // Zapas 5% wysokości: przemieszczenie w shaderze (relief, kołysanie roślin) może wyjść odrobinę poza granice obiektu.
    const double ceiling = config_.cloudHeight * 0.95;
    const double curve = config_.cloudHeight * 60.0;
    const double dx = std::max(std::abs(lo.x - cameraPosition.x), std::abs(hi.x - cameraPosition.x));
    const double dz = std::max(std::abs(lo.z - cameraPosition.z), std::abs(hi.z - cameraPosition.z));
    const double top = hi.y + curve;
    return cameraPosition.y < ceiling && dx * dx + dz * dz + top * top < (curve + ceiling) * (curve + ceiling);
}

// Chmury przed terenem: ten sam shader nieba w trybie chmur, z głębokością sceny (chmura zakrywa tylko to, co dalej niż ona).
void SkydomeRenderer::renderClouds(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!enabled_ || !ready_ || cloudsPipeline_ == VK_NULL_HANDLE) return;
    if (renderer_->isCameraUnderwater()) return;   // spod wody chmur przed terenem nie widać (zakrywa je tafla)
    if (sceneBelowClouds(view.cameraPosition)) return;
    const int depthIndex = static_cast<int>(renderer_->getTextureIndex("ocean_scene_depth"));
    VkDescriptorSet set = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    recordDrawCommands(cmd, view.cameraPosition, cloudClock(), set, config_, cloudsPipeline_, depthIndex);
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
        halfSkyActive_ = false;   // potoki zniszczone - ta klatka jeszcze zwykłym niebem
        init(renderer_);
    }

    if (!ready_) return;

    // Upływ pory dnia i wysokość słońca (cykl dnia i nocy) - to samo co w preRender, wynik zależy tylko od czasu.
    updateSun();
    cameraHeight_ = std::max(0.0f, view.cameraPosition.y) * atmosphere_.metersPerUnit;
    VkDescriptorSet cloudDescSet = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    if (halfSkyActive_) {
        recordDrawCommands(cmd, view.cameraPosition, cloudClock(), cloudDescSet, config_,
                           fullDay() ? upscalePipeline_ : upscaleNightPipeline_, static_cast<int>(halfSkyIndex_));
        return;
    }
    recordDrawCommands(cmd, view.cameraPosition, cloudClock(), cloudDescSet, config_, skyPipeline(), -1);
}

// Od jakiej wysokości słońca [stopnie] niebo jest wszędzie zbyt jasne na gwiazdy.
constexpr float kFullDayElevation = 12.0f;

// Czy na niebie widać gwiazdy - wtedy liczy się je piksel po pikselu.
bool SkydomeRenderer::starsVisible() const { return sunElevationDegrees() < 2.0f && starBrightness_ > 0.0f; }

// Czy niebo jest wszędzie za jasne na gwiazdy (potok bez ich kodu).
bool SkydomeRenderer::fullDay() const { return sunElevationDegrees() > kFullDayElevation || starBrightness_ <= 0.0f; }

// Potok nieba rysowanego wprost na scenę: w pełni dnia zgrubny bez gwiazd, przy niskim słońcu zgrubny z gwiazdami, a nocą
// i o zmierzchu dokładny. Wyłącznik w panelu F6 - zawsze dokładny (bez VRS w karcie zgrubny liczy tak samo).
VkPipeline SkydomeRenderer::skyPipeline() const {
    const bool coarseOff = vk::fragmentShadingRateEnabled() && !vk::coarseShadingActive();
    return starsVisible() || coarseOff ? pipelineFine_ : coarsePipeline();
}

// Potok zgrubny: bez kodu gwiazd w pełni dnia, z nimi przy niższym słońcu.
VkPipeline SkydomeRenderer::coarsePipeline() const { return fullDay() ? pipeline_ : pipelineTwilight_; }

// Jedna ściana mapy otoczenia: to samo niebo (bez przebiegu chmur przed terenem), kierunki pikseli z numeru ściany.
// Stan pory dnia i wysokość kamery są z ostatniego render() - mapa odświeża się co kilka klatek, więc to wystarcza.
void SkydomeRenderer::renderEnvironmentFace(VkCommandBuffer cmd, uint32_t frameIndex, const EnvironmentFace& face) {
    if (!enabled_ || !ready_ || !renderer_) return;
    VkDescriptorSet set = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    recordDrawCommands(cmd, face.cameraPosition, cloudClock(), set, config_, coarsePipeline(), -1,
                       face.face + 1);
}

// Niszczy potoki rysowania nieba i chmur (przebudowa po przełączeniu trybu siatki); tablica nieba zostaje.
void SkydomeRenderer::destroyDrawPipelines(VkDevice device) {
    vk::destroyPipeline(device, pipeline_, pipelineTwilight_, pipelineFine_, cloudsPipeline_, halfPipeline_,
                        halfTwilightPipeline_, upscalePipeline_, upscaleNightPipeline_);
    vk::destroyPipelineLayout(device, pipelineLayout_);
    ready_ = false;
}

// Niszczy wszystko: potoki rysowania, potok i obraz tablicy nieba (zamykanie - GPU już skończyło pracę).
void SkydomeRenderer::cleanup(VkDevice device) {
    destroyDrawPipelines(device);
    vk::destroyPipeline(device, skyLutPipeline_);
    vk::destroyPipelineLayout(device, skyLutLayout_);
    vk::destroyDescriptorSetLayout(device, skyLutSetLayout_);
    // Obraz zostaje wpisany w sety bindless, ale nic go już nie odczyta (zamykanie albo dodatek wyłączony).
    skyLutView_ = VK_NULL_HANDLE;
    skyLutImage_.reset();
    skyLutSampler_.reset();
    skyLutIndex_ = kSkyLutMissing;
    cloudLatticeView_ = cloudCellsView_ = VK_NULL_HANDLE;
    cloudLatticeImage_.reset();
    cloudCellsImage_.reset();
    cloudNoiseSampler_.reset();
    halfSkyView_ = VK_NULL_HANDLE;
    halfSkyImage_.reset();
    ready_ = false;
}

void SkydomeRenderer::recordDrawCommands(VkCommandBuffer commandBuffer, const Vec3& cameraPosition, float time,
                                         VkDescriptorSet cloudDescriptorSet, const SkydomeConfig& config, VkPipeline pipeline,
                                         int textureIndex, uint32_t captureFace) const {
    if (!ready_ || !enabled_) return;

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipelineLayout_, 0, 1, &cloudDescriptorSet, 0, nullptr);

    const SkydomePushConstants push = makePushConstants(cameraPosition, time, config, textureIndex, captureFace);

    vkCmdPushConstants(commandBuffer, pipelineLayout_,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(SkydomePushConstants), &push);

    vkCmdDraw(commandBuffer, 3, 1, 0, 0);   // jeden trójkąt na cały ekran (wierzchołki z SV_VertexID)
}

// Push constants nieba: kamera (z ekspozycją), czas chmur, słońce, parametry powietrza, chmury, ściana mapy otoczenia
// i indeks tablicy nieba. textureIndex - tekstura danego przebiegu (chmury: głębokość sceny, krok 1 i 2 małego nieba).
SkydomePushConstants SkydomeRenderer::makePushConstants(const Vec3& cameraPosition, float time, const SkydomeConfig& config,
                                                        int textureIndex, uint32_t captureFace) const {
    const Vec3 sunDir = getSunDirection();
    const SkyAtmosphere& air = atmosphere_;

    SkydomePushConstants push{};
    push.cameraPosition[0] = cameraPosition.x;
    push.cameraPosition[1] = cameraPosition.y;
    push.cameraPosition[2] = cameraPosition.z;
    push.cameraPosition[3] = air.exposure;
    push.time = time;
    push.cloudDetail = renderer_->qualityPreset().cloudDetail;
    push.cloudCoverage = config.cloudCoverage;
    push.cloudCoverage = cloudCoverage();
    push.cloudDrift = cloudDrift_;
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
    push.cloudParams[3] = static_cast<float>(std::max(textureIndex, 0));   // głębokość sceny albo małe niebo
    push.captureFace = captureFace;
    push.skyLutIndex = skyLutIndex_;
    push.cloudLatticeIndex = cloudLatticeIndex_;
    push.cloudCellsIndex = cloudCellsIndex_;
    return push;
}

// Pora dnia; ENGINE_SKY_HOUR=<godzina> ustawia ją na stałe w każdej grze (porównania zrzutów nieba).
float SkydomeRenderer::hour() const {
    static const std::optional<float> fixedHour = env::number("ENGINE_SKY_HOUR");
    return fixedHour.value_or(config_.timeOfDay);
}

// Zachmurzenie; ENGINE_SKY_CLOUDS=<0..1> ustawia je na stałe (porównania zrzutów nieba, razem z ENGINE_SKY_HOUR).
float SkydomeRenderer::cloudCoverage() const {
    static const std::optional<float> fixedClouds = env::number("ENGINE_SKY_CLOUDS");
    return fixedClouds.value_or(config_.cloudCoverage);
}

// Burza: z konfiguracji albo (storminess < 0) sama narasta przy dużym zachmurzeniu. ENGINE_SKY_STORM=<0..1> - na stałe.
float SkydomeRenderer::getStorminess() const {
    static const std::optional<float> fixedStorm = env::number("ENGINE_SKY_STORM");
    if (fixedStorm) return std::clamp(*fixedStorm, 0.0f, 1.0f);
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
