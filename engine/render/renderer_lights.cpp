// renderer_lights.cpp - światła w klastrach (clustered shading).
//
// Wszystkie światła klatki (do kMaxLights) trafiają do bufora sceneLights (binding 6 setu klatki), kierunkowe na
// początku. Na początku nagrywania klatki compute lighting/light_cluster_build.slang dzieli widok na 16 x 9 x 24
// klastrów i dla każdego zapisuje numery świateł lokalnych, których kula zasięgu go dotyka (binding 7). Oświetlenie
// (shadeSurface w surface_lighting.slang) liczy potem w punkcie tylko kierunkowe + listę jego klastra - koszt piksela
// zależy od liczby świateł w pobliżu, nie od liczby wszystkich świateł sceny.
#include "render/renderer_impl.h"
#include "render/descriptor_layouts.h"

#include <cmath>

namespace engine3d {

namespace {
// Logarytmiczne plasterki klastrów obejmują głębokości clusterNear..kClusterSliceFar (dalej - ostatni plasterek,
// sięgający do dalekiej płaszczyzny). Plasterek ma ok. 25% głębokości swojego początku: blisko kamery cienkie, daleko
// grube - tak jak maleją obiekty na ekranie.
constexpr float kClusterSliceNear = 0.5f;
constexpr float kClusterSliceFar = 3000.0f;
constexpr uint32_t kClusterSlices = 24;
} // namespace

// Bufory świateł i klastrów (po jednym na klatkę), układ i potok compute. Bufory muszą istnieć przed zapisem setów
// klatki (createDescriptorResources), potok - po utworzeniu układu setu 0.
void Renderer::RendererImpl::createLightClusterResources() {
    if (const char* v = std::getenv("ENGINE_LIGHT_CLUSTERS")) lightClustersEnabled_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_LIGHT_CLUSTERS_DEBUG")) lightClusterDebug_ = v[0] != '0';
    VkDevice device = vulkanContext_->device();
    clusterSetLayout_ = createStorageBufferSetLayout(device);
    clusterLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_, clusterSetLayout_}, 0, 0, "light_clusters");
    clusterPipeline_ = vk::createComputePipeline(device, clusterLayout_,
                                                 "bin/assets/shaders/lighting/light_cluster_build.comp.spv", "mainClusters");
}

// Zwalnia potok i układy (bufory zwalnia cleanup razem z innymi buforami klatek).
void Renderer::RendererImpl::destroyLightClusterResources() {
    VkDevice device = vulkanContext_->device();
    if (clusterPipeline_) { vkDestroyPipeline(device, clusterPipeline_, nullptr); clusterPipeline_ = VK_NULL_HANDLE; }
    if (clusterLayout_) { vkDestroyPipelineLayout(device, clusterLayout_, nullptr); clusterLayout_ = VK_NULL_HANDLE; }
    if (clusterSetLayout_) { vkDestroyDescriptorSetLayout(device, clusterSetLayout_, nullptr); clusterSetLayout_ = VK_NULL_HANDLE; }
    lightBuffers_.clear();
    clusterBuffers_.clear();
}

// Światła klatki do bufora sceneLights i parametry klastrów do UBO. Wołane z updateUniformBuffer, gdy macierze
// cieni świateł (lightViewProj) są już policzone.
void Renderer::RendererImpl::uploadLights(GlobalUBO& ubo, const RenderView& view) {
    const uint32_t count = std::min(storedLightCount_, static_cast<uint32_t>(kMaxLights));
    if (count > 0) lightBuffers_[currentFrame_]->upload(storedLights_, sizeof(LightData) * count);
    uint32_t directional = 0;
    while (directional < count && static_cast<int>(storedLights_[directional].direction[3]) == 1) ++directional;
    ubo.directionalLightCount = directional;
    ubo.lightClustersEnabled = lightClustersEnabled_ && clusterPipeline_ ? 1u : 0u;
    ubo.lightClusterDebug = lightClusterDebug_ ? 1u : 0u;
    // Bliska i daleka płaszczyzna z macierzy rzutu (perspective w core/math.h): v10 = f/(n-f), v14 = f*n/(n-f).
    const float v10 = view.projection.values[10];
    const float v14 = view.projection.values[14];
    const float cameraFar = std::abs(v10 + 1.0f) > 1e-6f ? v14 / (v10 + 1.0f) : kClusterSliceFar;
    const float sliceFar = std::clamp(cameraFar, kClusterSliceNear * 2.0f, kClusterSliceFar);
    ubo.clusterNear = kClusterSliceNear;
    ubo.clusterLogScale = static_cast<float>(kClusterSlices) / std::log(sliceFar / kClusterSliceNear);
    ubo.clusterFar = std::max(cameraFar, sliceFar);
}

// Compute budujący listy świateł klastrów tej klatki. Bez świateł lokalnych też biegnie (zapisuje zera) - jeden
// dispatch 54 grup po 64 wątki, ok. 0,01 ms.
void Renderer::RendererImpl::recordLightClusters(VkCommandBuffer cmd) {
    if (!clusterPipeline_ || !lightClustersEnabled_) return;
    VulkanBuffer& clusters = *clusterBuffers_[currentFrame_];
    // Ten bufor czytały odczyty sprzed kMaxFrames klatek (timeline je potwierdził) - bariera porządkuje je jawnie.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, clusterPipeline_);
    VkDescriptorSet frameSet = descriptorSets_[currentFrame_];
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, clusterLayout_, 0, 1, &frameSet, 0, nullptr);
    const VkDescriptorBufferInfo out{clusters.handle(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &out;
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, clusterLayout_, 1, 1, &write);
    vkCmdDispatch(cmd, (kLightClusterCount + 63) / 64, 1, 1);
    // Listy gotowe dla oświetlenia (deferred, forward, woda) i compute (mgła).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

// Publiczne API: podgląd klastrów (mapa cieplna liczby świateł) i przełącznik klastrów (porównania).
void Renderer::setLightClusterDebug(bool enabled) { impl_->setLightClusterDebug(enabled); }
bool Renderer::lightClusterDebug() const { return impl_->lightClusterDebug(); }
void Renderer::setLightClustersEnabled(bool enabled) { impl_->setLightClustersEnabled(enabled); }
bool Renderer::lightClustersEnabled() const { return impl_->lightClustersEnabled(); }

} // namespace engine3d
