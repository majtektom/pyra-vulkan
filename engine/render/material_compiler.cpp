#include "render/material_compiler.h"

#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/push_constants.h"
#include "render/vulkan_util.h"
#include "render/shader_path.h"

#include "core/logger.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <vector>

namespace engine3d {

MaterialCompiler::MaterialCompiler(std::shared_ptr<VulkanContext> context, VkFormat colorFormat, VkFormat depthFormat)
    : context_(std::move(context)) {
    setFormats(colorFormat, depthFormat);
    // Set 0 i set 1 pochodzą ze wspólnych funkcji - te same układy tworzy renderer.
    descriptorSetLayout_ = createFrameDescriptorSetLayout(context_->device(), kBindlessTextureCount);
    boneDescriptorSetLayout_ = createBoneDescriptorSetLayout(context_->device());
}

MaterialCompiler::~MaterialCompiler() {
    abandonPendingVariants();
    collectAbandonedVariants(true);
    VkDevice device = context_->device();
    // Zwolnienie wszystkich skompilowanych potoków z pamięci podręcznej
    for (auto& pair : pipelineCache_) {
        vkDestroyPipeline(device, pair.second.pipeline, nullptr);
        vkDestroyPipelineLayout(device, pair.second.layout, nullptr);
    }
    for (auto& retired : retiredPipelines_) {
        vkDestroyPipeline(device, retired.pipeline.pipeline, nullptr);
        vkDestroyPipelineLayout(device, retired.pipeline.layout, nullptr);
    }
    // Zwolnienie układów deskryptorów
    vk::destroyDescriptorSetLayout(device, descriptorSetLayout_, boneDescriptorSetLayout_);
}

// Czy potok liczy światła sam (shared/lighting/surface_lighting.slang) - tylko wtedy ma dwa warianty oświetlenia. Nie robią tego:
// shadery G-Buffera, napisy i cząsteczki oraz potok "tylko głębokość".
bool MaterialCompiler::hasLightingVariants(const Material& material) {
    const bool transparent = material.blendMode != BlendMode::Disabled;
    if (writesGBuffer(material.shaderProgram) && !transparent) return false;
    return material.colorWrite && material.shaderProgram != "sprite" && material.shaderProgram != "particle";
}

const VulkanPipeline& MaterialCompiler::getOrCreatePipeline(const Material& materialData) {
    const bool variants = hasLightingVariants(materialData);
    PipelineKey key{materialData.shaderProgram, materialData.blendMode, materialData.depthTest, materialData.depthWrite,
                    materialData.cullMode, materialData.colorWrite, rareLighting_ && variants};

    // Zwrócenie potoku, jeśli jest już w pamięci podręcznej
    if (const auto found = pipelineCache_.find(key); found != pipelineCache_.end()) return found->second;

    // Wariant kompilowany w tle: odbieramy go (gdy jeszcze trwa - czekamy tylko na resztę kompilacji).
    if (const auto pending = pendingVariants_.find(key); pending != pendingVariants_.end()) {
        std::future<VulkanPipeline> result = std::move(pending->second);
        pendingVariants_.erase(pending);
        return pipelineCache_[key] = result.get();
    }

    const VulkanPipeline& pipeline = pipelineCache_[key] = buildPipeline(materialData, key.rareLighting, settings_);
    // Drugi wariant od razu w tle: pierwsze włączenie podglądu F6 albo RT kompilowałoby naraz wszystkie materiały sceny,
    // czyli zacięcie akurat wtedy, gdy ktoś chce coś zmierzyć. Pamięć potoków (VkPipelineCache) sama pilnuje wątków.
    if (variants) {
        PipelineKey other = key;
        other.rareLighting = !key.rareLighting;
        if (!pipelineCache_.contains(other) && !pendingVariants_.contains(other)) {
            pendingVariants_.emplace(other, std::async(std::launch::async, [this, material = materialData, rare = other.rareLighting, settings = settings_,
                                                                          generation = generation_.load()] {
                // Po kolei: materiały mają ten sam shader pikseli, więc następne biorą go z pamięci potoków. Naraz każdy wątek
                // kompilowałby go od zera.
                const std::lock_guard lock(backgroundBuild_);
                if (generation != generation_.load()) return VulkanPipeline{};   // ustawienia już się zmieniły - szkoda pracy
                return buildPipeline(material, rare, settings);
            }));
        }
    }
    return pipeline;
}

// Zmiana ustawień potoków (siatka, teselacja...): kompilacje w tle dotyczą już starych. Nie czekamy na nie - gotowe zniszczy
// collectGarbage. Żadna klatka ich nie używała.
void MaterialCompiler::abandonPendingVariants() {
    ++generation_;
    for (auto& [key, result] : pendingVariants_) abandonedVariants_.push_back(std::move(result));
    pendingVariants_.clear();
}

// Niszczy porzucone potoki, które skończyły się kompilować; wait - czeka też na pozostałe (zamknięcie programu).
void MaterialCompiler::collectAbandonedVariants(bool wait) {
    std::erase_if(abandonedVariants_, [&](std::future<VulkanPipeline>& result) {
        if (!wait && result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        try {
            const VulkanPipeline pipeline = result.get();
            vkDestroyPipeline(context_->device(), pipeline.pipeline, nullptr);
            vkDestroyPipelineLayout(context_->device(), pipeline.layout, nullptr);
        } catch (const std::exception& e) {
            LOG_WARN("Potok materiału w tle: {}", e.what());
        }
        return true;
    });
}

// Tworzy potok materiału w podanym wariancie oświetlenia. Bywa wołane z wątku w tle, dlatego zmienne ustawienia dostaje w kopii,
// a z pól klasy czyta tylko te, które się nie zmieniają (karta, układy deskryptorów).
VulkanPipeline MaterialCompiler::buildPipeline(const Material& materialData, bool rareLighting, const BuildSettings& settings) const {
    VkDevice device = context_->device();
    const std::string shaderName = materialData.shaderProgram.empty() ? "default" : materialData.shaderProgram;
    const std::string shaderDir = shaderPath(shaderName + "/");

    // Teselacja (teren): używana, gdy GPU ją obsługuje, jest włączona i shader ma etapy hull/domain.
    const std::string tescPath = shaderDir + shaderName + ".tesc.spv";
    const std::string tesePath = shaderDir + shaderName + ".tese.spv";
    const bool hasTessellation = settings.tessellation && context_->isTessellationSupported() &&
                                 std::filesystem::exists(tescPath) && std::filesystem::exists(tesePath);
    // Shader z teselacją, gdy jej nie ma (karta, ENGINE wyłączył): osobny vertex shader <nazwa>_no_tess (teren -
    // wysokość z siatki CPU, przemieszczenie - zwykła siatka bez reliefu).
    const bool noTess = !hasTessellation && std::filesystem::exists(shaderDir + shaderName + "_no_tess.vert.spv");
    const std::string vertShaderFile = noTess ? shaderName + "_no_tess" : shaderName;
    const std::string vertEntryPoint = noTess ? "vertexMainNoTess" : materialData.vertexEntryPoint;

    // Binarne pliki SPIR-V skompilowane przy budowaniu (slangc); moduły żyją do końca funkcji.
    const vk::ShaderModule vert(device, shaderDir + vertShaderFile + ".vert.spv");
    const vk::ShaderModule frag(device, shaderDir + shaderName + ".frag.spv");
    std::optional<vk::ShaderModule> tesc, tese;

    vk::GraphicsPipelineBuilder builder;
    builder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, vertEntryPoint.c_str());
    if (hasTessellation) {
        tesc.emplace(device, tescPath);
        tese.emplace(device, tesePath);
        builder.shader(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, *tesc, "hullMain")
            .shader(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, *tese, "domainMain")
            .patches(3);
    }
    // Stała, której dany shader nie ma (np. sprite), jest pomijana przez Vulkana.
    builder.shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, materialData.fragmentEntryPoint.c_str())
        .fragmentConstant(vk::kShaderConstantRareLighting, rareLighting);

    // Bufor 0: zwykłe wierzchołki (pozycja, normalna, kolor, UV). Bufor 1 zależy od rodzaju shadera:
    // - sprite / cząsteczki: dane NA INSTANCJĘ (instancing - wiele kopii jednym poleceniem rysowania),
    // - pozostałe: dane skórowania na wierzchołek (kości animacji szkieletowej).
    // Wszędzie tylko atrybuty czytane przez vertex shader (reszta to ostrzeżenie wydajnościowe walidacji).
    builder.vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()));
    if (materialData.shaderProgram == "sprite") {
        const VkVertexInputAttributeDescription attrs[] = {
            {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstanceData, posX)},       // pozycja + skala
            {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstanceData, r)},          // kolor modulacji
            {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SpriteInstanceData, uvOffsetU)},  // kafelek UV w atlasie
        };
        builder.vertexInput({1, sizeof(SpriteInstanceData), VK_VERTEX_INPUT_RATE_INSTANCE},
                            vk::filterVertexAttributes(vert.code(), attrs));
    } else if (materialData.shaderProgram == "particle") {
        const VkVertexInputAttributeDescription attrs[] = {
            {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ParticleInstanceData, posX)},     // pozycja + rozmiar
            {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(ParticleInstanceData, r)},        // kolor (z alfą)
        };
        builder.vertexInput({1, sizeof(ParticleInstanceData), VK_VERTEX_INPUT_RATE_INSTANCE},
                            vk::filterVertexAttributes(vert.code(), attrs));
    } else {
        builder.vertexInput(SkinVertex::bindingDescription(),
                            vk::filterVertexAttributes(vert.code(), SkinVertex::attributeDescriptions()));
    }

    // Rasteryzacja: wypełnianie (albo siatka w trybie wireframe) i odrzucanie ścian wg materiału.
    VkCullModeFlags cull = VK_CULL_MODE_BACK_BIT;   // domyślnie: odrzucanie tyłów trójkątów
    if (materialData.cullMode == CullMode::Disabled) cull = VK_CULL_MODE_NONE;
    else if (materialData.cullMode == CullMode::Front) cull = VK_CULL_MODE_FRONT_BIT;
    else if (materialData.cullMode == CullMode::FrontAndBack) cull = VK_CULL_MODE_FRONT_AND_BACK;
    builder.polygonMode(settings.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL).cull(cull);

    // Głębokość. Materiały z mieszaniem trafiają do TransparentPass, gdzie bufor głębokości jest tylko
    // do odczytu (równocześnie próbkuje go ocean) - zapis jest tam niedozwolony. LESS_OR_EQUAL zapobiega
    // migotaniu (z-fighting) na stykających się krawędziach przezroczystych obiektów.
    const bool transparent = materialData.blendMode != BlendMode::Disabled;
    builder.depth(materialData.depthTest, materialData.depthWrite && !transparent,
                  transparent ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS)
        .depthFormat(settings.depthFormat);

    // Cele koloru. Shader piszący G-Buffer (np. teren): 4 tekstury bez mieszania; inaczej jeden kolor (ekran).
    if (writesGBuffer(shaderName) && !transparent) {
        for (int a = 0; a < kGBufferAttachmentCount; ++a) {
            builder.colorFormat(gbufferAttachmentFormat(a),
                                settings.overdrawCount && a == 1 ? vk::BlendMode::Additive : vk::BlendMode::Opaque);
        }
    } else if (materialData.blendMode == BlendMode::Additive) {
        builder.colorFormat(settings.colorFormat, vk::BlendMode::Additive);        // ogień, wybuchy
    } else if (materialData.blendMode == BlendMode::Alpha) {
        builder.colorFormat(settings.colorFormat, vk::BlendMode::Alpha);
    } else if (!materialData.colorWrite) {
        // Potok "tylko głębokość" (wstępny zapis głębokości przezroczystych obiektów): mieszanie ZERO/ONE
        // zostawia kolor bufora bez zmian. Celowo nie colorWriteMask = 0 - sterownik NVIDIA 615 wysypuje się
        // przy kompilacji takiego potoku (SEGV w libnvidia-gpucomp).
        VkPipelineColorBlendAttachmentState keep{};
        keep.blendEnable = VK_TRUE;
        keep.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        keep.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        keep.colorBlendOp = VK_BLEND_OP_ADD;
        keep.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        keep.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        keep.alphaBlendOp = VK_BLEND_OP_ADD;
        keep.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                              VK_COLOR_COMPONENT_A_BIT;
        builder.colorFormat(settings.colorFormat).customBlend(keep);
    } else {
        builder.colorFormat(settings.colorFormat);   // nieprzezroczyste: nadpisanie koloru
    }

    // Układ: set 0 = dane klatki (z buforem materiałów), set 1 = macierze kości; push constants obiektu
    // (ObjectPushConstants: macierz + numer rekordu materiału, wszystkie etapy).
    VulkanPipeline pipeline;
    pipeline.layout = vk::createPipelineLayout(
        device, {descriptorSetLayout_, boneDescriptorSetLayout_}, sizeof(ObjectPushConstants),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
            VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
        "material " + shaderName);
    pipeline.pipeline = builder.build(device, pipeline.layout, "material " + shaderName);
    return pipeline;
}

// Potok, którego mogą jeszcze używać klatki w locie, nie jest niszczony od razu - czeka na wartość timeline grafiki
// z chwili oddania (collectGarbage zniszczy go, gdy GPU ją osiągnie).
void MaterialCompiler::retirePipeline(VulkanPipeline pipeline) {
    retiredPipelines_.push_back({pipeline,
        vk::ResourceRetirement(context_->graphicsTimeline().submittedValue())});
}

void MaterialCompiler::invalidatePipelinesForShader(const std::string& shaderName) {
    abandonPendingVariants();
    auto it = pipelineCache_.begin();
    while (it != pipelineCache_.end()) {
        // Jeśli nazwa shadera zgadza się ze zmienioną, usuwamy go z cache, zmuszając do rekompilacji przy następnym rysowaniu
        if (it->first.shaderName == shaderName || (shaderName.empty() && it->first.shaderName.empty())) {
            retirePipeline(it->second);
            it = pipelineCache_.erase(it);
        } else {
            ++it;
        }
    }
}

// Tryb siatki (linie zamiast wypełnienia) to inny stan potoku - zmiana unieważnia wszystkie potoki w pamięci.
void MaterialCompiler::setWireframe(bool enabled) {
    if (settings_.wireframe != enabled) {
        settings_.wireframe = enabled;
        invalidateAllPipelines();
    }
}

// Podgląd overdrawu: inne mieszanie celu 1 G-Buffera - stare potoki do zniszczenia, nowe zbudują się same.
void MaterialCompiler::setOverdrawCount(bool enabled) {
    if (settings_.overdrawCount != enabled) {
        settings_.overdrawCount = enabled;
        invalidateAllPipelines();
    }
}

// Oddaje wszystkie potoki do zniszczenia i czyści pamięć - przy następnym rysowaniu materiały zbudują je od nowa.
void MaterialCompiler::invalidateAllPipelines() {
    abandonPendingVariants();
    for (auto& pair : pipelineCache_) retirePipeline(pair.second);
    pipelineCache_.clear();
}

void MaterialCompiler::collectGarbage() {
    collectAbandonedVariants(false);
    const uint64_t completed = context_->graphicsTimeline().completedValue();
    VkDevice device = context_->device();
    std::erase_if(retiredPipelines_, [&](const RetiredPipeline& retired) {
        if (!retired.retirement.ready(completed)) return false;
        vkDestroyPipeline(device, retired.pipeline.pipeline, nullptr);
        vkDestroyPipelineLayout(device, retired.pipeline.layout, nullptr);
        return true;
    });
}

} // namespace engine3d
