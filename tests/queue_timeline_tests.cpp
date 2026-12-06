#include "render/backend/queue_timeline.h"
#include "render/backend/resource_retirement.h"
#include <iostream>
#include <stdexcept>

namespace {
uint64_t completed = 0, signaled = 0;
VkResult submitResult = VK_SUCCESS;
bool destroyed = false, wsi = false;
void require(bool condition) { if (!condition) throw std::runtime_error("timeline contract failed"); }
}
// Atrapy funkcji Vulkana (test linkuje je zamiast sterownika): semafor musi być typu timeline z wartością początkową 0.
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSemaphore(VkDevice, const VkSemaphoreCreateInfo* info,
    const VkAllocationCallbacks*, VkSemaphore* semaphore) {
    const auto* type = static_cast<const VkSemaphoreTypeCreateInfo*>(info->pNext);
    require(type && type->semaphoreType == VK_SEMAPHORE_TYPE_TIMELINE && type->initialValue == 0);
    *semaphore = reinterpret_cast<VkSemaphore>(1);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice, VkSemaphore, const VkAllocationCallbacks*) { destroyed = true; }
// Atrapa wysłania: sprawdza strukturę VkSubmitInfo2 (jeden bufor poleceń, bez płotu), semafory obrazu swapchaina
// w trybie wsi i to, że kolejne wysłania sygnalizują rosnące wartości timeline.
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit2(VkQueue, uint32_t count, const VkSubmitInfo2* info, VkFence fence) {
    require(count == 1 && fence == VK_NULL_HANDLE && info->commandBufferInfoCount == 1);
    require(info->sType == VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
    require(info->pCommandBufferInfos[0].sType == VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO);
    require(info->waitSemaphoreInfoCount == (wsi ? 1u : 0u));
    require(info->signalSemaphoreInfoCount == (wsi ? 2u : 1u));
    if (wsi) {
        require(info->pWaitSemaphoreInfos[0].value == 0);
        require(info->pWaitSemaphoreInfos[0].stageMask == VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
        require(info->pSignalSemaphoreInfos[0].value == 0);
        require(info->pSignalSemaphoreInfos[0].stageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
        require(info->pSignalSemaphoreInfos[0].semaphore == reinterpret_cast<VkSemaphore>(3));
    }
    const auto& completion = info->pSignalSemaphoreInfos[wsi ? 1 : 0];
    require(completion.semaphore == reinterpret_cast<VkSemaphore>(1));
    require(completion.stageMask == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    if (submitResult == VK_SUCCESS) {
        require(completion.value > signaled);
        signaled = completion.value;
    }
    return submitResult;
}
// Atrapa czekania: wolno czekać tylko na już wysłaną wartość; "GPU" od razu ją osiąga.
VKAPI_ATTR VkResult VKAPI_CALL vkWaitSemaphores(VkDevice, const VkSemaphoreWaitInfo* info, uint64_t timeout) {
    require(info->semaphoreCount == 1 && *info->pValues <= signaled && timeout == UINT64_MAX);
    completed = *info->pValues;
    return VK_SUCCESS;
}
// Atrapa odczytu: wartość ukończona przez "GPU".
VKAPI_ATTR VkResult VKAPI_CALL vkGetSemaphoreCounterValue(VkDevice, VkSemaphore, uint64_t* value) {
    *value = completed;
    return VK_SUCCESS;
}
// Testy QueueTimeline (numerowanie wysłań, czekanie, wartości ukończone, błąd wysłania, praca ze swapchainem)
// i ResourceRetirement na wspólnej osi czasu.
int main() {
    try {
        {
            engine3d::vk::QueueTimeline timeline(VK_NULL_HANDLE, VK_NULL_HANDLE);
            require(timeline.submittedValue() == 0);
            timeline.wait(0);
            require(timeline.completedValue() == 0);
            auto first = timeline.submit(VK_NULL_HANDLE);
            auto second = timeline.submit(VK_NULL_HANDLE);
            require(first == 1 && second == 2 && timeline.completedValue() == 0);
            // Pierwszy submit to upload, drugi to render na tej samej osi.
            // Usunięcie siatki musi zaczekać również na późniejszy odczyt, nawet bez nowych klatek.
            engine3d::vk::ResourceRetirement mesh(timeline.submittedValue());
            timeline.wait(first);
            require(timeline.completedValue() == first);
            require(!mesh.ready(timeline.completedValue()));
            timeline.wait(second);
            require(mesh.ready(timeline.completedValue()));
            submitResult = VK_ERROR_DEVICE_LOST;
            bool threw = false;
            try { timeline.submit(VK_NULL_HANDLE); } catch (const std::runtime_error&) { threw = true; }
            require(threw);
            require(timeline.submittedValue() == 2);
            submitResult = VK_SUCCESS;
            require(timeline.submit(VK_NULL_HANDLE) == 3);
            timeline.wait(3);
            require(timeline.completedValue() == 3);
            wsi = true;
            VkSemaphoreSubmitInfo acquired{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
            acquired.semaphore = reinterpret_cast<VkSemaphore>(2);
            acquired.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkSemaphoreSubmitInfo present{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
            present.semaphore = reinterpret_cast<VkSemaphore>(3);
            present.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            require(timeline.submit(VK_NULL_HANDLE, {&acquired, 1}, {&present, 1}) == 4);
            timeline.wait(4);
            require(timeline.submittedValue() == 4);
        }
        require(destroyed);
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
