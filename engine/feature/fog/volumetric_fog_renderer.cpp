#include <array>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/renderer.h"
#include "render/backend/vulkan_context.h"
#include "feature/fog/volumetric_fog_renderer.h"
#include "core/logger.h"

namespace engine3d {

namespace {

struct GpuLocalFogVolume {
    float centerDensity[4];
    float halfExtentsEdgeFade[4];
};

} // namespace

VolumetricFogRenderer::VolumetricFogRenderer() : name_("VolumetricFogRenderer") {}

// Zwalnia potoki i obrazy mgły (jeśli dodatek został zainicjalizowany).
VolumetricFogRenderer::~VolumetricFogRenderer() {
    if (renderer_) {
        cleanup(renderer_->device());
    }
}

// Katalog shaderów; mgła zaczyna wyłączona - włącza ją mapa (JsonMap::setVolumetricFogEnabled).
void VolumetricFogRenderer::configure(const std::string& shaderDir) {
    shaderDir_ = shaderDir;
    enabled_ = false;
}

// Lokalne obłoki mgły (pudła z gęstością, np. opar nad bagnem) - najwyżej kMaxLocalVolumes, wartości poprawiane do
// sensownych (gęstość >= 0, wymiary > 0). Wersja +1 - bufory klatek dostaną nowe dane.
void VolumetricFogRenderer::setLocalVolumes(std::vector<LocalFogVolume> volumes) {
    if (volumes.size() > kMaxLocalVolumes) {
        volumes.resize(kMaxLocalVolumes);
    }
    for (auto& volume : volumes) {
        volume.density = std::max(0.0f, volume.density);
        volume.halfExtents.x = std::max(0.01f, volume.halfExtents.x);
        volume.halfExtents.y = std::max(0.01f, volume.halfExtents.y);
        volume.halfExtents.z = std::max(0.01f, volume.halfExtents.z);
        volume.edgeFade = std::clamp(volume.edgeFade, 0.01f, 1.0f);
    }
    localVolumes_ = std::move(volumes);
    ++localVolumesVersion_;
}

// Tworzy zasoby mgły: obraz 3D froxeli (komórki bryły widzenia: kolumny x wiersze ekranu x plastry głębokości),
// bufory obłoków, potok compute liczący mgłę i potok nakładający ją na obraz.
void VolumetricFogRenderer::init(Renderer* renderer) {
    renderer_ = renderer;
    sunShadows_ = env::flag("ENGINE_FOG_SHADOWS").value_or(sunShadows_);
    localLightGlow_ = std::max(env::number("ENGINE_FOG_LIGHTS").value_or(localLightGlow_), 0.0f);
    if (!enabled_) { ready_ = false; return; }

    VkDevice device = renderer_->device();

    createVolumeTexture(device);
    createLocalVolumeBuffers();
    createComputePipelines(device);
    createCompositePipeline(device);
    createDescriptorSet(device);
    writeVolumeDescriptor(device);

    ready_ = true;
    LOG_INFO("Mgła wolumetryczna gotowa (siatka {}x{}x{})", froxelX_, froxelY_, kFroxelZ);
}

// Niszczy potoki, układy deskryptorów, obraz froxeli i bufory.
void VolumetricFogRenderer::cleanup(VkDevice device) {
    vk::destroyPipeline(device, computePipeline_, columnDepthPipeline_, columnSpreadPipeline_);
    vk::destroyPipelineLayout(device, computePipelineLayout_);
    vk::destroyDescriptorSetLayout(device, computeDescriptorSetLayout_);

    vk::destroyPipeline(device, compositePipeline_);
    vk::destroyPipelineLayout(device, compositePipelineLayout_);
    vk::destroyDescriptorSetLayout(device, compositeDescriptorSetLayout_);

    if (descriptorPool_) { vkDestroyDescriptorPool(device, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }

    volumeSampler_.reset();
    volumeImage_.reset();
    volumeImageView_ = VK_NULL_HANDLE;
    columnDepthImage_.reset();
    columnDepthView_ = VK_NULL_HANDLE;
    for (auto& buffer : localVolumeBuffers_) buffer.reset();

    ready_ = false;
}


// Obraz 3D froxeli: w każdej komórce rozproszone światło (RGB) i przepuszczalność (A) zsumowane od kamery do niej.
void VolumetricFogRenderer::createVolumeTexture(VkDevice device) {
    // Musi odpowiadać formatowi storage image w fog_volume.slang (image_format rgba16f).
    const VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    const VkExtent2D grid = wantedGrid();
    froxelX_ = grid.width;
    froxelY_ = grid.height;
    volumeImage_ = VulkanImage::create3D(renderer_->context(), froxelX_, froxelY_, kFroxelZ, 1, format,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);

    volumeImageView_ = volumeImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_3D);

    volumeSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(device));

    // Obraz od razu w układzie do odczytu w shaderze.
    vk::transitionImageLayout(device, renderer_->commandPool(), renderer_->graphicsQueue(), volumeImage_.handle(),
                              format, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);

    columnDepthImage_ = VulkanImage::create2D(renderer_->context(), froxelX_ * 2, froxelY_, 1, VK_FORMAT_R32_SFLOAT,
                                              VK_IMAGE_USAGE_STORAGE_BIT);
    columnDepthImage_.setName("mgła: zasięg sceny w kolumnach");
    columnDepthView_ = columnDepthImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
}

// Bufor obłoków na każdą klatkę w locie (zapis z CPU bez czekania na GPU).
void VolumetricFogRenderer::createLocalVolumeBuffers() {
    const VkDeviceSize size = sizeof(GpuLocalFogVolume) * kMaxLocalVolumes;
    for (auto& buffer : localVolumeBuffers_) {
        buffer = std::make_unique<VulkanBuffer>(
            renderer_->context(), size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
}

// Potoki compute: zasięg sceny w kolumnach (dwa małe kroki) i ten wypełniający froxele, który dla każdej kolumny ekranu idzie plastrami od kamery w głąb, sumuje gęstość
// (pas przy ziemi + obłoki), światło słońca z mapy cieni (promienie) i przepuszczalność exp(-gęstość * droga).
void VolumetricFogRenderer::createComputePipelines(VkDevice device) {
    VkDescriptorSetLayoutBinding storageBinding{};
    storageBinding.binding = 0;
    storageBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    storageBinding.descriptorCount = 1;
    storageBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding volumeBufferBinding{};
    volumeBufferBinding.binding = 1;
    volumeBufferBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    volumeBufferBinding.descriptorCount = 1;
    volumeBufferBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding columnDepthBinding = storageBinding;
    columnDepthBinding.binding = 2;

    const std::array bindings = {storageBinding, volumeBufferBinding, columnDepthBinding};
    VkDescriptorSetLayoutCreateInfo storageLayoutInfo{};
    storageLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    storageLayoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;
    storageLayoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    storageLayoutInfo.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(device, &storageLayoutInfo, nullptr, &computeDescriptorSetLayout_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć układu deskryptorów obliczeń mgły");
    }

    // Set 0 = dane klatki (UBO ze światłami i kaskadami, mapa cieni), set 1 = wolumen i lokalne wolumeny mgły.
    computePipelineLayout_ = vk::createPipelineLayout(device, {renderer_->descriptorSetLayout(), computeDescriptorSetLayout_}, 144,
                                                      VK_SHADER_STAGE_COMPUTE_BIT, "fog_volume");

    computePipeline_ = vk::createComputePipeline(device, computePipelineLayout_, shaderDir_ + "/fog_volume.comp.spv");
    columnDepthPipeline_ = vk::createComputePipeline(device, computePipelineLayout_, shaderDir_ + "/fog_column_depth.comp.spv", "mainColumnDepth");
    columnSpreadPipeline_ = vk::createComputePipeline(device, computePipelineLayout_, shaderDir_ + "/fog_column_spread.comp.spv", "mainColumnSpread");
}

// Potok nakładający mgłę: trójkąt na cały ekran, dla piksela czyta froxel na głębokości sceny i miesza
// kolor = scena * przepuszczalność + rozproszone światło.
void VolumetricFogRenderer::createCompositePipeline(VkDevice device) {
    VkDescriptorSetLayoutBinding volumeBinding{};
    volumeBinding.binding = 0;
    volumeBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    volumeBinding.descriptorCount = 1;
    volumeBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo volumeLayoutInfo{};
    volumeLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    volumeLayoutInfo.bindingCount = 1;
    volumeLayoutInfo.pBindings = &volumeBinding;
    if (vkCreateDescriptorSetLayout(device, &volumeLayoutInfo, nullptr, &compositeDescriptorSetLayout_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć układu deskryptorów nakładania mgły");
    }

    // Pełnoekranowy trójkąt bez buforów wierzchołków; mgła jest już przemnożona przez alfę
    // (kolor + tło * (1 - a)), głębokości nie testujemy - shader sam czyta głębię sceny.
    const vk::ShaderModule vert(device, shaderDir_ + "/fog_composite.vert.spv");
    const vk::ShaderModule frag(device, shaderDir_ + "/fog_composite.frag.spv");

    compositePipelineLayout_ = vk::createPipelineLayout(
        device, {renderer_->descriptorSetLayout(), compositeDescriptorSetLayout_}, 16,
        VK_SHADER_STAGE_FRAGMENT_BIT, "fog_composite");
    compositePipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(renderer_->colorFormat(), vk::BlendMode::Premultiplied)
        .depthFormat(renderer_->depthFormat())
        .build(device, compositePipelineLayout_, "fog_composite");
}

// Set potoku nakładania mgły (jeden obraz do próbkowania).
void VolumetricFogRenderer::createDescriptorSet(VkDevice device) {
    VkDescriptorPoolSize poolSizes[1] = {};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[0].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 1;

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć puli deskryptorów mgły");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &compositeDescriptorSetLayout_;
    if (vkAllocateDescriptorSets(device, &allocInfo, &compositeDescriptorSet_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się przydzielić deskryptorów nakładania mgły");
    }
}

// Wpisuje do setu nakładania obraz froxeli (próbkowany z interpolacją między komórkami).
void VolumetricFogRenderer::writeVolumeDescriptor(VkDevice device) {
    VkDescriptorImageInfo sampledInfo{};
    sampledInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    sampledInfo.imageView = volumeImageView_;
    sampledInfo.sampler = volumeSampler_.handle();

    const VkWriteDescriptorSet write =
        vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &sampledInfo, compositeDescriptorSet_);
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

// Rozmiar siatki dla poziomu jakości: najmniej jedna kolumna i jeden wiersz, choćby gra podała ogromny dzielnik.
VkExtent2D VolumetricFogRenderer::wantedGrid() const {
    const uint32_t divisor = std::max(renderer_->qualityPreset().fogGridDivisor, 1u);
    return {std::max(kFroxelBaseX / divisor, 1u), std::max(kFroxelBaseY / divisor, 1u)};
}

// Po zmianie poziomu jakości siatka mgły ma inny rozmiar - nowy obraz, gdy klatki w locie skończą czytać stary. Czekanie
// zdarza się tylko przy samej zmianie poziomu, tak jak przy zmianie rozdzielczości sceny.
void VolumetricFogRenderer::ensureVolumeSize() {
    const VkExtent2D grid = wantedGrid();
    if (froxelX_ == grid.width && froxelY_ == grid.height) return;
    renderer_->waitIdle();
    createVolumeTexture(renderer_->device());
    writeVolumeDescriptor(renderer_->device());
}

// Przed rysowaniem: wysłanie obłoków do bufora tej klatki, jeśli się zmieniły. Same froxele liczy beforeLighting
// (po mapach cieni i G-Bufferze tej klatki).
void VolumetricFogRenderer::preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!ready_ || !enabled_) return;
    ensureVolumeSize();
    gbufferDepthIndex_ = renderer_->bindGBufferDepth(frameIndex);

    // Każda klatka ma własny bufor wolumenów - zapis nie wymaga czekania na GPU.
    if (localVolumesUploaded_[frameIndex] != localVolumesVersion_) {
        std::array<GpuLocalFogVolume, kMaxLocalVolumes> gpuVolumes{};
        for (size_t i = 0; i < localVolumes_.size(); ++i) {
            const auto& source = localVolumes_[i];
            auto& destination = gpuVolumes[i];
            destination.centerDensity[0] = source.center.x;
            destination.centerDensity[1] = source.center.y;
            destination.centerDensity[2] = source.center.z;
            destination.centerDensity[3] = source.density;
            destination.halfExtentsEdgeFade[0] = source.halfExtents.x;
            destination.halfExtentsEdgeFade[1] = source.halfExtents.y;
            destination.halfExtentsEdgeFade[2] = source.halfExtents.z;
            destination.halfExtentsEdgeFade[3] = source.edgeFade;
        }
        localVolumeBuffers_[frameIndex]->upload(gpuVolumes.data(), sizeof(gpuVolumes));
        localVolumesUploaded_[frameIndex] = localVolumesVersion_;
    }
}

// Wolumen mgły tej klatki: najpierw zasięg sceny w kolumnach, potem froxele - tylko do tego zasięgu.
void VolumetricFogRenderer::beforeLighting(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!ready_ || !enabled_) return;

    // Wolumen mgły: z odczytu w shaderze (poprzednia klatka) na zapis w compute shaderze.
    vk::imageBarrier(cmd, {.image = volumeImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .mipCount = 1, .layerCount = 1});

    // Zasięg kolumn liczymy od nowa - stara zawartość niepotrzebna.
    vk::imageBarrier(cmd, {.image = columnDepthImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT});

    VkDescriptorSet frameSet = renderer_->getTextureDescriptorSet("", frameIndex);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &frameSet, 0, nullptr);

    VkDescriptorImageInfo storageInfo{};
    storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    storageInfo.imageView = volumeImageView_;
    VkDescriptorBufferInfo localVolumeInfo{};
    localVolumeInfo.buffer = localVolumeBuffers_[frameIndex]->handle();
    localVolumeInfo.range = sizeof(GpuLocalFogVolume) * kMaxLocalVolumes;
    VkDescriptorImageInfo columnInfo{VK_NULL_HANDLE, columnDepthView_, VK_IMAGE_LAYOUT_GENERAL};
    const VkWriteDescriptorSet computeWrites[3] = {
        vk::imageWrite(0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &storageInfo),
        vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &localVolumeInfo),
        vk::imageWrite(2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &columnInfo)};
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 1, 3, computeWrites);

    struct FogPush {
        Matrix4 invViewProj;
        float cameraPos[4];
        float fogColor[4];
        float lightDir[4];
        float fogDensity;
        float fogHeightFalloff;
        float seaLevel;
        float fogRadius;
        float localLights[4];   // x - siła poświaty świateł lokalnych (fogLocalLights w shaderze), y - głębokość G-Buffera
    } push{};
    static_assert(sizeof(FogPush) == 144, "układ = FogPushConstants w fog_volume.slang");

    push.invViewProj = inverse(multiply(view.projection, view.view));
    std::memcpy(push.cameraPos, &view.cameraPosition, sizeof(Vec3));
    push.cameraPos[3] = sunShadows_ ? 1.0f : 0.0f;   // w shaderze fogCameraPos.w - promienie słońca
    push.fogColor[0] = fogColor_.x; push.fogColor[1] = fogColor_.y; push.fogColor[2] = fogColor_.z; push.fogColor[3] = 1.0f;
    push.lightDir[0] = sunDirection_.x;
    push.lightDir[1] = sunDirection_.y;
    push.lightDir[2] = sunDirection_.z;
    // w = liczba lokalnych wolumenów (zostało tak z czasów limitu 128 B push constants).
    push.lightDir[3] = static_cast<float>(localVolumes_.size());
    push.fogDensity = fogDensity_;
    push.fogHeightFalloff = fogHeightFalloff_;
    push.seaLevel = seaLevel_;
    push.fogRadius = fogRadius_;
    push.localLights[0] = localLightGlow_;
    push.localLights[1] = gbufferDepthIndex_ == Renderer::kNoGBufferDepth ? -1.0f : static_cast<float>(gbufferDepthIndex_);

    vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(push), &push);

    // Kolejny krok czyta wynik poprzedniego. Zapis też: krok 2 pisze do drugiej połowy tego samego obrazu, a walidacja
    // synchronizacji pilnuje całych obrazów.
    const auto columnsReady = [&] {
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                          VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    };
    // Bez głębokości G-Buffera nie ma czego mierzyć - shader froxeli liczy wtedy wszystkie plastry.
    if (gbufferDepthIndex_ != Renderer::kNoGBufferDepth) {
        for (VkPipeline pipeline : {columnDepthPipeline_, columnSpreadPipeline_}) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
            vkCmdDispatch(cmd, (froxelX_ + 7) / 8, (froxelY_ + 7) / 8, 1);
            columnsReady();
        }
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
    vkCmdDispatch(cmd, (froxelX_ + 7) / 8, (froxelY_ + 7) / 8, 1);

    // Zapisy compute widoczne dla odczytu w shaderze pikseli (nałożenie mgły na obraz).
    vk::imageBarrier(cmd, {.image = volumeImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .srcAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                           .mipCount = 1, .layerCount = 1});
}

// Nakłada mgłę na gotowy obraz sceny (etap AfterTransparent - po obiektach przezroczystych, przed nakładkami).
void VolumetricFogRenderer::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!ready_ || !enabled_) return;
    // Pod wodą obraz zamyka mgła wody (ocean); mgła powietrza nałożona na drogę przez wodę dawałaby szare zbocza dna.
    if (renderer_->isCameraUnderwater()) return;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipeline_);

    VkDescriptorSet descSets[2] = {
        renderer_->getTextureDescriptorSet("", frameIndex),
        compositeDescriptorSet_
    };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipelineLayout_,
                            0, 2, descSets, 0, nullptr);

    // Głębia sceny zamiast pozycji z G-buffera — obejmuje też obiekty rysowane forwardem (np. teren).
    struct { uint32_t sceneDepthIdx; float fogRadius; float waterLevel; uint32_t hasWater; } compositePush = {};
    compositePush.sceneDepthIdx = renderer_->getTextureIndex("ocean_scene_depth");
    compositePush.fogRadius = fogRadius_;
    compositePush.waterLevel = waterLevel_;
    compositePush.hasWater = hasWater_ ? 1u : 0u;
    vkCmdPushConstants(cmd, compositePipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(compositePush), &compositePush);

    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace engine3d
