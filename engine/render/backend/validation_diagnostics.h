#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>
#include <vulkan/vulkan.h>

namespace engine3d::vk {

// Callback może przyjść z wątku sterownika. Raport współdzielony z testem żyje
// dłużej niż kontekst, żeby błędy podczas cleanup również wpływały na wynik.
class ValidationDiagnostics {
public:
    // Liczy komunikat warstwy walidacji: ostrzeżenia, błędy i osobno błędy synchronizacji (identyfikator "SYNC-...").
    // Atomiki, bo warstwa może wołać callback z dowolnego wątku.
    void record(VkDebugUtilsMessageSeverityFlagBitsEXT severity, const char* messageId) {
        if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
            warnings_.fetch_add(1, std::memory_order_relaxed);
        if (!(severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)) return;
        errors_.fetch_add(1, std::memory_order_relaxed);
        if (messageId && std::string_view(messageId).starts_with("SYNC-"))
            syncErrors_.fetch_add(1, std::memory_order_relaxed);
    }
    uint64_t errors() const { return errors_.load(std::memory_order_relaxed); }
    uint64_t synchronizationErrors() const { return syncErrors_.load(std::memory_order_relaxed); }
    uint64_t warnings() const { return warnings_.load(std::memory_order_relaxed); }

private:
    std::atomic<uint64_t> errors_{0};
    std::atomic<uint64_t> syncErrors_{0};
    std::atomic<uint64_t> warnings_{0};
};

} // namespace engine3d::vk
