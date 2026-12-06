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

// Katalog shaderów; mgła zaczyna wyłączona - włącza ją mapa (Engine::setVolumetricFogEnabled).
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
    if (const char* v = std::getenv("ENGINE_FOG_SHADOWS")) sunShadows_ = v[0] != '0';
    if (!enabled_) { ready_ = false; return; }

    VkDevice device = renderer_->device();

    createVolumeTexture(device);
    createLocalVolumeBuffers();
    createComputePipeline(device);
    createCompositePipeline(device);
    writeDescriptorSets(device);

    ready_ = true;
    LOG_INFO("Mgła wolumetryczna gotowa (siatka {}x{}x{})", kFroxelX, kFroxelY, kFroxelZ);
}

// Niszczy potoki, układy deskryptorów, obraz froxeli i bufory.
void VolumetricFogRenderer::cleanup(VkDevice device) {
    if (computePipeline_) { vkDestroyPipeline(device, computePipeline_, nullptr); computePipeline_ = VK_NULL_HANDLE; }
    if (computePipelineLayout_) { vkDestroyPipelineLayout(device, computePipelineLayout_, nullptr); computePipelineLayout_ = VK_NULL_HANDLE; }
    if (computeDescriptorSetLayout_) { vkDestroyDescriptorSetLayout(device, computeDescriptorSetLayout_, nullptr); computeDescriptorSetLayout_ = VK_NULL_HANDLE; }

    if (compositePipeline_) { vkDestroyPipeline(device, compositePipeline_, nullptr); compositePipeline_ = VK_NULL_HANDLE; }
    if (compositePipelineLayout_) { vkDestroyPipelineLayout(device, compositePipelineLayout_, nullptr); compositePipelineLayout_ = VK_NULL_HANDLE; }
    if (compositeDescriptorSetLayout_) { vkDestroyDescriptorSetLayout(device, compositeDescriptorSetLayout_, nullptr); compositeDescriptorSetLayout_ = VK_NULL_HANDLE; }

    if (descriptorPool_) { vkDestroyDescriptorPool(device, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }

    volumeSampler_.reset();
    volumeImage_.reset();
    volumeImageView_ = VK_NULL_HANDLE;
    for (auto& buffer : localVolumeBuffers_) buffer.reset();

    ready_ = false;
}


// Obraz 3D froxeli: w każdej komórce rozproszone światło (RGB) i przepuszczalność (A) zsumowane od kamery do niej.
void VolumetricFogRenderer::createVolumeTexture(VkDevice device) {
    // Musi odpowiadać formatowi storage image w fog_volume.hlsl (RWTexture3D<float4> -> Rgba32f).
    const VkFormat format = VK_FORMAT_R32G32B32A32_SFLOAT;
    volumeImage_ = VulkanImage::create3D(renderer_->context(), kFroxelX, kFroxelY, kFroxelZ, 1, format,
        VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);

    volumeImageView_ = volumeImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_VIEW_TYPE_3D);

    volumeSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(device));

    // Obraz od razu w układzie do odczytu w shaderze.
    vk::transitionImageLayout(device, renderer_->commandPool(), renderer_->graphicsQueue(), volumeImage_.handle(),
                              VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);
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

// Potok compute wypełniający froxele: dla każdej kolumny ekranu idzie plastrami od kamery w głąb, sumuje gęstość
// (pas przy ziemi + obłoki), światło słońca z mapy cieni (promienie) i przepuszczalność exp(-gęstość * droga).
void VolumetricFogRenderer::createComputePipeline(VkDevice device) {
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

    const std::array bindings = {storageBinding, volumeBufferBinding};
    VkDescriptorSetLayoutCreateInfo storageLayoutInfo{};
    storageLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    storageLayoutInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;
    storageLayoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    storageLayoutInfo.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(device, &storageLayoutInfo, nullptr, &computeDescriptorSetLayout_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć układu deskryptorów obliczeń mgły");
    }

    const vk::ShaderModule comp(device, shaderDir_ + "/fog_volume.comp.spv");
    // Set 0 = dane klatki (UBO ze światłami i kaskadami, mapa cieni), set 1 = wolumen i lokalne wolumeny mgły.
    computePipelineLayout_ = vk::createPipelineLayout(device, {renderer_->descriptorSetLayout(), computeDescriptorSetLayout_}, 128,
                                                      VK_SHADER_STAGE_COMPUTE_BIT, "fog_volume");

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = comp;
    pipelineInfo.stage.pName = "main";
    pipelineInfo.layout = computePipelineLayout_;
    if (vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &computePipeline_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć potoku obliczeń mgły");
    }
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

// Set z obrazem froxeli do próbkowania w potoku nakładania (z interpolacją między komórkami).
void VolumetricFogRenderer::writeDescriptorSets(VkDevice device) {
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

    VkDescriptorImageInfo sampledInfo{};
    sampledInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    sampledInfo.imageView = volumeImageView_;
    sampledInfo.sampler = volumeSampler_.handle();

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = compositeDescriptorSet_;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &sampledInfo;
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

// Przed rysowaniem: wysłanie obłoków do bufora tej klatki, jeśli się zmieniły. Same froxele liczy afterShadows
// (po mapach cieni tej klatki).
void VolumetricFogRenderer::preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!ready_ || !enabled_) return;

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

void VolumetricFogRenderer::afterShadows(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!ready_ || !enabled_) return;

    // Wolumen mgły: z odczytu w shaderze (poprzednia klatka) na zapis w compute shaderze.
    vk::imageBarrier(cmd, {.image = volumeImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                           .mipCount = 1, .layerCount = 1});

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
    VkDescriptorSet frameSet = renderer_->getTextureDescriptorSet("", frameIndex);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &frameSet, 0, nullptr);

    VkDescriptorImageInfo storageInfo{};
    storageInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    storageInfo.imageView = volumeImageView_;
    VkDescriptorBufferInfo localVolumeInfo{};
    localVolumeInfo.buffer = localVolumeBuffers_[frameIndex]->handle();
    localVolumeInfo.range = sizeof(GpuLocalFogVolume) * kMaxLocalVolumes;
    VkWriteDescriptorSet computeWrites[2] = {};
    computeWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    computeWrites[0].dstBinding = 0;
    computeWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    computeWrites[0].descriptorCount = 1;
    computeWrites[0].pImageInfo = &storageInfo;
    computeWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    computeWrites[1].dstBinding = 1;
    computeWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    computeWrites[1].descriptorCount = 1;
    computeWrites[1].pBufferInfo = &localVolumeInfo;
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 1, 2, computeWrites);

    struct FogPush {
        Matrix4 invViewProj;
        float cameraPos[4];
        float fogColor[4];
        float lightDir[4];
        float fogDensity;
        float fogHeightFalloff;
        float seaLevel;
        float fogRadius;
    } push{};

    push.invViewProj = inverse(multiply(view.projection, view.view));
    std::memcpy(push.cameraPos, &view.cameraPosition, sizeof(Vec3));
    push.cameraPos[3] = sunShadows_ ? 1.0f : 0.0f;   // w shaderze fogCameraPos.w - promienie słońca
    push.fogColor[0] = fogColor_.x; push.fogColor[1] = fogColor_.y; push.fogColor[2] = fogColor_.z; push.fogColor[3] = 1.0f;
    push.lightDir[0] = sunDirection_.x;
    push.lightDir[1] = sunDirection_.y;
    push.lightDir[2] = sunDirection_.z;
    // w = liczba lokalnych wolumenów (push constants mają już maksymalne 128 B, brak miejsca na osobne pole).
    push.lightDir[3] = static_cast<float>(localVolumes_.size());
    push.fogDensity = fogDensity_;
    push.fogHeightFalloff = fogHeightFalloff_;
    push.seaLevel = seaLevel_;
    push.fogRadius = fogRadius_;

    vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT,
                       0, sizeof(push), &push);

    vkCmdDispatch(cmd, kFroxelX, kFroxelY, 1);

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
