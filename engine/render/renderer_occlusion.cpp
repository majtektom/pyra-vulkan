// renderer_occlusion.cpp - test zasłonięcia obiektów przed G-Bufferem (opis metody: render/hiz_occlusion.h).
//
// Klatka N po G-Bufferze: compute shader depth_tiles liczy najdalszą/najbliższą głębokość w kaflach 16 x 16 px
// do bufora w pamięci CPU (slot klatki). Klatka N+k (gdy timeline potwierdzi koniec klatki N): sortGBufferDraws
// pomija paczki, których pudełko w całości leży za tą głębokością. Bez czekania na GPU - zawsze bierzemy
// najnowszą UKOŃCZONĄ klatkę (zwykle sprzed 1-3 klatek).
#include "render/renderer_impl.h"

namespace engine3d {

namespace {

// Blok push constants z depth_tiles.hlsl.
struct DepthTilesPush {
    uint32_t screenWidth = 0, screenHeight = 0;
    uint32_t tilesX = 0;
    uint32_t pad = 0;
};
static_assert(sizeof(DepthTilesPush) == 16);

} // namespace

// Test zasłonięcia: potok compute, który z bufora głębokości ukończonej klatki liczy najdalszą głębokość w kaflach
// (mała mapa "co na pewno zasłania"). Bufory wyniku po jednym na klatkę w locie, w pamięci hosta - CPU czyta je
// w następnych klatkach. ENGINE_OCCLUSION=0 wyłącza.
void Renderer::RendererImpl::createOcclusionResources() {
    if (const char* env = std::getenv("ENGINE_OCCLUSION")) occlusionEnabled_ = std::atoi(env) != 0;
    VkDevice device = vulkanContext_->device();
    depthTilesSetLayout_ = createDepthTilesSetLayout(device);
    depthTilesLayout_ = vk::createPipelineLayout(device, {depthTilesSetLayout_}, sizeof(DepthTilesPush),
                                                 VK_SHADER_STAGE_COMPUTE_BIT, "depth_tiles");
    const vk::ShaderModule comp(device, "bin/assets/shaders/occlusion/depth_tiles.comp.spv");
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = comp;
    info.stage.pName = "main";
    info.layout = depthTilesLayout_;
    if (vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &depthTilesPipeline_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć potoku kafli głębokości");
    }
}

// Niszczy bufory kafli i potok testu zasłonięcia.
void Renderer::RendererImpl::destroyOcclusionResources() {
    VkDevice device = vulkanContext_->device();
    for (auto& slot : occlusion_) {
        slot.buffer.reset();
        slot.frame.tiles = nullptr;
        slot.written = false;
    }
    occlusionReady_ = false;
    if (depthTilesPipeline_) { vkDestroyPipeline(device, depthTilesPipeline_, nullptr); depthTilesPipeline_ = VK_NULL_HANDLE; }
    if (depthTilesLayout_) { vkDestroyPipelineLayout(device, depthTilesLayout_, nullptr); depthTilesLayout_ = VK_NULL_HANDLE; }
    if (depthTilesSetLayout_) { vkDestroyDescriptorSetLayout(device, depthTilesSetLayout_, nullptr); depthTilesSetLayout_ = VK_NULL_HANDLE; }
}

// Wybór danych do testu w tej klatce: najnowszy slot, którego klatka już się skończyła na GPU.
void Renderer::RendererImpl::prepareOcclusion(const RenderView& view) {
    occlusionReady_ = false;
    const int best = latestDepthTilesSlot();
    if (best < 0) return;
    occlusionFrame_ = occlusion_[best].frame;
    // Kopia do zwykłej pamięci: test czyta kafle wiele razy w przypadkowej kolejności.
    if (occlusionFrame_.tiles) {
        occlusionTiles_.assign(occlusionFrame_.tiles, occlusionFrame_.tiles + 2u * occlusionFrame_.tilesX * occlusionFrame_.tilesY);
        occlusionFrame_.tiles = occlusionTiles_.data();
    }
    occlusionCameraMove_ = length(view.cameraPosition - occlusionFrame_.cameraPosition);
    occlusionReady_ = occlusionFrame_.tiles != nullptr;
}

// Najświeższy slot, którego kafle GPU już policzyło (wartość timeline klatki <= ukończona); -1 - jeszcze żadnego.
int Renderer::RendererImpl::latestDepthTilesSlot() const {
    if (!occlusionEnabled_ || !depthTilesPipeline_) return -1;
    const uint64_t completed = vulkanContext_->graphicsTimeline().completedValue();
    int best = -1;
    for (int s = 0; s < kMaxFrames; ++s) {
        if (!occlusion_[s].written || !occlusion_[s].frame.tiles || timelineCounters_[s] > completed) continue;
        if (best < 0 || timelineCounters_[s] > timelineCounters_[best]) best = s;
    }
    return best;
}

// Ekstrakcja (RenderCells::gather) przed render(): kopia, bo bufor slotu GPU nadpisze w jednej z kolejnych klatek.
bool Renderer::RendererImpl::depthTilesSnapshot(HiZFrame& frame, std::vector<float>& tiles) const {
    const int best = latestDepthTilesSlot();
    if (best < 0) return false;
    frame = occlusion_[best].frame;
    tiles.assign(frame.tiles, frame.tiles + 2u * frame.tilesX * frame.tilesY);
    frame.tiles = tiles.data();
    return true;
}

// Czy pudełko paczki jest całe za głębokością z kafli (zasłonięte) - wtedy nie rysujemy jej w G-Bufferze.
bool Renderer::RendererImpl::occludedInGBuffer(const RenderPacket& packet) const {
    // Teren pomijamy: jego teselacja może wychodzić poza pudełko węzła, a dziura w ziemi byłaby bardzo widoczna.
    if (!occlusionReady_ || !packet.hasBounds || packet.terrain) return false;
    return hizOccluded(occlusionFrame_, packet.boundsMin, packet.boundsMax, occlusionCameraMove_);
}

// Po przejściu głębokości do odczytu (copySceneColor): kafle tej klatki do bufora slotu.
void Renderer::RendererImpl::recordDepthTiles(VkCommandBuffer cmd, uint32_t imageIndex, const RenderView& view) {
    OcclusionSlot& slot = occlusion_[currentFrame_];
    slot.written = false;
    if (!occlusionEnabled_ || !depthTilesPipeline_) return;

    const VkExtent2D extent = swapchain_->extent();
    const uint32_t tile = HiZFrame::kTilePixels;
    const uint32_t tilesX = (extent.width + tile - 1) / tile;
    const uint32_t tilesY = (extent.height + tile - 1) / tile;
    const VkDeviceSize size = VkDeviceSize{tilesX} * tilesY * 2 * sizeof(float);
    // Bufor slotu jest wolny: timeline potwierdził koniec poprzedniej klatki tego slotu (czekanie w render()).
    if (!slot.buffer || slot.buffer->size() != size) {
        slot.buffer = std::make_unique<VulkanBuffer>(vulkanContext_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                         VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, depthTilesPipeline_);
    VkDescriptorImageInfo depthInfo{};
    depthInfo.imageView = swapchain_->depthImageView(imageIndex);
    depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkDescriptorBufferInfo bufferInfo{slot.buffer->handle(), 0, size};
    VkWriteDescriptorSet writes[2] = {};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo = &depthInfo;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &bufferInfo;
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, depthTilesLayout_, 0, 2, writes);
    const DepthTilesPush push{extent.width, extent.height, tilesX, 0};
    vkCmdPushConstants(cmd, depthTilesLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, tilesX, tilesY, 1);
    // Wyniki dla CPU (pamięć HOST_COHERENT - po zakończeniu klatki wystarczy ją przeczytać).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);

    HiZFrame& f = slot.frame;
    f.tiles = static_cast<const float*>(slot.buffer->map());
    f.tilesX = tilesX;
    f.tilesY = tilesY;
    f.width = extent.width;
    f.height = extent.height;
    f.viewProj = multiply(view.projection, view.view);
    // Perspektywa (math.h perspective): głębokość = P[10] + P[14] / t (oba ujemne), czyli t = -P[14] / (-P[10] - głębokość).
    f.projA = -view.projection.values[10];
    f.projB = -view.projection.values[14];
    f.focalPixels = std::abs(view.projection.values[5]) * 0.5f * static_cast<float>(extent.height);
    f.cameraPosition = view.cameraPosition;
    // Tylko rzut perspektywiczny (w = odległość); kamera prostokątna - bez testu.
    slot.written = view.projection.values[11] < -0.5f && f.projB > 0.0f;
}

} // namespace engine3d
