#pragma once

// Etykiety fragmentów bufora poleceń i nazwy obiektów Vulkan (rozszerzenie VK_EXT_debug_utils).
#include <cstdint>
#include <string_view>
#include <vulkan/vulkan.h>

namespace engine3d::vk {

// --- Etykiety i nazwy obiektów (VK_EXT_debug_utils) ---
// RenderDoc / Nsight pokazują przebiegi pod nazwami ("G-Buffer", "cienie"...) zamiast gołej listy poleceń, a warstwa
// walidacji pisze nazwę obiektu obok uchwytu. Bez rozszerzenia (albo z ENGINE_DEBUG_LABELS=0) funkcje nic nie robią.
// VulkanContext pobiera funkcje rozszerzenia (vkGetInstanceProcAddr) i podaje je tutaj - ten plik nie zależy od
// biblioteki Vulkana (linkują go testy bez GPU). Puste wskaźniki = etykiety wyłączone.
void setDebugUtilsFunctions(PFN_vkCmdBeginDebugUtilsLabelEXT begin, PFN_vkCmdEndDebugUtilsLabelEXT end,
                            PFN_vkSetDebugUtilsObjectNameEXT setName);
bool debugUtilsEnabled();
// Nazwa obiektu Vulkan (obraz, bufor, potok...) widoczna w narzędziach i komunikatach walidacji.
void setObjectName(VkDevice device, VkObjectType type, uint64_t handle, std::string_view name);
template <class Handle>
void setObjectName(VkDevice device, VkObjectType type, Handle handle, std::string_view name) {
    setObjectName(device, type, reinterpret_cast<uint64_t>(handle), name);
}
// Początek / koniec nazwanego fragmentu bufora poleceń (mogą się zagnieżdżać).
void beginLabel(VkCommandBuffer cmd, std::string_view name);
void endLabel(VkCommandBuffer cmd);
// Etykieta na czas życia obiektu: { vk::DebugLabel label(cmd, "mgła"); ...polecenia... }.
class DebugLabel {
public:
    DebugLabel(VkCommandBuffer cmd, std::string_view name) : cmd_(cmd) { beginLabel(cmd_, name); }
    ~DebugLabel() { endLabel(cmd_); }
    DebugLabel(const DebugLabel&) = delete;
    DebugLabel& operator=(const DebugLabel&) = delete;
private:
    VkCommandBuffer cmd_;
};

} // namespace engine3d::vk
