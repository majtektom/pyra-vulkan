#include <algorithm>
#include "render/packet_draw.h"
#include "render/standard_passes.h"

namespace engine3d {

TransparentPass::TransparentPass() : name_("TransparentPass") {}

// Rysuje paczki półprzezroczyste: wg priorytetu, a w nim od najdalszej (algorytm malarza - wyjaśnienie niżej).
void TransparentPass::execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                              VkDescriptorSet globalDescriptorSet) {
    const auto& packets = scene.getTransparentPackets();
    sortedPackets_.clear();
    sortedPackets_.reserve(packets.size());
    for (const auto& packet : packets) {
        sortedPackets_.push_back(&packet);
    }
    
    // Sortowanie obiektów przezroczystych:
    // 1. Najpierw według priorytetu renderowania (renderPriority).
    // 2. Następnie od tyłu do przodu (back-to-front / obiekty najdalsze rysowane jako pierwsze).
    // Sortujemy wskaźniki zamiast całych struktur RenderPacket, co zapobiega zbędnym kopiom i narzutom na ref-count shared_ptr.
     // Dlaczego sortujemy od tyłu do przodu?
    // Prawidłowe renderowanie półprzezroczystych powierzchni (Alpha Blending) wymaga algorytmu malarza (Painters Algorithm).
    // Aby poprawnie wymieszać kolor nowego piksela z tłem, obiekty leżące z tyłu muszą już być narysowane.
    // Gdybyśmy narysowali najpierw obiekt bliższy z włączonym testem głębokości, zablokowałby on (zasłonił) obiekty za nim, 
    // a wyłączenie testu głębokości spowodowałoby błędne nakładanie warstw.
    std::stable_sort(sortedPackets_.begin(), sortedPackets_.end(), [](const RenderPacket* a, const RenderPacket* b) {
        if (a->renderPriority != b->renderPriority) return a->renderPriority < b->renderPriority;
        return a->distanceToCamera > b->distanceToCamera;
    });

    // Rysowanie każdej półprzezroczystej paczki geometrii:
    DrawBindCache bound;
    for (const auto* packetPtr : sortedPackets_) {
        const auto& packet = *packetPtr;
        if (!packet.material || packet.vertexBuffer == VK_NULL_HANDLE) continue;

        drawRenderPacket(commandBuffer, packet, packet.material->getPipeline(), globalDescriptorSet, bound);
    }
}

TransparentDepthPrepass::TransparentDepthPrepass() : name_("TransparentDepthPrepass") {}

// Wstępny zapis głębokości dla przezroczystych obiektów z Material::depthPrepass (np. podgląd budowy, hologram).
// Wykonywany w części 1 klatki, gdy bufor głębokości jest jeszcze zapisywalny. Potok "tylko głębokość"
// (bez zapisu koloru) zostawia w buforze najbliższą powierzchnię obiektu; w TransparentPass test
// LESS_OR_EQUAL przepuszcza wtedy tylko tę powierzchnię - tylne i wewnętrzne ściany modelu nie
// nakładają się już warstwami (bez prepassu złożony model z alfą wygląda "brudno").
void TransparentDepthPrepass::execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                                      VkDescriptorSet globalDescriptorSet) {
    (void)currentFrame;
    DrawBindCache bound;
    for (const auto& packet : scene.getTransparentPackets()) {
        if (!packet.material || packet.vertexBuffer == VK_NULL_HANDLE) continue;
        const VulkanPipeline* depthOnly = packet.material->getDepthPrepassPipeline();
        if (!depthOnly || depthOnly->pipeline == VK_NULL_HANDLE) continue;
        drawRenderPacket(commandBuffer, packet, *depthOnly, globalDescriptorSet, bound);
    }
}

} // namespace engine3d
