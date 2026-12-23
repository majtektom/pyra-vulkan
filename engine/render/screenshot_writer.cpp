#include "render/screenshot_writer.h"

#include "core/env.h"
#include "core/logger.h"
#include "platform/image_loader.h"
#include "render/backend/vulkan_context.h"
#include "render/vulkan_util.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace engine3d {

namespace {

// Liczba zmiennoprzecinkowa połówkowej precyzji (16 bit: znak, 5 bitów wykładnika, 10 bitów mantysy) -> float.
float halfToFloat(uint16_t h) {
    const uint32_t sign = (h >> 15) & 1u, exponent = (h >> 10) & 31u, mantissa = h & 1023u;
    float v;
    if (exponent == 0) v = std::ldexp(static_cast<float>(mantissa), -24);              // liczby bardzo małe
    else if (exponent == 31) v = mantissa ? 0.0f : 65504.0f;                          // nieskończoność/NaN - obcięte
    else v = std::ldexp(static_cast<float>(mantissa + 1024u), static_cast<int>(exponent) - 25);
    return sign ? -v : v;
}

// Kolor liniowy 0..1 -> bajt sRGB (krzywa jak w swapchainie *_SRGB), wartości spoza zakresu obcięte.
uint8_t linearToSrgb8(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    const float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(s * 255.0f + 0.5f);
}

// Odwrotność krzywej PQ (HDR10): wartość 0..1 -> jasność względna 0..1 (1 = 10 000 nitów).
float decodePq(float e) {
    const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
    const float p = std::pow(std::max(e, 0.0f), 1.0f / m2);
    return std::pow(std::max(p - c1, 0.0f) / (c2 - c3 * p), 1.0f / m1);
}

// scRGB (4 liczby po 16 bitów): liniowy, 1,0 = 80 nitów -> dzielimy przez biel papieru.
void convertScRgb(const uint8_t* src, size_t pixelCount, float paperWhiteNits, uint8_t* out) {
    const float scale = 80.0f / paperWhiteNits;
    for (size_t i = 0; i < pixelCount; ++i) {
        uint16_t h[4];
        std::memcpy(h, src + i * 8, sizeof(h));
        for (int c = 0; c < 3; ++c) out[i * 4 + c] = linearToSrgb8(halfToFloat(h[c]) * scale);
        out[i * 4 + 3] = 255;
    }
}

// HDR10 (po 10 bitów na kolor): PQ -> nity -> względem bieli papieru, barwy BT.2020 -> sRGB/BT.709 (odwrotna macierz
// z tonemap.slang). redLow - czerwony w najniższych bitach (A2B10G10R10).
void convertHdr10(const uint8_t* src, size_t pixelCount, float paperWhiteNits, bool redLow, uint8_t* out) {
    const float m[3][3] = {{1.6605f, -0.5876f, -0.0728f}, {-0.1246f, 1.1329f, -0.0083f}, {-0.0182f, -0.1006f, 1.1187f}};
    const float scale = 10000.0f / paperWhiteNits;
    for (size_t i = 0; i < pixelCount; ++i) {
        uint32_t v;
        std::memcpy(&v, src + i * 4, sizeof(v));
        const float lo = decodePq(static_cast<float>(v & 1023u) / 1023.0f) * scale;
        const float g = decodePq(static_cast<float>((v >> 10) & 1023u) / 1023.0f) * scale;
        const float hi = decodePq(static_cast<float>((v >> 20) & 1023u) / 1023.0f) * scale;
        const float rgb2020[3] = {redLow ? lo : hi, g, redLow ? hi : lo};
        for (int c = 0; c < 3; ++c)
            out[i * 4 + c] = linearToSrgb8(m[c][0] * rgb2020[0] + m[c][1] * rgb2020[1] + m[c][2] * rgb2020[2]);
        out[i * 4 + 3] = 255;
    }
}

// Zwykły ekran (po 8 bitów na kolor, już w sRGB): tylko kolejność kanałów.
void convertSdr(const uint8_t* src, size_t pixelCount, bool bgra, uint8_t* out) {
    for (size_t i = 0; i < pixelCount * 4; i += 4) {
        out[i + 0] = src[i + (bgra ? 2 : 0)];
        out[i + 1] = src[i + 1];
        out[i + 2] = src[i + (bgra ? 0 : 2)];
        out[i + 3] = 255;
    }
}

}  // namespace

void ScreenshotWriter::create(std::shared_ptr<VulkanContext> context) {
    context_ = std::move(context);
    path_ = env::string("ENGINE_SCREENSHOT").value_or("");
    timeSeconds_ = env::number("ENGINE_SCREENSHOT_TIME").value_or(timeSeconds_);
    startTicks_ = SDL_GetTicks();
}

bool ScreenshotWriter::due() const {
    if (path_.empty() || done_ || buffer_) return false;
    return static_cast<double>(SDL_GetTicks() - startTicks_) / 1000.0 >= timeSeconds_;
}

// Zapamiętuje rozmiar i format razem z buforem - save czyta piksele dokładnie tak, jak je tu skopiowano.
void ScreenshotWriter::recordCopy(VkCommandBuffer cmd, VkImage image, VkExtent2D size, VkFormat format) {
    size_ = size;
    format_ = format;
    const VkDeviceSize bytesPerPixel = format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;   // scRGB: 4 x 16 bitów
    buffer_ = std::make_unique<VulkanBuffer>(context_, VkDeviceSize{size.width} * size.height * bytesPerPixel,
                                             VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                 VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    vk::imageBarrier(cmd, {.image = image,
                           .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT});
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {size.width, size.height, 1};
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer_->handle(), 1, &region);
    vk::imageBarrier(cmd, {.image = image,
                           .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_NONE});
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                      VK_ACCESS_2_HOST_READ_BIT);
}

// Obraz HDR (scRGB, HDR10) zamieniamy na zwykły sRGB: biel papieru = biel PNG, jaśniejsze miejsca są obcinane
// (PNG nie ma jasności > 1).
void ScreenshotWriter::save(uint64_t timelineValue, float paperWhiteNits) {
    done_ = true;
    context_->graphicsTimeline().wait(timelineValue);
    const size_t pixelCount = size_t{size_.width} * size_.height;
    ImageRgba img;
    img.width = size_.width;
    img.height = size_.height;
    img.pixels.resize(pixelCount * 4);
    const auto* src = static_cast<const uint8_t*>(buffer_->map());
    switch (format_) {
        case VK_FORMAT_R16G16B16A16_SFLOAT:
            convertScRgb(src, pixelCount, paperWhiteNits, img.pixels.data());
            break;
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
            convertHdr10(src, pixelCount, paperWhiteNits, format_ == VK_FORMAT_A2B10G10R10_UNORM_PACK32, img.pixels.data());
            break;
        default:
            convertSdr(src, pixelCount, format_ == VK_FORMAT_B8G8R8A8_SRGB || format_ == VK_FORMAT_B8G8R8A8_UNORM,
                       img.pixels.data());
            break;
    }
    if (saveImageRgbaPng(path_, img)) LOG_INFO("Zrzut ekranu zapisany: {} ({}x{})", path_, size_.width, size_.height);
    else LOG_ERROR("Nie udało się zapisać zrzutu ekranu: {}", path_);
    buffer_.reset();
}

}  // namespace engine3d
