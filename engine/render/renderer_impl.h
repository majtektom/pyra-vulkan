#pragma once

/**
 * renderer_impl.h - PRYWATNY nagłówek renderera (dołączany tylko przez pliki renderer_*.cpp).
 *
 * Renderer (renderer.h) to fasada; całą pracę wykonuje Renderer::RendererImpl. Klasa jest jedna, bo przebiegi
 * dzielą zasoby (obrazy G-Buffera, mapę cieni, descriptor sety, UBO klatki), ale jej metody są rozłożone
 * po plikach według przebiegów klatki:
 *   renderer_core.cpp          - inicjalizacja, pętla klatki (render), UBO, światła, synchronizacja, fasada
 *   renderer_shadow_pass.cpp   - mapy cieni: kaskady słońca, atlas świateł lokalnych, potoki cieni
 *   renderer_gbuffer_pass.cpp  - G-Buffer: zasoby, potoki, sortowanie i rysowanie obiektów nieprzezroczystych
 *   renderer_deferred_pass.cpp - oświetlenie deferred (pełny ekran) + obiekty forward
 *   renderer_scene_copy.cpp    - kopia koloru/głębokości sceny dla oceanu (odbicia, załamania)
 *   renderer_overlay_pass.cpp  - przezroczyste, nakładka GUI, wywołania IRenderFeature
 *   renderer_textures.cpp      - tekstury, tablica bindless, indeksy tekstur paczek
 *   renderer_fog_of_war.cpp    - tekstura mgły wojny
 *   renderer_raytracing.cpp    - połączenie z podsystemem śledzenia promieni (RayTracer, ray_tracer.h)
 *   renderer_ibl.cpp           - połączenie z odbiciami i światłem otoczenia z nieba (ImageBasedLighting,
 *                                image_based_lighting.h)
 * Układ push constants: push_constants.h; rysowanie paczki materiałem: packet_draw.h.
 */
#include "profiling/profiler.h"
#include "core/env.h"
#include "core/job_system.h"
#include "render/backend/gpu_profiler.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"
#include "render/descriptor_layouts.h"
#include "render/hiz_occlusion.h"
#include "render/material_compiler.h"
#include "render/packet_draw.h"
#include "render/pipeline_builder.h"
#include "render/push_constants.h"
#include "core/radix_sort.h"
#include "render/shadow_quality.h"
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
#include "core/entity.h"
#include "core/mesh_component.h"
#include "camera/camera_component.h"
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
constexpr int kShadowCascades = 4;

// --- Układ pamięci map cieni (jedna tablica tekstur głębokości kShadowMapSize x kShadowMapSize) ---
// Warstwy 0..kShadowCascades-1: kaskady słońca (tylko pierwsze światło kierunkowe - cień na całej mapie).
// Warstwa kLocalShadowLayer: atlas 2x2 dla świateł o ograniczonym zasięgu (reflektory, punktowe),
// każde dostaje ćwiartkę (kShadowMapSize/2). Cień dostają tylko najbliższe kamerze światła lokalne.
// Wcześniej każde z 16 świateł miało 4 warstwy (64 warstwy = ok. 1 GB VRAM), dziś 5 warstw (ok. 80 MB).
constexpr uint32_t kLocalShadowSlots = 4;
// Cień światła lokalnego pojawia się / znika przez tyle sekund, gdy światło dostaje albo traci miejsce w atlasie.
constexpr float kShadowFadeSeconds = 0.3f;
// Światło, które ma już miejsce, liczy się tyle zasięgu bliżej - drobne ruchy bohatera nie przerzucają cienia
// między dwiema podobnie odległymi lampami w tę i z powrotem.
constexpr float kShadowKeepBonus = 0.25f;
constexpr uint32_t kLocalShadowLayer = kShadowCascades;
// Światło punktowe ma kostkę cieni: 6 widoków po 90 stopni w kafelkach 3x2 swojej ćwiartki atlasu
// (shader: shared/shadows/shadow_projection.slang, ta sama bliska płaszczyzna kPointShadowNear w light_types.slang).
constexpr uint32_t kPointShadowFaces = 6;
constexpr float kPointShadowNear = 0.5f;
// Światło lokalne sięga do range * kLightReachFactor (range = połowa jasności; shader light_eval.slang wygasza
// je do zera na tej odległości). Na tyle samo sięgają mapy cieni - inaczej cienie urywałyby się wcześniej
// niż światło (= kLightReachFactor w light_types.slang).
constexpr float kLightReachFactor = 2.5f;
// Domyślny rozmiar źródła światła dla miękkich cieni RT (LightComponent::sourceSize < 0): promień kuli światła
// lokalnego w jednostkach świata i promień kątowy tarczy słońca w stopniach (prawdziwe ma 0,27 - trochę więcej,
// żeby półcień był widoczny także przy niskich obiektach).
constexpr float kDefaultLightSourceRadius = 0.1f;
constexpr float kDefaultSunAngularRadiusDeg = 0.5f;
constexpr uint32_t kShadowLayerCount = kShadowCascades + 1;

struct LightData {
    Matrix4 lightViewProj[kShadowCascades];
    float position[4];    // xyz = world position (point/spot), w = warstwa mapy cieni (-1 = światło bez cienia)
    float direction[4];   // xyz = normalized direction OF light rays, w = type: 1=dir, 2=point, 3=spot
    float color[4];       // rgb = color, w = intensity multiplier
    float params[4];      // spot: innerCutoffCos, outerCutoffCos, range; w = liczba kaskad (słońce) / ćwiartka atlasu (lokalne)
};

// Światło rzucające cień w bieżącej klatce (wynik assignShadowSlots).
// Obszar odbiorców kaskady słońca (do odrzucania casterów): wycinek widoku kamery, który ta kaskada naprawdę
// oświetla (z mieszaniem 10% poprzedniej), rzucony na płaszczyznę mapy cieni - otoczka wypukła w x/y przestrzeni
// światła (clip) - oraz najdalsza od słońca odległość odbiorcy. Kwadrat kaskady jest opisany na kuli wokół
// wycinka, więc jego rogi (i część za kamerą) nie oświetlają niczego widocznego; caster, którego cień nie może
// trafić w wycinek, nie musi być rysowany. Liczone w updateUniformBuffer, używane w cullShadowCasters.
// Struktura CascadeReceivers i test shadowReachesReceivers: render/shadow_receivers.h.

struct ShadowCaster {
    uint32_t lightIndex;
    uint32_t layer;
    uint32_t cascadeCount;   // słońce: kShadowCascades, lokalne: 1
    int atlasSlot;           // -1 dla słońca, 0..3 dla świateł lokalnych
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
    uint32_t aoEnabled;         // GTAO (renderer_ao.cpp)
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
};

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
    VkViewport swapchainViewport() const {
        return VkViewport{0.0f, 0.0f, static_cast<float>(swapchain_->extent().width),
                          static_cast<float>(swapchain_->extent().height), 0.0f, 1.0f};
    }
    VkRect2D swapchainScissor() const { return VkRect2D{{0, 0}, swapchain_->extent()}; }

    // Mapy cieni: 4 kaskady słońca (warstwy 0-3) i atlas 2x2 świateł lokalnych (warstwa 4).
    // Rodzaj potoku cienia (kolejność = kolejność rysowania po sortowaniu).
    enum class ShadowDrawKind { TessellatedTerrain = 0, Mesh = 1, Skinned = 2, Displaced = 3 };
    struct ShadowDraw {
        const RenderPacket* packet = nullptr;
        ShadowDrawKind kind = ShadowDrawKind::Mesh;
        Vec3 center{}, extent{};                // granice paczki (świat): środek i połowa rozmiaru
    };
    void recordShadowPass(VkCommandBuffer cmd, const RenderScene& scene);
    void sortShadowDraws(const RenderScene& scene);
    void reuseFarCascade(uint32_t lightIndex, LightData& l, const std::array<Vec3, 8>& frustumCorners, float receiverNear,
                         float splitFar, const Vec3& shadowDir);
    void buildCascadeReceivers(CascadeReceivers& out, const std::array<Vec3, 8>& frustumCorners, float tNear, float tFar,
                               const Matrix4& lightViewProj, const Vec3& towardLight) const;
    std::array<std::array<CascadeReceivers, kShadowCascades>, kMaxLights> cascadeReceivers_{};
    // ENGINE_SHADOW_RECEIVER_CULL=0 - casterzy kaskad bez odrzucania względem odbiorców (porównania); czytane raz,
    // wspólne dla przebiegu cieni i komórek ekstrakcji (oba muszą odrzucać tak samo).
    static bool shadowReceiverCullEnabled() {
        static const bool enabled = env::flag("ENGINE_SHADOW_RECEIVER_CULL").value_or(true);
        return enabled;
    }
    // Najdalsza kaskada słońca odświeżana co farCascadeInterval_ klatek (ENGINE_SHADOW_FAR_INTERVAL, 1 - co klatkę):
    // w pozostałych klatkach jej warstwa mapy cieni zostaje z poprzedniego rysowania, a shader dostaje starą macierz -
    // tylko gdy obszar odbiorców nowego widoku mieści się w starym (receiversInside), inaczej rysujemy od nowa.
    struct FarCascadeCache {
        bool valid = false;
        uint32_t cascadeCount = 0;
        uint32_t age = 0;                 // ile klatek z rzędu użyto tej mapy ponownie
        Matrix4 matrix{};
        CascadeReceivers receivers;
        Vec3 direction{};
    };
    // Zapas casterów świeżo rysowanej dalekiej kaskady (clip; 0,04 = ok. 40 tekseli): kamera może się trochę
    // przesunąć, a mapa dalej obejmuje wszystkich odbiorców (bez niego przy ruchu kamery prawie nigdy się nie mieściła).
    static constexpr float kFarCascadeReuseMargin = 0.04f;
    // Ten sam zapas w głębokości (jednostki świata): ułamek szerokości kaskady (wiersz x macierzy ortho = 2/szerokość).
    static float farCascadeDepthSlack(const Matrix4& m) {
        const float width = 2.0f / std::max(length(Vec3{m.values[0], m.values[4], m.values[8]}), 1e-6f);
        return 0.5f * kFarCascadeReuseMargin * width;
    }
    std::array<FarCascadeCache, kMaxLights> farCascade_{};
    std::array<bool, kMaxLights> farCascadeReused_{};       // w tej klatce bez rysowania
    std::array<Matrix4, kMaxLights> farCascadeFresh_{};     // macierz, jaką kaskada miałaby dziś (dla komórek renderu)
    ShadowCullVolumes shadowCullVolumes_;   // Renderer::shadowCullVolumes - wypełniane w updateUniformBuffer

    // Zrzut ekranu z poziomu silnika (ENGINE_SCREENSHOT=plik.png, ENGINE_SCREENSHOT_TIME=<s>, domyślnie 8 s):
    // gotowy obraz swapchaina kopiowany do bufora hosta i zapisywany jako PNG - niezależnie od tego, które okno
    // jest aktywne (spectacle -a łapie okno, na którym akurat pracuje użytkownik).
    std::string screenshotPath_;
    double screenshotTime_ = 8.0;
    uint64_t screenshotStartTicks_ = 0;
    bool screenshotDone_ = false;
    std::unique_ptr<VulkanBuffer> screenshotBuffer_;
    bool screenshotDue() const;
    void recordScreenshotCopy(VkCommandBuffer cmd, uint32_t imageIndex);
    void saveScreenshot(uint64_t timelineValue);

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
        std::vector<const ShadowDraw*> draws;
    };
    // Culling cieni: każda kaskada/światło lokalne niezależnie, potem nagrywanie w kolejności.
    void cullShadowCasters(ShadowCullTask& task);
    void drawShadowCasterList(VkCommandBuffer cmd, const ShadowCullTask& task);
    void drawShadowCaster(VkCommandBuffer cmd, DrawBindCache& bound, const ShadowDraw& draw, const Matrix4& lightViewProj,
                          bool sun, uint32_t instanceBase = 0, uint32_t instanceCount = 0);
    void beginShadowLayer(VkCommandBuffer cmd, uint32_t layer);
    void setShadowViewport(VkCommandBuffer cmd, int atlasSlot, int cubeFace = -1);

    // G-Buffer: obiekty nieprzezroczyste zapisują albedo, normalne, materiał i pozycję (oświetlenie - deferred).
    void recordGBufferPass(VkCommandBuffer cmd, const RenderScene& scene, uint32_t imageIndex);
    void beginGBufferRendering(VkCommandBuffer cmd, uint32_t imageIndex);
    void sortGBufferDraws(const RenderScene& scene);
    void drawGBufferPacket(VkCommandBuffer cmd, DrawBindCache& bound, const RenderPacket& packet);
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

    // Test zasłonięcia (renderer_occlusion.cpp, hiz_occlusion.h): po G-Bufferze compute shader zapisuje najdalszą
    // i najbliższą głębokość w kaflach 16 x 16 px do bufora slotu klatki; kolejne klatki pomijają w G-Bufferze
    // paczki, które ta głębokość na pewno zasłania; ekstrakcja (RenderCells) robi ten sam test dla całych komórek.
    // ENGINE_OCCLUSION=0 - wyłączone.
    void createOcclusionResources();
    void destroyOcclusionResources();
    void prepareOcclusion(const RenderView& view);   // przed G-Bufferem: najnowsza ukończona klatka z kaflami
    void recordDepthTiles(VkCommandBuffer cmd, uint32_t imageIndex, const RenderView& view);
    [[nodiscard]] bool occludedInGBuffer(const RenderPacket& packet) const;
    // Najnowszy ukończony slot z kaflami (-1 - brak) i jego kopia dla ekstrakcji (Renderer::depthTilesSnapshot).
    [[nodiscard]] int latestDepthTilesSlot() const;
    bool depthTilesSnapshot(HiZFrame& frame, std::vector<float>& tiles) const;

    // GTAO (renderer_ao.cpp, ao/gtao.slang): po G-Bufferze zasłonięcie światła otoczenia w połowie rozdzielczości
    // + rozmycie; deferred mnoży przez nie światło otoczenia (surface_lighting.slang). ENGINE_AO=0 - wyłączone.
    void createAoResources();
    void destroyAoResources();
    void recordAmbientOcclusion(VkCommandBuffer cmd, const RenderView& view);
    // GTAO: włączenie, promień w jednostkach świata (dopasować do skali gry) i siła przyciemnienia światła otoczenia.
    [[nodiscard]] bool aoActive() const { return aoEnabled_ && aoPipeline_ != VK_NULL_HANDLE; }
    void setAmbientOcclusion(bool enabled, float radius, float strength) {
        // Zmienne ENGINE_AO_* (porównania, strojenie) wygrywają z ustawieniem gry.
        if (!env::isSet("ENGINE_AO")) aoEnabled_ = enabled;
        if (radius > 0.0f && !env::isSet("ENGINE_AO_RADIUS")) aoRadius_ = radius;
        if (strength > 0.0f && !env::isSet("ENGINE_AO_STRENGTH")) aoStrength_ = strength;
    }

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
    void setBloomEnabled(bool enabled) { bloomEnabled_ = enabled; }
    [[nodiscard]] bool bloomEnabled() const { return bloomEnabled_; }
    void enableGpuProfiling();

    // Część 2: ocean i obiekty przezroczyste (głębokość tylko do odczytu).
    void recordTransparentPass(VkCommandBuffer cmd, const RenderScene& scene, const RenderView& view, uint32_t imageIndex);

    // Część 3: nakładka (GUI, tekst) z własnym, wyczyszczonym buforem głębokości.
    bool recordOverlayPass(VkCommandBuffer cmd, const RenderView& view, uint32_t imageIndex);   // true - narysowano GUI


    TextureHandle loadTexture(const std::string& name, const std::string& path, bool mirroredRepeat, bool disableAlpha = false);

    TextureHandle loadTextureFromMemory(const std::string& name, const std::vector<float>& data, uint32_t width, uint32_t height, bool mirroredRepeat);

    TextureHandle loadTextureFromRgba8(const std::string& name, std::vector<uint8_t> pixels,
                                       uint32_t width, uint32_t height, bool mirroredRepeat);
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
    void setToneMapping(ToneMapping mode, float exposure);    // renderer_tonemap.cpp
    void setAntialiasing(bool enabled);                       // renderer_tonemap.cpp (FXAA)
    [[nodiscard]] bool antialiasing() const { return antialiasing_; }
    void setHdrOutput(bool enabled);                          // renderer_tonemap.cpp
    void setHdrLuminance(float peakNits, float paperWhiteNits);
    [[nodiscard]] bool hdrOutputActive() const;
    [[nodiscard]] bool hdrOutputSupported() const;
    [[nodiscard]] float hdrHeadroom() const;
    [[nodiscard]] ToneMapping toneMapping() const { return toneMapping_; }
    void setDebugView(RenderDebugView view);
    [[nodiscard]] RenderDebugView debugView() const { return debugView_; }
    VkFormat depthFormat() const { return swapchain_ ? swapchain_->depthFormat() : VK_FORMAT_UNDEFINED; }

    VkDescriptorSetLayout descriptorSetLayout() const { return descriptorSetLayout_; }
    VkCommandPool commandPool() const { return vulkanContext_->commandPool(); }
    VkQueue graphicsQueue() const { return vulkanContext_->graphicsQueue(); }
    VkExtent2D extent() const { return swapchain_ ? swapchain_->extent() : VkExtent2D{0,0}; }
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

    // ---------------------------------------------------------------------------------
    // Mgła wojny: tekstura widoczności R8 kFogOfWarSize^2, osobna na każdą klatkę w locie (na początku klatki, po jej
    // timeline, CPU kopiuje dane prosto do jej obrazu - hostImageCopy; bez wyścigu z klatką, która jeszcze czyta
    // poprzednią wersję). Shadery czytają ją z tablicy bindless
    // (indeks bieżącej klatki w UBO: fowTextureIndex) - shared/lighting/surface_lighting.slang, applyAtmosphere().
    // ---------------------------------------------------------------------------------
    static constexpr uint32_t kFowSize = Renderer::kFogOfWarSize;
    VulkanImage fowImage_[kMaxFrames];
    VkImageView fowView_[kMaxFrames]{};
    VulkanSampler fowSampler_;
    std::vector<uint8_t> fowData_ = std::vector<uint8_t>(kFowSize * kFowSize, 255);
    uint64_t fowVersion_ = 1;
    uint64_t fowUploaded_[kMaxFrames]{};
    uint32_t fowBindless_[kMaxFrames]{};   // indeksy w tablicy bindless (teren czyta mgłę stamtąd)
    bool fowEnabled_ = false;
    float fowOriginX_ = 0.0f, fowOriginZ_ = 0.0f, fowSize_ = 1.0f, fowExplored_ = 0.45f;

    void createFogOfWarResources();


    // Na początku klatki: gdy dane widoczności się zmieniły, przesyłamy je do obrazu tej klatki.
    void uploadFogOfWarIfChanged();

    void setFogOfWar(bool enabled, float originX, float originZ, float worldSize, float exploredBrightness);
    // Nowa mapa widoczności mgły wojny (1 bajt na komórkę); wersja +1 - wyślemy ją na GPU przy najbliższej klatce.
    void updateFogOfWar(const std::vector<uint8_t>& visibility) {
        if (visibility.size() != fowData_.size()) return;
        fowData_ = visibility;
        ++fowVersion_;
    }

    void destroyFogOfWarResources();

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
        activeShadowCascades_ = std::max(1u, preset.cascades);
        activeLocalShadowSlots_ = preset.localLights;
        shadowPcfLevel_ = preset.pcfLevel;
        LOG_INFO("[cienie] preset={} kaskady={} lokalne={} pcf={}", static_cast<int>(quality), activeShadowCascades_,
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
        dirShadowHalfSize_ = std::max(1.0f, halfSize);
        dirShadowStart_ = std::max(0.0f, startDistance);
        dirShadowLambda_ = std::clamp(splitLambda, 0.0f, 1.0f);
    }

    /**
     * Podział kaskad (Practical Split Scheme): mieszanka podziału logarytmicznego (gęstsze kaskady
     * blisko kamery) i równomiernego, sterowana lambda. Kaskady obejmują głębokości widoku
     * [start, koniec], gdzie start = max(near kamery, dirShadowStart_) - kamera RTS widzi teren
     * dopiero z pewnej odległości, więc nie marnujemy rozdzielczości na pustą przestrzeń.
     * Wynik: dirShadowSplitDepths_[i] = dalsza granica kaskady i (głębokość w przestrzeni widoku).
     */
    void computeCascadeSplits(float nearDepth, float startDepth, float farDepth);

    /**
     * Zakres głębokości (w przestrzeni widoku), w którym kamera widzi geometrię: z granic paczek
     * nieprzezroczystych (siatki, węzły terenu), które mogą być w kadrze. Pozwala rozłożyć kaskady cieni
     * tam, gdzie coś jest - np. kamera wysoko nad terenem nie marnuje kaskad na pusty odcinek między sobą
     * a ziemią, a oddalenie kamery nie "wypycha" terenu poza zasięg cieni.
     */
    void updateVisibleDepthRange(const RenderScene& scene, const RenderView& v);

    void setAmbientColor(float r, float g, float b) {
        ambientColor_[0] = r; ambientColor_[1] = g; ambientColor_[2] = b;
    }
    // Kolor otoczenia od ziemi. Dopóki gra go nie poda, ziemia = niebo (jednolite otoczenie jak dawniej).
    void setAmbientGroundColor(float r, float g, float b) {
        ambientGroundColor_[0] = r; ambientGroundColor_[1] = g; ambientGroundColor_[2] = b;
        hemisphereAmbient_ = true;
    }

    void setLights(const std::vector<SceneLight>& lights);

    /**
     * Wybiera światła rzucające cień w tej klatce i przydziela im miejsce w tablicy map cieni:
     *  - pierwsze światło kierunkowe (słońce) -> kaskady w warstwach 0..kShadowCascades-1,
     *  - światła lokalne (reflektor, punktowe): do kLocalShadowSlots najbliższych kamerze, których zasięg
     *    sięga w obszar cieni (odległość - zasięg < zasięg cieni) -> ćwiartki atlasu w warstwie kLocalShadowLayer.
     * Pozostałe światła oświetlają scenę normalnie, ale bez cienia (position.w = -1).
     */
    void assignShadowSlots(const Vec3& cameraPos);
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

    // invViewProj = inverse(projekcja * widok) - liczona raz w updateUniformBuffer (ta sama trafia do UBO).
    static std::array<Vec3, 8> buildCameraFrustumCorners(const Matrix4& invViewProj);

    // Macierz widok-rzut jednej kaskady słońca: projekcja ortogonalna (promienie równoległe) obejmująca kulę wokół
    // wycinka widoku kamery. Kroki opisane w środku.
    Matrix4 buildDirectionalCascadeMatrix(const std::array<Vec3, 8>& frustumCorners,
                                          const Vec3& lightDirection,
                                          float splitNear,
                                          float splitFar) const {
        // 8 narożników wycinka widoku kamery między splitNear a splitFar (ułamki głębokości): interpolacja wzdłuż 4 krawędzi
        // bryły widzenia od płaszczyzny bliskiej do dalekiej.
        std::array<Vec3, 8> cascadeCorners{};
        for (int i = 0; i < 4; ++i) {
            const Vec3 nearCorner = frustumCorners[i];
            const Vec3 farCorner = frustumCorners[i + 4];
            cascadeCorners[i] = lerp(nearCorner, farCorner, splitNear);
            cascadeCorners[i + 4] = lerp(nearCorner, farCorner, splitFar);
        }

        // Środek wycinka = średnia 8 narożników.
        Vec3 center{0.0f, 0.0f, 0.0f};
        for (const Vec3& corner : cascadeCorners) {
            center = center + corner;
        }
        center = center * (1.0f / static_cast<float>(cascadeCorners.size()));

        // Promień kuli opisanej na wycinku - kula nie zmienia rozmiaru przy obrocie kamery, więc skala mapy cieni jest
        // stała (zaokrąglenie do 1/16 - drobne zmiany promienia też nie zmieniają skali).
        float radius = 0.0f;
        for (const Vec3& corner : cascadeCorners) {
            const Vec3 delta = corner - center;
            radius = std::max(radius, std::sqrt(dot(delta, delta)));
        }
        radius = std::max(radius, 8.0f);
        radius = std::ceil(radius * 16.0f) / 16.0f;

        // Osie układu światła: przód = kierunek padania promieni, prawo i góra prostopadłe (gdy słońce prawie w zenicie,
        // pomocnicza oś "góra" musi być inna niż Y, inaczej iloczyn wektorowy da zero).
        Vec3 up = std::abs(lightDirection.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        const Vec3 lightForward = normalize(lightDirection * -1.0f);
        const Vec3 lightRight = normalize(cross(lightForward, up));
        const Vec3 lightUp = cross(lightRight, lightForward);
        // Stabilizacja: środek kaskady przesuwamy tylko o całe teksele mapy cieni. Bez tego przy każdym ruchu kamery
        // krawędzie cieni padałyby na inne teksele i "pełzały" (migotanie schodków).
        const float texelSize = (radius * 2.0f) / static_cast<float>(kShadowMapSize);
        const float snappedX = std::round(dot(center, lightRight) / texelSize) * texelSize;
        const float snappedY = std::round(dot(center, lightUp) / texelSize) * texelSize;
        center = center + (lightRight * (snappedX - dot(center, lightRight)) + lightUp * (snappedY - dot(center, lightUp)));

        // "Kamera" słońca: cofnięta od środka kaskady w stronę słońca i patrząca na środek.
        const Vec3 lightPosition = center + lightDirection * (radius * 2.0f);
        const Matrix4 lightView = lookAt(lightPosition, center, up);

        // Zakres głębokości w układzie światła: od najbliższego do najdalszego narożnika kaskady (plus zapas niżej -
        // casterzy przed kaskadą, np. góra między słońcem a kamerą, też muszą trafić do mapy).
        float minZ = std::numeric_limits<float>::max();
        float maxZ = std::numeric_limits<float>::lowest();

        for (const Vec3& corner : cascadeCorners) {
            const Vec3 lightSpace = transformPoint(lightView, corner);
            minZ = std::min(minZ, lightSpace.z);
            maxZ = std::max(maxZ, lightSpace.z);
        }

        // Stały, symetryczny obszar XY zachowuje stabilizację do siatki tekseli.
        // Ciasne min/max zmieniało skalę projekcji przy każdym obrocie kamery,
        // przez co krawędzie cieni migotały mimo zaokrąglania środka.
        const float zPadding = std::max(80.0f, radius);
        const float nearPlane = std::max(0.5f, -maxZ - zPadding);
        const float farPlane = std::max(nearPlane + 1.0f, -minZ + zPadding);
        return multiply(ortho(-radius, radius, -radius, radius, nearPlane, farPlane), lightView);
    }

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
    static constexpr VkFormat kBloomFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    // Push constants przebiegu końcowego - ten sam układ co struktura TonemapPush w post/tonemap.slang.
    struct TonemapPush {
        float exposure;
        uint32_t mode;            // ToneMapping
        uint32_t outputMode;      // OutputColorSpace
        uint32_t uiPresent;
        float paperWhiteNits;
        float peakNits;
        uint32_t debugView;       // 1 - mapa jasności HDR, 2 - mapy cieni (RenderDebugView)
        float bloomIntensity;     // ile poświaty dodać (0 = bloom wyłączony)
        uint32_t antialiasing;    // 1 - FXAA (shared/post/fxaa.slang)
        uint32_t shadowCascades;  // podgląd map cieni: kaskady słońca w użyciu
        uint32_t shadowLocalLayer; // podgląd map cieni: warstwa atlasu świateł lokalnych
        uint32_t pad;
    };
    static_assert(sizeof(TonemapPush) == 48, "TonemapPush musi odpowiadać blokowi w tonemap.slang");
    // Push constants przebiegu bloom (post/bloom.slang): próg jasności, rozmycie i ekspozycja.
    struct BloomPush {
        float invSizeX;   // 1 / szerokość obrazu bloom
        float invSizeY;   // 1 / wysokość obrazu bloom
        float dirX;       // kierunek rozmycia (1,0 / 0,1); prefilter: 0,0
        float dirY;
        float threshold;  // jasność, od której zaczyna się poświata (1,0 = biel papieru)
        float knee;       // miękkość progu
        float exposure;   // ekspozycja sceny (próg na tych samych wartościach co tonemapowanie)
        float pad;
    };
    static_assert(sizeof(BloomPush) == 32, "BloomPush musi odpowiadać blokowi w bloom.slang");
    void createHdrTargets();          // zależne od rozdzielczości - przy starcie i zmianie okna
    void destroyHdrTargets();
    void createTonemapResources();    // raz przy starcie: układ, ustawienia z ENGINE_*, potok
    void createTonemapPipeline();     // przy starcie i po zmianie formatu swapchaina (HDR wł./wył.)
    void destroyTonemapPipeline();
    void createBloomResources();      // raz przy starcie: sampler, układy i potoki bloom
    void destroyBloomResources();
    void createBloomTargets();        // obrazy zależne od rozdzielczości (przy starcie i zmianie okna)
    void destroyBloomTargets();
    void recordBloomPass(VkCommandBuffer cmd);
    void setHdrOutputNow(bool enabled);
    [[nodiscard]] float effectiveHdrPaperWhiteNits() const;
    [[nodiscard]] float effectiveHdrPeakNits() const;
    void recordTonemapPass(VkCommandBuffer cmd, uint32_t imageIndex, bool uiDrawn);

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
    uint32_t shadowDrawCalls_ = 0;             // polecenia rysowania cieni w tej klatce (profiler)                // ile macierzy zapisano w buforze bieżącej klatki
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
    bool lightingEnabled_ = false;
    float ambientStrength_ = 0.3f;
    float ambientColor_[3] = {1.0f, 1.0f, 1.0f};
    float ambientGroundColor_[3] = {1.0f, 1.0f, 1.0f};
    bool hemisphereAmbient_ = false;   // false = ziemia ma kolor nieba (setAmbientGroundColor włącza)
    bool wireframeEnabled_ = false;
    bool tessellationEnabled_ = true;
    float tessellationLevel_ = 4.0f;
    TextureFilter textureFilter_ = TextureFilter::Anisotropic16x;
    float dirShadowHalfSize_ = 100.0f;
    std::array<float, kShadowCascades> dirShadowSplitDepths_ = {50.0f, 150.0f, 400.0f, 1000.0f};
    float shadowFarDepth_ = 1000.0f;                  // koniec zasięgu kaskad w bieżącej klatce
    bool visDepthValid_ = false;
    bool visDepthSmoothed_ = false;                      // zakres głębokości widocznej geometrii (updateVisibleDepthRange)
    float visMinDepth_ = 0.0f, visMaxDepth_ = 0.0f;   // ustabilizowany kierunek świateł kierunkowych dla map cieni
    float dirShadowSplitStart_ = 0.0f;
    uint32_t activeShadowCascades_ = 4;
    uint32_t activeLocalShadowSlots_ = 4;
    uint32_t shadowPcfLevel_ = 2;
    ShadowQuality shadowQuality_ = ShadowQuality::Off;       // domyślnie bez cieni - włącza gra
    ShadowQuality lastShadowQuality_ = ShadowQuality::High;  // preset przywracany przez setShadowsEnabled(true)
    float dirShadowStart_ = 0.0f;     // od jakiej głębokości widoku zaczynają się kaskady
    float dirShadowLambda_ = 0.6f;    // 0 = podział równomierny, 1 = logarytmiczny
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
    // Miejsce w atlasie cieni świateł lokalnych: które światło je ma i jak mocny jest jego cień (0..1 - cień
    // pojawia się i znika płynnie przez kShadowFadeSeconds zamiast przeskakiwać między lampami).
    struct LocalShadowSlot {
        uint64_t id = 0;
        float fade = 0.0f;
        bool used = false;
    };
    std::array<LocalShadowSlot, kLocalShadowSlots> localShadowSlots_{};
    Vec3 shadowFocus_{};
    bool shadowFocusSet_ = false;                 // false - wybór świateł z cieniem względem kamery
    std::chrono::steady_clock::time_point lastShadowAssign_{};
    std::vector<ShadowCaster> shadowCasters_;   // światła rzucające cień w bieżącej klatce
    uint32_t storedLightCount_ = 0;
    JobSystem* jobSystem_ = nullptr;
    std::array<ShadowCullTask, kShadowCascades + kLocalShadowSlots * kPointShadowFaces> shadowCullTasks_{};
    // Macierze ścian kostki cieni świateł punktowych (tylko CPU - shader liczy ścianę z kierunku).
    std::array<std::array<Matrix4, kPointShadowFaces>, kLocalShadowSlots> pointFaceViewProj_{};
    size_t shadowCullTaskCount_ = 0;

    static constexpr uint32_t kShadowMapSize = 2048;
    VulkanImage shadowMapImage_;
    VkImageView shadowMapView_ = VK_NULL_HANDLE;
    std::vector<VkImageView> shadowMapLayerViews_;
    VulkanSampler shadowSampler_;
    VkPipeline shadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline shadowSunPipeline_ = VK_NULL_HANDLE;
    // Cienie terenu teselowanego (terrain_shadow).
    VkPipeline terrainShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline terrainShadowSunPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout terrainShadowPipelineLayout_ = VK_NULL_HANDLE;          // jak shadowPipeline_, z depthClamp (kaskady słońca)
    // Cienie materiałów z przemieszczeniem (displacement_shadow) - ta sama teselacja co obraz.
    VkPipeline displacementShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline displacementShadowSunPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout displacementShadowPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline shadowSkinnedSunPipeline_ = VK_NULL_HANDLE;
    VkPipelineLayout shadowPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline shadowSkinnedPipeline_ = VK_NULL_HANDLE;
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
    // Pola potrzebne do łączenia serii instancji są KOPIOWANE z paczki: gbufferBatchEnd czyta wtedy ten mały
    // element tablicy, a nie skacze po paczkach (~400 B każda, rozrzucone w pamięci) - mniej chybień cache.
    struct GBufferDraw {
        VkBuffer vertexBuffer = VK_NULL_HANDLE; // siatka (grupowanie tych samych modeli)
        uint32_t materialIndex = 0;             // rekord materiału (serie do instancingu - ten sam = identyczny materiał)
        int group = 0;                          // 0 zwykłe, 1 animowane, 2 własny materiał (teren)
        VkPipeline pipeline = VK_NULL_HANDLE;   // potok materiału dla grupy 2 / dwustronny dla grupy 0
        const RenderPacket* packet = nullptr;
    };
    std::vector<GBufferDraw> gbufferOrder_;
    std::vector<GBufferDraw> gbufferUnsorted_;        // paczki przed sortowaniem (sortujemy same klucze)
    // Klucz sortowania (64 bity, układ w sortGBufferDraws) + numer paczki - radix sort (core/radix_sort.h).
    std::vector<SortKey64> gbufferSortKeys_;
    std::vector<SortKey64> sortScratch_;              // pamięć pomocnicza radixSort (G-Buffer i cienie)
    std::vector<VkPipeline> gbufferPipelineSlots_;   // potoki tej klatki -> mały numer do klucza sortowania

    // IBL (image_based_lighting.h) i numer jego harmonik w tablicy bindless (ustalony w createIblResources).
    std::unique_ptr<ImageBasedLighting> ibl_;
    uint32_t iblShSlot_ = 0;

    // GTAO: surowe (zasłonięcie, odległość) i rozmyte - osobne obrazy dla każdej klatki w locie, układ GENERAL.
    VulkanImage aoRawImage_[kMaxFrames];
    VulkanImage aoImage_[kMaxFrames];
    VkImageView aoRawView_[kMaxFrames] = {};
    VkImageView aoView_[kMaxFrames] = {};
    bool aoImageReady_[kMaxFrames] = {};   // po pierwszym użyciu (bariera z UNDEFINED)
    uint32_t aoWidth_ = 0, aoHeight_ = 0;
    VulkanSampler aoSampler_;
    VkDescriptorSetLayout aoSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout aoLayout_ = VK_NULL_HANDLE;
    VkPipeline aoPipeline_ = VK_NULL_HANDLE;
    VkPipeline aoBlurPipeline_ = VK_NULL_HANDLE;
    bool aoEnabled_ = true;
    float aoRadius_ = 3.0f;      // jednostki świata
    float aoStrength_ = 1.5f;    // wykładnik (więcej = ciemniej)

    // --- Śledzenie promieni (ray_tracer.h; połączenie z rendererem: renderer_raytracing.cpp) ---
    std::unique_ptr<RayTracer> rayTracer_;
    // Numery wyników RT w tablicy bindless - ustalone raz w createRayTracing (jedna tabela nazw), używane przy wpisie
    // obrazów (recordRayTracedPasses) i w UBO (fillRayTracingUbo).
    struct RtBindlessSlots {
        uint32_t shadows = 0, shadowWindow = 0, lighting = 0, reflections = 0;
    } rtSlots_;
    std::vector<const SceneLight*> orderedLights_;   // setLights: kierunkowe, potem lokalne (pamięć wielokrotnego użytku)
    GlobalUBO frameUbo_{};              // kopia UBO tej klatki (kamera, klastry) - push constants przebiegów RT

    // Kafle głębokości klatki zapisane w slocie (bufor czytany przez CPU) i kamera, z którą je narysowano.
    struct OcclusionSlot {
        std::unique_ptr<VulkanBuffer> buffer;
        HiZFrame frame;          // frame.tiles - wskaźnik do zmapowanego bufora
        bool written = false;    // klatka tego slotu zapisała kafle (po ukończeniu - dane gotowe)
    };
    std::array<OcclusionSlot, kMaxFrames> occlusion_;
    bool occlusionEnabled_ = true;   // ENGINE_OCCLUSION=0 - wyłączone (porównania)
    bool occlusionReady_ = false;       // w tej klatce jest z czym porównywać (occlusionFrame_)
    HiZFrame occlusionFrame_;
    std::vector<float> occlusionTiles_;   // kopia kafli occlusionFrame_ w zwykłej pamięci
    float occlusionCameraMove_ = 0.0f;  // przesunięcie kamery od klatki occlusionFrame_
    VkDescriptorSetLayout depthTilesSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout depthTilesLayout_ = VK_NULL_HANDLE;
    VkPipeline depthTilesPipeline_ = VK_NULL_HANDLE;
    std::vector<ShadowDraw> shadowOrder_;
    std::vector<ShadowDraw> shadowUnsorted_;       // paczki cieni przed sortowaniem (sortujemy klucze)
    std::vector<SortKey64> shadowSortKeys_;
    std::vector<const RenderPacket*> shadowPacketPtrs_;
    struct ShadowCandidate {
        uint32_t light;
        int priority;
        float score;   // odległość punktu skupienia od zasięgu światła (mniej = ważniejsze)
    };
    std::vector<ShadowCandidate> shadowCandidates_;   // assignShadowSlots - bez alokacji co klatkę
    VkPipeline gbufferPipeline_ = VK_NULL_HANDLE;

    // GBuffer skinned pipeline
    VkPipelineLayout gbufferSkinnedPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline gbufferSkinnedPipeline_ = VK_NULL_HANDLE;
    VkPipeline gbufferDoubleSidedPipeline_ = VK_NULL_HANDLE;   // jak gbufferPipeline_, bez odrzucania tylnych ścian (Material::cullMode = Disabled)

    // Deferred lighting pipeline
    VkPipelineLayout deferredPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline deferredPipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout deferredDescriptorSetLayout_ = VK_NULL_HANDLE;

    VulkanImage hdrColorImages_[kMaxFrames];          // kolor sceny HDR (jeden na klatkę w locie)
    VkImageView hdrColorViews_[kMaxFrames] = {};
    VkDescriptorSetLayout tonemapSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout tonemapLayout_ = VK_NULL_HANDLE;
    VkPipeline tonemapPipeline_ = VK_NULL_HANDLE;
    VkFormat tonemapPipelineFormat_ = VK_FORMAT_UNDEFINED;   // format swapchaina, dla którego zbudowano potok
    ToneMapping toneMapping_ = ToneMapping::None;
    float exposure_ = 1.0f;

    // Bloom (renderer_bloom.cpp): poświata jasnych miejsc sceny HDR. Dwa obrazy w połowie rozdzielczości
    // na klatkę w locie - jasny obraz po progu i wynik naprzemiennych rozmyć H/V.
    VulkanImage bloomImages_[kMaxFrames][2];
    VkImageView bloomViews_[kMaxFrames][2] = {};
    VulkanSampler bloomSampler_;
    VkDescriptorSetLayout bloomSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout bloomLayout_ = VK_NULL_HANDLE;
    VkPipeline bloomPrefilterPipeline_ = VK_NULL_HANDLE;
    VkPipeline bloomBlurPipeline_ = VK_NULL_HANDLE;
    bool bloomEnabled_ = true;                        // ENGINE_BLOOM=0 wyłącza
    bool antialiasing_ = true;                        // FXAA w przebiegu końcowym (ENGINE_FXAA=0|1 wygrywa z grą)
    float bloomThreshold_ = 1.0f;                     // jasność, od której zaczyna się poświata (biel papieru)
    float bloomKnee_ = 0.5f;                          // miękkie przejście progu
    float bloomIntensity_ = 0.35f;                    // ile poświaty dodać do sceny (ENGINE_BLOOM_INTENSITY)
    VulkanImage uiImages_[kMaxFrames];                // warstwa GUI (jedna na klatkę w locie)
    VkImageView uiViews_[kMaxFrames] = {};
    bool hdrPeakFixed_ = false;                       // szczyt z ENGINE_HDR_PEAK / gry, nie z ekranu
    bool hdrPaperWhiteFixed_ = false;                 // biel papieru z ENGINE_HDR_PAPER_WHITE / gry
    float hdrMetadataPeakNits_ = 0.0f;                // szczyt ostatnio wysłany w metadanych swapchaina
    RenderDebugView debugView_ = RenderDebugView::None;   // podgląd danych (panel F6, ENGINE_DEBUG_VIEW)
    bool hdrRequested_ = false;                       // gra/ENGINE_HDR prosi o wyjście HDR
    float hdrPeakNits_ = 1000.0f;                     // jasność szczytowa ekranu HDR
    // Biel papieru (1,0 sceny i GUI) w nitach. Domyślnie trochę jaśniejsza od bieli SDR (203 nity), żeby
    // HDR było wyraźnie jaśniejsze od zwykłego obrazu; ENGINE_HDR_PAPER_WHITE / setHdrLuminance zmieniają.
    float hdrPaperWhiteNits_ = 260.0f;

    // Ocean scene color (captured scene before ocean renders)
    VulkanImage sceneColorImages_[kMaxFrames];
    VkImageView sceneColorViews_[kMaxFrames] = {};
    VulkanSampler sceneColorSampler_;
    VulkanSampler shadowPreviewSampler_;   // mapy cieni bez porównania - podgląd w przebiegu końcowym

};

} // namespace engine3d
