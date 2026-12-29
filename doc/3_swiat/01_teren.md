# Teren: quadtree, LOD, zszywanie, splatting

Pliki: `engine/object/terrain/*`, `engine/platform/image_loader.*`,
`engine/shaders/terrain/*`, `engine/shaders/shared/object/terrain_height.slang`,
`assets/teren/*/terrain.json`.

Teren to heightfield (mapa wysokości) podzielony **drzewem czwórkowym**.
Węzły liści mają siatkę `17×17` wierzchołków (`gridRes_ = 16` komórek) i są
rysowane z LOD zależnym od odległości i nachylenia. Krawędzie między różnymi LOD
są zszywane, żeby nie było szczelin.

---

## W skrócie: po co LOD i zszywanie

**Heightfield** zapisuje wysokość Y jako funkcję XZ. Jest prostszy i tańszy
od dowolnej bryły, ale sam nie reprezentuje jaskiń i przewieszeń.
**Quadtree** dzieli prostokąt na cztery części, rekurencyjnie porządkując
obszary terenu. **LOD** zmniejsza liczbę trójkątów w odległych obszarach,
w których drobne szczegóły i tak zajmują mało pikseli.

W [`Terrain::update`](../../engine/object/terrain/terrain.cpp) liście dostają LOD,
a kolejne przejścia korygują sąsiadów do różnicy najwyżej jednego poziomu.
Większy numer oznacza rzadszą siatkę. Przy kroku `s = 2^lod` używany jest co
s-ty wierzchołek siatki węzła.

**Dlaczego powstają szczeliny?** Gęsta krawędź ma pośredni wierzchołek,
którego rzadszy sąsiad nie ma. Po uwzględnieniu wysokości taki punkt nie musi
leżeć na prostym odcinku sąsiada: powstaje T-junction.
[`TerrainIndexGenerator`](../../engine/object/terrain/terrain_index_generator.cpp)
na zszywanej krawędzi zastępuje dwie komórki wachlarzem trzech trójkątów,
używającym na brzegu co drugiego punktu. Cztery krawędzie dają 16 kombinacji.
Numer konfiguracji jest indeksem tabeli `kStitchTable`, **nie bezpośrednią
maską bitową**. `computeStitchConfig` wyszukuje odpowiednią kombinację.

**Teselacja** dodatkowo dzieli trójkąty na GPU. Nie zastępuje wyboru LOD na CPU
ani zasad spójności krawędzi. Shader cienia i shader widocznego terenu muszą
stosować tę samą funkcję wysokości, inaczej cień pochodziłby z innej powierzchni.
**Splatting** miesza warstwy tekstur wagami masek, np. trawę i skałę;

---

## Najważniejsze struktury terenu

| Struktura | Co to jest | Rola |
|---|---|---|
| `Terrain` | Heightfield + quadtree | Ładowanie, LOD, paczki, `getHeight`, `raycast` |
| `Terrain::Node` | Węzeł quadtree | Obszar, wysokości, dzieci, sąsiedzi, LOD |
| `Terrain::heightmapVersion()` | Licznik zmian wysokości/skali | Odświeżanie zależnych danych tylko po zmianie |
| `TerrainLayer` | Warstwa tekstur | Tekstura + maska (splatting) |
| `TerrainSurface` | Wspólne dane powierzchni | Warstwy/maski/wysokość dla paczek |
| `TerrainIndexGenerator` | Generator indeksów | LOD + 16 konfiguracji zszywania |
| `TerrainHeightmapGenerator` | Generatory proceduralne | Plasma, Fault, Noise, Deposition |
| `TerrainComponent` | Komponent terenu | `shared_ptr<Terrain>` + warstwy |
| `TerrainSystem` | System ECS | Aktualizacja LOD/widoczności |
| `TerrainPlacementComponent` | Komponent „przyklejenia” do terenu | `yOffset` + zapamiętana pozycja/wersja |
| `TerrainPlacementSystem` | System ECS | Dopasowanie Y obiektów do terenu |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## Ładowanie

### Z obrazu

```cpp
Terrain terrain;
terrain.loadFromImage("assets/teren/wyspa/height.bmp",
                     /*scaleXZ*/ 10.0f,   // jednostki świata / piksel
                     /*scaleY*/ 2.0f,     // mnożnik wysokości
                     /*texScale*/ 20.0f,  // ile razy tekstura na cały teren
                     /*maxLodLevels*/ 6);
terrain.buildMesh();
terrain.uploadTo(*engine.getMeshManager());
```

Obraz (PNG/JPG/BMP/TGA) dekoduje `loadImageRgba` z SDL3_image; wysokość to
jasność piksela.

### Z JSON

```cpp
Terrain terrain;
if (terrain.loadFromJson("assets/teren/demo/terrain.json")) {
    terrain.buildMesh();
    terrain.uploadTo(*engine.getMeshManager());
}
```

`terrain.json`:

```json
{
    "heightMap": "height.bmp",
    "scaleMap": 20,
    "scaleHeight": 5.0,
    "scaleTexture": 300,
    "layers": [
        { "mask": "m1.dds", "texture": "../../textures/piasek.bmp" },
        { "mask": "m2.dds", "texture": "../../textures/drewno.dds" }
    ]
}
```

Ścieżki są względne względem pliku JSON. Pierwsza warstwa nie potrzebuje maski
(jest bazą), kolejne są mieszane maskami.

### Proceduralnie

```cpp
terrain.generatePlasma(256, /*roughness*/ 1.2f);
terrain.smoothEdges();       // krawędzie opadają do 0 (płynne przejście w wodę)
terrain.setScale(5.0f, 2.0f, 20.0f, 6);   // przed buildMesh - skala trafia do wierzchołków
terrain.buildMesh();
terrain.uploadTo(*engine.getMeshManager());
```

Generatory (statyczne metody `TerrainHeightmapGenerator`):

| Generator | Efekt |
|---|---|
| `generatePlasma(size, roughness)` | fraktal (Diamond–Square), naturalne wzgórza |
| `generateFault(size, iterations, maxDelta, minDelta, itersPerFilter, filter)` | uskoki tektoniczne |
| `generateNoise(size, seed, features, mountains)` | szum fbm ze zniekształconą dziedziną + granie górskie |
| `generateDeposition(size, jumps, peakWalk, minPart, maxPart, caldera)` | wulkany tarczowe, pola lawy |

Generatory korzystają ze wspólnego `randomEngine()` (`core/random.h`);
`seedRandom(seed)` daje powtarzalny teren.

---

## Drzewo czwórkowe

```plantuml
@startuml
title Terrain — quadtree
start
:heightmap (siatka pikseli);
:buildTree(korzeń);
repeat
  if (dzieci miałyby < 32 px boku lub maxLod?) then (tak)
    :liść;
  else (nie)
    :podziel na 4 dzieci;
  endif
repeat while (są dzieci do podziału)
:findNeighbors;
:assignNodeIds;
:uploadNodeMeshes (wierzchołki);
:uploadTo (indeksy LOD);
stop
@enduml
```

* każdy węzeł ma `cx, cz`, `sizeXZ`, `minY/maxY` (do frustum cullingu),
* liście mają `meshId`, indeksy LOD i są rysowane,
* sąsiedzi (`neighbor[4]`) służą do zszywania,
* korzeń i dzieci to `std::unique_ptr<Node>` (`root_`, `children[4]`) — przebudowa
  drzewa zwalnia stare węzły automatycznie.

### LOD

`updateLeafLods`:

```text
dist  = odległość kamery od środka węzła
slope = (maxY - minY) / (sizeXZ + 0.1)
mult  = 1                               gdy teren jest teselowany
        min(1.0 + slope * 2.0, 4.0)     bez teselacji
próg(LOD) = (sizeXZ * 2 * (LOD+1) + sizeXZ * 2) * mult * lodDistanceScale
LOD = pierwszy poziom, dla którego dist < próg(LOD)
```

Większy numer LOD to rzadsza siatka. Bez teselacji strome obszary dłużej zachowują szczegóły (`mult` do 4). Z teselacją mnożnik
nie jest potrzebny: kształt odtwarza karta, dzieląc krawędzie, a siatka CPU jest wtedy nawet o jeden poziom rzadsza (`cpuLodOf`). Różnica LOD między sąsiadami jest ograniczana do 1 (relaksacja), żeby
zszywanie miało sens.

LOD 0 = pełna siatka, LOD 1 = co drugi wierzchołek, LOD 2 = co czwarty, itd.

### Zszywanie krawędzi

Gdy sąsiad ma **rzadszą** siatkę (większy numer LOD), gęstszy węzeł pomija na wspólnej krawędzi co drugi wierzchołek:
dwie komórki brzegu pokrywa „wachlarz” trzech trójkątów. Bez tego powstałyby szczeliny (T-junctions).

`TerrainIndexGenerator` generuje bufory indeksów dla:

* poziomy LOD `0..maxLodLevels-1` (domyślnie 6; dla siatki 16×16 poziomy
  powyżej 4 mają już tę samą gęstość),
* 16 konfiguracji zszywania (które z krawędzi lewa/prawa/dolna/górna; numer to indeks tabeli `kStitchTable`, nie maska bitowa).

To 16 × `maxLodLevels` współdzielonych buforów indeksów dla wszystkich liści
(domyślnie 96). Wierzchołki są osobne dla węzła (każdy liść ma własny bufor),
indeksy — wspólne.

---

## Renderowanie

`Terrain::collectRenderPackets` dla każdego widocznego liścia:

1. pobiera bufor wierzchołków,
2. liczy konfigurację zszywania z sąsiadów,
3. wybiera bufor indeksów (LOD + stitching),
4. tworzy `RenderPacket` z `terrain` = `shared_ptr<TerrainSurface>`,
5. `prepareRenderPacket` ustawia `gbufferMaterialPass = true`, bo materiał
   `terrain` pisze G-Buffer (`MaterialCompiler::writesGBuffer`),
6. wpisuje docelową długość kawałka krawędzi na ekranie (`tessellationEdgePixels`) - podział liczy shader.

Węzły poza kadrem, ale blisko kamery, trafiają do `shadowNodes_` — rzucają cień
(`shadowOnly`).

### Teselacja

Shader `terrain.slang` ma:

* `vertexMain` + hull/domain (teselacja),
* `vertexMainNoTess` (wariant bez teselacji).

Podział **każdej krawędzi** liczy `terrainEdgeTess` z jej długości na ekranie: kawałek ma mieć ok. `48 / poziom teselacji` pikseli
(domyślnie 12), nigdy mniej niż teksel mapy wysokości, a w oddali rośnie. Wynik zależy tylko od krawędzi, nie od węzła, więc
dwa węzły o różnym LOD dzielą wspólną krawędź identycznie i nie ma szczelin.
`terrain_shadow.slang` używa **tej samej** funkcji wysokości
(`shared/object/terrain_height.slang`), więc cień odpowiada widocznej geometrii.

> Jeśli zmieniasz wysokość terenu w shaderze, zmień ją w
> `shared/object/terrain_height.slang`, inaczej pojawią się „cienie znikąd”.

### Splatting

`TerrainSurface`:

```cpp
struct TerrainSurface {
    bool layerBlendEnabled;
    uint32_t layerCount;
    std::array<TextureHandle, 12> layerTextureHandles;
    std::array<TextureHandle, 12> layerMaskHandles;
    float layerWorldSize;
    TextureHandle heightmapTextureHandle;
    bool heightmapEnabled;
    float scaleY;
    // indeksy bindless uzupełnia renderer (layerTextureIndices, layerMaskIndices,
    // heightmapTextureIndex)
};
```

Shader:

```slang
base = tekstura warstwy 0
for i in 1..layerCount:
    base = lerp(base, warstwa[i], maska[i])
```

Maska jest liczona z UV świata (`worldPos.xz / layerWorldSize`), więc warstwy
nie „pływają” przy ruchu kamery.

Ważne: `resolveTerrainSurfaces` w `Renderer::render` ustala indeksy bindless
raz na klatkę, na jednym wątku. `prepareRenderPacket` (równolegle) **nie może**
zmieniać `TerrainSurface`.

---

## Zapytania o teren

```cpp
float y = terrain.getHeight(x, z);          // interpolacja bilinear
bool naTerenie = terrain.containsXZ(x, z);
Vec3 n = terrain.getNormal(x, z);           // różnice centralne
```

### Raycast

```cpp
Ray ray = screenPointToRay(*camera, mx, my, w, h);
Vec3 hit;
if (terrain.raycast(ray, 5000.0f, hit)) {
    postawBudnek(hit);
}
```

`raycast` to ray marching po wysokości + bisekcja w miejscu przecięcia. Działa
dla dowolnego kierunku, nie tylko z góry.

### Wysokość z pamięci

```cpp
std::vector<float> dane = ...;          // 0..255
terrain.setHeightmap(dane, size);
terrain.setScale(5.0f, 2.0f, 20.0f, 6);
terrain.buildMesh();
terrain.uploadTo(meshes);
```

Po `setHeightmap` trzeba przebudować siatkę (`buildMesh`) i wysłać do GPU.
Zmiana wysokości lub skali zwiększa `heightmapVersion()`; `TerrainPlacementSystem`
odświeża pozycje dopiero po zmianie wersji albo pozycji XZ obiektu.

---

## ECS: komponenty i systemy

```cpp
scene->addSystem(std::make_unique<TerrainSystem>(*meshes, *mats, *matSystem));
scene->addSystem(std::make_unique<TerrainPlacementSystem>());

Entity* e = scene->createEntity("teren");
e->transform().position = terrain->worldOffset();
auto* tc = e->addComponent<TerrainComponent>(terrain);
tc->materialHandle = terrainMaterial;
tc->castShadows = true;
tc->layerBlendEnabled = true;
tc->layerCount = std::min<uint32_t>((uint32_t)terrain->layers.size(), kMaxTerrainLayers);
tc->layerWorldSize = terrain->worldSizeXZ();
// uchwyty tekstur i masek:
for (uint32_t i = 0; i < tc->layerCount; ++i) {
    tc->layerTextureHandles[i] = renderer->loadTexture(...);
    if (i > 0) tc->layerMaskHandles[i] = renderer->loadTexture(...);
}
```

`TerrainSystem` co klatkę woła `terrain->update(camera, ...)` (LOD, widoczność).
`TerrainPlacementSystem` ustawia Y encji z `TerrainPlacementComponent` na
wysokość terenu (+ `yOffset`) — używane przez modele i roślinność. Komponent
pamięta ostatnią pozycję i wersję heightmapy (`placedX`, `placedZ`,
`placedVersion`, `placed`), więc zapytanie o wysokość powtarza się tylko po
przesunięciu obiektu albo zmianie terenu (`heightmapVersion()`).

---

## Sprzątanie

```cpp
terrain.releaseMeshes(*meshManager);
```

Usuwa wszystkie siatki węzłów i warianty LOD. **Nie zostawiaj** unikalnych nazw
bez usuwania — to wyciek VRAM. W `10_settlers` `~World` zwalnia teren i siatki
świata.

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| mapa wysokości | woksele, dowolna siatka | jedna liczba na punkt, wysokość pod nogami w kilku mnożeniach; ceną jest brak jaskiń i przewieszeń |
| quadtree + 96 wspólnych buforów indeksów | geometry clipmaps, CDLOD | każdy węzeł ma zwykłą siatkę, którą można obejrzeć w debugerze; clipmapy są prostsze dla karty, ale trudniejsze do zrozumienia i do cieni |
| zszywanie wachlarzami | „spódnice” (pionowe ścianki na brzegach) | spódnice zasłaniają szczelinę, ale zostawiają widoczne przerwy w cieniach i odbiciach |
| podział krawędzi liczony z niej samej | jeden współczynnik na węzeł | dwa sąsiednie trójkąty liczą wspólną krawędź identycznie, więc nie ma szczelin także na granicach LOD |
| najmniejszy kawałek = teksel mapy | stałe piksele | między tekselami wysokość jest interpolowana, więc drobniejszy trójkąt nie dodaje kształtu |
| maski warstw (splatting) | jedna wielka tekstura | 12 powtarzanych tekstur jest ostrych z bliska; jedna tekstura wyspy 2 km musiałaby mieć 200 000 pikseli boku, by dać 1 cm na teksel |

Wyprowadzenia (kiedy węzeł zmienia poziom, tabela 16 konfiguracji, generatory, przecięcie promienia) są w następnym rozdziale:
[Teren krok po kroku: wyprowadzenie algorytmów](02_teren_wyprowadzenie.md).

## Zobacz sam

W `06_terrain`: `L` włącza siatkę, `[` i `]` zmieniają odległość LOD. `ENGINE_TERRAIN_EDGE_PIXELS=4` i `40` pokazują, ile kształtu daje teselacja, a
`ENGINE_TESSELLATION=0` - samą siatkę z CPU. Szukaj granic poziomów: widać na nich wachlarze.

## Pułapki

* **`setScale` po `uploadTo`** — nie przebudowuje siatek; wołaj przed `buildMesh`.
* **Brak `smoothEdges`** — ostre, wysokie krawędzie mapy wyglądają jak ściana.
* **`heightMap` w JSON z inną rozdzielczością niż maski** — maski są próbkowane
  po UV świata, więc powinny pokrywać ten sam obszar.
* **Teselacja + brak wsparcia GPU** — `isTessellationSupported()`; shadery mają
  wariant bez teselacji, ale pakiet musi go zawierać.
* **Zmiana wysokości tylko w shaderze ekranu** — cień terenu się rozjedzie.
* **Za duży `maxLodLevels`** — więcej węzłów i draw calli; dobieraj do rozmiaru mapy.
* **Teren poza `containsXZ`** — `getHeight` zwraca 0; sprawdzaj
  zakres, jeśli stawiasz obiekty.

---

← [Wydajność: poziomy jakości, pomiary i słabsze karty](../2_renderer/14_wydajnosc.md) · [Spis treści](../README.md) · [Teren krok po kroku: wyprowadzenie algorytmów](02_teren_wyprowadzenie.md) →
