#pragma once
#include <type_traits>

#include "render/backend/debug_utils.h"
#include "render/backend/vk_check.h"

#include <cstdint>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>

#include "core/types.h"

namespace engine3d {

/**
 * @brief Moduł narzędziowy Vulkan (Vulkan Utilities).
 * 
 * Zbiór pomocniczych funkcji owijających powtarzalne, niskopoziomowe operacje API Vulkan.
 * Pomaga w zarządzaniu pamięcią GPU, ładowaniu shaderów, tworzeniu buforów oraz
 * manipulacji układem tekstur (transitions) i próbkowaniu (samplers).
 */
namespace vk {

/**
 * @brief Wczytuje cały plik binarny (np. skompilowany shader SPIR-V) z dysku.
 * @param path Ścieżka do pliku.
 * @return Wektor bajtów zawierający zawartość pliku.
 */
[[nodiscard]] std::vector<char> readFile(const std::string& path);

/**
 * @brief Konwertuje surowe dane SPIR-V na obiekt modułu shadera Vulkan (VkShaderModule).
 * @param device Logiczne urządzenie Vulkan.
 * @param code Dane binarne shadera SPIR-V.
 * @return Uchwyt VkShaderModule.
 */
[[nodiscard]] VkShaderModule createShaderModule(VkDevice device, const std::vector<char>& code);

/**
 * @brief Zostawia tylko te atrybuty wierzchołka, które vertex shader faktycznie czyta.
 *
 * Kompilator usuwa nieużywane wejścia z SPIR-V, a pipeline'y dostają pełny układ Vertex
 * (lokacje 0–3). Atrybuty bez odpowiadającego wejścia shadera są dozwolone, ale warstwa
 * walidacyjna zgłasza je jako ostrzeżenie wydajnościowe — GPU i tak pobiera te dane.
 * Lokacje wejść są odczytywane bezpośrednio z kodu SPIR-V (OpVariable Input + Location).
 * Gdy kod nie jest poprawnym SPIR-V, zwraca atrybuty bez zmian.
 */
[[nodiscard]] std::vector<VkVertexInputAttributeDescription> filterVertexAttributes(
    const std::vector<char>& vertexSpirv,
    const VkVertexInputAttributeDescription* attributes,
    size_t attributeCount);

// Wersja dla tablicy/wektora atrybutów: zostawia tylko atrybuty, które shader wierzchołków (SPIR-V) naprawdę czyta.
template <typename Container>
[[nodiscard]] std::vector<VkVertexInputAttributeDescription> filterVertexAttributes(
    const std::vector<char>& vertexSpirv, const Container& attributes) {
    return filterVertexAttributes(vertexSpirv, std::data(attributes), std::size(attributes));
}

/**
 * @brief Bariera obrazu w stylu synchronizacji 2 (Vulkan 1.3): każdy obraz ma własne etapy i dostępy.
 *
 * Bariera mówi GPU: "zanim etapy dst zaczną dostęp dstAccess do obrazu, muszą skończyć się zapisy srcAccess
 * z etapów src - i przy okazji zmień układ obrazu z oldLayout na newLayout". Pola z nazwami (C++20) czyta się jak
 * zdanie, np. {.image = img, .oldLayout = ..., .newLayout = ..., .srcStage = ..., .srcAccess = ..., ...}.
 */
struct ImageBarrier {
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout newLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 srcStage = VK_PIPELINE_STAGE_2_NONE;   // etapy, które muszą skończyć pracę
    VkAccessFlags2 srcAccess = VK_ACCESS_2_NONE;                 // ich zapisy, które mają być widoczne
    VkPipelineStageFlags2 dstStage = VK_PIPELINE_STAGE_2_NONE;   // etapy, które czekają
    VkAccessFlags2 dstAccess = VK_ACCESS_2_NONE;                 // jak będą korzystać z obrazu
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t baseMip = 0;
    uint32_t mipCount = VK_REMAINING_MIP_LEVELS;
    uint32_t baseLayer = 0;
    uint32_t layerCount = VK_REMAINING_ARRAY_LAYERS;
};
// Jedno polecenie vkCmdPipelineBarrier2 dla wielu obrazów.
void imageBarriers(VkCommandBuffer cmd, const ImageBarrier* barriers, uint32_t count);
inline void imageBarrier(VkCommandBuffer cmd, const ImageBarrier& barrier) { imageBarriers(cmd, &barrier, 1); }
// Mipmapy: poziom 0 (już wgrany, w układzie TRANSFER_DST) jest kolejno zmniejszany o połowę (vkCmdBlitImage) do
// poziomów 1..mipLevels-1. Na końcu wszystkie poziomy są w układzie do odczytu w shaderze.
void generateMipmaps(VkCommandBuffer cmd, VkImage image, uint32_t width, uint32_t height, uint32_t mipLevels);
// Niszczenie obiektów urządzenia przy sprzątaniu: obiekt jest niszczony tylko, jeśli istnieje, a uchwyt wraca do
// VK_NULL_HANDLE - drugie wywołanie (np. cleanup po nieudanej inicjalizacji albo przed odtworzeniem potoku) nic
// nie robi. Jeden szablon dla każdego typu uchwytu: typ bierze się z funkcji niszczącej Vulkana
// (void vkDestroyX(VkDevice, X, const VkAllocationCallbacks*)), więc pomylenie uchwytów nie skompiluje się.
// Przykład: vk::destroyHandles(device, vkDestroySampler, samplerA_, samplerB_).
template <class Handle, class... Handles>
void destroyHandles(VkDevice device, void (*destroy)(VkDevice, Handle, const VkAllocationCallbacks*), Handles&... handles) {
    static_assert((std::is_same_v<Handles, Handle> && ...), "uchwyty muszą mieć typ niszczony przez tę funkcję");
    ((handles != VK_NULL_HANDLE ? destroy(device, handles, nullptr) : void()), ...);
    ((handles = VK_NULL_HANDLE), ...);
}
// Najczęstsze przypadki pod czytelnymi nazwami: vk::destroyPipeline(device, a_, b_, c_).
template <class... Handles> void destroyPipeline(VkDevice device, Handles&... handles) {
    destroyHandles(device, vkDestroyPipeline, handles...);
}
template <class... Handles> void destroyPipelineLayout(VkDevice device, Handles&... handles) {
    destroyHandles(device, vkDestroyPipelineLayout, handles...);
}
template <class... Handles> void destroyDescriptorSetLayout(VkDevice device, Handles&... handles) {
    destroyHandles(device, vkDestroyDescriptorSetLayout, handles...);
}
// Opis jednego deskryptora obrazu (tekstura z samplerem, obraz do próbkowania albo do zapisu z compute) pod
// bindingiem binding. dstSet - set do vkUpdateDescriptorSets (dla push descriptors zostaje pusty), arrayElement -
// miejsce w tablicy (bindless). Jedno miejsce zamiast ręcznego wypełniania VkWriteDescriptorSet w każdym przebiegu.
inline VkWriteDescriptorSet imageWrite(uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo* info,
                                       VkDescriptorSet dstSet = VK_NULL_HANDLE, uint32_t arrayElement = 0) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = dstSet;
    w.dstBinding = binding;
    w.dstArrayElement = arrayElement;
    w.descriptorType = type;
    w.descriptorCount = 1;
    w.pImageInfo = info;
    return w;
}
// Opis jednego deskryptora bufora (uniform albo storage buffer) - jak imageWrite.
inline VkWriteDescriptorSet bufferWrite(uint32_t binding, VkDescriptorType type, const VkDescriptorBufferInfo* info,
                                        VkDescriptorSet dstSet = VK_NULL_HANDLE) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = dstSet;
    w.dstBinding = binding;
    w.descriptorType = type;
    w.descriptorCount = 1;
    w.pBufferInfo = info;
    return w;
}
// Opis struktury przyspieszającej (TLAS) dla śledzenia promieni - jej uchwyt jest w strukturze pNext (as).
inline VkWriteDescriptorSet accelerationStructureWrite(uint32_t binding,
                                                       const VkWriteDescriptorSetAccelerationStructureKHR* as) {
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.pNext = as;
    w.dstBinding = binding;
    w.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    w.descriptorCount = 1;
    return w;
}

// Push descriptors (Vulkan 1.4): deskryptory podawane wprost w buforze poleceń, bez puli i setów.
// Set w layoucie potoku musi mieć flagę VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT.
void pushDescriptorSet(VkCommandBuffer cmd, VkPipelineBindPoint bindPoint, VkPipelineLayout layout, uint32_t set,
                       uint32_t count, const VkWriteDescriptorSet* writes);
// Tekstury (combined image sampler) do kolejnych bindingów 0..count-1 setu (potok graficzny).
void pushImageSamplers(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t set, const VkDescriptorImageInfo* images,
                       uint32_t count);
// Kopiowanie z CPU do obrazu (Vulkan 1.4, hostImageCopy): piksele trafiają do obrazu bez bufora pośredniego,
// bez poleceń GPU i bez czekania na kolejkę. Obraz musi mieć VK_IMAGE_USAGE_HOST_TRANSFER_BIT i nie może być
// w tej chwili używany przez GPU. hostCopyLayout() - układ, w którym takie obrazy żyją stale (i są próbkowane).
void setHostCopyLayout(VkImageLayout layout);   // VulkanContext przy wyborze karty
VkImageLayout hostCopyLayout();
// Pierwsze przejście nowego obrazu (UNDEFINED) do hostCopyLayout() - na CPU, bez bufora poleceń.
void hostTransitionToCopyLayout(VkDevice device, VkImage image, uint32_t mipLevels = 1);
// Kopia pikseli (ciasno upakowanych) do poziomu mip obrazu 2D w układzie hostCopyLayout().
void hostCopyToImage(VkDevice device, VkImage image, const void* pixels, uint32_t width, uint32_t height, uint32_t mip = 0);
// Etykiety przebiegów i nazwy obiektów (vk::DebugLabel, vk::setObjectName): render/backend/debug_utils.h.

// Bariera pamięci (bufory, wszystkie zasoby) - np. po kopiowaniu danych do bufora wierzchołków.
void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                   VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess);

/**
 * @brief Zmienia układ pamięci obrazu (Transition Image Layout) za pomocą barier potoku (Pipeline Barriers).
 * 
 * Obrazy w GPU mogą mieć różne układy zoptymalizowane pod konkretne operacje (np. 
 * TRANSFER_DST_OPTIMAL do szybkiego zapisywania danych, SHADER_READ_ONLY_OPTIMAL do 
 * wydajnego próbkowania w shaderach). Przejście (transition) informuje GPU o zmianie 
 * przeznaczenia zasobu, aby mogło ono przeorganizować dane w pamięci podręcznej (cache).
 */
/**
 * @brief Jednorazowy bufor poleceń (inicjalizacja zasobów): begin -> nagranie -> end (wysyła i CZEKA na GPU).
 * Tylko poza pętlą klatki - CPU czeka na wartość timeline tego zgłoszenia.
 */
VkCommandBuffer beginOneTimeCommands(VkDevice device, VkCommandPool pool);
void endOneTimeCommands(VkDevice device, VkCommandPool pool, VkQueue queue, VkCommandBuffer cmd);

void transitionImageLayout(
    VkDevice device,
    VkCommandPool commandPool,
    VkQueue graphicsQueue,
    VkImage image,
    VkFormat format,
    VkImageLayout oldLayout,
    VkImageLayout newLayout,
    uint32_t mipLevels
);

/**
 * @brief Tworzy sampler z konfigurowalnym filtrowaniem (TextureFilter).
 */
// mipLevels ogranicza, jak małe poziomy mipmap wolno czytać; kAllMipLevels - bez ograniczenia (sampler wspólny dla wielu tekstur).
inline constexpr uint32_t kAllMipLevels = 1000;   // = VK_LOD_CLAMP_NONE
[[nodiscard]] VkSampler createSampler(VkDevice device, VkPhysicalDevice physicalDevice, uint32_t mipLevels, TextureFilter filter, AddressMode addressMode = AddressMode::Repeat);

/**
 * @brief Tworzy sampler z ucinaniem krawędzi (CLAMP_TO_EDGE) - przydatny przy fontach i skyboxach.
 */
// filter: LINEAR (wygładzanie) albo NEAREST (odczyt dokładnie jednego teksela - np. G-Buffer).
[[nodiscard]] VkSampler createClampSampler(VkDevice device, VkFilter filter = VK_FILTER_LINEAR);

}  // namespace vk
}  // namespace engine3d
