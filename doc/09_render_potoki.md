# Renderer i przebiegi klatki

Pliki: `engine/render/renderer.h`, `renderer_impl.h` (prywatny),
`renderer_core.cpp`, `renderer_shadow_pass.cpp`, `renderer_gbuffer_pass.cpp`,
`renderer_deferred_pass.cpp`, `renderer_scene_copy.cpp`,
`renderer_overlay_pass.cpp`, `renderer_textures.cpp`, `renderer_lights.cpp`, `renderer_tonemap.cpp`, `renderer_effects.cpp`.
Podsystemy z własnymi zasobami, które nie znają renderera: `bloom.*`, `ambient_occlusion.*`, `final_pass.*`,
`fog_of_war.*`, `occlusion_culler.*`, `screenshot_writer.*`, `ray_tracer.*`, `image_based_lighting.*`.
Matematyka cieni bez Vulkana (test `shadow_math_tests`): `sun_shadow_cascades.*`, `local_shadows.*`.
Przebiegi geometrii: `render_pass.h`, `standard_passes.h`, `opaque_pass.cpp`,
`transparent_pass.cpp`; rysowanie paczki: `packet_draw.*`.

Renderer to **fasada** (`Renderer`) + **jedna implementacja**
(`Renderer::RendererImpl`). Klasa jest jedna, bo przebiegi dzielą zasoby
(G-Buffer, mapy cieni, UBO, deskryptory), ale metody są rozłożone po plikach
według przebiegów.

Wyjaśnienie idei deferred, PBR, kaskad cieni, PCF i normal mappingu:
[29_algorytmy_silnika.md](29_algorytmy_silnika.md).

---

## 1. Wejście renderera

```cpp
renderer->render(const RenderScene& scene, const RenderView& view);
```

* `RenderScene` — paczki geometrii (`opaquePackets`, `transparentPackets`,
  `shadowOnlyPackets`) + referencje do paczek rzucających cień,
* `RenderView` — `view`, `projection`, `cameraPosition`, `cameraRight`, `cameraUp`.

Renderer nie zna `Scene`, `Entity` ani `CameraComponent`. Dzięki temu jest
testowalny i można go użyć do drugiego widoku (np. minimapy).

---

## 0. Struktury, które dostaje renderer

| Struktura | Co to jest | Rola |
|---|---|---|
| `RenderScene` | Paczki geometrii jednej klatki | Listy opaque/transparent/shadowOnly + refy casterów |
| `RenderView` | Macierze i baza kamery | `view`, `projection`, `cameraPosition`, `cameraRight/Up` |
| `RenderPacket` | Spłaszczona paczka rysowania | Bufory, transformacja, materiał, indeksy tekstur, flagi |
| `TerrainSurface` | Wspólne dane powierzchni terenu | Warstwy/maski/wysokość dzielone przez paczki |
| `IRenderFeature` | Dodatek do potoku | `preRender/render`, etap, `needsSceneColor` |
| `IRenderPass` | Przebieg geometrii | `OpaquePass`, `TransparentPass`, `TransparentDepthPrepass`; renderer trzyma je jako `opaquePass_`, `transparentPass_`, `transparentDepthPrepass_` |
| `GlobalUBO` | Dane klatki dla shaderów (wewnętrzna) | Macierze, światła, cienie, mgła, wiatr |
| `LightData` | Światło w formacie GPU (wewnętrzna) | Pozycja, kierunek, kolor, stożek, warstwa cienia |
| `ShadowCaster` | Światło rzucające cień (wewnętrzna) | Kaskada/atlas i liczba warstw |

`Scene` (z ECS) to **świat gry**; `RenderScene` to **lista rzeczy do narysowania
w tej klatce**. Renderer dostaje tylko to drugie.

Pełny słownik: [00_slownik_pojec.md](00_slownik_pojec.md).

---

## 2. Kolejność i zależności

```plantuml
@startuml
title Renderer::render — sekwencja
participant "Renderer" as R
participant "GPU" as G
participant "IRenderFeature" as F
participant "Swapchain" as S

R -> R : wait na timeline klatki
R -> R : applyDescriptorWrites()
R -> S : acquireNextImage()
R -> R : resolveTerrainSurfaces()
R -> R : updateUniformBuffer()
R -> R : begin command buffer
R -> F : preRender()
R -> G : recordLightClusters
R -> G : recordRayTracingScene (BVH sceny, gdy RT włączone)
R -> G : recordShadowPass (opcjonalnie)
R -> G : recordGBufferPass
R -> G : recordAmbientOcclusion (GTAO; nie przy oświetleniu RT)
R -> G : recordRayTracedPasses - cienie / oświetlenie / odbicia RT (opcjonalnie, RayTracer)
R -> G : recordLightingPass (deferred + forward opaque)
R -> G : copySceneColor (jeśli feature potrzebuje)
R -> G : recordTransparentPass (ocean, przezroczyste, sprite, mgła wolumetryczna)
R -> G : recordBloomPass (poświata jasnych miejsc -> obraz w połowie rozdzielczości)
R -> G : recordOverlayPass (GUI, tekst, kursor -> warstwa GUI)
R -> G : recordTonemapPass (obraz HDR + warstwa GUI -> swapchain SDR/HDR)
R -> S : submit + present
@enduml
```

Dlaczego tak:

1. **Cienie przed G-Bufferem** — deferred próbkuje mapy cieni.
2. **G-Buffer przed deferred** — deferred czyta 4 tekstury.
3. **Kopia sceny po deferred, przed oceanem** — ocean czyta kolor i głębię.
4. **Tonemapowanie po scenie, przed nakładką** — oświetlenie, niebo, ocean i przezroczyste rysują do
   obrazu HDR `R16G16B16A16_SFLOAT` (`hdrColorImages_`, jasność może przekraczać 1). Po scenie
   `Bloom::record` (`bloom.cpp`, `post/bloom.slang`) robi poświatę jasnych miejsc (próg +
   rozmycia H/V w połowie rozdzielczości), a `recordTonemapPass` (`renderer_tonemap.cpp`,
   `post/tonemap.slang`) dodaje ją przed krzywą i zamienia obraz na kolor ekranu.
   Krzywa: `Renderer::setToneMapping` - None (obcięcie do 1, domyślnie), ACES albo AgX.
   W tym samym przebiegu jest wygładzanie krawędzi FXAA (`shared/post/fxaa.slang`, `Renderer::setAntialiasing`,
   domyślnie włączone, `ENGINE_FXAA=0|1`): krawędź szukana jest w jasności sceny HDR (ściśniętej do 0..1),
   a piksel miesza się z sąsiadem po drugiej stronie krawędzi już PO krzywej - jasne miejsca nie dominują
   średniej. Przed nałożeniem GUI, więc napisy zostają ostre. Koszt ok. 0,065 ms (1440 x 900).
5. **Nakładka do osobnej warstwy** — GUI ma własny wyczyszczony depth i rysuje do obrazu
   `uiImages_` (`R8G8B8A8_SRGB`, czyszczony do przezroczystej czerni). Mieszanie `BlendMode::Alpha`
   zostawia w nim kolor przemnożony przez alfę i pokrycie, a przebieg końcowy nakłada go na scenę
   wzorem "over" (`scena * (1 - a) + gui`). Kolory GUI nie przechodzą więc przez krzywą
   tonemapowania, a na ekranie HDR mają jasność bieli papieru.
6. **Kodowanie dla ekranu na końcu** — `Renderer::setHdrOutput(true)` tworzy swapchain HDR
   (`OutputColorSpace`): scRGB (liniowy FP16, 1,0 = 80 nitów; sterownik opisuje biel jako 203 nity) albo HDR10 (barwy BT.2020, krzywa PQ
   w nitach). Na ekranie HDR scena do bieli papieru wygląda jak w SDR, a jaśniejsze miejsca
   (`hdrShoulder` w `tonemap.slang`) dochodzą łagodnie do jasności szczytowej ekranu
   (biel papieru 260 nitów, a na ekranie z zapasem < 1.5x wraca 203; szczyt = 203 nity x zapas jasności
   ekranu z SDL3, czyli z ustawień HDR w KDE; okno na
   ekranie SDR ma zapas 1 i wygląda dokładnie jak w SDR; na stałe: `setHdrLuminance`, `ENGINE_HDR_PEAK`).
   Podgląd, które piksele są jaśniejsze od bieli: `ENGINE_HDR_DEBUG=1` (zielony 1-2x, żółty 2-4x,
   pomarańczowy 4-8x, czerwony > 8x). Obraz HDR "widać" dzięki bloomowi (poświata słońca, emisji i odbić)
   oraz odbiciom otoczenia w `surface_lighting.slang` (niebo i plama słońca na lakierze/metalu) - bez nich
   jasne piksele są małe i ostre. Jeśli system nie ma włączonego HDR, sterownik
   nie zgłasza tych przestrzeni barw i obraz zostaje SDR (`hdrOutputActive() == false`).

Format celu koloru zależy od etapu dodatku: rysujący w scenie bierze `Renderer::colorFormat()`
(HDR), nakładka (`Stage::Overlay`) - `Renderer::overlayColorFormat()` (warstwa GUI, ta sama przy
ekranie SDR i HDR - potoków nakładek nie trzeba przebudowywać po przełączeniu).

Potoki (grafika i compute) powstają z trwałą pamięcią potoków `vk::pipelineCache()`
(`render/backend/pipeline_cache.h`): skompilowany przez sterownik kod karty jest zapisywany do
`cache/pipelines_<gra>.bin` i przy następnym starcie tylko wczytywany.

---

## Jakość grafiki na słabszym sprzęcie

Jeden poziom (`Renderer::setGraphicsQuality`, `render/graphics_quality.h`) rozdziela oszczędności między efekty:

| | Niska | Średnia | Wysoka |
|---|---|---|---|
| Rozdzielczość sceny (bok) | 67% | 85% | 100% |
| Cienie | niskie | średnie | wysokie |
| GTAO, bloom | nie | tak | tak |
| Odbicia sceny w wodzie (SSR) | nie | tak | tak |
| Chmury | 1 przekrój, bez kłębów | 2 przekroje, duże kłęby | 3 przekroje, wszystkie kłęby |
| Siatka mgły wolumetrycznej | 80 × 45 | 106 × 60 | 160 × 90 |
| Odległości LOD | × 0,6 | × 0,8 | × 1 |
| Błąd uproszczonych siatek | 1 px | 0,75 px | 0,5 px |
| Teselacja terenu | × 0,6 | × 0,75 | × 1 |

Na starcie renderer pyta kartę (`recommendedQuality()`): układ zintegrowany dostaje Niską, osobna karta z pamięcią poniżej
3,5 GB Średnią, reszta Wysoką. Gracz zmienia poziom w ustawieniach, a w panelu F6 widać od razu, ile daje.
`ENGINE_QUALITY=low|medium|high` i `ENGINE_RENDER_SCALE=0.5..1` wygrywają z grą.

**Skala rozdzielczości** to największa oszczędność: 67% boku to 45% pikseli do pocieniowania. Scena (G-Buffer, głębokość,
HDR, przezroczyste) ma rozmiar `sceneExtent()`, a GUI i obraz końcowy `extent()`, więc napisy zostają ostre. Przebieg końcowy
powiększa scenę filtrem liniowym i lekko ją wyostrza, nie wychodząc poza zakres czterech sąsiadów - bez jasnych obwódek
(`upscaledDisplayColor`, `post/tonemap.slang`). FXAA przesuwa wtedy punkt odczytu w stronę sąsiada zamiast mieszać dwa kolory.

Dodatki (niebo, mgła, ocean) czytają `Renderer::qualityPreset()` co klatkę, więc zmiana działa bez ich ponownego tworzenia.

## 3. Cienie (`renderer_shadow_pass.cpp`)

Jedna **tablica tekstur głębokości** `D32` o wymiarach `2048×2048`,
`kShadowLayerCount = 5` warstw:

| Warstwa | Zawartość |
|---|---|
| 0–3 | 4 kaskady słońca (pierwsze światło kierunkowe) |
| 4 | atlas 2×2 dla 4 świateł lokalnych (każde ćwiartka 1024×1024) |

Dzięki temu zamiast 16 świateł × 4 warstwy (~1 GB VRAM) mamy ~80 MB.

Culling casterów dla poszczególnych kaskad i świateł lokalnych jest liczony
równolegle przez `JobSystem` (każda kaskada niezależnie), a `vkCmd*` nagrywane
są już w jednym wątku. `Renderer::setJobSystem` przekazuje pulę z `Engine`.

Jakość cieni ustawia `Renderer::setShadowQuality(ShadowQuality)` (albo
`Renderer::setShadowQuality`). Presety `Off/Low/Medium/High` zmieniają liczbę
kaskad, liczbę świateł lokalnych z cieniem i liczbę próbek PCF; rozdzielczość
mapy (2048²) pozostaje stała, więc zmiana działa bez przebudowy zasobów GPU.
`GameSettings::shadowQuality` zapisuje wybór gracza.

`assignShadowSlots(cameraPos)` wybiera:

* słońce — dostaje 4 kaskady, zawsze,
* światła lokalne (point/spot) — do 4 najbliższych kamerze, których zasięg
  sięga obszaru cieni,
* pozostałe świecą, ale bez cienia (`position.w = -1`).

Kaskady słońca:

* `computeCascadeSplits` — mieszanka podziału logarytmicznego i równomiernego
  (`splitLambda`),
* `updateVisibleDepthRange` — zakres głębokości, w którym kamera widzi geometrię
  (z granic paczek); kamera wysoko nad terenem nie marnuje kaskad na pustkę,
* `buildDirectionalCascadeMatrix` — ortograficzna macierz z przycięciem do siatki
  tekseli (stabilizacja cieni, brak migotania).

Potoki cieni:

* zwykłe siatki i animowane (`shadow_depth`, `shadow_depth_skinned`),
* teren teselowany (`terrain_shadow`) — ta sama teselacja i wysokość co na ekranie,
* wariant słońca ma `depthClamp`, wariant lokalny nie (perspektywa).

Dalekie kaskady co drugą klatkę (`SunShadowCascades::tryReuse`): dwie ostatnie z czterech kaskad (przy mniejszej liczbie
kaskad - sama ostatnia) obejmują duży obszar, a przy małym ruchu kamery ich zawartość prawie się nie zmienia. Mapa zostaje
z poprzedniej klatki (bariera zachowuje zawartość warstwy), jeśli nowi odbiorcy, rzuceni STARĄ macierzą, mieszczą się
w starym kwadracie mapy, w starej otoczce odbiorców poszerzonej o `kReuseMargin` + 8 tekseli i nie sięgają głębiej, a
słońce obróciło się o mniej niż ok. 0,1°. Żeby to się udawało przy ruchu kamery, świeżo rysowana daleka kaskada bierze
casterów z takim samym zapasem (`ShadowCullTask::extraMargin`, `depthSlack`). Obie rysują się na zmianę, więc klatki
kosztują po równo. Co `ENGINE_SHADOW_FAR_INTERVAL` klatek (domyślnie 2, 1 = zawsze świeże) kaskada jest rysowana od nowa.
Profiler: "kaskady z poprzedniej klatki (procent)" - udział wszystkich kaskad.

---

## 4. G-Buffer (`renderer_gbuffer_pass.cpp`)

Cztery tekstury koloru + głębia swapchaina:

| Załącznik | Format | Zawartość |
|---|---|---|
| 0 | `RGBA8 sRGB` | albedo RGB + metaliczność A |
| 1 | `RGBA16F` | normalna świata (zakodowana 0..1) + chropowatość A |
| 2 | `RGBA16F` | AO w R + emisja GBA |
| 3 | `RG32F` | głębokość w układzie kamery (0 = tło) + lakier |

Razem 28 bajtów na piksel (dawniej 40: albedo w RGBA16F i cała pozycja świata w
RGBA32F). Każdy piksel liści zapisuje G-Buffer kilka razy (nakładające się
kartki), a deferred i GTAO go czytają - mniej bajtów to krótsze przebiegi
(las 08_game: G-Buffer 1,73 -> 1,64 ms, oświetlenie 1,25 -> 1,1 ms).

**Pozycja świata z głębokości.** `packGBuffer` zapisuje tylko odległość wzdłuż
osi widzenia (`-z` w układzie kamery). `gbufferWorldPosition(uv, głębokość)`
odtwarza punkt: promień przez środek piksela w układzie kamery wynika z macierzy
rzutu (`x = (ndc.x + P02) / P00 * głębokość`), obrót do świata to `R^T` z macierzy
widoku, na końcu dodajemy pozycję kamery. Liczymy względem kamery, nie przez
`invViewProj` - punkt bliskiej płaszczyzny ma współrzędne ~300 i ułamki
milimetra kierunku zginęłyby w zaokrągleniu.

**Dlaczego głębokość w 32 bitach?** `RGBA16F` ma 11 bitów mantysy; przy
współrzędnych ~300 krok to 0,25 jednostki. Cienie liczone z takiej pozycji miały
regularne paski (shadow acne) niezależnie od biasu. 32-bitowy float rozwiązuje
problem - dla głębokości tak samo jak dawniej dla całej pozycji.

Geometria nieprzezroczysta (`MaterialCompiler::writesGBuffer`) zapisuje G-Buffer.
Kolejność rysowania:

* grupa 0 — zwykłe siatki (sortowane po pierścieniach odległości, potem po
  potoku, żeby ograniczyć zmiany stanu),
* grupa 1 — animowane (skinning),
* grupa 2 — własny materiał zapisujący G-Buffer (teren z teselacją).

**Sortowanie liczbą.** Kolejność wynika z jednego 48-bitowego klucza na paczkę
(`sortGBufferDraws`): od najstarszych bitów grupa, numer potoku, pierścień
odległości (40 m), 14-bitowy skrót z bufora wierzchołków i rekordu materiału
(paczki tej samej siatki i materiału lądują obok siebie - to tworzy serie
instancji) i na końcu odległość. Klucze sortuje `radixSort` (`core/radix_sort.h`):
sortowanie pozycyjne po bajcie, bez porównań, czas liniowy - przy 9 tys. paczek
ok. 2 razy szybciej niż `std::sort`. Cienie mają podobny klucz (rodzaj, skrót
buforów siatki, tekstura - `sortShadowDraws`). Skrót może się powtórzyć dla
różnych siatek; wtedy paczki się przeplatają, ale niczego nie psują, bo
łączenie w serie porównuje prawdziwe bufory i materiał.

**Instancing.** Po sortowaniu kolejne paczki grupy 0 z tą samą siatką (bufory
wierzchołków i indeksów), tym samym potokiem i identycznymi push constants
materiału poza macierzą (`gbufferBatchEnd`) idą jednym `vkCmdDrawIndexed` z
liczbą instancji = długość serii (`drawGBufferInstanced`). Macierze trafiają do
bufora instancji klatki (`instanceBuffers_`, binding 3 setu 0 - `StructuredBuffer`
w `shared/frame/instance_data.slang`), a push constants dostają `instanceBase` i
`useInstances = 1`. Vertex shader bierze macierz przez `objectModel(SV_InstanceID)`
(`shared/object/instancing.slang`) - pojedyncza paczka ma `useInstances = 0` i macierz z
push constants jak dawniej. Rysujemy zawsze z `firstInstance = 0`, więc
`SV_InstanceID` liczy się od zera niezależnie od kompilatora shaderów. Te same
serie robią mapy cieni (`drawShadowCasterList`: ta sama siatka i tekstura
albedo). Bufor ma 65 536 macierzy na klatkę (zapełniony - reszta rysuje się
pojedynczo). `ENGINE_INSTANCING=0` wyłącza łączenie (porównania); profiler
podaje `rysowania G-Buffer` i `rysowania cieni`.

Po przebiegu G-Buffer przechodzi w `SHADER_READ_ONLY_OPTIMAL`.

`RenderPacket` niesie m.in. `gbufferMaterialPass`, `forwardOpaquePass`,
`castShadows`, `shadowOnly`, `hasBounds`. `shadowOnly` pozwala rzucić cień
obiektem, którego nie widać na ekranie (np. wzgórze za kamerą).

---

## 5. Deferred (`renderer_deferred_pass.cpp`)

Pełnoekranowy trójkąt (bez bufora wierzchołków — pozycje z `SV_VertexID`):

1. próbkuje 4 tekstury G-Buffera,
2. odtwarza `SurfaceData` (albedo, metal, roughness, AO, emisja, normalna, worldPos),
3. woła `shadeSurface` (PBR, światła, cienie) i `applyAtmosphere` (mgła, mgła wojny),
4. zapisuje kolor na swapchain.

Mapa cieni jest w **secie 1** (push descriptors). Forward opaque (jeśli jest)
rysuje się w tym samym przebiegu.

**GTAO** (`ambient_occlusion.cpp`, `ao/gtao.slang`) - zasłonięcie światła otoczenia
liczone z bufora głębokości między G-Bufferem a deferred: dwa przebiegi compute
w połowie rozdzielczości - `mainAo` (2 kierunki x 6 kroków w promieniu `radius`
jednostek świata, szum Bayera 4x4 obraca kierunki co piksel, kąty horyzontu
wg Jimeneza) i `mainBlur` (rozmycie 4x4 z wagą zgodności głębokości). Wynik
trafia do tablicy bindless pod nazwą "gtao"; deferred mnoży przez niego `s.ao`,
czyli tylko światło otoczenia - bezpośrednie słońce i cienie zostają bez zmian
(w pełnym słońcu efekt jest delikatny, mocny w cieniu i o świcie). Gra ustawia
promień do swojej skali: `Renderer::setAmbientOcclusion(true, promień, siła)`
(08_game: 8 j., domyślnie 3). `ENGINE_AO=0` wyłącza, `ENGINE_AO_RADIUS` /
`ENGINE_AO_STRENGTH` nadpisują ustawienia gry, `ENGINE_AO_DEBUG=1` pokazuje samo
AO w skali szarości. Koszt 08_game: ok. 0,12 ms GPU (1440x900).

Oświetlenie widocznej powierzchni jest liczone w pełnoekranowym przebiegu,
po wybraniu geometrii zapisanej w G-Bufferze. Zysk deferred polega
na ograniczeniu powtarzania pełnego oświetlenia dla zasłoniętych powierzchni,
a światła w klastrach (niżej) - na tym, że piksel liczy tylko światła, które do niego sięgają.

### Światła w klastrach

Kod: [`renderer_lights.cpp`](../engine/render/renderer_lights.cpp),
[`light_cluster_build.slang`](../engine/shaders/lighting/light_cluster_build.slang),
[`light_clusters.slang`](../engine/shaders/shared/lighting/light_clusters.slang).

* Światła (do `kMaxLights = 256`) leżą w buforze `sceneLights` (binding 6 setu 0), kierunkowe na początku
  (`directionalLightCount` w UBO) - te liczy każdy piksel.
* Widok dzielimy na 16 x 9 kafli ekranu x 24 plastry głębokości. Plastry rosną logarytmicznie
  (`clusterNear * exp(z / clusterLogScale)`, 0,5 .. 3000 j.), bo z bliska klastry muszą być małe, a w oddali
  światło i tak zajmuje mało pikseli.
* Compute `mainClusters` (przebieg "klastry świateł", jeden wątek na klaster) liczy pudełko klastra w układzie
  kamery i zapisuje do `lightClusters` (binding 7) listę świateł lokalnych, których kula `range * kLightReachFactor`
  je przecina: `[liczba, 63 indeksy]` (64 słowa na klaster).
* `shadeSurface`: `LightRange r = lightsAt(s.worldPos); for (k < r.total) sceneLights[lightIndexIn(r, k)]` -
  ten sam kod dla deferred, przezroczystych i wody.
* Klaster ma najwyżej 63 światła - przy większym tłoku najdalsze w kolejności listy giną (mapa cieplna
  pokazuje taki klaster na biało).
* `ENGINE_LIGHT_CLUSTERS=0` - każdy piksel liczy wszystkie światła (porównanie), `ENGINE_LIGHT_CLUSTERS_DEBUG=1`
  lub ptaszek w panelu F6 - mapa cieplna (granat 0, zieleń, czerwień 16+ świateł).
* 122 światła w 15_lights_materials (widok 1, noc): klatka GPU 13,2 ms bez klastrów, 3,3 ms z nimi (oświetlenie
  10,7 -> 1,8 ms, przezroczystość 1,07 -> 0,12 ms, budowa klastrów 0,05 ms).
* Cień dostają najwyżej 4 światła lokalne (`assignShadowSlots`): najpierw wyższy `LightComponent::shadowPriority`,
  potem najbliższe punktowi `Renderer::setShadowFocus` (11_rpg: bohater; domyślnie kamera). Miejsca w atlasie są
  stałe: światło, które przestaje być potrzebne, wygasza cień przez 0,3 s, zanim odda ćwiartkę, a nowe swój
  rozjaśnia - siła cienia jedzie w `lightViewProj[1][0][0]` (dla świateł lokalnych nieużywana macierz).
  Światło z miejscem liczy się o 25% zasięgu bliżej (bez przerzucania cienia przy drobnych ruchach).
  `castShadows = false` - światło nigdy nie dostaje cienia.
* Mgła wolumetryczna korzysta z tych samych list: froxel dodaje światło lamp swojego klastra
  (`localLightsInFog`, bez cieni) razy `fogLocalLights.x` (`JsonMap::setVolumetricFogLightGlow`, mapa `fog.lightGlow`,
  `ENGINE_FOG_LIGHTS`). Klastry budują się przed cieniami, a mgła liczy się po nich - listy są gotowe.

---

## 6. Kopia sceny (`renderer_scene_copy.cpp`)

Wykonywana tylko, gdy jakiś aktywny feature ma `needsSceneColor() == true`
(np. ocean). Kopiuje:

* kolor swapchaina → `sceneColorImages_[frame]`,
* głębię → układ `DEPTH_STENCIL_READ_ONLY_OPTIMAL` (próbkowana przez ocean).

Brak oceanu = brak kopii = oszczędność ~8 MB na klatkę przy 1080p.

Test zasłonięcia (`ENGINE_OCCLUSION=0` wyłącza, `occlusion_culler.cpp` +
`hiz_occlusion.h`): zaraz po przejściu głębi do odczytu compute shader
`occlusion/depth_tiles.slang` zapisuje najdalszą i najbliższą głębokość w kaflach
16×16 px do bufora hosta slotu klatki. Dane najnowszej UKOŃCZONEJ klatki (wg
timeline) służą dwóm testom:

* ekstrakcja (`RenderCells::gather`, kopia przez `Renderer::depthTilesSnapshot`):
  blok/komórka nieruchomych modeli w kadrze, ale w całości za głębokością
  kafli, jest traktowana jak poza kadrem - obiekty tylko do cieni albo wcale
  (las za wzgórzem: klatka CPU 9,8 -> 4,2 ms),
  w odwiedzanej komórce odpadają też pojedyncze obiekty dalsze niż ich
  odległość rysowania (ostatni poziom LOD pusty - trawa, krzewy); obiekty
  komórki leżą od najdalej widocznego, więc pętla kończy się na pierwszym za
  dalekim (las 08_game: 34,6 tys. -> 11,6 tys. odwiedzanych encji),
* G-Buffer (`sortGBufferDraws`): pojedyncze paczki (też ruchome obiekty).

Test: kula opisana na pudełku rzucona macierzą tamtej klatki, prostokąt
poszerzony o kafel, wszystkie kafle muszą mieć najdalszą głębokość bliżej niż
najbliższy punkt kuli; po ruchu kamery limit paralaksy (najbliższa zasłona może
się "odsunąć"). Teren nie jest testowany. W widokach z góry zysku brak, koszt
kafli ok. 0,06 ms GPU.

---

## 7. Przezroczyste i ocean (`renderer_overlay_pass.cpp`)

Część 2 klatki:

* głębia jest tylko do odczytu (test głębokości, bez zapisu),
* rysowane są materiały `blendMode != Disabled`,
* ocean (`IRenderFeature`, `AfterTransparent`) czyta kopię koloru i głębi,
* sprite'y i cząsteczki (jeśli używają forward).

Sortowanie przezroczystych: od najdalszego do najbliższego (`distanceToCamera`),
potem `renderPriority`. Materiały z `depthPrepass = true` najpierw zapisują
głębokość w części 1, dzięki czemu złożony model nie pokazuje wnętrza warstwami.

---

## 8. Nakładka (`renderer_overlay_pass.cpp`)

Część 3:

* własny, wyczyszczony bufor głębokości (GUI ma być zawsze na wierzchu),
* `IRenderFeature` ze `Stage::Overlay`: `GuiMgr`, `TextOverlayRenderer`,
* kursor (feature GUI).

Kolejność feature'ów w overlay jest odwrócona (`rbegin`), żeby ostatnio dodany
był rysowany pierwszy (spójne z „na wierzchu”).

---

## 9. `IRenderFeature` — rozszerzanie potoku

```cpp
class MojaMgla : public engine3d::IRenderFeature {
public:
    void init(engine3d::Renderer* r) override { /* utwórz potoki */ }
    void render(VkCommandBuffer cmd, uint32_t frame, const engine3d::RenderView& v) override {
        if (!isActive()) return;
        // nagraj rysowanie
    }
    bool isActive() const override { return wlaczona_; }
    const std::string& getName() const override { static std::string n = "MojaMgla"; return n; }
    Stage getStage() const override { return Stage::AfterTransparent; }
    bool needsSceneColor() const override { return false; }
};
```

Etapy:

| Stage | Kiedy |
|---|---|
| `BeforeOpaque` | niebo (skybox/skydome) — tło, zanim narysuje się geometria |
| `AfterOpaque` | siatka, obiekty po deferred |
| `AfterTransparent` | ocean, mgła wolumetryczna |
| `Overlay` | GUI, tekst, kursor |

`preRender` służy do rzeczy przed wszystkimi przebiegami (np. upload obrazków GUI).
`needsSceneColor` decyduje o kopii koloru sceny.

---

## 10. `RenderPacket` i `DrawBindCache`

`RenderPacket` (skrót; pełna definicja w `render/render_types.h`):

```cpp
struct RenderPacket {
    VkBuffer vertexBuffer, indexBuffer, skinVertexBuffer, instanceBuffer;
    uint32_t indexCount, instanceCount;
    Matrix4 transform;
    std::shared_ptr<MaterialInstance> material;
    uint32_t diffuseTextureIndex, normalTextureIndex, ...;
    std::shared_ptr<TerrainSurface> terrain;
    VkBuffer boneBuffer; VkDeviceSize boneOffset, boneRange;   // kości: push descriptor
    float distanceToCamera;
    bool forwardOpaquePass, gbufferMaterialPass, castShadows, shadowOnly;
    bool hasBounds; Vec3 boundsMin, boundsMax;
};
```

Kości animacji nie są już deskryptorowym setem w paczce: `RenderPacket` niesie
`boneBuffer`, `boneOffset` i `boneRange`, a `packet_draw.cpp` podaje je push
descriptorem (set 1) przed rysowaniem animowanej siatki.

`packet_draw.h` (`DrawBindCache`) pamięta ostatnio zbindowany potok, layout i
set 0 oraz bufory wierzchołków/indeksów. Jeśli kolejna paczka używa tego samego,
nie woła `vkCmdBind*` ponownie. To ważne przy tysiącach obiektów.

**Odrzucanie przed ekstrakcją.** `RenderExtractionSystem` odwiedza tylko część
encji: nieruchome modele (`MeshComponent::stationary`, `spawnStaticModel`) leżą
w komórkach 80 x 80 j. (`scene/render_cells.h`) z granicami obiektów. Komórka w
kadrze - normalnie; poza kadrem, ale w kwadracie kaskady słońca lub zasięgu
światła z cieniem (`Renderer::shadowCullVolumes`, poprzednia klatka) i w
obszarze odbiorców tej kaskady (`render/shadow_receivers.h`; po szybkim ruchu
kamery - `receiversUsable` - same kwadraty) - jej paczki są `shadowOnly`; dalej niż najdalszy poziom LOD albo poza wszystkim -
pomijana. Przesunięty obiekt (`TransformSystem` -> `Scene::markRenderCellsMoved`)
wraca do zwykłej ścieżki, komórki przebudowuje zmiana `Scene::structureVersion`.
Każda paczka z granicami spoza stożka widoku kamery staje się `shadowOnly`
(G-Buffer jej nie rysuje). `ENGINE_RENDER_CELLS=0`, `ENGINE_FRUSTUM_CULL=0`.

**Poziomy szczegółów (LOD).** `MeshComponent::lods` to lista `{meshName,
fromDistance}`: od tej odległości kamery od początku układu obiektu paczka bierze
uproszczoną siatkę (pusta nazwa - obiektu dalej nie rysujemy). Wybiera
`collectRenderPackets` w ekstrakcji, więc ekran i mapy cieni dostają ten sam
poziom. `CameraExtractionSystem` działa przed `RenderExtractionSystem` - pozycja
kamery jest z tej samej klatki. Siatki poziomów buduje `buildMeshLod`
(`core/mesh_lod.h`): małe kawałki siatki (kartki liści) są przerzedzane i
powiększane o 1/sqrt(ułamka), duże - grupowane w komórkach (wierzchołki komórki
zlewają się w jeden, drobne gałązki znikają). Dla modeli statycznych:
`addStaticModelLods(engine, model, poziomy)` (`object/static_model.h`) - potem
`spawnStaticModel` kopiuje poziomy do komponentów. `ENGINE_LOD=0` - zawsze pełne
siatki, `ENGINE_LOD_SCALE=<x>` - mnożnik odległości.

Przejście między poziomami jest płynne: w strefie wokół granicy
(`lodFadeFraction`, 15% odległości) `collectRenderPackets` wysyła obie siatki -
znikającą z `lodFade = -t`, pojawiającą się z `lodFade = t` (t = postęp 0..1,
zaokrąglony do 1/32, żeby paczki dalej łączyły się instancingiem). Shader
G-Buffera pyta `lodFadeHides(SV_Position.xy, lodFade)` (`shared/object/lod_fade.slang`) i odrzuca piksel jednym
`discard` razem z progiem alfy (dwa osobne zawieszały kartę Intel Gen9): ten sam
szum piksela dla obu poziomów, więc piksel należy dokładnie do jednego z nich.
Cień rzuca tylko jeden poziom (przełączenie przy t = 0,5). `ENGINE_LOD_FADE=0` -
przeskok.

**Uproszczone siatki modeli glTF (niewidoczne).** Postać z pliku ma 100-150 tys.
trójkątów, a karta liczyła je w G-Bufferze i w każdej z 4 kaskad cieni, także gdy
postać miała na ekranie 30 pikseli. `MeshManager::loadDetailedMesh` dokłada do
siatki do 3 prostszych wersji (`core/mesh_simplify.h` - zwijanie krawędzi z
kwadrykami błędu). Wersje używają tych samych wierzchołków, różnią się tylko
fragmentem bufora indeksów (`MeshDetailLevel`: `firstIndex`, `indexCount`) - dlatego
działają też z kośćmi. Każda zna swój błąd w jednostkach siatki:

* wersje na ekran (`MeshDetail::look`) liczą do błędu kształt, ruch kości, przesunięcie
  tekstury i zmianę normalnych; szwów tekstury nie wolno im ruszyć,
* wersje do cieni pełnych obiektów (`MeshDetail::shape`) powstają z samego kształtu
  (`shapeOnly`: wierzchołki w tym samym miejscu sklejone, bez UV i normalnych).
  Goblin ma tyle szwów, że na ekran schodzi z 99 do 50 tys. trójkątów, a do cieni do 3 tys.

Obiekt z dziurami z alfy potrzebuje w cieniu UV, więc bierze tam wersje na ekran. Luźne
kartki (liście) zostają nietknięte (`freezeCards`) - rozrzedza je LOD drzew.

`detailRange` (`render/mesh_detail.h`) bierze najprostszą wersję, której błąd jest
mniejszy niż pół piksela w miejscu, gdzie stoi obiekt; w mapie cieni liczy się
teksel tej kaskady, więc w dalekich kaskadach siatki są najprostsze. Nie ma
odległości do ustawiania ani przejść. `ENGINE_MESH_DETAIL=<piksele>` zmienia próg,
0 - zawsze pełne siatki. Wyjątki: G-Buffer przy włączonym RT rysuje pełne siatki
(promienie trafiają w pełną siatkę BVH), a obiekty forward i teselowane zawsze.
Wersje liczą się w tle, ok. 0,5 s na postać; do tego czasu rysowana jest pełna siatka.

**Granice postaci z kośćmi.** Pudełko siatki w pozie spoczynkowej nic nie mówi o
postaci w ruchu, więc dawniej postać była rysowana zawsze, nawet za kamerą. Teraz
`GltfSkinnedInstance::setJointMatrices` przekształca macierzami kości pudełka
wierzchołków każdej kości (`JointBounds`) i bierze ich sumę. Wierzchołek jest średnią
ważoną swoich położeń w układach kości, więc zawsze leży w środku.

**Pełne obiekty bez testu alfy.** Materiał glTF `OPAQUE` pomija alfę tekstury
(`GltfTextureRef::ignoreAlpha`) - pliki często mają zero w nieużywanych miejscach atlasu. `discard` w shaderze każe karcie czekać z zapisem
głębokości na koniec shadera pikseli. Obiekty bez dziur z alfy (`alphaTested`) idą
więc osobnymi potokami: w G-Bufferze `gbufferOpaquePipeline_`
(`fragmentOpaqueMain`), w cieniach w ogóle bez shadera pikseli (`ShadowPipelines`).
Tylne ściany materiału dwustronnego rysujemy tylko, gdy da się je zobaczyć
(`backFacesVisible`): zamknięta bryła (`isClosedMesh`) ich nie potrzebuje.

**Impostory** (`object/impostor.h`). Ostatni poziom LOD drzewa może być impostorem: 13 prostokątów z obrazem modelu
widzianego z 13 kierunków (6 z boku co 60°, 6 z ukosa 45° nad poziomem, 1 z góry). `addStaticModelImpostor` wypieka atlas
4 x 4 klatek: `Renderer::bakeImpostor` (`renderer_impostor_bake.cpp`, shader `impostor_bake`) rysuje model rzutem
prostokątnym do każdej klatki - kolor z alfą i normalną w układzie klatki (x w prawo, y w górę, z do patrzącego; tak samo
czyta ją `perturbNormal` płaskiego prostokąta). Żeby daleki las wyglądał jak z modeli, ważne są cztery rzeczy:

* **Widać tylko jeden prostokąt** - zwrócony do patrzącego. Każdy obraz zawiera całe drzewo, więc wszystkie naraz dają koronę
  2-3 razy gęstszą i kilka pni. Wybór robi `shared/object/impostor_cards.slang`: w G-Bufferze wg kamery (między sąsiednimi
  kierunkami przejście ditheringiem), w mapie cieni wg światła, w RT wg promienia (`acceptCandidate`). Zbędne prostokąty
  odpadają w shaderze wierzchołków. Materiał oznacza `Material::impostorCards`.
* **Mipmapy losowane, nie uśredniane** (`impostorMips`): piksel to jeden z czterech pikseli poprzedniego poziomu, ten sam w
  atlasie koloru i normalnych. Średnia skleja liście w plamy i wyrównuje ich normalne - znikają prześwity i połysk. Shader
  czyta atlas bez filtrowania (`shared/object/impostor_texel.slang`).
* **Normalne jak w G-Bufferze**: tylna strona trójkąta odwrócona wg `SV_IsFrontFace`, a nie zawsze do patrzącego.
* **Ten sam sampler co w grze** (element 0 tablicy bindless): inne mipmapy liści to po progu alfy inna gęstość korony.

`loadTextureFromRgba8Mips` wgrywa gotowy łańcuch. Poziom LOD może mieć własny materiał (`MeshLod::material`), więc działają
instancing, przejście LOD i oświetlenie deferred. `ENGINE_IMPOSTOR_DUMP=<katalog>` - atlasy do PNG. Porównanie z modelem:
ten sam zrzut z `ENGINE_LOD=0` (pełne modele) i `ENGINE_LOD_SCALE=0.01` (same impostory). Bufory odczytu GPU -> CPU:
`VulkanBuffer` z `HOST_CACHED` (pamięć write-combined czytała się 650 ms na 8 MB).

Gotowy zestaw dla drzew to `addTreeLods(engine, model, wysokość)`: połowa liści od 5,5 wysokości drzewa, impostor od 11.
Odległość liczymy w wysokościach, bo o widocznych szczegółach decyduje rozmiar na ekranie.

Cienie materiałów dwustronnych (liście, impostory) mają próg alfy jak G-Buffer
(`shadowAlphaCutoff`), nie tylko przezroczyste. O tym, czy obiekt ma test alfy w mapach cieni i w BVH, decyduje
`alphaTested` (renderer_shadow_pass.cpp): przezroczysty, dwustronny, alfa koloru materiału < 1 albo tekstura
z przezroczystymi tekselami (alfa < 250 - sprawdzane przy wczytaniu; BC1 z alfą, BC2/3/7 zawsze) - ta sama alfa
tekstury x alfa koloru co odrzucanie w G-Bufferze.

Push constants obiektu: `push_constants.h` (`ObjectPushConstants`, 80 B: macierz,
`materialIndex`, instancing, `lodFade`). Układ **musi** się zgadzać z
`engine/shaders/shared/object/object_push.slang`; rekord materiału (`GpuMaterialData`) -
z `MaterialData` w `shared/material/material_data.slang`. `static_assert` pilnuje rozmiaru.

---

## 11. Mgła wojny (`fog_of_war.cpp`)

* tekstura `R8` `kFogOfWarSize × kFogOfWarSize` (256×256),
* osobna kopia na każdą klatkę w locie (hostImageCopy),
* dane z CPU wgrywane na początku klatki, po osiągnięciu wartości timeline tej klatki,
* indeks w tablicy bindless w UBO (`fowTextureIndex`),
* shadery czytają `fogOfWarVisibility()` w `applyAtmosphere`.

Wartości: 0 = nieodkryte, 128 = odkryte, 255 = widoczne. Szczegóły:
[17_mgly.md](17_mgly.md).

---

## 12. Profilowanie przebiegów (CPU i GPU)

`ENGINE_PROFILE=1` daje czasy CPU:

```text
[profil] klatka 16.4 ms | update 9.1 | gra 8.3 | render.cienie 2.0 |
         render.gbuffer 1.1 | render.deferred 2.3 | render.przezr. 0.4 |
         render.submit 0.2 | render.present 0.1
```

Czasy GPU (`vkCmdWriteTimestamp2`) włącza `ENGINE_GPU_PROFILE=1`; raport
`[profil GPU]` podaje średnie ms i liczbę próbek dla całej klatki oraz przebiegów
(cienie, G-Buffer, oświetlenie, kopia sceny, przezroczystość, nakładki).
`ENGINE_PROFILE=1` włącza oba pomiary naraz, a `Renderer::gpuProfile()` udostępnia
ostatnią zakończoną próbkę. Szczegóły i przykład formatu:
[24_rozwiazywanie_problemow.md](24_rozwiazywanie_problemow.md).

Porównanie "przed/po" bez ręcznego czytania logów - pomiar `ENGINE_BENCHMARK=<sekundy>` (`app/benchmark.h`):
rozgrzewka (`ENGINE_BENCHMARK_WARMUP`, domyślnie 3 s), potem zbieranie czasu każdej klatki i każdej nowej próbki
GPU, na końcu podsumowanie `[benchmark]` (średnia, mediana, 95. i 99. percentyl klatki, przebiegi GPU od
najdroższego), wiersze dopisane do CSV i wyjście z programu. Tryb sam wyłącza VSync i włącza pomiar GPU.

```bash
GAME08_MAP=demo.map GAME08_FOREST=3 GAME08_CAM=-110,290,-110,400,180,400 \
  ENGINE_BENCHMARK=8 ENGINE_BENCHMARK_LABEL=przed ./bin/08_game_example
# ... zmiana w kodzie, przebudowa ...
GAME08_MAP=demo.map ... ENGINE_BENCHMARK=8 ENGINE_BENCHMARK_LABEL=po ./bin/08_game_example
python3 tools/bench_compare.py przed po        # tabela miar i zmiana w ms i %
```

Rozrzut między uruchomieniami to ok. 0,05 ms na przebieg (niebo zmienia się z porą dnia i chmurami) - mniejsze
różnice warto potwierdzić drugim pomiarem.

Każda sekcja profilera GPU jest też etykietą Vulkan (`VK_EXT_debug_utils`, `render/backend/debug_utils.h`):
RenderDoc i Nsight pokazują przebiegi pod tymi samymi nazwami ("cienie", "G-Buffer", "oświetlenie",
"SkydomeRenderer.draw"...), a obrazy (G-Buffer, scena HDR, mapa cieni, tekstury), bufory siatek i potoki mają
nazwy widoczne w narzędziach i w komunikatach walidacji. Własny fragment: `vk::DebugLabel label(cmd, "nazwa");`,
nazwa obiektu: `VulkanImage::setName`, `VulkanBuffer::setName`, `vk::setObjectName`. Rozszerzenie jest włączane
zawsze, gdy jest dostępne; `ENGINE_DEBUG_LABELS=0` wyłącza etykiety.

Statystyki potoku (pipeline statistics queries, gdy karta ma `pipelineStatisticsQuery`): przy przebiegach w raporcie
`[profil GPU]` i w `[benchmark]` stoi `[px x11.83, trójk. 1664 tys.]` - ile razy shader pikseli liczył się na jeden
piksel ekranu (overdraw; dla cieni to teksele map cieni względem pikseli ekranu) i ile trójkątów przeszło przez
obcinanie. G-Buffer z `px x11` znaczy, że las rysuje się wiele razy w tym samym miejscu - zysk da sortowanie od
przodu albo test zasłonięcia, nie tańszy shader. Zapytania nie mogą się zagnieżdżać, więc sekcja "klatka" ich nie
ma; CSV benchmarku dostaje wiersze `px:<przebieg>` i `trojkaty:<przebieg>`. `ENGINE_GPU_STATS=0` wyłącza.

Zgrubne cieniowanie (VRS, `VK_KHR_fragment_shading_rate`, gdy karta je ma): potok zbudowany z
`GraphicsPipelineBuilder::coarseShading(2, 2)` liczy shader pikseli raz na blok 2 x 2, a test głębokości i krawędzie
trójkątów zostają w pełnej rozdzielczości. Używa go niebo w dzień (`SkydomeRenderer`, 0,57 -> 0,15 ms w 08_game);
nocą niebo wraca do pełnego potoku, bo gwiazdy w blokach 2 x 2 byłyby kwadratowe. Nie nadaje się do przebiegów,
które same porównują głębię w shaderze (chmury przed terenem, mgła) - ich krawędzie dostałyby schodki.
`ENGINE_VRS=0` - porównanie (wyłącza też niebo w połowie rozdzielczości na kartach bez VRS).

Panel debugowania w grze (`RenderDebugWindow`, F6 w 08_game, 03_flyaround i 15_lights_materials) pokazuje ten sam
raport na ekranie (czas klatki GPU, 12 najdroższych przebiegów z overdrawem i trójkątami) i ma ptaszki do przełączania
efektów (klastry, mapa klastrów, GTAO, IBL, SH, FXAA, bloom, VRS, cienie, siatka) - porównanie "z efektem / bez" bez
restartu. Otwarcie włącza pomiar GPU (`Renderer::enableGpuProfiling`, bez wpisów w logu).

Lista "Podgląd" w panelu (`Renderer::setDebugView`, `RenderDebugView` w `renderer.h`; od startu
`ENGINE_DEBUG_VIEW=<numer>`) pokazuje zamiast obrazu dane, z których renderer go liczy:

| Nr | Podgląd | Co widać |
|---|---|---|
| 1 | Albedo | kolor materiału bez światła (tekstura x kolor) |
| 2 | Normalne | normalna w świecie: x czerwień, y zieleń, z błękit (podłoga zielona) |
| 3 | Głębia | odległość od kamery: biało blisko, ciemno przy końcu zasięgu cieni; linie co podwojenie odległości |
| 4, 5 | Chropowatość, metaliczność | szarość = wartość 0..1 |
| 6 | AO | mapa AO materiału razy GTAO (dawne `ENGINE_AO_DEBUG`) |
| 7, 8 | Emisja, lakier | świecenie własne, siła warstwy lakieru |
| 9 | Samo światło | cała scena jasnoszara i matowa - tylko światła, cienie i otoczenie |
| 10 | Cień słońca | biel - oświetlone, czerń - w cieniu |
| 11 | Kaskady cieni | kaskada słońca: czerwona, zielona, niebieska, żółta; szara - poza zasięgiem cieni |
| 12 | Odbicia (IBL) | każda powierzchnia jak lustro - sama mapa otoczenia (dawne `ENGINE_IBL_DEBUG`) |
| 13 | Overdraw G-Buffera | ile razy shader G-Buffera policzył piksel: granat 1, błękit 2, zieleń 3, żółć 4, pomarańcz 6, czerwień 8, biel 12+; obiekty forward (szkło, meszek) czarne |
| 14 | Mapy cieni | kaskady słońca (ramki w barwach podglądu 11) i atlas 2 x 2 świateł lokalnych; jasno - blisko światła, kontrast dobrany do pola |
| 15 | Mapa jasności HDR | ile razy piksel jest jaśniejszy od bieli (dawne `ENGINE_HDR_DEBUG`) |

Overdraw: w tym trybie `packGBuffer` wpisuje 1 do celu normalnej, a potoki piszące G-Buffer (zwykłe siatki w rendererze
i materiały terenu w `MaterialCompiler`) są przebudowane z mieszaniem dodającym na tym celu (`independentBlend`) -
po przebiegu cel trzyma liczbę fragmentów, które przeszły test głębokości (early-Z zostaje - shader nie pisze do
pamięci). Dlatego zmiana idzie przez `Engine::setRenderDebugView`, nie wprost do renderera. Mapy cieni rysuje
przebieg końcowy (`shadowMapPreview` w `post/tonemap.slang`, mapa podpięta z samplerem bez porównania).

Widoki 1-12 liczy `shadeSurface` (`surfaceDebugColor` w `shared/lighting/surface_debug.slang`) - ten sam kod dla G-Buffera
w deferred i dla obiektów forward (szkło, woda), bez mgły (`applyAtmosphere`, `fog_composite`). Wartości trafiają na
ekran bez tonemapowania, ekspozycji, bloomu i FXAA; szarości są podniesione do potęgi 2,2, żeby jasność na ekranie
sRGB odpowiadała liczbie (chropowatość 0,5 = szarość 50%). Numer w UBO: `debugView` (`globals.slang`).

Gdy klatka jest wolna, patrz najpierw na `render.cienie` i `render.deferred`
(liczba świateł, rozmiar G-Buffera, rozdzielczość cieni), potem na `update`.

---

## 12a. Śledzenie promieni (RT): cienie i oświetlenie

Karta z `VK_KHR_ray_query` + `VK_KHR_acceleration_structure` (i `shaderInt64`) może liczyć część
oświetlenia promieniami. Przełączniki: panel F6 (listy "Oświetlenie" i "Cienie"),
`Renderer::setRayTracedLighting` / `setRayTracedShadows`, od startu `ENGINE_RT_GI=1`, `ENGINE_RT_SHADOWS=1`;
`ENGINE_RAYTRACING=0` wyłącza RT całkiem. `Renderer::rayTracingSupported()` mówi, czy karta to umie.

**Ray query** to zapytanie "co leży na drodze promienia" zadane z dowolnego shadera (tu compute), bez osobnego
potoku RT z tablicą shaderów. Pyta strukturę przyspieszającą sceny:

* **BLAS** (bottom level) - drzewo BVH trójkątów jednej siatki, budowane raz na siatkę (`rtBlas_`, klucz: bufory
  wierzchołków i indeksów + liczba indeksów). Bufor wycofany przez `MeshManager` (nadpisanie, `updateMesh`,
  usunięcie) kasuje swoje BLAS (`forgetRayTracingBuffer`) - siatki animowane na CPU (MD2) dostają nowy BLAS.
* **Postać z kośćmi** - bufor siatki ma pozę spoczynkową, więc compute `rt/rt_skin.slang` liczy wierzchołki w bieżącej
  pozie (ten sam wzór co `gbuffer_skinned.slang`) do bufora na klatkę w locie, a BLAS jest co klatkę tylko
  dopasowywany (refit, `ALLOW_UPDATE`); co 30 dopasowań budowany od nowa (`kRtSkinRebuildInterval`).
  100 postaci w 08_game: 2,56 ms (budowa co klatkę) -> 0,72 ms.
* **TLAS** (top level) - lista obiektów klatki: BLAS + macierz + numer opisu obiektu (`RtInstanceData`: adresy
  wierzchołków i indeksów, rekord materiału, flagi). Paczki z OSOBNEJ listy `RenderScene::gatherRayTracingPackets`
  (ekstrakcja zbiera ją, gdy `Renderer::rayTracingSceneNeeded()`): cała geometria nieprzezroczysta - także obiekty
  z `castShadows = false` i przy wyłączonych cieniach (wcześniej BVH powstawało z listy cieni, więc klawisz K w 07
  zostawiał pusty TLAS, a obiekty bez cienia były dla promieni niewidzialne). Przezroczyste - tylko rzucające cień;
  zatrzymują promień z szansą równą swojej alfie (przezroczystość stochastyczna, flaga 4 w `RtInstanceData`,
  `rtAlphaThreshold` w `rt_common.slang`): cienie RT mają próg różny w każdym pikselu okna 4 x 4 (półcień miękkich
  cieni uśrednia go do cienia o sile ~alfa), oświetlenie i odbicia - losowy co klatkę (średnia w czasie). Wcześniej
  szkło o alfie >= 0,5 było dla promieni pełną bryłą (czarny cień, nieprzezroczyste w odbiciu).
  TLAS buduje się od nowa tylko po zmianie listy obiektów albo po budowie / dopasowaniu jakiegoś BLAS
  (`RayTracer::TlasContent`) - w nieruchomej scenie zostaje poprzedni (0,10 -> 0 ms); wystarczy jeden ruchomy obiekt,
  żeby wrócił pełny koszt.
  Poza kadrem do BVH trafiają komórki bliżej kamery niż zasięg cieni słońca (`ShadowCullVolumes::rayTracingReach`,
  `ENGINE_RT_REACH=<j>`) ORAZ wszystkie komórki, które i tak są odwiedzane dla cieni (ich paczki idą na obie listy) -
  `ENGINE_RT_REACH` ogranicza więc tylko geometrię spoza obszaru cieni. Zasięg liczy `updateUniformBuffer` po
  ekstrakcji, więc pierwsza klatka po włączeniu RT bierze go z poprzedniej (jednorazowo za mało obiektów).
  Koszt osobnej listy (08_game, las, widok pomiarowy): TLAS 3786 -> 5417 obiektów (ok. 840 to obiekty bez cienia
  w kadrze - drobna roślinność, ok. 790 komórki poza kadrem w zasięgu), budowa BVH +0,012 ms, oświetlenie RT
  +0,06 ms (mediana z 3 przebiegów); w 07 różnica w granicach szumu. Dalsze tło nie odbija się i nie zasłania. Poza BVH: cząsteczki i sprite'y (bufor instancji
  siatki - kwadraty zwrócone do kamery). Test regresji: `render_scene_tests`, 07 `SHADOWS_OFF=1` (licznik
  "RT obiekty" w `ENGINE_PROFILE=1`).

Pliki: całe RT to osobna klasa `RayTracer` (`render/ray_tracer.h`): `ray_tracer.cpp` (potoki, obrazy, przełączniki),
`ray_tracer_scene.cpp` (BVH), `ray_tracer_passes.cpp` (przebiegi). Renderer zna ją tylko przez `renderer_raytracing.cpp`:
podaje dane klatki (`RtFrameInputs` - set klatki, widoki G-Buffera, rozmiar ekranu, profiler) i wpisuje gotowe wyniki
(`shadowMaskView`, `penumbraView`, `lightingView`, `reflectionsView`) do tablicy bindless. Shadery `engine/shaders/rt/*.slang`,
odczyt w deferred `shared/raytracing/rt_lighting.slang`.

**Cienie RT** (`rt/rt_shadows.slang`, pełna rozdzielczość): z każdego piksela G-Buffera jeden promień do każdego
światła z listy jego klastra (kierunkowe + lokalne, do 84 - cała lista klastra: 63 lokalne + do 21 kierunkowych).
Wynik - maska bitów "światło k widzi piksel" w obrazie RGBA32F (3 x 24 bity + numer klastra w 12 bitach i 12 bitów
maski w czwartej liczbie; pakowanie i odczyt w jednym miejscu - `shared/raytracing/rt_shadow_encoding.slang`, wspólnym dla
shaderów RT i deferred; obrazy przebiegów - `rt/rt_shadow_common.slang`). Bez klastrów (`ENGINE_LIGHT_CLUSTERS=0`) światła dalsze niż 84. świecą bez cienia. Deferred bierze listę świateł z TEGO SAMEGO klastra (`lightsInCluster`),
więc bity odpowiadają kolejnym światłom pętli w `shadeSurface`. Cień ma każde światło (nie tylko 4 z atlasu),
ostry na każdą odległość, bez kaskad i trądziku. Promień do światła lokalnego kończy się `kPointShadowNear`
przed nim (klosz lampy nie zasłania własnego światła - jak w mapie cieni). Światło schowane w bryle (pod autem)
jest teraz zasłonięte - mapy cieni tego nie widziały. Obiekty forward (szkło, przezroczyste, materiały forward)
nie mają piksela w masce i zostają przy mapach cieni: gdy w kadrze nie ma żadnego (`RenderScene::forwardShadedCount`),
`assignShadowSlots` nie daje światłom lokalnym ćwiartek atlasu i atlasu się nie rysuje; gdy są - atlas jest
liczony jak bez RT (powierzchnie deferred i tak biorą cień z promieni). Ocean (dodatek renderera, nie paczka) się
nie liczy. Kaskady słońca rysujemy zawsze: czyta je mgła wolumetryczna (promienie słońca) i obiekty forward.

**Miękkie cienie RT** (domyślnie włączone; `Renderer::setRayTracedSoftShadows`, F6 "Cienie: RT miękkie",
`ENGINE_RT_SOFT_SHADOWS=0|1`). Światło ma rozmiar - `LightComponent::sourceSize`: promień świecącej kuli światła
lokalnego (domyślnie 0,1) albo promień kątowy tarczy słońca w stopniach (domyślnie 0,5; prawdziwe 0,27). Punkt, który
widzi tylko część tarczy, leży w półcieniu - półcień jest tym szerszy, im dalej od rzucającego (przy styku cień
zostaje ostry). Zapis na GPU: słońce - tangens kąta w `params.x`, lokalne - promień w `lightViewProj[1]` na przekątnej
(`lightSourceSize` w `light_types.slang`).
1. `mainShadows` (`rt/rt_shadows.slang`; punkt tarczy i promień - `rt_shadow_ray_common.slang`) - promień każdego piksela biegnie do innego kawałka tarczy: tarcza podzielona na 16 równych części
   (siatka 4 x 4 przeniesiona na koło mapowaniem koncentrycznym), piksel (x, y) bierze część wg macierzy Bayera
   z (x % 4, y % 4) i stałe przesunięcie w niej (próbkowanie przeplatane). Każde okno 4 x 4 pikseli zawiera więc
   wszystkie 16 części raz. Maska bitów ma ten sam układ co przy cieniach ostrych. Dodatkowo obraz `shadowOccluder`
   (RG16F): odległość do przeszkody pierwszego zasłoniętego światła i jego numer (flaga "pierwsze trafienie kończy"
   daje dowolne trafienie, nie najbliższe - do szacunku wystarcza).
2. `mainShadowWindow` (`rt/rt_shadow_window.slang`, osobny przebieg compute, sekcja profilera "RT: półcień") - maski kafelka 8 x 8 z obwódką
   (11 x 11) w pamięci grupy; okno 4 x 4 piksela (przesunięcia -2..1): jeśli wszyscy sąsiedzi z tego samego klastra
   mają te same bity - półcienia nie ma (większość ekranu), zapis 0. Sąsiad z innego klastra liczy się tylko dla
   świateł kierunkowych (ich bity 0..directionalLightCount-1 są takie same w każdym klastrze) - bez tego brzeg cienia
   słońca miał "schodek" na każdej granicy klastra na ekranie (co 80 px i na granicach plastrów głębokości). Inaczej zostają sąsiedzi na płaszczyźnie piksela
   (cień tła nie rozlewa się na obiekt przed nim) i dla do 4 świateł z różnymi bitami zapis `rtEncodeSoft` (część
   całkowita = numer światła + 1, ułamek = widoczność). Dalsze światła półcienia piksela dostają jego ostry bit.
   Grupa zapisuje też znacznik kafelka "jest tu półcień" (obraz 1/8 rozdzielczości) i promień rozmycia piksela:
   szerokość półcienia jak w PCSS (miękkie mapy cieni) - podobne trójkąty, `2R x dOcc / (D - dOcc)` dla kuli
   o promieniu R w odległości D (słońce: `2 x dOcc x tan(promień kątowy)`), podzielona przez cos kąta padania
   i rozmiar piksela w świecie (`2 x głębokość / (proj[1][1] x wysokość ekranu)`); `dOcc` - średnia odległość
   przeszkody tego światła u sąsiadów okna (`penumbraPixels`, `blurRadiusFor`). Promień = 1/3 szerokości, 1-3 px.
3. `mainShadowBlur` (`rt/rt_shadow_blur.slang`, "RT: rozmycie półcienia") - 16 poziomów okna 4 x 4 to ziarno na szerokim półcieniu (cień daleko
   od rzucającego - wazon na ścianie w 07 wyglądał na poszarpany), więc półcień jest rozmywany namiotem o promieniu
   piksela z kroku 2 (1 px przy styku - cień zostaje ostry, 3 px = 7 x 7 na szerokim półcieniu): kafelek 14 x 14 do
   pamięci grupy, rozmycie poziome do pamięci grupy (promień wpisu), pionowe do wyniku (promień piksela). Tylko
   sąsiedzi na płaszczyźnie piksela i z tego samego klastra (dla świateł kierunkowych - z dowolnego); sąsiad bez półcienia dla danego światła daje swój ostry bit, więc półcień
   przechodzi płynnie w pełny cień. Grupy bez znacznika kafelka zapisują 0 bez wczytywania czegokolwiek.
4. Deferred - `rtShadowValue` (`rt_lighting.slang`): numer światła w jednym z 4 kanałów - widoczność, inaczej bit piksela.
Wynik: gładki półcień z jednego promienia na piksel, bez historii - nic nie smuży przy ruchu świateł i kamery ani nie
miga (wzór próbek jest stały w czasie). Uśrednianie w samym deferred (16 masek sąsiadów) kosztowało tam 0,15-0,22 ms
także poza półcieniem (większy shader oświetlenia), stąd przebiegi compute. Rozmycie - próby: 7 x 7 w jednym kroku
0,25 ms (przepustowość pamięci grupy), dwa przebiegi 1D przez obraz podobnie (odczyty pamięci), rozdzielnie w pamięci
grupy: 5 x 5 0,16 ms, ale na brzegu zostawało drobne ziarno; 7 x 7 kilka setnych ms więcej, ale rozmywało też cień
przy styku - stąd promień wg szerokości półcienia (koszt jak stałe 7 x 7; promień do 5 px - kafelek 18 x 18 - dawał
prawie ten sam obraz za +0,3 ms). Dodatkowe promienie
pikseli półcienia (8 na światło, do innych kawałków tarczy) wygładzały brzeg podobnie jak 7 x 7, ale kosztowały
+0,7 ms klatki w 15 i +1,5 ms w 08 - odrzucone. Koszt miękkich względem ostrych (cała klatka GPU, RTX 3060 Ti,
1440 x 900 / 1280 x 800): 07 +0,33 ms, 15 (122 światła) +0,44 ms, 08 z lasem +0,60 ms (las to półcień prawie
wszędzie). Dalsza oszczędność możliwa: połączenie kroków 2 i 3 w jeden przebieg (maski wczytane raz). Zrzuty
z 07 do porównań: `SHADOWS_CAM=x,y,z,celX,celY,celZ` + `SHADOWS_TIME=2` (światła zatrzymane) + `SHADOWS_RENDER_DEBUG=1`
(panel wyłącza obracanie kamery myszą).

**Oświetlenie RT** (globalne oświetlenie, jedno odbicie; połowa rozdzielczości):
Trafiona powierzchnia oświetlona jest słońcem (drugi promień) i jednym światłem lokalnym: `localLightAt`
(`rt_common.slang`) przechodzi listę świateł - klastra punktu, gdy leży w kadrze (`insideClusterGrid`; pełna lista
klastra), inaczej wszystkie lokalne - i losuje jedno z szansą proporcjonalną do jego wkładu bez cienia
(ważone losowanie rezerwuarem), puszcza do niego promień cienia i dzieli wynik przez szansę wyboru - średnia
w czasie daje sumę wszystkich świateł. Świecące materiały (emisja) oświetlają otoczenie tą samą drogą.

1. `rt_gi.slang` `mainTrace` - jeden promień na piksel w losowym kierunku (rozkład cosinusowy). Pudło - niebo;
   trafienie - barwa powierzchni (materiał x kolor wierzchołków x tekstura z mipa 4; teren - pierwsza warstwa),
   jej normalna, świecenie i drugi promień: czy słońce ją widzi.
2. `rt_gi_denoise.slang` `mainShade` - światło z kierunku promienia: niebo `ambientLight(kierunek)` albo
   `barwa x (słońce x cos / pi + niebo x 0,5) + świecenie`. 0,5 (`hitSkyScale`) to zgrubne "punkt trafienia widzi
   połowę nieba" - jedno odbicie nie wie, ile nieba widzi trafiona powierzchnia; `ENGINE_RT_HIT_SKY=<0..1>` - strojenie.
3. `mainTemporal` - średnia w czasie (reprojekcja macierzą poprzedniej klatki; inna głębokość/normalna = od nowa,
   do 32 klatek). BEZ przycinania historii do zakresu sąsiadów: przy jednym promieniu na piksel małe świecące
   rzeczy (neon) trafia w danej klatce mało który promień, zakres sąsiadów jest zwykle prawie zerowy i przycinanie
   (próbowane: średnia +- 2 odchylenia z okna 5 x 5) gasiło ich poświatę. Ceną jest opóźnienie przy nagłej zmianie
   światła (do 32 klatek).
4. `mainFilter` x 4 - rozmycie à-trous (odstępy 1, 2, 4, 8) z wagami głębokości i normalnej. To najdroższa część
   oświetlenia RT (więcej niż same promienie), bo czyta najwięcej pamięci. Dwie rzeczy, które ją skracają: próbki
   w rombie (13) zamiast w kwadracie 5 x 5 (25) - pominięte rogi mają razem 14% wagi - i obraz geometrii
   w RGBA16F zamiast RGBA32F. Całe oświetlenie RT w 16_sky_ocean: 0,56 -> 0,34 ms, obraz bez widocznej różnicy.

Kierunki promieni idą z ciągu R2 (niskiej rozbieżności) z przesunięciem na piksel: kolejne klatki pokrywają
półsferę równomiernie, więc średnia w czasie zbiega się szybciej niż przy losowaniu (białym szumie).

**Odbicia RT** (`rt/rt_reflect.slang` + `rt_reflect_denoise.slang`, połowa rozdzielczości): bez RT gładka powierzchnia
odbija mapę nieba (IBL) - posadzka w pokoju pokazuje niebo zamiast ścian. Z każdego piksela o chropowatości do 0,7
leci promień w kierunku odbicia, rozrzucony wg rozkładu mikrościanek GGX widocznych z kierunku kamery (VNDF, Heitz
2018; przy chropowatości 0 - dokładne lustro). Zwykłe losowanie mikrościanek przy patrzeniu pod kątem często dawało
odbicie pod powierzchnię, zastępowane lustrem - rozjaśniało brzegi.
Trafiona powierzchnia jest cieniowana jak w oświetleniu RT (słońce z promieniem cienia, jedno światło lokalne, niebo,
świecenie - `traceRadiance` w `rt_radiance_common.slang`), pudło daje mapę nieba. Teren ma kolor wszystkich swoich warstw
i dokładne przecięcie z mapą wysokości (`terrainCrossing`). Te same promienie uzupełniają odbicia w wodzie (doc/21). Odbicie przesuwa się po powierzchni razem
z kamerą, więc średnia w czasie jest krótka (lustro 4 klatki, chropowate do 24) i przycinana do zakresu bieżących
wartości sąsiadów (bez smug). Rozmycie 2 x 5 x 5 rośnie z chropowatością. Wynik "przemnożony przez wagę" (waga
gaśnie między chropowatością 0,6 a 0,7) - deferred dzieli przez nią po filtrowaniu dwuliniowym i miesza z IBL
w `environmentSpecular`. Gdy w kadrze nie ma ani jednej powierzchni z promieniem (sam teren, matowe ściany), odszumianie
nie biegnie: przebieg promieni wpisuje do bufora `reflectDispatch_` liczbę grup następnych kroków
(`vkCmdDispatchIndirect`), a zero grup to brak pracy - 0,12 -> 0,05 ms. Lakier (clearcoat) zostaje przy IBL - promień liczony jest dla chropowatości podłoża.

Wynik zastępuje w `shadeSurface` światło otoczenia `ambientLight(N) x GTAO` (`s.rtIrradiance`) - GTAO nie jest
wtedy liczone (promienie widzą też to, co poza ekranem).

**Teren w BVH**: BVH ma siatkę CPU terenu, a ekran - teren teselowany z mapy wysokości (siatka CPU jest wtedy
o poziom rzadsza i jej duże trójkąty wystają nad powierzchnię - zbocze zacieniało samo siebie). Teren jest w TLAS
jako "nie pełny" i o trafieniu decyduje shader (`acceptCandidate`): teselowany - punkt musi leżeć pod prawdziwą
powierzchnią (`terrainHeightAt`, ta sama funkcja co ekran i mapy cieni), bez teselacji - pomijane są trafienia bliżej
niż `1 + 0,01 x odległość` od piksela (początku promienia - tam siatka BVH różni się od narysowanej; dalsze
trafienia są na tej samej siatce, którą widać). Obiekty z dziurami z alfy (`alphaTested`: siatki dwustronne,
przezroczyste i z teksturą koloru z przezroczystymi tekselami - `uploadTexture` sprawdza alfę przy wczytaniu) - test
alfy tekstury, jak w G-Bufferze; ta sama reguła wybiera próg alfy w mapach cieni.

Koszt (RTX 3060 Ti, 1440 x 900): 08_game, widok z lasem i 100 postaciami - BVH 0,72 ms, cienie RT 0,33 ms,
oświetlenie RT 0,72 ms (klatka GPU 3,1 -> 4,8 ms; mapy cieni dalej liczone dla obiektów forward);
15_lights_materials (122 światła) - BVH 0,11 ms, cienie RT 0,45 ms, oświetlenie RT 0,53 ms.

---

## 12b. Koszt na słabszej karcie (Intel UHD Gen9)

Pomiary na zintegrowanym układzie pokazały kilka rzeczy, których na dużej karcie nie widać:

* **Szerokość wykonania shadera.** Intel kompiluje shader pikseli dla 8 albo 16 pikseli naraz. Gdy brakuje rejestrów,
  zostaje przy 8 (ten sam kod liczył się wtedy ok. 1/3 dłużej), a najgorsze shadery zrzucają rejestry do pamięci. Pomaga usunięcie kodu rzadkich trybów
  (`shared/frame/shader_variant.slang`: stałe specjalizacji, `GraphicsPipelineBuilder::fragmentConstant`) - zwykły `if` od UBO
  zostawia ten kod w rejestrach. Potok pełny jest wybierany tylko dla podglądów F6, RT i trybu bez świateł
  (`rareLightingActive`), osobno w deferred i w potokach materiałów (szkło). Drugi wariant materiału powstaje w tle zaraz po
  pierwszym (`MaterialCompiler::getOrCreatePipeline`) - inaczej pierwsze włączenie podglądu zatrzymywało obraz na sekundy. Podgląd kompilacji:
  `INTEL_DEBUG=fs,cs MESA_SHADER_CACHE_DISABLE=true ENGINE_PIPELINE_CACHE=0`.
* **Kolejność obliczeń.** O rejestrach decyduje to, ile liczb żyje naraz w najgorszym miejscu, więc oświetlenie i woda są
  ułożone tak: najpierw cienie (`shadowsForLighting` w `sun_shadow.slang` - filtr mapy cieni jest najbardziej pamięciożerny,
  a potrzebuje samego położenia i normalnej), potem materiał, a każdy policzony składnik światła trafia od razu do jednej sumy.
  Cztery cienie lamp jadą przez pętlę spakowane w jednym `uint` (`shadowOfLamp`). Pętla po miejscach atlasu ma `[loop]` -
  sterownik sam ją rozwijał, w cztery kopie filtra. Odczyt `float4` z tekstury albo bufora zajmuje komplet rejestrów, dopóki żyje
  choć jedna jego składowa, więc `unpackDirectLight` czyta pola światła dopiero wtedy, gdy są potrzebne.
  Tak samo rozwinięte cztery próbki nieba na gładkiej tafli (`skyReflection`) trzymały cztery odczyty naraz - też `[loop]`.
  Wartość potrzebną przed drogim fragmentem i po nim czasem lepiej policzyć dwa razy (`backgroundUV` w `ocean.slang`).
  Sprawdzenie: `INTEL_SIMD_DEBUG=fs16` obok `INTEL_DEBUG=fs` - w logu ma być `SIMD16 ... 0:0 spills:fills`.
* **Co nie pomogło.** Test stożka reflektora przed czytaniem jego mapy cieni: mapa i tak obejmuje tylko kwadrat opisany na
  stożku, a punkty poza nią nie robią żadnej próbki. 4 próbki zamiast 9 w cieniach lamp: różnica poniżej szumu pomiaru
  (15_lights_materials, 07_shadows, 16_sky_ocean nocą), a półcienie są gorsze.
* **Tekstury zastępcze 1x1.** Pierwsze cztery numery bindless to biała, płaska normalna, ORM i czarna; `sampleOrSolid`
  (`shared/frame/bindless.slang`) zwraca ich wartość bez odczytu.
* **Praca tylko tam, gdzie ją widać.** `IRenderFeature::beforeLighting` woła dodatki po G-Bufferze, a
  `Renderer::bindGBufferDepth` daje im jego głębokość: niebo liczy się w połowie rozdzielczości i tylko w pustych
  pikselach (karta bez VRS; tarcza słońca i gwiazdy zawsze w pełnej - `fragmentUpscale`, a alfa małego obrazu mówi, ile ich
  światła przepuszczają chmury), a mgła wolumetryczna do najdalszego widocznego punktu.
  `Renderer::visibleSceneBounds` (w shaderach `sceneMin*`/`sceneMax*`) to pudełko obiektów w kadrze: chmury przed terenem nie
  są rysowane, gdy wszystko leży pod nimi, a promień odbicia w wodzie kończy się na granicy sceny. Przezroczystych obiektów
  w pudełku nie ma - nie zapisują głębokości, więc te efekty i tak ich nie widzą. Koszt: 0,11 ms przy lesie na całym terenie.
* **Gather a sampler.** `Gather` nie filtruje, ale przy samplerze LINEAR Vulkan i tak wymaga od formatu obsługi filtrowania
  liniowego (dla 32-bitowych nie każda karta ją ma). GTAO i kafle głębokości biorą więc sampler NEAREST, a `bindGBufferDepth`,
  czytany wspólnym samplerem liniowym, najpierw pyta kartę i bez obsługi zwraca `kNoGBufferDepth`.
* **Pamięć zamiast rachunków.** GTAO z o połowę mniejszą liczbą instrukcji liczyło się tak samo długo - dopiero mała
  jednokanałowa kopia głębokości (`mainHalfDepth`) dała 2,2 -> 1,7 ms.
* **Zegar karty.** Układ zmienia zegar w trakcie pomiaru (tu 730-1150 MHz) - czasy porównywać po przeliczeniu na ten sam
  zegar (`/sys/class/drm/card*/gt/gt0/rps_act_freq_mhz`).

---

## 13. Pułapki

* **Nie dodawaj świateł ponad `kMaxLights = 256`** — nadmiar jest pomijany (ostrzeżenie raz w logu),
  a w jednym klastrze mieści się 63 światła lokalne.
* **`?:` w HLSL liczy obie gałęzie** — odczyt bufora z indeksem, który ma sens tylko w jednej z nich
  (`lightIndexIn`), wychodzi poza bufor i może zawiesić kartę. Tylko `if`.
* **`depthClamp` tylko dla kaskad słońca** — w perspektywie psuje obcinanie.
* **Głębokość w G-Bufferze (cel 3) musi być 32-bitowa** — pozycja z 16 bitów daje shadow acne.
* **Cienie terenu muszą używać tej samej teselacji i wysokości** co ekran
  (`shared/object/terrain_height.slang`), inaczej pojawią się „cienie znikąd”.
* **Nie kopiuj oświetlenia do shaderów** — wszystko idzie przez
  `shared/lighting/surface_lighting.slang`.
* **Zmiana formatu załącznika** wymaga zmiany `gbufferAttachmentFormat`,
  potoku G-Buffera i shaderów — trzymaj to w jednym miejscu.
