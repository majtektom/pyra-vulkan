#include "render/backend/ray_tracing.h"

#include <stdexcept>

namespace engine3d::vk {

// Wskaźniki funkcji VK_KHR_acceleration_structure (rozszerzenie - nie ma ich w bibliotece Vulkana wprost).
bool RayTracingFunctions::load(VkDevice device) {
    createAccelerationStructure = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(
        vkGetDeviceProcAddr(device, "vkCreateAccelerationStructureKHR"));
    destroyAccelerationStructure = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(
        vkGetDeviceProcAddr(device, "vkDestroyAccelerationStructureKHR"));
    getBuildSizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(
        vkGetDeviceProcAddr(device, "vkGetAccelerationStructureBuildSizesKHR"));
    cmdBuild = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(
        vkGetDeviceProcAddr(device, "vkCmdBuildAccelerationStructuresKHR"));
    getDeviceAddress = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(
        vkGetDeviceProcAddr(device, "vkGetAccelerationStructureDeviceAddressKHR"));
    return createAccelerationStructure && destroyAccelerationStructure && getBuildSizes && cmdBuild && getDeviceAddress;
}

// Bufor w VRAM (z adresem - budowa pisze do niego po adresie) i obiekt struktury na całej jego długości.
void AccelerationStructure::create(const std::shared_ptr<VulkanContext>& context, const RayTracingFunctions& fn,
                                   VkAccelerationStructureTypeKHR type, VkDeviceSize bytes) {
    buffer = std::make_unique<VulkanBuffer>(context, bytes,
                                            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkAccelerationStructureCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR;
    info.buffer = buffer->handle();
    info.size = bytes;
    info.type = type;
    if (fn.createAccelerationStructure(context->device(), &info, nullptr, &handle) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć struktury przyspieszającej RT");
    }
    VkAccelerationStructureDeviceAddressInfoKHR addressInfo{};
    addressInfo.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR;
    addressInfo.accelerationStructure = handle;
    address = fn.getDeviceAddress(context->device(), &addressInfo);
    size = bytes;
}

// Zwolnienie struktury i jej bufora.
void AccelerationStructure::destroy(VkDevice device, const RayTracingFunctions& fn) {
    if (handle && fn.destroyAccelerationStructure) fn.destroyAccelerationStructure(device, handle, nullptr);
    handle = VK_NULL_HANDLE;
    buffer.reset();
    address = 0;
    size = 0;
}

}  // namespace engine3d::vk
