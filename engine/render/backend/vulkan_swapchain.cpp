#include "render/backend/vulkan_swapchain.h"
#include "render/graphics_quality.h"
#include "render/renderer.h"
#include "core/logger.h"
#include <stdexcept>
#include <algorithm>
#include <array>
#include <string>

namespace engine3d {

// Pierwszy format z listy (w kolejności preferencji), który karta obsługuje z wymaganymi funkcjami `f` przy danym
// układzie pikseli (tiling). Nie każda karta ma każdy format głębokości - stąd lista do wyboru.
static VkFormat findSupportedFormat(VkPhysicalDevice d, const std::vector<VkFormat>& fmt, VkImageTiling t, VkFormatFeatureFlags f) {
    for (auto& format : fmt) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(d, format, &props);
        if (t == VK_IMAGE_TILING_LINEAR && (props.linearTilingFeatures & f) == f) return format;
        if (t == VK_IMAGE_TILING_OPTIMAL && (props.optimalTilingFeatures & f) == f) return format;
    }
    throw std::runtime_error("karta nie obsługuje żadnego formatu głębokości");
}

// Format bufora głębokości: najlepiej 32-bitowy float (dokładny daleko od kamery), w ostateczności 24-bitowy.
static VkFormat findDepthFormat(VkPhysicalDevice d) {
    return findSupportedFormat(d, {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT},
                               VK_IMAGE_TILING_OPTIMAL, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
}

// Swapchain = kolejka obrazów wyświetlanych w oknie: renderer rysuje do jednego, a ekran pokazuje inny. Przy błędzie
// w trakcie tworzenia sprzątamy częściowo utworzone obiekty i przekazujemy wyjątek dalej.
VulkanSwapchain::VulkanSwapchain(std::shared_ptr<VulkanContext> ctx, uint32_t w, uint32_t h, VkPresentModeKHR mode,
                                 float renderScale)
    : context_(std::move(ctx)), renderScale_(renderScale), presentMode_(mode) {
    try { recreate(w, h); } catch (...) { cleanup(); throw; }
}

VulkanSwapchain::~VulkanSwapchain() { cleanup(); }

void VulkanSwapchain::recreate(uint32_t w, uint32_t h) {
    vkDeviceWaitIdle(context_->device());
    cleanup();
    createSwapchain(w, h);
    createImageViews();
    createDepthResources();
}

// Niszczy wszystko, co zależy od rozmiaru okna (obrazy głębokości, widoki, sam swapchain) - przed odtworzeniem.
void VulkanSwapchain::cleanup() {
    VkDevice d = context_->device();
    depthImages_.clear();
    depthImageViews_.clear();
    imageViews_.clear();
    if (swapchain_) vkDestroySwapchainKHR(d, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
    images_.clear();
}

// Tworzy swapchain dla bieżącej powierzchni okna: rozmiar (zwykle narzucony przez okno), format koloru (sRGB -
// karta sama zamienia kolory liniowe na sRGB przy zapisie), liczbę obrazów i tryb prezentacji (FIFO = VSync,
// MAILBOX/IMMEDIATE = bez czekania na odświeżenie monitora; gdy karta nie ma wybranego - FIFO, który jest zawsze).
void VulkanSwapchain::createSwapchain(uint32_t w, uint32_t h) {
    VkPhysicalDevice pd = context_->physicalDevice();
    VkSurfaceKHR surf = context_->surface();
    VkDevice dev = context_->device();

    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, surf, &caps);
    extent_ = (caps.currentExtent.width != UINT32_MAX) ? caps.currentExtent : VkExtent2D{std::clamp(w, caps.minImageExtent.width, caps.maxImageExtent.width), std::clamp(h, caps.minImageExtent.height, caps.maxImageExtent.height)};

    uint32_t fmtCount;
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surf, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(pd, surf, &fmtCount, fmts.data());
    // Preferujemy BGRA8 sRGB; jeśli niedostępny, bierzemy pierwszy format zgłoszony przez powierzchnię.
    VkSurfaceFormatKHR chosen = fmts.empty() ? VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR} : fmts[0];
    for (auto& f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_SRGB && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = f; break; }
    }
    // HDR: najpierw scRGB (liniowy FP16 - prosto z obrazu HDR sceny), potem HDR10 (10 bitów, PQ). Przestrzenie barw
    // HDR wolno użyć tylko z włączonym VK_EXT_swapchain_colorspace. Kompozytor (np. KDE) pokaże je jako HDR tylko
    // na ekranie z włączonym HDR - na zwykłym zamieni je na SDR.
    auto findFormat = [&](VkColorSpaceKHR space, std::initializer_list<VkFormat> formats) -> const VkSurfaceFormatKHR* {
        for (VkFormat want : formats)
            for (const auto& f : fmts)
                if (f.colorSpace == space && f.format == want) return &f;
        return nullptr;
    };
    const VkSurfaceFormatKHR* scRgb = nullptr;
    const VkSurfaceFormatKHR* hdr10 = nullptr;
    if (context_->hdrColorSpacesEnabled()) {
        scRgb = findFormat(VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, {VK_FORMAT_R16G16B16A16_SFLOAT});
        hdr10 = findFormat(VK_COLOR_SPACE_HDR10_ST2084_EXT,
                           {VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_A2R10G10B10_UNORM_PACK32});
    }
    hdrSupported_ = scRgb || hdr10;
    outputColorSpace_ = OutputColorSpace::Sdr;
    if (hdrRequested_ && scRgb) { chosen = *scRgb; outputColorSpace_ = OutputColorSpace::ScRgb; }
    else if (hdrRequested_ && hdr10) { chosen = *hdr10; outputColorSpace_ = OutputColorSpace::Hdr10; }
    if (hdrRequested_ && !hdrSupported_) LOG_WARN("Wyjście HDR niedostępne (sterownik/ekran nie zgłasza scRGB ani HDR10) - obraz SDR");
    LOG_INFO("Wyjście obrazu: {}", outputColorSpace_ == OutputColorSpace::ScRgb ? "HDR scRGB (FP16)" :
                                   outputColorSpace_ == OutputColorSpace::Hdr10 ? "HDR10 (PQ, BT.2020)" : "SDR (sRGB)");
    imageFormat_ = chosen.format;

    // Triple buffering: 3 obrazy swapchain - GPU prezentuje jeden, CPU renderuje do drugiego,
    // trzeci jest buforem zapasowym. Eliminuje stall na vkAcquireNextImageKHR.
    uint32_t imgCount = std::max(Renderer::kMaxFrames, caps.minImageCount);
    if (caps.maxImageCount > 0) imgCount = std::min(imgCount, caps.maxImageCount);

    uint32_t modeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surf, &modeCount, nullptr);
    std::vector<VkPresentModeKHR> modes(modeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(pd, surf, &modeCount, modes.data());

    VkPresentModeKHR selectedPresentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (auto m : modes) {
        if (m == presentMode_) {
            selectedPresentMode = m;
            break;
        }
    }

    LOG_INFO("Tryb prezentacji swapchaina: {}", 
             selectedPresentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE (VSync OFF)" :
             selectedPresentMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX (VSync OFF)" : "FIFO (VSync ON)");

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surf;
    ci.minImageCount = imgCount;
    ci.imageFormat = imageFormat_;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = extent_;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = selectedPresentMode;
    ci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(dev, &ci, nullptr, &swapchain_) != VK_SUCCESS)
        throw std::runtime_error("nie udało się utworzyć swapchaina");

    vkGetSwapchainImagesKHR(dev, swapchain_, &imgCount, nullptr);
    images_.resize(imgCount);
    vkGetSwapchainImagesKHR(dev, swapchain_, &imgCount, images_.data());
    if (outputColorSpace_ != OutputColorSpace::Sdr) applyHdrMetadata();
}

// Zapamiętuje jasności; swapchain HDR dostaje nowe metadane od razu (np. po przeniesieniu okna na inny ekran).
void VulkanSwapchain::setHdrLuminance(float peakNits, float paperWhiteNits) {
    peakNits_ = peakNits;
    paperWhiteNits_ = paperWhiteNits;
    if (swapchain_ != VK_NULL_HANDLE && outputColorSpace_ != OutputColorSpace::Sdr) applyHdrMetadata();
}

// Metadane HDR (jak w filmach HDR10): barwy podstawowe, jasność szczytowa i średnia - telewizor dopasowuje do nich
// własne mapowanie tonów. Bez nich ekran zgaduje (zwykle zakłada 1000 nitów). Opcjonalne (VK_EXT_hdr_metadata).
void VulkanSwapchain::applyHdrMetadata() {
    if (!context_->hdrMetadataEnabled()) return;
    auto setMetadata = reinterpret_cast<PFN_vkSetHdrMetadataEXT>(vkGetDeviceProcAddr(context_->device(), "vkSetHdrMetadataEXT"));
    if (!setMetadata) return;
    VkHdrMetadataEXT m{};
    m.sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT;
    // Barwy podstawowe BT.2020 (HDR10) albo BT.709/sRGB (scRGB) i biały D65 - współrzędne chromatyczności xy.
    if (outputColorSpace_ == OutputColorSpace::Hdr10) {
        m.displayPrimaryRed = {0.708f, 0.292f};
        m.displayPrimaryGreen = {0.170f, 0.797f};
        m.displayPrimaryBlue = {0.131f, 0.046f};
    } else {
        m.displayPrimaryRed = {0.640f, 0.330f};
        m.displayPrimaryGreen = {0.300f, 0.600f};
        m.displayPrimaryBlue = {0.150f, 0.060f};
    }
    m.whitePoint = {0.3127f, 0.3290f};
    // Jasność w nitach w obu trybach (scRGB: 1,0 = 80 nitów, biel 203 - tak opisuje go sterownik). Kompozytor
    // ściska obraz, którego szczyt przekracza możliwości ekranu - za niski szczyt w metadanych przygasza słońce.
    m.maxLuminance = peakNits_;
    m.minLuminance = 0.005f;
    m.maxContentLightLevel = peakNits_;
    m.maxFrameAverageLightLevel = paperWhiteNits_;
    setMetadata(context_->device(), 1, &swapchain_, &m);
}

// Widok koloru dla każdego obrazu swapchaina (obrazy należą do swapchaina - tworzymy tylko widoki).
void VulkanSwapchain::createImageViews() {
    imageViews_.reserve(images_.size());
    for (size_t i = 0; i < images_.size(); ++i) {
        VkImageViewCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ci.image = images_[i];
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format = imageFormat_;
        ci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ci.subresourceRange.levelCount = 1;
        ci.subresourceRange.layerCount = 1;
        imageViews_.emplace_back(context_, ci);
    }
}

// Bufor głębokości sceny dla każdego obrazu swapchaina, w rozmiarze sceny
// (SAMPLED - czytają go potem m.in. przebiegi przezroczystości i AO).
void VulkanSwapchain::createDepthResources() {
    VkPhysicalDevice pd = context_->physicalDevice();
    depthFormat_ = findDepthFormat(pd);
    sceneExtent_ = {scaledExtent(extent_.width, renderScale_), scaledExtent(extent_.height, renderScale_)};
    size_t n = images_.size();
    depthImages_.resize(n);
    depthImageViews_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        depthImages_[i] = VulkanImage::create2D(context_, sceneExtent_.width, sceneExtent_.height, 1, depthFormat_,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        depthImageViews_[i] = depthImages_[i].createView(VK_IMAGE_ASPECT_DEPTH_BIT);
        depthImages_[i].setName("głębokość ekranu");
    }
}


std::optional<uint32_t> VulkanSwapchain::acquireNextImage(VkSemaphore s) {
    uint32_t idx = 0;
    VkResult result = vkAcquireNextImageKHR(context_->device(), swapchain_, UINT64_MAX, s, VK_NULL_HANDLE, &idx);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        return std::nullopt;
    }
    // VK_SUBOPTIMAL_KHR: obraz JEST pozyskany, a semafor zostanie zasygnalizowany — trzeba
    // tę klatkę wyrenderować i zaprezentować. Przebudowa nastąpi po present().
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        throw std::runtime_error("nie udało się pobrać obrazu swapchaina (VkResult " + std::to_string(result) + ")");
    }
    return idx;
}

bool VulkanSwapchain::present(uint32_t idx, VkSemaphore s) {
    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &s;
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &idx;
    VkResult result = vkQueuePresentKHR(context_->presentQueue(), &pi);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        return false;
    }
    if (result != VK_SUCCESS) {
        throw std::runtime_error("nie udało się pokazać klatki na ekranie (VkResult " + std::to_string(result) + ")");
    }
    return true;
}

} // namespace engine3d
