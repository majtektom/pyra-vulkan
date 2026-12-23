# Znane ograniczenia i plan rozwoju

Ten dokument zbiera to, co użytkownik silnika powinien wiedzieć: **obecne
ograniczenia** (i obejścia) oraz **kierunki rozwoju**. Nie jest to pełna lista
zadań — techniczny backlog znajduje się w [../TODO.md](../TODO.md), a historia
wykonanych prac w [../changelog.md](../changelog.md).

---

## 1. Ograniczenia renderowania

### Mipmapy skompresowanych tekstur

`vkCmdBlitImage` nie obsługuje formatów blokowych (DXT/BC). DDS/KTX2 **z gotowymi
mipmapami** działają dobrze. Skompresowany DDS bez mipmap loader dekoduje do
RGBA8, więc GPU może wygenerować pełny łańcuch. Jeśli skompresowana tekstura BC
trafi do renderera bez mipmap (np. KTX2 z `generateMipmaps = false`), zostaje na
poziomie 0 z ostrzeżeniem w logu i może migotać w oddali.

**Obejście:** używaj DDS/KTX2 z mipmapami albo nieskompresowanych tekstur, dla
których `vk::generateMipmaps` działa.

### Limit tekstur bindless

Tablica bindless ma `kBindlessTextureCount = 1024` slotów (`kMaxBindlessTextures`
to alias w `renderer_impl.h`). Przekroczenie limitu zgłasza wyjątek z nazwą
tekstury. Indeksy nadal nie są zwalniane po usunięciu tekstury, więc licznik
rośnie przez cały czas życia procesu.

**Obejście:** trzymaj liczbę unikalnych tekstur poniżej 1024; łącz klatki
animacji w atlasy.

### Mgła: wybór jednej warstwy

Mapa włącza jedną mgłę: `"fog": {"enabled": true}` domyślnie tworzy mgłę
wolumetryczną, a `"volumetric": false` zostawia liniową. Obie naraz się nie
nakładają. W Osadnikach mgła wolumetryczna jest wyłączona na stałe, a mgła
liniowa ma przełącznik w ustawieniach grafiki (niezależny od mgły wojny).

**Obejście:** nie włączaj obu warstw w tej samej scenie; w razie potrzeby
zmniejsz `density`/`fogEnd`.

### Ocean a głębia

Ocean nie zapisuje głębi, więc mgła nad wodą liczy się do dna/nieba i bywa
zbyt gęsta. To ograniczenie kolejności przebiegów (ocean jest przezroczysty).

**Obejście:** mniejsza gęstość mgły nad wodą lub lokalne wolumeny.

### Cienie świateł punktowych

Światła lokalne dostają jedną perspektywę 120° w dół (atlas 2×2). To nie jest
pełny cień we wszystkich kierunkach.

**Obejście:** ważne cienie rób światłem kierunkowym/reflektorem; punktowe
traktuj jako efekt świetlny.

### Push constants

Push constants obiektu (`ObjectPushConstants`) mają 80 B: macierz, numer
rekordu materiału, instancing i przejście LOD. Parametry materiału leżą w
buforze materiałów klatki (`GpuMaterialData`, binding 5) - jeden rekord na
każdy różny materiał w klatce. Vulkan **1.4**, którego wymaga ten silnik, gwarantuje minimum 256 B
`maxPushConstantsSize`. Dawne minimum 128 B dotyczy wersji 1.0–1.3;
nie jest obecnym ograniczeniem zgodnego urządzenia 1.4.
[Wymagania wersji Vulkan według Khronos](https://docs.vulkan.org/guide/latest/versions.html).

Nowe parametry materiału nie są już ograniczone rozmiarem push constants -
dopisuje się je do rekordu w buforze (C++ i `shared/material/material_data.slang`).
Limit bufora: 8192 różne materiały w klatce (`kMaxMaterialsPerFrame`).

### Skydome na horyzoncie

Skydome jest wycinkiem kuli — w oddali może być widać ciemną krawędź.

**Obejście:** zwiększ `domeScale`, użyj skyboxa albo chmur przy horyzoncie.

### Nagrywanie komend na jednym wątku

Wszystkie przebiegi są nagrywane w wątku głównym. Przy bardzo dużej liczbie
obiektów CPU może być wąskim gardłem.

**Obejście:** mniej draw calli (instancing, łączenie siatek), `ENGINE_PROFILE=1`.

### Brak frustum cullingu siatek

Frustum culling jest tylko dla terenu. Wszystkie `RenderPacket` trafiają do
przebiegów (poza `shadowOnly`).

**Obejście:** dziel scenę na grupy i usuwaj niewidoczne encje samodzielnie.

### Roślinność bez instancingu

Jedna roślina = jedna encja = osobny draw call (plus kaskady cieni). Przy dużych
lasach to kosztowne.

**Obejście:** mniejsza `density`, mniejsze mapy, łączenie siatek.

---

## 2. Ograniczenia danych i logiki

### Precyzja czasu klatki

`FrameClock` (`core/frame_clock.h`) mierzy krok jako `TimeDelta`, czyli
`std::chrono::duration<double, std::milli>` (`core/types.h`). Dzięki typowi
zmiennoprzecinkowemu przy ponad 1000 FPS delta nie zaokrągla się do zera.
`Component::update`, `Entity::update` i `Scene::updateEntities` przyjmują ten
sam typ. `onUpdate` gry nadal dostaje `float` w sekundach, a `World` Osadników
przyjmuje `float dt`.

**Obejście:** przy bardzo wysokim FPS nadal sensowny jest VSync
(`PresentMode::Fifo`) albo `setFrameRateLimit(240)`.

### Mapa JSON i modele szkieletowe

`JsonMap` trzyma **wiele** modeli szkieletowych w `skinnedModels_`
(wektor), więc każdy wpis `gltf_skinned_models` ma własny model i instancje
wskazują właściwy z nich. `JsonMap::clear` usuwa stare features i modele
animowane, ale nie usuwa starych encji ze sceny — ponowne `load` na tej samej
scenie może zostawić poprzednie obiekty.

**Obejście:** używaj osobnej sceny na mapę albo wyczyść encje przed ponownym
`load`.

### Kolejność paczek

Kolejność paczek po scaleniu buforów wątków nie jest deterministyczna. Nie ma
to wpływu na wynik obrazu (poza kolejnością rysowania przezroczystych, którą
i tak sortujemy), ale utrudnia porównywanie zrzutów.

### Ścieżki zasobów

Ścieżki `assets/...` są względne wobec katalogu roboczego. Uruchamianie
z innego katalogu kończy się brakiem plików.

**Obejście:** uruchamiaj z katalogu głównego repo albo z katalogu paczki
(`uruchom.sh` w `10_settlers`).

### Tekstury osadzone w glTF

Osadzone tekstury GLB są dekodowane w pamięci przez SDL3_image
(`decodeImageRgba`) i nie wymagają plików tymczasowych. Duże tekstury są jednak
ładowane w całości jako RGBA8, więc chwilowo zwiększają zużycie RAM.

### Ładowanie tekstur

Każda tekstura to osobny jednorazowy submit (`beginSingleTimeCommands`/
`endSingleTimeCommands`) i oczekiwanie na jego wartość timeline. Obraz i sampler
są tworzone jako `VulkanImage`/`VulkanSampler` (RAII), a dane jadą przez
`VulkanBuffer` (staging). Ładowanie wielu tekstur jest więc wolniejsze, niż
mogłoby być.

**Obejście:** ładuj raz, używaj DDS/KTX2 z mipmapami, unikaj setek małych plików.

### KTX2 wymaga libktx

`.ktx2` jest obsługiwany tylko, gdy przy budowaniu znaleziono libktx
(`KTX::ktx` lub biblioteka systemowa/`third_party`). Bez biblioteki wczytanie
takiego pliku kończy się błędem z podpowiedzią instalacji.

**Obejście:** dołóż libktx i przebuduj silnik albo użyj DDS/BMP/TGA lub obrazu
osadzonego w glTF (PNG/JPG).

### `TerrainPlacementSystem` i wersja heightmapy

`TerrainPlacementComponent` pamięta ostatnią pozycję XZ i wersję heightmapy
(`placedX`, `placedZ`, `placedVersion`, `placed`). System pyta teren o wysokość
tylko po przesunięciu obiektu albo zmianie `heightmapVersion()`, więc statyczne
obiekty nie kosztują zapytania co klatkę. Po zmianie wysokości terenu trzeba
jednak przebudować jego siatkę (`buildMesh`), a nie tylko ustawić heightmapę.

### Ostrzeżenia kompilatora i sanitizery

`-Wall -Wextra` nie jest domyślnie włączone, a CMake nie dodaje ASan/UBSan.
Warto je włączyć ręcznie przy większych zmianach (patrz
[22_budowanie_i_wdrazanie.md](22_budowanie_i_wdrazanie.md)).

### Kompilacja shaderów

Jedynym kompilatorem i językiem jest Slang (`slangc` z `tools/install_slang.sh`) - wszystkie shadery to pliki
`.slang` kompilowane w trybie natywnym, pliki wspólne to moduły (`import shared.frame.globals;`). Format obrazu zapisywanego z compute podajemy atrybutem
`[[vk::image_format("rgba16f")]]` - bez niego Slang też deklaruje `Rgba32f`.

---

## 3. Plan rozwoju

### Rendering

* **Bloom i automatyczna ekspozycja** — HDR (`R16G16B16A16_SFLOAT`) i krzywe
  tonemapowania None/ACES/AgX już są (`renderer_tonemap.cpp`); brakuje
  "świecenia" jasnych miejsc i dopasowania jasności do sceny.
* **Render graph** — automatyczne bariery i kolejność przebiegów; obecnie
  kolejność jest ręczna w `render()`.
* **Chunki roślinności** — rysowania są już łączone w serie instancji, ale każda
  roślina to osobna encja i paczka w ekstrakcji (koszt CPU).
* **Frustum culling siatek** i culling per kaskada cienia.
* **Cienie punktowe** — cube mapy lub dual-paraboloid.
* **Mesh shaders** — culling i generowanie geometrii na GPU.
* **SSBO na dane materiałów** — zamiast push constants przy dużych scenach.

### Architektura

* **Data-oriented ECS** — komponenty w ciągłych tablicach, systemy masowe
  (ewentualnie EnTT).
* **Równoległa aktualizacja ECS** — `Scene::updateEntities` w paczkach na
  `JobSystem`.
* **Wielowątkowe nagrywanie komend** — secondary command buffers.
* **Asynchroniczne ładowanie zasobów** — tekstury i modele w tle, placeholdery.

### Teren

* Przypinanie obiektów do węzłów quadtree (teraz
  `TerrainPlacementComponent` tylko dociąga wysokość).
* Debug rendering — wireframe węzłów quadtree.

### Gra `10_settlers`

* Instancing drzew i jednostek. Słupki granic są już łączone w jedną siatkę
  na frakcję (`rebuildTerritoryMesh`).
* Animacje szkieletowe jednostek gry. Proste chodzenie i machanie przez
  transformacje są już realizowane w `syncVisuals`.
* Cząsteczki: dym z kominów, pożar, kurz przy budowie.
* Rozbudowa statystyk na koniec partii i podglądu zasięgu nowej wieży.
  Kolejki szkolenia i auto-rekrutacja koszar są już zaimplementowane.

Pełne, techniczne zadania z odnośnikami do plików: [../TODO.md](../TODO.md).
