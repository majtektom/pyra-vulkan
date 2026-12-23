#pragma once

#include <stdexcept>
#include <string>
#include <vulkan/vulkan.h>

namespace engine3d::vk {

// Vulkan nie rzuca wyjątków - zwraca kod. Pominięty błąd wychodzi dopiero kilka wywołań dalej, w miejscu bez związku
// z przyczyną, dlatego każdy kod inny niż VK_SUCCESS zamieniamy od razu na wyjątek z nazwą operacji.
inline void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) throw std::runtime_error(std::string(operation) + ": VkResult " + std::to_string(result));
}

} // namespace engine3d::vk
