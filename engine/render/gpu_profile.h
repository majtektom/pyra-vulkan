#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine3d {

struct GpuTiming {
    std::string name;
    double milliseconds = 0.0;
    // Statystyki potoku (GpuProfiler::enableStatistics; tylko sekcje, które je mierzyły - hasStatistics).
    bool hasStatistics = false;
    double fragmentsPerPixel = 0.0;   // wywołania shadera pikseli / piksele ekranu: 1 = każdy piksel raz, 5 = overdraw x5
    uint64_t primitives = 0;          // trójkąty, które doszły do obcinania (po teselacji)
    uint64_t vertexInvocations = 0;   // wywołania shadera wierzchołków
    uint64_t computeInvocations = 0;  // wywołania shaderów compute (wątki)
};

// Ostatnia zakończona próbka GPU. Numer zgłoszenia pochodzi ze wspólnej osi timeline.
struct GpuProfileSnapshot {
    bool enabled = false;
    uint64_t completedSamples = 0;
    uint64_t submissionValue = 0;
    std::vector<GpuTiming> timings;
};

} // namespace engine3d
