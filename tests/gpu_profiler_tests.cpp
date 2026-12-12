#include "render/backend/gpu_profiler.h"
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

using engine3d::vk::GpuProfiler;
namespace {
uint32_t poolsCreated = 0, poolsDestroyed = 0, resets = 0, reads = 0;
VkResult queryStatus = VK_SUCCESS;
std::vector<uint32_t> writes;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
// Jedna "klatka" pomiaru w slocie: początek, jedna nazwana sekcja (scope) i oznaczenie wysłania z numerem submission.
void record(GpuProfiler& profiler, uint32_t slot, uint64_t submission, const char* name) {
    require(profiler.beginFrame(VK_NULL_HANDLE, slot), "free slot should accept measurements");
    { auto scope = profiler.scope(VK_NULL_HANDLE, slot, name); }
    profiler.submitted(slot, submission);
}
}
// Atrapy funkcji Vulkana (test linkuje je zamiast sterownika - bez GPU): sprawdzają, czy profiler woła API poprawnie,
// i liczą wywołania. Tu: pula zapytań musi być typu TIMESTAMP.
VKAPI_ATTR VkResult VKAPI_CALL vkCreateQueryPool(VkDevice, const VkQueryPoolCreateInfo* info,
    const VkAllocationCallbacks*, VkQueryPool* pool) {
    require(info->queryType == VK_QUERY_TYPE_TIMESTAMP && info->queryCount >= 6, "timestamp query pool");
    ++poolsCreated; *pool = reinterpret_cast<VkQueryPool>(1); return VK_SUCCESS;
}
// Zapytania statystyk potoku - test ich nie włącza (enableStatistics), więc nie mogą zostać wywołane.
VKAPI_ATTR void VKAPI_CALL vkCmdBeginQuery(VkCommandBuffer, VkQueryPool, uint32_t, VkQueryControlFlags) {
    require(false, "statistics queries are disabled in this test");
}
VKAPI_ATTR void VKAPI_CALL vkCmdEndQuery(VkCommandBuffer, VkQueryPool, uint32_t) {
    require(false, "statistics queries are disabled in this test");
}
VKAPI_ATTR void VKAPI_CALL vkDestroyQueryPool(VkDevice, VkQueryPool, const VkAllocationCallbacks*) { ++poolsDestroyed; }
VKAPI_ATTR void VKAPI_CALL vkCmdResetQueryPool(VkCommandBuffer, VkQueryPool, uint32_t, uint32_t) { ++resets; }
// Znacznik czasu - dozwolone tylko etapy synchronizacji 2 (początek potoku / wszystkie polecenia).
VKAPI_ATTR void VKAPI_CALL vkCmdWriteTimestamp2(VkCommandBuffer, VkPipelineStageFlags2 stage, VkQueryPool, uint32_t query) {
    require(stage == VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT || stage == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, "Sync 2 timestamp stages");
    writes.push_back(query);
}
// Odczyt wyników: profiler nigdy nie może czekać na GPU (bez WAIT_BIT), czyta 64-bitowe czasy z flagą dostępności.
// Atrapa zwraca sztuczne czasy (100 i 1100) i "gotowe" zależnie od queryStatus.
VKAPI_ATTR VkResult VKAPI_CALL vkGetQueryPoolResults(VkDevice, VkQueryPool, uint32_t, uint32_t count,
    size_t, void* data, VkDeviceSize stride, VkQueryResultFlags flags) {
    ++reads;
    require((flags & VK_QUERY_RESULT_WAIT_BIT) == 0, "GPU profiler must never request a blocking query read");
    require((flags & VK_QUERY_RESULT_64_BIT) && (flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT), "64-bit timestamps with availability");
    require(stride == sizeof(uint64_t) * 2, "timestamp and availability stride");
    auto* results = static_cast<uint64_t*>(data);
    for (uint32_t q = 0; q < count; ++q) {
        results[q * 2] = q % 2 ? 1100 : 100;
        results[q * 2 + 1] = queryStatus == VK_SUCCESS ? 1 : 0;
    }
    return queryStatus;
}
// Testy GpuProfiler: przeliczanie znaczników na ms (też z przepełnieniem licznika 32/64 bit), przełączniki zmiennych
// środowiskowych, wyłączony profiler bez kosztów, sloty klatek, wyniki niegotowe i zwalnianie pul.
int main() {
    try {
        require(std::abs(GpuProfiler::elapsedMilliseconds(100, 1100, 2.0f, 64) - 0.002) < 1e-12, "timestampPeriod conversion");
        require(std::abs(GpuProfiler::elapsedMilliseconds(0xfffffff0, 0x10, 1.0f, 32) - 0.000032) < 1e-12, "32-bit timestamp wrap");
        require(std::abs(GpuProfiler::elapsedMilliseconds(UINT64_MAX - 15, 16, 1.0f, 64) - 0.000032) < 1e-12, "64-bit timestamp wrap");
        require(!GpuProfiler::requested(nullptr, nullptr) && GpuProfiler::requested(nullptr, "1") &&
                GpuProfiler::requested("1", "0") && !GpuProfiler::requested("0", "1"), "GPU profile switch overrides CPU switch");
        {
            GpuProfiler off(VK_NULL_HANDLE, 1.0f, 64, 3, false);
            require(!off.beginFrame(VK_NULL_HANDLE, 0) && poolsCreated == 0, "disabled profiler has no Vulkan overhead");
            GpuProfiler unsupported(VK_NULL_HANDLE, 1.0f, 0, 3, true);
            require(!unsupported.enabled() && poolsCreated == 0, "unsupported queue cannot record timestamps");
        }
        {
            GpuProfiler profiler(VK_NULL_HANDLE, 2.0f, 64, 3, true);
            record(profiler, 0, 10, "G-Buffer");
            record(profiler, 1, 12, "lighting");
            require(writes[0] != writes[2], "in-flight slots need independent query ranges");
            profiler.collect(9);
            require(reads == 0, "no reads before GPU completes the submission");
            require(!profiler.beginFrame(VK_NULL_HANDLE, 0), "pending query range cannot be reset");
            profiler.collect(10);
            require(profiler.latest().completedSamples == 1 && profiler.latest().submissionValue == 10,
                    "one sample for completed submission");
            require(profiler.latest().timings[0].name == "G-Buffer" && std::abs(profiler.latest().timings[0].milliseconds - 0.002) < 1e-12,
                    "label and GPU duration survive delayed readback");
            const auto readCount = reads;
            for (int minimizedTick = 0; minimizedTick < 100; ++minimizedTick) profiler.collect(10);
            require(reads == readCount && profiler.latest().completedSamples == 1, "skipped frames must not duplicate samples");
            queryStatus = VK_NOT_READY;
            profiler.collect(12);
            require(!profiler.beginFrame(VK_NULL_HANDLE, 1), "unavailable results cannot be overwritten");
            queryStatus = VK_SUCCESS;
            profiler.collect(12);
            require(profiler.latest().completedSamples == 2, "retry unavailable results without waiting");
            record(profiler, 0, 15, "newer");
            record(profiler, 2, 14, "older");
            profiler.collect(15);
            require(profiler.latest().submissionValue == 15 && profiler.latest().completedSamples == 4,
                    "collecting slots out of order must not replace newest snapshot with older data");
        }
        require(poolsCreated == 1 && poolsDestroyed == 1, "query pool is released exactly once");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
