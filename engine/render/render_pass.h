#pragma once

#include <functional>
#include <vector>
#include "render/render_types.h"

namespace engine3d {

/**
 * Paczki geometrii jednej klatki, podzielone na listy przebiegów. Wypełnia ją RenderExtractionSystem (scalanie
 * buforów wątków wpisuje paczki od razu na właściwe listy), trzyma Scene (Scene::frameRenderScene), czyta renderer.
 * Cienie: zamiast kopiować każdą rzucającą cień paczkę do osobnej listy (kopia RenderPacket = ~400 B
 * i licznik shared_ptr materiału), zapamiętujemy, gdzie leży (lista + indeks). Gdy cienie są wyłączone
 * (setCollectShadows(false)), lista cieni w ogóle nie powstaje.
 * Śledzenie promieni ma OSOBNĄ listę odwołań (setCollectRayTracing): do BVH trafia geometria niezależnie od tego,
 * czy rzuca cień (castShadows) i czy cienie są włączone - promień odbicia czy oświetlenia ma widzieć każdą ścianę.
 */
class RenderScene {
public:
    void clear() {
        opaquePackets.clear();
        transparentPackets.clear();
        shadowOnlyPackets.clear();
        shadowRefs.clear();
        rayTracingRefs.clear();
        forwardShaded = 0;
    }

    void setCollectShadows(bool collect) { collectShadows = collect; }
    // Czy zbierać listę geometrii do BVH (renderer ma włączony któryś przebieg RT). Paczki "tylko cień" są wtedy
    // zachowywane także bez cienia - poza kadrem obiekt nadal odbija się i zasłania światło.
    void setCollectRayTracing(bool collect) { collectRayTracing = collect; }
    bool collectsRayTracing() const { return collectRayTracing; }

    // Rezerwacja pamięci przed dodaniem `total` paczek (zwykle prawie wszystkie są nieprzezroczyste).
    void reserve(size_t total) {
        opaquePackets.reserve(total);
        if (collectShadows) shadowRefs.reserve(total);
        if (collectRayTracing) rayTracingRefs.reserve(total);
    }

    // Rozdziela paczkę na listę: "tylko cień" (poza kadrem), przezroczyste albo nieprzezroczyste. Rzucających cień
    // zapisujemy jako odwołanie (lista + indeks), nie kopię - przebieg cieni zbierze je potem gatherShadowPackets.
    // Parametr && (a nie przez wartość): paczka (~400 B) jest przenoszona raz, prosto na listę.
    void addPacket(RenderPacket&& packet) {
        const bool hasGeometry = packet.vertexBuffer != VK_NULL_HANDLE;
        const bool castShadows = collectShadows && packet.castShadows && hasGeometry;
        const bool isTransparent = packet.material && packet.material->isTransparent();
        // BVH: cała geometria nieprzezroczysta (też bez cienia i poza kadrem); przezroczysta tylko rzucająca cień
        // (szyba bez cienia nie zasłania światła). Bez cząsteczek i sprite'ów (bufor instancji siatki - zwrócone do
        // kamery, w BVH nie mają sensu).
        const bool forRayTracing = collectRayTracing && hasGeometry && packet.instanceBuffer == VK_NULL_HANDLE &&
                                   (!isTransparent || packet.castShadows);
        if (packet.shadowOnly) {
            if (castShadows || forRayTracing) {
                const PacketRef ref{PacketList::ShadowOnly, static_cast<uint32_t>(shadowOnlyPackets.size())};
                if (castShadows) shadowRefs.push_back(ref);
                if (forRayTracing) rayTracingRefs.push_back(ref);
                shadowOnlyPackets.push_back(std::move(packet));
            }
            return;
        }
        if (hasGeometry && packet.instanceBuffer == VK_NULL_HANDLE && (isTransparent || packet.forwardOpaquePass))
            ++forwardShaded;
        auto& list = isTransparent ? transparentPackets : opaquePackets;
        const PacketRef ref{isTransparent ? PacketList::Transparent : PacketList::Opaque, static_cast<uint32_t>(list.size())};
        if (castShadows) shadowRefs.push_back(ref);
        if (forRayTracing) rayTracingRefs.push_back(ref);
        list.push_back(std::move(packet));
    }

    const std::vector<RenderPacket>& getOpaquePackets() const { return opaquePackets; }
    const std::vector<RenderPacket>& getTransparentPackets() const { return transparentPackets; }

    // Wszystkie paczki klatki (też "tylko cień") - np. do jednorazowego przygotowania wspólnych danych.
    template <typename F>
    void forEachPacket(F&& fn) const {
        for (const auto& p : opaquePackets) fn(p);
        for (const auto& p : transparentPackets) fn(p);
        for (const auto& p : shadowOnlyPackets) fn(p);
    }

    // To samo z prawem zmiany paczek (np. odległość od kamery w RenderFramePrepSystem) - fn dostaje całe listy,
    // więc może je dzielić między wątki. Nie zmieniać przynależności do list (castShadows, shadowOnly, materiał).
    template <typename F>
    void forEachList(F&& fn) {
        fn(opaquePackets);
        fn(transparentPackets);
        fn(shadowOnlyPackets);
    }

    // Ile paczek w kadrze cieniuje się forward (przezroczyste, materiały forward) - nie mają piksela w G-Bufferze,
    // więc cieni RT nie dostaną; renderer zostawia im wtedy mapy cieni świateł lokalnych (assignShadowSlots).
    size_t forwardShadedCount() const { return forwardShaded; }

    size_t packetCount() const { return opaquePackets.size() + transparentPackets.size() + shadowOnlyPackets.size(); }

    // Paczki rzucające cień - wskaźniki ważne do następnego clear()/addPacket (wołać po zebraniu paczek).
    size_t shadowPacketCount() const { return shadowRefs.size(); }
    // Wskaźniki na wszystkie paczki rzucające cień, w kolejności dodawania (lista odwołań shadowRefs wskazuje listę i indeks).
    void gatherShadowPackets(std::vector<const RenderPacket*>& out) const { gather(shadowRefs, out); }
    // Wskaźniki na geometrię do BVH śledzenia promieni (setCollectRayTracing) - jak gatherShadowPackets.
    void gatherRayTracingPackets(std::vector<const RenderPacket*>& out) const { gather(rayTracingRefs, out); }

private:
    enum class PacketList : uint8_t { Opaque, Transparent, ShadowOnly };
    // Położenie paczki: która lista i który indeks (zamiast kopii paczki).
    struct PacketRef {
        PacketList list;
        uint32_t index;
    };
    // Zamienia odwołania na wskaźniki do paczek w ich listach.
    void gather(const std::vector<PacketRef>& refs, std::vector<const RenderPacket*>& out) const {
        out.clear();
        out.reserve(refs.size());
        for (const PacketRef& r : refs) {
            const auto& list = r.list == PacketList::Opaque ? opaquePackets
                               : r.list == PacketList::Transparent ? transparentPackets : shadowOnlyPackets;
            out.push_back(&list[r.index]);
        }
    }
    std::vector<RenderPacket> opaquePackets;
    std::vector<RenderPacket> transparentPackets;
    std::vector<RenderPacket> shadowOnlyPackets;   // tylko cień (np. niewidoczny model rzucający cień)
    std::vector<PacketRef> shadowRefs;
    std::vector<PacketRef> rayTracingRefs;   // geometria BVH (setCollectRayTracing)
    bool collectShadows = true;
    bool collectRayTracing = false;
    size_t forwardShaded = 0;   // forwardShadedCount
};

class IRenderPass {
public:
    virtual ~IRenderPass() = default;
    virtual void execute(VkCommandBuffer commandBuffer, uint32_t currentFrame, const RenderScene& scene,
                         VkDescriptorSet globalDescriptorSet) = 0;
    virtual const std::string& getName() const = 0;
};

} // namespace engine3d
