#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

#include "core/math.h"
#include "core/asset_registry.h"

namespace engine3d {

class SceneManager;

// Stabilny identyfikator encji wykorzystywany przez Scene i systemy ECS.
using EntityId = uint64_t;

// Liczba klatek przygotowywanych równolegle (triple buffering). Zmiana wpływa na sloty zasobów
// per klatka (UBO, mgła wojny, kości animacji).
inline constexpr uint32_t kFramesInFlight = 3;

// Czas między klatkami w milisekundach zmiennoprzecinkowych - przy >1000 FPS nie zaokrągla się do zera.
using TimeDelta = std::chrono::duration<double, std::milli>;

/**
 * @brief Struktura reprezentująca pojedynczy wierzchołek w przestrzeni 3D (Vertex).
 *
 * Każdy punkt siatki 3D zawiera:
 * - position: współrzędne 3D (X, Y, Z) określające położenie w przestrzeni.
 * - normal: wektor normalny (kierunek prostopadły do powierzchni), używany do obliczeń oświetlenia dynamicznego (np. PBR).
 * - color: kolor przypisany bezpośrednio do wierzchołka.
 * - texCoord: współrzędne mapowania tekstury (U, V) z zakresu [0.0, 1.0].
 *
 * Zawiera również statyczne funkcje zwracające opisy formatu danych dla interfejsu Vulkan:
 * - bindingDescription: definiuje krok (stride) i szybkość pobierania danych (na wierzchołek).
 * - attributeDescriptions: definiuje układy i przesunięcia w pamięci (offset) dla poszczególnych zmiennych.
 */
struct Vertex {
    std::array<float, 3> position;
    std::array<float, 3> normal;
    std::array<float, 3> color;
    std::array<float, 2> texCoord;

    // Definiuje połączenie bufora wierzchołków z potokiem graficznym (Pipeline).
    [[nodiscard]] static VkVertexInputBindingDescription bindingDescription() {
        VkVertexInputBindingDescription description{};
        description.binding = 0; // Identyfikator bindingu bufora.
        description.stride = sizeof(Vertex); // Rozmiar pojedynczego elementu w bajtach.
        description.inputRate = VK_VERTEX_INPUT_RATE_VERTEX; // Dane są czytane dla każdego wierzchołka po kolei.
        return description;
    }

    // Informuje Vulkana o formacie i przesunięciu poszczególnych atrybutów w pamięci struktury Vertex.
    [[nodiscard]] static std::array<VkVertexInputAttributeDescription, 4> attributeDescriptions() {
        std::array<VkVertexInputAttributeDescription, 4> descriptions{};
        
        // Atrybut 0: Pozycja wierzchołka (location = 0 w shaderze vertex)
        descriptions[0].binding = 0;
        descriptions[0].location = 0;
        descriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT; // Typ: vec3 (3 floaty)
        descriptions[0].offset = offsetof(Vertex, position);

        // Atrybut 1: Wektor normalny (location = 1)
        descriptions[1].binding = 0;
        descriptions[1].location = 1;
        descriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT; // Typ: vec3 (3 floaty)
        descriptions[1].offset = offsetof(Vertex, normal);

        // Atrybut 2: Kolor wierzchołka (location = 2)
        descriptions[2].binding = 0;
        descriptions[2].location = 2;
        descriptions[2].format = VK_FORMAT_R32G32B32_SFLOAT; // Typ: vec3 (3 floaty)
        descriptions[2].offset = offsetof(Vertex, color);

        // Atrybut 3: Współrzędne tekstury UV (location = 3)
        descriptions[3].binding = 0;
        descriptions[3].location = 3;
        descriptions[3].format = VK_FORMAT_R32G32_SFLOAT; // Typ: vec2 (2 floaty)
        descriptions[3].offset = offsetof(Vertex, texCoord);

        return descriptions;
    }
};

/**
 * @brief Dane skórowania wierzchołka (animacja szkieletowa) - drugi bufor wierzchołków (binding 1).
 *
 * Każdy wierzchołek podąża za maks. 4 kośćmi: indeksy kości i ich wagi (suma wag = 1).
 * Shadery animowanych siatek czytają je z lokacji 4 (indeksy) i 5 (wagi).
 */
struct SkinVertex {
    std::array<uint32_t, 4> joints;
    std::array<float, 4> weights;

    [[nodiscard]] static VkVertexInputBindingDescription bindingDescription() {
        return {1, sizeof(SkinVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    }

    // Atrybuty kości z drugiego bufora (binding 1): location 4 = numery 4 kości (uint4), location 5 = ich wagi (float4, suma 1).
    [[nodiscard]] static std::array<VkVertexInputAttributeDescription, 2> attributeDescriptions() {
        return {{
            {4, 1, VK_FORMAT_R32G32B32A32_UINT, offsetof(SkinVertex, joints)},
            {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinVertex, weights)},
        }};
    }
};
static_assert(sizeof(SkinVertex) == 32, "układ jak w buforze kości (4 x uint + 4 x float)");

/**
 * @brief Kompletne dane siatki geometrycznej (Mesh) przechowywane w pamięci CPU przed wysłaniem na GPU.
 */
struct MeshData {
    std::vector<Vertex> vertices;  // Lista wierzchołków.
    std::vector<uint32_t> indices; // Lista indeksów łączących wierzchołki w trójkąty.
};

/**
 * @brief Dane instancji pojedynczej cząsteczki dla systemu cząsteczkowego (GPU Instancing).
 */
struct ParticleInstanceData {
    float posX, posY, posZ, size; // Pozycja 3D i rozmiar cząsteczki na ekranie.
    float r, g, b, a;             // Kolor (RGBA).
};

/**
 * @brief Dane instancji sprajtu dla szybkiego renderowania 2D.
 */
struct SpriteInstanceData {
    float posX, posY, posZ, size;
    float r, g, b, a;
    float uvOffsetU, uvOffsetV, uvScaleU, uvScaleV; // Parametry wycinania klatki z atlasu tekstur.
};

// Struktury reprezentujące zasoby ładowane przez menedżery zasobów (Asset Registry):
struct FontAsset {
    std::string name;
    std::string path;
    uint32_t pixelHeight = 48;
    std::string glyphsUtf8;
};

// Wyrównanie tekstu na ekranie.
enum class TextHorizontalAlign {
    Left,
    Center,
    Right,
};

// Etykieta tekstowa do renderowania w nakładce 2D (GUI / HUD).
struct TextLabel {
    std::string fontName;
    std::string text;
    float x = 16.0f;
    float y = 32.0f;
    float scale = 1.0f;
    std::array<float, 4> color = {1.0f, 1.0f, 1.0f, 1.0f};
    TextHorizontalAlign horizontalAlign = TextHorizontalAlign::Left;
};

// Filtrowanie tekstury na GPU (Nearest - pikselowy styl retro, Linear - wygładzanie, Anisotropic - najlepsza jakość).
enum class TextureFilter {
    Nearest,
    Linear,
    Trilinear,
    Anisotropic2x,
    Anisotropic4x,
    Anisotropic8x,
    Anisotropic16x,
};

// Filtrowanie mipmap (redukcja migotania odległych tekstur).
enum class MipmapMode {
    Nearest,
    Linear,
};

// Sposób zawijania współrzędnych tekstury UV poza zakresem [0, 1].
enum class AddressMode {
    Repeat,         // Powtarzanie (np. kafelkowanie trawy).
    MirroredRepeat, // Powtarzanie z lustrzanym odbiciem.
    ClampToEdge,    // Rozciągnięcie krawędzi (np. dla interfejsu użytkownika).
};

// Tryb prezentacji klatek (Swapchain Present Mode).
enum class PresentMode {
    Fifo,      // V-Sync włączony (blokada klatek do odświeżania monitora, brak screen tearing).
    Immediate, // V-Sync wyłączony (natychmiastowa prezentacja, możliwy screen tearing).
    Mailbox,   // Potrójne buforowanie (brak screen tearing, najniższe opóźnienia, brak blokady klatek).
};

// Tryby mieszania kolorów (Blending) przydatne dla obiektów przezroczystych.
enum class BlendMode {
    Disabled, // Nadpisywanie koloru (obiekty nieprzezroczyste).
    Alpha,    // Przezroczystość standardowa (mieszanie na podstawie kanału Alpha tekstury).
    Additive, // Mieszanie dodające (np. dla efektów ognia, cząsteczek, laserów).
};

// Cull Mode: Odrzucanie niewidocznych ścian trójkątów (Back-face Culling) dla oszczędności GPU.
enum class CullMode {
    Disabled,      // materiał dwustronny: obie strony trójkąta, tylna oświetlona jak przednia (normalna odwrócona w shaderze G-Buffera)
    Front,
    Back, // Standardowo odrzucamy tylne ściany (te, które są skierowane tyłem do kamery).
    FrontAndBack,
};

/**
 * @brief Struktura opisująca parametry wizualne powierzchni (Materiał).
 *
 * Materiał określa jak obiekt reaguje na oświetlenie (PBR - Physically Based Rendering).
 * Silnik obsługuje zarówno klasyczne kolory cieniowania (ambient, diffuse, specular),
 * jak i nowoczesny przepływ pracy Metallic-Roughness.
 */
struct Material {
    std::string name;
    TextureHandle textureHandle{};
    TextureHandle normalMapHandle{};
    std::string shaderProgram;
    TextureFilter minFilter = TextureFilter::Linear;
    TextureFilter magFilter = TextureFilter::Linear;
    MipmapMode mipmapMode = MipmapMode::Linear;
    AddressMode addressModeU = AddressMode::Repeat;
    AddressMode addressModeV = AddressMode::Repeat;
    BlendMode blendMode = BlendMode::Disabled;
    bool depthTest = true;     // Czy sprawdzać głębokość piksela (czy obiekt jest zasłonięty).
    bool depthWrite = true;    // Czy zapisywać głębokość piksela do Depth Buffer.
    bool colorWrite = true;    // Czy zapisywać kolor (false = potok "tylko głębokość").
    // Tylko dla przezroczystych (blendMode != Disabled): najpierw zapis samej głębokości obiektu, potem kolor.
    // Widać wtedy tylko najbliższą powierzchnię - złożony model (podgląd budowy, hologram) nie pokazuje
    // swoich tylnych i wewnętrznych ścian nałożonych warstwami. Koszt: drugi draw obiektu.
    bool depthPrepass = false;
    // Piksele o alfie poniżej progu są odrzucane (liście, siatki - ostra krawędź). Miękkie przejścia (płomień, szkło): 0.
    float alphaCutoff = 0.5f;
    CullMode cullMode = CullMode::Back;
    std::string vertexEntryPoint = "vertexMain";
    std::string fragmentEntryPoint = "fragmentMain";
    std::array<float, 4> color = {1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 4> ambientColor = {0.2f, 0.2f, 0.2f, 1.0f};
    std::array<float, 4> diffuseColor = {0.8f, 0.8f, 0.8f, 1.0f};
    std::array<float, 4> specularColor = {0.0f, 0.0f, 0.0f, 1.0f};
    // Stałe świecenie (rgb) - dodawane do światła odbitego, nie zależy od oświetlenia. Razy emissionStrength.
    std::array<float, 4> emissionColor = {0.0f, 0.0f, 0.0f, 1.0f};
    float shininess = 32.0f;
    float bumpIntensity = 1.0f;
    int renderPriority = 0; // Wyższy priorytet oznacza rysowanie obiektu później (np. obiekty przezroczyste).

    // Parametry standardu PBR (Physically Based Rendering):
    float metallicFactor = 0.0f;              // Stopień metaliczności powierzchni (0.0 - dielektryk, 1.0 - czysty metal).
    float roughnessFactor = 1.0f;             // Stopień szorstkości (0.0 - idealne lustro, 1.0 - mat).
    TextureHandle metallicRoughnessTextureHandle{}; // Mapa metaliczności i szorstkości.
    TextureHandle occlusionTextureHandle{};         // Mapa okluzji otoczenia (cienie w zakamarkach).
    TextureHandle emissiveTextureHandle{};          // Mapa emisji światła.
    // Siła świecenia: mnoży emissionColor i mapę emisji. Wartości > 1 dają jasność ponad biel sceny HDR,
    // którą bloom rozmywa w poświatę (neon, lampa).
    float emissionStrength = 1.0f;
    // Barwa mapy emisji (rgb): mapa * emissionTextureColor * emissionStrength. glTF: emissiveFactor przy teksturze
    // (czerwona poświata z szarej mapy). Domyślnie biała - mapa świeci własnym kolorem.
    std::array<float, 3> emissionTextureColor = {1.0f, 1.0f, 1.0f};

    // Współrzędne tekstur: UV * uvScale + uvOffset (powtórzenia i przesunięcie bez zmiany siatki).
    std::array<float, 2> uvScale = {1.0f, 1.0f};
    std::array<float, 2> uvOffset = {0.0f, 0.0f};
    // Przesuwanie tekstury w czasie (powtórzenia na sekundę): płynąca lawa, woda, przewijany ekran.
    std::array<float, 2> uvScrollSpeed = {0.0f, 0.0f};
    // Mapowanie trójplanarne: > 0 - tekstury (kolor, normalne, metal/chropowatość) rzutowane z trzech osi świata,
    // wartość = metry na jedno powtórzenie. Dla brył bez UV albo z rozciągniętymi UV (skały, kule, teren).
    float triplanarScale = 0.0f;

    // Siatka to prostokąty impostora (object/impostor.h): shader rysuje tylko ten, który jest zwrócony do patrzącego
    // (kierunek prostokąta = normalna jego wierzchołków). Ustawia addStaticModelImpostor.
    bool impostorCards = false;

    // Szkło (tylko materiały przezroczyste - blendMode != Disabled): transmission > 0 - przez obiekt widać scenę
    // za nim, załamaną (ior - współczynnik załamania, refractionStrength - siła przesunięcia obrazu) i rozmytą
    // zgodnie z roughnessFactor (szkło matowe). Kolor materiału barwi przepuszczone światło.
    float transmission = 0.0f;
    float ior = 1.5f;
    float refractionStrength = 1.0f;

    // Lakier (clearcoat, jak KHR_materials_clearcoat w glTF): cienka, gładka, bezbarwna warstwa nad właściwą
    // powierzchnią - drugi, ostry odblask słońca i odbicie nieba nad farbą (karoseria, lakierowane drewno, kafle).
    // clearcoat 0..1 - siła warstwy, clearcoatRoughness - jej chropowatość (0 - lustro).
    float clearcoat = 0.0f;
    float clearcoatRoughness = 0.03f;
    // Rozszczepienie w szkle (dyspersja): czerwień załamuje się słabiej niż błękit - tęczowe brzegi (pryzmat,
    // diament). 0 - brak; 0.02-0.1 - różnica IOR między skrajnymi kolorami.
    float dispersion = 0.0f;

    // Poniższe trzy efekty liczy tylko shader forward - obiekt nieprzezroczysty z nimi nie idzie przez G-Buffer
    // (brak tam miejsca), tylko przez OpaquePass (MaterialShaderParams::forwardShading).
    // Meszek (sheen, KHR_materials_sheen): włókna tkaniny rozpraszają światło przy krawędziach - aksamit, welur.
    std::array<float, 3> sheenColor = {0.0f, 0.0f, 0.0f};
    float sheenRoughness = 0.5f;
    // Rozpraszanie podpowierzchniowe (przybliżenie "wrap lighting" + prześwit): światło wnika pod powierzchnię
    // i wychodzi obok - wosk, skóra, jadeit, liście; strona w cieniu nie jest czarna. 0..1.
    float subsurface = 0.0f;
    // Opalizacja (cienka warstwa, KHR_materials_iridescence): odbite światło interferuje w warstwie grubości
    // kilkuset nm - kolor odbicia zmienia się z kątem (bańka mydlana, plama oleju, pancerz żuka). 0..1.
    float iridescence = 0.0f;
    float iridescenceThickness = 400.0f;   // nanometry

    // Paralaksa (parallax occlusion mapping): mapa wysokości (jasne = wypukłe, ciemne = wgłębienia) i głębokość jej
    // reliefu w jednostkach świata. Shader przesuwa UV tak, jakby powierzchnia miała prawdziwe wgłębienia - cegły
    // wystają z zaprawy, kamienie bruku z fug - choć siatka zostaje płaska (obrys bryły się nie zmienia).
    // parallaxDepth = 0 lub brak mapy - wyłączone. Nie działa z mapowaniem trójplanarnym.
    TextureHandle heightMapHandle{};
    float parallaxDepth = 0.0f;

    // Anizotropia (metal szczotkowany, KHR_materials_anisotropy): rysy po szczotkowaniu rozpraszają światło w poprzek
    // siebie, więc odblask rozciąga się w pasek prostopadły do rys (garnek, felga, płyta kuchenki). 0..1 - siła.
    // Odblask rozciąga się wzdłuż kierunku u tekstury obróconego o anisotropyRotation (radiany) wokół normalnej,
    // rysy biegną w poprzek niego. Liczy tylko shader forward (jak meszek) - potrzebny jest kierunek styczny,
    // którego G-Buffer nie przechowuje.
    float anisotropy = 0.0f;
    float anisotropyRotation = 0.0f;

    // Przemieszczenie z teselacją (displacement): GPU dzieli trójkąty siatki na drobne (teselacja) i przesuwa nowe
    // wierzchołki wzdłuż normalnej o wysokość z heightMapHandle - relief staje się prawdziwą geometrią: zmienia obrys
    // bryły, rzuca cienie na siebie i na sąsiadów, zasłania (głębokość, GTAO). Przesunięcie = (wysokość - midLevel)
    // * displacementHeight [jednostki świata]: przy midLevel 0.5 jasne wypukłości wychodzą na zewnątrz, ciemne
    // wgłębienia chowają się pod siatkę. displacementHeight > 0 wybiera shader "displacement" (G-Buffer); efekty
    // tylko-forward (meszek, anizotropia...) i przezroczystość go nie mają. Siatka musi mieć wspólne wierzchołki na
    // krawędziach (gładkie normalne) - rozłączne ściany (sześcian z MeshBuilder::box) rozjadą się na krawędziach.
    // tessellationEdgePixels - docelowa długość krawędzi po podziale na ekranie (mniej = gęściej), tessellationMaxFactor
    // - najwięcej kawałków na krawędź oryginalnego trójkąta (limit kosztu blisko kamery).
    float displacementHeight = 0.0f;
    float displacementMidLevel = 0.5f;
    float tessellationEdgePixels = 8.0f;
    float tessellationMaxFactor = 16.0f;
    // Samo wygładzanie teselacją (bez mapy wysokości): ten sam program "displacement", ale wysokość reliefu 0 -
    // GPU dzieli trójkąty i układa nowe wierzchołki na gładkiej powierzchni z normalnych (teselacja Phonga), więc
    // kanciasty model low-poly (MD2 z Quake 2, kilkaset trójkątów) dostaje okrągłe ramiona, głowę i obrys.
    // Gęstość jak wyżej (tessellationEdgePixels, tessellationMaxFactor); cień ma ten sam kształt. Wymaga gładkich
    // normalnych wspólnych dla rogów sąsiednich trójkątów (MD2 je ma) - z płaskimi normalnymi nic się nie zmieni.
    bool tessellationSmoothing = false;
};

// Konfiguracja kamery (perspektywy patrzenia na świat).
struct CameraConfig {
    Vec3 position{0.0f, 0.0f, 4.0f};
    Vec3 target{0.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    float fieldOfViewDegrees = 45.0f;
    float nearPlane = 0.1f;
    float farPlane = 10.0f;
};

// Stan urządzeń wejściowych (Klawiatura i Mysz).
struct InputState {
    bool keys[256] = {};
    int mouseDeltaX = 0;
    int mouseDeltaY = 0;
    bool mouseButtons[5] = {};
    int mouseX = 0;
    int mouseY = 0;
};

// Globalne dane przesyłane do shaderów (Uniform Buffer Object).
struct GlobalUniformBufferObject {
    Matrix4 view; // Macierz widoku kamery.
    Matrix4 proj; // Macierz rzutowania perspektywicznego.
};

// Konfiguracja siatki pomocniczej (Grid Renderer) w edytorze/scenie.
struct GridConfig {
    bool enabled = false;
    float size = 200.0f;
    float spacing = 10.0f;
    std::array<float, 3> color = {0.5f, 0.5f, 0.5f};
};

// Konfiguracja Skyboxa (tekstura otoczenia / sześcienna mapa nieba).
struct SkyboxConfig {
    bool enabled = false;
    std::string directory;
    float size = 3500.0f;
    float verticalOffset = 100.0f;
};

// Konfiguracja Skydome (dynamiczna kopuła nieba z chmurami).
struct SkydomeConfig {
    bool enabled = false;
    float domeScale = 1.0f;
    float timeOfDay = 12.0f;
    float cloudCoverage = 0.3f;
    float sunAzimuth = 0.0f;
    float sunElevation = 45.0f;
    float cloudSpeed0 = 1.0f;     // prędkość chmur (1 = ok. 6 jednostek świata na sekundę)
    float cloudSpeed1 = 0.5f;
    float cloudScale0 = 800.0f;   // wielkość chmur [jednostki świata]: 1200 - dużo drobnych, 3000-5000 - kilka dużych
    float cloudScale1 = 400.0f;
    bool enableSunLight = false;
    // Burza 0..1: ciemne, gęste spody chmur i błyskawice. < 0 - sama rośnie z zachmurzeniem (od ok. 0,6).
    float storminess = -1.0f;
    float cirrus = 0.5f;          // ilość wysokich, pierzastych chmur (smugi lodu na ok. 5x wyższej warstwie)
    float nightAmbient = 0.12f;   // siła światła otoczenia w nocy (poświata księżyca i gwiazd) - jak dawny ambient w OpenGL:
                                  // scena nigdy nie jest całkiem czarna; w dzień 0,28
    float cloudHeight = 1500.0f;  // wysokość warstwy chmur nad poziomem 0 [jednostki świata] (stała - kamera może wlecieć ponad chmury)
};

// Wiatr nad wodą - z niego wynika wysokość, długość i kierunek fal (object/ocean_spectrum.h).
struct OceanWind {
    float speed = 10.0f;              // prędkość 10 m nad wodą [m/s], 0-60: 0 - gładka tafla, 2 - lekki powiew, 10 - świeża bryza, 20+ - sztorm
    float directionDegrees = 37.0f;   // dokąd wieje, w płaszczyźnie XZ: 0 = +X, 90 = +Z
    float fetchKm = 100.0f;           // rozbieg: droga wiatru nad wodą [km] - 5 jezioro, 100 morze, 500+ otwarty ocean
};

// Konfiguracja renderingu powierzchni wody (Ocean, object/ocean_renderer.h; opis w doc/3_swiat/06_ocean.md).
struct OceanConfig {
    bool enabled = false;
    float waterLevel = -8.0f;      // wysokość spokojnej wody
    OceanWind wind;                // wiatr na starcie; w trakcie gry OceanRenderer::setWind
    float waveHeightScale = 1.0f;  // mnożnik wysokości fal względem prawdziwego morza przy tym wietrze (skala świata gry)
    float peakEnhancement = 3.3f;  // gamma JONSWAP: 1 - fale wymieszane, 3,3 - typowe morze, 7 - bardzo regularna długa fala
    float waveSpeed = 1.0f;        // mnożnik prędkości fal (1 = jak na głębokiej wodzie)
    // Piana na łamiących się grzbietach (tam, gdzie fale FFT ściskają taflę): 0 - tylko pasek przy brzegu, 1 - na każdym
    // wyraźnym grzbiecie. To ilość przy wietrze 12 m/s: słabszy daje mniej (poniżej 3 m/s nic), sztorm do 2 x więcej
    // i do tego smugi piany wzdłuż wiatru (od 15 m/s).
    float breakingFoam = 0.5f;
    // Przejrzystość wody: ile razy dalej niż typowo (1) widać w wodzie i ile razy głębiej dociera światło. 0,3 - mętna,
    // 3 - tropikalna laguna.
    float waterClarity = 1.0f;
};

enum class SceneLightType {
    Directional,
    Point,
    Spot,
};

/**
 * @brief Uproszczona struktura opisująca światło, przekazywana bezpośrednio do shaderów GPU.
 */
struct SceneLight {
    SceneLightType type = SceneLightType::Point;
    Vec3 position{};
    Vec3 direction{0.0f, -1.0f, 0.0f};
    Vec3 color{1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
    float range = 30.0f;
    float innerAngleDeg = 20.0f;
    float outerAngleDeg = 30.0f;
    bool castShadows = true;   // false - światło lokalne nigdy nie dostaje mapy cieni (LightComponent::castShadows)
    int shadowPriority = 0;    // LightComponent::shadowPriority
    float sourceSize = -1.0f;  // LightComponent::sourceSize (promień źródła / promień kątowy słońca w stopniach)
    // Stały numer światła między klatkami (adres komponentu) - renderer pamięta po nim, które światło ma które
    // miejsce w atlasie cieni (płynne pojawianie się cienia). 0 - brak, renderer użyje numeru na liście.
    uint64_t id = 0;
};

}  // namespace engine3d
