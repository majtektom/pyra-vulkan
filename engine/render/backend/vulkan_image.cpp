#include "render/backend/vulkan_image.h"
#include <stdexcept>
#include <utility>

namespace engine3d {

VulkanImageView::VulkanImageView(std::shared_ptr<VulkanContext> context, const VkImageViewCreateInfo& info)
    : context_(std::move(context)) {
    if (vkCreateImageView(context_->device(), &info, nullptr, &view_) != VK_SUCCESS)
        throw std::runtime_error("nie udało się utworzyć widoku obrazu");
}
VulkanImageView::VulkanImageView(VulkanImageView&& other) noexcept { *this = std::move(other); }
VulkanImageView& VulkanImageView::operator=(VulkanImageView&& other) noexcept {
    if (this == &other) return *this;
    reset();
    context_ = std::move(other.context_);
    view_ = std::exchange(other.view_, VK_NULL_HANDLE);
    return *this;
}
void VulkanImageView::reset() noexcept {
    if (view_) vkDestroyImageView(context_->device(), view_, nullptr);
    view_ = VK_NULL_HANDLE;
    context_.reset();
}

VulkanImage::VulkanImage(std::shared_ptr<VulkanContext> context, const VkImageCreateInfo& info)
    : context_(std::move(context)), format_(info.format) {
    VmaAllocationCreateInfo allocationInfo{};
    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (vmaCreateImage(context_->allocator(), &info, &allocationInfo, &image_, &allocation_, nullptr) != VK_SUCCESS)
        throw std::runtime_error("nie udało się utworzyć obrazu VMA");
}
VulkanImage VulkanImage::create2D(std::shared_ptr<VulkanContext> context, uint32_t width, uint32_t height,
    uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage, uint32_t layers, VkImageCreateFlags flags) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.flags = flags;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = mipLevels;
    info.arrayLayers = layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return VulkanImage(std::move(context), info);
}
VulkanImage VulkanImage::create3D(std::shared_ptr<VulkanContext> context, uint32_t width, uint32_t height, uint32_t depth,
    uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_3D;
    info.format = format;
    info.extent = {width, height, depth};
    info.mipLevels = mipLevels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return VulkanImage(std::move(context), info);
}
VulkanImage::VulkanImage(VulkanImage&& other) noexcept { *this = std::move(other); }
VulkanImage& VulkanImage::operator=(VulkanImage&& other) noexcept {
    if (this == &other) return *this;
    reset();
    context_ = std::move(other.context_);
    image_ = std::exchange(other.image_, VK_NULL_HANDLE);
    allocation_ = std::exchange(other.allocation_, VK_NULL_HANDLE);
    format_ = std::exchange(other.format_, VK_FORMAT_UNDEFINED);
    views_ = std::move(other.views_);
    return *this;
}
VkImageView VulkanImage::createView(const VkImageViewCreateInfo& info) {
    if (!image_) throw std::runtime_error("nie można utworzyć widoku pustego obrazu");
    auto ownedInfo = info;
    ownedInfo.image = image_;
    VulkanImageView view(context_, ownedInfo);
    const auto handle = view.handle();
    views_.push_back(std::move(view));
    return handle;
}
VkImageView VulkanImage::createView(VkImageAspectFlags aspect, VkImageViewType type, uint32_t baseLayer, uint32_t layerCount) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.viewType = type;
    info.format = format_;
    info.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, baseLayer, layerCount};
    return createView(info);
}
void VulkanImage::reset() noexcept {
    views_.clear();
    if (image_) vmaDestroyImage(context_->allocator(), image_, allocation_);
    image_ = VK_NULL_HANDLE;
    allocation_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    context_.reset();
}

VulkanSampler::VulkanSampler(VulkanSampler&& other) noexcept { *this = std::move(other); }
VulkanSampler& VulkanSampler::operator=(VulkanSampler&& other) noexcept {
    if (this == &other) return *this;
    reset();
    context_ = std::move(other.context_);
    sampler_ = std::exchange(other.sampler_, VK_NULL_HANDLE);
    return *this;
}
void VulkanSampler::reset() noexcept {
    if (sampler_) vkDestroySampler(context_->device(), sampler_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    context_.reset();
}

} // namespace engine3d
