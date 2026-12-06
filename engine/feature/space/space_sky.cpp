// Niebo kosmosu i atmosfery planet: pełnoekranowe przebiegi z własnymi shaderami.
#include "feature/space/space_sky.h"

#include <algorithm>

#include "render/pipeline_builder.h"
#include "render/renderer.h"

namespace engine3d {

// Niszczy potok i jego układ.
FullscreenFeature::~FullscreenFeature() {
    if (!renderer_) return;
    if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(renderer_->device(), pipeline_, nullptr);
    if (layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(renderer_->device(), layout_, nullptr);
}

// Potok "trójkąt na cały ekran" z shaderów space/<nazwa>: bez bufora wierzchołków (wierzchołki z SV_VertexID),
// dane z push constants; premultiplied - mieszanie z kolorem już przemnożonym przez alfę (atmosfera nad sceną).
void FullscreenFeature::createPipeline(Renderer* renderer, uint32_t pushSize, bool premultiplied) {
    renderer_ = renderer;
    const VkDevice device = renderer->device();
    const std::string dir = "bin/assets/shaders/space/" + shader_;
    const vk::ShaderModule vert(device, dir + ".vert.spv");
    const vk::ShaderModule frag(device, dir + ".frag.spv");
    layout_ = vk::createPipelineLayout(device, {renderer->descriptorSetLayout()}, pushSize, VK_SHADER_STAGE_FRAGMENT_BIT, shader_);
    pipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(renderer->colorFormat(), premultiplied ? vk::BlendMode::Premultiplied : vk::BlendMode::Opaque)
        .depthFormat(renderer->depthFormat())
        .build(device, layout_, shader_);
}

// Rysuje jeden trójkąt zakrywający ekran - shader liczy kolor każdego piksela (gwiazdy, atmosfera).
void FullscreenFeature::draw(VkCommandBuffer cmd, uint32_t frameIndex, const void* push, uint32_t size) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkDescriptorSet set = renderer_->getTextureDescriptorSet("", frameIndex);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &set, 0, nullptr);
    vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, size, push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

// --- Gwiazdy i słońce ---

void SpaceSkyFeature::init(Renderer* renderer) { createPipeline(renderer, sizeof(Push), false); }

// Kierunek do słońca, jego promień kątowy (wielkość tarczy) i jasność.
void SpaceSkyFeature::setSun(const Vec3& d, float angularRadius, float brightness) {
    push_.sun[0] = d.x;
    push_.sun[1] = d.y;
    push_.sun[2] = d.z;
    push_.sun[3] = angularRadius;
    push_.params[1] = brightness;
}

void SpaceSkyFeature::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) { draw(cmd, frameIndex, &push_, sizeof(push_)); }

// --- Atmosfery ---

void AtmosphereFeature::init(Renderer* renderer) { createPipeline(renderer, sizeof(Push), true); }

// Kierunek do słońca i jego natężenie dla rozpraszania w atmosferze.
void AtmosphereFeature::setSun(const Vec3& d, float intensity) {
    push_.sun[0] = d.x;
    push_.sun[1] = d.y;
    push_.sun[2] = d.z;
    push_.sun[3] = intensity;
}

void AtmosphereFeature::setPlanets(const std::vector<AtmospherePlanet>& planets) {
    for (int i = 0; i < kMaxPlanets; ++i) {
        push_.rayleigh[i][3] = 0.0f;
        if (i >= static_cast<int>(planets.size())) continue;
        const AtmospherePlanet& p = planets[static_cast<size_t>(i)];
        const float planet[4] = {p.center.x, p.center.y, p.center.z, p.radius};
        const float shape[4] = {p.height, p.scaleHeight, p.mie, p.mieG};
        const float ray[4] = {p.rayleigh.x, p.rayleigh.y, p.rayleigh.z, p.height > 0.0f ? 1.0f : 0.0f};
        std::copy(planet, planet + 4, push_.planet[i]);
        std::copy(shape, shape + 4, push_.shape[i]);
        std::copy(ray, ray + 4, push_.rayleigh[i]);
    }
}

void AtmosphereFeature::setScaleZones(float nearEnd, float zone1End, float mul1, float zone2End, float mul2) {
    push_.misc[1] = nearEnd;
    push_.zones[0] = zone1End;
    push_.zones[1] = mul1;
    push_.zones[2] = zone2End;
    push_.zones[3] = mul2;
}

// Atmosfera planet nad sceną: z głębokości sceny shader wie, gdzie promień kończy się na powierzchni.
void AtmosphereFeature::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) {
    push_.misc[0] = static_cast<float>(renderer_->getTextureIndex("ocean_scene_depth"));
    draw(cmd, frameIndex, &push_, sizeof(push_));
}

} // namespace engine3d
