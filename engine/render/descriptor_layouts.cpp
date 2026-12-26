#include "render/descriptor_layouts.h"

#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

namespace engine3d {

namespace {

// Wspólny koniec każdej funkcji poniżej: VkDescriptorSetLayoutCreateInfo z podanych bindingów i flag, wyjątek z
// opisem przy błędzie. pNext - np. flagi bindingów tablicy bindless (set klatki).
VkDescriptorSetLayout createLayout(VkDevice device, const VkDescriptorSetLayoutBinding* bindings, uint32_t count,
                                   VkDescriptorSetLayoutCreateFlags flags, const char* what, const void* pNext = nullptr) {
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.pNext = pNext;
    layoutInfo.flags = flags;
    layoutInfo.bindingCount = count;
    layoutInfo.pBindings = bindings;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS) {
        throw std::runtime_error(std::string("nie udało się utworzyć układu deskryptorów: ") + what);
    }
    return layout;
}

// Układ push descriptors: binding i ma typ types[i] (po jednym deskryptorze) i jest widoczny w etapach stages.
// Wspólny rdzeń układów push descriptors: binding i = types[i], po jednym deskryptorze, w etapach stages.
VkDescriptorSetLayout createPushLayout(VkDevice device, const VkDescriptorType* types, uint32_t count,
                                       VkShaderStageFlags stages, const char* what) {
    std::vector<VkDescriptorSetLayoutBinding> bindings(count);
    for (uint32_t i = 0; i < count; ++i) bindings[i] = {i, types[i], 1, stages, nullptr};
    return createLayout(device, bindings.data(), count, VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT, what);
}

} // namespace

// Set 0 klatki (opis bindingów w descriptor_layouts.h i w komentarzach poniżej).
VkDescriptorSetLayout createFrameDescriptorSetLayout(VkDevice device, uint32_t bindlessTextureCount) {
    VkDescriptorSetLayoutBinding bindings[8] = {};

    // Binding 0: UBO klatki - kamera, światła, mgła (wszystkie etapy potoku; compute - mgła wolumetryczna).
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT |
                             VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;

    // Binding 1: tablica tekstur (bindless) - shader wybiera teksturę indeksem z push constants.
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = bindlessTextureCount;
    // Tablica tekstur także w kontroli teselacji: terrainEdgeTess czyta rozmiar mapy wysokości (odstęp tekseli);
    // w shaderze wierzchołków - ocean przesuwa siatkę mapami fal FFT.
    bindings[1].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT |
                             VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;

    // Binding 2: mapa cieni (sampler porównujący, poza tablicą bindless); compute - promienie słońca w mgle.
    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 3: macierze instancji (StructuredBuffer w shared/frame/instance_data.slang, czyta shared/object/instancing.slang) - osobny bufor na klatkę.
    bindings[3].binding = 3;
    bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[3].descriptorCount = 1;
    bindings[3].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    // Binding 4: mapa otoczenia do odbić (TextureCube, IBL - renderer_ibl.cpp); zapisywana raz przy starcie.
    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;

    // Binding 5: rekordy materiałów klatki (StructuredBuffer w shared/material/material_data.slang, GpuMaterialData) - shader
    // wybiera rekord numerem z push constants (materialIndex). Osobny bufor na klatkę, jak instancje.
    bindings[5].binding = 5;
    bindings[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[5].descriptorCount = 1;
    // Compute - śledzenie promieni czyta materiał trafionego obiektu (rt/rt_common.slang).
    bindings[5].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT |
                             VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;

    // Binding 6: światła sceny (StructuredBuffer<LightData> sceneLights w shared/frame/scene_lights.slang) - osobny bufor na klatkę.
    // Binding 7: listy świateł klastrów (shared/lighting/light_clusters.slang) - zapisuje je compute na początku klatki.
    for (uint32_t b = 6; b <= 7; ++b) {
        bindings[b].binding = b;
        bindings[b].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[b].descriptorCount = 1;
        bindings[b].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    }

    // UPDATE_UNUSED_WHILE_PENDING: nowe tekstury dopisujemy do setów używanych przez klatki w locie -
    // wolno ruszać tylko te elementy tablicy, których te klatki nie czytają.
    VkDescriptorBindingFlags bindingFlags[8] = {0,
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
            VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT,
        0, 0, 0, 0, 0, 0};
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsInfo{};
    flagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flagsInfo.bindingCount = 8;
    flagsInfo.pBindingFlags = bindingFlags;

    return createLayout(device, bindings, 8, VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, "dane klatki",
                        &flagsInfo);
}

// Set 1 kości: jeden UBO z macierzami dla shadera wierzchołków, podawany push descriptorem.
VkDescriptorSetLayout createBoneDescriptorSetLayout(VkDevice device) {
    return createPushSetLayout(device, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER}, VK_SHADER_STAGE_VERTEX_BIT, "kości");
}

// count samplerów obrazów (bindingi 0..count-1) w etapach stages - GUI, napisy, przebieg końcowy.
VkDescriptorSetLayout createPushSamplerSetLayout(VkDevice device, VkShaderStageFlags stages, uint32_t count) {
    const std::vector<VkDescriptorType> types(count, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    return createPushLayout(device, types.data(), count, stages, "push descriptors samplerów");
}

// GTAO: dwa obrazy do odczytu (głębokość/normalne albo surowe AO) i dwa do zapisu.
VkDescriptorSetLayout createAoSetLayout(VkDevice device) {
    return createPushSetLayout(device,
                            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                             VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
                            VK_SHADER_STAGE_COMPUTE_BIT, "GTAO");
}

// Filtrowanie mapy otoczenia: przechwycone niebo (sześcian z samplerem) -> poziom mip mapy docelowej.
VkDescriptorSetLayout createIblPrefilterSetLayout(VkDevice device) {
    return createPushSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE},
                            VK_SHADER_STAGE_COMPUTE_BIT, "filtrowanie mapy otoczenia");
}

// Jeden obraz do zapisu w compute (np. tablica nieba).
VkDescriptorSetLayout createStorageImageSetLayout(VkDevice device) {
    return createPushSetLayout(device, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}, VK_SHADER_STAGE_COMPUTE_BIT, "obraz do zapisu");
}

// Jeden bufor do zapisu w compute (RWStructuredBuffer, binding 0), podawany przez push descriptor - np. listy
// świateł klastrów (lighting/light_cluster_build.slang).
VkDescriptorSetLayout createStorageBufferSetLayout(VkDevice device) {
    return createPushSetLayout(device, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER}, VK_SHADER_STAGE_COMPUTE_BIT, "bufor do zapisu");
}

// Układ push descriptors z listy typów (opis w nagłówku).
VkDescriptorSetLayout createPushSetLayout(VkDevice device, std::initializer_list<VkDescriptorType> types,
                                          VkShaderStageFlags stages, const char* what) {
    return createPushLayout(device, types.begin(), static_cast<uint32_t>(types.size()), stages, what);
}

// Kafle głębokości (test zasłonięcia): obraz głębokości do odczytu -> bufor wyników.
VkDescriptorSetLayout createDepthTilesSetLayout(VkDevice device) {
    return createPushSetLayout(device, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER},
                            VK_SHADER_STAGE_COMPUTE_BIT, "kafle głębokości");
}

}  // namespace engine3d
