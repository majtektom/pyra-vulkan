#pragma once

#include <vulkan/vulkan.h>
// Cudza biblioteka w jednym nagłówku - jej ostrzeżeń nie poprawiamy, więc ich nie pokazujemy.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "vk_mem_alloc.h"
#pragma GCC diagnostic pop
#include "queue_timeline.h"
#include "validation_diagnostics.h"
#include "pipeline_cache.h"
#include <vector>
#include <memory>
#include <string>

struct SDL_Window;

namespace engine3d {

/**
 * @brief Klasa odpowiedzialna za inicjalizację i zarządzanie podstawowymi zasobami interfejsu Vulkan (Vulkan Context).
 *
 * VulkanContext tworzy i przechowuje główne obiekty potrzebne do komunikacji z GPU:
 * - VkInstance: punkt wejścia do API Vulkan, reprezentuje połączenie z biblioteką.
 * - VkPhysicalDevice: reprezentacja karty graficznej (sprzętu) zainstalowanej w komputerze.
 * - VkDevice: logiczny interfejs karty graficznej, z którego wysyła się komendy renderowania.
 * - VkQueue: kolejki komend (graficzna, prezentacyjna, obliczeniowa), do których przesyłane są zadania dla GPU.
 * - VkCommandPool: pule alokacji buforów komend GPU.
 * - VmaAllocator: alokator biblioteki Vulkan Memory Allocator (VMA), ułatwiający zarządzanie pamięcią GPU.
 */
class VulkanContext {
public:
    VulkanContext();
    ~VulkanContext();

    // Blokujemy kopiowanie kontekstu Vulkan, ponieważ zarządza on surowymi zasobami GPU.
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    /**
     * @brief Inicjalizuje instancję Vulkana, wybiera kartę graficzną i tworzy logiczne urządzenie.
     * @param appName Nazwa aplikacji.
     * @param enableValidationLayers Czy włączyć warstwy walidacji (Validation Layers) pomocne przy debugowaniu.
     * @param enableSynchronizationValidation Jawne sprawdzanie hazardów pamięci (wymaga aktualnych Validation Layers).
     */
    bool initialize(const std::string& appName, bool enableValidationLayers = true,
                    bool enableSynchronizationValidation = true);
    std::shared_ptr<const vk::ValidationDiagnostics> validationDiagnostics() const { return validationDiagnostics_; }
    bool synchronizationValidationEnabled() const { return synchronizationValidationEnabled_; }
    
    /**
     * @brief Tworzy powierzchnię renderowania (VkSurfaceKHR) integrującą Vulkan z oknem systemu operacyjnego (poprzez bibliotekę SDL3).
     */
    void createSurface(SDL_Window* window);

    // Gettery do pobierania uchwytów zasobów Vulkan:
    VkInstance instance() const { return instance_; }
    VkSurfaceKHR surface() const { return surface_; }
    VkPhysicalDevice physicalDevice() const { return physicalDevice_; }
    VkDevice device() const { return device_; }
    VkQueue graphicsQueue() const { return graphicsQueue_; }
    VkQueue transferQueue() const { return dedicatedTransferQueue_ ? transferQueue_ : graphicsQueue_; }
    uint32_t graphicsFamily() const { return graphicsFamily_; }
    uint32_t transferFamily() const { return dedicatedTransferQueue_ ? transferFamily_ : graphicsFamily_; }
    bool hasDedicatedTransferQueue() const { return dedicatedTransferQueue_; }
    VkCommandPool transferCommandPool() const { return dedicatedTransferQueue_ ? transferCommandPool_ : commandPool_; }
    uint32_t graphicsTimestampValidBits() const { return graphicsTimestampValidBits_; }
    // Wspólna oś uploadów i renderowania; wartości pozostają ważne przez całe życie urządzenia.
    vk::QueueTimeline& graphicsTimeline() const { return *graphicsTimeline_; }
    vk::QueueTimeline* transferTimeline() const { return transferTimeline_.get(); }
    VkQueue presentQueue() const { return presentQueue_; }
    VkCommandPool commandPool() const { return commandPool_; }
    VmaAllocator allocator() const { return allocator_; }
    bool isTessellationSupported() const { return tessellationSupported_; }
    // Różne mieszanie celów w jednym potoku (podgląd overdrawu G-Buffera).
    bool isIndependentBlendSupported() const { return independentBlendSupported_; }
    // Zapytania o statystyki potoku (VkPhysicalDeviceFeatures::pipelineStatisticsQuery) - profiler GPU.
    bool pipelineStatisticsSupported() const { return pipelineStatisticsSupported_; }
    // Zgrubne cieniowanie (VK_KHR_fragment_shading_rate, szybkość z potoku) włączone - ENGINE_VRS=0 wyłącza.
    bool fragmentShadingRateEnabled() const { return fragmentShadingRateEnabled_; }
    // depthClamp: geometria przed bliską płaszczyzną jest "spłaszczana" zamiast obcinana (mapy cieni).
    bool isDepthClampSupported() const { return depthClampSupported_; }
    // Trwała pamięć potoków (plik w cache/) - ta sama, którą zwraca vk::pipelineCache().
    VkPipelineCache pipelineCache() const { return pipelineCache_.handle(); }
    // Wyjście HDR: przestrzenie barw HDR swapchaina (VK_EXT_swapchain_colorspace) i metadane jasności
    // (VK_EXT_hdr_metadata) - włączone, gdy sterownik je ma.
    bool hdrColorSpacesEnabled() const { return hdrColorSpacesEnabled_; }
    bool hdrMetadataEnabled() const { return hdrMetadataEnabled_; }
    // Śledzenie promieni z shaderów (VK_KHR_acceleration_structure + VK_KHR_ray_query, adresy buforów) - oświetlenie
    // i cienie RT (renderer_raytracing.cpp). Wyłączone na kartach bez RT i przez ENGINE_RAYTRACING=0.
    bool rayQueryEnabled() const { return rayQueryEnabled_; }
    // Wymagane wyrównanie bufora roboczego budowy struktury przyspieszającej (scratch) [B].
    VkDeviceSize accelerationScratchAlignment() const { return accelerationScratchAlignment_; }

private:
    // Wewnętrzne kroki inicjalizacji Vulkana:
    void createInstance(const std::string& appName);
    void setupDebugMessenger();
    void pickPhysicalDevice();
    void createLogicalDevice();
    void createCommandPool();
    void createTransferCommandPool();

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE; // Narzędzie do przechwytywania błędów z warstw walidacyjnych.
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue transferQueue_ = VK_NULL_HANDLE;
    uint32_t graphicsFamily_ = 0;
    uint32_t transferFamily_ = 0;
    bool dedicatedTransferQueue_ = false;
    uint32_t graphicsTimestampValidBits_ = 0;
    std::unique_ptr<vk::QueueTimeline> graphicsTimeline_;
    std::unique_ptr<vk::QueueTimeline> transferTimeline_;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkCommandPool transferCommandPool_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;                  // Zarządza pamięcią (buforami, teksturami).
    bool validationLayersEnabled_ = true;
    bool synchronizationValidationEnabled_ = false;
    std::shared_ptr<vk::ValidationDiagnostics> validationDiagnostics_ = std::make_shared<vk::ValidationDiagnostics>();
    bool tessellationSupported_ = false;
    bool independentBlendSupported_ = false;
    bool pipelineStatisticsSupported_ = false;
    bool fragmentShadingRateEnabled_ = false;
    bool depthClampSupported_ = false;
    bool hdrColorSpacesEnabled_ = false;
    bool debugUtilsAvailable_ = false;   // VK_EXT_debug_utils włączone w instancji (etykiety, nazwy obiektów)
    bool hdrMetadataEnabled_ = false;
    bool rayQueryEnabled_ = false;
    VkDeviceSize accelerationScratchAlignment_ = 256;
    std::string appName_;                                  // nazwa pliku pamięci potoków
    vk::PipelineCacheFile pipelineCache_;
    uint32_t instanceApiVersion_ = VK_API_VERSION_1_4;   // co obsługuje loader (vkEnumerateInstanceVersion)
};

} // namespace engine3d
