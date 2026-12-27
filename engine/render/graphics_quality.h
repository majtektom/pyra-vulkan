#pragma once
/**
 * graphics_quality.h - poziomy jakości grafiki: jedno ustawienie, z którego każdy efekt bierze swoją dokładność.
 *
 * Wysoka to pełny obraz. Średnia i Niska oszczędzają tam, gdzie słaba karta traci najwięcej czasu, a oko najmniej
 * widzi: liczba pikseli sceny, chmury, mgła, gęstość siatek. Efekty (niebo, mgła, ocean, teren, LOD) co klatkę
 * czytają Renderer::qualityPreset(), więc zmiana działa od razu, także dla dodatków utworzonych później.
 *
 *   renderer->setGraphicsQuality(GraphicsQuality::Low);          // cały poziom (razem z cieniami)
 *   auto q = renderer->qualityPreset();                          // albo własna mieszanka
 *   q.renderScale = 0.8f;
 *   renderer->setQualityPreset(q);
 *
 * Bez Vulkana - testy: tests/graphics_quality_tests.cpp.
 */
#include <cstdint>

#include "render/shadow_quality.h"

namespace engine3d {

enum class GraphicsQuality : uint8_t { Low = 0, Medium = 1, High = 2 };

struct GraphicsQualityPreset {
    float renderScale = 1.0f;            // bok obrazu sceny względem ekranu (0,67 = 45% pikseli); GUI zawsze w pełnej
    ShadowQuality shadows = ShadowQuality::High;
    bool ambientOcclusion = true;        // GTAO (pozwolenie - gra może je i tak wyłączyć)
    bool bloom = true;                   // poświata (jw.)
    bool waterReflections = true;        // odbicia sceny w wodzie (SSR); bez nich woda odbija samo niebo
    uint32_t cloudDetail = 2;            // 2 - trzy przekroje i wszystkie kłęby, 1 - dwa, bez drobnych, 0 - jeden, sam kształt
    uint32_t fogGridDivisor = 2;         // siatka mgły wolumetrycznej: 320 / dzielnik kolumn, 180 / dzielnik wierszy
    float lodScale = 1.0f;               // mnożnik odległości poziomów szczegółów (mniej - rzadsze siatki bliżej kamery)
    float meshDetailPixels = 0.5f;       // dopuszczalny błąd uproszczonej siatki w pikselach (mesh_detail.h)
    float terrainTessellation = 1.0f;    // mnożnik poziomu teselacji terenu (0,5 - dwa razy dłuższe krawędzie)

    bool operator==(const GraphicsQualityPreset&) const = default;
};

// Najmniejsza i największa skala rozdzielczości sceny.
inline constexpr float kMinRenderScale = 0.5f;
inline constexpr float kMaxRenderScale = 1.0f;

// Ustawienia efektów danego poziomu. Wysoka = wartości domyślne struktury.
inline constexpr GraphicsQualityPreset graphicsQualityPreset(GraphicsQuality quality) {
    GraphicsQualityPreset p;
    if (quality == GraphicsQuality::Medium) {
        p.renderScale = 0.85f;
        p.shadows = ShadowQuality::Medium;
        p.cloudDetail = 1;
        p.fogGridDivisor = 3;
        p.lodScale = 0.8f;
        p.meshDetailPixels = 0.75f;
        p.terrainTessellation = 0.75f;
    } else if (quality == GraphicsQuality::Low) {
        p.renderScale = 0.67f;
        p.shadows = ShadowQuality::Low;
        p.ambientOcclusion = false;
        p.bloom = false;
        p.waterReflections = false;
        p.cloudDetail = 0;
        p.fogGridDivisor = 4;
        p.lodScale = 0.6f;
        p.meshDetailPixels = 1.0f;
        p.terrainTessellation = 0.6f;
    }
    return p;
}

// Poziom na pierwsze uruchomienie. dedicatedGpu - osobna karta graficzna; videoMemory - jej pamięć w bajtach.
// Układ zintegrowany dzieli z procesorem pamięć i pobór mocy, więc dostaje Niską; mała albo stara karta - Średnią.
inline constexpr GraphicsQuality recommendGraphicsQuality(bool dedicatedGpu, uint64_t videoMemory) {
    if (!dedicatedGpu) return GraphicsQuality::Low;
    constexpr uint64_t kSmallCard = 3500ull * 1024 * 1024;
    return videoMemory < kSmallCard ? GraphicsQuality::Medium : GraphicsQuality::High;
}

// Rozmiar obrazu sceny dla boku ekranu `full` (co najmniej 1 piksel).
inline constexpr uint32_t scaledExtent(uint32_t full, float scale) {
    const auto scaled = static_cast<uint32_t>(static_cast<float>(full) * scale + 0.5f);
    return scaled > 0 ? scaled : 1u;
}

// Nazwa poziomu do list wyboru.
inline constexpr const char* graphicsQualityName(GraphicsQuality quality) {
    switch (quality) {
    case GraphicsQuality::Low: return "Niska";
    case GraphicsQuality::Medium: return "Średnia";
    case GraphicsQuality::High: return "Wysoka";
    }
    return "Wysoka";
}

}  // namespace engine3d
