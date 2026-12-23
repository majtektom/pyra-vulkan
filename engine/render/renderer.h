#pragma once

#include <cstdint>
#include <memory>
#include <vector>
#include <string>
#include <functional>

#include "core/types.h"
#include "core/math.h"
#include "render/render_pass.h"
#include "render/gpu_profile.h"
#include "render/shadow_quality.h"
#include "render/shadow_receivers.h"

namespace engine3d {

class Entity;
class CameraComponent;
class MaterialManager;
class Platform;
class MeshComponent;
class VulkanContext;
class IRenderFeature;
class AssetRegistry;
class JobSystem;
struct ImpostorBakeRequest;
struct ImpostorBakeResult;

/**
 * @brief Główny interfejs niskopoziomowego systemu renderowania (Renderer).
 *
 * Renderer pośredniczy w komunikacji z GPU przy użyciu interfejsu API Vulkan. 
 * Odpowiada za:
 * - Zarządzanie łańcuchem wymiany obrazów (Swapchain) i synchronizacją klatek na GPU.
 * - Alokację zasobów, takich jak shadery, tekstury, bufory wierzchołków/indeksów oraz Uniform Buffers (UBO).
 * - Pętlę rysowania sceny trójwymiarowej.
 * - Obsługę technik takich jak mapowanie cieni (Shadow Mapping) i oświetlenie.
 *
 * Wykorzystuje wzorzec projektowy Pimpl (Pointer to Implementation) poprzez wskaźnik impl_,
 * co ukrywa bezpośrednie zależności od wewnętrznych struktur Vulkan i przyspiesza kompilację kodu.
 */
/**
 * Obszary, z których obiekt może rzucić cień widoczny w kadrze - z poprzedniej klatki (kaskady liczy render,
 * po ekstrakcji paczek). RenderExtractionSystem odrzuca nimi całe komórki obiektów poza kadrem.
 * valid = false (pierwsza klatka, zmiana sceny): nie wiadomo - wszystko może rzucać cień.
 */
// Tonemapowanie (renderer_tonemap.cpp, engine/shaders/post/tonemap.slang): jak jasność sceny HDR zamienić na
// kolor ekranu 0..1. None - samo obcięcie (wygląd jak przed wprowadzeniem HDR), Aces - filmowa krzywa ACES,
// AgX - neutralniejsza krzywa z Blendera (jasne kolory blakną w stronę bieli).
enum class ToneMapping : uint32_t { None = 0, Aces = 1, AgX = 2 };

// Podgląd danych renderera zamiast obrazu (panel F6, Renderer::setDebugView, ENGINE_DEBUG_VIEW=<numer>).
// Numery = stałe kDebug* w engine/shaders/shared/frame/debug_views.slang. Widoki powierzchni (Albedo..Reflections) liczy
// shadeSurface - deferred i obiekty forward (szkło, woda) tak samo; Overdraw - G-Buffer i deferred (wymaga przebudowy
// potoków - zmieniać przez Engine::setRenderDebugView); ShadowMap i HdrLuminance - przebieg końcowy.
// W podglądzie tonemapowanie jest wyłączone (krzywa, ekspozycja, bloom i FXAA zmieniałyby wartości).
enum class RenderDebugView : uint32_t {
    None = 0,
    Albedo,             // kolor materiału (tekstura x kolor), bez światła
    Normals,            // normalna w świecie: x - czerwień, y - zieleń, z - błękit
    Depth,              // odległość od kamery (logarytmicznie: blisko biało)
    Roughness,          // chropowatość 0..1
    Metallic,           // metaliczność 0..1
    AmbientOcclusion,   // zasłonięcie otoczenia: mapa AO materiału x GTAO
    Emission,           // świecenie własne
    Clearcoat,          // siła lakieru
    LightingOnly,       // samo światło: wszystkie powierzchnie jasnoszare i matowe
    SunShadow,          // cień słońca (biel - oświetlone)
    ShadowCascades,     // kaskada cieni słońca: czerwona, zielona, niebieska, żółta
    Reflections,        // mapa otoczenia (IBL) w odbiciu lustrzanym
    Overdraw,           // ile razy shader G-Buffera policzył piksel (mapa cieplna; przezroczyste - czarne)
    ShadowMap,          // same mapy cieni: kaskady słońca i atlas świateł lokalnych
    HdrLuminance,       // mapa jasności HDR: szarości do bieli, kolory - ile razy jaśniej od bieli
    Count
};
// Polska nazwa podglądu (lista w panelu F6).
[[nodiscard]] const char* renderDebugViewName(RenderDebugView view);

struct ShadowCullVolumes {
    bool valid = false;
    bool shadowsEnabled = true;
    std::vector<Matrix4> sunCascades;                 // widok-projekcja kaskad słońca (ortho, x/y w [-1, 1])
    std::vector<CascadeReceivers> sunReceivers;       // obszar odbiorców każdej kaskady (shadow_receivers.h)
    std::vector<std::pair<Vec3, float>> localLights;  // światła lokalne z cieniem: pozycja i zasięg mapy cieni
    // Śledzenie promieni włączone: komórki poza kadrem bliżej kamery niż ten promień idą do BVH (odbicia, oświetlenie
    // i cienie RT widzą też to, czego nie ma w kadrze). 0 - RT wyłączone.
    float rayTracingReach = 0.0f;
    // Kamera, dla której policzono odbiorców - po dużym ruchu (szybki obrót myszą) obszar odbiorców jest
    // nieaktualny i ekstrakcja testuje wtedy same kwadraty kaskad (receiversUsable).
    Matrix4 cameraView{};

    // Czy obszar odbiorców z poprzedniej klatki pasuje do bieżącej kamery: obrót o najwyżej ok. 3 stopnie
    // i przesunięcie o najwyżej 2% szerokości najmniejszej kaskady.
    [[nodiscard]] bool receiversUsable(const Matrix4& currentView) const {
        if (!valid || sunCascades.empty()) return false;
        const auto& a = cameraView.values;
        const auto& b = currentView.values;
        // Kolumna 2 macierzy widoku (wiersz "do tyłu" kamery w świecie) - kosinus kąta między kierunkami patrzenia.
        const float cosAngle = a[2] * b[2] + a[6] * b[6] + a[10] * b[10];
        if (cosAngle < 0.9986f) return false;   // cos(3 stopnie)
        // Pozycja kamery: -R^T * t z macierzy widoku.
        auto position = [](const std::array<float, 16>& m) {
            return Vec3{-(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]), -(m[4] * m[12] + m[5] * m[13] + m[6] * m[14]),
                        -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14])};
        };
        const auto& c0 = sunCascades[0].values;
        const float width0 = 2.0f / std::max(std::sqrt(c0[0] * c0[0] + c0[4] * c0[4] + c0[8] * c0[8]), 1e-6f);
        return length(position(a) - position(b)) <= 0.02f * width0;
    }
};

class Renderer {
public:
    static constexpr uint32_t kMaxFrames = kFramesInFlight;

    Renderer(
        Platform* platform,
        MaterialManager* materialManager,
        std::shared_ptr<VulkanContext> context,
        AssetRegistry* assetRegistry);
    ~Renderer();

    // Blokujemy kopiowanie i przenoszenie renderea w celu zachowania spójności zasobów GPU.
    Renderer(Renderer&&) noexcept;
    Renderer& operator=(Renderer&&) noexcept;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /**
     * @brief Inicjalizuje potok renderowania, ładuje podstawowe rozszerzenia i konfiguruje zasoby GPU.
     */
    bool initialize(const std::string& appName, bool enableValidationLayers = true);
    
    /**
     * @brief Zwalnia wszystkie zasoby przydzielone na GPU.
     */
    void cleanup();
    
    /**
     * @brief Rysuje klatkę sceny na podstawie wyekstrahowanych paczek geometrii i widoku kamery.
     * @param scene Dane geometryczne i światła widoczne w danej klatce. Renderer wpisuje do paczek numer
     *        rekordu materiału (RenderPacket::materialIndex), poza tym ich nie zmienia.
     * @param view Parametry rzutowania kamery (macierze View i Projection).
     */
    void render(RenderScene& scene, const RenderView& view);
    
    /**
     * @brief Czeka na zakończenie wszystkich operacji wykonywanych aktualnie przez GPU.
     * Używane przed niszczeniem zasobów lub rekonfiguracją okna.
     */
    void waitIdle();

    // Opcjonalna pula wątków do równoległego cullingu list cieni (silnik podaje własny JobSystem).
    void setJobSystem(JobSystem* jobs);

    // Ostatnia zakończona próbka; odczyt nie czeka na GPU.
    GpuProfileSnapshot gpuProfile() const;
    // Włącza pomiar czasów GPU w trakcie gry (bez raportu w logu) - dla panelu debugowania (RenderDebugWindow).
    void enableGpuProfiling();

    /**
     * @brief Rejestruje dodatkową funkcję graficzną (np. Skybox, Ocean, GUI).
     */
    void addFeature(std::shared_ptr<IRenderFeature> feature);
    IRenderFeature* getFeature(const std::string& name);
    void removeFeature(const std::string& name);

    /**
     * @brief Ładuje teksturę z pliku dyskowego do pamięci GPU i zwraca unikalny uchwyt.
     * @param name Identyfikator tekstury.
     * @param path Ścieżka do pliku graficznego.
     * @param mirroredRepeat Czy włączyć tryb powtarzania lustrzanego tekstury (dla np. terenu).
     * @param disableAlpha Czy wyłączyć czytanie kanału alfa tekstury (wymusza pełną nieprzezroczystość).
     */
    TextureHandle loadTexture(const std::string& name, const std::string& path, bool mirroredRepeat = false, bool disableAlpha = false);
    TextureHandle loadTextureFromMemory(const std::string& name, const std::vector<float>& data, uint32_t width, uint32_t height, bool mirroredRepeat = false);
    // Tekstura z gotowych pikseli RGBA8 (np. obraz osadzony w pliku glTF) - bez pliku pośredniego.
    TextureHandle loadTextureFromRgba8(const std::string& name, std::vector<uint8_t> pixels,
                                       uint32_t width, uint32_t height, bool mirroredRepeat = false);
    // Tekstura z gotowym łańcuchem mipmap (levels[0] = width x height, każdy kolejny o połowę mniejszy) - gdy
    // zwykłe uśrednianie nie wystarcza (np. impostor: alfa liści przeskalowana tak, żeby korona nie chudła z odległością).
    TextureHandle loadTextureFromRgba8Mips(const std::string& name, const std::vector<std::vector<uint8_t>>& levels,
                                           uint32_t width, uint32_t height);
    // Wypieka widoki impostora (render/impostor_bake.h) - synchronicznie, przy wczytywaniu, nie w trakcie klatki.
    bool bakeImpostor(const ImpostorBakeRequest& request, ImpostorBakeResult& result);
    
    // Konfiguracja koloru tła (czyszczenia ekranu).
    void setClearColor(float r, float g, float b, float a);

    // Tryb prezentacji (V-Sync).
    void setPresentMode(PresentMode mode);
    PresentMode presentMode() const;

    // Kontrola generowania cieni w silniku.
    void setShadowsEnabled(bool enabled);
    // Preset jakości cieni (liczba kaskad, świateł lokalnych i próbek PCF).
    void setShadowQuality(ShadowQuality quality);
    [[nodiscard]] ShadowQuality shadowQuality() const;
    bool shadowsEnabled() const;
    void setWireframeEnabled(bool enabled);
    bool isWireframeEnabled() const;
    // Kamera pod wodą w tej klatce: ustawia ją dodatek wody (ocean) w preRender, renderer zeruje ją na początku
    // każdej klatki. Przebiegi "powietrzne" po scenie (mgła wolumetryczna, chmury przed terenem) wtedy się nie
    // rysują - pod wodą obraz zamyka mgła wody.
    void setCameraUnderwater(bool underwater);
    [[nodiscard]] bool isCameraUnderwater() const;
    void setTessellationEnabled(bool enabled);
    bool isTessellationEnabled() const;
    // Obszary rzucania cieni z ostatniej klatki (ShadowCullVolumes).
    const ShadowCullVolumes& shadowCullVolumes() const;
    // Kafle głębokości najnowszej UKOŃCZONEJ klatki (test zasłonięcia, render/hiz_occlusion.h) - kopia do `tiles`,
    // frame.tiles wskazuje na nią. false: test wyłączony (ENGINE_OCCLUSION=0) albo jeszcze brak danych.
    bool depthTilesSnapshot(struct HiZFrame& frame, std::vector<float>& tiles) const;
    bool isTessellationSupported() const;
    void setTessellationLevel(float level);
    float getTessellationLevel() const;
    void setTextureFilter(TextureFilter filter);
    TextureFilter getTextureFilter() const;

    // Konfiguracja ortogonalnej przestrzeni cieniowania światła kierunkowego.
    // Cienie słońca: halfSize = zasięg cieni (głębokość widoku), startDistance = od jakiej głębokości
    // zaczynają się kaskady (np. kamera RTS widzi teren dopiero z daleka), splitLambda = rozkład kaskad
    // (0 = równomierny, 1 = logarytmiczny - gęściej blisko kamery).
    void configureDirectionalShadow(float halfSize, float startDistance = 0.0f, float splitLambda = 0.6f);
    // false: cienie także od światła skierowanego w górę (kosmos - oś Y nie jest "górą"). Domyślnie true.
    void setSunHorizonEnabled(bool enabled);
    // Cienie świateł lokalnych (atlas ma 4 miejsca) dostają światła najbliżej tego punktu - w grze z bohaterem
    // jego pozycja (co klatkę), żeby cienie dawały lampy, przy których stoi postać. Bez wywołania - kamera.
    // Pierwszeństwo przed odległością ma LightComponent::shadowPriority; zmiana miejsca to płynne przejście cienia.
    void setShadowFocus(const Vec3& focus);
    void clearShadowFocus();

    // Włączanie/wyłączanie oświetlenia dynamicznego na scenie.
    void setLightingEnabled(bool enabled);
    bool isLightingEnabled() const;

    // Sterowanie oświetleniem otoczenia (Ambient light).
    void setAmbientStrength(float strength);
    // GTAO - zasłonięcie światła otoczenia z ekranu (renderer_ao.cpp). radius - promień szukania przeszkód
    // w jednostkach świata (domyślnie 3), strength - wykładnik (domyślnie 1,5); <= 0 - bez zmiany.
    // ENGINE_AO=0 / ENGINE_AO_RADIUS / ENGINE_AO_STRENGTH nadpisują przy starcie.
    void setAmbientOcclusion(bool enabled, float radius = 0.0f, float strength = 0.0f);
    [[nodiscard]] bool ambientOcclusionEnabled() const;
    // Odbicia otoczenia z prawdziwego nieba (IBL): niebo (SkydomeRenderer, SkyboxRenderer) co updateInterval klatek
    // rysuje się do mapy sześciennej, rozmytej dla różnych chropowatości - metal i lakier odbijają chmury i zachód.
    // Domyślnie włączone, gdy scena ma takie niebo; bez niego shader zostaje przy przybliżeniu z barw otoczenia.
    // intensity <= 0 / updateInterval <= 0 - bez zmiany. ENGINE_IBL=0|1, ENGINE_IBL_INTENSITY, ENGINE_IBL_INTERVAL wygrywają.
    void setImageBasedLighting(bool enabled, float intensity = 0.0f, int updateInterval = 0);
    [[nodiscard]] bool imageBasedLightingActive() const;
    // Ustawienie (włączone przez grę), w odróżnieniu od imageBasedLightingActive (mapa jest też już wypełniona).
    [[nodiscard]] bool imageBasedLightingEnabled() const;
    // Światło otoczenia z nieba w 9 harmonikach sferycznych (domyślnie włączone; ENGINE_AMBIENT_SH wygrywa).
    // false - dawne dwie barwy góra/dół (porównanie).
    void setSkyAmbient(bool enabled);
    [[nodiscard]] bool skyAmbient() const;
    // Poświata jasnych miejsc (bloom); false - tonemapowanie bez niej. Wyłączony ENGINE_BLOOM=0 nie ma obrazów
    // i włączenie nic nie zmieni.
    void setBloomEnabled(bool enabled);
    [[nodiscard]] bool bloomEnabled() const;
    // Scena jest liczona w HDR i na końcu tonemapowana (ToneMapping). exposure - mnożnik jasności przed krzywą.
    // ENGINE_TONEMAP=none|aces|agx i ENGINE_EXPOSURE=<x> nadpisują wybór gry (porównania zrzutów).
    void setToneMapping(ToneMapping mode, float exposure = 1.0f);
    [[nodiscard]] ToneMapping toneMapping() const;
    // Wygładzanie krawędzi FXAA (domyślnie włączone; w przebiegu końcowym, przed GUI - ok. 0,1 ms przy 1440p).
    // ENGINE_FXAA=0|1 wygrywa z grą.
    void setAntialiasing(bool enabled);
    [[nodiscard]] bool antialiasing() const;
    // Śledzenie promieni (ray query, karta z VK_KHR_ray_query - rayTracingSupported()). Oświetlenie RT: światło
    // otoczenia zebrane promieniami (niebo + jedno odbicie od okolicznych powierzchni) zamiast nieba x GTAO.
    // Cienie RT: promień do każdego światła zamiast map cieni (wszystkie światła, bez kaskad; miękkie - niżej). Dotyczy
    // sceny nieprzezroczystej (deferred); szkło i woda zostają przy mapach cieni. ENGINE_RT_GI=0|1, ENGINE_RT_SHADOWS=0|1
    // - stan od startu, ENGINE_RAYTRACING=0 - bez RT w ogóle.
    [[nodiscard]] bool rayTracingSupported() const;
    void setRayTracedLighting(bool enabled);
    [[nodiscard]] bool rayTracedLighting() const;
    void setRayTracedShadows(bool enabled);
    [[nodiscard]] bool rayTracedShadows() const;
    // Miękkie cienie RT (domyślnie włączone): promień każdego piksela biegnie do innego punktu źródła światła
    // (LightComponent::sourceSize), deferred uśrednia sąsiednie piksele w półcieniu - cień rozmywa się z odległością
    // od rzucającego, a przy styku zostaje ostry. Wyłączone - ostre cienie z promienia do środka światła.
    // ENGINE_RT_SOFT_SHADOWS=0|1 - stan od startu.
    void setRayTracedSoftShadows(bool enabled);
    [[nodiscard]] bool rayTracedSoftShadows() const;
    // Odbicia RT: gładkie i średnio chropowate powierzchnie (do chropowatości 0,7) odbijają prawdziwe otoczenie
    // zamiast mapy nieba (IBL) - posadzka pokazuje ściany i bryły. Ocean uzupełnia nimi odbicia spoza ekranu. ENGINE_RT_REFLECTIONS=0|1 - stan od startu.
    void setRayTracedReflections(bool enabled);
    [[nodiscard]] bool rayTracedReflections() const;
    // Odbicia RT w tej klatce naprawdę biegną (włączone, karta ma RT, oświetlenie sceny włączone).
    [[nodiscard]] bool rayTracedReflectionsActive() const;
    // Scena RT dla dodatku, którego shader pikseli sam śle promienie (woda): układ setu 1 jego potoku (VK_NULL_HANDLE bez
    // RT) i wpisanie BVH bieżącej klatki przed rysowaniem (false - BVH nie ma, nie rysować).
    [[nodiscard]] VkDescriptorSetLayout rayTracingSceneSetLayout() const;
    bool bindRayTracingScene(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frameIndex) const;
    // Czy w tej klatce potrzebne jest BVH sceny (włączony któryś przebieg RT) - ekstrakcja zbiera wtedy osobną listę
    // geometrii (RenderScene::setCollectRayTracing), niezależną od cieni.
    [[nodiscard]] bool rayTracingSceneNeeded() const;
    // Bufor siatki zwolniony przez MeshManager - zbudowane z niego BVH idą do usunięcia (woła Engine).
    void forgetRayTracingBuffer(VkBuffer buffer);
    // Światła w klastrach: piksel liczy tylko światła lokalne, które do niego sięgają (do 256 świateł w scenie,
    // do 63 w jednym klastrze). setLightClustersEnabled(false) - każdy piksel liczy wszystkie (porównanie);
    // setLightClusterDebug - mapa cieplna liczby świateł w klastrze. ENGINE_LIGHT_CLUSTERS=0, ENGINE_LIGHT_CLUSTERS_DEBUG=1.
    void setLightClustersEnabled(bool enabled);
    [[nodiscard]] bool lightClustersEnabled() const;
    void setLightClusterDebug(bool enabled);
    [[nodiscard]] bool lightClusterDebug() const;
    // Podgląd danych zamiast obrazu (RenderDebugView); None - zwykły obraz. Overdraw przebudowuje też potoki
    // materiałów - gry wołają Engine::setRenderDebugView, nie to wprost. ENGINE_DEBUG_VIEW=<numer> od startu,
    // dawne ENGINE_AO_DEBUG / ENGINE_IBL_DEBUG / ENGINE_HDR_DEBUG to AmbientOcclusion / Reflections / HdrLuminance.
    void setDebugView(RenderDebugView view);
    [[nodiscard]] RenderDebugView debugView() const;
    // Prawdziwe wyjście HDR na ekran/telewizor HDR (swapchain scRGB albo HDR10). Wymaga ekranu z włączonym HDR
    // w systemie; bez tego obraz zostaje SDR i hdrOutputActive() zwraca false. Zmiana odtwarza swapchain.
    // ENGINE_HDR=0|1 wygrywa z grą. setHdrLuminance - jasność szczytowa ekranu i biel papieru (zwykła biel
    // i GUI) w nitach (biel domyślnie 260 - trochę jaśniej od bieli SDR, żeby HDR było widać; szczyt domyślnie
    // z ekranu - zapas jasności podany przez kompozytor; ENGINE_HDR_PEAK, ENGINE_HDR_PAPER_WHITE).
    // ENGINE_HDR_DEBUG=1 - mapa jasności: kolorem miejsca jaśniejsze od bieli (tylko one zyskują na HDR).
    void setHdrOutput(bool enabled);
    [[nodiscard]] bool hdrOutputActive() const;
    [[nodiscard]] bool hdrOutputSupported() const;
    // Zapas jasności ponad biel (szczyt / biel papieru); 1 - wyjście SDR albo okno na ekranie bez HDR.
    [[nodiscard]] float hdrHeadroom() const;
    void setHdrLuminance(float peakNits, float paperWhiteNits);
    void setAmbientColor(float r, float g, float b);
    // Ambient hemisferyczny: setAmbientColor = światło od nieba (powierzchnie ku górze),
    // setAmbientGroundColor = od ziemi (ku dołowi). Bez wywołania ziemia ma kolor nieba.
    void setAmbientGroundColor(float r, float g, float b);

    // Sterowanie animacją wiatru dla wegetacji
    void setWindTime(float time);
    float getWindTime() const;
    void setWindStrength(float strength);
    float getWindStrength() const;

    // Sterowanie mgłą (Fog)
    void setFogEnabled(bool enabled);

    // Mgła wojny (fog of war): kwadratowa tekstura widoczności kFogOfWarSize x kFogOfWarSize nad prostokątem mapy
    // [originX, originX + worldSize] x [originZ, originZ + worldSize]. Wartość komórki (wiersze wzdłuż Z):
    //   0 = nieodkryte (prawie czarne), 128 = odkryte - widać teren, ale nie to, co się tam teraz dzieje
    //   (przyciemnione do exploredBrightness i wyszarzone), 255 = widoczne. Między komórkami - płynne przejście.
    // Działa w przebiegu deferred, więc obejmuje teren, roślinność i budynki. Domyślnie wyłączona.
    static constexpr uint32_t kFogOfWarSize = 256;
    void setFogOfWar(bool enabled, float originX = 0.0f, float originZ = 0.0f, float worldSize = 1.0f,
                     float exploredBrightness = 0.45f);
    // Nowe dane widoczności (kFogOfWarSize^2 bajtów); przesyłane na GPU na początku najbliższych klatek.
    void updateFogOfWar(const std::vector<uint8_t>& visibility);
    bool isFogEnabled() const;
    void setFogColor(float r, float g, float b);
    void setFogStart(float start);
    void setFogEnd(float end);
    void setFogDensity(float density);

    // Przesyła do renderera światła wyekstrahowane ze sceny w bieżącej klatce.
    void setLights(const std::vector<SceneLight>& lights);

    // Pobiera wewnętrzny indeks deskryptora tekstury na GPU na podstawie uchwytu.
    uint32_t getTextureIndex(TextureHandle handle) const;
    uint32_t getTextureIndex(const std::string& name) const;
    
    // Przygotowuje dane geometryczne paczki renderowania (np. tworzy i binuje bufory wierzchołków na GPU).
    void prepareRenderPacket(RenderPacket& packet) const;

    // Zwraca szerokość i wysokość okna renderowania.
    uint32_t width() const;
    uint32_t height() const;

    // Formaty celów rysowania. colorFormat - kolor SCENY (HDR, R16G16B16A16_SFLOAT): potoki dodatków rysujących
    // w scenie (niebo, ocean, mgła, cząsteczki). overlayColorFormat - warstwa GUI (R8G8B8A8_SRGB, ta sama przy
    // SDR i HDR): potoki nakładek (IRenderFeature::Stage::Overlay - GUI, tekst), nakładanych po tonemapowaniu.
    VkFormat colorFormat() const;
    VkFormat overlayColorFormat() const;
    VkFormat depthFormat() const;

    // Niskopoziomowy dostęp do zasobów Vulkan na potrzeby sub-rendererów i rozszerzeń:
    std::shared_ptr<VulkanContext> context() const;
    VkDevice device() const;
    VkPhysicalDevice physicalDevice() const;
    VkDescriptorSetLayout descriptorSetLayout() const;
    VkCommandPool commandPool() const;
    VkQueue graphicsQueue() const;
    VkExtent2D extent() const;
    VkDescriptorSet getTextureDescriptorSet(const std::string& texName, uint32_t frame) const;
    VkBuffer getUniformBuffer(uint32_t frame) const;
    bool getTextureInfo(const std::string& name, VkImageView& outView, VkSampler& outSampler) const;
    bool getTextureInfo(TextureHandle handle, VkImageView& outView, VkSampler& outSampler) const;
    // Obraz dodatku (np. tablica nieba liczona compute) w tablicy tekstur bindless pod nazwą `name`: wpisuje go do setu
    // klatki frameIndex i zwraca numer, który shader podaje do textures[...]. Wołać co klatkę z preRender (set tej
    // klatki GPU już nie używa); numer dla danej nazwy jest stały.
    uint32_t bindFeatureImage(const std::string& name, uint32_t frameIndex, VkImageView view, VkSampler sampler,
                              VkImageLayout layout);

private:
    class RendererImpl;              // Wewnętrzna klasa implementacji niskopoziomowej Vulkana.
    std::unique_ptr<RendererImpl> impl_;
};

} // namespace engine3d
