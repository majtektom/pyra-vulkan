#ifdef __clang__   // ostrzeżenia Clanga z obcej biblioteki (VMA) - nie z kodu silnika
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnullability-completeness"
#pragma clang diagnostic ignored "-Wunused-private-field"
#endif
#define VMA_IMPLEMENTATION
#include "render/backend/vulkan_resources.h"
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#include "render/vulkan_util.h"
#include "core/logger.h"
#include <cstring>
#include <stdexcept>

namespace engine3d {

// Bufor z pamięcią od VMA. Rodzaj pamięci wynika z `properties`: trzy przypadki niżej - odczyt przez CPU (z cache),
// zapis przez CPU (bufory co klatkę i pośrednie) albo VRAM tylko dla GPU. Pamięć hosta jest od razu zmapowana
// (MAPPED) - CPU pisze do niej zwykłym memcpy.
VulkanBuffer::VulkanBuffer(std::shared_ptr<VulkanContext> context, 
                           VkDeviceSize size, 
                           VkBufferUsageFlags usage, 
                           VkMemoryPropertyFlags properties,
                           VkDeviceSize minAlignment)
    : context_(context), size_(size), usage_(usage),
      hostVisible_((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) {
    
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    if (hostVisible_ && (properties & VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) {
        // Odczyt wyników GPU przez CPU (zrzut ekranu, wypiekanie impostorów): pamięć z cache procesora. Zwykła
        // pamięć "do zapisu" (write-combined) czyta się bardzo wolno - 8 MB trwało 650 ms.
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else if (hostVisible_) {
        // Pamięć zapisywana przez CPU i czytana przez GPU (bufory dynamiczne, bufory pośrednie - staging).
        allocInfo.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    } else {
        // Pamięć karty (VRAM) - najszybsza dla GPU, CPU nie ma do niej dostępu (dane trafiają kopią vkCmdCopyBuffer).
        allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        allocInfo.flags = 0;
    }

    // Wyrównanie ponad wymagania samego bufora (bufor roboczy budowy BVH - minAccelerationStructureScratchOffsetAlignment).
    auto create = [&]() {
        return minAlignment > 0
                   ? vmaCreateBufferWithAlignment(context_->allocator(), &bufferInfo, &allocInfo, minAlignment, &buffer_,
                                                  &allocation_, nullptr)
                   : vmaCreateBuffer(context_->allocator(), &bufferInfo, &allocInfo, &buffer_, &allocation_, nullptr);
    };
    VkResult res = create();
    if (res != VK_SUCCESS) {
        LOG_WARN("[VulkanBuffer] nie udało się utworzyć bufora - ponowna próba bez flagi MAPPED");
        allocInfo.flags = 0;
        res = create();
    }
    if (res != VK_SUCCESS) {
        LOG_ERROR("[VulkanBuffer] nie udało się utworzyć bufora VMA o rozmiarze {} B", size);
        throw std::runtime_error("nie udało się utworzyć bufora VMA");
    }
}

// Oddaje bufor i jego pamięć do VMA (wołać, gdy GPU już go nie używa).
VulkanBuffer::~VulkanBuffer() {
    if (mappedByHand_) vmaUnmapMemory(context_->allocator(), allocation_);
    vmaDestroyBuffer(context_->allocator(), buffer_, allocation_);
}

std::unique_ptr<VulkanBuffer> VulkanBuffer::createDeviceLocal(
    std::shared_ptr<VulkanContext> context, const void* data, VkDeviceSize size, VkBufferUsageFlags usage) {
    auto buffer = std::make_unique<VulkanBuffer>(context, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VulkanBuffer staging(context, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    staging.upload(data, size);

    VkCommandBuffer cmd = vk::beginOneTimeCommands(context->device(), context->commandPool());
    const VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(cmd, staging.handle(), buffer->handle(), 1, &region);
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
                      VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT);
    vk::endOneTimeCommands(context->device(), context->commandPool(), context->graphicsQueue(), cmd);
    return buffer;
}

// Adres bufora w pamięci karty - liczba, którą GPU traktuje jak wskaźnik (wierzchołki dla budowy BVH, buffer_reference).
VkDeviceAddress VulkanBuffer::deviceAddress() const {
    VkBufferDeviceAddressInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = buffer_;
    return vkGetBufferDeviceAddress(context_->device(), &info);
}

// Wskaźnik CPU do pamięci bufora: zmapowany na stałe przy tworzeniu, a w buforze bez flagi MAPPED - przy pierwszym
// użyciu. Nie ma pary unmap(): VMA trzyma wiele buforów w jednym bloku pamięci, więc odmapowanie "cudzego" mapowania
// zabierało wskaźnik innym buforom (awaria w zupełnie innym miejscu programu).
void* VulkanBuffer::map() {
    VmaAllocationInfo info;
    vmaGetAllocationInfo(context_->allocator(), allocation_, &info);
    if (info.pMappedData) return info.pMappedData;
    void* data;
    if (vmaMapMemory(context_->allocator(), allocation_, &data) != VK_SUCCESS) {
        LOG_ERROR("[VulkanBuffer] nie udało się zmapować pamięci");
        return nullptr;
    }
    mappedByHand_ = true;
    return data;
}

// Nadaje buforowi nazwę do narzędzi graficznych (np. nazwa siatki).
void VulkanBuffer::setName(std::string_view name) const {
    if (context_ && buffer_) vk::setObjectName(context_->device(), VK_OBJECT_TYPE_BUFFER, buffer_, name);
}

void VulkanBuffer::upload(const void* data, VkDeviceSize size) {
    uploadAt(0, data, size);
}

void VulkanBuffer::uploadAt(VkDeviceSize offset, const void* data, VkDeviceSize size) {
    if (!hostVisible_) {
        LOG_ERROR("[VulkanBuffer] upload() do bufora DEVICE_LOCAL - użyj kopii z bufora pośredniego");
        return;
    }
    if (offset > size_ || size > size_ - offset) {
        LOG_ERROR("[VulkanBuffer] zapis poza buforem (offset {} + {} B > {} B)", offset, size, size_);
        return;
    }
    if (void* mapped = map()) std::memcpy(static_cast<uint8_t*>(mapped) + offset, data, static_cast<size_t>(size));
}

} // namespace engine3d
