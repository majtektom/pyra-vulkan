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
        Scope(GpuProfiler& profiler, VkCommandBuffer cmd, uint32_t slot, std::string_view name);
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
    Scope scope(VkCommandBuffer cmd, uint32_t slot, std::string_view name) { return Scope(*this, cmd, slot, name); }
    void submitted(uint32_t slot, uint64_t completionValue);
    // completedValue pochodzi z timeline. Nigdy nie używa WAIT_BIT ani nie czeka na GPU.
    void collect(uint64_t completedValue);
    void flushReport();

private:
    struct Frame {
        uint64_t completionValue = 0;
        bool recording = false;
        std::vector<std::string> names;
    };
    struct Average {
        std::string name;
        double total = 0.0;
        uint64_t samples = 0;
    };
    uint32_t beginScope(VkCommandBuffer cmd, uint32_t slot, std::string_view name);
    void endScope(VkCommandBuffer cmd, uint32_t slot, uint32_t scope);
    void accumulate(const GpuTiming& timing);

    VkDevice device_;
    VkQueryPool pool_ = VK_NULL_HANDLE;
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
