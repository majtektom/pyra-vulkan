#include "render/occlusion_culler.h"

#include "core/env.h"
#include "render/backend/vulkan_context.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/render_types.h"
#include "render/shader_path.h"
#include "render/vulkan_util.h"

#include <cmath>

namespace engine3d {

namespace {

// Blok push constants z depth_tiles.slang.
struct DepthTilesPush {
    uint32_t screenWidth = 0, screenHeight = 0;
    uint32_t tilesX = 0, tilesY = 0;
};
static_assert(sizeof(DepthTilesPush) == 16);

}  // namespace

void OcclusionCuller::create(std::shared_ptr<VulkanContext> context) {
    context_ = std::move(context);
    enabled_ = env::flag("ENGINE_OCCLUSION").value_or(enabled_);
    VkDevice device = context_->device();
    setLayout_ = createDepthTilesSetLayout(device);
    layout_ = vk::createPipelineLayout(device, {setLayout_}, sizeof(DepthTilesPush), VK_SHADER_STAGE_COMPUTE_BIT, "depth_tiles");
    // Gather zwraca cztery sąsiednie piksele bez filtrowania. Obsługi filtrowania liniowego Vulkan wymaga od formatu tylko
    // przy samplerze LINEAR - z najbliższym sąsiadem działa każdy format głębokości.
    sampler_ = VulkanSampler(context_, vk::createClampSampler(device, VK_FILTER_NEAREST));
    pipeline_ = vk::createComputePipeline(device, layout_, shaderPath("occlusion/depth_tiles.comp.spv"));
}

void OcclusionCuller::destroy() {
    if (!context_) return;
    VkDevice device = context_->device();
    for (Slot& slot : slots_) slot = Slot{};
    ready_ = false;
    vk::destroyPipeline(device, pipeline_);
    sampler_.reset();
    vk::destroyPipelineLayout(device, layout_);
    vk::destroyDescriptorSetLayout(device, setLayout_);
}

// Najświeższy slot, którego kafle GPU już policzyło (wartość timeline <= ukończona); nullptr - jeszcze żadnego.
const OcclusionCuller::Slot* OcclusionCuller::latestFinished() const {
    if (!enabled_ || !pipeline_) return nullptr;
    const uint64_t completed = context_->graphicsTimeline().completedValue();
    const Slot* best = nullptr;
    for (const Slot& slot : slots_) {
        if (!slot.written || !slot.frame.tiles || slot.timelineValue > completed) continue;
        if (!best || slot.timelineValue > best->timelineValue) best = &slot;
    }
    return best;
}

// Kopia jest potrzebna z dwóch powodów: bufor slotu GPU nadpisze w jednej z kolejnych klatek, a test czyta kafle
// wiele razy w przypadkowej kolejności.
bool OcclusionCuller::snapshot(HiZFrame& frame, std::vector<float>& tiles) const {
    const Slot* slot = latestFinished();
    if (!slot) return false;
    frame = slot->frame;
    tiles.assign(frame.tiles, frame.tiles + 2u * frame.tilesX * frame.tilesY);
    frame.tiles = tiles.data();
    return true;
}

void OcclusionCuller::beginFrame(const Vec3& cameraPosition) {
    ready_ = snapshot(current_, tiles_);
    if (ready_) cameraMove_ = length(cameraPosition - current_.cameraPosition);
}

bool OcclusionCuller::occluded(const RenderPacket& packet) const {
    // Teren pomijamy: jego teselacja może wychodzić poza pudełko węzła, a dziura w ziemi byłaby bardzo widoczna.
    if (!ready_ || !packet.hasBounds || packet.terrain) return false;
    return hizOccluded(current_, packet.boundsMin, packet.boundsMax, cameraMove_);
}

void OcclusionCuller::recordTiles(VkCommandBuffer cmd, uint32_t frame, VkImageView depthView, VkExtent2D screen,
                                  const RenderView& view) {
    Slot& slot = slots_[frame];
    slot.written = false;
    if (!enabled_ || !pipeline_) return;

    const uint32_t tile = HiZFrame::kTilePixels;
    const uint32_t tilesX = (screen.width + tile - 1) / tile;
    const uint32_t tilesY = (screen.height + tile - 1) / tile;
    const VkDeviceSize size = VkDeviceSize{tilesX} * tilesY * 2 * sizeof(float);
    // Bufor slotu jest wolny: renderer na początku klatki poczekał na koniec poprzedniej klatki tego slotu.
    if (!slot.buffer || slot.buffer->size() != size) {
        slot.buffer = std::make_unique<VulkanBuffer>(context_, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                         VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    const VkDescriptorImageInfo depthInfo{sampler_.handle(), depthView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo bufferInfo{slot.buffer->handle(), 0, size};
    const VkWriteDescriptorSet writes[2] = {vk::imageWrite(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depthInfo),
                                            vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &bufferInfo)};
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 2, writes);
    const DepthTilesPush push{screen.width, screen.height, tilesX, tilesY};
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, (tilesX + 7) / 8, (tilesY + 7) / 8, 1);   // wątek = kafel, grupa 8 x 8 kafli
    // Wyniki dla CPU (pamięć HOST_COHERENT - po zakończeniu klatki wystarczy ją przeczytać).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);

    HiZFrame& f = slot.frame;
    f.tiles = static_cast<const float*>(slot.buffer->map());
    f.tilesX = tilesX;
    f.tilesY = tilesY;
    f.width = screen.width;
    f.height = screen.height;
    f.viewProj = multiply(view.projection, view.view);
    // Perspektywa (math.h perspective): głębokość = P[10] + P[14] / t (oba ujemne), czyli t = -P[14] / (-P[10] - głębokość).
    f.projA = -view.projection.values[10];
    f.projB = -view.projection.values[14];
    f.focalPixels = std::abs(view.projection.values[5]) * 0.5f * static_cast<float>(screen.height);
    f.cameraPosition = view.cameraPosition;
    // Tylko rzut perspektywiczny (w = odległość); kamera prostokątna - bez testu.
    slot.written = view.projection.values[11] < -0.5f && f.projB > 0.0f;
    slot.timelineValue = UINT64_MAX;   // "jeszcze nieukończona" - do wywołania submitted()
}

}  // namespace engine3d
