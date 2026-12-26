#include "render/pipeline_builder.h"
#include "core/env.h"
#include "render/backend/pipeline_cache.h"

#include <stdexcept>

#include "render/vulkan_util.h"

namespace engine3d::vk {

ShaderModule::ShaderModule(VkDevice device, const std::string& spvPath)
    : device_(device), code_(readFile(spvPath)), module_(createShaderModule(device, code_)) {}

ShaderModule::~ShaderModule() {
    if (module_ != VK_NULL_HANDLE) vkDestroyShaderModule(device_, module_, nullptr);
}

namespace {

// Mieszanie koloru: wynik = src * czynnikSrc + dst * czynnikDst. Alpha: src*a + dst*(1-a); Premultiplied: kolor już
// pomnożony przez alfę, więc src*1 + dst*(1-a); Additive: src*a + dst (światło, ogień - tylko rozjaśnia).
VkPipelineColorBlendAttachmentState blendState(BlendMode mode) {
    VkPipelineColorBlendAttachmentState s{};
    s.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (mode == BlendMode::Opaque) return s;

    s.blendEnable = VK_TRUE;
    s.colorBlendOp = VK_BLEND_OP_ADD;
    s.alphaBlendOp = VK_BLEND_OP_ADD;
    switch (mode) {
        case BlendMode::Alpha:          // kolor: src * a + dst * (1 - a); alfa: a + dst * (1 - a) - pokrycie
            // Alfa celu ma znaczenie w warstwie GUI (czysta = 0): kumuluje pokrycie wszystkich warstw, a kolor
            // jest wtedy przemnożony przez alfę - przebieg końcowy nakłada ją na scenę wzorem "over".
            s.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            s.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            s.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            s.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case BlendMode::Premultiplied:  // src + dst * (1 - a)
            s.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            s.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            s.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            s.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case BlendMode::Additive:       // src * a + dst
            s.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            s.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            s.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            s.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
        case BlendMode::Opaque:
            break;
    }
    return s;
}

} // namespace

// Ustawienia domyślne potoku - podaje się potem tylko różnice: trójkąty, wypełnienie, cull BACK, głębokość LESS z
// zapisem, bez mieszania, viewport i scissor dynamiczne (ustawiane przy rysowaniu, więc zmiana okna nie wymaga nowego potoku).
GraphicsPipelineBuilder::GraphicsPipelineBuilder() {
    inputAssembly_.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly_.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    tessellation_.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;

    rasterizer_.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer_.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer_.lineWidth = 1.0f;
    rasterizer_.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer_.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    depthStencil_.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil_.depthTestEnable = VK_TRUE;
    depthStencil_.depthWriteEnable = VK_TRUE;
    depthStencil_.depthCompareOp = VK_COMPARE_OP_LESS;
    depthStencil_.maxDepthBounds = 1.0f;

    dynamicStates_ = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::shader(VkShaderStageFlagBits stage, VkShaderModule module,
                                                         const char* entry) {
    VkPipelineShaderStageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage = stage;
    info.module = module;
    info.pName = entry;
    stages_.push_back(info);
    return *this;
}

// Zapamiętuje wartość stałej specjalizacji; podana drugi raz (ten sam builder, inny wariant) zastępuje poprzednią.
GraphicsPipelineBuilder& GraphicsPipelineBuilder::fragmentConstant(uint32_t id, bool value) {
    const VkBool32 data = value ? VK_TRUE : VK_FALSE;
    for (size_t i = 0; i < constantEntries_.size(); ++i) {
        if (constantEntries_[i].constantID != id) continue;
        constantValues_[i] = data;
        return *this;
    }
    constantEntries_.push_back({id, static_cast<uint32_t>(constantValues_.size() * sizeof(VkBool32)), sizeof(VkBool32)});
    constantValues_.push_back(data);
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::shaders(VkShaderModule vert, VkShaderModule frag) {
    shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain");
    return shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, "fragmentMain");
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::vertexInput(
    const VkVertexInputBindingDescription& binding, const VkVertexInputAttributeDescription* attributes, uint32_t count) {
    bindings_.push_back(binding);
    attributes_.insert(attributes_.end(), attributes, attributes + count);
    return *this;
}

// Jak składać wierzchołki: trójkąty (domyślnie), linie, punkty, paski.
GraphicsPipelineBuilder& GraphicsPipelineBuilder::topology(VkPrimitiveTopology topology) {
    inputAssembly_.topology = topology;
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::patches(uint32_t controlPoints) {
    inputAssembly_.topology = VK_PRIMITIVE_TOPOLOGY_PATCH_LIST;
    tessellation_.patchControlPoints = controlPoints;
    return *this;
}

// Które strony trójkątów odrzucać (zwykle tylne) i która kolejność wierzchołków oznacza przód.
GraphicsPipelineBuilder& GraphicsPipelineBuilder::cull(VkCullModeFlags mode, VkFrontFace front) {
    rasterizer_.cullMode = mode;
    rasterizer_.frontFace = front;
    return *this;
}

// Wypełnianie trójkątów albo same krawędzie (VK_POLYGON_MODE_LINE - tryb siatki).
GraphicsPipelineBuilder& GraphicsPipelineBuilder::polygonMode(VkPolygonMode mode) {
    rasterizer_.polygonMode = mode;
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::depthBias(float constantFactor, float slopeFactor) {
    rasterizer_.depthBiasEnable = VK_TRUE;
    rasterizer_.depthBiasConstantFactor = constantFactor;
    rasterizer_.depthBiasSlopeFactor = slopeFactor;
    return *this;
}

// Przycinanie głębokości zamiast odrzucania za płaszczyznami near/far - tylko dla kaskad słońca (casterzy przed
// kamerą cienia nie znikają); w perspektywie psuje obcinanie.
GraphicsPipelineBuilder& GraphicsPipelineBuilder::depthClamp(bool enable) {
    rasterizer_.depthClampEnable = enable ? VK_TRUE : VK_FALSE;
    return *this;
}

// Test głębokości (czy piksel jest bliżej niż zapisany), zapis głębokości i funkcja porównania (np. LESS_OR_EQUAL).
GraphicsPipelineBuilder& GraphicsPipelineBuilder::depth(bool test, bool write, VkCompareOp compare) {
    depthStencil_.depthTestEnable = test ? VK_TRUE : VK_FALSE;
    depthStencil_.depthWriteEnable = write ? VK_TRUE : VK_FALSE;
    depthStencil_.depthCompareOp = compare;
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::colorFormat(VkFormat format, BlendMode blend) {
    colorFormats_.push_back(format);
    blends_.push_back(blendState(blend));
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::customBlend(const VkPipelineColorBlendAttachmentState& state) {
    if (!blends_.empty()) blends_.back() = state;
    return *this;
}

// Format bufora głębokości (dynamic rendering - potok musi znać formaty załączników z góry).
GraphicsPipelineBuilder& GraphicsPipelineBuilder::depthFormat(VkFormat format) {
    depthFormat_ = format;
    return *this;
}

GraphicsPipelineBuilder& GraphicsPipelineBuilder::dynamic(VkDynamicState state) {
    dynamicStates_.push_back(state);
    return *this;
}

// Blok pikseli z jednym wynikiem shadera (patrz opis w nagłówku); rozmiary poza 1/2/4 zaokrąglamy w dół.
GraphicsPipelineBuilder& GraphicsPipelineBuilder::coarseShading(uint32_t width, uint32_t height) {
    auto allowed = [](uint32_t v) { return v >= 4 ? 4u : (v >= 2 ? 2u : 1u); };
    shadingRate_ = {allowed(width), allowed(height)};
    return *this;
}

namespace {
bool gFragmentShadingRate = false;   // stan dla całego procesu - silnik ma jedno urządzenie (jak pipelineCache())
}

// Włącza/wyłącza zgrubne cieniowanie dla potoków tworzonych od tej chwili (VulkanContext po vkCreateDevice).
void setFragmentShadingRateEnabled(bool enabled) { gFragmentShadingRate = enabled; }
// Czy coarseShading w ogóle zadziała (karta + ENGINE_VRS) - do logu i porównań.
bool fragmentShadingRateEnabled() { return gFragmentShadingRate; }

namespace {
bool gCoarseShadingActive = env::flag("ENGINE_VRS").value_or(true);
}
// Wybór potoku zgrubnego w trakcie gry (patrz nagłówek).
void setCoarseShadingActive(bool active) { gCoarseShadingActive = active; }
// Czy dodatki mają teraz rysować potokiem zgrubnym (i czy karta go ma).
bool coarseShadingActive() { return gCoarseShadingActive && gFragmentShadingRate; }
// Czy gładkie tło wolno liczyć zgrubnie (patrz nagłówek).
bool coarseShadingWanted() { return gCoarseShadingActive; }

VkPipeline GraphicsPipelineBuilder::build(VkDevice device, VkPipelineLayout layout, const std::string& name) const {
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings_.size());
    vertexInput.pVertexBindingDescriptions = bindings_.data();
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes_.size());
    vertexInput.pVertexAttributeDescriptions = attributes_.data();

    // Viewport i scissor są dynamiczne - tu tylko ich liczba.
    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // Bez celu głębokości test głębokości nie ma sensu (walidacja i tak go ignoruje) - wyłączamy jawnie.
    VkPipelineDepthStencilStateCreateInfo depthStencil = depthStencil_;
    if (depthFormat_ == VK_FORMAT_UNDEFINED) {
        depthStencil.depthTestEnable = VK_FALSE;
        depthStencil.depthWriteEnable = VK_FALSE;
    }

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = static_cast<uint32_t>(blends_.size());
    colorBlending.pAttachments = blends_.data();

    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates_.size());
    dynamicState.pDynamicStates = dynamicStates_.data();

    // Dynamic rendering: zamiast render passa potok zna tylko formaty celów.
    VkPipelineRenderingCreateInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    renderingInfo.colorAttachmentCount = static_cast<uint32_t>(colorFormats_.size());
    renderingInfo.pColorAttachmentFormats = colorFormats_.data();
    renderingInfo.depthAttachmentFormat = depthFormat_;

    // Zgrubne cieniowanie: stała szybkość z potoku; kombinatory KEEP - bez szybkości z trójkątów i z obrazu-mapy.
    VkPipelineFragmentShadingRateStateCreateInfoKHR shadingRate{};
    shadingRate.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
    shadingRate.fragmentSize = shadingRate_;
    shadingRate.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
    shadingRate.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
    if (gFragmentShadingRate && (shadingRate_.width > 1 || shadingRate_.height > 1)) {
        renderingInfo.pNext = &shadingRate;
    }

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &renderingInfo;
    const VkSpecializationInfo constants{static_cast<uint32_t>(constantEntries_.size()), constantEntries_.data(),
                                         constantValues_.size() * sizeof(VkBool32), constantValues_.data()};
    std::vector<VkPipelineShaderStageCreateInfo> stages = stages_;
    for (auto& stage : stages) {
        if (stage.stage == VK_SHADER_STAGE_FRAGMENT_BIT && !constantEntries_.empty()) stage.pSpecializationInfo = &constants;
    }
    info.stageCount = static_cast<uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &inputAssembly_;
    info.pTessellationState = inputAssembly_.topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST ? &tessellation_ : nullptr;
    info.pViewportState = &viewportState;
    info.pRasterizationState = &rasterizer_;
    info.pMultisampleState = &multisampling;
    info.pDepthStencilState = &depthStencil;
    info.pColorBlendState = &colorBlending;
    info.pDynamicState = &dynamicState;
    info.layout = layout;

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(device, pipelineCache(), 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć potoku graficznego: " + name);
    }
    setObjectName(device, VK_OBJECT_TYPE_PIPELINE, pipeline, name);
    return pipeline;
}

VkPipelineLayout createPipelineLayout(VkDevice device, const std::vector<VkDescriptorSetLayout>& setLayouts,
                                      uint32_t pushSize, VkShaderStageFlags pushStages, const std::string& name) {
    VkPushConstantRange range{pushStages, 0, pushSize};
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
    info.pSetLayouts = setLayouts.data();
    info.pushConstantRangeCount = pushSize > 0 ? 1u : 0u;
    info.pPushConstantRanges = pushSize > 0 ? &range : nullptr;

    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(device, &info, nullptr, &layout) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć układu potoku: " + name);
    }
    return layout;
}

// Moduł shadera żyje tylko na czas tworzenia potoku (sterownik kompiluje go do kodu karty w vkCreateComputePipelines).
VkPipeline createComputePipeline(VkDevice device, VkPipelineLayout layout, const std::string& spvPath, const char* entry) {
    const ShaderModule comp(device, spvPath);
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = comp;
    info.stage.pName = entry;   // nazwa funkcji z pliku .slang (add_shader_bundle: plik@funkcja)
    info.layout = layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateComputePipelines(device, pipelineCache(), 1, &info, nullptr, &pipeline) != VK_SUCCESS) {
        throw std::runtime_error("nie udało się utworzyć potoku obliczeniowego: " + spvPath);
    }
    setObjectName(device, VK_OBJECT_TYPE_PIPELINE, pipeline, std::string(entry) + " (" + spvPath + ")");
    return pipeline;
}

} // namespace engine3d::vk
