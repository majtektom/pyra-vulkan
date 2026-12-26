#include "render/backend/validation_config.h"
#include "render/backend/validation_diagnostics.h"
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace engine3d::vk;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
// Test wyboru walidacji: Debug włącza zwykłą i synchronizacji, Release żadnej, a zmienne środowiskowe wygrywają.
int main() {
    try {
        auto debug = ValidationConfig::resolve(true, true, nullptr, nullptr);
        require(debug.enabled && debug.synchronization, "Debug enables core and sync validation");
        auto release = ValidationConfig::resolve(true, false, nullptr, nullptr);
        require(!release.enabled && !release.synchronization, "Release avoids validation overhead");
        auto forced = ValidationConfig::resolve(true, false, nullptr, "1");
        require(forced.enabled && forced.synchronization, "sync switch enables diagnostics in Release");
        auto core = ValidationConfig::resolve(true, false, "1", "0");
        require(core.enabled && !core.synchronization, "core validation can run independently");
        auto disabled = ValidationConfig::resolve(true, true, "0", "1");
        require(!disabled.enabled && !disabled.synchronization, "master off takes precedence");
        auto disallowed = ValidationConfig::resolve(false, true, "1", "1");
        require(!disallowed.enabled && !disallowed.synchronization, "API false disables all validation");
        ValidationLayerSettings settings(true);
        const auto* info = settings.info();
        require(info->sType == VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT && info->settingCount == 2,
                "both explicit layer settings are passed to Vulkan");
        const auto& setting = info->pSettings[0];
        require(std::strcmp(setting.pLayerName, "VK_LAYER_KHRONOS_validation") == 0 &&
                std::strcmp(setting.pSettingName, "validate_sync") == 0 &&
                setting.type == VK_LAYER_SETTING_TYPE_BOOL32_EXT && setting.valueCount == 1 &&
                *static_cast<const VkBool32*>(setting.pValues) == VK_TRUE, "enable SyncVal through layer settings");
        const auto& shaders = info->pSettings[1];
        require(std::strcmp(shaders.pSettingName, "syncval_shader_accesses_heuristic") == 0 &&
                *static_cast<const VkBool32*>(shaders.pValues) == VK_TRUE, "SyncVal tracks shader accesses, too");
        ValidationLayerSettings off(false);
        require(*static_cast<const VkBool32*>(off.info()->pSettings[0].pValues) == VK_FALSE,
                "sync off is explicit, too");

        ValidationDiagnostics diagnostics;
        diagnostics.record(VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT, "SYNC-INFO");
        diagnostics.record(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT, "VUID-warning");
        diagnostics.record(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, "VUID-invalid-layout");
        diagnostics.record(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, "SYNC-HAZARD-READ-AFTER-WRITE");
        diagnostics.record(VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT, nullptr);
        require(diagnostics.errors() == 3 && diagnostics.synchronizationErrors() == 1 && diagnostics.warnings() == 1,
                "all validation errors are counted, even without message ID");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
