// =====================================================================================
// Bufor materiałów klatki (binding 5 setu 0): jeden rekord na każdy RÓŻNY materiał w klatce - renderer łączy
// paczki o tych samych parametrach (assignMaterialRecords), więc las z jednego modelu ma jeden rekord.
// Układ = GpuMaterialData w engine/render/push_constants.h (240 B, wektory wyrównane do 16 B) - nowe pole
// dopisujemy w obu miejscach. Który rekord czytać, mówi funkcja currentMaterialIndex() - ten moduł jej tylko
// potrzebuje (extern), a dostarcza ją (export) moduł z blokiem push constants rysowanego obiektu:
// shared/object/object_push.slang, displacement_shadow.slang albo rt/rt_common.slang (materiał trafionego obiektu).
// Push constants mają tylko 128-256 B - parametry materiału, których wciąż przybywa (szkło, lakier, meszek,
// opalizacja, anizotropia, przemieszczenie...), mieszczą się w buforze bez ograniczeń.
// =====================================================================================

struct MaterialData
{
    float4 baseColorFactor;                 // kolor bazowy materiału
    float metallicFactor;
    float roughnessFactor;
    float bumpIntensity;                    // siła mapy normalnych
    float alphaMaskCutoff;                  // próg odrzucania przezroczystości (alpha clipping)
    uint baseColorTextureSet;               // indeksy tekstur w tablicy bindless
    uint physicalDescriptorTextureSet;      // metallic-roughness (ORM)
    uint normalTextureSet;
    uint occlusionTextureSet;
    uint emissiveTextureSet;
    uint heightTextureSet;                  // mapa wysokości materiału (paralaksa, przemieszczenie)
    float parallaxDepth;                    // głębokość paralaksy [świat], 0 - bez paralaksy
    float clearcoat;                        // siła warstwy lakieru (0 - brak)
    float clearcoatRoughness;               // chropowatość lakieru
    // --- teren (terrain.slang); zwykłe siatki mają tu zera ---
    uint terrainFlags;                      // bity 0-7 liczba warstw do mieszania (0 - bez), bit 8 - mapa wysokości
    float layerWorldSize;                   // szerokość świata terenu (skala UV masek)
    uint terrainHeightmapTextureSet;        // teren teselowany: mapa wysokości
    float terrainScaleY;                    // teren: skala wysokości
    float tessellationFactor;               // teselacja terenu: podział krawędzi blisko kamery
    float tessellationEdgePixels;           // teselacja terenu: docelowa długość kawałka krawędzi na ekranie [piksele]
    uint impostorCards;                     // != 0: prostokąty impostora - widać tylko zwrócony do patrzącego (impostor_cards.slang)
    // 12 warstw terenu: indeks tekstury warstwy (młodsze 16 bitów) i maski przejścia (starsze 16 bitów).
    uint4 layerTextureSets[3];
    // 48 liczb half w 24 słowach - układ w packMaterialParams (render_types.h), odczyt funkcjami niżej.
    uint4 pack[6];
};

[[vk::binding(5, 0)]] StructuredBuffer<MaterialData> materials;

// Numer rekordu materiału rysowanego obiektu. Funkcja zewnętrzna (extern): Slang dołącza jej treść przy łączeniu
// programu z modułu, który ją eksportuje - ten plik nie musi wiedzieć, skąd numer pochodzi (push constants
// obiektu, push constants cieni z przemieszczeniem, obiekt trafiony promieniem). Brak dostawcy = błąd łączenia.
extern uint currentMaterialIndex();

// Rekord materiału rysowanego obiektu.
MaterialData material()
{
    return materials[currentMaterialIndex()];
}

// Dwie liczby half z jednego słowa pakietu parametrów (młodsze 16 bitów, starsze 16 bitów).
float2 materialHalf2(uint index)
{
    const uint v = materials[currentMaterialIndex()].pack[index / 4u][index % 4u];
    return float2(f16tof32(v & 0xFFFFu), f16tof32(v >> 16));
}

// Stała emisja (kolor * siła).
float3 materialEmissiveFactor() { return float3(materialHalf2(0u), materialHalf2(1u).x); }
// Mnożnik mapy emisji (barwa * siła) - słowa [1].y i [11].
float3 materialEmissiveTextureFactor() { return float3(materialHalf2(1u).y, materialHalf2(11u)); }
// xy - skala UV, zw - przesunięcie UV.
float4 materialUvTransform() { return float4(materialHalf2(2u), materialHalf2(3u)); }
// Przesuwanie UV (powtórzenia na sekundę).
float2 materialUvScroll() { return materialHalf2(4u); }
// x - przepuszczalność (szkło), y - IOR, z - siła załamania, w - triplanar (metry na powtórzenie, 0 - UV siatki).
float4 materialOptics() { return float4(materialHalf2(5u), materialHalf2(6u)); }
// Rozszczepienie światła w szkle (różnica IOR czerwieni i błękitu).
float materialDispersion() { return materialHalf2(7u).x; }
// Siła rozpraszania podpowierzchniowego.
float materialSubsurface() { return materialHalf2(7u).y; }
// rgb - kolor meszku, a - jego chropowatość.
float4 materialSheen() { return float4(materialHalf2(8u), materialHalf2(9u)); }
// x - siła opalizacji, y - grubość warstwy (nm).
float2 materialIridescence() { return materialHalf2(10u); }
// x - anizotropia 0..1 (metal szczotkowany), y - obrót kierunku odblasku względem osi u tekstury [rad].
float2 materialAnisotropy() { return materialHalf2(12u); }
// Przemieszczenie z teselacją (shader displacement): x - wysokość reliefu [świat], y - poziom mapy, który zostaje na siatce.
float2 materialDisplacement() { return materialHalf2(13u); }
// Teselacja przemieszczenia: x - docelowa długość krawędzi po podziale [piksele], y - najwięcej kawałków na krawędź.
float2 materialTessellation() { return materialHalf2(14u); }

// Dane terenu z rekordu materiału. Wersje z argumentem MaterialData - dla shadera, który wczytał już rekord raz
// (const MaterialData mat = material();), bez ponownego odczytu bufora; wersje bez argumentu czytają rekord
// rysowanego obiektu same (shadery, które potrzebują jednego pola, np. rt_common.slang).

// Liczba warstw terenu do mieszania (0 - mieszanie wyłączone).
uint terrainLayerCount(MaterialData mat) { return mat.terrainFlags & 0xFFu; }
uint terrainLayerCount() { return terrainLayerCount(material()); }

// Czy teren bierze wysokość z mapy wysokości (teselacja).
bool terrainHeightmapEnabled(MaterialData mat) { return (mat.terrainFlags & 0x100u) != 0u; }
bool terrainHeightmapEnabled() { return terrainHeightmapEnabled(material()); }

// Indeks bindless tekstury warstwy terenu nr index (0..11).
uint layerBaseTextureSet(MaterialData mat, uint index) { return mat.layerTextureSets[index / 4u][index % 4u] & 0xFFFFu; }
uint layerBaseTextureSet(uint index) { return layerBaseTextureSet(material(), index); }

// Indeks bindless maski przejścia warstwy terenu nr index.
uint layerMaskTextureSet(MaterialData mat, uint index) { return mat.layerTextureSets[index / 4u][index % 4u] >> 16; }
uint layerMaskTextureSet(uint index) { return layerMaskTextureSet(material(), index); }
