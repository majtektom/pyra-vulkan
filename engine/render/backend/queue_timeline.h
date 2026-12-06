#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>
#include <vulkan/vulkan.h>

namespace engine3d::vk {

// Jedna monotoniczna oś zakończonych zgłoszeń. Właściciel zapewnia zewnętrzną
// synchronizację kolejki oraz zakończenie jej pracy przed zniszczeniem obiektu.
class QueueTimeline {
public:
    // Semafor typu TIMELINE to licznik 64-bitowy, który GPU zwiększa po skończeniu każdego zgłoszenia (submit).
    // Zamiast osobnego VkFence na każdą klatkę wystarczy jedna liczba: "praca nr N skończona" = licznik >= N.
    QueueTimeline(VkDevice device, VkQueue queue) : device_(device), queue_(queue) {
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        info.pNext = &type;
        check(vkCreateSemaphore(device_, &info, nullptr, &semaphore_), "create timeline");
    }
    ~QueueTimeline() { vkDestroySemaphore(device_, semaphore_, nullptr); }
    QueueTimeline(const QueueTimeline&) = delete;
    QueueTimeline& operator=(const QueueTimeline&) = delete;

    // Wartość publikujemy dopiero po udanym submit; nie wolno czekać na pracę,
    // której sterownik nie przyjął. Dodatkowe semafory służą granicy WSI.
    uint64_t submit(VkCommandBuffer cmd,
                    std::span<const VkSemaphoreSubmitInfo> waits = {},
                    std::span<const VkSemaphoreSubmitInfo> signals = {}) {
        const uint64_t next = submitted_ + 1;
        VkSemaphoreSubmitInfo completion{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        completion.semaphore = semaphore_;
        completion.value = next;
        completion.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        std::vector<VkSemaphoreSubmitInfo> allSignals(signals.begin(), signals.end());
        allSignals.push_back(completion);
        VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
        command.commandBuffer = cmd;
        VkSubmitInfo2 info{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
        info.waitSemaphoreInfoCount = static_cast<uint32_t>(waits.size());
        info.pWaitSemaphoreInfos = waits.data();
        info.commandBufferInfoCount = 1;
        info.pCommandBufferInfos = &command;
        info.signalSemaphoreInfoCount = static_cast<uint32_t>(allSignals.size());
        info.pSignalSemaphoreInfos = allSignals.data();
        check(vkQueueSubmit2(queue_, 1, &info, VK_NULL_HANDLE), "submit timeline");
        submitted_ = next;
        return next;
    }

    [[nodiscard]] uint64_t submittedValue() const { return submitted_; }
    [[nodiscard]] VkSemaphore semaphore() const { return semaphore_; }

    // CPU czeka (bez limitu czasu), aż GPU dojdzie do wartości `value` - używane rzadko (np. przy zamykaniu).
    void wait(uint64_t value) const {
        if (value == 0) return;
        VkSemaphoreWaitInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
        info.semaphoreCount = 1;
        info.pSemaphores = &semaphore_;
        info.pValues = &value;
        check(vkWaitSemaphores(device_, &info, UINT64_MAX), "wait timeline");
    }
    // Ile pracy GPU już skończyło (bez czekania) - porównanie z zapamiętaną wartością mówi, czy zasób jest wolny.
    uint64_t completedValue() const {
        uint64_t value = 0;
        check(vkGetSemaphoreCounterValue(device_, semaphore_, &value), "query timeline");
        return value;
    }

private:
    static void check(VkResult result, const char* operation) {
        if (result != VK_SUCCESS) throw std::runtime_error(operation);
    }
    VkDevice device_;
    VkQueue queue_;
    VkSemaphore semaphore_ = VK_NULL_HANDLE;
    uint64_t submitted_ = 0;
};

} // namespace engine3d::vk
