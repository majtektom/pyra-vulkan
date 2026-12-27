#include "object/terrain/terrain_heightmap_generator.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include "core/noise.h"
#include "core/random.h"

namespace engine3d {

void TerrainHeightmapGenerator::generateFault(
    int size, int iterations, int maxDelta, int minDelta,
    int itersPerFilter, float filter,
    std::vector<float>& outHeightmap, int& outSize)
{
    outSize = size;
    outHeightmap.assign(size * size, 10.0f);
    if (size < 2) return;   // uskok wymaga dwóch różnych punktów

    for (int i = 0; i < iterations; ++i) {
        int dHeight = maxDelta - ((maxDelta - minDelta) * i) / iterations;
        int x1 = randomInt(0, size - 1), y1 = randomInt(0, size - 1), x2, y2;
        do { x2 = randomInt(0, size - 1); y2 = randomInt(0, size - 1); } while (x2 == x1 && y2 == y1);
        int dx1 = x2 - x1, dy1 = y2 - y1;

        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                if ((x - x1) * dy1 - dx1 * (y - y1) > 0)
                    outHeightmap[x + size * y] += (float)dHeight;

        if (itersPerFilter && (i % itersPerFilter) == 0) {
            auto filterBand = [&](float* band, int stride, int count, float f) {
                float v = band[0];
                for (int j = stride; j < count * stride; j += stride) {
                    band[j] = f * v + (1 - f) * band[j];
                    v = band[j];
                }
            };
            for (int r = 0; r < size; ++r) {
                filterBand(&outHeightmap[size * r], 1, size, filter);
                filterBand(&outHeightmap[size * r + size - 1], -1, size, filter);
                filterBand(&outHeightmap[r], size, size, filter);
                filterBand(&outHeightmap[size * (size - 1) + r], -size, size, filter);
            }
        }
    }

    float minV = outHeightmap[0], maxV = outHeightmap[0];
    for (auto h : outHeightmap) { if (h < minV) minV = h; if (h > maxV) maxV = h; }
    if (maxV > minV) {
        float dh = maxV - minV;
        for (auto& h : outHeightmap) h = ((h - minV) / dh) * 300.0f;
    }
}

void TerrainHeightmapGenerator::generatePlasma(
    int size, float roughness,
    std::vector<float>& outHeightmap, int& outSize)
{
    // Algorytm dzieli kwadrat na pół aż do jednego piksela, więc działa tylko na potęgach dwójki. Inny rozmiar liczymy
    // na najbliższej większej i wycinamy z niej róg.
    if (size > 0 && !std::has_single_bit(static_cast<unsigned>(size))) {
        std::vector<float> full;
        int fullSize = 0;
        generatePlasma(static_cast<int>(std::bit_ceil(static_cast<unsigned>(size))), roughness, full, fullSize);
        outSize = size;
        outHeightmap.resize(static_cast<size_t>(size) * size);
        for (int y = 0; y < size; ++y)
            std::copy_n(full.begin() + static_cast<std::ptrdiff_t>(y) * fullSize, size, outHeightmap.begin() + static_cast<std::ptrdiff_t>(y) * size);
        return;
    }
    outSize = size;
    outHeightmap.assign(size * size, 0.0f);

    int rectSize = size;
    float dh = (float)rectSize / 2.0f;
    float r = (float)pow(2.0, -roughness);

    while (rectSize > 0) {
        // Diamond step
        for (int i = 0; i < size; i += rectSize)
            for (int j = 0; j < size; j += rectSize) {
                int ni = (i + rectSize) % size;
                int nj = (j + rectSize) % size;
                int mi = i + rectSize / 2;
                int mj = j + rectSize / 2;
                outHeightmap[mi + mj * size] =
                    (outHeightmap[i + j * size] + outHeightmap[ni + j * size] +
                     outHeightmap[i + nj * size] + outHeightmap[ni + nj * size]) / 4
                    + randomFloat(-dh / 2, dh / 2) * r;
            }

        // Square step
        for (int i = 0; i < size; i += rectSize)
            for (int j = 0; j < size; j += rectSize) {
                int ni = (i + rectSize) % size;
                int nj = (j + rectSize) % size;
                int mi = i + rectSize / 2;
                int mj = j + rectSize / 2;
                int pmi = (i - rectSize / 2 + size) % size;
                int pmj = (j - rectSize / 2 + size) % size;
                outHeightmap[mi + j * size] =
                    (outHeightmap[i + j * size] + outHeightmap[ni + j * size] +
                     outHeightmap[mi + mj * size] + outHeightmap[mi + pmj * size]) / 4
                    + randomFloat(-dh / 2, dh / 2) * r;
                outHeightmap[i + mj * size] =
                    (outHeightmap[i + j * size] + outHeightmap[i + nj * size] +
                     outHeightmap[mi + mj * size] + outHeightmap[pmi + mj * size]) / 4
                    + randomFloat(-dh / 2, dh / 2) * r;
            }

        rectSize /= 2;
        dh *= (float)pow(2.0, -roughness);
    }
}

void TerrainHeightmapGenerator::generateNoise(int size, int seed, float features, float mountains,
                                              std::vector<float>& outHeightmap, int& outSize) {
    outSize = size;
    outHeightmap.assign(static_cast<size_t>(size) * size, 0.0f);
    float minV = 1e30f, maxV = -1e30f;
    for (int z = 0; z < size; ++z) {
        for (int x = 0; x < size; ++x) {
            // Punkt na płaszczyźnie y = stała (szum jest 3D - teren to jego "przekrój").
            const double u = static_cast<double>(x) / size * features, v = static_cast<double>(z) / size * features, y = 0.37;
            // Zniekształcenie dziedziny: przesunięcie o dwa inne szumy - kręte doliny zamiast okrągłych plam.
            const double wu = u + 0.35 * noise::fbm3(u, y, v, 1.0, 3, seed + 900);
            const double wv = v + 0.35 * noise::fbm3(u, y, v, 1.0, 3, seed + 911);
            const double hills = noise::fbm3(wu, y, wv, 1.0, 6, seed);
            // Góry tylko tam, gdzie wolny szum "pozwala" (pasma, a nie góry wszędzie).
            const double belt = std::clamp(noise::fbm3(u, y, v, 0.5, 3, seed + 77) * 2.5 + 0.5, 0.0, 1.0);
            const double ridges = noise::ridged3(wu, y, wv, 1.6, 5, seed + 300) * belt;
            const float h = static_cast<float>(hills * (1.0 - 0.5 * mountains) + ridges * mountains);
            outHeightmap[static_cast<size_t>(z) * size + x] = h;
            minV = std::min(minV, h);
            maxV = std::max(maxV, h);
        }
    }
    const float dh = std::max(1e-6f, maxV - minV);
    for (auto& h : outHeightmap) h = (h - minV) / dh * 300.0f;
}

void TerrainHeightmapGenerator::generateDeposition(
    int size, int jumps, int peakWalk,
    int minPart, int maxPart, float caldera,
    std::vector<float>& outHeightmap, int& outSize)
{
    outSize = size;
    outHeightmap.assign(size * size, 0.0f);

    for (int i = 0; i < jumps; ++i) {
        int px = randomInt(0, size - 1), pz = randomInt(0, size - 1);
        int particles = minPart + randomInt(0, maxPart - minPart);

        for (int j = 0; j < particles; ++j) {
            if (randomInt(0, 1)) px = (px + 1) % size; else px = (px - 1 + size) % size;
            if (randomInt(0, 1)) pz = (pz + 1) % size; else pz = (pz - 1 + size) % size;
            outHeightmap[px + pz * size] += 1.0f;

            for (int w = 0; w < peakWalk; ++w) {
                int nx = px, nz = pz;
                if (randomInt(0, 1)) nx = (nx + 1) % size; else nx = (nx - 1 + size) % size;
                if (randomInt(0, 1)) nz = (nz + 1) % size; else nz = (nz - 1 + size) % size;
                if (outHeightmap[nx + nz * size] < outHeightmap[px + pz * size]) {
                    px = nx; pz = nz;
                }
                outHeightmap[px + pz * size] += 1.0f;
            }
        }
    }

    float maxV = 0;
    for (auto h : outHeightmap) if (h > maxV) maxV = h;
    if (maxV > 0 && caldera > 0.0001f) {
        for (auto& h : outHeightmap) h = maxV - h;
        float v = maxV * caldera;
        for (auto& h : outHeightmap) if (h < v) h = v;
    }
}

} // namespace engine3d
