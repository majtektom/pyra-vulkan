#pragma once
// Struktury przyspieszające śledzenia promieni (VK_KHR_acceleration_structure) - funkcje rozszerzenia i uchwyt.
//
// Struktura przyspieszająca to drzewo BVH (bounding volume hierarchy) budowane przez sterownik na GPU: pudełka
// otaczające coraz mniejsze grupy trójkątów, żeby promień sprawdzał tylko te trójkąty, obok których przechodzi.
// Dwa poziomy:
//   BLAS (bottom level) - trójkąty jednej siatki w jej układzie lokalnym; budowany raz (siatka statyczna) albo
//                         co klatkę (postać animowana kośćmi),
//   TLAS (top level)    - lista obiektów sceny: który BLAS i z jaką macierzą; budowany co klatkę (obiekty się ruszają).
// Funkcje rozszerzeń nie są eksportowane przez bibliotekę Vulkana - pobieramy je raz z vkGetDeviceProcAddr.
#include <memory>
#include <vulkan/vulkan.h>
#include "render/backend/vulkan_resources.h"

namespace engine3d::vk {

struct RayTracingFunctions {
    PFN_vkCreateAccelerationStructureKHR createAccelerationStructure = nullptr;
    PFN_vkDestroyAccelerationStructureKHR destroyAccelerationStructure = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR getBuildSizes = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR cmdBuild = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR getDeviceAddress = nullptr;

    // Pobiera wskaźniki funkcji z urządzenia; false - brak któregoś (karta bez RT).
    bool load(VkDevice device);
};

// Struktura przyspieszająca wraz z buforem, w którym leży. Zniszczenie wymaga funkcji rozszerzenia - destroy().
struct AccelerationStructure {
    std::unique_ptr<VulkanBuffer> buffer;
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;   // adres dla instancji TLAS (BLAS) / dla shadera (TLAS)
    VkDeviceSize size = 0;

    // Tworzy bufor i strukturę danego typu (BLAS/TLAS) o rozmiarze z vkGetAccelerationStructureBuildSizesKHR.
    void create(const std::shared_ptr<VulkanContext>& context, const RayTracingFunctions& fn,
                VkAccelerationStructureTypeKHR type, VkDeviceSize bytes);
    // Niszczy strukturę i bufor (GPU nie może już jej używać - kolejka retirement).
    void destroy(VkDevice device, const RayTracingFunctions& fn);
};

}  // namespace engine3d::vk
