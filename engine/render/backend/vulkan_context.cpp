#include "render/backend/vulkan_context.h"
#include "core/logger.h"
#include "render/vulkan_util.h"
#include "render/backend/validation_config.h"
#include "render/pipeline_builder.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vector>
#include <set>
#include <algorithm>
#include <stdexcept>
#include <cstring>
#include <cstdlib>
#include <optional>

namespace engine3d {

namespace {
    // Nazwa warstwy walidacyjnej Vulkana (Khronos Validation Layer).
    // Warstwy walidacyjne przechwytują błędy wywołań API, sprawdzają poprawność parametrów
    // i pomagają wykrywać wycieki pamięci GPU oraz naruszenia specyfikacji Vulkan.
    const std::vector<const char*> kValidationLayers = {
        "VK_LAYER_KHRONOS_validation"
    };

    // Wymagane rozszerzenia urządzenia (Device Extensions).
    // VK_KHR_swapchain pozwala na wyświetlanie obrazów na ekranie komputera (integracja z systemem okien).
    const std::vector<const char*> kDeviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };

    /**
     * @brief Struktura pomocnicza przechowująca indeksy rodzin kolejek (Queue Families).
     *
     * W Vulkanie GPU wykonuje zadania asynchronicznie poprzez kolejki (VkQueue).
     * Kolejki są pogrupowane w tzw. rodziny kolejek (Queue Families). Każda rodzina
     * obsługuje konkretny typ operacji (np. tylko graficzne, tylko obliczeniowe lub transfer).
     */
    struct QueueFamilyIndices {
        std::optional<uint32_t> graphicsFamily; // Rodzina obsługująca operacje rysowania (Graphics).
        std::optional<uint32_t> presentFamily;  // Rodzina obsługująca wyświetlanie na ekranie (Presentation).
        std::optional<uint32_t> computeFamily;  // Rodzina obsługująca obliczenia ogólne (Compute Shaders).
        std::optional<uint32_t> transferFamily; // Preferowana rodzina transferowa bez grafiki.

        // Sprawdza, czy znaleziono co najmniej kolejki do grafiki i prezentacji na ekranie.
        bool isComplete() { return graphicsFamily.has_value() && presentFamily.has_value(); }
    };

    /**
     * @brief Wyszukuje odpowiednie rodziny kolejek dla danej karty graficznej i powierzchni okna.
     */
    QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) {
        QueueFamilyIndices indices;
        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

        for (uint32_t i = 0; i < queueFamilies.size(); ++i) {
            const auto& queueFamily = queueFamilies[i];
            if (queueFamily.queueCount == 0) continue;
            // Sprawdzamy wsparcie dla komend graficznych.
            if ((queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT) && !indices.graphicsFamily) {
                indices.graphicsFamily = i;
            }
            // Szukamy dedykowanej rodziny obliczeniowej (która nie jest jednocześnie graficzną) dla optymalizacji Compute.
            if ((queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT) && !(queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT) && !indices.computeFamily) {
                indices.computeFamily = i;
            }
            if ((queueFamily.queueFlags & VK_QUEUE_TRANSFER_BIT) && !(queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                const bool transferOnly = !(queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT);
                if (!indices.transferFamily || transferOnly) indices.transferFamily = i;
            }
            // Sprawdzamy wsparcie dla prezentacji klatek na ekranie w danym oknie.
            VkBool32 presentSupport = false;
            vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport);
            if (presentSupport) {
                indices.presentFamily = i;
            }
        }
        
        // Jeśli nie znaleziono dedykowanej kolejki obliczeniowej, używamy kolejki graficznej do obliczeń (fallback).
        if (!indices.computeFamily.has_value()) {
            indices.computeFamily = indices.graphicsFamily;
        }
        if (!indices.transferFamily.has_value()) indices.transferFamily = indices.graphicsFamily;
        return indices;
    }

    /**
     * @brief Callback wywoływany przez warstwę walidacyjną w przypadku ostrzeżeń lub błędów Vulkana.
     * Przekazuje wiadomości bezpośrednio do systemu logowania silnika.
     */
    VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
        VkDebugUtilsMessageTypeFlagsEXT messageType,
        const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
        void* userData
    ) {
        if (userData) static_cast<vk::ValidationDiagnostics*>(userData)->record(messageSeverity, callbackData->pMessageIdName);
        std::string type = "GENERAL";
        if (messageType & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) type = "VALIDATION";
        else if (messageType & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) type = "PERFORMANCE";

        if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
            LOG_ERROR("[Vulkan][{}] {}", type, callbackData->pMessage);
        } else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
            LOG_WARN("[Vulkan][{}] {}", type, callbackData->pMessage);
        } else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
            LOG_INFO("[Vulkan][{}] {}", type, callbackData->pMessage);
        } else {
            LOG_TRACE("[Vulkan][{}] {}", type, callbackData->pMessage);
        }

        return VK_FALSE; // Zwrócenie VK_FALSE oznacza, że wywołanie API, które wywołało ostrzeżenie, nie powinno zostać przerwane.
    }

    // Opis "słuchacza" komunikatów warstwy walidacji: tylko ostrzeżenia i błędy, wszystkie rodzaje (ogólne, walidacja,
    // wydajność). Ta sama struktura służy przy tworzeniu instancji (komunikaty z vkCreateInstance) i potem na stałe.
    VkDebugUtilsMessengerCreateInfoEXT debugMessengerInfo(vk::ValidationDiagnostics* diagnostics) {
        VkDebugUtilsMessengerCreateInfoEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        info.pfnUserCallback = debugCallback;
        info.pUserData = diagnostics;
        return info;
    }

    // Czy warstwa walidacji udostępnia VK_EXT_layer_settings - przez nie włączamy Synchronization Validation z kodu
    // (bez pliku vk_layer_settings.txt i zmiennych środowiskowych Vulkana).
    bool supportsLayerSettings() {
        uint32_t count = 0;
        if (vkEnumerateInstanceExtensionProperties(kValidationLayers[0], &count, nullptr) != VK_SUCCESS) return false;
        std::vector<VkExtensionProperties> extensions(count);
        if (vkEnumerateInstanceExtensionProperties(kValidationLayers[0], &count, extensions.data()) != VK_SUCCESS) return false;
        return std::any_of(extensions.begin(), extensions.end(), [](const auto& extension) {
            return std::strcmp(extension.extensionName, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME) == 0;
        });
    }

    /**
     * @brief Sprawdza, czy system operacyjny i sterownik karty graficznej wspierają wymagane warstwy walidacyjne.
     */
    bool checkValidationLayerSupport() {
        uint32_t layerCount = 0;
        if (vkEnumerateInstanceLayerProperties(&layerCount, nullptr) != VK_SUCCESS) return false;
        std::vector<VkLayerProperties> availableLayers(layerCount);
        if (vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data()) != VK_SUCCESS) return false;
        for (const char* layerName : kValidationLayers) {
            bool layerFound = false;
            for (const auto& layerProperties : availableLayers) {
                if (strcmp(layerName, layerProperties.layerName) == 0) {
                    layerFound = true;
                    break;
                }
            }
            if (!layerFound) return false;
        }
        return true;
    }
}

VulkanContext::VulkanContext() {}

// Sprzątanie w odwrotnej kolejności niż tworzenie: najpierw czekamy, aż GPU skończy pracę, potem obiekty zależne
// od urządzenia (timeline, alokator pamięci VMA, pule poleceń), urządzenie, powierzchnia okna, a na końcu instancja.
VulkanContext::~VulkanContext() {
    // Vulkan wymaga ręcznego niszczenia wszystkich obiektów w kolejności odwrotnej do ich tworzenia.
    if (device_) vkDeviceWaitIdle(device_);
    graphicsTimeline_.reset();
    transferTimeline_.reset();
    if (allocator_) { 
        vmaDestroyAllocator(allocator_); 
        allocator_ = VK_NULL_HANDLE; 
    }
    // Pamięć potoków zapisujemy na dysk, póki urządzenie jeszcze istnieje.
    pipelineCache_.saveAndDestroy();
    if (device_) {
        if (transferCommandPool_) vkDestroyCommandPool(device_, transferCommandPool_, nullptr);
        if (commandPool_) vkDestroyCommandPool(device_, commandPool_, nullptr);
        vkDestroyDevice(device_, nullptr);
    }
    if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (debugMessenger_) {
        auto func = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT");
        if (func) func(instance_, debugMessenger_, nullptr);
    }
    if (instance_) vkDestroyInstance(instance_, nullptr);
}

bool VulkanContext::initialize(const std::string& appName, bool enableValidationLayers, bool enableSynchronizationValidation) {
    try {
        appName_ = appName;
        validationLayersEnabled_ = enableValidationLayers;
        synchronizationValidationEnabled_ = enableValidationLayers && enableSynchronizationValidation;
        
        // Krok 1: Tworzenie instancji Vulkan (punkt startowy biblioteki).
        createInstance(appName);
        if (!validationLayersEnabled_)
            LOG_INFO("Walidacja Vulkan wyłączona (ENGINE_SYNC_VALIDATION=1 włącza tryb deweloperski)");
        
        // Krok 2: Uruchomienie narzędzia przechwytującego błędy walidacyjne sterownika.
        if (validationLayersEnabled_) {
            setupDebugMessenger();
        }
        // Etykiety i nazwy obiektów: funkcje rozszerzenia z instancji (ENGINE_DEBUG_LABELS=0 - wyłączone).
        if (const char* env = std::getenv("ENGINE_DEBUG_LABELS"); debugUtilsAvailable_ && !(env && env[0] == '0')) {
            vk::setDebugUtilsFunctions(
                reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(vkGetInstanceProcAddr(instance_, "vkCmdBeginDebugUtilsLabelEXT")),
                reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(vkGetInstanceProcAddr(instance_, "vkCmdEndDebugUtilsLabelEXT")),
                reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(vkGetInstanceProcAddr(instance_, "vkSetDebugUtilsObjectNameEXT")));
        }
        return true;
    } catch (const std::exception& e) {
        synchronizationValidationEnabled_ = false;
        LOG_CRITICAL("[VulkanContext] Initialization failed: {}", e.what());
        return false;
    }
}

void VulkanContext::createSurface(SDL_Window* window) {
    // Krok 3: Połączenie okna SDL z systemem okien Vulkana (powierzchnia rysowania Surface).
    if (!SDL_Vulkan_CreateSurface(window, instance_, nullptr, &surface_)) {
        throw std::runtime_error(std::string("nie udało się utworzyć powierzchni Vulkan w oknie SDL: ") + SDL_GetError());
    }
    
    // Krok 4: Wybór fizycznej karty graficznej (GPU) spełniającej wymagania silnika.
    pickPhysicalDevice();
    
    // Krok 5: Utworzenie urządzenia logicznego (Logical Device) reprezentującego nasze połączenie z wybranym GPU.
    createLogicalDevice();
    graphicsTimeline_ = std::make_unique<vk::QueueTimeline>(device_, graphicsQueue_);
    if (dedicatedTransferQueue_) transferTimeline_ = std::make_unique<vk::QueueTimeline>(device_, transferQueue_);
    
    // Krok 6: Tworzenie pul komend (Command Pools) do rejestrowania instrukcji przesyłanych na GPU.
    createCommandPool();
    if (dedicatedTransferQueue_) createTransferCommandPool();

    // Krok 6a: Pamięć skompilowanych potoków z poprzedniego uruchomienia (szybszy start).
    pipelineCache_.create(physicalDevice_, device_, appName_);

    // Krok 7: Inicjalizacja alokatora pamięci GPU (Vulkan Memory Allocator).
    // VMA automatycznie grupuje małe alokacje w większe bloki pamięci GPU, co drastycznie zwiększa wydajność.
    VmaAllocatorCreateInfo allocInfo{};
    allocInfo.physicalDevice = physicalDevice_;
    allocInfo.device = device_;
    allocInfo.instance = instance_;
    allocInfo.vulkanApiVersion = VK_API_VERSION_1_4;
    // Adresy buforów w pamięci GPU (vkGetBufferDeviceAddress) - wierzchołki dla struktur przyspieszających RT.
    if (rayQueryEnabled_) allocInfo.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    const VkResult allocatorResult = vmaCreateAllocator(&allocInfo, &allocator_);
    if (allocatorResult != VK_SUCCESS) {
        allocator_ = VK_NULL_HANDLE;
        throw std::runtime_error("nie udało się utworzyć alokatora VMA (VkResult " +
                                 std::to_string(static_cast<int>(allocatorResult)) + ")");
    }
}

void VulkanContext::createInstance(const std::string& appName) {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = appName.c_str();
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "engine3d";
    // Silnik wymaga Vulkan 1.4 (push descriptors, kopiowanie obrazów z CPU, synchronizacja 2 - bez wersji zapasowych).
    instanceApiVersion_ = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion(&instanceApiVersion_) != VK_SUCCESS) instanceApiVersion_ = VK_API_VERSION_1_0;
    if (instanceApiVersion_ < VK_API_VERSION_1_4) {
        throw std::runtime_error("Vulkan loader obsługuje tylko " + std::to_string(VK_API_VERSION_MAJOR(instanceApiVersion_)) +
                                 "." + std::to_string(VK_API_VERSION_MINOR(instanceApiVersion_)) +
                                 " - silnik wymaga Vulkan 1.4 (zaktualizuj sterownik karty i vulkan-loader)");
    }
    appInfo.apiVersion = VK_API_VERSION_1_4;

    // Pobieramy listę rozszerzeń instancji wymaganych przez SDL3 (np. integracja z systemem X11/Wayland/Windows).
    unsigned int sdlExtCount = 0;
    const char* const* sdlExts = SDL_Vulkan_GetInstanceExtensions(&sdlExtCount);
    std::vector<const char*> extensions(sdlExts, sdlExts + sdlExtCount);
    
    if (validationLayersEnabled_ && !checkValidationLayerSupport()) {
        if (synchronizationValidationEnabled_)
            throw std::runtime_error("Synchronization Validation wymaga VK_LAYER_KHRONOS_validation (zainstaluj Vulkan Validation Layers)");
        LOG_WARN("Brak VK_LAYER_KHRONOS_validation — walidacja Vulkan wyłączona");
        validationLayersEnabled_ = false;
    }
    const bool layerSettingsAvailable = validationLayersEnabled_ && supportsLayerSettings();
    if (synchronizationValidationEnabled_ && !layerSettingsAvailable)
        throw std::runtime_error("Synchronization Validation wymaga VK_EXT_layer_settings (zaktualizuj Vulkan Validation Layers)");
    if (layerSettingsAvailable) extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    // Przestrzenie barw HDR swapchaina (scRGB, HDR10) - opcjonalne; bez nich wyjście HDR jest niedostępne.
    {
        uint32_t count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateInstanceExtensionProperties(nullptr, &count, available.data());
        for (const auto& e : available) {
            // Etykiety przebiegów i nazwy obiektów (RenderDoc, Nsight, walidacja) - włączane zawsze, gdy są:
            // koszt to kilkadziesiąt wywołań na klatkę. Walidacja potrzebuje tego rozszerzenia do komunikatów.
            if (std::strcmp(e.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0) {
                extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
                debugUtilsAvailable_ = true;
            }
            if (std::strcmp(e.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME) == 0) {
                extensions.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
                hdrColorSpacesEnabled_ = true;
            }
        }
    }

    vk::ValidationLayerSettings settings(synchronizationValidationEnabled_);
    auto debugInfo = debugMessengerInfo(validationDiagnostics_.get());
    if (layerSettingsAvailable) debugInfo.pNext = settings.info();

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    if (validationLayersEnabled_) {
        createInfo.enabledLayerCount = static_cast<uint32_t>(kValidationLayers.size());
        createInfo.ppEnabledLayerNames = kValidationLayers.data();
        createInfo.pNext = &debugInfo; // Przechwytuje także błędy tworzenia/niszczenia instancji.
    }

    if (vkCreateInstance(&createInfo, nullptr, &instance_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć instancji Vulkan");
    }
}

// Rejestruje callback warstwy walidacji (funkcję rozszerzenia trzeba pobrać przez vkGetInstanceProcAddr - nie ma
// jej w zwykłej bibliotece Vulkana).
void VulkanContext::setupDebugMessenger() {
    auto info = debugMessengerInfo(validationDiagnostics_.get());
    auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
    if (!create || create(instance_, &info, nullptr, &debugMessenger_) != VK_SUCCESS)
        throw std::runtime_error("nie udało się uruchomić diagnostyki Vulkan (VK_EXT_debug_utils)");
    LOG_INFO("Walidacja Vulkan aktywna; Synchronization Validation: {}",
             synchronizationValidationEnabled_ ? "WŁĄCZONA (validate_sync)" : "wyłączona");
}

// Wybór karty graficznej: tylko urządzenia z Vulkan >= 1.3, wymaganymi funkcjami (dynamic rendering, bindless,
// timeline semaphore), kolejkami rysowania i prezentacji oraz swapchainem. Z pasujących - najpierw karta dedykowana
// (np. obok jest też programowy llvmpipe albo zintegrowane GPU), potem zintegrowana, na końcu reszta.
void VulkanContext::pickPhysicalDevice() {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr);
    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance_, &deviceCount, devices.data());

    auto typeRank = [](VkPhysicalDeviceType t) {
        switch (t) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
        default: return 3;   // CPU (llvmpipe) i inne
        }
    };
    int bestRank = 99;
    std::string rejected;
    for (const auto& device : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(device, &props);
        std::string why;
        if (props.apiVersion < VK_API_VERSION_1_4) why = "Vulkan < 1.4";
        if (why.empty() && !findQueueFamilies(device, surface_).isComplete()) why = "brak kolejek rysowania/prezentacji";
        if (why.empty()) {
            uint32_t extCount = 0;
            vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, nullptr);
            std::vector<VkExtensionProperties> exts(extCount);
            vkEnumerateDeviceExtensionProperties(device, nullptr, &extCount, exts.data());
            auto hasExt = [&](const char* need) {
                return std::any_of(exts.begin(), exts.end(), [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, need) == 0; });
            };
            for (const char* need : kDeviceExtensions) {
                if (!hasExt(need)) why = std::string("brak rozszerzenia ") + need;
            }
        }
        if (why.empty()) {
            VkPhysicalDeviceVulkan11Features f11{};
            f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
            VkPhysicalDeviceVulkan12Features f12{};
            f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
            f12.pNext = &f11;
            VkPhysicalDeviceVulkan13Features f13{};
            f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
            f13.pNext = &f12;
            VkPhysicalDeviceVulkan14Features f14{};
            f14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
            f14.pNext = &f13;
            VkPhysicalDeviceFeatures2 f2{};
            f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            f2.pNext = &f14;
            vkGetPhysicalDeviceFeatures2(device, &f2);
            if (!f14.pushDescriptor) why = "brak push descriptors";
            if (!f14.hostImageCopy) why = "brak kopiowania obrazów z CPU (hostImageCopy)";
            // Formaty obrazów kopiowanych z CPU (mgła wojny R8, GUI RGBA8) muszą to obsługiwać.
            for (VkFormat fmt : {VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8B8A8_UNORM}) {
                VkFormatProperties3 fp3{};
                fp3.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
                VkFormatProperties2 fp2{};
                fp2.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
                fp2.pNext = &fp3;
                vkGetPhysicalDeviceFormatProperties2(device, fmt, &fp2);
                if (!(fp3.optimalTilingFeatures & VK_FORMAT_FEATURE_2_HOST_IMAGE_TRANSFER_BIT)) why = "format bez kopiowania z CPU";
            }
            if (!f13.dynamicRendering || !f13.synchronization2 || !f12.timelineSemaphore || !f12.descriptorIndexing || !f12.runtimeDescriptorArray ||
                !f12.descriptorBindingPartiallyBound || !f12.descriptorBindingSampledImageUpdateAfterBind ||
                !f12.descriptorBindingUpdateUnusedWhilePending || !f12.shaderSampledImageArrayNonUniformIndexing) {
                why = "brak wymaganych funkcji (dynamic rendering / bindless / timeline semaphore)";
            }
            // Liczby 16-bitowe w shaderach: Slang zamienia f16tof32 (parametry materiału spakowane jako half) na typ
            // half - SPIR-V z możliwościami Float16 i Int16.
            if (!f12.shaderFloat16 || !f2.features.shaderInt16) why = "brak liczb 16-bitowych w shaderach (shaderFloat16/shaderInt16)";
            if (!f11.shaderDrawParameters) why = "brak shaderDrawParameters (SV_InstanceID w Slangu)";
            if (!f13.shaderDemoteToHelperInvocation) why = "brak shaderDemoteToHelperInvocation (discard w Slangu)";
        }
        if (!why.empty()) {
            rejected += std::string(" ") + props.deviceName + " (" + why + ");";
            continue;
        }
        const int rank = typeRank(props.deviceType);
        if (rank < bestRank) {
            bestRank = rank;
            physicalDevice_ = device;
        }
    }
    if (physicalDevice_ == VK_NULL_HANDLE) {
        throw std::runtime_error("nie znaleziono karty graficznej z Vulkan 1.4 i wymaganymi funkcjami:" + rejected);
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &props);
    // Kopiowanie z CPU do obrazu (hostImageCopy): obrazy aktualizowane w trakcie gry (mgła wojny, minimapa) trzymamy
    // stale w jednym układzie - do odczytu w shaderze, gdy sterownik pozwala w nim kopiować, inaczej GENERAL.
    {
        VkPhysicalDeviceHostImageCopyProperties hic{};
        hic.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_IMAGE_COPY_PROPERTIES;
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &hic;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &p2);   // najpierw liczba układów
        std::vector<VkImageLayout> dst(hic.copyDstLayoutCount);
        hic.pCopyDstLayouts = dst.data();
        hic.copySrcLayoutCount = 0;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &p2);
        const bool sampled = std::find(dst.begin(), dst.end(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) != dst.end();
        vk::setHostCopyLayout(sampled ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL);
    }

    VkPhysicalDeviceFeatures deviceFeatures;
    vkGetPhysicalDeviceFeatures(physicalDevice_, &deviceFeatures);
    tessellationSupported_ = (deviceFeatures.tessellationShader == VK_TRUE);
    LOG_INFO("[VulkanContext] GPU: {} (sterownik Vulkan {}.{}.{}, loader {}.{}.{}). Teselacja: {}", props.deviceName,
             VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion),
             VK_API_VERSION_MAJOR(instanceApiVersion_), VK_API_VERSION_MINOR(instanceApiVersion_),
             VK_API_VERSION_PATCH(instanceApiVersion_), tessellationSupported_ ? "tak" : "nie");
    if (!rejected.empty()) LOG_INFO("[VulkanContext] Pominięte urządzenia:{}", rejected);
}

// Urządzenie logiczne = "połączenie" z wybraną kartą: lista kolejek (grafika, prezentacja, transfer, compute - każda
// rodzina raz) i włączone funkcje. Funkcje opcjonalne włączamy tylko, gdy karta je ma; wymagane (dynamic rendering,
// synchronization2, bindless, push descriptors, hostImageCopy) sprawdził już wybór karty. Struktury funkcji z
// kolejnych wersji (1.2 -> 1.3 -> 1.4) łączy się łańcuchem pNext.
void VulkanContext::createLogicalDevice() {
    auto indices = findQueueFamilies(physicalDevice_, surface_);
    // Diagnostyczny punkt odniesienia do pomiarów na tej samej karcie.
    if (const char* disableTransfer = std::getenv("ENGINE_DISABLE_TRANSFER_QUEUE");
        disableTransfer && std::strcmp(disableTransfer, "1") == 0) {
        indices.transferFamily = indices.graphicsFamily;
    }

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    // Używamy std::set, aby wyeliminować duplikaty rodzin kolejek (często kolejka graficzna i prezentacji to ta sama rodzina).
    std::set<uint32_t> uniqueFamilies = {
        indices.graphicsFamily.value(), indices.presentFamily.value(), indices.transferFamily.value()
    };
    if (indices.computeFamily.value() != indices.graphicsFamily.value()) {
        uniqueFamilies.insert(indices.computeFamily.value());
    }
    float priority = 1.0f; // Priorytet kolejki (od 0.0 do 1.0) określający ważność wykonywanych na niej zadań.
    for (uint32_t family : uniqueFamilies) {
        VkDeviceQueueCreateInfo q{};
        q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        q.queueFamilyIndex = family;
        q.queueCount = 1;
        q.pQueuePriorities = &priority;
        queueCreateInfos.push_back(q);
    }

    // Włączamy filtrowanie anizotropowe (anisotropic filtering) poprawiające wygląd tekstur pod kątem.
    // Włączamy tylko funkcje, które GPU faktycznie wspiera (inaczej vkCreateDevice jest niepoprawne).
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physicalDevice_, &supported);
    VkPhysicalDeviceFeatures features{};
    features.samplerAnisotropy = supported.samplerAnisotropy;
    // fillModeNonSolid jest wymagany przez VK_POLYGON_MODE_LINE (tryb wireframe).
    features.fillModeNonSolid = supported.fillModeNonSolid;
    if (tessellationSupported_) {
        features.tessellationShader = VK_TRUE;
    }
    // depthClamp - mapy cieni: obiekty rzucające cień leżące przed bliską płaszczyzną kaskady (np. wzgórze
    // daleko w stronę słońca) nie są obcinane, tylko dociskane do niej, więc dalej rzucają cień.
    depthClampSupported_ = supported.depthClamp == VK_TRUE;
    features.depthClamp = supported.depthClamp;
    // Statystyki potoku (profiler GPU: ile pikseli i trójkątów policzył przebieg) - tylko diagnostyka.
    pipelineStatisticsSupported_ = supported.pipelineStatisticsQuery == VK_TRUE;
    features.pipelineStatisticsQuery = supported.pipelineStatisticsQuery;
    // Różne mieszanie celów jednego potoku - podgląd overdrawu (cel 1 G-Buffera dodaje, reszta nadpisuje).
    independentBlendSupported_ = supported.independentBlend == VK_TRUE;
    features.independentBlend = supported.independentBlend;
    // Liczby 16-bitowe w shaderach (wymagane przy wyborze karty - f16tof32 w Slangu używa typu half).
    features.shaderInt16 = VK_TRUE;
    // Liczby 64-bitowe - adresy buforów w shaderach RT (odczyt wierzchołków trafionego trójkąta po adresie).
    features.shaderInt64 = supported.shaderInt64;
    if (!supported.fillModeNonSolid) {
        LOG_WARN("[VulkanContext] karta nie obsługuje fillModeNonSolid - tryb siatki (wireframe) niedostępny");
    }

    // Funkcjonalności z wersji Vulkan 1.2 – kluczowe dla zaawansowanego bindowania tekstur.
    // Descriptor Indexing (Bindless Textures) pozwala nam przechowywać tablice tekstur w pamięci GPU
    // i odwoływać się do nich dynamicznie z poziomu shaderów bez ciągłego przełączania stanu.
    VkPhysicalDeviceVulkan12Features features12{};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    features12.descriptorIndexing = VK_TRUE;
    features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    features12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    features12.descriptorBindingPartiallyBound = VK_TRUE;
    features12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    features12.runtimeDescriptorArray = VK_TRUE;
    features12.timelineSemaphore = VK_TRUE;
    features12.shaderFloat16 = VK_TRUE;   // typ half w shaderach (sprawdzone przy wyborze karty)

    // Śledzenie promieni (opcjonalne): struktury przyspieszające (BVH trójkątów sceny budowane przez sterownik) i
    // zapytania o promień z dowolnego shadera (ray query - bez osobnego potoku RT). Potrzebne też adresy buforów
    // (budowa BVH czyta wierzchołki po adresie). ENGINE_RAYTRACING=0 - bez RT (porównanie, starsza karta).
    bool rtExtensions = false;
    {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, available.data());
        auto has = [&](const char* name) {
            return std::any_of(available.begin(), available.end(),
                               [&](const VkExtensionProperties& e) { return std::strcmp(e.extensionName, name) == 0; });
        };
        rtExtensions = has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && has(VK_KHR_RAY_QUERY_EXTENSION_NAME) &&
                       has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    }
    VkPhysicalDeviceAccelerationStructureFeaturesKHR supportedAs{};
    supportedAs.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    VkPhysicalDeviceRayQueryFeaturesKHR supportedRq{};
    supportedRq.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    supportedRq.pNext = &supportedAs;
    VkPhysicalDeviceVulkan12Features supported12{};
    supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    supported12.pNext = &supportedRq;
    if (rtExtensions) {
        VkPhysicalDeviceFeatures2 rtQuery{};
        rtQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        rtQuery.pNext = &supported12;
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &rtQuery);
    }
    const char* rtEnv = std::getenv("ENGINE_RAYTRACING");
    rayQueryEnabled_ = rtExtensions && supportedAs.accelerationStructure && supportedRq.rayQuery &&
                       supported12.bufferDeviceAddress && supported.shaderInt64 && !(rtEnv && rtEnv[0] == '0');
    VkPhysicalDeviceAccelerationStructureFeaturesKHR asFeatures{};
    asFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    asFeatures.accelerationStructure = VK_TRUE;
    VkPhysicalDeviceRayQueryFeaturesKHR rqFeatures{};
    rqFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    rqFeatures.pNext = &asFeatures;
    rqFeatures.rayQuery = VK_TRUE;
    if (rayQueryEnabled_) {
        features12.pNext = &rqFeatures;
        features12.bufferDeviceAddress = VK_TRUE;
        // Wyrównanie bufora roboczego budowy (scratch) - VulkanBuffer z tym wyrównaniem (renderer_raytracing.cpp).
        VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps{};
        asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 p2{};
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &asProps;
        vkGetPhysicalDeviceProperties2(physicalDevice_, &p2);
        accelerationScratchAlignment_ = std::max<VkDeviceSize>(asProps.minAccelerationStructureScratchOffsetAlignment, 16);
    }
    LOG_INFO("[VulkanContext] Śledzenie promieni (ray query): {}", rayQueryEnabled_ ? "tak" :
             rtExtensions ? "wyłączone" : "brak w karcie");

    // Funkcjonalności z wersji Vulkan 1.3 – dynamiczny rendering.
    // Dynamic Rendering eliminuje potrzebę tworzenia skomplikowanych i powolnych obiektów VkRenderPass i VkFramebuffer.
    // Dzięki temu możemy rysować bezpośrednio do tekstur i ekranu w bardzo prosty sposób (zbliżony do OpenGL/DirectX 12).
    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.pNext = &features12;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;   // vkCmdPipelineBarrier2 (vk::imageBarriers) - bariery z etapami przy każdym obrazie
    // discard w shaderze Slang to "demote" (piksel przestaje zapisywać, ale dalej liczy pochodne dla sąsiadów) - rdzeń 1.3.
    features13.shaderDemoteToHelperInvocation = VK_TRUE;
    // Slang czyta SV_InstanceID przez parametry rysowania (BaseInstance) - funkcja rdzenia 1.1, sprawdzona przy wyborze karty.
    VkPhysicalDeviceVulkan11Features features11{};
    features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    features11.pNext = features13.pNext;
    features11.shaderDrawParameters = VK_TRUE;
    features13.pNext = &features11;

    // Funkcje z rdzenia Vulkan 1.4. Wymagane (sprawdzone przy wyborze karty): push descriptors - deskryptory podawane
    // wprost przy rysowaniu, hostImageCopy - kopiowanie pikseli z CPU prosto do obrazu. Pozostałe włączamy, gdy są.
    VkPhysicalDeviceVulkan14Features supported14{};
    supported14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
    VkPhysicalDeviceFeatures2 query{};
    query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    query.pNext = &supported14;
    vkGetPhysicalDeviceFeatures2(physicalDevice_, &query);
    VkPhysicalDeviceVulkan14Features features14{};
    features14.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES;
    features14.pNext = &features13;
    features14.pushDescriptor = VK_TRUE;
    features14.hostImageCopy = VK_TRUE;
    features14.maintenance5 = supported14.maintenance5;
    features14.maintenance6 = supported14.maintenance6;
    features14.dynamicRenderingLocalRead = supported14.dynamicRenderingLocalRead;
    features14.indexTypeUint8 = supported14.indexTypeUint8;

    // Zgrubne cieniowanie (VRS) - opcjonalne rozszerzenie: potoki gładkich efektów (niebo, mgła) liczą shader raz na
    // blok 2 x 2 piksele (GraphicsPipelineBuilder::coarseShading). Włączamy tylko szybkość z potoku.
    bool shadingRateExtension = false;
    {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, available.data());
        for (const auto& e : available) {
            if (std::strcmp(e.extensionName, VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME) == 0) shadingRateExtension = true;
        }
    }
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR supportedRate{};
    supportedRate.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
    if (shadingRateExtension) {
        VkPhysicalDeviceFeatures2 rateQuery{};
        rateQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        rateQuery.pNext = &supportedRate;
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &rateQuery);
    }
    const char* vrsEnv = std::getenv("ENGINE_VRS");
    fragmentShadingRateEnabled_ = shadingRateExtension && supportedRate.pipelineFragmentShadingRate == VK_TRUE &&
                                  !(vrsEnv && vrsEnv[0] == '0');
    VkPhysicalDeviceFragmentShadingRateFeaturesKHR rateFeatures{};
    rateFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADING_RATE_FEATURES_KHR;
    rateFeatures.pNext = &features14;
    rateFeatures.pipelineFragmentShadingRate = VK_TRUE;
    const void* featureChain = fragmentShadingRateEnabled_ ? static_cast<const void*>(&rateFeatures) : &features14;

    // Odporność na błędy indeksów (VK_KHR_robustness2 / VK_EXT_robustness2): odczyt obrazu poza zakresem i pusty
    // deskryptor (nullDescriptor) dają zero zamiast śmieci albo zawieszenia karty. Na poziomie 2 także bufory - odczyt
    // poza buforem daje 0, zapis jest pomijany (wymaga starego robustBufferAccess, sprawdzanie granic przy każdym
    // odczycie). ENGINE_ROBUSTNESS=0|1|2 (domyślnie 1). To siatka bezpieczeństwa, nie zamiennik poprawnego kodu.
    const char* robustEnv = std::getenv("ENGINE_ROBUSTNESS");
    const int robustLevel = robustEnv ? std::clamp(std::atoi(robustEnv), 0, 2) : 1;
    const char* robustExtension = nullptr;
    {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, available.data());
        for (const auto& e : available) {
            if (std::strcmp(e.extensionName, VK_KHR_ROBUSTNESS_2_EXTENSION_NAME) == 0) robustExtension = VK_KHR_ROBUSTNESS_2_EXTENSION_NAME;
        }
        if (!robustExtension) {
            for (const auto& e : available) {
                if (std::strcmp(e.extensionName, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME) == 0) robustExtension = VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;
            }
        }
    }
    VkPhysicalDeviceRobustness2FeaturesKHR supportedRobust{};
    supportedRobust.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR;
    if (robustExtension && robustLevel > 0) {
        VkPhysicalDeviceFeatures2 robustQuery{};
        robustQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        robustQuery.pNext = &supportedRobust;
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &robustQuery);
    }
    VkPhysicalDeviceRobustness2FeaturesKHR robustFeatures{};
    robustFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_KHR;
    robustFeatures.pNext = const_cast<void*>(featureChain);
    robustFeatures.nullDescriptor = supportedRobust.nullDescriptor;
    robustFeatures.robustImageAccess2 = supportedRobust.robustImageAccess2;
    if (robustLevel >= 2 && supported.robustBufferAccess && supportedRobust.robustBufferAccess2) {
        robustFeatures.robustBufferAccess2 = VK_TRUE;
        features.robustBufferAccess = VK_TRUE;
    }
    const bool robustEnabled = robustExtension && robustLevel > 0 &&
                               (robustFeatures.nullDescriptor || robustFeatures.robustImageAccess2);
    if (robustEnabled) featureChain = &robustFeatures;
    LOG_INFO("[VulkanContext] Odporność (robustness2): {}", !robustEnabled ? "wyłączona" :
             robustFeatures.robustBufferAccess2 ? "obrazy, puste deskryptory i bufory" : "obrazy i puste deskryptory");

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = featureChain;
    createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = &features;
    // Rozszerzenia urządzenia: wymagane + opcjonalne VK_EXT_hdr_metadata (jasność ekranu HDR dla telewizora).
    std::vector<const char*> deviceExtensions = kDeviceExtensions;
    {
        uint32_t count = 0;
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, nullptr);
        std::vector<VkExtensionProperties> available(count);
        vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &count, available.data());
        for (const auto& e : available) {
            if (std::strcmp(e.extensionName, VK_EXT_HDR_METADATA_EXTENSION_NAME) == 0) {
                deviceExtensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
                hdrMetadataEnabled_ = true;
            }
        }
    }
    if (fragmentShadingRateEnabled_) deviceExtensions.push_back(VK_KHR_FRAGMENT_SHADING_RATE_EXTENSION_NAME);
    if (robustEnabled) deviceExtensions.push_back(robustExtension);
    if (rayQueryEnabled_) {
        deviceExtensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        deviceExtensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        deviceExtensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
    }
    createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();

    if (vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć urządzenia logicznego Vulkan");
    }
    
    vk::setFragmentShadingRateEnabled(fragmentShadingRateEnabled_);
    LOG_INFO("[VulkanContext] Zgrubne cieniowanie (VRS): {}", fragmentShadingRateEnabled_ ? "włączone" :
             (shadingRateExtension ? "wyłączone" : "brak obsługi w karcie"));

    // Pobieramy uchwyty do poszczególnych kolejek urządzenia logicznego.
    vkGetDeviceQueue(device_, indices.graphicsFamily.value(), 0, &graphicsQueue_);
    graphicsFamily_ = indices.graphicsFamily.value();
    transferFamily_ = indices.transferFamily.value();
    dedicatedTransferQueue_ = transferFamily_ != graphicsFamily_;
    vkGetDeviceQueue(device_, transferFamily_, 0, &transferQueue_);
    LOG_INFO("[VulkanContext] Kolejka uploadów siatek: {}",
             dedicatedTransferQueue_ ? "osobna rodzina transferowa" : "kolejka graficzna (brak osobnej rodziny)");
    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, families.data());
    graphicsTimestampValidBits_ = families.at(indices.graphicsFamily.value()).timestampValidBits;
    vkGetDeviceQueue(device_, indices.presentFamily.value(), 0, &presentQueue_);
}

// Pula buforów poleceń dla kolejki graficznej (z niej przydzielane są bufory klatek i polecenia jednorazowe).
void VulkanContext::createCommandPool() {
    auto indices = findQueueFamilies(physicalDevice_, surface_);
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    // Pula komend graficznych powiązana jest z indeksami rodziny graficznej.
    poolInfo.queueFamilyIndex = indices.graphicsFamily.value();
    // VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT zezwala na resetowanie pojedynczych buforów komend alokowanych z tej puli.
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć puli poleceń");
    }
}

// Osobna pula dla kolejki transferowej (uploady siatek) - pula jest przypisana do jednej rodziny kolejek.
void VulkanContext::createTransferCommandPool() {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = transferFamily_;
    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &transferCommandPool_) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć transferowej puli poleceń");
    }
}

} // namespace engine3d
