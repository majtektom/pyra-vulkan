# Materiały, potoki i shadery

Pliki: `engine/core/types.h` (`Material`), `engine/render/material_manager.*`,
`material_system.*`, `material_compiler.*`, `base_material_instance.*`,
`descriptor_layouts.*`, `packet_draw.*`, `shader_hot_reload.*`, `engine/shaders/`.

Materiał opisuje **jak powierzchnia wygląda i jak reaguje na światło**.
W silniku są dwie warstwy:

* `Material` — dane (kolor, tekstury, blending, głębokość...),
* `MaterialInstance` — dostęp do potoku Vulkan i parametrów materiału (bez własnego `bind`).

---

## Najważniejsze struktury materiałów

| Struktura | Co to jest | Rola |
|---|---|---|
| `Material` | Dane materiału (PBR, mapy, blending, głębokość) | Opis wyglądu powierzchni |
| `MaterialManager` | Rejestr `Material` | `add`, `get`, `require`, `handle` |
| `MaterialInstance` | Interfejs instancji | `getPipeline`, `isTransparent`, gettery tekstur, `getDepthPrepassPipeline` |
| `BaseMaterialInstance` | Konkretna instancja | Trzyma dane i pyta kompilator o potok; nie ma `VkDescriptorSet` ani `bind` |
| `MaterialSystem` | Cache instancji | `getOrCreateMaterialInstance`, unieważnianie, `collectGarbage` |
| `MaterialCompiler` | Kompilator i cache potoków | Klucz `PipelineKey` → `VulkanPipeline` |
| `GraphicsPipelineBuilder` | Helper tworzenia `VkPipeline` | Podajesz tylko różnice od domyślnych ustawień |
| `ObjectPushConstants` | 80 B danych na rysowanie | Macierz, numer rekordu materiału, instancing |
| `GpuMaterialData` | Rekord bufora materiałów | Kolory, PBR, indeksy tekstur, parametry, teren |
| `TextureHandle` | Uchwyt tekstury | Pośrednio indeks w tablicy bindless |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## `Material` — dane

```cpp
struct Material {
    std::string name;
    std::string shaderProgram;        // "default", "terrain", "vegetation", ...

    TextureHandle textureHandle;      // albedo
    TextureHandle normalMapHandle;
    TextureHandle metallicRoughnessTextureHandle;
    TextureHandle occlusionTextureHandle;
    TextureHandle emissiveTextureHandle;

    BlendMode blendMode = BlendMode::Disabled; // nieprzezroczysty (G-Buffer)
    bool depthTest = true;
    bool depthWrite = true;
    bool colorWrite = true;
    bool depthPrepass = false;        // tylko przezroczyste: najpierw zapis głębi
    CullMode cullMode = CullMode::Back;

    std::array<float, 4> color{1, 1, 1, 1};     // mnożnik koloru
    float metallicFactor = 0.0f;
    float roughnessFactor = 1.0f;
    float bumpIntensity = 1.0f;
    int renderPriority = 0;           // wyższy = później (przezroczyste)

    std::array<float, 4> emissionColor{0, 0, 0, 1}; // stałe świecenie (rgb)
    float emissionStrength = 1.0f;    // mnoży emissionColor i mapę emisji; > 1 = poświata (bloom)
    std::array<float, 3> emissionTextureColor{1, 1, 1}; // barwa mapy emisji (glTF: emissiveFactor)
    std::array<float, 2> uvScale{1, 1}, uvOffset{0, 0}; // UV * skala + przesunięcie
    float triplanarScale = 0.0f;      // > 0: tekstury rzutowane z 3 osi świata (metry na powtórzenie)
    float transmission = 0.0f;        // szkło (tylko przezroczyste): ile światła przechodzi
    float ior = 1.5f;                 // współczynnik załamania (woda 1.33, szkło 1.5, diament 2.42)
    float refractionStrength = 1.0f;  // jak mocno przesuwa się obraz za szkłem
    float clearcoat = 0.0f;           // lakier: gładka warstwa nad farbą (karoseria), 0..1
    float clearcoatRoughness = 0.03f; // jego chropowatość
    std::array<float, 2> uvScrollSpeed{0, 0}; // przesuwanie tekstury (powtórzenia/s): lawa, woda
    float dispersion = 0.0f;          // szkło: rozszczepienie (tęczowe brzegi)
    std::array<float, 3> sheenColor{0, 0, 0}; // meszek tkaniny (aksamit) - tylko forward
    float sheenRoughness = 0.5f;
    float subsurface = 0.0f;          // rozpraszanie podpowierzchniowe (wosk, skóra) - tylko forward
    float iridescence = 0.0f;         // opalizacja (bańka, żuk) - tylko forward
    float iridescenceThickness = 400.0f; // grubość warstwy w nm
    TextureHandle heightMapHandle{};  // paralaksa: mapa wysokości (biel = wierzch)
    float parallaxDepth = 0.0f;       // głębokość reliefu [jednostki świata]
    float anisotropy = 0.0f;          // metal szczotkowany 0..1 - tylko forward
    float anisotropyRotation = 0.0f;  // obrót kierunku odblasku względem osi u [rad]
    float displacementHeight = 0.0f;  // przemieszczenie z teselacją [świat] (mapa: heightMapHandle)
    float displacementMidLevel = 0.5f;   // wysokość mapy, która zostaje na siatce
    float tessellationEdgePixels = 8.0f; // długość krawędzi po podziale na ekranie
    float tessellationMaxFactor = 16.0f; // najwięcej kawałków na krawędź
    bool tessellationSmoothing = false;  // samo wygładzanie teselacją Phonga (bez mapy, np. MD2)
};
```

Pola emisji, UV, trójplanarne i szkła idą do shadera przez `MaterialShaderParams`
(`render_types.h`) i rekord materiału w buforze materiałów klatki (`GpuMaterialData::pack`,
w shaderze `materialEmissiveFactor`, `materialUvTransform`, `materialOptics` z `shared/material/material_data.slang`);
shadery czytają tekstury funkcjami z `shared/material/material_sampling.slang`.

### Szkło (załamanie i szkło matowe)

Zwykłe mieszanie alfa tylko nakłada kolor szkła na tło — nie umie przesunąć ani rozmyć
obrazu za nim. Materiał z `transmission > 0` (i `blendMode = Alpha`) robi to inaczej:
renderer kopiuje kolor sceny po oświetleniu (przed przezroczystymi), a shader
(`shared/material/glass.slang`) czyta tę kopię w miejscu, w które trafia promień po załamaniu
(`refract`, prawo Snella), uśrednia 16 próbek z koła o promieniu rosnącym
z `roughnessFactor` (szkło matowe), dodaje odbicie wg Fresnela i barwi wynik kolorem
materiału. Wszystkie rodzaje obok siebie: galeria w `15_lights_materials`.

Świadome uproszczenia:
* kopia nie zawiera innych przezroczystych obiektów - szkło za szkłem (i cząsteczki
  za szybą) nie jest widoczne;
* mgła: tło z kopii ma już mgłę na całej drodze do kamery, więc `shadeGlass` mgli
  tylko własne światło szkła (odbicie, domieszkę matowej powierzchni), nie tło drugi raz;
* przezroczyste nie zapisują głębokości, więc gruba bryła szkła (kula, butelka) pokazuje
  też swoją tylną ściankę - wtedy `Material::depthPrepass = true` zostawia tylko
  najbliższą powierzchnię (za cenę braku tylnej ścianki w odbiciu).

Z glTF: `KHR_materials_transmission` + `KHR_materials_ior`, `KHR_materials_volume`
(`thicknessFactor` -> `refractionStrength`, barwa `attenuationColor ^ (grubość /
attenuationDistance)` mnoży kolor) i `KHR_materials_dispersion` (20 / liczba Abbego ->
różnica IOR kanałów R i B).

### Efekty tylko w forward: meszek, rozpraszanie, opalizacja, anizotropia

G-Buffer ma cztery tekstury i nie ma w nich miejsca na kolejne parametry. Obiekt
nieprzezroczysty z `sheenColor`, `subsurface`, `iridescence` albo `anisotropy` nie zapisuje więc
G-Buffera - rysuje go `OpaquePass` po oświetleniu deferred, pełnym shaderem
`default.slang` (to samo `shadeSurface`, ale z wszystkimi polami `SurfaceData`).
Koszt: obiekt nie dostaje GTAO i jest cieniowany od razu (bez "raz na piksel").

* **meszek (sheen)** — rozkład "Charlie": włókna świecą przy krawędziach (aksamit),
* **rozpraszanie podpowierzchniowe** — "wrap lighting": światło zawija się za linię
  cienia i prześwituje pod światło (wosk, skóra, jadeit),
* **opalizacja** — interferencja w cienkiej warstwie: kolor odbicia zależy od kąta
  i grubości warstwy (bańka mydlana 450 nm, tytan anodowany ~300 nm),
* **anizotropia (metal szczotkowany)** — rysy po szczotkowaniu rozpraszają światło
  w poprzek siebie, więc odblask rozciąga się w pasek prostopadły do rys. GGX z dwiema
  chropowatościami (`pbrDirectLightAnisotropic` w `pbr.slang`, wzory z glTF
  `KHR_materials_anisotropy`): wzdłuż kierunku anizotropii chropowatość rośnie do 1
  z kwadratem siły, w poprzek zostaje zwykła. Kierunek to oś u tekstury (z pochodnych
  ekranowych - `applyMaterialAnisotropy`) obrócona o `anisotropyRotation`, więc o rysach
  decyduje rozłożenie UV: na kuli odblask biegnie dookoła (obrót 0) albo od bieguna do
  bieguna (90°), na pokrywce z `MeshBuilder::lathe` szczotkowanej po okręgach (90°) -
  promieniście od środka. Odbicie otoczenia (IBL) bierze "zgiętą" normalną, przechyloną
  w stronę kierunku anizotropii. Same rysy w kolorze to zwykła tekstura (15_lights_materials:
  `makeBrushedTexture`).

Z glTF: `KHR_materials_anisotropy` (`anisotropyStrength`, `anisotropyRotation`; bez tekstury
kierunku), `KHR_materials_sheen` (`sheenColorFactor`, `sheenRoughnessFactor` - sofa
w 03) i `KHR_materials_iridescence` (`iridescenceFactor`, grubość =
`iridescenceThicknessMaximum`); tekstury tych rozszerzeń nie są czytane.
Parametry warstw przenosi do `SurfaceData` jedna funkcja `applyMaterialLayers`
(`material_sampling.slang`) - wołają ją default, G-Buffer, roślinność i teren, więc
np. `subsurface` działa też na liściach (`vegetation.slang`), a lakier na terenie.
Teren bierze z materiału emisję i lakier, ale nie transformację UV (jego UV to maski
warstw; powtarzanie tekstur warstw ustala `layerWorldSize`).

### Lakier (clearcoat)

Karoseria samochodu to farba (często metaliczna, dość matowa) pod cienką, gładką warstwą
lakieru. `clearcoat > 0` dodaje w `shadeSurface` drugi odblask: z chropowatością lakieru,
bezbarwny, F0 = 4%. Część światła odbita przez lakier nie dociera do farby (mnożnik
`1 - Fresnel`). Materiały z G-Buffera przekazują lakier w drugim kanale celu 3 (obok głębokości;
`encodeClearcoat` w `gbuffer_output.slang`). Z glTF: `KHR_materials_clearcoat` (ToyCar).

### Odbicia otoczenia (IBL)

Gładki materiał odbija niebo, a chropowaty jego rozmytą wersję. Jak powstaje ta mapa i jak ją czytamy, opisuje
[Światło otoczenia: niebo, odbicia i GTAO](07_swiatlo_otoczenia.md).

### Paralaksa (parallax occlusion mapping)

Mapa normalnych zmienia tylko oświetlenie - patrząc z ukosa widać, że cegły są "namalowane"
na płaskiej ścianie. Paralaksa przesuwa też UV: `Material::heightMapHandle` (mapa wysokości,
kanał R, biel = wierzch reliefu) i `parallaxDepth` (głębokość dna w jednostkach świata).
`parallaxUv` (`material_sampling.slang`) idzie promieniem wzroku w głąb reliefu warstwami
(8 przy patrzeniu na wprost, do 32 z ukosa), aż zejdzie poniżej mapy wysokości, a ostatni
odcinek dzieli liniowo. Wszystkie tekstury materiału (kolor, normalne, ORM, emisja) czytamy
w tym nowym UV - wierzch cegły zasłania zaprawę za nią. Kierunek przesunięcia w UV daje
układ styczny z pochodnych ekranowych (jak `perturbNormal`, siatki nie potrzebują tangentów),
a pętla czyta mapę przez `SampleGrad` z pochodnymi oryginalnego UV (bez migotania mipmap).
Obrys bryły się nie zmienia (to nadal płaska ściana) i relief nie rzuca cienia na siebie.
Nie działa z mapowaniem trójplanarnym, a shader terenu jej nie woła. Mapa i głębokość leżą
w rekordzie materiału (`heightTextureSet`, `parallaxDepth`).
Galeria w 15_lights_materials: rząd "relief" - cegły z samą mapą normalnych obok cegieł z paralaksą, kostki
z cegieł, bruku i blachy z nitami, płytki z głębokimi fugami.

### Przemieszczenie z teselacją (displacement)

Paralaksa i mapa normalnych tylko udają relief - siatka zostaje płaska. Przemieszczenie robi z reliefu
prawdziwą geometrię: `displacementHeight > 0` (z `heightMapHandle`) sprawia, że `MaterialManager::add`
wybiera program shadera `displacement` z etapami teselacji:

1. shader wierzchołków przekazuje punkty w świecie,
2. shader kadłuba (hull) decyduje, na ile kawałków podzielić każdą krawędź trójkąta -
   `displacementEdgeTess`: tak, by kawałek miał na ekranie ok. `tessellationEdgePixels` pikseli
   (blisko gęsto, daleko rzadko, najwyżej `tessellationMaxFactor`). Podział krawędzi zależy tylko od niej
   samej, więc sąsiednie trójkąty dzielą ją tak samo i nie ma szczelin. Trójkąt poza kadrem dostaje 0
   (teselator go pomija),
3. sprzętowy teselator tworzy nowe wierzchołki,
4. shader domeny liczy ich położenie (teselacja Phonga - gładka bryła z rzadkiej siatki) i przesuwa
   wzdłuż normalnej o `(wysokość - displacementMidLevel) * displacementHeight`.

Piksele zapisuje ten sam `shadeGBuffer` co zwykłe siatki. Cienie rysuje potok `displacement_shadow`
z tą samą funkcją przemieszczenia (dwa razy rzadszy podział). Wspólny kod: `shared/object/displacement.slang`.

Co to daje w porównaniu z paralaksą: zmienia się obrys bryły (brzeg kuli z cegieł jest ząbkowany
cegłami), relief rzuca cienie na siebie i na sąsiadów, a głębokość jest prawdziwa, więc inne obiekty
przecinają go poprawnie, a GTAO przyciemnia rowki. Cena: każdy trójkąt siatki bazowej przechodzi przez
teselację w obrazie i w każdej kaskadzie cieni. W galerii: +0,1 ms GPU za sześć obiektów.

Wymagania wobec siatki i mapy:
* siatka bazowa rzadka (szczegóły dodaje GPU; kula 48 x 96 dawała +0,4 ms samych cieni, 16 x 32 - +0,1 ms),
* wierzchołki wspólne na krawędziach i gładkie normalne - sześcian z `MeshBuilder::box` ma osobne
  wierzchołki każdej ściany i rozjedzie się na krawędziach; na biegunach kuli UV wiele wierzchołków
  w jednym miejscu ma różne u, więc wysokość przy v = 0 i v = 1 musi być stała,
* mapa wysokości miękka - wysokość czytana jest tylko w wierzchołkach (co kilka pikseli), więc ostry
  uskok wychodzi schodkami; ostre krawędzie oświetlenia daje mapa normalnych z tej samej wysokości.

#### Samo wygładzanie (modele low-poly, MD2)

`tessellationSmoothing = true` wybiera ten sam program `displacement` bez mapy wysokości (wysokość
reliefu 0): GPU dzieli trójkąty i kładzie nowe wierzchołki na gładkiej powierzchni wyznaczonej przez
normalne w rogach (teselacja Phonga). Kanciasty model z kilkuset trójkątów (goblin MD2 z Quake 2) ma
wtedy okrągłe ramiona, głowę i obrys, a cień - ten sam kształt (potok `displacement_shadow` wybiera
`RenderPacket::tessellated`). Działa z siatką zmienianą co klatkę (`updateMesh` animacji MD2), bo cała
praca jest na GPU. Warunek: gładkie normalne wspólne dla rogów sąsiednich trójkątów (MD2 je liczy -
`computeNormals`); przy płaskich normalnych trójkąt zostaje płaski. Shader czyta mapę wysokości tylko
przy wysokości > 0 (`displacedVertex`). 03_flyaround: trzeci goblin (`goblin_smooth`, x = -90) obok
goblina z mapą normalnych i bez niej; siatkę widać w trybie `ENGINE_WIREFRAME=1`.

Galeria (`LM_VIEW=2 ./bin/15_lights_materials_example`) pokazuje wypukłości w obu wersjach: rząd bez teselacji (mapa normalnych + paralaksa) i za nim
te same obiekty z teselacją (przemieszczenie) - w każdej kolumnie para do porównania.

Tylko nieprzezroczyste materiały z G-Buffera (bez meszku, anizotropii itp.). Bez teselacji na karcie
- zwykła siatka (`displacement_no_tess`). `ENGINE_DISPLACEMENT=0` wyłącza przemieszczenie (porównanie).

### PBR w skrócie

* **albedo** — kolor bazowy (tekstura × `color`),
* **metallic** — 0 = dielektryk (plastik, drewno), 1 = metal (`metallicFactor` x kanał B
  tekstury ORM; bez tekstury domyślna ORM ma wszędzie 1, więc decyduje sam współczynnik),
* **roughness** — 0 = lustro, 1 = mat,
* **AO** — zaciemnienie zakamarków,
* **emissive** — światło emitowane przez powierzchnię,
* **normal map** — drobne nierówności bez geometrii.

Wzór na oświecenie jest w `engine/shaders/shared/lighting/pbr.slang` (Cook–Torrance).
Nie duplikuj go w shaderach — `surface_lighting.slang` woła go raz dla całej sceny.

### Blending i głębokość

| Ustawienie | Kiedy |
|---|---|
| `BlendMode::Disabled` | nieprzezroczyste (G-Buffer) |
| `BlendMode::Alpha` | klasyczna przezroczystość (szkło, dym) |
| `BlendMode::Additive` | ogień, iskry, hologramy |
| `depthWrite = false` | przezroczyste, żeby nie zasłaniały siebie nawzajem |
| `depthPrepass = true` | złożony przezroczysty model — widać tylko najbliższą powierzchnię |

`depthPrepass` robi dodatkowy draw „tylko głębokość” w części 1 klatki
(`TransparentDepthPrepass`). Kosztuje drugi draw, ale usuwa warstwowe wnętrze.

---

## Definiowanie materiału

```cpp
Material m;
m.name = "złoto";
m.shaderProgram = "default";
m.textureHandle = renderer->loadTexture("gold", "assets/textures/gold.dds");
m.metallicFactor = 1.0f;
m.roughnessFactor = 0.15f;
m.color = {1.0f, 0.85f, 0.35f, 1.0f};

const MaterialHandle gold = engine.getMaterialManager()->add(m);

// użycie:
entity->addComponent<MeshComponent>("kulka")->materialHandle = gold;
```

Materiały są rejestrowane w `MaterialManager`. Renderer nie potrzebuje nazw —
`RenderExtractionSystem` zamienia `MaterialHandle` na `MaterialInstance`.

### Materiał terenu

```cpp
Material terrain;
terrain.name = "teren";
terrain.shaderProgram = "terrain";        // zapisuje G-Buffer
terrain.cullMode = CullMode::Back;
terrain.depthWrite = true;
const MaterialHandle tm = mats->add(terrain);
```

`MaterialCompiler::writesGBuffer("terrain")` decyduje, że materiał jest rysowany
w przebiegu G-Buffer własnym potokiem, a oświetlenie liczy deferred.

### Roślinność (alpha)

```cpp
Material grass;
grass.shaderProgram = "vegetation";
grass.blendMode = BlendMode::Alpha;
grass.cullMode = CullMode::Disabled;
grass.depthWrite = false;
grass.textureHandle = renderer->loadTexture("trawa", "assets/textures/trawa.dds");
```

---

## `MaterialSystem` i `MaterialCompiler`

```plantuml
@startuml
title Od Material do potoku
start
:MaterialManager::add(material) -> MaterialHandle;
:RenderExtractionSystem\nresolveMaterialIfNeeded;
:MaterialSystem::getOrCreateMaterialInstance(material);
:MaterialCompiler::getOrCreatePipeline(material);
if (potok w cache?) then (tak)
  :zwróć istniejący VulkanPipeline;
else (nie)
  :wczytaj SPIR-V;
  :zbuduj GraphicsPipelineBuilder;
  :zapisz w cache;
endif
stop
@enduml
```

`MaterialCompiler` cache'uje potoki po kluczu:

```text
shaderName + blendMode + depthTest + depthWrite + cullMode + colorWrite + rareLighting
```

`rareLighting` rozróżnia dwa warianty tego samego shadera: zwykły i pełny, z rzadkimi trybami oświetlenia
([Wydajność: poziomy jakości, pomiary i słabsze karty](14_wydajnosc.md)). Dwa materiały o tych samych ustawieniach **współdzielą** `VkPipeline` — oszczędność
pamięci i czasu sterownika. Zmiana jednego pola = nowy potok.

`MaterialCompiler` tworzy set 0 i set 1 przez wspólne funkcje z
`engine/render/descriptor_layouts.h` (`createFrameDescriptorSetLayout`,
`createBoneDescriptorSetLayout`) — te same, których używa `Renderer`. Dzięki temu
bindingi i flagi są identyczne we wszystkich potokach. Unieważnione potoki nie
są niszczone od razu: `retirePipeline` odkłada je na oś `graphicsTimeline()`, a
`MaterialSystem::collectGarbage()` (wołane z `Engine::update`) zwalnia je po
zakończeniu klatek, które mogły ich używać — bez `vkDeviceWaitIdle`.

`MaterialSystem`:

* `getOrCreateMaterialInstance(material)` — tworzy `BaseMaterialInstance`,
* `invalidatePipelinesForShader(name)` — hot reload,
* `collectGarbage` — zwalnia potoki gotowe do zniszczenia,
* `setWireframe`, `setTessellationEnabled` — globalne przełączniki (unieważniają cache).

`BaseMaterialInstance`:

* `getPipeline` — pobiera potok z kompilatora,
* `isTransparent` — `blendMode != Disabled`,
* `getDepthPrepassPipeline` — wariant „tylko głębokość”,
* nie przechowuje deskryptorów i nie ma `bind` — set 0 (UBO + bindless) binduje
  `DrawBindCache` w `drawRenderPacket` (`packet_draw.cpp`), a kości i sampler GUI
  są push descriptorami.

---

## Shadery Slang i SPIR-V

Shadery są w `engine/shaders/<bundle>/`, kompilowane do
`bin/shaders/<bundle>/*.spv` przez `slangc` (wszystkie w natywnym Slangu, pliki `.slang`).

| Bundle | Wejścia |
|---|---|
| `default` | zwykłe siatki (forward) |
| `gbuffer` | geometria do deferred |
| `gbuffer_skinned` | geometria animowana |
| `terrain` | teren + teselacja, wariant bez teselacji |
| `terrain_shadow` | cień terenu (ta sama wysokość) |
| `shadow_depth`, `shadow_depth_skinned` | mapy cieni |
| `deferred` | pełnoekranowe oświetlenie |
| `particle`, `sprite`, `vegetation` | efekty |
| `ocean`, `skybox`, `skydome`, `grid` | otoczenie |
| `fog` | mgła wolumetryczna (compute + composite) |
| `text_overlay` | tekst 2D |

### Wspólne moduły (`engine/shaders/shared/`)

Pliki wspólne to moduły Slanga: shader pisze `import shared.frame.globals;` (kropka = katalog), a nie `#include`.
Moduły leżą w podkatalogach wg przeznaczenia (`frame/`, `object/`, `material/`, `lighting/`, `shadows/`, `raytracing/`,
`sky/`, `math/`, `post/`) - tabela w [`shared/README.md`](../../engine/shaders/shared/README.md).
Moduł kompiluje się raz na program i nie zależy od tego, co stoi przed nim w pliku; widać w nim tylko to, co
sam zaimportuje (import nie przechodzi dalej). Gdy moduł potrzebuje danych, które zna dopiero shader
rysujący - np. `material_data` numeru rekordu materiału z push constants - deklaruje funkcję bez treści
(`extern uint currentMaterialIndex();`), a moduł z blokiem push constants ją dostarcza
(`export uint currentMaterialIndex() { return push.materialIndex; }`). Slang wkleja jej treść przy łączeniu
programu, więc kod wynikowy jest taki sam jak przy bezpośrednim odczycie pola.

Push constants to struktura + `ConstantBuffer` - pola czyta się z prefiksem:

```slang
struct PushConstants { column_major float4x4 model; uint materialIndex; /* ... */ };
[[vk::push_constant]] ConstantBuffer<PushConstants> push;
float4 world = mul(push.model, float4(pos, 1.0));
```

Tylko UBO klatki (`globals.slang`) jest blokiem `cbuffer` - jego pola czyta się bez prefiksu (`cameraPos`).

| Plik | Rola |
|---|---|
| `globals.slang` | UBO klatki (`cbuffer`) |
| `bindless.slang` | tablica tekstur `textures[]` + `globalSampler` |
| `shadow_map.slang`, `environment_map.slang` | mapa cieni (forward), mapa otoczenia (IBL) |
| `instance_data.slang` | `InstanceData` - bufor instancji |
| `scene_lights.slang` | `sceneLights`, `lightClusters` |
| `debug_views.slang` | numery podglądów `kDebug*` |
| `object_push.slang` | push constants obiektu (macierz, `materialIndex`) |
| `material_data.slang` | bufor materiałów, `material()`, `material*()` |
| `shadow_push.slang` | push constants cieni |
| `surface.slang` | `SurfaceData`, `perturbNormal` |
| `pbr.slang` | Cook–Torrance |
| `light_types.slang`, `light_eval.slang` | światła |
| `shadow_pcf.slang` | cień światła: wybór i mieszanie kaskad, zanikanie (`sampleSunShadow` - słońce, `sampleLocalShadow` - lampy) |
| `sun_shadow.slang` | wszystkie cienie punktu policzone przed oświetleniem (`shadowsForLighting`), odczyt w pętli świateł (`shadowOfLight`), cień słońca do podglądów (`sunShadow`) |
| `shadow_projection.slang` | normal offset, bias, rzut na mapę cieni i kafelek atlasu (`projectSunShadow`, `projectLocalShadow`) |
| `shadow_filter.slang` | filtr PCF 1/4/9 próbek (`filterShadow`) |
| `surface_lighting.slang` | `shadeSurface`, `applyAtmosphere` |
| `gbuffer_output.slang` | `packGBuffer` |
| `terrain_height.slang` | wspólna wysokość terenu (ekran + cień) |
| `fog_of_war.slang` | widoczność mgły wojny |

**Zasada:** nowe pole UBO → `globals.slang` **i** `GlobalUBO` w
`renderer_impl.h`. Nowe pole materiału → `GpuMaterialData` + `makeGpuMaterial` +
`materialBatchHash` (`push_constants.h`) **i** `MaterialData` w
`shared/material/material_data.slang`. `static_assert` pilnuje rozmiaru 240 B.

### Bufor materiałów (dlaczego nie push constants)

Push constants to mały (256 B) kanał wysyłany razem z każdym poleceniem rysowania -
dobry na dane, które zmieniają się co rysowanie (macierz, numer rekordu, `lodFade`).
Materiał zmienia się rzadko, a jego parametrów ciągle przybywa, więc leży w buforze:

```text
paczka ──prepareRenderPacket (wątki)──> materialHash (skrót pól materiału)
       ──assignMaterialRecords (1 wątek)──> materialIndex = numer rekordu
bufor materiałów klatki: [rekord 0][rekord 1]...   (jeden na RÓŻNY materiał)
push constants: model + materialIndex   ->   shader: materials[materialIndex]
```

Las z tysiąca jednakowych drzew to jeden rekord. Bufor jest osobny na każdą klatkę
w locie (jak UBO), więc CPU pisze do niego bez czekania na GPU.

---

## Hot reload

```cpp
engine.enableShaderHotReload(true);
```

`ShaderHotReload`:

1. `inotify` obserwuje `engine/shaders/` i wszystkie podkatalogi,
2. po zapisie `.slang` szuka shaderów, które z niego korzystają (wprost albo przez `import`) - spis plików wynikowych
   zapisuje CMake w `bin/shaders/<bundle>/bundle.txt`,
3. w tle woła `slangc` z tymi samymi flagami co build (ścieżka z CMake, `ENGINE3D_SLANGC`); udana paczka zastępuje
   pliki w `bin/shaders/<bundle>/`, po błędzie zostaje poprzednia,
4. callback `onChanged(shaderName)` unieważnia potoki w `MaterialSystem`. Potoki przebiegów silnika (deferred, mgła,
   ocean...) powstają przy starcie - ich zmianę widać po ponownym uruchomieniu gry.

To działa tylko lokalnie (dev). Nie kompiluj shaderów w czasie gry u gracza.

---

## Bindless — indeksy zamiast uchwytów

`Material` ma `TextureHandle`. Renderer zamienia je na **indeksy** w tablicy
`textures[]`:

```text
TextureHandle -> textureHandleToIndex_ -> uint32_t
```

Indeksy trafiają do `RenderPacket` (`diffuseTextureIndex`, `normalTextureIndex`, ...)
i dalej do rekordu materiału w buforze materiałów klatki (`GpuMaterialData`), którego numer
niosą push constants. Shader robi `textures[material().baseColorTextureSet].Sample(...)`.

Zalety:

* jeden descriptor set na całą scenę,
* brak rebindowania tekstur per obiekt,
* limit 1024 tekstur (`kBindlessTextureCount` w `descriptor_layouts.h`).

Wady:

* trzeba pilnować indeksów (0 = tekstura domyślna),
* brak typowego „slot = materiał” — wszystko jest globalne,
* po przekroczeniu limitu `ensureBindlessIndex` rzuca wyjątek, a indeksy nie są
  odzyskiwane.

---

## Przykład: własny shader

1. Dodaj `engine/shaders/moj/moj.slang` z `vertexMain` i `fragmentMain`.
2. W `engine/CMakeLists.txt`:

```cmake
add_shader_bundle(
    moj
    moj.vert.slang=moj.slang@vertexMain
    moj.frag.slang=moj.slang@fragmentMain
)
```

3. Zbuduj projekt — powstanie `bin/shaders/moj/`.
4. Ustaw `material.shaderProgram = "moj"`.
5. Jeśli shader zapisuje G-Buffer, dopisz nazwę do
   `MaterialCompiler::writesGBuffer`.

Shader dostaje przez import `shared.frame.globals` UBO, przez `shared.frame.bindless` tablicę tekstur, a push constants
obiektu i rekord materiału przez `shared/object/object_push.slang` (`material().pole`).

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| parametry materiału w buforze, w push constants tylko numer | wszystko w push constants | rekord ma 240 B i rośnie z każdym efektem; las tysiąca drzew wysyła jeden rekord, a serie instancji mogą go wspólnie używać |
| jeden shader ze wszystkimi cechami + wariant „rzadki” | osobny shader na kombinację | permutacji byłoby kilkaset; stała specjalizacji usuwa drogi kod tam, gdzie go nie potrzeba |
| metallic/roughness | specular/glossiness | mniej niepoprawnych kombinacji i zgodność z glTF |
| rzadkie efekty w forward | szerszy G-Buffer | meszek czy opalizacja dotyczą kilku obiektów, a szerszy G-Buffer kosztowałby każdy piksel |
| Slang | HLSL (DXC), GLSL | prawdziwe moduły zamiast `#include`, jeden kompilator do SPIR-V i składnia bliska HLSL |
| paralaksa **i** teselacja | jedna z nich | paralaksa jest tania i działa na płaskiej ścianie, teselacja zmienia obrys i rzuca cień, ale kosztuje trójkąty |

## Pułapki

* **Zmiana `materialHandle` bez zerowania `materialInstance`** — zostanie stary
  potok. Po podmianie ustaw `mc->materialInstance.reset()`.
* **Materiał przezroczysty z `depthWrite = true`** — może zasłonić rzeczy za sobą.
* **`depthPrepass` na nieprzezroczystym** — bez efektu (jest tylko dla blend).
* **Nowy shader zapominający o `packGBuffer`** — trafi do forward zamiast
  deferred albo nie zapisze nic sensownego.
* **Kopiowanie bloku push constants do shadera** — importuj moduł
  (`import shared.object.object_push;`), inaczej układ się rozjedzie.
* **`?:` z odczytem bufora w module** — gdy strony są wartościami funkcji,
  Slang liczy obie (select) i czyta bufor także wtedy, gdy warunek jest fałszywy;
  odczyt bufora tylko w `if`.
* **Hot reload przebiegów silnika** — zmiana modułu przebudowuje wszystkie shadery, które go importują,
  ale potoki deferred, mgły czy oceanu powstają przy starcie: ich zmianę widać po ponownym uruchomieniu.

---

← [Poziomy szczegółów: LOD, uproszczone siatki i impostory](11_poziomy_szczegolow.md) · [Spis treści](../README.md) · [Tekstury](13_tekstury.md) →
