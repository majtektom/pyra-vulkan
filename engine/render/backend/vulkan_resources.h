#pragma once
#include <string_view>

#include <memory>
#include <vulkan/vulkan.h>
#include "render/backend/vulkan_context.h"

namespace engine3d {

class VulkanBuffer {
public:
    VulkanBuffer(std::shared_ptr<VulkanContext> context, 
                 VkDeviceSize size, 
                 VkBufferUsageFlags usage, 
                 VkMemoryPropertyFlags properties,
                 VkDeviceSize minAlignment = 0);   // > 0 - początek bufora wyrównany (scratch budowy BVH RT)
    ~VulkanBuffer();

    VulkanBuffer(const VulkanBuffer&) = delete;
    VulkanBuffer& operator=(const VulkanBuffer&) = delete;

    // Bufor DEVICE_LOCAL wypełniony danymi z CPU: tworzy bufor staging, kopiuje i czeka na wykonanie
    // (tylko przy tworzeniu zasobów, poza pętlą klatki).
    [[nodiscard]] static std::unique_ptr<VulkanBuffer> createDeviceLocal(
        std::shared_ptr<VulkanContext> context, const void* data, VkDeviceSize size, VkBufferUsageFlags usage);

    VkBuffer handle() const { return buffer_; }
    VkDeviceSize size() const { return size_; }
    VkBufferUsageFlags usage() const { return usage_; }
    // Adres bufora w pamięci GPU (wymaga VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) - budowa struktur RT i
    // wskaźniki w shaderach (buffer_reference w GLSL).
    VkDeviceAddress deviceAddress() const;
    // Pamięć widoczna dla CPU (można map/upload). Bufor DEVICE_LOCAL wypełnia się kopią z bufora pośredniego.
    bool hostVisible() const { return hostVisible_; }
    // Wskaźnik CPU do pamięci bufora, ważny do jego zniszczenia - nie trzeba (i nie ma jak) go oddawać.
    void* map();
    void upload(const void* data, VkDeviceSize size);
    // Zapis fragmentu pamięci (np. slot kości w buforze UBO). offset i size muszą mieścić się w buforze.
    void uploadAt(VkDeviceSize offset, const void* data, VkDeviceSize size);
    // Nazwa bufora w RenderDoc/Nsight i komunikatach walidacji (VK_EXT_debug_utils; bez niego nic nie robi).
    void setName(std::string_view name) const;

private:
    std::shared_ptr<VulkanContext> context_;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkDeviceSize size_;
    VkBufferUsageFlags usage_ = 0;
    bool hostVisible_ = true;
    bool mappedByHand_ = false;   // pamięć zmapował map(), a nie VMA przy tworzeniu - destruktor musi ją odmapować
};

} // namespace engine3d
