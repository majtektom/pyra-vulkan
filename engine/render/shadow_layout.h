#pragma once

/**
 * shadow_layout.h - układ pamięci map cieni: jedna tablica tekstur głębokości kShadowMapSize x kShadowMapSize.
 *   warstwy 0..kShadowCascades-1 - kaskady słońca (tylko pierwsze światło kierunkowe),
 *   warstwa kLocalShadowLayer    - atlas 2 x 2 dla świateł lokalnych (reflektory, punktowe): każde ma ćwiartkę.
 * Razem 5 warstw (ok. 80 MB); osobne mapy dla każdego światła zajęłyby gigabajt.
 */
#include <cstdint>

namespace engine3d {

inline constexpr uint32_t kShadowMapSize = 2048;
inline constexpr uint32_t kShadowCascades = 4;
inline constexpr uint32_t kLocalShadowSlots = 4;
inline constexpr uint32_t kLocalShadowLayer = kShadowCascades;
inline constexpr uint32_t kShadowLayerCount = kShadowCascades + 1;
// Światło punktowe ma kostkę cieni: 6 widoków po 90 stopni w kafelkach 3 x 2 swojej ćwiartki atlasu
// (shader: shared/shadows/shadow_projection.slang).
inline constexpr uint32_t kPointShadowFaces = 6;

}  // namespace engine3d
