#pragma once
#include <string>
#include <vector>
#include "render/render_pass.h"

namespace engine3d {

class OpaquePass : public IRenderPass {
public:
    OpaquePass();
    void execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                 VkDescriptorSet globalDescriptorSet) override;
    const std::string& getName() const override { return name_; }
private:
    std::string name_;
    std::vector<const RenderPacket*> sortedPackets_;   // pamięć między klatkami - bez alokacji co klatkę
};

class TransparentPass : public IRenderPass {
public:
    TransparentPass();
    void execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                 VkDescriptorSet globalDescriptorSet) override;
    const std::string& getName() const override { return name_; }
private:
    std::string name_;
    std::vector<const RenderPacket*> sortedPackets_;   // pamięć między klatkami - bez alokacji co klatkę
};

// Wstępny zapis głębokości dla przezroczystych materiałów z Material::depthPrepass
// (wykonywany przed TransparentPass, gdy bufor głębokości jest jeszcze zapisywalny).
class TransparentDepthPrepass : public IRenderPass {
public:
    TransparentDepthPrepass();
    void execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                 VkDescriptorSet globalDescriptorSet) override;
    const std::string& getName() const override { return name_; }
private:
    std::string name_;
};

} // namespace engine3d
