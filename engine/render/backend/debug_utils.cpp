#include "render/backend/debug_utils.h"

#include <algorithm>
#include <cstring>

namespace engine3d::vk {

namespace {
// Funkcje rozszerzenia VK_EXT_debug_utils - nie ma ich w zwykłej bibliotece Vulkana, pobiera je initDebugUtils.
PFN_vkCmdBeginDebugUtilsLabelEXT g_beginLabel = nullptr;
PFN_vkCmdEndDebugUtilsLabelEXT g_endLabel = nullptr;
PFN_vkSetDebugUtilsObjectNameEXT g_setObjectName = nullptr;

// Kopia nazwy zakończona zerem (string_view nie musi go mieć) - krótkie nazwy bez alokacji.
struct NameBuffer {
    char text[128];
    // Kopiuje najwyżej 127 znaków (dłuższa nazwa jest ucinana) i dopisuje zero na końcu.
    explicit NameBuffer(std::string_view name) {
        const size_t n = std::min(name.size(), sizeof(text) - 1);
        std::memcpy(text, name.data(), n);
        text[n] = '\0';
    }
};
} // namespace

// Zapamiętuje funkcje rozszerzenia (pobrane przez VulkanContext). Etykiety działają tylko z parą begin/end.
void setDebugUtilsFunctions(PFN_vkCmdBeginDebugUtilsLabelEXT begin, PFN_vkCmdEndDebugUtilsLabelEXT end,
                            PFN_vkSetDebugUtilsObjectNameEXT setName) {
    const bool labels = begin && end;
    g_beginLabel = labels ? begin : nullptr;
    g_endLabel = labels ? end : nullptr;
    g_setObjectName = setName;
}

// Czy etykiety działają (rozszerzenie włączone i funkcje pobrane).
bool debugUtilsEnabled() { return g_beginLabel != nullptr; }

// Nadaje obiektowi nazwę widoczną w RenderDoc/Nsight i w komunikatach walidacji.
void setObjectName(VkDevice device, VkObjectType type, uint64_t handle, std::string_view name) {
    if (!g_setObjectName || handle == 0) return;
    const NameBuffer text(name);
    VkDebugUtilsObjectNameInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT};
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = text.text;
    g_setObjectName(device, &info);
}

// Otwiera nazwany fragment bufora poleceń (w narzędziach - rozwijana grupa poleceń).
void beginLabel(VkCommandBuffer cmd, std::string_view name) {
    if (!g_beginLabel) return;
    const NameBuffer text(name);
    VkDebugUtilsLabelEXT label{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
    label.pLabelName = text.text;
    g_beginLabel(cmd, &label);
}

// Zamyka ostatnio otwarty fragment.
void endLabel(VkCommandBuffer cmd) {
    if (g_endLabel) g_endLabel(cmd);
}

} // namespace engine3d::vk
