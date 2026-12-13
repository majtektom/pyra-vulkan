# Otoczenie: niebo, ocean, siatka, roślinność

Pliki: `engine/object/skydome_renderer.*`, `skybox_renderer.*`,
`ocean_renderer.*`, `grid_renderer.*`, `vegetation/*`.

Te elementy są `IRenderFeature` albo `ISceneSystem`. Dodaje się je do renderera
lub sceny i działają w określonym etapie klatki.

Bufory wierzchołków/indeksów sub-rendererów to `std::unique_ptr<VulkanBuffer>`
tworzone przez `VulkanBuffer::createDeviceLocal` (RAII, bez ręcznych `VkBuffer`
i `VkDeviceMemory`). `OceanRenderer::recordDrawCommands` dostaje `VkPipeline`
argumentem.

---

## 0. Najważniejsze struktury otoczenia

| Struktura | Co to jest | Rola |
|---|---|---|
| `SkyboxRenderer` | Panorama z tekstur | Sześcian wokół kamery, `BeforeOpaque` |
| `SkydomeRenderer` | Niebo proceduralne | Chmury, słońce, pora dnia |
| `OceanRenderer` | Woda | Fale, odbicia, `AfterTransparent` |
| `GridRenderer` | Siatka pomocnicza | Linie XZ, debug/edytor |
| `VegetationSystem` | Roślinność | Instancje, wiatr, gatunki |
| `VegetationSpecies` | Gatunek rośliny | Siatka, materiał, gęstość, skala |
| `SkyboxConfig`, `SkydomeConfig`, `OceanConfig`, `GridConfig` | Konfiguracje | Parametry sub-rendererów |

Pełny słownik: [00_slownik_pojec.md](00_slownik_pojec.md).

---

## 1. Etapy

```plantuml
@startuml
title Kolejność feature'ów w klatce
start
:BeforeOpaque\nSkybox, Skydome (tło);
:cienie;
:G-Buffer;
:deferred;
:kopia sceny;
:przezroczyste;
:AfterTransparent\nOcean, VolumetricFog;
:Overlay\nGUI, tekst;
stop
@enduml
```

`BeforeOpaque` rysuje tło, zanim pojawi się geometria. `AfterTransparent` widzi
gotowy kolor sceny (ocean) i może go zmodyfikować (mgła).

---

## 2. Skydome — niebo z chmurami

Dynamiczna kopuła nieba z chmurami, słońcem i cyklem dnia.

```cpp
auto skydome = std::make_shared<SkydomeRenderer>();
SkydomeConfig cfg;
cfg.enabled = true;
cfg.domeScale = 1.5f;
cfg.timeOfDay = 10.0f;          // godzina 0..24
cfg.cloudCoverage = 0.4f;
cfg.cloudSpeed0 = 0.3f;
cfg.cloudSpeed1 = 0.15f;
cfg.cloudScale0 = 1200.0f;
cfg.cloudScale1 = 800.0f;
cfg.sunElevation = 50.0f;
cfg.enableSunLight = true;      // skydome dostarcza kierunek/kolor słońca

skydome->configure(cfg, "bin/assets/shaders/skydome", "skydome");
skydome->setEnabled(true);
engine.getRenderer()->addFeature(skydome);

// co klatkę:
skydome->setTime(czasGry);
```

**Koszt na GPU.** Kolor nieba (rozpraszanie w atmosferze, 24 kroki wzdłuż promienia) zależy tylko od kierunku
patrzenia względem słońca, więc `preRender` liczy go raz na klatkę compute do małej tablicy 256 x 128
(`mainSkyLut` w `skydome.slang`, sky-view LUT) - piksel nieba tylko ją odczytuje (`skyColor`). Obraz trafia do tablicy
bindless przez `Renderer::bindFeatureImage`. `ENGINE_SKY_LUT=0` - liczenie wprost (porównania). Najdroższe są chmury
(szum na trzech przekrojach cumulusów + próbka w stronę słońca do cienia własnego): szum komórkowy liczy się tylko
tam, gdzie może zmienić wynik, próbka cienia bierze zniekształcenie dziedziny z punktu piksela, a gwiazdy i plamy
burzy liczą się tylko w nocy / w burzy. Uwaga przy pomiarach: niebo i oświetlenie deferred wykonują się na karcie
częściowo równolegle - czas jednego przebiegu w `[profil GPU]` zawiera kawałek drugiego.

Mimo nazwy nie ma już geometrii kopuły: niebo to jeden trójkąt na cały ekran, a kierunek patrzenia liczy się
dla każdego piksela z macierzy kamery (dawna kopuła była siatką nad kwadratem i w narożnikach nie schodziła
pod horyzont - prześwitywało czarne tło). Pod horyzontem widać przygaszony dalszy ciąg zamglonego horyzontu.
`SkydomeConfig::domeScale` nie ma już znaczenia.

Kolor nieba nie pochodzi z tabeli pór dnia, tylko z **fizyki rozpraszania światła w atmosferze** - tego
samego rachunku, którym 13_space rysuje atmosferę planet (`shared/atmosphere_scatter.slang`). Kamera stoi
na planecie otoczonej powietrzem, a kolor piksela to światło słońca rozproszone po drodze: Rayleigh daje
błękit (niebieski rozprasza się ok. 6x silniej niż czerwony), Mie - jasną poświatę wokół słońca. Świt,
czerwony zachód i ciemnienie po zmierzchu wynikają same z położenia słońca. Gdy niebo ciemnieje,
prześwitują przez nie gwiazdy i droga mleczna z nieba kosmosu (`shared/night_sky.slang`).

**Chmury** leżą na warstwach na stałej wysokości nad poziomem 0 (`cloudHeight`) - kamera może się do nich
zbliżyć, wlecieć między nie albo wznieść ponad nie. Niebo jest tłem sceny, więc chmury między kamerą a
terenem (widziane z góry, przed szczytem wysokiej góry) dorysowuje drugi przebieg `SkydomeClouds`
(dodawany automatycznie przez `SkydomeRenderer`, po scenie): czyta głębokość sceny i rysuje tylko chmury
bliższe niż obiekt. Warstwa jest wycinkiem kuli o mocnej krzywiźnie (promień
ok. 12x wysokości chmur - prawdziwa planeta dałaby prawie płaską płaszczyznę): nad głową chmury są duże, ku
horyzontowi maleją i schodzą w dół jak kopuła nieba. Promień patrzenia przecina warstwę, a szum mówi, ile
w tym miejscu chmury:

* cumulusy (`cloudHeight`, domyślnie 1500 jednostek) - mają grubość: trzy przekroje (spód, środek, mniejszy
  i jaśniejszy wierzch) składane od kamery w górę, więc przy horyzoncie widać pionową budowę kłębu; kształt z `fbm2` ze zniekształconą dziedziną, kłęby
  z gładkiego szumu komórkowego `smoothWorley2`; cień własny z gęstości sprawdzonej w stronę słońca,
  srebrzysty brzeg pod słońce, ciemny spód grubych chmur,
* cirrusy (2,2x wyżej, `cirrus` 0..1) - smugi rozciągnięte wzdłuż wiatru; o zmierzchu świecą najdłużej,
* burza (`storminess` 0..1, domyślnie -1 = sama rośnie z zachmurzeniem od ok. 0,6) - gęstsze chmury, ciemne
  płaty spodu i błyskawice; przyciemnia też słońce i otoczenie (`getStorminess()`).

Kolor słońca na chmurach liczony jest na ich wysokości - o zachodzie chmury świecą pomarańczowo, gdy przy
ziemi jest już szaro.

Parametry powietrza: `SkyAtmosphere` (`object/sky_atmosphere.h`, domyślnie jak na Modrej z 13_space),
`skydome->setAtmosphere(...)`, jasność gwiazd `setStarBrightness(gwiazdy, drogaMleczna)`.

Oświetlenie sceny liczy ten sam model na CPU (`skySunTransmittance`, `skyRadiance`), więc pasuje do
narysowanego nieba: `getSunDirection()`, `getSunColor()` (barwa po przejściu przez powietrze),
`getSunIntensity()`, `getAmbientStrength()`, `getAmbientColor()` (kolor zenitu) i `getHorizonColor()` -
kolor nieba przy horyzoncie, np. na kolor mgły (06_terrain: teren w oddali zlewa się z niebem, w nocy
mgła ciemnieje). Wysokość słońca w tych funkcjach liczy się z jego kierunku.

Do porównań zrzutów: `ENGINE_SKY_HOUR=<godzina>` (stała pora dnia w każdej grze) i
`ENGINE_SKY_CLOUDS=<0..1>` (stałe zachmurzenie), `ENGINE_SKY_STORM=<0..1>` (stała burza).

---

## 3. Skybox — panorama z tekstur

Sześcian otaczający scenę z teksturami (DDS; `.ktx2` przy silniku zbudowanym z
libktx). Tańszy i prostszy niż skydome, ale statyczny.

```cpp
const std::string dir = "assets/skybox/noc";
auto skybox = std::make_shared<SkyboxRenderer>();

SkyboxConfig cfg;
cfg.enabled = true;
cfg.size = 3500.0f;
cfg.verticalOffset = 100.0f;

skybox->configure(cfg, "bin/assets/shaders/skybox");
skybox->setTextureHandles(
    renderer->loadTexture("skybox_fb", dir + "/box_12.dds"),
    renderer->loadTexture("skybox_lr", dir + "/box_34.dds"),
    renderer->loadTexture("skybox_top", dir + "/box_5.dds"));
skybox->setEnabled(true);
skybox->setExposure(0.5f);
renderer->addFeature(skybox);
```

Shader przesuwa skybox o pozycję kamery (kamera zawsze w środku) i wyłącza zapis
głębokości, więc niebo nie zasłania świata.

`skybox` vs `skydome`:

| | Skybox | Skydome |
|---|---|---|
| źródło | tekstury DDS | proceduralne chmury |
| koszt | bardzo mały | większy (szum) |
| pora dnia | statyczna | animowana |
| użycie | tło, menu, sceny statyczne | gry z cyklem dnia |

---

## 4. Ocean

Duża płaszczyzna z falami, odbiciami i załamaniem. Wymaga kopii koloru sceny
(`needsSceneColor() == true`).

```cpp
auto ocean = std::make_shared<OceanRenderer>();
OceanConfig cfg;
cfg.enabled = true;
cfg.waterLevel = 30.0f;
cfg.waveAmplitude = 1.4f;
cfg.waveSpeed = 1.0f;
cfg.waveFrequency = 10.0f;
cfg.foamThreshold = 2.95f;

ocean->configure(cfg, "bin/assets/shaders/ocean", "ocean");
ocean->setEnabled(true);
engine.getRenderer()->addFeature(ocean);

// co klatkę:
ocean->setTime(czasGry);
```

Shader `ocean.slang`:

* fale (suma sinusów),
* odbicia i załamanie z `sceneColor` + głębi,
* piana przy `foamThreshold`,
* przezroczystość przy brzegu.

Ocean jest rysowany po deferred, więc widzi już oświetloną scenę. Kopia koloru
jest wykonywana tylko, gdy ocean jest aktywny.

---

## 5. Grid — siatka pomocnicza

```cpp
auto grid = std::make_shared<GridRenderer>();
GridConfig cfg;
cfg.enabled = true;
cfg.size = 200.0f;
cfg.spacing = 10.0f;
cfg.color = {0.5f, 0.5f, 0.5f};

grid->configure(cfg, "bin/assets/shaders/grid");
grid->setEnabled(true);
renderer->addFeature(grid);
```

Rysowana po obiektach nieprzezroczystych, z testem głębokości. Przydatna
w edytorze/testach, nie w grze.

---

## 6. Roślinność

`VegetationSystem` to `ISceneSystem`, który generuje instancje roślin na terenie.

```cpp
auto veg = std::make_unique<VegetationSystem>(*meshes, *mats, *materialSystem);

VegetationSpecies trawa;
trawa.name = "trawa";
trawa.type = VegetationType::Grass;
trawa.meshName = "trawa_mesh";
trawa.materialHandle = grassMaterial;
trawa.density = 0.8f;
trawa.minScale = 0.8f;
trawa.maxScale = 1.4f;
trawa.slopeMax = 30.0f;
trawa.snapToTerrain = true;
veg->addSpecies(trawa);

veg->generate(*scene, worldSize, centerX, centerZ,
              [terrain](float x, float z) { return terrain->getHeight(x, z); });
scene->addSystem(std::move(veg));
```

Cechy:

* `density`, `minScale/maxScale`, `minHeight/maxHeight`, `slopeMax`,
* `snapToTerrain` — Y z terenu,
* `generate` i `generatePaired` korzystają ze wspólnych `slopeDegrees()` i
  `placeEntity()` (filtr nachylenia i tworzenie encji w jednym miejscu),
* dwa warianty (`generatePaired`) dla mieszanych lasów,
* wiatr: `setWindTime`, `setWindStrength` (shader `vegetation.slang`),
* gotowe siatki: `createGrassBladeMesh`, `createBushMesh`.

Renderowanie: materiał `vegetation` (alpha, dwustronny, bez zapisu głębi),
instancing. Trawa i liście używają `alphaMaskCutoff` — piksele poniżej progu są
odrzucane (bez sortowania).

---

## 7. Typowy zestaw sceny

```cpp
renderer->addFeature(skydome);     // BeforeOpaque
renderer->addFeature(ocean);       // AfterTransparent
renderer->addFeature(volumetricFog); // AfterTransparent
// grid tylko w debug
```

Kolejność dodawania ma znaczenie dla `Overlay` (odwrócona), ale dla
`BeforeOpaque`/`AfterTransparent` liczy się etap, nie kolejność.

---

## 8. Pułapki

* **Ocean bez kopii sceny** — `needsSceneColor` musi być `true`; inaczej dostanie
  śmieci albo nie zadziała.
* **Skybox zasłania scenę** — zapis głębokości musi być wyłączony; builder robi
  to przez `.depth(true, false, LESS_OR_EQUAL)`.
* **Dwa nieba naraz** — skydome i skybox rysują to samo; wybierz jedno.
* **Roślinność na wodzie** — `minHeight` i `slopeMax` filtrują, ale sprawdź
  `waterLevel`.
* **Brak `snapToTerrain`** — rośliny wiszą/toną na zboczach.
* **Mgła wolumetryczna bez słońca** — ustaw `sunDirection`; `Engine` robi to
  automatycznie, jeśli w scenie jest światło kierunkowe.
* **Zbyt gęsta roślinność** — tysiące instancji to dużo draw calli; używaj
  instancingu i ogranicz `density`.
