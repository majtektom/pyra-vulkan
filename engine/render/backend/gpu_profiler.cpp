#include "render/backend/gpu_profiler.h"
#include "core/logger.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace engine3d::vk {

bool GpuProfiler::requested(const char* gpuEnvironment, const char* cpuEnvironment) {
    const char* value = gpuEnvironment ? gpuEnvironment : cpuEnvironment;
    return value && std::string_view(value) != "0";
}

double GpuProfiler::elapsedMilliseconds(uint64_t start, uint64_t end, float period, uint32_t validBits) {
    if (validBits == 0 || validBits > 64) return 0.0;
    const uint64_t mask = validBits == 64 ? UINT64_MAX : (uint64_t{1} << validBits) - 1;
    return static_cast<double>((end - start) & mask) * static_cast<double>(period) / 1e6;
}

GpuProfiler::GpuProfiler(VkDevice device, float timestampPeriod, uint32_t timestampValidBits, uint32_t slots, bool requested)
    : device_(device), period_(timestampPeriod), validBits_(timestampValidBits), frames_(slots) {
    if (!requested) return;
    if (validBits_ == 0 || validBits_ > 64 || !std::isfinite(period_) || period_ <= 0 || slots == 0) {
        LOG_WARN("[profil GPU] Kolejka nie obsługuje poprawnych timestamp queries — pomiary wyłączone");
        return;
    }
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = slots * kQueriesPerFrame;
    const VkResult result = vkCreateQueryPool(device_, &info, nullptr, &pool_);
    if (result != VK_SUCCESS) {
        pool_ = VK_NULL_HANDLE;
        LOG_WARN("[profil GPU] Nie udało się utworzyć query pool (VkResult={}) — pomiary wyłączone", static_cast<int>(result));
        return;
    }
    latest_.enabled = true;
    LOG_INFO("[profil GPU] Timestamp queries włączone ({} bitów, {} ns/tick)", validBits_, period_);
}

GpuProfiler::~GpuProfiler() {
    flushReport();
    if (pool_) vkDestroyQueryPool(device_, pool_, nullptr);
}

bool GpuProfiler::beginFrame(VkCommandBuffer cmd, uint32_t slot) {
    if (!enabled() || slot >= frames_.size()) return false;
    auto& frame = frames_[slot];
    if (frame.completionValue != 0) return false;
    frame.names.clear();
    frame.recording = true;
    vkCmdResetQueryPool(cmd, pool_, slot * kQueriesPerFrame, kQueriesPerFrame);
    return true;
}

uint32_t GpuProfiler::beginScope(VkCommandBuffer cmd, uint32_t slot, std::string_view name) {
    if (!enabled() || slot >= frames_.size() || !frames_[slot].recording) return kInvalidScope;
    auto& frame = frames_[slot];
    if (frame.names.size() >= kScopesPerFrame) {
        if (!warnedCapacity_) LOG_WARN("[profil GPU] Przekroczono limit {} sekcji na klatkę; dalsze sekcje pomijane", kScopesPerFrame);
        warnedCapacity_ = true;
        return kInvalidScope;
    }
    const uint32_t index = static_cast<uint32_t>(frame.names.size());
    frame.names.emplace_back(name);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, pool_, slot * kQueriesPerFrame + index * 2);
    return index;
}

void GpuProfiler::endScope(VkCommandBuffer cmd, uint32_t slot, uint32_t scope) {
    if (scope == kInvalidScope) return;
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool_, slot * kQueriesPerFrame + scope * 2 + 1);
}

GpuProfiler::Scope::Scope(GpuProfiler& profiler, VkCommandBuffer cmd, uint32_t slot, std::string_view name)
    : profiler_(profiler), cmd_(cmd), slot_(slot), index_(profiler.beginScope(cmd, slot, name)) {}
GpuProfiler::Scope::~Scope() { profiler_.endScope(cmd_, slot_, index_); }

void GpuProfiler::submitted(uint32_t slot, uint64_t completionValue) {
    if (!enabled() || slot >= frames_.size() || !frames_[slot].recording) return;
    auto& frame = frames_[slot];
    frame.recording = false;
    frame.completionValue = frame.names.empty() ? 0 : completionValue;
}

void GpuProfiler::accumulate(const GpuTiming& timing) {
    auto found = std::find_if(averages_.begin(), averages_.end(), [&](const Average& a) { return a.name == timing.name; });
    if (found == averages_.end()) {
        averages_.push_back({timing.name, timing.milliseconds, 1});
        return;
    }
    found->total += timing.milliseconds;
    ++found->samples;
}

void GpuProfiler::collect(uint64_t completedValue) {
    if (!enabled()) return;
    for (uint32_t slot = 0; slot < frames_.size(); ++slot) {
        auto& frame = frames_[slot];
        if (frame.completionValue == 0 || frame.completionValue > completedValue) continue;
        const uint32_t queries = static_cast<uint32_t>(frame.names.size()) * 2;
        // Każdy wpis zawiera timestamp i flagę dostępności, oba jako uint64_t.
        std::vector<uint64_t> results(queries * 2);
        const VkResult result = vkGetQueryPoolResults(device_, pool_, slot * kQueriesPerFrame, queries,
            results.size() * sizeof(uint64_t), results.data(), 2 * sizeof(uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (result == VK_NOT_READY) continue;
        if (result != VK_SUCCESS) {
            LOG_WARN("[profil GPU] Odczyt timestamp queries nie powiódł się (VkResult={}) — pomiary wyłączone", static_cast<int>(result));
            latest_.enabled = false;
            return;
        }
        bool available = true;
        for (uint32_t query = 0; query < queries; ++query) available = available && results[query * 2 + 1] != 0;
        if (!available) continue;
        std::vector<GpuTiming> timings;
        timings.reserve(frame.names.size());
        for (uint32_t scope = 0; scope < frame.names.size(); ++scope) {
            GpuTiming timing{frame.names[scope], elapsedMilliseconds(results[scope * 4], results[scope * 4 + 2], period_, validBits_)};
            accumulate(timing);
            timings.push_back(std::move(timing));
        }
        ++latest_.completedSamples;
        if (frame.completionValue > latest_.submissionValue) {
            latest_.submissionValue = frame.completionValue;
            latest_.timings = std::move(timings);
        }
        frame.completionValue = 0;
        ++windowSamples_;
    }
    if (std::chrono::steady_clock::now() - windowStart_ >= std::chrono::seconds(3)) flushReport();
}

void GpuProfiler::flushReport() {
    if (windowSamples_ == 0) return;
    std::string report = "próbki " + std::to_string(windowSamples_);
    char buffer[256];
    for (const auto& average : averages_) {
        std::snprintf(buffer, sizeof(buffer), " | %s %.3f ms (%llu)", average.name.c_str(),
            average.total / static_cast<double>(average.samples), static_cast<unsigned long long>(average.samples));
        report += buffer;
    }
    LOG_INFO("[profil GPU] {}", report);
    averages_.clear();
    windowSamples_ = 0;
    windowStart_ = std::chrono::steady_clock::now();
}

} // namespace engine3d::vk
