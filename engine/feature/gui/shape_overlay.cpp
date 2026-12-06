// Linie, trójkąty i koła 2D na nakładce - jeden dynamiczny bufor wierzchołków na klatkę.
#include "feature/gui/shape_overlay.h"

#include <algorithm>
#include <cmath>

#include "core/math.h"
#include "render/backend/vulkan_resources.h"
#include "render/pipeline_builder.h"
#include "render/renderer.h"

namespace engine3d {

ShapeOverlay::ShapeOverlay() = default;

// Niszczy potok kształtów 2D.
ShapeOverlay::~ShapeOverlay() {
    if (!renderer_) return;
    if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(renderer_->device(), pipeline_, nullptr);
    if (layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(renderer_->device(), layout_, nullptr);
}

// Potok kształtów 2D: trójkąty z kolorem w wierzchołkach, mieszanie alfa, bez głębokości.
void ShapeOverlay::init(Renderer* renderer) {
    renderer_ = renderer;
    const VkDevice device = renderer->device();
    const vk::ShaderModule vert(device, "bin/assets/shaders/shape_overlay/shape_overlay.vert.spv");
    const vk::ShaderModule frag(device, "bin/assets/shaders/shape_overlay/shape_overlay.frag.spv");
    layout_ = vk::createPipelineLayout(device, {}, 0, 0, "shape_overlay");
    pipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .vertexInput(OverlayVertex::bindingDescription(), OverlayVertex::attributeDescriptions())
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(renderer->overlayColorFormat(), vk::BlendMode::Alpha)   // nakładka - po tonemapowaniu
        .depthFormat(renderer->depthFormat())
        .build(device, layout_, "shape_overlay");
}

void ShapeOverlay::begin(float screenW, float screenH) {
    w_ = std::max(1.0f, screenW);
    h_ = std::max(1.0f, screenH);
    vertices_.clear();
}

void ShapeOverlay::vertex(float x, float y, float across, float halfWidth, const Color& c) {
    OverlayVertex v{};
    v.pos[0] = x / w_ * 2.0f - 1.0f;
    v.pos[1] = y / h_ * 2.0f - 1.0f;
    v.pos[2] = 0.5f;
    v.texCoord[0] = across;
    v.texCoord[1] = halfWidth;
    std::copy(c.begin(), c.end(), v.color);
    vertices_.push_back(v);
}

void ShapeOverlay::line(float x0, float y0, float x1, float y1, float thickness, const Color& c) { line(x0, y0, x1, y1, thickness, c, c); }

// Linia jako czworokąt prostopadły do kierunku odcinka (normalna (-dy, dx)), szerszy o 1 px - shader wygasza brzeg
// wg odległości od środka linii (wygładzone krawędzie bez MSAA).
void ShapeOverlay::line(float x0, float y0, float x1, float y1, float thickness, const Color& c0, const Color& c1) {
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f || !std::isfinite(len)) return;
    // Czworokąt szerszy o 1 piksel z każdej strony - brzeg zanika w shaderze (wygładzanie).
    const float half = thickness * 0.5f + 1.0f;
    const float nx = -dy / len * half, ny = dx / len * half;
    vertex(x0 + nx, y0 + ny, 1.0f, half, c0);
    vertex(x0 - nx, y0 - ny, -1.0f, half, c0);
    vertex(x1 + nx, y1 + ny, 1.0f, half, c1);
    vertex(x1 + nx, y1 + ny, 1.0f, half, c1);
    vertex(x0 - nx, y0 - ny, -1.0f, half, c0);
    vertex(x1 - nx, y1 - ny, -1.0f, half, c1);
}

void ShapeOverlay::triangle(const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c, const Color& color) {
    triangle(a, b, c, color, color, color);
}

// Trójkąt z kolorem w każdym wierzchołku (GPU interpoluje kolor - gradient).
void ShapeOverlay::triangle(const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c, const Color& ca,
                            const Color& cb, const Color& cc) {
    vertex(a[0], a[1], 0.0f, 0.0f, ca);
    vertex(b[0], b[1], 0.0f, 0.0f, cb);
    vertex(c[0], c[1], 0.0f, 0.0f, cc);
}

// Prostokąt = dwa trójkąty.
void ShapeOverlay::rect(float x, float y, float w, float h, const Color& c) {
    triangle({x, y}, {x + w, y}, {x + w, y + h}, c);
    triangle({x, y}, {x + w, y + h}, {x, y + h}, c);
}

// Koło = wachlarz trójkątów ze środka.
void ShapeOverlay::disk(float cx, float cy, float r, const Color& c, int segments) {
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segments);
        const float a1 = 2.0f * PI * static_cast<float>(i + 1) / static_cast<float>(segments);
        triangle({cx, cy}, {cx + r * std::cos(a0), cy + r * std::sin(a0)}, {cx + r * std::cos(a1), cy + r * std::sin(a1)}, c);
    }
}

void ShapeOverlay::circle(float cx, float cy, float r, float thickness, const Color& c, int segments) {
    arc(cx, cy, r, 0.0f, 2.0f * PI, thickness, c, segments);
}

// Łuk = seria krótkich linii po okręgu od kąta a0 do a1.
void ShapeOverlay::arc(float cx, float cy, float r, float a0, float a1, float thickness, const Color& c, int segments) {
    for (int i = 0; i < segments; ++i) {
        const float t0 = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segments);
        const float t1 = a0 + (a1 - a0) * static_cast<float>(i + 1) / static_cast<float>(segments);
        line(cx + r * std::cos(t0), cy + r * std::sin(t0), cx + r * std::cos(t1), cy + r * std::sin(t1), thickness, c);
    }
}

// Wysyła wierzchołki klatki do bufora jej slotu (powiększanego z zapasem 1,5x) i rysuje je jednym poleceniem.
void ShapeOverlay::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) {
    if (vertices_.empty()) return;
    const size_t slot = frameIndex % kFramesInFlight;
    if (capacity_[slot] < vertices_.size()) {
        capacity_[slot] = vertices_.size() * 3 / 2 + 1024;
        // Stary bufor tego slotu: GPU skończyło jego klatkę (renderer czeka na slot), więc można go zastąpić.
        buffers_[slot] = std::make_unique<VulkanBuffer>(renderer_->context(), capacity_[slot] * sizeof(OverlayVertex),
                                                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }
    buffers_[slot]->upload(vertices_.data(), vertices_.size() * sizeof(OverlayVertex));
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkBuffer buffer = buffers_[slot]->handle();
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &offset);
    vkCmdDraw(cmd, static_cast<uint32_t>(vertices_.size()), 1, 0, 0);
}

} // namespace engine3d
