#pragma once

/**
 * fog_of_war.h - tekstura widoczności mapy dla mgły wojny (nieodkryte / odkryte / widoczne), wydzielona z renderera.
 *
 * Gra podaje mapę widoczności (kSize x kSize bajtów) i prostokąt świata, który ona zakrywa. Każda klatka w locie ma
 * własny obraz: na początku klatki, gdy GPU już go nie czyta, CPU kopiuje do niego nowe dane wprost (Vulkan 1.4
 * hostImageCopy - bez bufora pośredniego i poleceń GPU). Dzięki temu nie ma wyścigu z klatką, która jeszcze czyta
 * poprzednią wersję. Obraz leży stale w układzie vk::hostCopyLayout() (dobrym i do kopiowania, i do odczytu).
 *
 * Shadery czytają go z tablicy bindless (shared/lighting/fog_of_war.slang); wpisy robi renderer_effects.cpp.
 */
#include "core/types.h"
#include "render/backend/vulkan_image.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;

// Prostokąt świata pod mapą widoczności i wygląd miejsc odkrytych, ale teraz niewidocznych.
struct FogOfWarArea {
    bool enabled = false;
    float originX = 0.0f, originZ = 0.0f;   // narożnik obszaru
    float worldSize = 1.0f;                 // bok obszaru
    float exploredBrightness = 0.45f;       // 0 - czarne, 1 - jak widoczne
};

class FogOfWar {
public:
    static constexpr uint32_t kSize = 256;   // bok mapy widoczności

    FogOfWar() = default;
    FogOfWar(const FogOfWar&) = delete;
    FogOfWar& operator=(const FogOfWar&) = delete;

    // Obrazy (na start: wszystko widoczne) i sampler.
    void create(std::shared_ptr<VulkanContext> context);
    void destroy();

    void setArea(const FogOfWarArea& area);
    [[nodiscard]] const FogOfWarArea& area() const { return area_; }
    // Nowa mapa widoczności (kSize^2 bajtów, inny rozmiar jest pomijany); na GPU trafi na początku najbliższych klatek.
    void setVisibility(const std::vector<uint8_t>& visibility);
    // Początek klatki `frame` (GPU skończyło jej poprzednie użycie): kopia nowych danych do jej obrazu.
    void uploadIfChanged(uint32_t frame);

    [[nodiscard]] VkImageView view(uint32_t frame) const { return frames_[frame].view; }
    [[nodiscard]] VkSampler sampler() const { return sampler_.handle(); }

private:
    struct Frame {
        VulkanImage image;
        VkImageView view = VK_NULL_HANDLE;
        uint64_t version = 0;   // wersja danych, którą obraz już zawiera
    };
    void upload(Frame& frame);

    std::shared_ptr<VulkanContext> context_;
    std::array<Frame, kFramesInFlight> frames_;
    VulkanSampler sampler_;
    std::vector<uint8_t> data_ = std::vector<uint8_t>(kSize * kSize, 255);
    uint64_t version_ = 1;      // rośnie przy każdej nowej mapie widoczności
    FogOfWarArea area_;
};

}  // namespace engine3d
