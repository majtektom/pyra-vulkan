#pragma once
/**
 * shadow_quality.h - presety jakości cieni wspólne dla silnika i gier.
 *
 * Jakość zmienia liczbę kaskad słońca, liczbę świateł lokalnych z cieniem
 * i liczbę próbek PCF. Rozdzielczość mapy cieni pozostaje stała (2048²),
 * żeby zmiana presetu działała natychmiast, bez przebudowy zasobów GPU.
 */
#include <cstdint>

namespace engine3d {

enum class ShadowQuality : uint8_t {
    Off = 0,      // brak cieni
    Low = 1,      // 2 kaskady, 1 światło lokalne, 1 próbka PCF
    Medium = 2,   // 3 kaskady, 2 światła lokalne, PCF 2x2
    High = 3,     // 4 kaskady, 4 światła lokalne, PCF 9 w bliskiej kaskadzie, 4 dalej (domyślne)
};

struct ShadowQualityPreset {
    uint32_t cascades = 4;
    uint32_t localLights = 4;
    uint32_t pcfLevel = 2;   // 0 = 1 próbka, 1 = 4 (namiot 3x3), 2 = 9 blisko / 4 dalej
};

// Ustawienia presetu: {kaskady słońca, światła lokalne z cieniem, poziom PCF}.
inline constexpr ShadowQualityPreset shadowQualityPreset(ShadowQuality q) {
    switch (q) {
    case ShadowQuality::Off: return {0, 0, 0};
    case ShadowQuality::Low: return {2, 1, 0};
    case ShadowQuality::Medium: return {3, 2, 1};
    case ShadowQuality::High: return {4, 4, 2};
    }
    return {4, 4, 2};
}

// Nazwa presetu do listy w oknie ustawień.
inline constexpr const char* shadowQualityName(ShadowQuality q) {
    switch (q) {
    case ShadowQuality::Off: return "Wyłączone";
    case ShadowQuality::Low: return "Niskie";
    case ShadowQuality::Medium: return "Średnie";
    case ShadowQuality::High: return "Wysokie";
    }
    return "Wysokie";
}

} // namespace engine3d
