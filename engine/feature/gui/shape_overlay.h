#pragma once
/**
 * shape_overlay.h - rysowanie 2D na nakładce: gładkie linie, trójkąty i koła w pikselach ekranu.
 *
 * GuiMgr rysuje tylko prostokąty, a addOverlayLine składa linię z małych kwadratów - dla mapy orbit (tysiące odcinków)
 * albo okrągłych przyrządów to za wolne i kanciaste. Tu każda linia to jeden czworokąt z wygładzonym brzegiem, wszystko
 * w jednym buforze i jednym poleceniu rysowania.
 *
 *   auto shapes = std::make_shared<ShapeOverlay>();
 *   renderer->addFeature(shapes);                       // PO GuiMgr - rysuje się wtedy POD oknami i napisami
 *   shapes->begin(screenW, screenH);                    // co klatkę
 *   shapes->line(x0, y0, x1, y1, 2.0f, kolor);
 */
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "core/types.h"
#include "render/overlay_vertex.h"
#include "render/render_feature.h"

namespace engine3d {

class VulkanBuffer;

class ShapeOverlay : public IRenderFeature {
public:
    using Color = std::array<float, 4>;

    ShapeOverlay();
    ~ShapeOverlay() override;

    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return pipeline_ != VK_NULL_HANDLE; }
    const std::string& getName() const override { return name_; }
    Stage getStage() const override { return Stage::Overlay; }

    // Początek klatki: czyści kształty, zapamiętuje rozmiar ekranu.
    void begin(float screenW, float screenH);
    void line(float x0, float y0, float x1, float y1, float thickness, const Color& color);
    void line(float x0, float y0, float x1, float y1, float thickness, const Color& c0, const Color& c1);
    void triangle(const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c, const Color& color);
    void triangle(const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c, const Color& ca,
                  const Color& cb, const Color& cc);
    void rect(float x, float y, float w, float h, const Color& color);
    void disk(float cx, float cy, float r, const Color& color, int segments = 48);
    void circle(float cx, float cy, float r, float thickness, const Color& color, int segments = 64);
    void arc(float cx, float cy, float r, float a0, float a1, float thickness, const Color& color, int segments = 32);
    [[nodiscard]] size_t vertexCount() const { return vertices_.size(); }

private:
    // across: -1..1 w poprzek linii (shader wygładza brzeg), halfWidth w pikselach; trójkąty mają across = 0.
    void vertex(float x, float y, float across, float halfWidth, const Color& c);

    std::string name_ = "ShapeOverlay";
    Renderer* renderer_ = nullptr;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    float w_ = 1.0f, h_ = 1.0f;
    std::vector<OverlayVertex> vertices_;
    std::array<std::unique_ptr<VulkanBuffer>, kFramesInFlight> buffers_;
    std::array<size_t, kFramesInFlight> capacity_{};
};

} // namespace engine3d
