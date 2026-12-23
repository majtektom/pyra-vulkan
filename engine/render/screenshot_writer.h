#pragma once

/**
 * screenshot_writer.h - zrzut gotowego obrazu ekranu do PNG, sterowany zmiennymi środowiskowymi:
 * ENGINE_SCREENSHOT=plik.png, ENGINE_SCREENSHOT_TIME=<s> (domyślnie 8 s od startu).
 *
 * Zrzut robi silnik, a nie program systemowy, bo wtedy nie zależy od tego, które okno jest aktywne. Kroki: w klatce
 * zrzutu obraz swapchaina kopiowany jest do bufora w pamięci CPU (recordCopy), a po wysłaniu klatki czekamy na jej
 * koniec i zapisujemy plik (save) - to jedyne miejsce, w którym CPU stoi, i zdarza się raz.
 */
#include "render/backend/vulkan_resources.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;

class ScreenshotWriter {
public:
    // Odczytuje ustawienia ze zmiennych; od tej chwili liczy się czas do zrzutu.
    void create(std::shared_ptr<VulkanContext> context);
    void destroy() { buffer_.reset(); }

    // Czy w tej klatce zrobić zrzut (podano plik, minął czas, jeszcze go nie było).
    [[nodiscard]] bool due() const;
    // Kopia gotowego obrazu do bufora. Obraz wchodzi i wychodzi w układzie COLOR_ATTACHMENT_OPTIMAL.
    void recordCopy(VkCommandBuffer cmd, VkImage image, VkExtent2D size, VkFormat format);
    // Czy klatka z kopią czeka na zapis do pliku.
    [[nodiscard]] bool pending() const { return buffer_ != nullptr; }
    // Czeka na koniec klatki (jej wartość timeline) i zapisuje PNG. paperWhiteNits - biel, z którą narysowano obraz HDR.
    void save(uint64_t timelineValue, float paperWhiteNits);

private:
    std::shared_ptr<VulkanContext> context_;
    std::string path_;                       // pusta - bez zrzutu
    double timeSeconds_ = 8.0;
    uint64_t startTicks_ = 0;
    bool done_ = false;
    std::unique_ptr<VulkanBuffer> buffer_;   // istnieje tylko między recordCopy a save
    VkExtent2D size_{};
    VkFormat format_ = VK_FORMAT_UNDEFINED;
};

}  // namespace engine3d
