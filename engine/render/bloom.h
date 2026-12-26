#pragma once

/**
 * bloom.h - poświata jasnych miejsc sceny HDR (słońce, odbicia w wodzie, lampy), wydzielona z renderera.
 *
 * Kroki w klatce (po scenie, przed przebiegiem końcowym), wszystkie w połowie rozdzielczości ekranu:
 *   1. Próg: ze sceny zostaje tylko to, co jaśniejsze od `threshold` (z miękkim przejściem `knee`).
 *   2. Rozmycie Gaussa na zmianę w poziomie i w pionie - dwa przebiegi po jednej osi dają ten sam wynik co jedno
 *      rozmycie kwadratem, a czytają wielokrotnie mniej pikseli.
 * Gotowy obraz (view) dodaje do sceny przebieg końcowy (renderer_tonemap.cpp) z siłą `intensity`.
 *
 * Klasa posiada swoje obrazy, sampler, potoki i ustawienia; o rendererze nie wie nic - scenę dostaje w record().
 */
#include "core/types.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vulkan/vulkan.h>

namespace engine3d {

class VulkanContext;

class Bloom {
public:
    Bloom() = default;
    Bloom(const Bloom&) = delete;
    Bloom& operator=(const Bloom&) = delete;

    // Raz przy starcie: ustawienia z ENGINE_BLOOM*, sampler, układy i potoki.
    void create(std::shared_ptr<VulkanContext> context);
    // Obrazy zależne od rozmiaru ekranu - przy starcie i po każdej zmianie okna.
    void createImages(VkExtent2D screen);
    void destroyImages();
    // Wszystko, co należy do klasy (zamykanie, GPU bezczynne).
    void destroy();

    // Nagrywa próg i rozmycia. sceneView - scena HDR w układzie SHADER_READ_ONLY; exposure - ekspozycja przebiegu
    // końcowego (próg liczy się na jasnościach po ekspozycji). Wyłączony bloom ustawia tylko poprawny układ obrazu.
    void record(VkCommandBuffer cmd, uint32_t frame, VkImageView sceneView, float exposure);

    void setEnabled(bool enabled);   // ENGINE_BLOOM wygrywa z grą
    // Pozwolenie z poziomu jakości (graphics_quality.h) - osobne od wyboru gry, więc powrót na wyższy poziom go nie gubi.
    void setAllowed(bool allowed) { allowed_ = allowed; }
    [[nodiscard]] bool enabled() const { return enabled_ && allowed_; }
    // Ile poświaty dodać do sceny: 0, gdy bloom jest wyłączony.
    [[nodiscard]] float strength() const { return enabled() ? intensity_ : 0.0f; }

    // Wynik klatki (SHADER_READ_ONLY po record) i sampler do jego odczytu.
    [[nodiscard]] VkImageView view(uint32_t frame) const { return frames_[frame].views[0]; }
    [[nodiscard]] VkSampler sampler() const { return sampler_.handle(); }

private:
    struct Push;
    // Dwa obrazy klatki w locie: [0] - jasne miejsca, potem wynik; [1] - pośredni między rozmyciem H i V.
    struct Frame {
        std::array<VulkanImage, 2> images;
        std::array<VkImageView, 2> views{};
    };
    void drawPass(VkCommandBuffer cmd, VkPipeline pipeline, VkImageView target, VkImageView source, const Push& push) const;

    std::shared_ptr<VulkanContext> context_;
    std::array<Frame, kFramesInFlight> frames_;
    VkExtent2D size_{};
    VulkanSampler sampler_;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline prefilterPipeline_ = VK_NULL_HANDLE;
    VkPipeline blurPipeline_ = VK_NULL_HANDLE;

    bool allowed_ = true;
    bool enabled_ = true;       // ENGINE_BLOOM=0 wyłącza
    float threshold_ = 1.0f;    // jasność, od której zaczyna się poświata (1 = biel papieru), ENGINE_BLOOM_THRESHOLD
    float knee_ = 0.5f;         // miękkie przejście progu, ENGINE_BLOOM_KNEE
    float intensity_ = 0.35f;   // ile poświaty dodać do sceny, ENGINE_BLOOM_INTENSITY
};

}  // namespace engine3d
