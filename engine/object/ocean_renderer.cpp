#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "core/env.h"
#include "render/renderer.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include "render/backend/debug_utils.h"
#include "core/math.h"
#include "core/types.h"
#include "object/ocean_renderer.h"

namespace engine3d {

namespace {

// Siatka oceanu: zagnieżdżone kwadraty wokół kamery (poziomy), każdy kolejny dwa razy większy i z dwa razy większymi
// komórkami. Pod kamerą komórka ma kCenterCell m (fale do ok. 3 m widać w kształcie tafli), w ostatnim poziomie (8 km od
// kamery) 128 m, gdzie i tak widać tylko odblaski.
constexpr int kLevels = 9;
constexpr int kLevelHalfCells = 64;   // komórek od środka poziomu do jego brzegu (ta sama liczba w ocean.slang)
constexpr float kCenterCell = 0.5f;
// Rzadsza siatka przebiegu odbić: komórki dwa razy większe, te same rozmiary poziomów.
constexpr int kCoarseHalfCells = kLevelHalfCells / 2;
// Skrajny pas siatki jest wyciągnięty aż tutaj: woda ma sięgać horyzontu także przy dalekiej płaszczyźnie kamery większej
// niż ostatni poziom. Fal tam nie widać, więc wystarcza jeden rząd długich trójkątów.
constexpr float kHorizonReach = 60000.0f;
// Komórka pod kamerą nie mniejsza niż wysokość kamery nad wodą x ta liczba (ok. 2-3 piksele przy typowym polu widzenia).
constexpr float kCellPerHeight = 0.004f;
// Próg piany w odchyleniach ściśnięcia tafli: przy śladowej ilości piany, na wyraźnych grzbietach i w ciężkim sztormie.
constexpr float kRareFoam = 3.6f;
constexpr float kDenseFoam = 1.5f;
constexpr float kStormFoam = 0.6f;

// Największe typowe nachylenie fal w odblasku słońca. Silniejszy wiatr prawie go już nie zwiększa (strome fale się łamią),
// a suwakowe fale wielokrotnie wyższe od prawdziwych rozmywałyby odblask, aż by zniknął.
constexpr float kMaxGlintSlope = 0.3f;

// Dopisuje siatkę złożoną z poziomów po halfCells komórek od środka do brzegu. Wierzchołek niesie numery: x, z = numer
// węzła w kratce swojego poziomu (0 - środek), y = numer poziomu; położenie w świecie liczy z nich shader wierzchołków.
//
// Poziom l > 0 ma w środku dziurę wielkości poziomu l - 1. Na ich wspólnym brzegu oba poziomy używają tych samych
// wierzchołków (rzadszego poziomu) - nie ma szczelin. Nieparzysty węzeł brzegu gęstszego poziomu nie ma odpowiednika,
// więc bierze sąsiada: tak samo shader zsuwa tam węzły wewnątrz poziomu.
//
// Trójkąty idą pierścieniami wokół kamery. Karta rysuje je w kolejności indeksów, więc od zewnątrz do środka (farToNear)
// bliższa fala zawsze przykrywa dalszą, choć tafla nie zapisuje głębokości (shader czyta głębokość sceny, więc nie może
// jej w tym samym przebiegu zmieniać). Od środka na zewnątrz - dla przebiegu z zapisem głębokości: zasłonięte piksele
// odpadają przed shaderem.
void appendOceanGrid(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, int halfCells, bool farToNear) {
    const int side = 2 * halfCells + 1;   // węzłów na bok poziomu
    const uint32_t first = static_cast<uint32_t>(vertices.size());
    const float outerCell = kCenterCell * float(kLevelHalfCells) / float(halfCells) * float(1 << (kLevels - 1));
    const float horizon = kHorizonReach / outerCell;
    for (int level = 0; level < kLevels; ++level) {
        const auto coordinate = [&](int i) {
            const bool outermost = level == kLevels - 1 && std::abs(i) == halfCells;
            return outermost ? std::copysign(horizon, float(i)) : float(i);
        };
        for (int z = -halfCells; z <= halfCells; ++z) {
            for (int x = -halfCells; x <= halfCells; ++x) {
                vertices.push_back({{{coordinate(x), float(level), coordinate(z)}}, {{0, 1, 0}}, {{1, 1, 1}}, {{0.0f, 0.0f}}});
            }
        }
    }

    // Numer wierzchołka węzła (x, z); brzeg poziomu - węzeł poziomu rzadszego (>> 1 = dzielenie w dół, też dla ujemnych).
    const auto node = [&](int level, int x, int z) {
        if (level < kLevels - 1 && std::max(std::abs(x), std::abs(z)) == halfCells) {
            ++level;
            x >>= 1;
            z >>= 1;
        }
        return first + static_cast<uint32_t>((level * side + z + halfCells) * side + x + halfCells);
    };
    const auto cell = [&](int level, int x, int z) {
        const uint32_t a = node(level, x, z), b = node(level, x + 1, z);
        const uint32_t c = node(level, x, z + 1), d = node(level, x + 1, z + 1);
        for (const auto& t : {std::array{a, c, b}, std::array{b, c, d}}) {
            // Przy brzegu poziomu część trójkątów zwija się do odcinka (dwa takie same wierzchołki).
            if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2]) indices.insert(indices.end(), t.begin(), t.end());
        }
    };
    const auto ring = [&](int level, int r) {   // pierścień = brzeg kwadratu komórek -1-r..r
        for (int k = -1 - r; k <= r; ++k) {
            cell(level, k, -1 - r);
            cell(level, k, r);
        }
        for (int k = -r; k < r; ++k) {
            cell(level, -1 - r, k);
            cell(level, r, k);
        }
    };
    for (int n = 0; n < kLevels; ++n) {
        const int level = farToNear ? kLevels - 1 - n : n;
        const int inner = level == 0 ? 0 : halfCells / 2;
        for (int k = inner; k < halfCells; ++k) ring(level, farToNear ? halfCells - 1 - (k - inner) : k);
    }
}

// Mnożnik piany grzbietów z wiatru: pierwsze białe grzywy pojawiają się od ok. 3-4 m/s, przy 12 m/s piany jest tyle,
// ile ustawiła gra, a w sztormie (od 21 m/s) dwa razy więcej.
float windFoamFactor(float windSpeed) {
    return std::clamp((windSpeed - 3.0f) / 9.0f, 0.0f, 2.0f);
}

// Próg ściśnięcia tafli, od którego jest piana. Liczony w "typowych ściśnięciach" tego morza (deviation), bo łagodne
// morze ściska się o kilka procent, a wzburzone o kilkadziesiąt - stały próg dawałby pianę zawsze albo nigdy.
// Ilość piany coverage: 0 - żadnej, do 1 - od pojedynczych najostrzejszych grzbietów do co kilkunastego, do 2 - sztorm,
// w którym białe są prawie wszystkie grzbiety.
float crestFoamThreshold(float coverage, float deviation) {
    if (coverage <= 0.0f) return 1e6f;
    if (coverage <= 1.0f) return deviation * (kRareFoam + (kDenseFoam - kRareFoam) * coverage);
    return deviation * (kDenseFoam + (kStormFoam - kDenseFoam) * (coverage - 1.0f));
}

// ENGINE_OCEAN_WIND=prędkość[,kierunek[,rozbieg]] - nadpisuje podane liczby; false, gdy zmiennej nie ma.
bool applyWindOverride(OceanWind& wind) {
    const char* text = env::get("ENGINE_OCEAN_WIND");
    return text && std::sscanf(text, "%f,%f,%f", &wind.speed, &wind.directionDegrees, &wind.fetchKm) >= 1;
}

}  // namespace

// Układ = OceanPushConstants w ocean/ocean.slang (128 B).
struct OceanRenderer::PushConstants {
    float cameraPosition[4];         // xyz = kamera, w = komórka siatki pod kamerą [m]
    float gridReach;                 // odległość od środka do brzegu pierwszego poziomu siatki [m]
    float gridMorphEnd;              // część tej odległości, od której węzły poziomu są w pełni zsunięte
    float cameraSurface;             // wysokość tafli (Y, z falami) nad kamerą
    float clarity;                   // przejrzystość wody (OceanConfig::waterClarity)
    float cascadeLength[4];          // xyz = boki łat kaskad fal [m], w = odchylenie wysokości tafli [m]
    uint32_t displacementIndex[4];   // xyz = indeksy bindless map przesunięcia kaskad, w = odbicia SSR (brak: ~0u)
    uint32_t slopeIndex[4];          // xyz = indeksy bindless map nachylenia kaskad, w = kopia koloru sceny
    float time;
    float waterLevel;
    float slopeDeviation;            // typowe nachylenie fal (RMS) - szerokość odblasku słońca
    float foamStart;                 // ściśnięcie tafli, od którego jest piana grzbietów
    uint32_t sceneDepthIndex;        // indeks bindless głębokości sceny
    float foamWidth;                 // o tyle większe ściśnięcie = pełna piana
    float foamDrift[2];              // przesunięcie wzoru piany z wiatrem (x, z)
    float windDirection[2];    // dokąd wieje (x, z), jednostkowy - wzdłuż niego układają się smugi piany
    float foamStreaks;         // siła smug piany (silny wiatr) 0..1
    float mirror;              // 1 - gładka tafla (ostre odbicie nieba), 0 - zwykłe fale
};

OceanRenderer::OceanRenderer() : name_("OceanRenderer") {}
// Zwalnia bufory, obrazy i potoki oceanu.
OceanRenderer::~OceanRenderer() {
    if (renderer_) {
        cleanup(renderer_->device());
    }
}

// Ustawienia oceanu (kolory, fale) i katalog shaderów; zasoby powstaną w init.
void OceanRenderer::configure(const OceanConfig& config, const std::string& shaderDir, const std::string& descName) {
    config_ = config;
    config_.enabled = true;
    applyWindOverride(config_.wind);
    shaderDir_ = shaderDir;
    descName_ = descName;
}

// Nowy wiatr z gry (zmienna środowiskowa wygrywa). Można wołać co klatkę - ta sama wartość nic nie kosztuje.
void OceanRenderer::setWind(const OceanWind& wind) {
    config_.wind = wind;
    applyWindOverride(config_.wind);
    waves_.setWind(config_.wind);
}

// Wszystkie ustawienia w trakcie gry. Poziom wody, piana i prędkość fal działają od następnej klatki, wiatr dochodzi
// płynnie, a kształt fal (wysokość, gamma) wymaga nowego widma - fale przejmują je, gdy policzy się w tle.
void OceanRenderer::setConfig(const OceanConfig& config) {
    config_ = config;
    setWind(config.wind);
    waves_.setShape(config_.waveHeightScale, config_.peakEnhancement);
}

// Przełącza odbicia sceny (zmienna środowiskowa wygrywa z grą - porównania zrzutów).
void OceanRenderer::setReflectionsEnabled(bool enabled) {
    ssrEnabled_ = env::flag("ENGINE_OCEAN_SSR").value_or(enabled);
}

// Czy liczyć odbicia sceny z ekranu (SSR): wybór gry i poziom jakości grafiki.
bool OceanRenderer::screenReflections() const {
    return ssrEnabled_ && (renderer_->qualityPreset().waterReflections || env::flag("ENGINE_OCEAN_SSR").value_or(false));
}

// Czas fal i przesunięcie wzoru piany z wiatrem. Oba sumują się co klatkę (a nie prędkość x czas gry), bo po zmianie
// waveSpeed albo kierunku wiatru iloczyn przeskoczyłby razem ze wszystkimi falami i całym wzorem piany.
void OceanRenderer::advanceAnimation() {
    const float elapsed = lastTime_ < 0.0f ? time_ : std::max(time_ - lastTime_, 0.0f);
    const float dt = lastTime_ < 0.0f ? 0.0f : std::min(elapsed, 0.1f);
    lastTime_ = time_;
    waveTime_ += elapsed * config_.waveSpeed;
    const float angle = waves_.currentWind().directionDegrees * 3.14159265f / 180.0f;
    const float step = 0.13f * config_.waveSpeed * dt;
    foamDrift_[0] += std::cos(angle) * step;
    foamDrift_[1] += std::sin(angle) * step;
}

// Siatka oceanu w VRAM, fale FFT (widmo z ustawień) i potoki: tafla oraz przebieg odbić.
void OceanRenderer::init(Renderer* renderer) {
    renderer_ = renderer;
    if (!enabled_) {
        ready_ = false;
        return;
    }
    ssrEnabled_ = env::flag("ENGINE_OCEAN_SSR").value_or(ssrEnabled_);
    lastWireframe_ = renderer_->isWireframeEnabled();
    pipelineLayout_ = vk::createPipelineLayout(renderer_->device(), {renderer_->descriptorSetLayout()},
                                               sizeof(PushConstants),
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "ocean");
    if (renderer_->rayTracingSupported()) {
        reflectionRtLayout_ = vk::createPipelineLayout(renderer_->device(),
            {renderer_->descriptorSetLayout(), renderer_->rayTracingSceneSetLayout()}, sizeof(PushConstants),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "ocean_reflect_rt");
    }
    createPipelines();

    VkQueryPoolCreateInfo queryInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    queryInfo.queryType = VK_QUERY_TYPE_OCCLUSION;
    queryInfo.queryCount = kFramesInFlight;
    vk::check(vkCreateQueryPool(renderer_->device(), &queryInfo, nullptr, &visibilityPool_), "ocean: vkCreateQueryPool");
    visibilityAsked_ = {};

    waves_.create(renderer_, shaderDir_, config_);

    std::vector<Vertex> verts;
    std::vector<uint32_t> inds;
    appendOceanGrid(verts, inds, kLevelHalfCells, true);
    coarseFirstIndex_ = static_cast<uint32_t>(inds.size());
    appendOceanGrid(verts, inds, kCoarseHalfCells, false);
    indexCount_ = static_cast<uint32_t>(inds.size());

    vertexBuffer_ = VulkanBuffer::createDeviceLocal(renderer_->context(), verts.data(),
        sizeof(Vertex) * verts.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    indexBuffer_ = VulkanBuffer::createDeviceLocal(renderer_->context(), inds.data(),
        sizeof(uint32_t) * inds.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

    ready_ = true;
}

// Potoki tafli (HDR sceny, głębokość tylko testowana) i odbić (połowa rozdzielczości, własna głębokość z zapisem -
// tam widać tylko najbliższą taflę). Bez sprzętowego mieszania - shader oceanu sam składa załamanie z kopią sceny.
void OceanRenderer::createPipelines() {
    VkDevice device = renderer_->device();
    const vk::ShaderModule vert(device, shaderDir_ + "/ocean.vert.spv");
    const vk::ShaderModule frag(device, shaderDir_ + "/ocean.frag.spv");
    const VkPolygonMode polygonMode = renderer_->isWireframeEnabled() ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    const auto attributes = vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions());

    pipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .vertexInput(Vertex::bindingDescription(), attributes)
        .polygonMode(polygonMode)
        .depth(true, false)
        .colorFormat(renderer_->colorFormat())
        .depthFormat(renderer_->depthFormat())
        .build(device, pipelineLayout_, "ocean");

    const auto reflectionPipeline = [&](const char* file, const char* entry, VkPipelineLayout layout, const char* name) {
        const vk::ShaderModule reflect(device, shaderDir_ + file);
        return vk::GraphicsPipelineBuilder()
            .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
            .shader(VK_SHADER_STAGE_FRAGMENT_BIT, reflect, entry)
            .vertexInput(Vertex::bindingDescription(), attributes)
            .depth(true, true)
            .colorFormat(VK_FORMAT_R16G16B16A16_SFLOAT)
            .depthFormat(VK_FORMAT_D32_SFLOAT)
            .build(device, layout, name);
    };
    reflectionPipeline_ = reflectionPipeline("/ocean_reflect.frag.spv", "reflectionMain", pipelineLayout_, "ocean_reflect");
    if (reflectionRtLayout_ != VK_NULL_HANDLE) {
        reflectionRtPipeline_ = reflectionPipeline("/ocean_reflect_rt.frag.spv", "reflectionRtMain", reflectionRtLayout_,
                                                   "ocean_reflect_rt");
    }

    // Kamera pod wodą: tafla od spodu - te same trójkąty, ale widziane z tyłu, więc bez odrzucania ścian.
    const vk::ShaderModule underFrag(device, shaderDir_ + "/ocean_underwater.frag.spv");
    underwaterSurfacePipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, underFrag, "underwaterMain")
        .vertexInput(Vertex::bindingDescription(), attributes)
        .polygonMode(polygonMode)
        .cull(VK_CULL_MODE_NONE)
        .depth(true, false)
        .colorFormat(renderer_->colorFormat())
        .depthFormat(renderer_->depthFormat())
        .build(device, pipelineLayout_, "ocean_underwater");

    // Mgła wody na cały ekran (trójkąt z numerów wierzchołków, bez głębokości). Przebieg 1: cel x kolor źródła
    // (przepuszczalność osobno dla każdego kanału), przebieg 2: cel + źródło (światło rozproszone w toni).
    const vk::ShaderModule fullscreen(device, shaderDir_ + "/ocean_fullscreen.vert.spv");
    const vk::ShaderModule absorb(device, shaderDir_ + "/ocean_underwater_absorb.frag.spv");
    const vk::ShaderModule scatter(device, shaderDir_ + "/ocean_underwater_scatter.frag.spv");
    VkPipelineColorBlendAttachmentState multiply{};
    multiply.blendEnable = VK_TRUE;
    multiply.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    multiply.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
    multiply.colorBlendOp = VK_BLEND_OP_ADD;
    multiply.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    multiply.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    multiply.alphaBlendOp = VK_BLEND_OP_ADD;
    multiply.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                              VK_COLOR_COMPONENT_A_BIT;
    underwaterAbsorbPipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, fullscreen, "fullscreenVertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, absorb, "underwaterAbsorbMain")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(renderer_->colorFormat())
        .customBlend(multiply)
        .depthFormat(renderer_->depthFormat())
        .build(device, pipelineLayout_, "ocean_underwater_absorb");
    underwaterScatterPipeline_ = vk::GraphicsPipelineBuilder()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, fullscreen, "fullscreenVertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, scatter, "underwaterScatterMain")
        .cull(VK_CULL_MODE_NONE)
        .depth(false, false)
        .colorFormat(renderer_->colorFormat(), vk::BlendMode::Premultiplied)   // alfa 0: cel + źródło
        .depthFormat(renderer_->depthFormat())
        .build(device, pipelineLayout_, "ocean_underwater_scatter");
}

// Niszczy same potoki (zmiana trybu siatki) - fale, siatka i obrazy zostają.
void OceanRenderer::destroyPipelines() {
    vk::destroyPipeline(renderer_->device(), pipeline_, reflectionPipeline_, reflectionRtPipeline_, underwaterSurfacePipeline_,
                        underwaterAbsorbPipeline_, underwaterScatterPipeline_);
}

// Obrazy odbić w połowie rozdzielczości sceny; po zmianie rozmiaru okna albo jakości tworzone od nowa (po zakończeniu klatek
// w locie - stare obrazy mogą być jeszcze czytane).
void OceanRenderer::ensureReflectionTargets() {
    const VkExtent2D full = renderer_->sceneExtent();
    const VkExtent2D half{std::max(full.width / 2, 1u), std::max(full.height / 2, 1u)};
    if (reflectionView_ != VK_NULL_HANDLE && half.width == reflectionExtent_.width &&
        half.height == reflectionExtent_.height) {
        return;
    }
    if (reflectionView_ != VK_NULL_HANDLE) renderer_->waitIdle();
    reflectionExtent_ = half;
    reflectionImage_ = VulkanImage::create2D(renderer_->context(), half.width, half.height, 1,
        VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    reflectionImage_.setName("ocean_reflection");
    reflectionView_ = reflectionImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    reflectionDepth_ = VulkanImage::create2D(renderer_->context(), half.width, half.height, 1, VK_FORMAT_D32_SFLOAT,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    reflectionDepth_.setName("ocean_reflection_depth");
    reflectionDepthView_ = reflectionDepth_.createView(VK_IMAGE_ASPECT_DEPTH_BIT);
    if (reflectionSampler_.handle() == VK_NULL_HANDLE) {
        reflectionSampler_ = VulkanSampler(renderer_->context(), vk::createClampSampler(renderer_->device(), VK_FILTER_LINEAR));
    }
}

// Przed przebiegami klatki: fale FFT tej chwili (compute) i obrazy oceanu w tablicy bindless tej klatki.
// Tu (a nie w render) odtwarzamy też potoki po przełączeniu trybu siatki - nic z tej klatki ich jeszcze nie użyło.
void OceanRenderer::preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!isActive()) return;
    const bool wireframe = renderer_->isWireframeEnabled();
    if (wireframe != lastWireframe_) {
        lastWireframe_ = wireframe;
        renderer_->waitIdle();
        destroyPipelines();
        createPipelines();
    }

    advanceAnimation();
    readVisibility(frameIndex);
    vkCmdResetQueryPool(cmd, visibilityPool_, frameIndex, 1);
    // Tuż nad wodą fale są potrzebne zawsze: od wysokości tafli zależy, czy kamera nie jest już pod nią.
    const bool wavesNeeded = surfaceVisible_ || nearSurface(view.cameraPosition);
    waves_.update(cmd, frameIndex, time_, waveTime_, view.cameraPosition, wavesNeeded);
    renderer_->setCameraUnderwater(cameraUnderwater(view.cameraPosition));

    // Spod wody odbić sceny w tafli nie widać (tafla od spodu odbija głębinę) - przebieg odbić odpada.
    reflectionIndex_ = 0xFFFFFFFFu;
    if (wavesNeeded && (screenReflections() || renderer_->rayTracedReflectionsActive()) && !cameraUnderwater(view.cameraPosition)) {
        ensureReflectionTargets();
        reflectionIndex_ = renderer_->bindFeatureImage("ocean_reflection", frameIndex, reflectionView_,
            reflectionSampler_.handle(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

// Odbicia sceny w wodzie (promień po obrazie sceny - SSR) w połowie rozdzielczości: to najdroższa część shadera
// wody, a odbicie i tak jest rozmyte falami, więc 4 x mniej pikseli prawie nie zmienia obrazu. Rysuje tę samą
// siatkę do własnego obrazu: kolor odbicia x pewność trafienia i pewność (0 - shader tafli weźmie niebo). Przy odbiciach
// RT shader dokłada promienie w BVH sceny (reflectionRtMain).
void OceanRenderer::afterSceneCopy(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!isActive() || reflectionIndex_ == 0xFFFFFFFFu) return;
    vk::DebugLabel label(cmd, "ocean: odbicia (SSR/RT, 1/2)");

    const vk::ImageBarrier toDraw[] = {
        // Poprzednia klatka czytała obraz w shaderze tafli - nadpisujemy go całego (UNDEFINED).
        {.image = reflectionImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, .srcAccess = VK_ACCESS_2_NONE,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        {.image = reflectionDepth_.handle(), .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .aspect = VK_IMAGE_ASPECT_DEPTH_BIT},
    };
    vk::imageBarriers(cmd, toDraw, 2);

    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageView = reflectionView_;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;   // zero = brak odbicia (np. piksele bez wody)
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = reflectionDepthView_;
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1.0f, 0};
    const VkRect2D area{{0, 0}, reflectionExtent_};
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = area;
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    info.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &info);
    const VkViewport viewport{0.0f, 0.0f, float(reflectionExtent_.width), float(reflectionExtent_.height), 0.0f, 1.0f};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &area);
    PushConstants push = makePushConstants(view.cameraPosition, kCoarseHalfCells);
    if (!screenReflections()) push.slopeIndex[3] = 0xFFFFFFFFu;   // bez promienia po obrazie - same odbicia RT
    const bool rayTraced = reflectionRtPipeline_ != VK_NULL_HANDLE && renderer_->rayTracedReflectionsActive() &&
                           renderer_->bindRayTracingScene(cmd, reflectionRtLayout_, frameIndex);
    const uint32_t count = indexCount_ - coarseFirstIndex_;
    if (rayTraced) {
        drawMesh(cmd, reflectionRtPipeline_, reflectionRtLayout_, frameIndex, push, coarseFirstIndex_, count);
    } else if (screenReflections()) {
        drawMesh(cmd, reflectionPipeline_, pipelineLayout_, frameIndex, push, coarseFirstIndex_, count);
    }
    vkCmdEndRendering(cmd);

    vk::imageBarrier(cmd, {.image = reflectionImage_.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                           .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                           .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
}

// Rysuje taflę oceanu w części 2 klatki (po przezroczystych); kamera pod wodą - mgła wody i tafla od spodu.
void OceanRenderer::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) {
    if (!isActive()) return;
    if (cameraUnderwater(view.cameraPosition)) {
        renderUnderwater(cmd, frameIndex, view.cameraPosition);
        return;
    }
    // Tafla rysuje się zawsze, także gdy ostatnio nie było jej widać (zasłonięta kosztuje tylko wierzchołki) - inaczej
    // nie byłoby wiadomo, kiedy znowu się pokaże.
    vkCmdBeginQuery(cmd, visibilityPool_, frameIndex, 0);
    // Do samego pytania wystarcza rzadsza siatka (4 x mniej trójkątów); zanim tafla się pokaże, zapytanie zauważy ją tak samo.
    if (surfaceVisible_ || nearSurface(view.cameraPosition)) {
        drawMesh(cmd, pipeline_, pipelineLayout_, frameIndex, makePushConstants(view.cameraPosition, kLevelHalfCells), 0, coarseFirstIndex_);
    } else {
        drawMesh(cmd, pipeline_, pipelineLayout_, frameIndex, makePushConstants(view.cameraPosition, kCoarseHalfCells), coarseFirstIndex_,
                 indexCount_ - coarseFirstIndex_);
    }
    vkCmdEndQuery(cmd, visibilityPool_, frameIndex);
    visibilityAsked_[frameIndex] = true;
}

// Odczytuje, czy tafla była widoczna w poprzedniej klatce tego slotu (karta już ją skończyła, więc bez czekania). Klatka
// bez pytania (pierwsza, kamera pod wodą) - przyjmujemy, że widać.
void OceanRenderer::readVisibility(uint32_t frameIndex) {
    uint32_t samples = 1;
    if (visibilityAsked_[frameIndex] &&
        vkGetQueryPoolResults(renderer_->device(), visibilityPool_, frameIndex, 1, sizeof(samples), &samples, sizeof(samples), 0) != VK_SUCCESS)
        samples = 1;
    surfaceVisible_ = samples > 0;
    visibilityAsked_[frameIndex] = false;
}

// Czy kamera jest pod wodą albo tak nisko, że grzbiet fali może do niej sięgnąć.
bool OceanRenderer::nearSurface(const Vec3& cameraPosition) const {
    return cameraPosition.y < config_.waterLevel + 4.0f * waves_.heightDeviation() + 2.0f;
}

// Czy kamera jest pod wodą: niżej niż tafla w tym miejscu, razem z falami. Sam poziom spokojnej wody nie wystarcza -
// w grzbiecie wysokiej fali kamera bywa wiele metrów nad nim, a w dolinie nad wodą, choć niżej od niego.
bool OceanRenderer::cameraUnderwater(const Vec3& cameraPosition) const {
    return cameraPosition.y < config_.waterLevel + waves_.surfaceHeight();
}

// Kamera pod wodą: najpierw mgła wody na całym obrazie (dno i wszystko pod wodą ginie z odległością w niebieskiej
// toni), potem tafla od spodu - nadpisuje piksele, przez które patrzymy w górę (świat nad wodą widać przez taflę,
// więc mgła liczona do punktu nad wodą nie ma tam znaczenia).
void OceanRenderer::renderUnderwater(VkCommandBuffer cmd, uint32_t frameIndex, const Vec3& cameraPosition) {
    vk::DebugLabel label(cmd, "ocean: pod wodą");
    VkDescriptorSet descriptorSet = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    const PushConstants push = makePushConstants(cameraPosition, kLevelHalfCells);
    for (VkPipeline fog : {underwaterAbsorbPipeline_, underwaterScatterPipeline_}) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fog);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &descriptorSet, 0, nullptr);
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushConstants), &push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    drawMesh(cmd, underwaterSurfacePipeline_, pipelineLayout_, frameIndex, push, 0, coarseFirstIndex_);
}

// Niszczy bufory, obrazy, fale i potoki.
void OceanRenderer::cleanup(VkDevice device) {
    vertexBuffer_.reset();
    indexBuffer_.reset();
    waves_.destroy();
    reflectionImage_.reset();
    reflectionDepth_.reset();
    reflectionView_ = VK_NULL_HANDLE;
    reflectionDepthView_ = VK_NULL_HANDLE;
    reflectionExtent_ = {0, 0};
    reflectionSampler_.reset();
    vk::destroyPipeline(device, pipeline_, reflectionPipeline_, reflectionRtPipeline_, underwaterSurfacePipeline_,
                        underwaterAbsorbPipeline_, underwaterScatterPipeline_);
    vk::destroyPipelineLayout(device, pipelineLayout_, reflectionRtLayout_);
    vkDestroyQueryPool(device, visibilityPool_, nullptr);   // puste (init nie doszedł do końca) - nic nie robi
    visibilityPool_ = VK_NULL_HANDLE;
    ready_ = false;
}

// Push constants oceanu: siatka (gridHalfCells - która: pełna czy rzadsza), kaskady fal, indeksy obrazów w bindless
// i ustawienia gry.
OceanRenderer::PushConstants OceanRenderer::makePushConstants(const Vec3& cameraPosition, int gridHalfCells) const {
    static_assert(sizeof(PushConstants) == 128, "układ = OceanPushConstants w ocean.slang");
    // Wysoko nad wodą (kamera RTS) komórki 0,5 m byłyby dużo mniejsze od piksela - karta rysowałaby setki tysięcy
    // trójkątów mniejszych od piksela (dwa razy: odbicia i tafla). Siatka rośnie więc z wysokością kamery, skokami
    // x2 - węzły większej kratki są co drugim węzłem mniejszej, więc fale nie "pływają" po siatce.
    const float heightAboveWater = std::max(cameraPosition.y - config_.waterLevel, 0.0f);
    const float wantedScale = std::max(1.0f, heightAboveWater * kCellPerHeight / kCenterCell);
    const float gridScale = std::exp2(std::floor(std::log2(wantedScale)));
    const float reach = kCenterCell * float(kLevelHalfCells) * gridScale;
    PushConstants push{};
    push.cameraPosition[0] = cameraPosition.x;
    push.cameraPosition[1] = cameraPosition.y;
    push.cameraPosition[2] = cameraPosition.z;
    push.cameraPosition[3] = reach / float(gridHalfCells);
    push.gridReach = reach;
    // Zapas 4 komórek: kratka rzadszego poziomu bywa przesunięta względem gęstszego o jego komórkę.
    push.gridMorphEnd = 1.0f - 4.0f / float(gridHalfCells);
    push.cameraSurface = config_.waterLevel + waves_.surfaceHeight();
    push.clarity = std::max(config_.waterClarity, 0.05f);
    for (uint32_t c = 0; c < OceanWaves::kCascades; ++c) {
        push.cascadeLength[c] = waves_.cascadeLength(c);
        push.displacementIndex[c] = waves_.displacementIndex(c);
        push.slopeIndex[c] = waves_.slopeIndex(c);
    }
    push.cascadeLength[3] = waves_.heightDeviation();
    push.displacementIndex[3] = reflectionIndex_;
    push.slopeIndex[3] = renderer_->getTextureIndex("ocean_scene_color");
    push.time = waveTime_;
    push.waterLevel = config_.waterLevel;
    const OceanWind& wind = waves_.currentWind();
    // Łagodna tafla się nie łamie, nawet przy silnym wietrze (waveHeightScale bliskie 0) - próg piany jest względny, więc
    // bez tego białe łaty leżałyby na prawie płaskiej wodzie.
    const float breaking = smoothstep(0.02f, 0.06f, waves_.squeezeDeviation());
    const float foamCoverage = std::clamp(config_.breakingFoam * windFoamFactor(wind.speed), 0.0f, 2.0f) * breaking;
    push.foamStart = crestFoamThreshold(foamCoverage, waves_.squeezeDeviation());
    push.foamWidth = std::max(waves_.squeezeDeviation() * 1.2f, 1e-4f);
    push.slopeDeviation = std::min(waves_.slopeDeviation(), kMaxGlintSlope);
    push.foamDrift[0] = foamDrift_[0];
    push.foamDrift[1] = foamDrift_[1];
    const float windAngle = wind.directionDegrees * 3.14159265f / 180.0f;
    push.windDirection[0] = std::cos(windAngle);
    push.windDirection[1] = std::sin(windAngle);
    // Wichura (od ok. 15 m/s) rozciąga pianę w długie smugi z wiatrem, przy 32 m/s pełne.
    push.foamStreaks = std::min(config_.breakingFoam, 1.0f) * smoothstep(15.0f, 32.0f, wind.speed) * breaking;
    push.mirror = 1.0f - smoothstep(0.02f, 0.08f, waves_.slopeDeviation());
    push.sceneDepthIndex = renderer_->getTextureIndex("ocean_scene_depth");
    return push;
}

// Zapisuje rysowanie siatki oceanu danym potokiem (tafla albo odbicia): deskryptory klatki, push constants, siatka
// (zakres indeksów: pełna albo rzadsza siatka).
void OceanRenderer::drawMesh(VkCommandBuffer cmd, VkPipeline pipeline, VkPipelineLayout layout, uint32_t frameIndex,
                             const PushConstants& push, uint32_t firstIndex, uint32_t count) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    VkDescriptorSet descriptorSet = renderer_->getTextureDescriptorSet(descName_, frameIndex);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptorSet, 0, nullptr);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PushConstants), &push);
    VkBuffer vb[] = {vertexBuffer_->handle()};
    VkDeviceSize offset[] = {0};
    vkCmdBindVertexBuffers(cmd, 0, 1, vb, offset);
    vkCmdBindIndexBuffer(cmd, indexBuffer_->handle(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, count, 1, firstIndex, 0, 0);
}

}  // namespace engine3d
