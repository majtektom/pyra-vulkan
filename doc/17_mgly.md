# Mgła: odległościowa, wolumetryczna i mgła wojny

Silnik ma **trzy niezależne efekty**, które często myli się ze sobą:

| Efekt | Plik | Zastosowanie |
|---|---|---|
| mgła odległościowa | `shared/lighting/surface_lighting.slang` (`applyAtmosphere`) | atmosfera, głębia sceny |
| mgła wolumetryczna | `feature/fog/volumetric_fog_renderer.*` | promienie słońca, mgła w dolinach |
| mgła wojny | `fog_of_war.cpp`, `shared/lighting/fog_of_war.slang` | ukrywanie nieodkrytego terenu w RTS |

Można ich używać razem — działają w różnych miejscach potoku.

---

## 1. Mgła odległościowa

Ustawiana na `Engine`/`Renderer`:

```cpp
engine.getRenderer()->setFogEnabled(true);
engine.setFogColor(0.7f, 0.8f, 0.9f);
engine.getRenderer()->setFogStart(150.0f);
engine.getRenderer()->setFogEnd(3500.0f);
```

W shaderze:

```slang
float dist = distance(cameraPos.xyz, worldPos);
float fogFactor = saturate((fogEnd - dist) / (fogEnd - fogStart));
color = lerp(fogColor.rgb, color, fogFactor);
```

* `fogStart` — od tej odległości mgła zaczyna się pojawiać,
* `fogEnd` — tu pochłania scenę całkowicie,
* `fogDensity` (pole UBO) nie wpływa na tę prostą mgłę — gęstość mgły
  wolumetrycznej ustawia `VolumetricFogRenderer::setFogDensity` (mapa:
  `fog.volumetricDensity`).

Zaleta: bardzo tanie. Wada: nie rozprasza światła, nie ma „smug” słońca.
Do tego służy mgła wolumetryczna.

---

## 2. Mgła wolumetryczna (froxele)

`VolumetricFogRenderer` liczy rozproszenie światła w **froxelach** — małych
komórkach 3D w przestrzeni kamery (`160 × 90 × 64`; na niższej jakości grafiki `106 × 60` albo `80 × 45`), a potem kompozytuje wynik na
ekranie.

```plantuml
@startuml
title VolumetricFogRenderer
start
:compute shader (fog_volume.comp, przed oświetleniem)\nliczy gęstość i światło w froxelach;
note right
  wysokość nad poziomem morza
  lokalne wolumeny (doliny)
  kierunek słońca
  mapa cieni słońca (promienie)
  światła lokalne z klastrów (lampy)
end note
:tekstura 3D z rozproszeniem;
:composite (fog_composite)\npróbkuje froxele na pikselu ekranu;
:blend na kolor sceny;
stop
@enduml
```

Obraz 3D froxeli powstaje przez `VulkanImage::create3D`, a widok przez
`createView(..., VK_IMAGE_VIEW_TYPE_3D)`; sampler jest RAII (`VulkanSampler`).
Deskryptory compute (storage image + bufor wolumenów) są podawane push
descriptorem (`VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT`,
`vk::pushDescriptorSet`) — bez osobnego `VkDescriptorSet`. Composite ma push
constants 16 B: `sceneDepthIdx`, `fogRadius`, `waterLevel`, `hasWater`.

### Konfiguracja

```cpp
auto fog = std::make_shared<VolumetricFogRenderer>();
fog->configure("bin/shaders/fog");
fog->setEnabled(true);
fog->setFogDensity(0.002f);
fog->setHeightFalloff(0.004f);
fog->setSeaLevel(0.0f);
fog->setFogRadius(1500.0f);
fog->setFogColor({0.575f, 0.68f, 0.88f});
fog->setSunDirection({0.32f, -0.77f, 0.56f});
fog->setWaterLevel(20.0f);   // gdy scena ma ocean/taflę

engine.getRenderer()->addFeature(fog);
```

### Promienie słońca (cień w mgle)

Compute mgły biegnie **po cieniach i G-Bufferze, przed oświetleniem** (`IRenderFeature::beforeLighting`), bo
każdy froxel sprawdza mapę cieni słońca: kaskada wg odległości wzdłuż osi widoku
(jak `shadow_pcf.slang`), jedna próbka porównująca, punkt przesunięty wewnątrz
plasterka szumem (bez schodków co plasterek). Rozproszone światło =
`0,15` (niebo, zawsze) `+ 0,85 * max(0, V·L) * oświetlenie` - mgła w cieniu gór i
drzew dostaje tylko światło nieba, oświetlona także słońce. Patrząc pod słońce
widać jasne smugi między cieniami ("god rays"), dolina w cieniu wzgórza ma
ciemniejszą mgłę. Zestaw 0 compute to dane klatki (`globals.slang`: UBO ze
światłami i kaskadami, `globalShadowMap`), zestaw 1 - wolumen i lokalne wolumeny
(push descriptors). Koszt 08_game: +0,025 ms GPU. `setSunShadows(false)` albo
`ENGINE_FOG_SHADOWS=0` - jak dawniej (porównania). Rozdzielczość froxeli
(160 x 90) daje miękkie smugi - ostre promienie przez pojedyncze liście wymagałyby
gęstszej siatki albo marszu promieni w pełnej rozdzielczości.

Jeden wątek liczy całą kolumnę (jeden promień): idzie od kamery w dal i zapisuje po drodze sumę narastającą. Gdyby każdy
plasterek liczył sumę od początku, ta sama praca powtarzałaby się średnio 32 razy.

### Tylko do najdalszego widocznego punktu

Mgła za górą i tak jest zasłonięta. Dlatego przed objętością idą dwa małe kroki compute: `mainColumnDepth` bierze z
G-Buffera najdalszy piksel każdej kolumny, a `mainColumnSpread` największą z tych wartości w sąsiedztwie 3 x 3 (composite
czyta objętość z filtrem, więc sięga też do sąsiednich kolumn). Kolumna kończy się na tej głębokości; niebo - pełny zasięg.

Liczba plasterków to stała `kFroxelSlices = 64` w shaderze, a nie wynik `GetDimensions` na obrazie 3D: na Intelu Gen9
(Mesa ANV) zapytanie zwróciło w tym shaderze ponad 2000 plasterków i pętla zawiesiła kartę. Szerokość i wysokość siatki
shader bierze z obrazu 2D głębokości kolumn.

### Plastry gęściej przy kamerze

Plaster `z` (z 64) leży w odległości `t^2 * fogRadius`, gdzie `t = (z + 0,5) / 64` - przy zasięgu 1500
pierwszy plaster ma 0,4 m, na 20 m plaster ma ok. 5 m, na 1000 m ok. 38 m (dawniej wszędzie 23 m).
`fog_composite.slang` liczy odwrotnie: `t = sqrt(odległość / fogRadius)`. Zmiana rozkładu = oba pliki naraz.

### Lampy w mgle

Froxel dodaje też światło lamp, ognisk i pochodni (`localLightsInFog`): bierze listę świateł swojego klastra
(te same klastry co oświetlenie powierzchni, [09](09_render_potoki.md#światła-w-klastrach)), jasność z
`unpackDirectLight` (tłumienie, stożek reflektora) i rozpraszanie równe we wszystkie strony (1/4pi), bez cieni -
łuna świeci kulą także za ścianą. Fizycznie (siła 1) w rzadkiej mgle prawie jej nie widać, więc gra podaje
mnożnik: `JsonMap::setVolumetricFogLightGlow(12)` (11_rpg), mapa JSON `fog.lightGlow`, `ENGINE_FOG_LIGHTS=<siła>`
(0 wyłącza, wygrywa z grą). Koszt w nocnej wiosce 11_rpg (12 świateł): ok. 0,015 ms GPU.

`setSunDirection` ma sens, gdy jest słońce (kierunkowe światło). `Engine` robi to
automatycznie w `renderFrame`, jeśli mgła jest dodana.

`setWaterLevel` ustawia taflę wody dla composite: promień mgły kończy się na
wodzie, ale głębia dna zostaje nietknięta (potrzebna oceanowi). Mapa JSON robi to
automatycznie: przy `ocean.enabled` przekazuje `ocean.waterLevel`.

Mapa JSON (`loadMapVolumetricFog`):

* `fog.volumetric` (domyślnie `true`) wybiera mgłę wolumetryczną zamiast liniowej,
* gdy wolumetryczna jest włączona, `loadMapVolumetricFog` woła `setFogEnabled(false)`
  — liniowa mgła atmosfery nie nakłada się na wolumetryczną,
* gęstość bierze z `volumetricDensity`, zasięg z `radius`, wysokość z `seaLevel`,
  lokalne wolumeny z tablicy `volumes`.

### Lokalne wolumeny

```cpp
std::vector<LocalFogVolume> doliny;
LocalFogVolume v;
v.center = {x, y + 18, z};
v.halfExtents = {200, 42, 200};
v.density = 0.005f;
v.edgeFade = 0.4f;
doliny.push_back(v);
fog->setLocalVolumes(doliny);
```

* maks. `kMaxLocalVolumes = 32`,
* gęstość ujemna jest przycinana do 0, wymiary do dodatnich, `edgeFade` do [0,1],
* miękkie przejście na krawędziach (`edgeFade`).

Dane wolumenów są w buforach per klatka
(`std::array<std::unique_ptr<VulkanBuffer>, kFramesInFlight>`) i mają wersje:
`setLocalVolumes` zwiększa `localVolumesVersion_`, a `preRender` dogrywa bufor
klatki, gdy `localVolumesUploaded_[frame]` jest starsze. Dzięki temu zapis nie
wymaga czekania na GPU (`vkDeviceWaitIdle`).

Przykład `06_terrain` szuka najniższych punktów terenu i tworzy w nich 3 wolumeny
mgły — daje to efekt mgły w dolinach.

### Kiedy włączać

Mgła wolumetryczna to **compute + pełnoekranowy composite** — najdroższy efekt
atmosferyczny. Włączaj, gdy scena na tym zyskuje (duże widoki, wschód słońca).
Do zwykłej gry często wystarczy mgła odległościowa.

---

## 3. Mgła wojny (fog of war)

### Model

Kwadratowa tekstura `R8` `256×256` nad prostokątem mapy
`[originX, originX + size] × [originZ, originZ + size]`.
Wartość komórki:

| Wartość | Znaczenie |
|---|---|
| 0 | nieodkryte — prawie czarne |
| 128 | odkryte, ale nie widziane teraz — przyciemnione i wyszarzone |
| 255 | widoczne |

Między komórkami jest płynna interpolacja. Efekt działa w **deferred**, więc
obejmuje teren, roślinność i budynki (a nie np. tylko teren).

### Użycie

```cpp
engine.getRenderer()->setFogOfWar(true, originX, originZ, worldSize, /*exploredBrightness*/ 0.45f);
engine.getRenderer()->updateFogOfWar(visibility);   // 256*256 bajtów
```

Aktualizuj `visibility` tylko, gdy się zmieni. Renderer trzyma **osobną kopię
obrazu na każdą klatkę w locie** i wgrywa dane przez hostImageCopy po osiągnięciu wartości timeline tej
klatki — bez wyścigu z GPU.

### Jak liczyć widoczność

W `10_settlers`:

* każda jednostka/budynek ma zasięg wzroku,
* komórki w zasięgu = 255,
* odkryte wcześniej, ale poza zasięgiem = 128,
* reszta = 0,
* widoczność pochodzi z kół na siatce — obecna implementacja nie sprawdza
  zasłaniania przez wzgórza ani budynki.

AI używa własnej mapy odkrytego terenu przez `AiPlanner::knows`.
Liczniki obserwatorów, aktualizacja przyrostowa, prostokąt zmian i ograniczenia:
[28_settlers_algorytmy.md](28_settlers_algorytmy.md).

### Shader

`shared/lighting/fog_of_war.slang`:

* `fogOfWarUv(worldPos, origin, size)`,
* `fogOfWarVisibility(tex, sampler, uv)` — zwraca 0 poza zakresem UV [0,1],
  wewnątrz próbkuje przekazanym samplerem,
* `applyFogOfWar(color, vis, exploredBrightness)` — mieszanie koloru.

Ważne: sampler bindless powtarza teksturę — bez sprawdzenia zakresu UV odkryte
miejsca pojawiałyby się drugi raz poza mapą. `fogOfWar.slang` pilnuje zakresu.

---

## 4. Kolejność w potoku

```text
G-Buffer -> deferred (shadeSurface + applyAtmosphere: mgła odległości + fow)
         -> kopia sceny (jeśli ocean)
         -> przezroczyste/ocean (forward: te same funkcje)
         -> mgła wolumetryczna (composite na kolor)
         -> GUI/tekst
```

`applyAtmosphere` jest wspólne dla deferred i forward, więc mgła odległościowa
i mgła wojny działają spójnie na wszystkich powierzchniach.

---

## 5. Pułapki

* **Mylenie `fogDensity` z mgłą odległościową** — prosta mgła używa `start/end`;
  gęstość mgły wolumetrycznej ustawia `VolumetricFogRenderer::setFogDensity`
  (w mapie `volumetricDensity`), a nie `Renderer::setFogDensity`.
* **Mgła wojny bez `fogOfWar.slang`** — ręczne liczenie UV bez clampowania daje
  „drugą mapę” poza obszarem.
* **Aktualizacja fow co klatkę** — niepotrzebne kopie; rób to przy zmianie.
* **Mgła wolumetryczna bez słońca** — efekt będzie płaski; ustaw `sunDirection`.
* **Zbyt duże lokalne wolumeny** — koszt compute rośnie; trzymaj się kilku
  dobrze dobranych obszarów.
* **Mgła wolumetryczna + przezroczyste** — composite jest po przezroczystych;
  bardzo bliskie obiekty mogą wyglądać „za mgłą”. To kompromis kolejności.
