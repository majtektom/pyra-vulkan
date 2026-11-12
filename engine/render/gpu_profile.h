#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine3d {

struct GpuTiming {
    std::string name;
    double milliseconds = 0.0;
};

// Ostatnia zakończona próbka GPU. Numer zgłoszenia pochodzi ze wspólnej osi timeline.
struct GpuProfileSnapshot {
    bool enabled = false;
    uint64_t completedSamples = 0;
    uint64_t submissionValue = 0;
    std::vector<GpuTiming> timings;
};

} // namespace engine3d
