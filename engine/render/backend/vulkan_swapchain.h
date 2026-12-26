#pragma once

#include <vulkan/vulkan.h>
#include <vector>
#include <memory>
#include <optional>
#include "render/backend/vulkan_context.h"
#include "render/backend/vulkan_image.h"

namespace engine3d {

// Jak obraz swapchaina trafia na ekran: Sdr - zwykły sRGB (0..1), ScRgb - liniowy FP16 z barwami sRGB, gdzie
// 1,0 = 80 nitów (biel pulpitu = 203 nity, czyli 2,54), a wartości powyżej 1 są jaśniejsze (ekran HDR), Hdr10 - 10 bitów, barwy BT.2020, kodowanie PQ
// (jasność bezwzględna w nitach, jak telewizja HDR).
enum class OutputColorSpace { Sdr, ScRgb, Hdr10 };

/**
 * @brief Klasa zarządzająca łańcuchem wymiany (Swapchain) w interfejsie Vulkan.
 *
 * Łańcuch wymiany (Swapchain) to zbiór tekstur buforów ramki (Render Targets),
 * które są na zmianę zapisywane przez GPU i odczytywane przez monitor w celu
 * wyświetlenia płynnego obrazu bez efektu rwania (screen tearing).
 *
 * Klasa implementuje Double/Triple Buffering oraz zarządza powiązanymi buforami głębokości (Depth Buffers),
 * a także obsługuje zmianę rozdzielczości okna aplikacji (Swapchain Recreation).
 */
class VulkanSwapchain {
public:
    VulkanSwapchain(std::shared_ptr<VulkanContext> context, uint32_t width, uint32_t height,
                    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR, float renderScale = 1.0f);
    ~VulkanSwapchain();

    // Pobiera uchwyt do niskopoziomowego obiektu Swapchain.
    VkSwapchainKHR handle() const { return swapchain_; }
    
    // Zwraca aktualny rozmiar buforów ramki swapchaina.
    VkExtent2D extent() const { return extent_; }

    // Rozmiar obrazów sceny: ekran x skala rozdzielczości (graphics_quality.h). Głębokość ma ten rozmiar.
    VkExtent2D sceneExtent() const { return sceneExtent_; }
    // Nowa skala działa przy następnym recreate().
    void setRenderScale(float scale) { renderScale_ = scale; }
    
    // Zwraca widok obrazu (ImageView) koloru i głębokości o danym indeksie w buforze.
    VkImageView imageView(uint32_t index) const { return imageViews_[index].handle(); }
    VkImageView depthImageView(uint32_t index) const { return depthImageViews_[index]; }
    VkImage depthImage(uint32_t index) const { return depthImages_[index].handle(); }
    
    // Pobiera formaty tekstur koloru i głębokości.
    VkFormat imageFormat() const { return imageFormat_; }
    VkFormat depthFormat() const { return depthFormat_; }
    
    // Zwraca obrazy koloru wchodzące w skład swapchaina.
    const std::vector<VkImage>& images() const { return images_; }
    
    /**
     * @brief Pobiera indeks następnego dostępnego obrazu, na którym możemy rysować w bieżącej klatce.
     * @param signalSemaphore Semafor, który zostanie zasygnalizowany przez GPU, gdy obraz będzie gotowy do zapisu.
     * @return Indeks wolnego bufora; std::nullopt - swapchain nie pasuje już do okna (zmiana rozmiaru) i trzeba go
     *         odtworzyć. To zwykła sytuacja, więc nie wyjątek; wyjątek oznacza prawdziwy błąd (np. utratę karty).
     */
    std::optional<uint32_t> acquireNextImage(VkSemaphore signalSemaphore);
    
    /**
     * @brief Zgłasza narysowaną klatkę do prezentacji na ekranie (wysyła do monitora).
     * @param imageIndex Indeks bufora swapchaina do wyświetlenia.
     * @param waitSemaphore Semafor, na który prezentacja musi poczekać (GPU musi skończyć rysować).
     * @return Zwraca true w przypadku sukcesu lub false jeśli swapchain wymaga przebudowania. Inny błąd - wyjątek.
     */
    bool present(uint32_t imageIndex, VkSemaphore waitSemaphore);
 
    /**
     * @brief Przebudowuje swapchain (np. po zmianie rozmiaru okna lub trybu pełnoekranowego).
     */
    void recreate(uint32_t width, uint32_t height);
    
    // Wyjście HDR: prośba działa przy następnym recreate(); gdy ekran/sterownik nie ma przestrzeni barw HDR,
    // swapchain zostaje SDR. hdrSupported - czy powierzchnia okna zgłasza scRGB albo HDR10 (sprawdzane przy tworzeniu).
    void setHdrRequested(bool on) { hdrRequested_ = on; }
    bool hdrSupported() const { return hdrSupported_; }
    OutputColorSpace outputColorSpace() const { return outputColorSpace_; }
    // Jasność dla telewizora (VK_EXT_hdr_metadata): szczytowa i "biel papieru" w nitach; stosowana przy tworzeniu.
    // Działającemu swapchainowi HDR wysyła nowe metadane od razu.
    void setHdrLuminance(float peakNits, float paperWhiteNits);

    // Konfiguracja trybu prezentacji (np. Mailbox dla braku limitu FPS, FIFO dla V-Sync).
    void setPresentMode(VkPresentModeKHR mode) { presentMode_ = mode; }
    VkPresentModeKHR presentMode() const { return presentMode_; }
 
private:
    void createSwapchain(uint32_t width, uint32_t height);
    void createImageViews();
    void createDepthResources();
    void cleanup();
    void applyHdrMetadata();
 
    std::shared_ptr<VulkanContext> context_;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat imageFormat_;
    VkFormat depthFormat_;
    VkExtent2D extent_;
    VkExtent2D sceneExtent_{};
    float renderScale_ = 1.0f;
    VkPresentModeKHR presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    bool hdrRequested_ = false;
    bool hdrSupported_ = false;
    OutputColorSpace outputColorSpace_ = OutputColorSpace::Sdr;
    float peakNits_ = 1700.0f;
    float paperWhiteNits_ = 300.0f;
    std::vector<VkImage> images_;
    std::vector<VulkanImageView> imageViews_;
 
    // Zasoby bufora głębokości (Depth Buffer) potrzebnego do prawidłowego sprawdzania przesłaniania obiektów 3D:
    std::vector<VulkanImage> depthImages_;
    std::vector<VkImageView> depthImageViews_;
};

} // namespace engine3d
