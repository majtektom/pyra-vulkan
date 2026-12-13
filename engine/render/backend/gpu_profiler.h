#pragma once

#include <chrono>
#include <string_view>
#include <vector>
#include <vulkan/vulkan.h>
#include "render/gpu_profile.h"

namespace engine3d::vk {

// Tylko główny wątek renderera. Właściciel kończy pracę GPU przed zniszczeniem puli.
class GpuProfiler {
public:
    static constexpr uint32_t kScopesPerFrame = 64;
    static constexpr uint32_t kQueriesPerFrame = kScopesPerFrame * 2;
    static constexpr uint32_t kInvalidScope = UINT32_MAX;

    class Scope {
    public:
        Scope(GpuProfiler& profiler, VkCommandBuffer cmd, uint32_t slot, std::string_view name, bool statistics);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    private:
        GpuProfiler& profiler_;
        VkCommandBuffer cmd_;
        uint32_t slot_;
        uint32_t index_;
    };

    GpuProfiler(VkDevice device, float timestampPeriod, uint32_t timestampValidBits, uint32_t slots, bool requested);
    ~GpuProfiler();
    GpuProfiler(const GpuProfiler&) = delete;
    GpuProfiler& operator=(const GpuProfiler&) = delete;

    static bool requested(const char* gpuEnvironment, const char* cpuEnvironment);
    static double elapsedMilliseconds(uint64_t start, uint64_t end, float period, uint32_t validBits);
    bool enabled() const { return latest_.enabled; }
    const GpuProfileSnapshot& latest() const { return latest_; }
    bool beginFrame(VkCommandBuffer cmd, uint32_t slot);
    // statistics = false: sekcja bez statystyk potoku (zewnętrzna "klatka" - zapytania tego typu nie mogą się
    // zagnieżdżać, a obejmowałaby wszystkie przebiegi).
    Scope scope(VkCommandBuffer cmd, uint32_t slot, std::string_view name, bool statistics = true) {
        return Scope(*this, cmd, slot, name, statistics);
    }
    // Statystyki potoku (pipeline statistics queries): ile razy wykonał się shader pikseli, wierzchołków, compute
    // i ile trójkątów przeszło przez przebieg. Wymaga funkcji pipelineStatisticsQuery urządzenia; bez niej - nic.
    void enableStatistics(bool supported);
    // Liczba pikseli ekranu (szerokość x wysokość) - do przeliczenia wywołań shadera pikseli na "overdraw".
    void setScreenPixels(uint64_t pixels) { screenPixels_ = pixels; }
    // false: bez raportu "[profil GPU]" w logu co 3 s (pomiar tylko dla panelu w grze - RenderDebugWindow).
    void setLogReport(bool enabled) { logReport_ = enabled; }
    void submitted(uint32_t slot, uint64_t completionValue);
    // completedValue pochodzi z timeline. Nigdy nie używa WAIT_BIT ani nie czeka na GPU.
    void collect(uint64_t completedValue);
    void flushReport();

private:
    struct Frame {
        uint64_t completionValue = 0;
        bool recording = false;
        bool statisticsActive = false;      // trwa zapytanie statystyk (nie wolno zacząć drugiego)
        std::vector<std::string> names;
        std::vector<uint8_t> statistics;    // 1 - sekcja ma zapytanie statystyk (ten sam numer co sekcja)
    };
    struct Average {
        std::string name;
        double total = 0.0;
        uint64_t samples = 0;
        double fragmentsPerPixel = 0.0;     // suma (średnia = / statisticsSamples)
        double primitives = 0.0;
        uint64_t statisticsSamples = 0;
    };
    uint32_t beginScope(VkCommandBuffer cmd, uint32_t slot, std::string_view name, bool statistics);
    void endScope(VkCommandBuffer cmd, uint32_t slot, uint32_t scope);
    void accumulate(const GpuTiming& timing);

    VkDevice device_;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    VkQueryPool statisticsPool_ = VK_NULL_HANDLE;   // zapytania statystyk potoku (jedno na sekcję)
    uint64_t screenPixels_ = 0;
    bool logReport_ = true;
    void readStatistics(uint32_t slot, uint32_t scope, GpuTiming& timing);
    float period_;
    uint32_t validBits_;
    std::vector<Frame> frames_;
    GpuProfileSnapshot latest_;
    std::vector<Average> averages_;
    uint64_t windowSamples_ = 0;
    bool warnedCapacity_ = false;
    std::chrono::steady_clock::time_point windowStart_ = std::chrono::steady_clock::now();
};

} // namespace engine3d::vk
