#pragma once

#include <vulkan/vulkan.h>

#include "render/render_pass.h"
#include "render/render_types.h"

namespace engine3d {

/**
 * @brief Pamięć "co jest teraz zbindowane" w buforze poleceń - pomija powtórne bindowanie tego samego.
 *
 * Każde vkCmdBind* kosztuje czas CPU (sterownik zapisuje polecenie i oznacza stan do ponownego sprawdzenia),
 * nawet gdy podajemy to samo co przed chwilą. Przy tysiącu paczek posortowanych po potoku i siatce większość
 * bindowań się powtarza - ta struktura je pomija.
 *
 * Zasady Vulkana, na których to polega:
 *  - zbindowanie potoku NIE kasuje descriptor setów ani buforów wierzchołków/indeksów,
 *  - descriptor set pozostaje ważny dla potoku o zgodnym layoucie; set 0 bindujemy od nowa po zmianie layoutu.
 * Tworzymy ją na początku przebiegu (stan bufora poleceń jest wtedy nieznany) - reset() robi to samo.
 */
struct DrawBindCache {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;   // layout, z którym zbindowano set 0
    VkDescriptorSet set0 = VK_NULL_HANDLE;
    VkBuffer vertex[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkBuffer index = VK_NULL_HANDLE;
    uint32_t skipped = 0;                       // ile bindowań pominięto (do profilera)

    void reset() { *this = DrawBindCache{}; }
    void bindPipeline(VkCommandBuffer cmd, VkPipeline p);
    // Set 0 (UBO klatki + tekstury bindless) w layoucie potoku, którym zaraz rysujemy.
    void bindGlobalSet(VkCommandBuffer cmd, VkPipelineLayout l, VkDescriptorSet set);
    void bindVertexBuffer(VkCommandBuffer cmd, uint32_t slot, VkBuffer buffer);
    void bindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer);
};

// Set 1 (macierze kości) jest push descriptorem - trzeba go podać przed każdym rysowaniem animowanej siatki.
void pushBoneMatrices(VkCommandBuffer cmd, VkPipelineLayout layout, const RenderPacket& packet);

/**
 * @brief Rysuje jedną paczkę geometrii (RenderPacket) podanym potokiem.
 *
 * Wspólne dla przebiegów: nieprzezroczystego, przezroczystego i wstępnego zapisu głębokości.
 * Binduje (przez DrawBindCache - tylko to, co się zmieniło) globalny descriptor set,
 * kości animacji, bufory wierzchołków/instancji/indeksów, wypełnia Push Constants i wywołuje draw.
 */
void drawRenderPacket(VkCommandBuffer commandBuffer, const RenderPacket& packet, const VulkanPipeline& pipeline,
                      VkDescriptorSet globalDescriptorSet, DrawBindCache& bound);

} // namespace engine3d
