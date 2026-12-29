# Rozwiązywanie problemów

Zbiór objawów, przyczyn i napraw. Najpierw jednak **metoda**:

1. **Czytaj log.** `LOG_ERROR`/`LOG_WARN` zwykle mówią, czego brakuje.
2. **Uruchom z walidacją.** `ENGINE_VALIDATION=1` — większość błędów Vulkana
   wychodzi od razu.
3. **Włącz profil.** `ENGINE_PROFILE=1` — ustal, czy problem jest w logice,
   czy w renderze.
4. **Zredukuj scenę.** Zostaw jedną encję, jedną teksturę, jedno światło.
   Problem często znika — wtedy wracaj dodając elementy.
5. **Sprawdź raport awarii** (`crash/`) — plik:linia i stos.
6. **Nie zgaduj.** Zmieniaj jedną rzecz naraz i sprawdzaj efekt.

```plantuml
@startuml
title Gdy coś nie działa
start
:czarny ekran / zły obraz?;
if (walidacja coś zgłasza?) then (tak)
  :napraw barierę / layout / descriptor;
  stop
endif
if (FPS spada?) then (tak)
  :ENGINE_PROFILE=1;
  :znajdź wąskie gardło;
  stop
endif
if (program się wywalił?) then (tak)
  :crash/*.log -> plik:linia;
  stop
endif
:zredukuj scenę do minimum;
:dodawaj elementy po jednym;
stop
@enduml
```

---

## Nic nie widać (czarny ekran)

| Możliwa przyczyna | Sprawdź / napraw |
|---|---|
| brak aktywnej kamery | `scene->setActiveCamera(cam)`, `hasFrameView()` |
| kamera patrzy w złą stronę | `target`, `position`, `up` |
| `nearPlane`/`farPlane` | obiekt poza zakresem; ustaw `farPlane = 5000` |
| brak `MeshComponent` / materiału | `materialHandle.isValid()` |
| siatka poza kamerą | `transform().position`, skala |
| cull back + odwrócone trójkąty | `cullMode = CullMode::Disabled` do testu |
| brak `addFeature` dla nieba/oceanu | `renderer->addFeature(...)` |
| okno zminimalizowane | renderer celowo pomija klatkę |
| `lightingEnabled == false` i brak ambinetu | ustaw `setAmbientStrength` |

### Obiekt jest, ale czarny

* brak światła i ambient = 0,
* materiał `color = {0,0,0,1}`,
* tekstura czarna albo brak tekstury (sprawdź `default` w bindless),
* normalne odwrócone (światło „od tyłu”),
* `metallic = 1` i `roughness = 0` przy braku odbić — wygląda czarno.

---

## Tekstury i materiały

* **Różowy/checkerboard** — brak tekstury; w tym silniku zamiast tego jest
  `default` (biała), więc raczej sprawdź, czy `textureHandle` jest ustawiony.
* **Tekstura się nie zmienia po podmianie** — zresetuj `materialInstance` po
  zmianie `materialHandle`.
* **Zła orientacja UV** — `Renderer::loadTexture` obsługuje BMP/TGA/DDS (BMP jest
  odwracany w Y, TGA ma 24/32 bity i RLE). PNG/JPG (mapy wysokości, tekstury
  glTF) dekoduje SDL3_image; tekstury glTF trafiają przez `loadTextureFromRgba8`.
* **Kafelkowanie widoczne jako szew** — włącz `mirroredRepeat` albo popraw UV.
* **Brak alfa** — BMP 24-bit nie ma alfa; użyj TGA/DDS.
* **`.ktx2` się nie wczytuje** — biblioteka była budowana bez libktx; dołóż libktx
  i przebuduj (patrz [Budowanie, testy i wdrażanie](01_budowanie.md)).
* **Nowa tekstura w trakcie klatki** — użyj `queueDescriptorWrite`/`retireTexture`,
  nie `vkDeviceWaitIdle`.

---

## Cienie

| Objaw | Przyczyna / naprawa |
|---|---|
| brak cieni | `setShadowsEnabled(true)`, światło kierunkowe, `configureDirectionalShadow` |
| cienie tylko blisko | zwiększ `halfSize` lub `startDistance`/`splitLambda` |
| „cienie znikąd” na terenie | teselacja/wysokość w shaderze cienia inna niż na ekranie → wspólny `terrain_height.slang` |
| paski/acne | głębokość w G-Bufferze (cel 3) musi być 32-bitowa, pozycja odtwarzana względem kamery (`gbufferWorldPosition`); bias/normal-offset |
| migotanie krawędzi | stabilizacja do siatki tekseli; nie kwantyzuj kierunku słońca |
| cienie lokalne obcięte | `depthClamp` tylko dla kaskad słońca; lokalne bez |

`configureDirectionalShadow(halfSize, startDistance, splitLambda)` dopasuj do
kamery. Osadnicy robią to co klatkę.

### Ciemne plamy przy obiektach (GTAO)

Ciemne "obwódki" u podstawy budynków, drzew i w zagłębieniach to **GTAO** - zasłonięcie światła otoczenia
liczone z bufora głębokości (`ambient_occlusion.cpp`, `ao/gtao.slang`, opis: [Światło otoczenia: niebo, odbicia i GTAO](../2_renderer/07_swiatlo_otoczenia.md)). Przyciemnia tylko światło otoczenia, nie słońce i nie cienie.

| Objaw | Przyczyna / naprawa |
|---|---|
| plamy za duże / za słabe | promień w jednostkach świata nie pasuje do skali gry: `Renderer::setAmbientOcclusion(true, promień, siła)`; na próbę `ENGINE_AO_RADIUS=<j>` / `ENGINE_AO_STRENGTH=<s>` (wygrywają z grą) |
| chcesz zobaczyć samo AO | `ENGINE_AO_DEBUG=1` - obraz w skali szarości (albo lista "Podgląd" w panelu F6 - też albedo, normalne, głębia, cienie, kaskady...) |
| porównanie bez AO | `ENGINE_AO=0` |
| daleko AO znika | promień w pikselach maleje z odległością; poniżej 1 piksela GTAO zwraca 1 (brak przyciemnienia) - tak ma być |
| przeszkody "za daleko" nie przyciemniają | wpływ przeszkody wygasza się w ostatniej części promienia (`falloff`) - zwiększ promień |

---

## Teren

* **Teren „przebija” się przez wodę** — `smoothEdges` i poziom wody.
* **Szczeliny między węzłami** — zszywanie LOD; sprawdź `neighborLodDiff` i
  `computeStitchConfig`.
* **Teren znika przy oddaleniu** — `farPlane`, `maxLodLevels`, zasięg kaskad.
* **`getHeight` zwraca złe wartości** — `setHeightmap` bez `buildMesh`/`uploadTo`,
  zła skala, `containsXZ` poza mapą.
* **Raycast nie trafia** — promień z `screenPointToRay`, `maxDistance` za mały,
  albo kamera nie ma `autoAspect` aktualnego.
* **Wysokość w shaderze inna niż `getHeight`** — shader używa
  `terrain_height.slang`; musi być ta sama funkcja.

---

## Modele

* **Model niewidoczny** — skala (3DS bywa w calach), pozycja, `materialHandle`.
* **Model biały** — brak materiału/tekstury.
* **MD2 nie animuje** — brak `animateMd2`/`updateMesh` co klatkę.
* **glTF skinned się nie rusza** — brak `GltfSkinnedInstance::update`,
  `animIdx` poza zakresem, kości > 64.
* **Model w złej orientacji** — 3DS Z-up konwertowany; sprawdź `rotation`.
* **Za dużo draw calli** — połącz prymitywy albo użyj instancingu.

---

## GUI i tekst

* **GUI niewidoczne** — brak `useEngineText`, brak `addFeature`, brak `update`.
* **Klik w przycisk zaznacza świat** — `gui->update` przed logiką gry i
  `isPointerOverGui()`.
* **Tekst znika** — `setTextLabel` na jedną klatkę; wołaj co klatkę.
* **Polskie znaki jako krzaki** — plik źródłowy nie jest UTF-8 albo brak glifu
  w atlasie.
* **Kursor skacze** — przechwytywanie kursora vs tryb GUI; `grabPointer`.

---

## Dźwięk

* **Cisza** — `isReady() == false` (brak urządzenia), wyciszona głośność,
  `setListener` w złym miejscu.
* **Dźwięk 3D w środku głowy** — brak `setListener`/`setDistanceModel`.
* **Kakofonia** — `setSoundLimits`.
* **Trzaski** — `peakLevel() > 1`; zmniejsz głośność/warianty.
* **Muzyka nie startuje** — ścieżka OGG, `playMusic` po `init`, wątek strumienia.

---

## Wydajność

| Objaw | Sprawdź |
|---|---|
| niski FPS w renderze | `[profil]` → `render.cienie`, `render.gbuffer`, `render.deferred` |
| niski FPS w update | `[profil]` → `update.gra`, `update.scena` |
| dużo draw calli | liczba encji, `GuiToolbar`, cząstki, roślinność |
| wolne ładowanie | tekstury DDS, modele, `buildMesh` terenu |
| mikroprzycięcia | alokacje co klatkę, `std::function` w pętli, `push_back` bez `reserve` |
| VRAM rośnie | `meshCount()`, unikalne nazwy siatek, tekstury bez `retire` |

Zasady:

* `reserve` na wektorach paczek (silnik to robi),
* unikaj `new`/`delete` co klatkę,
* duże bufory „na wątek” trzymaj jako pola (pamięć zostaje między klatkami),
* tekstury ładuj raz, nie co klatkę.

---

## Wątki i wyścigi

* **Crash w `parallelFor`** — piszesz do wspólnego wektora; użyj
  `localBuffers[jobs.currentSlot()]`.
* **Zły indeks bufora** — `currentWorkerIndex()` zamiast `currentSlot()`
  (wołający też liczy kawałki).
* **Vulkan z wątku roboczego** — `updateMesh`, `loadMesh`, `createEntity`,
  `setParent` tylko wątek główny.
* **Wątek audio bierze muteks** — nie wolno; używaj kolejki poleceń.
* **TSan nie działa z NVIDIA** — testuj logikę na małych strukturach albo
  użyj ASan/UBSan.

---

## Vulkan / walidacja

* **`ENGINE_VALIDATION=1` i błąd** — czytaj komunikat: zwykle zły layout,
  brak bariery, nieaktualny descriptor.
* **Brak Vulkan 1.4** — zaktualizuj sterownik (NVIDIA 550+, Mesa 25+).
* **Błąd swapchain przy resize** — nie przebudowuj go ręcznie; ustaw flagę
  `resized_` (robi to `Platform`).
* **`vkDeviceWaitIdle` w pętli** — zabija wydajność; używaj timeline i odłożonego zwalniania zasobów.
* **Tekstura używana po zniszczeniu** — starszą wersję przekaż do `retireTexture`;
  obraz i sampler są RAII (`VulkanImage`/`VulkanSampler`) i żyją do potwierdzenia
  wartości timeline oraz podmiany deskryptorów we wszystkich slotach
  (`kFramesInFlight = 3` w `core/types.h`, alias `Renderer::kMaxFrames`).
* **Bufor używany po zniszczeniu** — bufory GPU mają właściciela RAII
  (`VulkanBuffer`) i idą do kolejki `resource_retirement` na osi
  `graphicsTimeline()`; nie zwalniaj ich ręcznie ani przez `vkDeviceWaitIdle`.

---

## Raport awarii

Plik `crash/<program>_<data>.log`:

* rodzaj sygnału i adres,
* miejsce (plik:linia) i stos,
* ostatnie 64 wpisy logu.

Gdy stos jest „surowy” (brak nazw), w systemie nie ma `addr2line` (binutils)
albo binarka nie ma tablic linii (`-g1` w Release).

Test: `ENGINE_CRASH_TEST=segv`, `abort`, `throw`.

---

## Checklist przed zgłoszeniem błędu

1. Czy uruchamiasz z katalogu głównego repo?
2. Czy `bin/shaders/` istnieje i jest aktualne?
3. Czy `ENGINE_VALIDATION=1` coś zgłasza?
4. Czy problem występuje na `SETTLERS_SEED=<n>` (powtarzalna mapa)?
5. Czy w `crash/` jest plik?
6. Czy problem jest w Release i Debug?
7. Czy inne przykłady działają (izolacja modułu)?
8. Dołącz log, seed, wersję sterownika i ewentualny zrzut ekranu.

## Synchronization Validation — tryb deweloperski

Debug domyślnie włącza zwykłą walidację i `validate_sync`. Release domyślnie nie
włącza walidacji. Silnik konfiguruje `VK_LAYER_KHRONOS_validation` jawnie przez
`VK_EXT_layer_settings`; nie korzysta z przestarzałego `VK_EXT_validation_features`.

| Ustawienie | Zachowanie |
|---|---|
| `ENGINE_SYNC_VALIDATION=1` | Włącza zwykłą walidację i sprawdzanie synchronizacji, także w Release |
| `ENGINE_VALIDATION=1` | Włącza obie walidacje; `ENGINE_SYNC_VALIDATION=0` pozostawia samą zwykłą |
| `ENGINE_VALIDATION=0` | Wyłącza obie walidacje, również w Debug |
| `Engine::initialize(..., false)` | Wyłącza obie walidacje niezależnie od środowiska |

Gdy zażądano sprawdzania synchronizacji, brak warstwy walidacyjnej lub
`VK_EXT_layer_settings` jest błędem inicjalizacji z komunikatem diagnostycznym.
Raport `engine.validationDiagnostics()` liczy wszystkie błędy, błędy `SYNC-*`
i ostrzeżenia. Uchwyt raportu można zachować przez `engine.cleanup()`, aby wykryć
również błędy zwalniania zasobów. `engine.synchronizationValidationEnabled()`
potwierdza skonfigurowanie tego trybu w kontekście.

Scenariusz GPU tworzy małe okno i renderuje teksturowaną siatkę. Następnie zmienia
rozmiar okna, wielokrotnie przeładowuje teksturę i sampler, usuwa/odtwarza siatkę
oraz usuwa cel uploadu przed renderowaniem. Podczas rzeczywistej minimalizacji
wykonuje 12 iteracji wymiany zasobów, następnie przywraca okno i wznawia renderowanie.
Test wymaga przejścia wszystkich faz i zera błędów walidacji, także po cleanup.

Uruchomienie z katalogu projektu (wymaga GPU Vulkan 1.4, aktualnych Validation Layers
oraz działającego środowiska graficznego z obsługą minimalizacji):

```bash
ENGINE_VALIDATION=1 ENGINE_SYNC_VALIDATION=1 SDL_AUDIO_DRIVER=dummy ./bin/synchronization_validation_gpu_tests
```

Zwykły `ctest` obejmuje testy konfiguracji i nie otwiera okien. Aby zarejestrować
również scenariusz GPU:

```bash
cmake -S . -B build -DENGINE3D_ENABLE_GPU_TESTS=ON
cmake --build build -j
ctest --test-dir build -R synchronization_validation_gpu_tests --output-on-failure
```

Test ma etykiety `gpu;validation`, limit 180 sekund i działa pojedynczo. Brak
wymaganej konfiguracji lub niedziałająca minimalizacja oznaczają niepowodzenie,
a nie pozorne zaliczenie. `-DENGINE3D_ENABLE_GPU_TESTS=OFF` usuwa go z zestawu CTest.

Dokumentacja: [LunarG Synchronization Validation](https://vulkan.lunarg.com/doc/view/latest/windows/synchronization_usage.html).

## Profiler czasu GPU

`ENGINE_GPU_PROFILE=1` włącza timestamp queries (`vkCmdWriteTimestamp2`) na kolejce
graficznej. `ENGINE_PROFILE=1` włącza zarówno istniejące pomiary CPU, jak i GPU.
`ENGINE_GPU_PROFILE=0` pozostawia same pomiary CPU, jeśli `ENGINE_PROFILE` jest włączone.

```bash
ENGINE_GPU_PROFILE=1 ./bin/10_settlers_example
ENGINE_PROFILE=1 ./bin/10_settlers_example
```

Raport `[profil GPU]` pojawia się co około 3 sekundy oraz przy zamykaniu renderera.
Podaje średnie czasy w milisekundach i liczbę rzeczywistych próbek każdej sekcji:

```text
[profil GPU] próbki 120 | klatka 4.200 ms (120) | cienie 1.100 ms (120) | G-Buffer 0.900 ms (120) | oświetlenie 0.700 ms (120)
```

To przykład formatu, nie wynik pomiaru konkretnej sceny. Mierzone są: cała klatka,
cienie (gdy włączone), G-Buffer, oświetlenie, kopia sceny, przezroczystość i nakładki.
Dodatkowo każda aktywna funkcja ma sekcje `<nazwa>.pre` i `<nazwa>.draw`;
`VolumetricFogRenderer.pre` obejmuje obliczanie mgły, a `.draw` jej nałożenie.

Pula ma niezależny zakres zapytań na każdy slot klatki. Wyniki są odczytywane po
potwierdzeniu zakończenia zgłoszenia przez timeline, bez `VK_QUERY_RESULT_WAIT_BIT`.
Niedostępny wynik jest ponawiany później; jego zakres nie zostaje nadpisany.
Reset zapytań następuje dopiero przed nagraniem kolejnej próbki w wolnym slocie.
Odczyt działa również przy minimalizacji, a pominięte klatki nie dodają zerowych ani
powtórzonych próbek. Zmiana rozmiaru nie wymaga przebudowy query pool.

Przeliczenie ticków uwzględnia `timestampPeriod` i `timestampValidBits` faktycznie
używanej rodziny kolejek, w tym zawinięcie licznika. Brak obsługi timestampów
wyłącza tylko profiler GPU i daje komunikat diagnostyczny.

Sekcje są zagnieżdżone i praca potoku może się nakładać. Nie należy sumować ich
czasów; obejmują także zależności i przestoje wewnątrz mierzonego zakresu. Sekcja
`klatka` mierzy zakres poleceń GPU, a FPS, czas CPU i prezentację analizuj oddzielnie.
Sam profiler dodaje polecenia pomiarowe, więc porównuj wyniki z tym samym zestawem sekcji.

`Renderer::gpuProfile()` zwraca ostatnią zakończoną próbkę, numer zgłoszenia timeline,
łączną liczbę odczytanych klatek i stan dostępności profilera. API nie czeka na GPU.
Test `synchronization_validation_gpu_tests` włącza również profilowanie, sprawdza
czasy cieni, G-Buffera, oświetlenia i obu etapów mgły oraz brak nowych próbek podczas
minimalizacji. Test `gpu_profiler_tests` sprawdza opóźniony odczyt i przeliczenia bez GPU.

Dokumentacja: [Vulkan GPU timestamp queries](https://docs.vulkan.org/guide/latest/profiling.html).

---

← [Przykłady i przepis na własną grę](02_przyklady.md) · [Spis treści](../README.md) · [Znane ograniczenia i plan rozwoju](04_ograniczenia_i_plan.md) →
