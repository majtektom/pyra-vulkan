#pragma once

#include <cstdint>
#include <initializer_list>
#include <vulkan/vulkan.h>

namespace engine3d {

// Rozmiar tablicy tekstur bindless (binding 1 setu 0). Renderer i MaterialCompiler muszą używać tej samej wartości.
inline constexpr uint32_t kBindlessTextureCount = 1024;

/**
 * @brief Wspólne układy setów deskryptorów dla wszystkich potoków graficznych.
 *
 * Set 0 (dane klatki: UBO, tablica tekstur bindless, mapa cieni) i set 1 (macierze kości)
 * muszą mieć identyczne bindingi i flagi we wszystkich potokach - inaczej Vulkan odrzuci
 * binding setu przy rysowaniu albo shader odczyta złe dane. Dlatego layout tworzymy tylko tutaj,
 * a renderer i MaterialCompiler korzystają z tych samych funkcji.
 */

// Set 0: binding 0 = UBO klatki, binding 1 = bindlessTextureCount samplerów tekstur,
// binding 2 = mapa cieni. Flagi bindless: PARTIALLY_BOUND | UPDATE_AFTER_BIND | UPDATE_UNUSED_WHILE_PENDING.
[[nodiscard]] VkDescriptorSetLayout createFrameDescriptorSetLayout(VkDevice device, uint32_t bindlessTextureCount);

// Set 1: binding 0 = UBO z macierzami kości (animacja szkieletowa), podawany push descriptorem przy rysowaniu.
[[nodiscard]] VkDescriptorSetLayout createBoneDescriptorSetLayout(VkDevice device);

// Set z `count` samplerami obrazów (bindingi 0..count-1), podawany push descriptorem przy rysowaniu
// (GUI, napisy, przebieg końcowy: scena HDR + warstwa GUI). Layout nie wymaga puli ani setów per klatka.
[[nodiscard]] VkDescriptorSetLayout createPushSamplerSetLayout(VkDevice device, VkShaderStageFlags stages,
                                                              uint32_t count = 1);

// Set compute shadera kafli głębokości (test zasłonięcia, occlusion_culler.cpp): binding 0 = obraz głębokości
// (SAMPLED_IMAGE, odczyt Load), binding 1 = bufor wyników (STORAGE_BUFFER). Push descriptor.
[[nodiscard]] VkDescriptorSetLayout createDepthTilesSetLayout(VkDevice device);

// Set compute shaderów GTAO (ambient_occlusion.cpp, ao/gtao.slang): binding 0 i 1 = obrazy do odczytu (SAMPLED_IMAGE),
// binding 2 i 3 = obrazy do zapisu (STORAGE_IMAGE). Push descriptor; przebieg wypełnia tylko używane bindingi.
[[nodiscard]] VkDescriptorSetLayout createAoSetLayout(VkDevice device);

// Set compute shadera filtrowania mapy otoczenia (renderer_ibl.cpp, ibl/ibl_prefilter.slang): binding 0 = przechwycone
// niebo (COMBINED_IMAGE_SAMPLER, sześcian), binding 1 = poziom mip mapy docelowej (STORAGE_IMAGE). Push descriptor.
[[nodiscard]] VkDescriptorSetLayout createIblPrefilterSetLayout(VkDevice device);

// Set compute shadera z jednym obrazem do zapisu (binding 0 = STORAGE_IMAGE), np. tablica nieba (skydome_renderer.cpp).
// Push descriptor.
[[nodiscard]] VkDescriptorSetLayout createStorageImageSetLayout(VkDevice device);
// Set z jednym buforem do zapisu w compute (push descriptor) - listy świateł klastrów.
[[nodiscard]] VkDescriptorSetLayout createStorageBufferSetLayout(VkDevice device);
// Ogólny układ push descriptors: binding i ma typ types[i] (po jednym deskryptorze) w etapach stages; what - nazwa
// do komunikatu błędu. Na nim stoją wszystkie funkcje wyżej; przebiegi z wieloma zasobami (śledzenie promieni)
// wołają go wprost: createPushSetLayout(device, {STORAGE_IMAGE, SAMPLED_IMAGE, ...}, VK_SHADER_STAGE_COMPUTE_BIT, "...").
[[nodiscard]] VkDescriptorSetLayout createPushSetLayout(VkDevice device, std::initializer_list<VkDescriptorType> types,
                                                        VkShaderStageFlags stages, const char* what);

}  // namespace engine3d
