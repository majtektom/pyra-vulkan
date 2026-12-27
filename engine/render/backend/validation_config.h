#pragma once

#include <array>
#include <string_view>
#include <vulkan/vulkan.h>

namespace engine3d::vk {

struct ValidationConfig {
    bool enabled = false;
    bool synchronization = false;

    // Czy włączyć warstwę walidacji i jej tryb synchronizacji. Kolejność: ENGINE_VALIDATION=0 wyłącza wszystko;
    // w Debug walidacja jest domyślnie włączona (z validate_sync, chyba że ENGINE_SYNC_VALIDATION=0); w Release włącza
    // ją ENGINE_VALIDATION albo ENGINE_SYNC_VALIDATION. `allowed` = false, gdy warstwy nie ma w systemie.
    static ValidationConfig resolve(bool allowed, bool debugBuild, const char* validationEnv, const char* syncEnv) {
        if (!allowed || (validationEnv && std::string_view(validationEnv) == "0")) return {};
        const bool syncRequested = syncEnv && std::string_view(syncEnv) != "0";
        const bool enabled = debugBuild || validationEnv || syncRequested;
        return {enabled, enabled && (!syncEnv || syncRequested)};
    }
};

// Struktury pNext muszą wskazywać na dane żyjące aż do powrotu vkCreateInstance.
class ValidationLayerSettings {
public:
    // Ustawienia warstwy walidacji przekazywane przez łańcuch pNext przy tworzeniu instancji (VK_EXT_layer_settings):
    // "validate_sync" włącza Synchronization Validation - wykrywanie brakujących barier między poleceniami GPU,
    // "syncval_shader_accesses_heuristic" dolicza do niej to, co czytają i zapisują shadery. Warstwa ma to domyślnie
    // wyłączone, a wtedy nie zauważa brakującej bariery między dwoma przebiegami compute.
    explicit ValidationLayerSettings(bool synchronization) : sync_(synchronization ? VK_TRUE : VK_FALSE) {
        constexpr const char* kLayer = "VK_LAYER_KHRONOS_validation";
        settings_ = {{{kLayer, "validate_sync", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &sync_},
                      {kLayer, "syncval_shader_accesses_heuristic", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &sync_}}};
        info_.settingCount = static_cast<uint32_t>(settings_.size());
        info_.pSettings = settings_.data();
    }
    ValidationLayerSettings(const ValidationLayerSettings&) = delete;
    ValidationLayerSettings& operator=(const ValidationLayerSettings&) = delete;
    const VkLayerSettingsCreateInfoEXT* info() const { return &info_; }

private:
    VkBool32 sync_;
    std::array<VkLayerSettingEXT, 2> settings_{};
    VkLayerSettingsCreateInfoEXT info_{VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT};
};

} // namespace engine3d::vk
