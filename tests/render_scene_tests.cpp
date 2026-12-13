// Testy list paczek klatki (render/render_pass.h, RenderScene): geometria do BVH śledzenia promieni nie może zależeć
// od cieni - obiekt bez cienia (castShadows = false), cienie wyłączone (klawisz K w 07) i obiekt poza kadrem mają
// być w BVH, a cząsteczki (bufor instancji) nie. Bez GPU - paczki z udawanymi uchwytami buforów.
#include "render/render_pass.h"

#include <cstdint>
#include <cstdio>
#include <vector>

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// Udawany uchwyt bufora Vulkan (RenderScene sprawdza tylko, czy nie jest pusty).
VkBuffer fakeBuffer(uintptr_t n) { return reinterpret_cast<VkBuffer>(n); }

// Paczka z geometrią: castShadows, poza kadrem (shadowOnly), bufor instancji (cząsteczki), materiał forward.
RenderPacket packet(bool castShadows, bool shadowOnly = false, bool instanced = false, bool forward = false) {
    RenderPacket p;
    p.vertexBuffer = fakeBuffer(1);
    p.indexBuffer = fakeBuffer(2);
    p.castShadows = castShadows;
    p.shadowOnly = shadowOnly;
    p.instanceBuffer = instanced ? fakeBuffer(3) : VK_NULL_HANDLE;
    p.forwardOpaquePass = forward;
    return p;
}

// Liczba paczek na liście cieni i liście BVH.
size_t shadowCount(const RenderScene& s) {
    std::vector<const RenderPacket*> out;
    s.gatherShadowPackets(out);
    return out.size();
}
// Ile paczek trafi do BVH śledzenia promieni (lista niezależna od cieni).
size_t rayTracingCount(const RenderScene& s) {
    std::vector<const RenderPacket*> out;
    s.gatherRayTracingPackets(out);
    return out.size();
}

// Cienie wyłączone, RT włączone: BVH ma całą geometrię nieprzezroczystą, lista cieni jest pusta.
void rayTracingWithoutShadows() {
    RenderScene s;
    s.setCollectShadows(false);
    s.setCollectRayTracing(true);
    s.addPacket(packet(true));
    s.addPacket(packet(false));
    check(shadowCount(s) == 0, "cienie wyłączone - lista cieni pusta");
    check(rayTracingCount(s) == 2, "cienie wyłączone - BVH ma obie paczki");
}

// Obiekt bez cienia: w BVH, nie w mapach cieni; poza kadrem zostaje tylko dla BVH.
void objectWithoutShadow() {
    RenderScene s;
    s.setCollectShadows(true);
    s.setCollectRayTracing(true);
    s.addPacket(packet(false));
    s.addPacket(packet(false, true));   // poza kadrem, bez cienia
    s.addPacket(packet(true, true));    // poza kadrem, z cieniem
    check(shadowCount(s) == 1, "bez cienia - tylko paczka z cieniem w mapach cieni");
    check(rayTracingCount(s) == 3, "bez cienia - wszystkie trzy w BVH (także poza kadrem)");
    check(s.getOpaquePackets().size() == 1, "poza kadrem - nie rysowane w G-Buffer");
}

// Bez RT paczka poza kadrem bez cienia jest odrzucana (jak dawniej - nic jej nie potrzebuje).
void withoutRayTracing() {
    RenderScene s;
    s.setCollectShadows(true);
    s.setCollectRayTracing(false);
    s.addPacket(packet(false, true));
    check(s.packetCount() == 0, "bez RT - paczka poza kadrem bez cienia odrzucona");
    check(rayTracingCount(s) == 0, "bez RT - lista BVH pusta");
}

// Cząsteczki i sprite'y (bufor instancji siatki) nie trafiają do BVH.
void particlesOutsideBvh() {
    RenderScene s;
    s.setCollectRayTracing(true);
    s.addPacket(packet(false, false, true));
    check(rayTracingCount(s) == 0, "cząsteczki - poza BVH");
}

// Licznik paczek forward w kadrze (renderer zostawia im atlas map cieni przy cieniach RT).
void forwardShadedCount() {
    RenderScene s;
    s.addPacket(packet(true));
    check(s.forwardShadedCount() == 0, "zwykła paczka - nie forward");
    s.addPacket(packet(true, false, false, true));
    s.addPacket(packet(true, true, false, true));   // poza kadrem - nie liczy się
    check(s.forwardShadedCount() == 1, "forward w kadrze - jedna paczka");
    s.clear();
    check(s.forwardShadedCount() == 0, "clear zeruje licznik forward");
}

}  // namespace

// Wszystkie testy po kolei; kod wyjścia = liczba błędów.
int main() {
    rayTracingWithoutShadows();
    objectWithoutShadow();
    withoutRayTracing();
    particlesOutsideBvh();
    forwardShadedCount();
    std::printf("render_scene_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures;
}
