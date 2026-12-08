# TODO — engine3d

Wewnętrzny backlog zadań technicznych. `[ ]` = do zrobienia. Historia
wykonanych prac jest w [changelog.md](changelog.md), a dokumentacja użytkownika
w [doc/README.md](doc/README.md) (zbiorczo ograniczenia i plan:
[doc/26_ograniczenia_i_plan.md](doc/26_ograniczenia_i_plan.md)).

---

## 1. Błędy i ograniczenia

### Renderowanie i zasoby

- [ ] Mipmapy tekstur DXT/BC przez blit — `vkCmdBlitImage` nie obsługuje
  formatów skompresowanych; sprawdzać `VK_FORMAT_FEATURE_BLIT_DST` /
  `SAMPLED_IMAGE_FILTER_LINEAR` (`engine/render/renderer_textures.cpp`).
- [ ] Odzyskiwanie indeksów bindless — przekroczenie limitu `kBindlessTextureCount`
  (1024) zgłasza wyjątek, ale zwolnione tekstury nie oddają slotów
  (`renderer_textures.cpp`, `renderer_impl.h`).
- [ ] Ocean nie zapisuje głębi — nad wodą mgła liczy się do dna/nieba.
- [ ] Skydome to wycinek kuli — w oddali widać ciemną krawędź na horyzoncie.
- [ ] Ścieżki `bin/assets/...` zależą od katalogu roboczego — dodać ścieżkę
  bazową z `SDL_GetBasePath`.
- [ ] Upload tekstur — jeden command buffer zamiast osobnego submitu na każdą
  teksturę (partia uploadów przez kolejkę transferową).
- [ ] Ostrzeżenia kompilatora — dodać `-Wall -Wextra` w
  `cmake/ProjectSettings.cmake`; w Debug opcjonalnie ASan/UBSan.
- [ ] Shadery HLSL kompiluje `glslangValidator` (gdy brak `dxc`); nie obsługuje
  części atrybutów `[[vk::...]]`. `dxc` jest opcjonalny — doprecyzować
  wymagania w komentarzach/CMake.

### Logika i synchronizacja

- [ ] `loadMap`: ponowne wczytanie mapy na tej samej scenie nie czyści starych
  encji (modele szkieletowe są już trzymane w `currentBrainModels_`).
- [ ] Niedeterministyczna kolejność paczek po scaleniu buforów wątków
  (G-Buffer, cienie) — utrudnia porównywanie zrzutów.

### Cienie

- [ ] Cienie świateł punktowych — teraz jedna perspektywa 120° w dół; potrzebne
  cube mapy lub dual-paraboloid.
- [ ] Culling per kaskada cienia (teraz liczone są wszystkie paczki cieni).

---

## 2. Wydajność

- [ ] Roślinność: jedna encja = jedna paczka w ekstrakcji. Rysowania są już
  łączone automatycznie (serie instancji w G-Bufferze i cieniach, `lodFade` per
  instancja w `GpuInstanceData`): las 08_game 3 420 paczek -> ok. 930 rysowań,
  z czego 531 to węzły terenu (każdy z własnym buforem). Zostaje koszt CPU
  ekstrakcji (0,35-0,4 ms na 11 tys. encji) - "chunk" z listą macierzy jako jedna
  paczka zmniejszyłby go, ale wymaga LOD, przejść i odrzucania per instancja.
- [ ] Frustum culling dla siatek (jest tylko dla terenu).
- [x] Sortowanie paczek G-Buffera po potoku/siatce/materiale - klucz 2 x 64 bity
  + skrót push constants (`materialBatchHash`), `gbuffer.sortowanie` w profilu.
- [ ] Nagrywanie komend z wielu wątków (secondary command buffers, osobna pula
  komend na wątek).
- [ ] Fizyka: równoległe rozwiązywanie niezależnych wysp (kontakty i przeguby
  podzielone po wyspach, rozwiązywane na `JobSystem`). Biblioteka
  `engine3d_physics` jest dziś jednowątkowa i zależy tylko od `core/math.h` —
  trzeba jej podać opcjonalny interfejs puli wątków (domyślnie jeden wątek),
  żeby nie wciągać zależności od silnika do testów bez okna.

---

## 3. Architektura

- [x] HDR i tonemapping — scena w `R16G16B16A16_SFLOAT`, `Renderer::setToneMapping`
  (None/ACES/AgX, `renderer_tonemap.cpp`); domyślnie None (wygląd jak dawniej).
  Zostaje: automatyczna ekspozycja.
- [x] Wyjście HDR na ekran (scRGB/HDR10, `Renderer::setHdrOutput`, opcja w `GameSettingsWindow`).
  Zostaje: suwak jasności bieli/szczytu w ustawieniach, odczyt jasności ekranu z systemu.
- [ ] Render graph — automatyczne bariery i kolejność przebiegów.
- [ ] Push constants → SSBO z indeksem, gdy scena urośnie (materiały, dane
  obiektów).
- [ ] Mesh shaders (task + mesh) — culling i generowanie geometrii na GPU.
- [ ] Data-oriented ECS — komponenty w ciągłych tablicach, logika w systemach
  (ewentualnie EnTT).
- [ ] Równoległa aktualizacja ECS — `Scene::updateEntities` w paczkach na
  `JobSystem`.
- [ ] Asynchroniczne ładowanie zasobów — tekstury i modele w tle, placeholdery.
- [ ] Debug rendering — wireframe węzłów quadtree terenu.

---

## 4. Teren

- [ ] Przypinanie obiektów do węzłów quadtree (teraz
  `TerrainPlacementComponent` tylko dociąga wysokość).
- [ ] Lepsze dopasowanie zasięgu kaskad cieni do widocznego terenu (dalsza
  optymalizacja `updateVisibleDepthRange`).

---

## 5. Gra `10_settlers`

- [ ] Instancing drzew, słupków granicy i jednostek — jeden draw na typ siatki.
- [ ] Animacje jednostek — szkieletowe albo proste chodzenie/machanie
  narzędziem zamiast przesuwania brył.
- [ ] Cząsteczki — dym z kominów, pożar przy paleniu budynków, kurz przy
  budowie.
- [ ] Statystyki na koniec partii (surowce, armia, straty w czasie).
- [ ] Podgląd zasięgu terytorium nowej wieży przy jej stawianiu.

---

## 6. Pomysły

- Mesh shaders, render graph, data-oriented ECS.
- Lepsze cienie lokalne (cube mapy), global illumination w przyszłości.
- Edytor sceny oparty o GUI silnika (hierarchia, inspektor, gizmos).
- Skryptowanie logiki gry bez rekompilacji.
- ~~Cache potoków graficznych~~ - zrobione: `render/backend/pipeline_cache.*`
  (`cache/pipelines_<gra>.bin`, kontrola nagłówka). Zostaje: przygotowywanie
  wariantów potoków materiałów podczas ładowania zamiast przy pierwszym użyciu.

---

## 7. rozwój

### 7.1. Szybkie i tanie — zrobić najpierw

- [ ] Etykiety i nazwy obiektów Vulkan (`vkCmdBeginDebugUtilsLabelEXT`,
  `vkSetDebugUtilsObjectNameEXT`) w `render/vulkan_util.*` i przebiegach
  (cienie, G-Buffer, deferred, przezroczystość, nakładki, mgła).
  Dlaczego: RenderDoc/NSight pokazują nazwy przebiegów, a walidacja wskazuje
  konkretny obiekt zamiast surowego uchwytu; koszt jest znikomy. Wzorzec:
  `vulkan_exaample/.../examples/debugutils/debugutils.cpp`,
  `base/VulkanDebug.cpp`.
- [ ] Specjalizacje stałych w `MaterialCompiler` i przebiegach (kierunek
  blur, liczba próbek SSAO, alpha test, skinning, liczba warstw terenu).
  Dlaczego: mniej wariantów potoków i gałęzi runtime w shaderach. Pamiętać
  o odtworzeniu stałych przy hot reloadzie. Wzorzec:
  `examples/bloom/bloom.cpp`, `examples/ssao/ssao.cpp`,
  `examples/specializationconstants`.
- [ ] Sprawdzać wsparcie `VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR` /
  `BLIT_DST` przed generowaniem mipmap; dodać fallback.
  Dlaczego: `vkCmdBlitImage` na formatach bez liniowego filtrowania daje błąd
  walidacji albo zły obraz; mamy już obejście tylko dla formatów
  skompresowanych. Miejsce: `engine/render/vulkan_util.cpp:340`; wzorzec:
  tutorial `29_mipmapping.cpp`.
- [ ] Prosty benchmark/CLI do regresji wydajności (rozgrzewka, pomiar klatek,
  zapis CSV) obok istniejącego profilera.
  Dlaczego: porównywanie „przed/po” na tej samej scenie bez ręcznego
  klikania; profiler pokazuje klatkę, ale nie ma powtarzalnego harnessu.
  Wzorzec: `vulkan_exaample/.../base/benchmark.hpp`,
  `examples/validate_all.py`.

Uwaga: persystentny `VkPipelineCache` - zrobiony (sekcja 6).

### 7.2. Jakość obrazu

- [ ] IBL: BRDF LUT + irradiance cube + prefiltered environment, wpięte
  w `surface_lighting.hlsl` i tablicę bindless.
  Dlaczego: obecny PBR ma tylko światła kierunkowe/lokalne i płaski ambient;
  metaliczne materiały bez odbić otoczenia wyglądają płasko. Jest już
  przybliżenie bez tekstur (`environmentSpecular` w `surface_lighting.hlsl`:
  niebo z ambientu + plama słońca), ale brakuje odbić zależnych od kierunku
  i chropowatości z prawdziwego środowiska. Wzorzec:
  `examples/pbribl/pbribl.cpp` (generatory LUT 512, irradiance 64,
  prefilter 512 z mipmapami roughness).
- [x] Bloom jako uzupełnienie HDR z sekcji 3 - `renderer_bloom.cpp` +
  `post/bloom.hlsl`: próg jasności i miękkie przejście, obraz w połowie
  rozdzielczości, naprzemienne rozmycia H/V (2 pary), dodawany w
  `tonemap.hlsl` przed krzywą. `ENGINE_BLOOM=0` wyłącza.
  Zostaje: downsample/upsample z łańcuchem mip i lepsza normalizacja.
  Wzorzec do rozwoju: `examples/bloom/bloom.cpp` i `examples/hdr/hdr.cpp`.
- [ ] SSAO na G-Bufferze (połowa rozdzielczości + blur).
  Dlaczego: mamy pozycję świata i normalną w G-Bufferze, więc AO poprawia
  kontakt obiektów bez zmiany formatu G-Buffera. Wzorzec:
  `examples/ssao/ssao.cpp` (kernel w hemisferze + szum, specialization
  constants).
- [ ] Antyaliasing: najpierw FXAA/SMAA albo TAA; MSAA tylko świadomie.
  Dlaczego: deferred + MSAA całego G-Buffera jest kosztowny pamięciowo,
  a MSAA samego finalnego obrazu nie wygładza krawędzi G-Buffera. TAA wymaga
  jittera i wektorów ruchu. Wzorzec: tutorial `30_multisampling.cpp`,
  `examples/dynamicrenderingmultisampling` (resolve w
  `VkRenderingAttachmentInfo`); u nas `pipeline_builder.cpp:176` ma na sztywno
  1 sample.

### 7.3. Wydajność i skalowanie

- [ ] Async compute: pobrać kolejkę z wykrytej rodziny compute i kierować na
  nią mgłę/cząstki/culling, z synchronizacją przez timeline/semafory.
  Dlaczego: `vulkan_context.cpp:425` wykrywa osobną rodzinę compute, ale
  `vkGetDeviceQueue` jest wołane tylko dla graphics/transfer/present — ta
  możliwość jest niewykorzystana. Wzorzec:
  `examples/computecullandlod` (osobna kolejka compute + semafory).
- [ ] Indirect draw + GPU cull/LOD po scaleniu buforów siatek.
  Dlaczego: przy RTS setki obiektów i roślinności to dużo draw calli; jeden
  `vkCmdDrawIndexedIndirect` po cullingu zmniejsza narzut CPU. Zacząć od CPU
  frustum, potem compute cull i LOD. Wzorzec:
  `examples/computecullandlod/computecullandlod.cpp`,
  `examples/indirectdraw`.

Uwaga do równoległego nagrywania (sekcja 2): oprzeć je na
`JobSystem::currentSlot()` i pulach per wątek, a secondary command buffers
łączyć z `VkCommandBufferInheritanceRenderingInfo` (dynamic rendering).
Tutorial `37_multithreading.cpp` łańcuchowo przekazuje pracę między wątkami
(`threadIndex + 1`) i czeka CPU przed present — to serializuje nagrywanie
i psuje sens wielowątkowości. Najpierw zmierzyć, czy recording jest wąskim
gardłem.

### 7.4. Opcjonalne / przyszłość

- [ ] Ray query (BLAS/TLAS) do opcjonalnych cieni i refleksji.
  Dlaczego: mamy pozycję świata i normalną w G-Bufferze, więc ray query
  można dodać bez przebudowy G-Buffera; sprzętowo zależne, więc jako feature
  opt-in, nie zamiennik CSM. Wzorzec: tutorial `38_ray_tracing.cpp`,
  `38_ray_tracing_complete.slang`.
- [ ] Vulkan Profiles / czytelniejsza diagnostyka wymagań urządzenia.
  Dlaczego: jeden komunikat o brakującym profilu zamiast wielu `if`-ów.
  Traktować jako deklarację wymagań i diagnostykę, nie zamiennik naszych
  sprawdzeń Vulkan 1.4. Wzorzec: tutorial `13_Vulkan_Profiles.adoc`,
  `33_vulkan_profiles.cpp` (uwaga: tam profil nie tworzy urządzenia).
- [ ] Pipeline derivatives / Graphics Pipeline Library — tylko jeśli
  pojawią się przycięcia przy tworzeniu potoków.
  Dlaczego: GPL dzieli potok na biblioteki i pozwala kompilować w tle;
  duży narzut wdrożenia, mierzalna korzyść dopiero przy wielu wariantach.
- [ ] Descriptor buffers/heap, mesh shaders, OIT linked-list — odłożyć.
  Dlaczego: nasz bindless + push descriptors wystarcza, a te techniki są
  słabo przenośne (EXT) albo dotyczą innych wąskich gardeł; OIT ma sens
  dopiero przy wielu warstwach przezroczystości.

### 7.5. Powiązane istniejące punkty

- Frustum culling siatek (sekcja 2) — wykorzystać `RenderPacket::hasBounds`
  i `boundsMin/boundsMax` (`render/render_types.h`), które już wypełnia
  `MeshManager`; wzorzec: `base/frustum.hpp`,
  `simple_engine/renderer_rendering.cpp`.
- HDR i tonemapping (sekcja 3) — zrobione; zostaje bloom i spójna ekspozycja
  (swapchain jest sRGB - tonemap.hlsl zwraca kolor liniowy).
- Cache potoków graficznych (sekcja 6) — zrobione (`vk::pipelineCache()`).
- Culling per kaskada cienia (sekcja 1) — źródło `examples/shadowmappingcascade`
  ma czytelny `updateCascades`; porównać z naszym `renderer_shadow_pass.cpp`.
