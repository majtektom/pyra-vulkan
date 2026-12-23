#pragma once
/**
 * mesh_detail.h - wybór uproszczonej wersji siatki (core/mesh_simplify.h) po rozmiarze jej błędu na obrazie.
 *
 * Każdy poziom siatki wie, o ile odbiega od oryginału. Jeśli to mniej niż pół piksela tam, gdzie stoi obiekt, różnicy nie
 * widać - nie trzeba odległości ustawianych ręcznie ani płynnego przejścia. Liczy się "piksel" tego obrazu, do którego
 * rysujemy: w G-Bufferze to piksel ekranu, w cieniach teksel mapy cieni (w dalekiej kaskadzie ma on kilkadziesiąt cm,
 * więc postać o 100 000 trójkątów rzuca tam cień z kilku tysięcy).
 */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>

#include "core/math.h"
#include "render/render_types.h"

namespace engine3d {

// Fragment bufora indeksów do narysowania (vkCmdDrawIndexed: firstIndex, indexCount).
struct IndexRange {
    uint32_t first = 0;
    uint32_t count = 0;
    bool operator==(const IndexRange&) const = default;
};

// Bok piksela [jednostki świata] w najbliższym kamerze (światłu) miejscu pudełka; 0 - pudełko sięga za kamerę.
// Rzut ortogonalny (kaskada słońca) ma w = 1 wszędzie, w perspektywie piksel rośnie z odległością.
inline float pixelWorldSize(const Matrix4& viewProj, const Vec3& boundsMin, const Vec3& boundsMax, float width, float height) {
    const auto& m = viewProj.values;
    const Vec3 c = (boundsMin + boundsMax) * 0.5f, e = (boundsMax - boundsMin) * 0.5f;
    const float nearestW = m[3] * c.x + m[7] * c.y + m[11] * c.z + m[15] -
                           (std::abs(m[3]) * e.x + std::abs(m[7]) * e.y + std::abs(m[11]) * e.z);
    if (nearestW <= 0.0f) return 0.0f;
    const float sx = length(Vec3{m[0], m[4], m[8]}) * width, sy = length(Vec3{m[1], m[5], m[9]}) * height;
    const float scale = std::max(sx, sy);
    return scale > 0.0f ? 2.0f * nearestW / scale : 0.0f;
}

// Do czego posłuży siatka: sam kształt (cień pełnego obiektu) albo obraz z teksturą (ekran, cień z dziurami z alfy).
enum class DetailUse { Shape, Look };

// Wersja siatki do narysowania w widoku viewProj na obraz width x height: najprostsza o błędzie najwyżej maxPixels
// pikseli. Bez poziomów i przy maxPixels = 0 - cała siatka, tak jak dla obiektu sięgającego za kamerę (Shape - bez szwów).
inline IndexRange detailRange(const RenderPacket& packet, DetailUse use, float maxPixels, const Matrix4& viewProj, float width,
                              float height) {
    IndexRange range{0, packet.indexCount};
    const std::span<const MeshDetailLevel> levels =
        use == DetailUse::Shape ? std::span<const MeshDetailLevel>(packet.detail.shape).first(packet.detail.shapeCount)
                                : std::span<const MeshDetailLevel>(packet.detail.look).first(packet.detail.lookCount);
    if (levels.empty() || !packet.hasBounds || maxPixels <= 0.0f) return range;
    const float maxError = maxPixels * pixelWorldSize(viewProj, packet.boundsMin, packet.boundsMax, width, height);
    for (const MeshDetailLevel& level : levels) {
        if (level.error * packet.detailErrorScale > maxError) break;   // poziomy idą od najdokładniejszego
        range = {level.firstIndex, level.indexCount};
    }
    return range;
}

}  // namespace engine3d
