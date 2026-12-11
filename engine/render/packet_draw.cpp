#include "render/packet_draw.h"
#include "render/push_constants.h"
#include "render/vulkan_util.h"

#include <array>

namespace engine3d {

// DrawBindCache pamięta, co już jest podpięte w buforze poleceń - kolejne paczki z tym samym potokiem/buforem nie
// nagrywają tego samego polecenia drugi raz (licznik `skipped` mówi, ile zaoszczędziliśmy).
void DrawBindCache::bindPipeline(VkCommandBuffer cmd, VkPipeline p) {
    if (p == pipeline) { ++skipped; return; }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    pipeline = p;
}

void DrawBindCache::bindGlobalSet(VkCommandBuffer cmd, VkPipelineLayout l, VkDescriptorSet set) {
    if (l == layout && set == set0) { ++skipped; return; }
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, l, 0, 1, &set, 0, nullptr);
    layout = l;
    set0 = set;
}

// Bufor wierzchołków w danym slocie (0 - wierzchołki, 1 - dane kości / instancji), tylko gdy inny niż ostatnio.
void DrawBindCache::bindVertexBuffer(VkCommandBuffer cmd, uint32_t slot, VkBuffer buffer) {
    if (vertex[slot] == buffer) { ++skipped; return; }
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, slot, 1, &buffer, &offset);
    vertex[slot] = buffer;
}

// Bufor indeksów (32-bitowe), tylko gdy inny niż ostatnio.
void DrawBindCache::bindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer) {
    if (index == buffer) { ++skipped; return; }
    vkCmdBindIndexBuffer(cmd, buffer, 0, VK_INDEX_TYPE_UINT32);
    index = buffer;
}

void pushBoneMatrices(VkCommandBuffer cmd, VkPipelineLayout layout, const RenderPacket& packet) {
    if (packet.boneBuffer == VK_NULL_HANDLE || packet.boneRange == 0) return;
    VkDescriptorBufferInfo boneInfo{packet.boneBuffer, packet.boneOffset, packet.boneRange};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.descriptorCount = 1;
    write.pBufferInfo = &boneInfo;
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 1, &write);
}

void drawRenderPacket(VkCommandBuffer commandBuffer, const RenderPacket& packet, const VulkanPipeline& pipeline,
                      VkDescriptorSet globalDescriptorSet, DrawBindCache& bound) {
    VkPipelineLayout matLayout = pipeline.layout;

    // Set 0 (UBO + bindless) musi być zbindowany layoutem zgodnym z potokiem materiału - DrawBindCache
    // binduje go ponownie, gdy zmienia się layout (np. po przebiegu deferred), a pomija, gdy jest ten sam.
    bound.bindGlobalSet(commandBuffer, matLayout, globalDescriptorSet);

    // Krok 1: Potok graficzny (Pipeline) materiału - ustawienia shaderów, blendingu, depth testu.
    bound.bindPipeline(commandBuffer, pipeline.pipeline);

    // Krok 2: Macierze kości (obiekt animowany szkieletowo, set 1 jako push descriptor).
    pushBoneMatrices(commandBuffer, matLayout, packet);

    // Krok 3: Bufor wierzchołków (slot 0) - kolejne paczki tej samej siatki używają go bez ponownego bindowania.
    bound.bindVertexBuffer(commandBuffer, 0, packet.vertexBuffer);

    // Krok 4: Opcjonalny slot 1: instancje albo wierzchołki animacji szkieletowej.
    if (packet.instanceBuffer != VK_NULL_HANDLE)
        bound.bindVertexBuffer(commandBuffer, 1, packet.instanceBuffer);
    else if (packet.skinVertexBuffer != VK_NULL_HANDLE)
        bound.bindVertexBuffer(commandBuffer, 1, packet.skinVertexBuffer);

    // Krok 5: Bufor indeksów.
    if (packet.indexBuffer != VK_NULL_HANDLE) bound.bindIndexBuffer(commandBuffer, packet.indexBuffer);

    // Krok 6: Push Constants - macierz obiektu i numer rekordu materiału w buforze materiałów klatki, przesyłane
    // razem z poleceniem rysowania (układ: push_constants.h, ObjectPushConstants).
    const ObjectPushConstants push = makeObjectPush(packet);
    vkCmdPushConstants(commandBuffer, matLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
                       VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                       0, sizeof(push), &push);

    // Krok 7: Wywołanie rysowania (Draw Call).
    if (packet.indexBuffer != VK_NULL_HANDLE) {
        uint32_t instCount = packet.instanceCount > 0 ? packet.instanceCount : 1;
        vkCmdDrawIndexed(commandBuffer, packet.indexCount, instCount, 0, 0, 0);
    }
}

} // namespace engine3d
