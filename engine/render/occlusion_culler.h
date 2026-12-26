#pragma once

/**
 * occlusion_culler.h - pomijanie obiektów zasłoniętych przez inne (domy za wzgórzem), zanim trafią na GPU.
 * Sam test pudełka i jego granice opisuje hiz_occlusion.h; ta klasa dostarcza mu dane z GPU.
 *
 * Klatka N, po G-Bufferze: compute shader depth_tiles zapisuje najdalszą i najbliższą głębokość w kaflach 16 x 16 px
 * do bufora w pamięci CPU (jeden bufor na klatkę w locie). Klatka N+k: beginFrame bierze najnowszą UKOŃCZONĄ klatkę
 * (zwykle sprzed 1-3 klatek - nigdy nie czekamy na GPU), a occluded() mówi, które paczki można pominąć.
 * Skąd wiadomo, że klatka się skończyła: submitted() zapamiętuje jej wartość timeline, a GPU ją ogłasza po pracy.
 *
 * Z tych samych kafli korzysta ekstrakcja sceny (snapshot) - odrzuca całe komórki obiektów, zanim powstaną paczki.
 */
#include "core/types.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"
#include "render/hiz_occlusion.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;
struct RenderPacket;
struct RenderView;

class OcclusionCuller {
public:
    OcclusionCuller() = default;
    OcclusionCuller(const OcclusionCuller&) = delete;
    OcclusionCuller& operator=(const OcclusionCuller&) = delete;

    // Raz przy starcie: potok compute kafli; ENGINE_OCCLUSION=0 wyłącza test.
    void create(std::shared_ptr<VulkanContext> context);
    // Zwalnia bufory i potok (zamykanie, GPU bezczynne).
    void destroy();

    // Początek klatki: wybór kafli do testu i przesunięcie kamery od chwili, gdy je narysowano.
    void beginFrame(const Vec3& cameraPosition);
    // Czy paczka jest na pewno zasłonięta (po beginFrame; tylko odczyt - wolno wołać z wielu wątków).
    [[nodiscard]] bool occluded(const RenderPacket& packet) const;

    // Po G-Bufferze, gdy głębokość jest w układzie odczytu: kafle tej klatki do bufora slotu `frame`.
    void recordTiles(VkCommandBuffer cmd, uint32_t frame, VkImageView depthView, VkExtent2D screen, const RenderView& view);
    // Klatka slotu `frame` wysłana na GPU - kafle będą gotowe, gdy timeline osiągnie `timelineValue`.
    void submitted(uint32_t frame, uint64_t timelineValue) { slots_[frame].timelineValue = timelineValue; }

    // Kopia najnowszych gotowych kafli (frame.tiles wskazuje na `tiles`); false - jeszcze żadnych nie ma.
    bool snapshot(HiZFrame& frame, std::vector<float>& tiles) const;

private:
    // Kafle klatki w locie i kamera, z którą je narysowano.
    struct Slot {
        std::unique_ptr<VulkanBuffer> buffer;
        HiZFrame frame;              // frame.tiles - wskaźnik do zmapowanego bufora
        bool written = false;        // ta klatka zapisała kafle
        uint64_t timelineValue = 0;  // po tej wartości timeline kafle są gotowe
    };
    [[nodiscard]] const Slot* latestFinished() const;

    std::shared_ptr<VulkanContext> context_;
    std::array<Slot, kFramesInFlight> slots_;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VulkanSampler sampler_;
    bool enabled_ = true;

    // Dane testu bieżącej klatki (beginFrame).
    bool ready_ = false;            // jest z czym porównywać
    HiZFrame current_;
    std::vector<float> tiles_;      // kafle current_ w zwykłej pamięci (szybszy odczyt niż z bufora GPU)
    float cameraMove_ = 0.0f;       // przesunięcie kamery od klatki current_
};

}  // namespace engine3d
