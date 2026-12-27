#include "object/cloud_noise.h"

#include <algorithm>
#include <cmath>

#include "core/half_float.h"

namespace engine3d {

namespace {

// Mieszanie liczb całkowitych (PCG) - to samo co pcgHash w noise.slang.
uint32_t pcgHash(uint32_t v) {
    const uint32_t state = v * 747796405u + 2891336453u;
    const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// Liczba losowa węzła siatki (32 bity).
uint32_t latticeHash(uint32_t x, uint32_t y) { return pcgHash(x + pcgHash(y)); }

}  // namespace

std::vector<uint8_t> buildCloudLattice() {
    std::vector<uint8_t> values(size_t{kCloudLatticeSize} * kCloudLatticeSize);
    for (uint32_t y = 0; y < kCloudLatticeSize; ++y) {
        for (uint32_t x = 0; x < kCloudLatticeSize; ++x)
            values[size_t{y} * kCloudLatticeSize + x] = static_cast<uint8_t>(latticeHash(x, y) >> 24u);
    }
    return values;
}

std::vector<uint16_t> buildCloudCells() {
    constexpr float kSharpness = 6.0f;   // im więcej, tym bliżej zwykłego szumu komórkowego (ostre granice)
    constexpr uint32_t kCells = kCloudCellCount;
    struct Point { float x, y; };
    // Losowy punkt każdej komórki (przesunięcie 17 - druga, niezależna liczba, jak w smoothWorley2).
    std::vector<Point> points(size_t{kCells} * kCells);
    for (uint32_t y = 0; y < kCells; ++y) {
        for (uint32_t x = 0; x < kCells; ++x) {
            points[size_t{y} * kCells + x] = {static_cast<float>(latticeHash(x, y)) * 0x1p-32f,
                                              static_cast<float>(latticeHash(x + 17u, y + 17u)) * 0x1p-32f};
        }
    }
    std::vector<uint16_t> texels(size_t{kCloudCellSize} * kCloudCellSize);
    for (uint32_t ty = 0; ty < kCloudCellSize; ++ty) {
        for (uint32_t tx = 0; tx < kCloudCellSize; ++tx) {
            const int cellX = static_cast<int>(tx / kCloudTexelsPerCell), cellY = static_cast<int>(ty / kCloudTexelsPerCell);
            const float fx = (static_cast<float>(tx % kCloudTexelsPerCell) + 0.5f) / static_cast<float>(kCloudTexelsPerCell);
            const float fy = (static_cast<float>(ty % kCloudTexelsPerCell) + 0.5f) / static_cast<float>(kCloudTexelsPerCell);
            float sum = 0.0f;
            for (int oy = -1; oy <= 1; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                    // Komórki za brzegiem kafla to komórki z jego drugiej strony - dzięki temu kafel się powtarza bez szwu.
                    const uint32_t cx = static_cast<uint32_t>(cellX + ox + static_cast<int>(kCells)) % kCells;
                    const uint32_t cy = static_cast<uint32_t>(cellY + oy + static_cast<int>(kCells)) % kCells;
                    const Point& p = points[size_t{cy} * kCells + cx];
                    const float dx = static_cast<float>(ox) + p.x - fx, dy = static_cast<float>(oy) + p.y - fy;
                    sum += std::exp(-kSharpness * std::sqrt(dx * dx + dy * dy));
                }
            }
            texels[size_t{ty} * kCloudCellSize + tx] = floatToHalf(-std::log(std::max(sum, 1e-6f)) / kSharpness);
        }
    }
    return texels;
}

}  // namespace engine3d
