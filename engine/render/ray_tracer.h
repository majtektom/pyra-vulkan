#pragma once

/**
 * ray_tracer.h - podsystem śledzenia promieni (ray query) wydzielony z renderera.
 *
 * RayTracer posiada wszystko, co dotyczy RT: struktury przyspieszające (BVH), potoki compute, obrazy wyników i
 * historii oraz przełączniki efektów. O reszcie renderera wie tylko tyle, ile dostanie w parametrach:
 *   - przy tworzeniu: kontekst Vulkana i układ setu klatki (set 0 - UBO, bindless, materiały, światła),
 *   - co klatkę: bufor poleceń, numer klatki w locie, set klatki, widoki G-Buffera (RtFrameInputs).
 * Wyniki (maska cieni, półcień, oświetlenie, odbicia) udostępnia jako widoki obrazów - renderer sam wpisuje je do
 * tablicy bindless, z której czyta deferred (shared/raytracing/rt_lighting.slang). Dzięki temu RT nie zależy od tablicy
 * tekstur ani od UBO, a renderer nie zna szczegółów BVH i odszumiania.
 *
 * Pliki:
 *   ray_tracer.cpp         - tworzenie/niszczenie potoków i obrazów, przełączniki, wspólne parametry przebiegów
 *   ray_tracer_scene.cpp   - BVH sceny co klatkę (BLAS siatek, skinning postaci, TLAS), wycofywanie struktur
 *   ray_tracer_passes.cpp  - przebiegi: cienie (ostre/miękkie), oświetlenie RT, odbicia RT
 * Połączenie z rendererem: renderer_raytracing.cpp. Opis metod: doc/2_renderer/09_sledzenie_promieni.md.
 */
#include "core/function_ref.h"
#include "core/math.h"
#include "core/types.h"
#include "render/backend/gpu_profiler.h"
#include "render/backend/ray_tracing.h"
#include "render/backend/vulkan_image.h"
#include "render/backend/vulkan_resources.h"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>

namespace engine3d {

class RenderScene;
struct RenderPacket;

// Parametry przebiegów śledzenia promieni (RtPushData w rt/rt_push_common.slang) - jeden blok dla promieni cieni,
// promieni oświetlenia i kroków odszumiania. Kamera, światła i klastry są w UBO klatki (shared/frame/globals.slang).
struct RtPush {
    float prevViewProj[16];   // widok-rzut poprzedniej klatki (reprojekcja historii oświetlenia)
    uint32_t outWidth, outHeight;    // rozmiar obrazu wyjścia przebiegu
    uint32_t fullWidth, fullHeight;  // rozmiar ekranu (G-Buffera)
    uint32_t frame;           // numer klatki - ziarno liczb losowych kierunków promieni
    uint32_t filterStep;      // rozmycie à-trous: odstęp próbek
    uint32_t historyValid;    // 0 - bez historii (pierwsza klatka, nowy rozmiar)
    uint32_t pad0;            // odbicia RT: 1 - ostatni przebieg rozmycia (wynik przemnożony przez wagę)
    float maxHistory;         // najwięcej klatek w średniej
    float hitSkyScale;        // ile światła nieba dostaje trafiona powierzchnia
    float rayLength;          // zasięg promieni
    float softShadows;        // cienie RT: 1 - promienie do losowego punktu źródła (półcień), 0 - do środka (ostre)
};
static_assert(sizeof(RtPush) == 112, "układ jak RtPushData w rt/rt_push_common.slang");

// Opis obiektu TLAS dla shaderów RT (RtInstance w rt/rt_common.slang).
struct RtInstanceData {
    uint64_t vertexAddress;
    uint64_t indexAddress;
    uint32_t materialIndex;
    uint32_t flags;           // bit 0 - test alfy, bit 1 - teren, bit 2 - przezroczysty
    uint32_t pad0;
    uint32_t pad1;
};
static_assert(sizeof(RtInstanceData) == 32, "układ jak RtInstance w rt/rt_common.slang");

// To, czego przebiegi RT potrzebują od renderera w danej klatce (po G-Bufferze).
struct RtFrameInputs {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    uint32_t frame = 0;                       // numer klatki w locie (slot TLAS, G-Buffera, setu klatki)
    VkExtent2D screen{};                      // rozmiar G-Buffera
    VkDescriptorSet frameSet = VK_NULL_HANDLE; // set 0 klatki (UBO, bindless, materiały, światła)
    VkImageView gbufferNormal = VK_NULL_HANDLE;
    VkImageView gbufferDepth = VK_NULL_HANDLE;   // głębokość w układzie kamery (cel 3 G-Buffera)
    float clusterFar = 0.0f;                  // daleka płaszczyzna klastrów świateł - z niej zasięg promieni
    vk::GpuProfiler* profiler = nullptr;      // sekcje czasu GPU kroków miękkich cieni (wymagany)
};

class RayTracer {
public:
    static constexpr uint32_t kFrames = kFramesInFlight;
    // Czy obiekt ma dziury z alfy tekstury (liście, kraty) - o trafieniu decyduje wtedy shader. Regułę zna renderer
    // (tekstury z przezroczystymi tekselami), więc podaje ją przy budowie BVH. FunctionRef - odwołanie bez kopii
    // lambdy (core/function_ref.h): ważne TYLKO w trakcie buildScene, RayTracer go nie zapamiętuje.
    using AlphaTestQuery = FunctionRef<bool(const RenderPacket&)>;

    RayTracer() = default;
    RayTracer(const RayTracer&) = delete;
    RayTracer& operator=(const RayTracer&) = delete;

    // Potoki RT (raz przy starcie). Bez RT w karcie (albo ENGINE_RAYTRACING=0) nic nie tworzy - available() = false.
    void create(std::shared_ptr<VulkanContext> context, VkDescriptorSetLayout frameSetLayout);
    // Wszystko, co należy do RT (zamykanie, GPU bezczynne).
    void destroy();
    // Obrazy wyników w rozmiarze ekranu / połowy ekranu - razem z G-Bufferem (też po zmianie rozmiaru okna).
    void createImages(VkExtent2D screen);
    void destroyImages();

    [[nodiscard]] bool available() const { return pipelinesReady_; }

    // Przełączniki (panel F6, ENGINE_RT_*). Włączenie oświetlenia albo odbić zaczyna ich średnią w czasie od nowa
    // (historia sprzed wyłączenia pokazuje inną scenę).
    void setShadows(bool enabled) { shadowsEnabled_ = enabled; }
    void setSoftShadows(bool enabled) { softShadows_ = enabled; }
    void setLighting(bool enabled);
    void setReflections(bool enabled);
    [[nodiscard]] bool shadowsEnabled() const { return shadowsEnabled_; }
    [[nodiscard]] bool softShadows() const { return softShadows_; }
    [[nodiscard]] bool lightingEnabled() const { return lightingEnabled_; }
    [[nodiscard]] bool reflectionsEnabled() const { return reflectionsEnabled_; }

    // BVH sceny tej klatki (BLAS nowych siatek, skinning postaci, TLAS) - przed przebiegami RT. needed = false
    // (żaden przebieg RT nie biegnie) - tylko sprzątanie wycofanych struktur.
    void buildScene(VkCommandBuffer cmd, uint32_t frame, const RenderScene& scene, bool needed,
                    AlphaTestQuery alphaTested);
    // Przebiegi po G-Bufferze. Zwracają true, gdy wynik tej klatki jest gotowy (renderer wpisuje go wtedy do bindless).
    bool recordShadows(const RtFrameInputs& in);
    bool recordLighting(const RtFrameInputs& in);
    bool recordReflections(const RtFrameInputs& in);
    // Scena RT dla shadera pikseli innego potoku (odbicia w wodzie): układ setu 1 (TLAS i opisy obiektów - rt_common.slang)
    // i wpisanie bieżącej klatki do niego. false - w tej klatce BVH nie powstało (nie rysować tym potokiem).
    [[nodiscard]] VkDescriptorSetLayout sceneSetLayout() const { return sceneSetLayout_; }
    bool bindScene(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frame) const;
    // Koniec przebiegów RT klatki: widok-rzut tej klatki do reprojekcji historii w następnej.
    void endFrame(const Matrix4& viewProj) { prevViewProj_ = viewProj; }
    // Bufor siatki wycofany przez MeshManager - zapominamy zbudowane z niego BVH.
    void forgetBuffer(VkBuffer buffer);

    // Wyniki dla deferred (układ GENERAL). Półcień = po rozmyciu (mainShadowBlur).
    [[nodiscard]] VkImageView shadowMaskView() const { return view(kShadowMask); }
    [[nodiscard]] VkImageView penumbraView() const { return view(kShadowBlur); }
    [[nodiscard]] VkImageView lightingView() const { return view(kFilter, 2); }
    [[nodiscard]] VkImageView reflectionsView() const { return view(kReflectFilter, 1); }
    [[nodiscard]] VkSampler pointSampler() const { return pointSampler_.handle(); }    // maski cieni - dokładny piksel
    [[nodiscard]] VkSampler linearSampler() const { return linearSampler_.handle(); }  // GI i odbicia (połowa rozdz.)
    // Rozmiar obrazów oświetlenia i odbić (połowa ekranu) - deferred liczy z niego rozmiar teksela.
    [[nodiscard]] uint32_t halfWidth() const { return halfWidth_; }
    [[nodiscard]] uint32_t halfHeight() const { return halfHeight_; }

private:
    // Obraz wyniku przebiegu z widokiem (widok należy do obrazu - znika razem z nim).
    struct Target {
        VulkanImage image;
        VkImageView view = VK_NULL_HANDLE;
        // Tylko na pustym obrazie (po reset/destroyImages): przypisanie nowego obrazu zwolniłoby stary od razu,
        // bez czekania, aż GPU skończy klatki, które go czytają.
        void create(const std::shared_ptr<VulkanContext>& context, uint32_t width, uint32_t height, VkFormat format,
                    const char* name);
        void reset();
    };
    // Obraz pod bindingiem kroku odszumiania (runDenoiseStep).
    struct ImageBinding {
        uint32_t binding;
        VkImageView view;
    };

    void fillPush(RtPush& push, const RtFrameInputs& in, uint32_t outWidth, uint32_t outHeight) const;
    void prepareImages(VkCommandBuffer cmd);
    void traceRays(const RtFrameInputs& in, VkPipeline pipeline, const RtPush& push,
                   std::initializer_list<VkImageView> outputs, uint32_t groupsX, uint32_t groupsY,
                   VkBuffer dispatchOut = VK_NULL_HANDLE);
    void runDenoiseStep(VkCommandBuffer cmd, VkPipeline pipeline, const RtPush& push,
                        std::initializer_list<ImageBinding> reads, ImageBinding output, uint32_t groupsX, uint32_t groupsY,
                        VkBuffer indirect = VK_NULL_HANDLE);
    void collectRetired();

    std::shared_ptr<VulkanContext> context_;
    vk::RayTracingFunctions fn_;
    bool pipelinesReady_ = false;     // karta ma RT i shadery się wczytały
    bool shadowsEnabled_ = false;     // Renderer::setRayTracedShadows / ENGINE_RT_SHADOWS
    bool softShadows_ = true;         // Renderer::setRayTracedSoftShadows / ENGINE_RT_SOFT_SHADOWS
    bool lightingEnabled_ = false;    // Renderer::setRayTracedLighting / ENGINE_RT_GI
    bool reflectionsEnabled_ = false; // Renderer::setRayTracedReflections / ENGINE_RT_REFLECTIONS
    bool sceneBuilt_ = false;         // TLAS tej klatki gotowy (przebiegi RT mogą biec)
    uint64_t frameCounter_ = 0;

    // --- BVH (ray_tracer_scene.cpp) ---
    // BLAS siatki: klucz = bufory wierzchołków i indeksów + liczba indeksów (ta sama siatka w wielu obiektach).
    struct BlasKey {
        VkBuffer vertexBuffer;
        VkBuffer indexBuffer;
        uint32_t indexCount;
        bool operator==(const BlasKey&) const = default;
    };
    struct BlasKeyHash {
        size_t operator()(const BlasKey& k) const {
            return std::hash<uint64_t>()(reinterpret_cast<uint64_t>(k.vertexBuffer) * 0x9E3779B97F4A7C15ull ^
                                         reinterpret_cast<uint64_t>(k.indexBuffer) ^ k.indexCount);
        }
    };
    struct Blas {
        vk::AccelerationStructure accel;
        VkDeviceAddress vertexAddress = 0;
        VkDeviceAddress indexAddress = 0;
    };
    std::unordered_map<BlasKey, Blas, BlasKeyHash> blas_;
    // Postać animowana kośćmi: wierzchołki w bieżącej pozie (rt/rt_skin.slang) i BVH z nich - osobne na klatkę w locie.
    struct SkinKey {
        VkBuffer vertexBuffer;
        VkBuffer boneBuffer;
        VkDeviceSize boneOffset;
        bool operator==(const SkinKey&) const = default;
    };
    struct SkinKeyHash {
        size_t operator()(const SkinKey& k) const {
            return std::hash<uint64_t>()(reinterpret_cast<uint64_t>(k.vertexBuffer) * 0x9E3779B97F4A7C15ull ^
                                         reinterpret_cast<uint64_t>(k.boneBuffer) ^ k.boneOffset);
        }
    };
    // BVH postaci jest co klatkę tylko dopasowywane do nowej pozy (refit - szybkie, drzewo zostaje), a co
    // kSkinRebuildInterval aktualizacji budowane od nowa (po wielu dopasowaniach drzewo traci jakość).
    struct Skinned {
        std::unique_ptr<VulkanBuffer> vertices[kFrames];
        vk::AccelerationStructure accel[kFrames];
        uint32_t builtVertexCount[kFrames] = {};   // 0 - jeszcze nie zbudowane (pierwsza budowa pełna)
        uint32_t updatesSinceBuild[kFrames] = {};
        uint64_t lastUsedFrame = 0;
    };
    static constexpr uint32_t kSkinRebuildInterval = 30;
    std::unordered_map<SkinKey, Skinned, SkinKeyHash> skinned_;
    // Wycofane: struktura / bufor czeka, aż GPU skończy klatki, które mogły go używać (wartość timeline).
    struct Retired {
        uint64_t timelineValue = 0;
        vk::AccelerationStructure accel;
        std::unique_ptr<VulkanBuffer> buffer;
    };
    std::vector<Retired> retired_;
    // Na klatkę w locie: TLAS, bufor instancji TLAS, opisy obiektów (RtInstanceData) i bufor roboczy budowy.
    vk::AccelerationStructure tlas_[kFrames];
    std::unique_ptr<VulkanBuffer> tlasInstances_[kFrames];
    std::unique_ptr<VulkanBuffer> instanceData_[kFrames];
    std::unique_ptr<VulkanBuffer> scratch_[kFrames];
    // Z jakich obiektów zbudowany jest TLAS slotu - gdy lista się nie zmieniła (scena stoi), budowa jest zbędna.
    struct TlasContent {
        bool valid = false;   // false - zbudować mimo takiej samej listy (pod tym samym adresem jest nowy BLAS)
        std::vector<VkAccelerationStructureInstanceKHR> instances;
    };
    TlasContent tlasContent_[kFrames];
    std::vector<const RenderPacket*> packets_;

    // --- Potoki i układy (ray_tracer.cpp) ---
    VkDescriptorSetLayout traceSetLayout_ = VK_NULL_HANDLE;   // TLAS, obiekty, G-Buffer, obrazy wyjścia
    VkDescriptorSetLayout sceneSetLayout_ = VK_NULL_HANDLE;   // sama scena dla shaderów pikseli (bindScene)
    VkDescriptorSetLayout skinSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout denoiseSetLayout_ = VK_NULL_HANDLE;  // kroki odszumiania oświetlenia i odbić
    VkPipelineLayout traceLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout skinLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout denoiseLayout_ = VK_NULL_HANDLE;
    VkPipeline shadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline shadowWindowPipeline_ = VK_NULL_HANDLE;   // rt_shadow_window.slang@mainShadowWindow (układ traceLayout_)
    VkPipeline shadowBlurPipeline_ = VK_NULL_HANDLE;     // rt_shadow_blur.slang@mainShadowBlur - rozmycie półcienia
    VkPipeline giTracePipeline_ = VK_NULL_HANDLE;
    VkPipeline skinPipeline_ = VK_NULL_HANDLE;
    VkPipeline giShadePipeline_ = VK_NULL_HANDLE;
    VkPipeline giTemporalPipeline_ = VK_NULL_HANDLE;
    VkPipeline giFilterPipeline_ = VK_NULL_HANDLE;
    VkPipeline reflectPipeline_ = VK_NULL_HANDLE;           // rt_reflect.slang (układ traceLayout_)
    VkPipeline reflectTemporalPipeline_ = VK_NULL_HANDLE;   // rt_reflect_denoise.slang (układ denoiseLayout_)
    VkPipeline reflectFilterPipeline_ = VK_NULL_HANDLE;
    // Rozmiar kroków odszumiania odbić (VkDispatchIndirectCommand): promienie wpisują 1 grupę w osi z, gdy choć jeden
    // piksel ma odbicie z promienia - bez takich pikseli odszumianie nie robi nic.
    std::unique_ptr<VulkanBuffer> reflectDispatch_;
    VulkanSampler pointSampler_;
    VulkanSampler linearSampler_;

    // --- Obrazy (ray_tracer.cpp tworzy, ray_tracer_passes.cpp zapisuje) ---
    // Numery obrazów w tablicy targets_. Grupa obrazów (np. historia na zmianę) zajmuje kolejne numery od pierwszego:
    // view(kHistory, cur). Rozmiar, format i nazwę każdego numeru opisuje tabela kTargetSpecs w ray_tracer.cpp.
    enum TargetId : uint32_t {
        // Cienie (pełna rozdzielczość): maska świateł, półcień do 4 świateł piksela (mainShadowWindow) i po rozmyciu,
        // znaczniki kafelków 8 x 8 z półcieniem, odległość przeszkody + numer światła, promień rozmycia półcienia.
        kShadowMask, kShadowWindow, kShadowBlur, kShadowTiles, kShadowOccluder, kShadowRadius,
        // Oświetlenie (połowa rozdzielczości): 3 obrazy trafień (barwa+słońce, normalna+odległość, świecenie),
        // geometria piksela (bieżąca / poprzednia klatka), światło promieni, historia na zmianę, rozmycie à-trous
        // (dwa pośrednie + wynik).
        kHits,
        kGeometry = kHits + 3,
        kRadiance = kGeometry + 2,
        kHistory,
        kFilter = kHistory + 2,
        // Odbicia (połowa rozdzielczości): promienie, geometria i historia na zmianę, dwa obrazy rozmycia (ostatni - wynik).
        kReflectRaw = kFilter + 3,
        kReflectGeometry,
        kReflectHistory = kReflectGeometry + 2,
        kReflectFilter = kReflectHistory + 2,
        kTargetCount = kReflectFilter + 2
    };
    // Widok obrazu: i-ty obraz grupy zaczynającej się od numeru id.
    [[nodiscard]] VkImageView view(TargetId id, uint32_t i = 0) const { return targets_[id + i].view; }
    std::array<Target, kTargetCount> targets_;
    struct TargetSpec;                       // opis grupy obrazów (ray_tracer.cpp)
    static const TargetSpec kTargetSpecs[];  // tabela wszystkich obrazów RT
    uint32_t halfWidth_ = 0, halfHeight_ = 0;
    bool imagesFresh_ = true;          // obrazy właśnie utworzone (UNDEFINED, bez historii)
    bool giHistoryValid_ = false;      // historia oświetlenia z poprzedniej klatki jest użyteczna
    bool reflectHistoryValid_ = false;
    Matrix4 prevViewProj_{};
};

}  // namespace engine3d
