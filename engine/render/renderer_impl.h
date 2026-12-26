#pragma once

/**
 * renderer_impl.h - PRYWATNY nagłówek renderera (dołączany tylko przez pliki renderer_*.cpp).
 *
 * Renderer (renderer.h) to fasada; całą pracę wykonuje Renderer::RendererImpl. Klasa jest jedna, bo przebiegi
 * dzielą zasoby (obrazy G-Buffera, mapę cieni, descriptor sety, UBO klatki), ale jej metody są rozłożone
 * po plikach według przebiegów klatki:
 *   renderer_core.cpp          - inicjalizacja, pętla klatki (render), UBO, synchronizacja, fasada
 *   renderer_lights.cpp        - światła klatki i ich podział na klastry
 *   renderer_shadow_pass.cpp   - mapy cieni: rysowanie i potoki; matematyka bez Vulkana w osobnych klasach -
 *                                SunShadowCascades (kaskady słońca), LocalShadowSlots (miejsca świateł lokalnych)
 *   renderer_gbuffer_pass.cpp  - G-Buffer: zasoby, potoki, sortowanie i rysowanie obiektów nieprzezroczystych
 *   renderer_deferred_pass.cpp - oświetlenie deferred (pełny ekran) + obiekty forward
 *   renderer_scene_copy.cpp    - kopia koloru/głębokości sceny dla oceanu (odbicia, załamania)
 *   renderer_tonemap.cpp       - cele HDR, wyjście HDR na ekran i przebieg końcowy (FinalPass, HdrLuminance)
 *   renderer_overlay_pass.cpp  - przezroczyste, nakładka GUI, wywołania IRenderFeature
 *   renderer_textures.cpp      - tekstury, tablica bindless, indeksy tekstur paczek
 *   renderer_effects.cpp       - połączenie z podsystemami: Bloom, AmbientOcclusion (GTAO), OcclusionCuller (test
 *                                zasłonięcia), FogOfWar, ScreenshotWriter
 *   renderer_raytracing.cpp    - połączenie z podsystemem śledzenia promieni (RayTracer, ray_tracer.h)
 *   renderer_ibl.cpp           - połączenie z odbiciami i światłem otoczenia z nieba (ImageBasedLighting,
 *                                image_based_lighting.h)
 * Układ push constants: push_constants.h; rysowanie paczki materiałem: packet_draw.h.
 */
#include "profiling/profiler.h"
#include "core/env.h"
#include "core/job_system.h"
#include "render/mesh_detail.h"
#include "render/backend/gpu_profiler.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"
#include "render/descriptor_layouts.h"
#include "render/material_compiler.h"
#include "render/packet_draw.h"
#include "render/pipeline_builder.h"
#include "render/push_constants.h"
#include "core/radix_sort.h"
#include "render/shadow_quality.h"
#include "render/local_shadows.h"
#include "render/sun_shadow_cascades.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <vector>
#include <cstring>
#include "render/backend/vulkan_context.h"
#include "render/backend/vulkan_swapchain.h"
#include "render/standard_passes.h"
#include "platform/platform.h"
#include "render/hdr_luminance.h"
#include "render/render_pass.h"
#include "render/vulkan_util.h"
#include "render/backend/resource_retirement.h"
#include "render/texture_asset_loader.h"
#include "render/renderer.h"
#include "render/render_feature.h"
#include "render/material_manager.h"
#include "core/asset_registry.h"
#include "core/logger.h"

namespace engine3d {

class RayTracer;            // render/ray_tracer.h - pełne definicje tylko w plikach .cpp, które z nich korzystają
class ImageBasedLighting;   // render/image_based_lighting.h
class AmbientOcclusion;     // render/ambient_occlusion.h
class Bloom;                // render/bloom.h
class FinalPass;            // render/final_pass.h
class FogOfWar;             // render/fog_of_war.h
class OcclusionCuller;      // render/occlusion_culler.h
class ScreenshotWriter;     // render/screenshot_writer.h

// Triple buffering: CPU może przygotowywać klatkę N+2 gdy GPU renderuje N.
// Slot klatki wraca do CPU po osiągnięciu jego wartości timeline.
constexpr int kMaxFrames = Renderer::kMaxFrames;
constexpr int kMaxDescriptorSets = 64;

// Najwięcej świateł w klatce (kierunkowe + lokalne). Leżą w buforze sceneLights (binding 6 setu klatki), a światła
// lokalne liczy się tylko w klastrach, do których sięgają (renderer_lights.cpp, shared/lighting/light_clusters.slang).
constexpr int kMaxLights = 256;
// Klastry widoku: 16 x 9 prostokątów ekranu x 24 plasterki głębokości, na klaster 64 liczby (liczba + 63 numery
// świateł) - te same stałe w shared/lighting/light_clusters.slang.
constexpr uint32_t kLightClusterCount = 16 * 9 * 24;
constexpr uint32_t kLightClusterStride = 64;
// Światło lokalne sięga do range * kLightReachFactor (range = połowa jasności; shader light_eval.slang wygasza
// je do zera na tej odległości). Na tyle samo sięgają mapy cieni - inaczej cienie urywałyby się wcześniej
// niż światło (= kLightReachFactor w light_types.slang).
constexpr float kLightReachFactor = 2.5f;
// Domyślny rozmiar źródła światła dla miękkich cieni RT (LightComponent::sourceSize < 0): promień kuli światła
// lokalnego w jednostkach świata i promień kątowy tarczy słońca w stopniach (prawdziwe ma 0,27 - trochę więcej,
// żeby półcień był widoczny także przy niskich obiektach).
constexpr float kDefaultLightSourceRadius = 0.1f;
constexpr float kDefaultSunAngularRadiusDeg = 0.5f;

struct LightData {
    Matrix4 lightViewProj[kShadowCascades];
    float position[4];    // xyz = world position (point/spot), w = warstwa mapy cieni (-1 = światło bez cienia)
    float direction[4];   // xyz = normalized direction OF light rays, w = type: 1=dir, 2=point, 3=spot
    float color[4];       // rgb = color, w = intensity multiplier
    float params[4];      // spot: innerCutoffCos, outerCutoffCos, range; w = liczba kaskad (słońce) / ćwiartka atlasu (lokalne)
};

struct GlobalUBO {
    Matrix4 view;
    Matrix4 proj;
    Matrix4 invViewProj;
    float camRight[4];
    float camUp[4];
    float cameraPos[4];
    float ambientColor[4];
    float ambientStrength;
    uint32_t lightingEnabled;
    uint32_t lightCount;
    uint32_t shadowsEnabled;
    float ambientGroundColor[4];   // ambient hemisferyczny: kolor od ziemi (ambientColor = od nieba)
    float directionalShadowSplits[4];
    uint32_t directionalShadowCascadeCount;
    uint32_t shadowFilterQuality;   // 0 = 1 próbka, 1 = 4 (namiot 3x3), 2 = 9 blisko / 4 dalej
    uint32_t rtReflectionTextureIndex;   // odbicia RT w bindless (= globals.slang)
    float shadowMapSize;               // bok tablicy map cieni w pikselach (shadow_projection.slang - zamiast GetDimensions)
    float fogColor[4];
    float fogStart;
    float fogEnd;
    float fogDensity;
    uint32_t fogEnabled;
    float windTime;
    float windStrength;
    // Mgła wojny (fog of war): tekstura widoczności nad prostokątem mapy [origin, origin + size] (XZ).
    float fowOriginX;
    float fowOriginZ;
    float fowSize;
    float fowExplored;     // jasność terenu odkrytego, ale nie widzianego teraz
    uint32_t fowEnabled;
    uint32_t fowTextureIndex;   // indeks tekstury widoczności bieżącej klatki w tablicy bindless (shader terenu)
    uint32_t aoEnabled;         // GTAO (ambient_occlusion.h)
    uint32_t aoTextureIndex;    // wynik GTAO bieżącej klatki w tablicy bindless
    float aoTexelX;             // 1 / rozmiar obrazu AO
    float aoTexelY;
    uint32_t sceneColorTextureIndex;   // kopia koloru sceny w bindless (szkło - Material::transmission)
    float screenTexelX;                // 1 / rozmiar obrazu sceny
    float screenTexelY;
    float timeSeconds;                 // sekundy od startu (Material::uvScrollSpeed)
    uint32_t iblEnabled;               // odbicia z mapy otoczenia (image_based_lighting.h)
    float iblMaxLod;                   // ostatni poziom mip mapy otoczenia
    float iblIntensity;                // mnożnik jasności odbić
    uint32_t ambientShIndex;           // harmoniki sferyczne nieba w bindless (światło otoczenia); 0xFFFFFFFF - brak
    uint32_t directionalLightCount;    // pierwsze światła tablicy świateł to kierunkowe (setLights je tak układa)
    uint32_t lightClustersEnabled;     // światła lokalne z list klastrów (renderer_lights.cpp)
    float clusterNear;                 // początek pierwszego plasterka klastrów [głębokość widoku]
    float clusterLogScale;             // liczba plasterków / ln(daleko / blisko)
    uint32_t lightClusterDebug;        // mapa cieplna liczby świateł w klastrze
    float clusterFar;                  // daleka płaszczyzna kamery - koniec ostatniego plasterka
    uint32_t debugView;                // RenderDebugView - podgląd danych zamiast obrazu (panel F6)
    uint32_t rtFlags;                  // śledzenie promieni: bity jak kRt* w rt_lighting.slang (3 - miękkie cienie)
    uint32_t rtShadowTextureIndex;     // maska cieni RT w bindless (rt/rt_shadows.slang)
    uint32_t rtLightingTextureIndex;   // światło otoczenia RT w bindless (połowa rozdzielczości, rt/rt_gi.slang)
    float rtLightingTexelX;            // 1 / rozmiar obrazu oświetlenia RT
    float rtLightingTexelY;
    uint32_t rtShadowWindowTextureIndex;   // miękkie cienie RT: półcień świateł piksela w bindless (rt/rt_shadow_blur.slang)
    float sceneBoundsMin[3];           // pudełko obiektów w kadrze (świat); nieznane - ogromne
    float sceneBoundsMax[3];
    uint32_t shadowedLights[kLocalShadowSlots];   // numer światła z każdego miejsca atlasu cieni (UINT32_MAX - wolne)
    alignas(16) float shadowedLightSpheres[kLocalShadowSlots][4];   // ich kule zasięgu: środek, kwadrat promienia (0 - wolne)
};
// float4 w UBO leży zawsze pod wielokrotnością 16 bajtów - pole dopisane wyżej nie może tego przesunąć tylko po jednej stronie.
static_assert(offsetof(GlobalUBO, shadowedLightSpheres) % 16 == 0);

struct TextureResources {
    VulkanImage image;
    VulkanSampler samplerOwner;
    VkImageView imageView = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    uint32_t mipLevels = 1;
    AddressMode addressMode = AddressMode::Repeat;
};

constexpr int kMaxBindlessTextures = static_cast<int>(kBindlessTextureCount);

class Renderer::RendererImpl {
public:
    RendererImpl(
        Platform* platform,
        MaterialManager* materialManager,
        std::shared_ptr<VulkanContext> context,
        AssetRegistry* assetRegistry);
    // Konstruktor i destruktor w renderer_core.cpp - tam RayTracer jest pełnym typem (unique_ptr musi znać jego
    // destruktor, a ten nagłówek tylko go zapowiada).
    ~RendererImpl();

    void setJobSystem(JobSystem* jobs) { jobSystem_ = jobs; }

    bool initialize(const std::string& appName, bool enableValidationLayers);

    void render(RenderScene& scene, const RenderView& view);
    GpuProfileSnapshot gpuProfile() const { return gpuProfiler_ ? gpuProfiler_->latest() : GpuProfileSnapshot{}; }

    // ---------------------------------------------------------------------------------------------------
    // Przebiegi jednej klatki (kolejność w render()): cienie -> G-Buffer -> oświetlenie (deferred) i obiekty
    // forward -> kopia koloru sceny (dla oceanu) -> przezroczyste -> nakładka GUI.
    // ---------------------------------------------------------------------------------------------------
    // Scena (G-Buffer, oświetlenie, przezroczyste) rysuje się w sceneExtent(), GUI i obraz końcowy - w extent().
    VkViewport sceneViewport() const { return fullViewport(sceneExtent()); }
    VkRect2D sceneScissor() const { return VkRect2D{{0, 0}, sceneExtent()}; }
    static VkViewport fullViewport(VkExtent2D size) {
        return VkViewport{0.0f, 0.0f, static_cast<float>(size.width), static_cast<float>(size.height), 0.0f, 1.0f};
    }

    // Mapy cieni: 4 kaskady słońca (warstwy 0-3) i atlas 2x2 świateł lokalnych (warstwa 4).
    // Rodzaj potoku cienia (kolejność = kolejność rysowania po sortowaniu).
    enum class ShadowDrawKind { TessellatedTerrain = 0, Mesh = 1, Skinned = 2, Displaced = 3 };
    struct ShadowDraw {
        const RenderPacket* packet = nullptr;
        ShadowDrawKind kind = ShadowDrawKind::Mesh;
        float alphaCutoff = 0.0f;               // > 0: obiekt z dziurami z alfy (shadowAlphaCutoff) - potok z testem alfy
        Vec3 center{}, extent{};                // granice paczki (świat): środek i połowa rozmiaru
    };
    void recordShadowPass(VkCommandBuffer cmd, const RenderScene& scene);
    void sortShadowDraws(const RenderScene& scene);
    ShadowCullVolumes shadowCullVolumes_;   // Renderer::shadowCullVolumes - wypełnia updateShadowCullVolumes

    struct ShadowCullTask {
        const Matrix4* lightViewProj = nullptr;
        const CascadeReceivers* receivers = nullptr;   // kaskada słońca: obszar odbiorców (może być pusty)
        Vec3 cullCenter{};
        float cullRadius = 0.0f;
        bool sun = true;
        uint32_t layer = 0;
        int atlasSlot = -1;
        int cubeFace = -1;             // światło punktowe: ściana kostki 0..5 (kafelek w ćwiartce)
        float extraMargin = 0.0f;      // dodatkowy zapas wokół odbiorców (clip) - daleka kaskada do ponownego użycia
        float depthSlack = 0.0f;       // i w głębokości (jednostki świata)
        float resolution = 0.0f;       // bok tego widoku w tekselach (setShadowViewport) - wybór wersji siatki
        struct Caster {
            const ShadowDraw* draw = nullptr;
            IndexRange range;          // pełna siatka albo uproszczona, gdy teksel tej mapy jest większy od jej błędu
        };
        std::vector<Caster> draws;
    };
    // Culling cieni: każda kaskada/światło lokalne niezależnie, potem nagrywanie w kolejności.
    void cullShadowCasters(ShadowCullTask& task);
    void drawShadowCasterList(VkCommandBuffer cmd, const ShadowCullTask& task);
    void drawShadowCaster(VkCommandBuffer cmd, DrawBindCache& bound, const ShadowDraw& draw, IndexRange range,
                          const Matrix4& lightViewProj, bool sun, uint32_t instanceBase = 0, uint32_t instanceCount = 0);
    void beginShadowLayer(VkCommandBuffer cmd, uint32_t layer);
    void setShadowViewport(VkCommandBuffer cmd, int atlasSlot, int cubeFace = -1);
    static float shadowViewResolution(int atlasSlot, int cubeFace);

    // G-Buffer: obiekty nieprzezroczyste zapisują albedo, normalne, materiał i pozycję (oświetlenie - deferred).
    void recordGBufferPass(VkCommandBuffer cmd, const RenderScene& scene, const RenderView& view, uint32_t imageIndex);
    void beginGBufferRendering(VkCommandBuffer cmd, uint32_t imageIndex);
    void sortGBufferDraws(const RenderScene& scene, const RenderView& view);
    // Pola potrzebne do łączenia serii instancji są KOPIOWANE z paczki: gbufferBatchEnd czyta wtedy ten mały
    // element tablicy, a nie skacze po paczkach (~400 B każda, rozrzucone w pamięci) - mniej chybień cache.
    struct GBufferDraw {
        VkBuffer vertexBuffer = VK_NULL_HANDLE; // siatka (grupowanie tych samych modeli)
        uint32_t materialIndex = 0;             // rekord materiału (serie do instancingu - ten sam = identyczny materiał)
        int group = 0;                          // 0 zwykłe, 1 animowane, 2 własny materiał (teren)
        VkPipeline pipeline = VK_NULL_HANDLE;   // potok rysowania (gbufferMeshPipeline, animowany albo materiału)
        IndexRange range;                       // pełna siatka albo uproszczona (render/mesh_detail.h)
        const RenderPacket* packet = nullptr;
    };
    void drawGBufferPacket(VkCommandBuffer cmd, DrawBindCache& bound, const GBufferDraw& draw);
    [[nodiscard]] bool backFacesVisible(const RenderPacket& packet) const;
    [[nodiscard]] VkPipeline gbufferMeshPipeline(const RenderPacket& packet) const;
    // Rysuje paczki gbufferOrder_[begin, end) tej samej siatki i materiału jednym poleceniem z instancjami.
    void drawGBufferInstanced(VkCommandBuffer cmd, DrawBindCache& bound, size_t begin, size_t end);
    // Koniec serii paczek od `begin`, które można narysować razem (ta sama siatka, potok i materiał).
    size_t gbufferBatchEnd(size_t begin) const;

    // Część 1 na obrazie HDR sceny: oświetlenie deferred (pełny ekran), obiekty forward, wstępna głębokość przezroczystych.
    void recordLightingPass(VkCommandBuffer cmd, const RenderScene& scene, const RenderView& view, uint32_t imageIndex);

    // Kopia koloru i głębokości sceny do tekstur (ocean czyta je do odbić/załamań), przejście głębokości w tryb odczytu.
    void copySceneColor(VkCommandBuffer cmd, uint32_t imageIndex);
    // Czy w tej klatce ktoś czyta kopię koloru sceny: dodatek (ocean) albo przezroczysta paczka ze szkłem
    // (Material::transmission > 0). Ustawia sceneColorNeeded_ na początku render().
    void updateSceneColorNeeded(const RenderScene& scene);
    bool sceneColorNeeded_ = false;
    void copySceneColorImage(VkCommandBuffer cmd);
    void transitionDepthForSampling(VkCommandBuffer cmd, uint32_t imageIndex);

    // Podsystemy z własnymi klasami (połączenie z klatką: renderer_effects.cpp). Klasy nie znają renderera - dostają
    // obrazy klatki, a ich wyniki wpisujemy do tablicy bindless i UBO.
    [[nodiscard]] Bloom& bloom() { return *bloom_; }
    [[nodiscard]] AmbientOcclusion& ambientOcclusion() { return *ambientOcclusion_; }
    [[nodiscard]] OcclusionCuller& occlusion() { return *occlusion_; }
    [[nodiscard]] FogOfWar& fogOfWar() { return *fogOfWar_; }
    void recordBloomPass(VkCommandBuffer cmd);
    void recordAmbientOcclusion(VkCommandBuffer cmd, const RenderView& view);
    void fillAmbientOcclusionUbo(GlobalUBO& ubo);
    void createFogOfWar();
    void fillFogOfWarUbo(GlobalUBO& ubo) const;

    // Śledzenie promieni: cały podsystem to RayTracer (ray_tracer.h - BVH, potoki, obrazy, przebiegi). Renderer
    // tylko podaje mu dane klatki i wpisuje jego wyniki do bindless (renderer_raytracing.cpp). Cienie RT zastępują
    // w deferred mapy cieni, oświetlenie RT - światło otoczenia (ambientLight x GTAO), odbicia RT - mapę nieba.
    [[nodiscard]] RayTracer& rayTracer() { return *rayTracer_; }
    [[nodiscard]] const RayTracer& rayTracer() const { return *rayTracer_; }
    // RayTracer + numery jego wyników w tablicy bindless (przy starcie); destroyRayTracing - przy zamykaniu.
    void createRayTracing();
    void destroyRayTracing();
    // BVH sceny tej klatki - przed cieniami (budowa na GPU idzie równolegle z resztą przygotowań).
    void recordRayTracingScene(VkCommandBuffer cmd, const RenderScene& scene);
    // Przebiegi RT po G-Bufferze (cienie, oświetlenie, odbicia - te włączone) + wyniki do bindless.
    void recordRayTracedPasses(VkCommandBuffer cmd, const RenderView& view);
    // Cienie RT działają też bez oświetlenia (tryb "sama tekstura + cień" - lightingEnabled == 0 w shadeSurface).
    [[nodiscard]] bool rtShadowsActive() const;
    [[nodiscard]] bool rtLightingActive() const;
    [[nodiscard]] bool rtReflectionsActive() const;
    // Czy deferred czyta półcień miękkich cieni RT (cienie RT włączone i miękkie).
    [[nodiscard]] bool rtSoftShadowsActive() const;
    // Czy w tej klatce biegnie jakikolwiek przebieg RT (wtedy trzeba zbudować BVH sceny).
    [[nodiscard]] bool rtAnyActive() const { return rtShadowsActive() || rtLightingActive() || rtReflectionsActive(); }
    // Numery wyników RT w tablicy bindless dla UBO klatki (updateUniformBuffer) - 0, gdy wynik nie jest używany.
    void fillRayTracingUbo(GlobalUBO& ubo) const;

    // Światła w klastrach (renderer_lights.cpp, lighting/light_cluster_build.slang): bufor świateł klatki (binding 6)
    // i listy świateł na klaster (binding 7), liczone compute na początku klatki. ENGINE_LIGHT_CLUSTERS=0 - każdy
    // piksel liczy wszystkie światła (porównanie), ENGINE_LIGHT_CLUSTERS_DEBUG=1 - mapa cieplna klastrów.
    void createLightClusterResources();
    void destroyLightClusterResources();
    void uploadLights(GlobalUBO& ubo, const RenderView& view);
    void recordLightClusters(VkCommandBuffer cmd);
    void setLightClusterDebug(bool enabled) { lightClusterDebug_ = enabled; }
    [[nodiscard]] bool lightClusterDebug() const { return lightClusterDebug_; }
    void setLightClustersEnabled(bool enabled) { lightClustersEnabled_ = enabled; }
    [[nodiscard]] bool lightClustersEnabled() const { return lightClustersEnabled_; }

    // IBL (image_based_lighting.h - przechwycenie nieba, rozmycie, harmoniki; połączenie: renderer_ibl.cpp): mapa
    // otoczenia w bindingu 4 setu klatki, harmoniki w bindless. ENGINE_IBL=0, ENGINE_IBL_INTERVAL, ENGINE_IBL_INTENSITY.
    [[nodiscard]] ImageBasedLighting& ibl() { return *ibl_; }
    void createIblResources();
    void destroyIblResources();
    // Co kilka klatek niebo -> mapa otoczenia (po cieniach, przed G-Bufferem).
    void recordEnvironmentCapture(VkCommandBuffer cmd, const RenderView& view);
    // Stan IBL do UBO klatki (updateUniformBuffer).
    void fillIblUbo(GlobalUBO& ubo) const;
    void enableGpuProfiling();

    // Część 2: ocean i obiekty przezroczyste (głębokość tylko do odczytu).
    void recordTransparentPass(VkCommandBuffer cmd, const RenderScene& scene, const RenderView& view, uint32_t imageIndex);

    // Część 3: nakładka (GUI, tekst) z własnym, wyczyszczonym buforem głębokości.
    bool recordOverlayPass(VkCommandBuffer cmd, const RenderView& view);   // true - narysowano GUI


    TextureHandle loadTexture(const std::string& name, const std::string& path, bool mirroredRepeat, bool disableAlpha = false);

    TextureHandle loadTextureFromMemory(const std::string& name, const std::vector<float>& data, uint32_t width, uint32_t height, bool mirroredRepeat);

    TextureHandle loadTextureFromRgba8(const std::string& name, std::vector<uint8_t> pixels,
                                       uint32_t width, uint32_t height, bool mirroredRepeat, bool disableAlpha);
    TextureHandle loadTextureFromRgba8Mips(const std::string& name, const std::vector<std::vector<uint8_t>>& levels,
                                           uint32_t width, uint32_t height);
    bool bakeImpostor(const ImpostorBakeRequest& request, ImpostorBakeResult& result);   // renderer_impostor_bake.cpp

    TextureHandle uploadTexture(const std::string& name, TextureUploadData& uploadData, bool mirroredRepeat,

                                bool disableAlpha);

    // layout: układ obrazu w chwili próbkowania (tekstury: SHADER_READ_ONLY; obrazy kopiowane z CPU: vk::hostCopyLayout()).
    void registerTextureInBindless(const std::string& name, VkImageView imageView, VkSampler sampler,
                                   VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    // Niższy poziom rejestracji: indeks w tablicy bindless dla nazwy (tworzy nowy, gdy brak) i zapis obrazu.
    uint32_t ensureBindlessIndex(const std::string& name);
    // Czy klatka potrzebuje pełnego shadera oświetlenia (renderer_deferred_pass.cpp).
    [[nodiscard]] bool rareLightingActive() const;
    [[nodiscard]] bool visibleSceneBounds(Vec3& outMin, Vec3& outMax) const {
        outMin = sceneBoundsMin_;
        outMax = sceneBoundsMax_;
        return sceneBoundsKnown_;
    }
    uint32_t bindGBufferDepth(uint32_t frameIndex);   // Renderer::bindGBufferDepth
    bool gbufferDepthFilterable_ = false;             // karta filtruje format głębokości G-Buffera (Gather)
    bool gbufferDepthBound_ = false;                  // deskryptor tej klatki już wpisany (render zeruje)
    uint32_t gbufferDepthIndex_ = 0xFFFFFFFFu;        // = Renderer::kNoGBufferDepth
    void writeBindlessImage(uint32_t frameIndex, uint32_t index, VkImageView view, VkSampler sampler,
                            VkImageLayout layout, uint32_t binding = 1);
    // Bez vkDeviceWaitIdle: podmiana deskryptorów per klatka i opóźnione niszczenie (renderer_textures.cpp).
    struct PendingDescriptorWrite {
        uint32_t index;
        VkImageView view;
        VkSampler sampler;
        VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        std::array<bool, kMaxFrames> done;
    };
    struct RetiredTexture {
        VulkanImage image;
        VulkanSampler sampler;
        uint32_t descriptorIndex;
        vk::ResourceRetirement retirement;
    };
    std::vector<PendingDescriptorWrite> pendingDescriptorWrites_;
    std::vector<RetiredTexture> retiredTextures_;
    void retireTexture(uint32_t descriptorIndex, VulkanImage&& image, VulkanSampler&& sampler);
    void queueDescriptorWrite(uint32_t index, VkImageView view, VkSampler sampler,
                              VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    void applyDescriptorWrites();


    // Dostęp dla pod-rendererów
    std::shared_ptr<VulkanContext> context() const { return vulkanContext_; }

    VkDevice device() const { return vulkanContext_->device(); }
    VkPhysicalDevice physicalDevice() const { return vulkanContext_->physicalDevice(); }
    // Kolor sceny: HDR (cel hdrColorImages_), nakładki: warstwa GUI (uiImages_, stały format niezależny od HDR).
    VkFormat colorFormat() const { return kHdrColorFormat; }
    VkFormat overlayColorFormat() const { return kUiColorFormat; }
    [[nodiscard]] FinalPass& finalPass() { return *finalPass_; }
    [[nodiscard]] HdrLuminance& hdrLuminance() { return hdrLuminance_; }
    void setHdrOutput(bool enabled);                          // renderer_tonemap.cpp
    [[nodiscard]] bool hdrOutputActive() const;
    [[nodiscard]] bool hdrOutputSupported() const;
    [[nodiscard]] float hdrHeadroom() const;
    void setDebugView(RenderDebugView view);
    [[nodiscard]] RenderDebugView debugView() const { return debugView_; }
    VkFormat depthFormat() const { return swapchain_ ? swapchain_->depthFormat() : VK_FORMAT_UNDEFINED; }

    VkDescriptorSetLayout descriptorSetLayout() const { return descriptorSetLayout_; }
    VkCommandPool commandPool() const { return vulkanContext_->commandPool(); }
    VkQueue graphicsQueue() const { return vulkanContext_->graphicsQueue(); }
    VkExtent2D extent() const { return swapchain_ ? swapchain_->extent() : VkExtent2D{0,0}; }
    VkExtent2D sceneExtent() const { return swapchain_ ? swapchain_->sceneExtent() : VkExtent2D{0,0}; }

    // Jakość grafiki (renderer_quality.cpp).
    void setGraphicsQuality(GraphicsQuality quality);
    [[nodiscard]] GraphicsQuality graphicsQuality() const { return graphicsQuality_; }
    [[nodiscard]] GraphicsQuality recommendedQuality() const;
    void setQualityPreset(const GraphicsQualityPreset& preset);
    [[nodiscard]] const GraphicsQualityPreset& qualityPreset() const { return qualityPreset_; }
    [[nodiscard]] float renderScale() const;
    void setTessellationEnabled(bool enabled) { tessellationEnabled_ = enabled; }
    bool isTessellationEnabled() const { return tessellationEnabled_; }
    bool isTessellationSupported() const { return vulkanContext_ && vulkanContext_->isTessellationSupported(); }
    void setTessellationLevel(float level) { tessellationLevel_ = level; }
    float getTessellationLevel() const { return tessellationLevel_; }
    void setTextureFilter(TextureFilter filter);
    TextureFilter getTextureFilter() const { return textureFilter_; }
    
    // Indeks tekstury w tablicy bindless po nazwie; 0 - tekstura domyślna (biała), gdy takiej nazwy nie ma.
    uint32_t getTextureIndex(const std::string& name) const {
        auto it = textureNameToIndex_.find(name);
        if (it != textureNameToIndex_.end()) return it->second;
        return 0;
    }

    uint32_t getTextureIndex(TextureHandle handle) const;

    void prepareRenderPacket(RenderPacket& packet);

    // Indeksy bindless warstw i mapy wysokości terenu. Wywoływane na początku render(), na jednym wątku - paczki
    // jednego terenu dzielą TerrainSurface, więc prepareRenderPacket (równolegle w wątkach) nie może jej zmieniać.
    void resolveTerrainSurface(TerrainSurface& t) const;

    void resolveTerrainSurfaces(const RenderScene& scene);
    // Rekordy materiałów klatki: paczkom o tym samym skrócie materiału (RenderPacket::materialHash) daje wspólny
    // numer rekordu i wypełnia bufor materiałów tej klatki (binding 5). Jeden wątek, raz na klatkę.
    void assignMaterialRecords(RenderScene& scene);

    VkDescriptorSet getDescriptorSet(uint32_t frame) const {
        return frame < descriptorSets_.size() ? descriptorSets_[frame] : VK_NULL_HANDLE;
    }

    bool getTextureInfo(const std::string& name, VkImageView& v, VkSampler& s) const;

    bool getTextureInfo(TextureHandle handle, VkImageView& v, VkSampler& s) const;

    // Bufor UBO danej klatki w locie (dla dodatków budujących własne deskryptory).
    VkBuffer getUniformBuffer(uint32_t frame) const {
        return frame < uniformBuffers_.size() && uniformBuffers_[frame]
            ? uniformBuffers_[frame]->handle() : VK_NULL_HANDLE;
    }

    // Czeka, aż GPU skończy całą pracę (tylko przy dużych zmianach: tryb siatki, zamknięcie - nie co klatkę).
    void waitIdle() {
        if (vulkanContext_ && vulkanContext_->device()) {
            vkDeviceWaitIdle(vulkanContext_->device());
            if (gpuProfiler_ && gpuProfiler_->enabled())
                gpuProfiler_->collect(vulkanContext_->graphicsTimeline().completedValue());
        }
    }

    void cleanupGBuffer();

    void cleanup();

    uint32_t width() const { return platform_->width(); }
    uint32_t height() const { return platform_->height(); }
    std::array<float, 4> clearColor_ = {{0.1f, 0.1f, 0.1f, 1.0f}};

    // Dodaje dodatek renderowania (niebo, GUI, cząsteczki...) - init dostaje renderer, żeby utworzyć swoje potoki.
    void addFeature(std::shared_ptr<IRenderFeature> feature, Renderer* renderer) {
        feature->init(renderer);
        features_.push_back(feature);
    }



    void setPresentMode(PresentMode mode);
    void forceImmediatePresent();

    PresentMode presentMode() const { return presentMode_; }

    // Jedyne źródło prawdy to shadowQuality_ (Off = brak cieni). Włączenie po wyłączeniu wraca
    // do ostatniego używanego presetu (lastShadowQuality_), a nie zawsze do High.
    void setShadowsEnabled(bool enabled) {
        if (enabled == shadowsEnabled()) return;
        setShadowQuality(enabled ? lastShadowQuality_ : ShadowQuality::Off);
    }
    bool shadowsEnabled() const { return shadowQuality_ != ShadowQuality::Off; }
    // Preset jakości cieni (liczba kaskad, cienie świateł lokalnych, miękkość PCF) - opis presetów w shadow_quality.h.
    void setShadowQuality(ShadowQuality quality) {
        const ShadowQualityPreset preset = shadowQualityPreset(quality);
        shadowQuality_ = quality;
        if (quality != ShadowQuality::Off) lastShadowQuality_ = quality;
        sunCascades_.setCount(preset.cascades);
        activeLocalShadowSlots_ = preset.localLights;
        shadowPcfLevel_ = preset.pcfLevel;
        LOG_INFO("[cienie] preset={} kaskady={} lokalne={} pcf={}", static_cast<int>(quality), sunCascades_.count(),
                 activeLocalShadowSlots_, shadowPcfLevel_);
    }
    [[nodiscard]] ShadowQuality shadowQuality() const { return shadowQuality_; }
    void setWireframeEnabled(bool enabled);
    // Odbudowa potoków G-Buffera zwykłych siatek po zmianie ich stanu (siatka, licznik overdrawu).
    void rebuildGBufferPipelines();
    bool isWireframeEnabled() const { return wireframeEnabled_; }
    bool cameraUnderwater_ = false;   // Renderer::setCameraUnderwater - zerowane na początku klatki

    void setLightingEnabled(bool enabled) { lightingEnabled_ = enabled; }
    bool isLightingEnabled() const { return lightingEnabled_; }

    void setFogEnabled(bool enabled) { fogEnabled_ = enabled; }
    bool isFogEnabled() const { return fogEnabled_; }
    void setFogColor(float r, float g, float b) { fogColor_[0] = r; fogColor_[1] = g; fogColor_[2] = b; }
    void setFogStart(float start) { fogStart_ = start; }
    void setFogEnd(float end) { fogEnd_ = end; }
    void setFogDensity(float density) { fogDensity_ = density; }

    void setWindTime(float time) { windTime_ = time; }
    float getWindTime() const { return windTime_; }
    void setWindStrength(float strength) { windStrength_ = strength; }
    float getWindStrength() const { return windStrength_; }

    void setAmbientStrength(float s) { ambientStrength_ = s; }

    // Gra, w której oś Y nie jest "górą" (kosmos), wyłącza regułę "słońce pod horyzontem nie rzuca cieni".
    void setSunHorizonEnabled(bool enabled) { sunHorizon_ = enabled; }

    // Zasięg cieni słońca: halfSize - połowa długości obszaru z cieniami, startDistance - od jakiej odległości zaczynają się
    // kaskady (0 - renderer sam ustali), splitLambda - podział kaskad (0 równy, 1 logarytmiczny).
    void setDirectionalShadowConfig(float halfSize, float startDistance, float splitLambda) {
        sunCascades_.configure(halfSize, startDistance, splitLambda);
    }

    void setAmbientColor(float r, float g, float b) {
        ambientColor_[0] = r; ambientColor_[1] = g; ambientColor_[2] = b;
    }
    // Kolor otoczenia od ziemi. Dopóki gra go nie poda, ziemia = niebo (jednolite otoczenie jak dawniej).
    void setAmbientGroundColor(float r, float g, float b) {
        ambientGroundColor_[0] = r; ambientGroundColor_[1] = g; ambientGroundColor_[2] = b;
        hemisphereAmbient_ = true;
    }

    void setLights(const std::vector<SceneLight>& lights);

    // Które światła rzucają cień w tej klatce, macierze ich map i obszary cieni dla ekstrakcji (renderer_shadow_pass.cpp).
    void assignShadowSlots(const Vec3& cameraPos);
    void updateShadowMatrices(const RenderView& view, const Matrix4& invViewProj);
    void updateShadowCullVolumes(const RenderView& view);
    bool forwardShadedInView_ = false;   // w kadrze są obiekty forward (RenderScene::forwardShadedCount) - atlas przy cieniach RT
    // Czy obiekt ma dziury z alfy tekstury (G-Buffer wycina piksele poniżej progu materiału): przezroczysty materiał,
    // siatka dwustronna (liście, impostory) albo tekstura koloru z przezroczystymi miejscami. Mapy cieni i BVH
    // testują wtedy alfę - inaczej dziura na ekranie rzucałaby cień i zasłaniała promienie.
    [[nodiscard]] bool alphaTested(const RenderPacket& p) const;
    // Próg alfy w mapie cieni (0 - bez odczytu tekstury) - wg alphaTested.
    [[nodiscard]] float shadowAlphaCutoff(const RenderPacket& p) const;
    // Punkt, wokół którego światła lokalne dostają cienie (gra z bohaterem: jego pozycja). Bez wywołania - kamera.
    void setShadowFocus(const Vec3& focus) { shadowFocus_ = focus; shadowFocusSet_ = true; }
    void clearShadowFocus() { shadowFocusSet_ = false; }
    IRenderFeature* getFeature(const std::string& name);
    void removeFeature(const std::string& name);

private:
    void createUniformBuffers();

    void updateUniformBuffer(const RenderView& view);

    // Domyślne tekstury 1x1 (biała, płaska normalna, ORM, czarna) - podstawiane, gdy materiał nie ma własnej.
    struct SolidTexture {
        VulkanImage image;
        VulkanSampler samplerOwner;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
    };
    SolidTexture createSolidTexture(const uint8_t rgba[4], VkSampler sampler);
    void destroySolidTexture(SolidTexture& t);
    // Tworzy cztery domyślne tekstury i rejestruje je w tablicy bindless ("default", "default_normal", ...).
    void createDefaultTextures();

    void createDescriptorResources();

    void recreateSwapChain();
    // Nowy swapchain po zmianie ustawienia: w trakcie gry od razu, a przed pierwszą klatką raz, na jej początku - gra ustawia
    // przy starcie jakość, VSync i rozmiar okna po kolei, a każda przebudowa obrazów sceny to kilkadziesiąt ms.
    void requestSwapChainRebuild();
    bool firstFrameStarted_ = false;
    bool rebuildPending_ = false;

    VkCommandBuffer beginSingleTimeCommands();

    void endSingleTimeCommands(VkCommandBuffer cmd);

    void createShadowResources();

    void transitionShadowMapLayout(VkImageLayout newLayout);

    /**
     * Potok map cieni dla terenu teselowanego (shader terrain_shadow): ta sama teselacja i wysokość z mapy
     * co teren na ekranie, więc cień powstaje z widocznej geometrii. Dwa warianty: słońce (depthClamp)
     * i światła lokalne. Tworzony tylko, gdy GPU obsługuje teselację.
     */
    void createTerrainShadowPipeline();
    void createDisplacementShadowPipeline();

    void createShadowPipeline();
    void buildShadowPipelinePair(vk::GraphicsPipelineBuilder& builder, VkPipelineLayout layout,
                                 VkPipeline& localPipeline, VkPipeline& sunPipeline, const std::string& name);

    void createShadowSkinnedPipeline();

    void createGBufferResources();

    void createGBufferPipeline();
    vk::GraphicsPipelineBuilder gbufferPipelineBase() const;
    VkPipelineLayout createGBufferPipelineLayout(const std::string& name);

    void createGBufferSkinnedPipeline();

    void createSceneColorResources();

    void registerSceneColorForFrame(uint32_t frameIndex);

    void destroySceneColorResources();

    // HDR i tonemapowanie (renderer_tonemap.cpp): scena (oświetlenie, niebo, przezroczyste) rysuje do obrazu
    // R16G16B16A16_SFLOAT tej klatki - jasność może przekraczać 1. GUI i tekst rysują do warstwy uiImages_
    // (sRGB, kolor przemnożony przez alfę). Przebieg końcowy łączy obie i koduje wynik dla ekranu SDR albo HDR.
    static constexpr VkFormat kHdrColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    static constexpr VkFormat kUiColorFormat = VK_FORMAT_R8G8B8A8_SRGB;
    void createHdrTargets();          // zależne od rozdzielczości - przy starcie i zmianie okna
    void destroyHdrTargets();
    void createFinalPass();           // raz przy starcie
    [[nodiscard]] HdrDisplay hdrDisplay() const;
    void recordFinalPass(VkCommandBuffer cmd, uint32_t imageIndex, bool uiDrawn);

    void registerSceneDepthForFrame(uint32_t frameIndex, uint32_t imageIndex);


    void createDeferredPipeline();

    void createSyncObjects();

    void createPresentSemaphores();

    void destroyPresentSemaphores();

    void createCommandBuffers();

private:
    bool hasActiveFeature(IRenderFeature::Stage stage) const;

    void executeFeatures(VkCommandBuffer cmd, const RenderView& view, IRenderFeature::Stage stage);

    Platform* platform_;
    MaterialManager* materialManager_;
    std::shared_ptr<VulkanContext> vulkanContext_;
    AssetRegistry* assetRegistry_ = nullptr;
    std::unique_ptr<VulkanSwapchain> swapchain_;

    std::vector<std::shared_ptr<IRenderFeature>> features_;
    std::unique_ptr<vk::GpuProfiler> gpuProfiler_;
    std::unique_ptr<OpaquePass> opaquePass_;
    std::unique_ptr<TransparentDepthPrepass> transparentDepthPrepass_;
    std::unique_ptr<TransparentPass> transparentPass_;


    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout boneDescriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descriptorSets_;

    std::vector<std::unique_ptr<VulkanBuffer>> uniformBuffers_;

    // Instancing: macierze obiektów rysowanych jednym poleceniem (binding 3 setu 0, shared/object/instancing.slang).
    // Osobny bufor na każdą klatkę w locie (jak UBO) - zapis CPU nie nadpisze danych czytanych przez GPU.
    // Bufor wypełniamy od początku w każdej klatce (cienie, potem G-Buffer); gdy się zapełni, kolejne paczki
    // rysujemy po staremu, pojedynczo.
    static constexpr uint32_t kMaxInstancesPerFrame = 65536;
    std::vector<std::unique_ptr<VulkanBuffer>> instanceBuffers_;
    uint32_t instancesUsed_ = 0;
    // Bufor materiałów (binding 5 setu 0, shared/material/material_data.slang): rekord GpuMaterialData na każdy RÓŻNY materiał
    // klatki, numer rekordu idzie w push constants (ObjectPushConstants::materialIndex). Osobny bufor na klatkę w locie.
    // Mapa skrót -> numer rekordu żyje między klatkami (bez alokacji), czyszczona na początku każdej.
    static constexpr uint32_t kMaxMaterialsPerFrame = 8192;
    std::vector<std::unique_ptr<VulkanBuffer>> materialBuffers_;
    // Światła klatki (LightData, CPU zapisuje) i listy klastrów (VRAM, zapisuje compute) - po jednym na klatkę w locie.
    std::vector<std::unique_ptr<VulkanBuffer>> lightBuffers_;
    std::vector<std::unique_ptr<VulkanBuffer>> clusterBuffers_;
    VkDescriptorSetLayout clusterSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout clusterLayout_ = VK_NULL_HANDLE;
    VkPipeline clusterPipeline_ = VK_NULL_HANDLE;
    bool lightClustersEnabled_ = true;
    bool lightClusterDebug_ = false;
    bool lightLimitWarned_ = false;   // ostrzeżenie o przekroczeniu kMaxLights tylko raz
    std::unordered_map<uint64_t, uint32_t> materialRecordIndex_;
    uint32_t materialsUsed_ = 0;                // rekordy zapisane w tej klatce (profiler)
    bool materialOverflowWarned_ = false;
    uint32_t shadowDrawCalls_ = 0;             // polecenia rysowania cieni w tej klatce (profiler)
    uint64_t shadowTriangles_ = 0;             // i ich trójkąty (wszystkie kaskady i światła)
    // Uproszczone siatki (render/mesh_detail.h): dopuszczalny błąd w pikselach obrazu (tekselach mapy cieni);
    // ENGINE_MESH_DETAIL=<piksele>, 0 - zawsze pełne siatki (porównania).
    GraphicsQuality graphicsQuality_ = GraphicsQuality::High;
    GraphicsQualityPreset qualityPreset_;
    bool qualityApplied_ = false;               // setQualityPreset było już wołane (pierwsze musi zadziałać)
    float meshDetailPixels_ = 0.5f;
    bool instancingEnabled_ = true;             // ENGINE_INSTANCING=0 - każda paczka osobno (porównania)
    // Rezerwuje miejsce na `count` instancji w buforze klatki; zwraca wskaźnik do zapisu albo nullptr (brak miejsca).
    GpuInstanceData* allocateInstances(uint32_t count, uint32_t& base);

    SolidTexture defaultTex_;
    SolidTexture defaultNormalTex_;
    SolidTexture defaultOrmTex_;
    SolidTexture defaultBlackTex_;

    std::unordered_map<std::string, TextureResources> textures_;
    std::unordered_map<std::string, uint32_t> textureNameToIndex_;
    std::vector<uint32_t> textureHandleToIndex_;
    // Czy tekstura pod danym numerem bindless ma przezroczyste miejsca (uploadTexture sprawdza piksele) - alphaTested.
    std::array<uint8_t, kBindlessTextureCount> textureHasAlpha_{};
    uint32_t nextTextureIndex_ = 0;

    uint32_t defaultDiffuseIndex_ = 0;
    uint32_t defaultNormalIndex_ = 0;
    uint32_t defaultOrmIndex_ = 0;
    uint32_t defaultEmissiveIndex_ = 0;
    uint32_t defaultMaskIndex_ = 0;

    std::array<VkSemaphore, kMaxFrames> imageAvailableSemaphores_{};
    // Semafory sygnalizowane dla prezentacji są per OBRAZ swapchaina, nie per klatkę w locie:
    // timeline klatki nie gwarantuje, że silnik prezentacji przestał już używać semafora.
    std::vector<VkSemaphore> presentReadySemaphores_;
    std::array<uint64_t, kMaxFrames> timelineCounters_{};
    std::vector<VkCommandBuffer> commandBuffers_;
    uint32_t currentFrame_ = 0;
    PresentMode presentMode_ = PresentMode::Fifo;
    bool immediateForced_ = false;   // pomiar bez VSync - wygrywa z ustawieniami gry
    bool lightingEnabled_ = false;
    float ambientStrength_ = 0.3f;
    float ambientColor_[3] = {1.0f, 1.0f, 1.0f};
    float ambientGroundColor_[3] = {1.0f, 1.0f, 1.0f};
    bool hemisphereAmbient_ = false;   // false = ziemia ma kolor nieba (setAmbientGroundColor włącza)
    bool wireframeEnabled_ = false;
    bool tessellationEnabled_ = true;
    float tessellationLevel_ = 4.0f;
    TextureFilter textureFilter_ = TextureFilter::Anisotropic16x;
    SunShadowCascades sunCascades_;                // gdzie patrzą kaskady słońca (sun_shadow_cascades.h)
    int sunLightIndex_ = -1;                       // słońce z cieniem w tej klatce (-1 - brak)
    uint32_t activeLocalShadowSlots_ = 4;
    uint32_t shadowPcfLevel_ = 2;
    ShadowQuality shadowQuality_ = ShadowQuality::Off;       // domyślnie bez cieni - włącza gra
    ShadowQuality lastShadowQuality_ = ShadowQuality::High;  // preset przywracany przez setShadowsEnabled(true)
    bool sunHorizon_ = true;               // światło kierunkowe z dołu (y < 0) nie rzuca cieni
    bool cleanedUp_ = false;
    bool fogEnabled_ = false;
    float fogColor_[3] = {0.8f, 0.8f, 0.8f};
    float fogStart_ = 10.0f;
    float fogEnd_ = 100.0f;
    float fogDensity_ = 0.01f;

    float windTime_ = 0.0f;
    float windStrength_ = 0.3f;

    LightData storedLights_[kMaxLights] = {};
    bool storedLightShadows_[kMaxLights] = {};   // SceneLight::castShadows dla świateł z storedLights_
    int storedLightPriority_[kMaxLights] = {};    // SceneLight::shadowPriority
    uint64_t storedLightIds_[kMaxLights] = {};    // SceneLight::id (albo numer na liście + 1)
    LocalShadowSlots localShadowSlots_;                   // miejsca w atlasie cieni (local_shadows.h)
    std::vector<LocalShadowLight> localShadowLights_;     // światła lokalne z cieniem (pole - bez alokacji co klatkę)
    Vec3 shadowFocus_{};
    bool shadowFocusSet_ = false;                 // false - wybór świateł z cieniem względem kamery
    std::chrono::steady_clock::time_point lastShadowAssign_{};
    uint32_t storedLightCount_ = 0;
    JobSystem* jobSystem_ = nullptr;
    std::array<ShadowCullTask, kShadowCascades + kLocalShadowSlots * kPointShadowFaces> shadowCullTasks_{};
    // Macierze ścian kostki cieni świateł punktowych (tylko CPU - shader liczy ścianę z kierunku).
    std::array<std::array<Matrix4, kPointShadowFaces>, kLocalShadowSlots> pointFaceViewProj_{};
    size_t shadowCullTaskCount_ = 0;

    VulkanImage shadowMapImage_;
    VkImageView shadowMapView_ = VK_NULL_HANDLE;
    std::vector<VkImageView> shadowMapLayerViews_;
    VulkanSampler shadowSampler_;
    // Potoki cieni zwykłych i animowanych siatek: światła lokalne i słońce (depthClamp), każdy w wersji pełnej (bez
    // shadera pikseli - karta zapisuje samą głębokość najszybszą ścieżką) i z testem alfy (liście, kraty).
    struct ShadowPipelines {
        VkPipeline local = VK_NULL_HANDLE, sun = VK_NULL_HANDLE;
        VkPipeline localCutout = VK_NULL_HANDLE, sunCutout = VK_NULL_HANDLE;
    };
    ShadowPipelines shadowMesh_;
    ShadowPipelines shadowSkinned_;
    // Cienie terenu teselowanego (terrain_shadow).
    VkPipeline terrainShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline terrainShadowSunPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout terrainShadowPipelineLayout_ = VK_NULL_HANDLE;
    // Cienie materiałów z przemieszczeniem (displacement_shadow) - ta sama teselacja co obraz.
    VkPipeline displacementShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline displacementShadowSunPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout displacementShadowPipelineLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout shadowPipelineLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout shadowSkinnedPipelineLayout_ = VK_NULL_HANDLE;
    VkImageLayout shadowMapLayout_ = VK_IMAGE_LAYOUT_UNDEFINED;

    // GBuffer
    static constexpr int kGBufferAttachments = 4;

    // Format bufora G-Buffera. Kolor, normalna i materiał mieszczą się w 16-bit float, ale POZYCJA ŚWIATA
    // (bufor 3) potrzebuje 32 bitów: half float ma tylko 11 bitów mantysy, więc przy współrzędnych
    // rzędu 256-512 krok wynosi 0,25 jednostki. Cienie liczone z tak zaokrąglonej pozycji miały
    // regularne paski (shadow acne) niezależnie od biasu.
    VulkanImage gbufferImages_[kGBufferAttachments][kMaxFrames];
    VkImageView gbufferViews_[kGBufferAttachments][kMaxFrames] = {};
    VulkanSampler gbufferSampler_;

    // GBuffer pipeline
    VkPipelineLayout gbufferPipelineLayout_ = VK_NULL_HANDLE;
    // Kolejność rysowania (pamięć wektorów między klatkami - bez alokacji co klatkę).
    std::vector<GBufferDraw> gbufferOrder_;
    std::vector<GBufferDraw> gbufferUnsorted_;        // paczki przed sortowaniem (sortujemy same klucze)
    // Klucz sortowania (64 bity, układ w sortGBufferDraws) + numer paczki - radix sort (core/radix_sort.h).
    std::vector<SortKey64> gbufferSortKeys_;
    std::vector<SortKey64> sortScratch_;              // pamięć pomocnicza radixSort (G-Buffer i cienie)
    std::vector<VkPipeline> gbufferPipelineSlots_;   // potoki tej klatki -> mały numer do klucza sortowania

    // IBL (image_based_lighting.h) i numer jego harmonik w tablicy bindless (ustalony w createIblResources).
    std::unique_ptr<ImageBasedLighting> ibl_;
    uint32_t iblShSlot_ = 0;

    // Podsystemy z renderer_effects.cpp.
    std::unique_ptr<AmbientOcclusion> ambientOcclusion_;
    std::unique_ptr<Bloom> bloom_;
    std::unique_ptr<OcclusionCuller> occlusion_;
    std::unique_ptr<FogOfWar> fogOfWar_;
    std::array<uint32_t, kMaxFrames> fogOfWarSlots_{};   // numery obrazów mgły wojny w tablicy bindless
    std::unique_ptr<ScreenshotWriter> screenshot_;

    // --- Śledzenie promieni (ray_tracer.h; połączenie z rendererem: renderer_raytracing.cpp) ---
    std::unique_ptr<RayTracer> rayTracer_;
    // Numery wyników RT w tablicy bindless - ustalone raz w createRayTracing (jedna tabela nazw), używane przy wpisie
    // obrazów (recordRayTracedPasses) i w UBO (fillRayTracingUbo).
    struct RtBindlessSlots {
        uint32_t shadows = 0, shadowWindow = 0, lighting = 0, reflections = 0;
    } rtSlots_;
    std::vector<const SceneLight*> orderedLights_;   // setLights: kierunkowe, potem lokalne (pamięć wielokrotnego użytku)
    GlobalUBO frameUbo_{};              // kopia UBO tej klatki (kamera, klastry) - push constants przebiegów RT

    std::vector<ShadowDraw> shadowOrder_;
    std::vector<ShadowDraw> shadowUnsorted_;       // paczki cieni przed sortowaniem (sortujemy klucze)
    std::vector<SortKey64> shadowSortKeys_;
    std::vector<const RenderPacket*> shadowPacketPtrs_;
    VkPipeline gbufferPipeline_ = VK_NULL_HANDLE;         // zwykłe siatki z odrzucaniem pikseli (alfa, przejście LOD)
    VkPipeline gbufferOpaquePipeline_ = VK_NULL_HANDLE;   // pełne siatki - bez discard (gbufferMeshPipeline)

    // GBuffer skinned pipeline
    VkPipelineLayout gbufferSkinnedPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline gbufferSkinnedPipeline_ = VK_NULL_HANDLE;
    VkPipeline gbufferSkinnedDoubleSidedPipeline_ = VK_NULL_HANDLE;   // postać z otwartą siatką i materiałem dwustronnym
    VkPipeline gbufferDoubleSidedPipeline_ = VK_NULL_HANDLE;   // jak gbufferPipeline_, bez odrzucania tylnych ścian (Material::cullMode = Disabled)

    // Deferred lighting pipeline
    VkPipelineLayout deferredPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline deferredPipeline_ = VK_NULL_HANDLE;        // zwykły obraz
    VkPipeline deferredRarePipeline_ = VK_NULL_HANDLE;    // z podglądami, śledzeniem promieni i trybem bez oświetlenia
    // Granice obiektów w kadrze (Renderer::visibleSceneBounds) - liczone na początku render().
    void updateSceneBounds(const RenderScene& scene);
    bool sceneBoundsKnown_ = false;
    Vec3 sceneBoundsMin_{}, sceneBoundsMax_{};
    VkDescriptorSetLayout deferredDescriptorSetLayout_ = VK_NULL_HANDLE;

    VulkanImage hdrColorImages_[kMaxFrames];          // kolor sceny HDR (jeden na klatkę w locie)
    VkImageView hdrColorViews_[kMaxFrames] = {};
    VulkanImage uiImages_[kMaxFrames];                // warstwa GUI (jedna na klatkę w locie)
    VkImageView uiViews_[kMaxFrames] = {};
    VulkanImage uiDepthImage_;                        // głębokość GUI (rozmiar ekranu); czyszczona co klatkę, więc jedna
    VkImageView uiDepthView_ = VK_NULL_HANDLE;
    std::unique_ptr<FinalPass> finalPass_;            // przebieg końcowy i ustawienia obrazu (final_pass.h)
    HdrLuminance hdrLuminance_;                       // biel papieru i szczyt jasności na ekranie HDR
    float hdrMetadataPeakNits_ = 0.0f;                // szczyt ostatnio wysłany w metadanych swapchaina
    RenderDebugView debugView_ = RenderDebugView::None;   // podgląd danych (panel F6, ENGINE_DEBUG_VIEW)
    bool hdrRequested_ = false;                       // gra/ENGINE_HDR prosi o wyjście HDR

    // Ocean scene color (captured scene before ocean renders)
    VulkanImage sceneColorImages_[kMaxFrames];
    VkImageView sceneColorViews_[kMaxFrames] = {};
    VulkanSampler sceneColorSampler_;
};

} // namespace engine3d
