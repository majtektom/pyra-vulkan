#pragma once

#include <vulkan/vulkan.h>
#include "render/render_types.h"
#include <string>
#include <memory>

namespace engine3d {

class Renderer;

// Jedna ściana sześciennej mapy otoczenia (IBL, renderer_ibl.cpp), do której niebo rysuje się zamiast na ekran.
// face - numer ściany w kolejności Vulkana (+X, -X, +Y, -Y, +Z, -Z); viewProj - macierz samego obrotu i rzutu 90 stopni
// (kierunek -> ściana, bez przesunięcia kamery); cameraPosition - skąd patrzymy (wysokość nad ziemią dla atmosfery).
// Kierunek piksela (st w -1..1) liczy cubeFaceDirection z engine/shaders/shared/math/cube_map.slang.
struct EnvironmentFace {
    uint32_t face = 0;
    Matrix4 viewProj{};
    Vec3 cameraPosition{};
};

/**
 * Interfejs dla dodatkowych cech renderowania (Skybox, Grid, UI itp.)
 * Pozwala na rozszerzanie potoku renderowania bez modyfikacji klasy Engine.
 */
class IRenderFeature {
public:
    virtual ~IRenderFeature() = default;

    virtual void init(Renderer* renderer) = 0;
    virtual void preRender(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const RenderView& /*view*/) {}
    // Po przebiegu cieni (mapy cieni tej klatki gotowe do odczytu, także w compute), przed G-Bufferem -
    // obliczenia, które czytają cienie (np. promienie słońca w mgle wolumetrycznej).
    virtual void afterShadows(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const RenderView& /*view*/) {}
    // Po G-Bufferze, przed oświetleniem - poza przebiegiem rysowania. G-Buffer tej klatki można czytać
    // (Renderer::bindGBufferDepth), więc dodatek może policzyć coś do własnego obrazu tylko tam, gdzie będzie to widać
    // (np. niebo w połowie rozdzielczości), i przeczytać go potem w render().
    virtual void beforeLighting(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const RenderView& /*view*/) {}
    // Wstępny zapis głębi w części 1 klatki (gdy bufor głębi jest jeszcze zapisywalny).
    // Efekty czytające głębię sceny do refrakcji muszą zachować w niej geometrię za powierzchnią.
    virtual void depthPrepass(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const RenderView& /*view*/) {}
    // Po oświetleniu i kopii sceny, przed częścią 2 (przezroczyste, ocean) - poza przebiegiem rysowania. Kopia koloru
    // sceny i głębokość tej klatki są już gotowe do odczytu, więc dodatek może tu narysować coś do własnego obrazu
    // (np. ocean liczy odbicia w połowie rozdzielczości, które potem czyta w render()).
    virtual void afterSceneCopy(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const RenderView& /*view*/) {}
    virtual void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) = 0;
    virtual bool isActive() const = 0;
    virtual const std::string& getName() const = 0;
    
    // Określa, kiedy feature ma być wywołany
    enum class Stage {
        BeforeOpaque,
        AfterOpaque,
        AfterTransparent,
        Overlay
    };
    virtual Stage getStage() const { return Stage::AfterOpaque; }
    // Czy feature czyta kopię koloru sceny (odbicia/załamania, np. ocean). Gdy żaden aktywny jej nie potrzebuje,
    // renderer pomija kopię obrazu ekranu (~8 MB na klatkę przy 1080p).
    virtual bool needsSceneColor() const { return false; }
    // Niebo do mapy otoczenia (odbicia IBL): feature, który umie narysować się w 6 kierunkach sześcianu, zwraca true.
    // Renderer co kilka klatek woła renderEnvironmentFace dla każdej ściany (wewnątrz przebiegu dynamic rendering
    // 128 x 128, format colorFormat(), z głębokością depthFormat(); viewport i scissor już ustawione).
    virtual bool drawsEnvironment() const { return false; }
    virtual void renderEnvironmentFace(VkCommandBuffer /*cmd*/, uint32_t /*frameIndex*/, const EnvironmentFace& /*face*/) {}
};

} // namespace engine3d
