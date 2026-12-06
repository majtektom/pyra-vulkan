#include "render/backend/vulkan_image.h"
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

using namespace engine3d;
namespace {
unsigned liveImages = 0, liveViews = 0, liveSamplers = 0, contextsDestroyed = 0;
VkResult imageResult = VK_SUCCESS, viewResult = VK_SUCCESS;
std::vector<char> destruction;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
}
// Minimalny kontekst bez GPU. Testujemy rzeczywistego właściciela i kontrakt API VMA/Vulkan.
namespace engine3d {
// Kontekst bez GPU: tylko sztuczne uchwyty urządzenia i alokatora (atrapy funkcji niżej udają Vulkana i VMA).
VulkanContext::VulkanContext() {
    device_ = reinterpret_cast<VkDevice>(1);
    allocator_ = reinterpret_cast<VmaAllocator>(1);
}
VulkanContext::~VulkanContext() { ++contextsDestroyed; }
// Atrapa pamięci potoków (pole VulkanContext) - test nie tworzy potoków, więc nie ma czego zapisywać.
vk::PipelineCacheFile::~PipelineCacheFile() {}
}
VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice, VkSemaphore, const VkAllocationCallbacks*) {}
// Atrapa VMA: sprawdza parametry obrazu, liczy żywe obrazy; imageResult pozwala zasymulować błąd alokacji.
VkResult vmaCreateImage(VmaAllocator, const VkImageCreateInfo* info, const VmaAllocationCreateInfo* allocationInfo,
                       VkImage* image, VmaAllocation* allocation, VmaAllocationInfo*) {
    require(info->extent.width > 0 && info->mipLevels > 0 && info->arrayLayers > 0, "complete image create info");
    require(allocationInfo->usage == VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE, "images use VMA device preference");
    if (imageResult != VK_SUCCESS) return imageResult;
    *image = reinterpret_cast<VkImage>(++liveImages);
    *allocation = reinterpret_cast<VmaAllocation>(1);
    return VK_SUCCESS;
}
// Atrapa zwolnienia: wolno zwolnić tylko własny obraz; kolejność zwolnień zapisywana w destruction ('i').
void vmaDestroyImage(VmaAllocator, VkImage image, VmaAllocation allocation) {
    require(image && allocation && liveImages > 0, "destroy only owned VMA allocations");
    destruction.push_back('i'); --liveImages;
}
// Atrapa widoku obrazu; viewResult pozwala zasymulować błąd w trakcie tworzenia kilku widoków.
VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(VkDevice, const VkImageViewCreateInfo* info,
    const VkAllocationCallbacks*, VkImageView* view) {
    require(info->image != VK_NULL_HANDLE, "view has an image");
    if (viewResult != VK_SUCCESS) return viewResult;
    *view = reinterpret_cast<VkImageView>(++liveViews);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyImageView(VkDevice, VkImageView view, const VkAllocationCallbacks*) {
    require(view && liveViews > 0, "destroy only owned views"); destruction.push_back('v'); --liveViews;
}
VKAPI_ATTR void VKAPI_CALL vkDestroySampler(VkDevice, VkSampler sampler, const VkAllocationCallbacks*) {
    require(sampler && liveSamplers > 0, "destroy only owned samplers"); --liveSamplers;
}
// Testy RAII VulkanImage: przeniesienie (move) przekazuje własność raz, przypisanie zwalnia poprzedni obraz, widoki
// giną przed obrazem, a nieudana alokacja albo widok nie zostawiają wycieków.
int main() {
    static_assert(!std::is_copy_constructible_v<VulkanImage> && std::is_nothrow_move_constructible_v<VulkanImage>);
    try {
        auto context = std::make_shared<VulkanContext>();
        {
            auto image = VulkanImage::create2D(context, 8, 8, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);
            image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
            image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
            VulkanImage moved(std::move(image));
            require(!image && moved && liveImages == 1 && liveViews == 2, "move transfers image and views once");
            auto replacement = VulkanImage::create2D(context, 4, 4, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);
            replacement = std::move(moved);
            require(!moved && liveImages == 1 && liveViews == 2, "move assignment releases previous image");
            destruction.clear();
            replacement.reset(); replacement.reset();
            require(destruction == std::vector<char>({'v', 'v', 'i'}), "views must be destroyed before image and allocation");
        }
        imageResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
        bool threw = false;
        try { auto image = VulkanImage::create2D(context, 8, 8, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT); }
        catch (const std::runtime_error&) { threw = true; }
        require(threw && liveImages == 0, "failed allocation leaves no image");
        imageResult = VK_SUCCESS;
        threw = false;
        try {
            auto image = VulkanImage::create2D(context, 8, 8, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);
            image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
            viewResult = VK_ERROR_OUT_OF_DEVICE_MEMORY;
            image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
        } catch (const std::runtime_error&) { threw = true; }
        require(threw && liveImages == 0 && liveViews == 0, "partial view creation cleans previous views and allocation");
        viewResult = VK_SUCCESS;
        {
            auto image = VulkanImage::create2D(context, 2, 2, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);
            context.reset();
            require(contextsDestroyed == 0, "image keeps allocator and device alive");
        }
        require(contextsDestroyed == 1 && liveImages == 0, "context is released after its last image");
        {
            auto owner = std::make_shared<VulkanContext>();
            ++liveSamplers;
            VulkanSampler sampler(owner, reinterpret_cast<VkSampler>(1));
            VulkanSampler moved(std::move(sampler));
            moved.reset(); moved.reset();
            require(liveSamplers == 0, "sampler ownership survives retirement moves");
        }
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
