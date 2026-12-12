#pragma once
#include <string_view>

#include <memory>
#include <vector>
#include "render/backend/vulkan_context.h"

namespace engine3d {

// Widok może należeć także do pożyczonego obrazu swapchaina.
class VulkanImageView {
public:
    VulkanImageView() = default;
    VulkanImageView(std::shared_ptr<VulkanContext> context, const VkImageViewCreateInfo& info);
    ~VulkanImageView() { reset(); }
    VulkanImageView(const VulkanImageView&) = delete;
    VulkanImageView& operator=(const VulkanImageView&) = delete;
    VulkanImageView(VulkanImageView&& other) noexcept;
    VulkanImageView& operator=(VulkanImageView&& other) noexcept;
    VkImageView handle() const { return view_; }
    void reset() noexcept;
private:
    std::shared_ptr<VulkanContext> context_;
    VkImageView view_ = VK_NULL_HANDLE;
};

// VMA tworzy i wiąże pamięć razem z obrazem. Właściciel przenosi się do kolejki
// retirement; reset/destruktor wolno wywołać dopiero po zakończeniu użycia przez GPU.
class VulkanImage {
public:
    VulkanImage() = default;
    VulkanImage(std::shared_ptr<VulkanContext> context, const VkImageCreateInfo& info);
    ~VulkanImage() { reset(); }
    VulkanImage(const VulkanImage&) = delete;
    VulkanImage& operator=(const VulkanImage&) = delete;
    VulkanImage(VulkanImage&& other) noexcept;
    VulkanImage& operator=(VulkanImage&& other) noexcept;
    static VulkanImage create2D(std::shared_ptr<VulkanContext> context, uint32_t width, uint32_t height,
        uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage, uint32_t layers = 1, VkImageCreateFlags flags = 0);
    static VulkanImage create3D(std::shared_ptr<VulkanContext> context, uint32_t width, uint32_t height, uint32_t depth,
        uint32_t mipLevels, VkFormat format, VkImageUsageFlags usage);
    VkImage handle() const { return image_; }
    explicit operator bool() const { return image_ != VK_NULL_HANDLE; }
    VkImageView createView(const VkImageViewCreateInfo& info);
    VkImageView createView(VkImageAspectFlags aspect, VkImageViewType type = VK_IMAGE_VIEW_TYPE_2D,
        uint32_t baseLayer = 0, uint32_t layerCount = VK_REMAINING_ARRAY_LAYERS);
    void reset() noexcept;
    // Nazwa obrazu w RenderDoc/Nsight i komunikatach walidacji (VK_EXT_debug_utils; bez niego nic nie robi).
    void setName(std::string_view name) const;
private:
    std::shared_ptr<VulkanContext> context_;
    VkImage image_ = VK_NULL_HANDLE;
    VmaAllocation allocation_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    std::vector<VulkanImageView> views_;
};

class VulkanSampler {
public:
    VulkanSampler() = default;
    VulkanSampler(std::shared_ptr<VulkanContext> context, VkSampler sampler) : context_(std::move(context)), sampler_(sampler) {}
    ~VulkanSampler() { reset(); }
    VulkanSampler(const VulkanSampler&) = delete;
    VulkanSampler& operator=(const VulkanSampler&) = delete;
    VulkanSampler(VulkanSampler&& other) noexcept;
    VulkanSampler& operator=(VulkanSampler&& other) noexcept;
    VkSampler handle() const { return sampler_; }
    void reset() noexcept;
private:
    std::shared_ptr<VulkanContext> context_;
    VkSampler sampler_ = VK_NULL_HANDLE;
};

} // namespace engine3d
