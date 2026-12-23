# Audyt dokumentacji i ścieżka nauki

Stan przeglądu: **2026-11-13**, według kodu w bieżącym drzewie roboczym.
To przegląd dokumentacji, nie raport z uruchomienia silnika ani pomiarów GPU.

## 1. Ocena i zakres

Dokumentacja miała rozdziały dla głównych modułów, ale **nie była kompletnym
materiałem do nauki**. Obecność nazwy w tabeli nie wyjaśniała mechanizmu,
motywacji i ograniczeń. Największe luki dotyczyły podstaw Vulkan oraz
algorytmów przykładu `10_settlers`.

Przegląd objął układ rozdziałów, porównanie nazw klas własnego kodu z treścią
dokumentacji oraz ręczne prześledzenie backendu i synchronizacji renderera,
bindless, nawigacji, dróg i transportu, kroku symulacji, odwołań do slotów,
przestrzennych zapytań, terytorium, mgły, AI i zapisu. Dodatkowo sprawdzono
mechanizmy omawiane w nowym rozdziale algorytmów silnika w kodzie C++ i HLSL.
Pojęcia Vulkan porównano z dokumentacją Khronos podlinkowaną w rozdziale 27.
Osobno sprawdzono zmiany z 2026-11-12: timeline zamiast fences, odroczone
zwalnianie zasobów, VMA/RAII obrazów i samplerów, partie uploadów na kolejce
transferowej, GPU profiler oraz tryb Synchronization Validation.

Przegląd z 2026-11-13 objął kolejny refaktoring: usunięcie menedżerów shaderów
i tekstur oraz typów pomocniczych, RAII buforów (`VulkanBuffer`), wspólne layouty
deskryptorów, sprawdzanie limitu bindless, obsługę KTX2 przez opcjonalny libktx,
`TimeDelta` o zmiennoprzecinkowej precyzji, `kFramesInFlight` oraz zmiany mgły
i modeli szkieletowych w Osadnikach.

Wynikiem są trzy lekcje: [27](27_vulkan_od_podstaw.md),
[28](28_settlers_algorytmy.md), [29](29_algorytmy_silnika.md), uzupełniony
słownik i poprawki w istniejących rozdziałach. To nie jest deklaracja
weryfikacji każdej linijki dokumentacji i każdego przykładu kodu.

## 2. Mapa pokrycia i kolejność czytania

| Obszar kodu | Użycie / organizacja | Wyjaśnienie mechanizmów |
|---|---|---|
| `app/`, `platform/`, `camera/` | 01, 02, 06, 07, 23 | pętla i wejście w 01/06, transformacje i ekstrakcja w 03/29 |
| `core/entity*`, komponenty, `scene/` | 03 | hierarchia, kolejność systemów i paczki w 03/29 |
| rejestry, zasoby, siatki | 04, słownik 00 | uchwyty i ładowanie w 04, transfer/czas życia GPU w 27 |
| matematyka, szum, zadania, logi, profiler | 05 | zakresy równoległe i sloty w 29, użycie narzędzi w 05 |
| `render/backend/`, `vulkan_util*` | 08 | CPU/GPU, swapchain, semafory, bariery, pamięć w 27 |
| przebiegi renderera | 09 | deferred/forward, PBR, mapy cieni, PCF w 29 |
| materiały i shadery | 10 | dane vs pipeline w 10, deskryptory/push constants w 27, PBR/TBN w 29 |
| tekstury i ich aktualizacja | 11 | bindless, flagi aktualizacji, staging, host copy w 27 |
| GUI, fonty i tekst | 12, 13 | atlas glifów, metryki i budowa geometrii w 13 |
| audio | 14 | SPSC, publikacja danych i bufor pierścieniowy w 29 |
| cząsteczki i sprite'y | 15, 18 | pula, cykl życia, instancje i grupowanie w 15/18 |
| `feature/ai/nav_grid*` | 16 | A*, heurystyka i znaczniki w 29; różnica względem Dijkstry w 28 |
| efekty mgły | 17 | froxele i całkowanie w 29; przyrostowa mgła gry w 28 |
| teren | 19 | LOD, T-junction i wachlarze w 29 oraz `detalis/teren3d.md` |
| modele i animacja | 20 | interpolacja MD2 i skinning glTF w 29 |
| niebo, ocean, siatka, roślinność | 21 | parametry i integracja przebiegów w 21, kopia sceny w 09 |
| budowanie, przykłady, diagnostyka | 22, 23, 24 | procedury i scenariusze w tych rozdziałach |
| ograniczenia | 26 | aktualne ograniczenia oddzielone od propozycji rozwoju |
| `10_settlers` | 25 | algorytmy, motywacje, przykłady, koszty i testy w 28 |
| `physics/` (biblioteka `engine3d_physics`), `12_physics` | 23, 33 | lekcja od podstaw (ciało, krok, kolizje, impulsy, XPBD, Voronoi) w 33; implementacja i pomiary w 29 rozdz. 11 |
| GTAO (`ambient_occlusion.cpp`) | 09, 24 | opis przebiegów w 09, diagnostyka plam w 24 |
| `13_space` | 23, `examples/13_space/doc/` | wzory orbitalne, planista, podręcznik pilota w dokumentacji przykładu |

Proponowana ścieżka nauki:

1. **Pierwsza aplikacja:** 01 → 23 → 02 → 03 → 04 → 06 → 07.
2. **Rendering od środka:** 27 → 08 → 09 → 10 → 11 → odpowiednie sekcje 29.
3. **Własna gra:** 12–21 według potrzeb; 16 i 19 przed ruchem po terenie.
4. **Strategia gospodarcza:** 25 → 28; czytaj równocześnie wskazane funkcje.
5. **Fizyka:** 33 → 29 rozdz. 11 → kod `engine/physics` i `examples/12_physics`.
6. **Weryfikacja i utrzymanie:** 22 → 24 → 26.

Przy każdej lekcji odszukaj dane wejściowe, stan przechowywany pomiędzy
wywołaniami, warunek zakończenia oraz sposób unieważniania wyniku. To pomaga
odróżnić poznanie nazwy API od zrozumienia algorytmu.

## 3. Poprawione rozbieżności

| Poprzedni opis | Ustalenie z implementacji |
|---|---|
| Wybór typu synchronizacji GPU-CPU | Usunięty; silnik zawsze używa timeline semaphores i `vkQueueSubmit2` |
| UBO renderera to `GlobalUniformBufferObject` | rzeczywisty rozbudowany blok to `GlobalUBO` z `renderer_impl.h` |
| każda alokacja jest przez VMA | obrazy swapchaina dostarcza Vulkan, ale ich widoki oraz osobne obrazy głębi swapchaina są objęte RAII i VMA |
| pusta maska `srcAccess` zawsze jest błędem | jest poprawna w części zależności; trzeba określić konkretnego producenta i konsumenta |
| limit bindless bezpiecznie ignoruje nadmiar | przekroczenie 1024 zgłasza wyjątek; indeksy nadal nie są zwalniane |
| deferred ma koszt niezależny od liczby świateł | shader wykonuje pętlę po światłach |
| `NavGrid::findPath` nie alokuje | ponownie używa tablic, ale kolejka i wynik mogą alokować |
| UITEST/autoplay to testy bez okna | uruchamiają aplikację z oknem i Vulkanem |
| zakupy wymagają wyłącznie zapasu magazynu | dostawy można finansować też z dostępnych towarów flag |
| zapis daje identyczną kontynuację | nie zachowuje pocisków i efektów, część stanu jest odtwarzana |
| mgła Osadników uwzględnia wzgórza | aktualny model to koła widzenia na siatce, bez testów zasłaniania |
| sampler mgły wojny jest zawsze clamp | helper sprawdza zakres UV, używa przekazanego samplera |
| Vulkan gwarantuje tylko 128 B push constants | wymagany Vulkan 1.4 gwarantuje co najmniej 256 B |
| słupki, proste animacje i kolejki koszar to dopiero plan | te elementy już są w kodzie przykładu |
| `ShaderManager`/`TextureManager` i typy `ShaderProgram`, `ShaderManifest`, `MeshAsset`, `TextureAsset`, `RotationSpeed`, `Transform` | usunięte; shadery przez `vk::ShaderModule` (RAII), tekstury przez `Renderer::loadTexture`/`loadTextureFromMemory`/`loadTextureFromRgba8` |
| bufory przez `vk::findMemoryType`/`createBuffer`/`createDeviceLocalBufferWithStaging` | bufory przez `VulkanBuffer` (RAII), obrazy/samplery przez `VulkanImage`/`VulkanSampler`; potoki unieważnia `MaterialSystem::invalidatePipelinesForShader` + `collectGarbage`, bez `vkDeviceWaitIdle` |
| każdy potok tworzy własny layout setów | wspólne `render/descriptor_layouts.*` dla setu 0 (UBO, bindless, cienie), setu 1 (kości) i setu z push samplerem |
| DDS/BC bez mipmap dostaje mipmapy z GPU | skompresowane BC bez mipmap zostają na poziomie 0 z ostrzeżeniem; nieskompresowane generują mipmapy na GPU |
| tekstury tylko BMP/TGA/DDS | `Renderer::loadTexture` obsługuje BMP/TGA/DDS i `.ktx2`; PNG/JPG (glTF, mapy wysokości) dekoduje SDL3_image (`platform/image_loader`) |
| delta time w całkowitych milisekundach zaokrągla się do 0 | `TimeDelta = std::chrono::duration<double, std::milli>`; `kFramesInFlight = 3`, a `Renderer::kMaxFrames` to alias |
| mapa glTF trzyma jeden model szkieletowy | `JsonMap::skinnedModels_` trzyma wszystkie modele z mapy, instancje wskazują właściwy |
|

## 4. Granice kompletności

Dokumentacja jest przewodnikiem po modułach i ważnych mechanizmach, a nie
pełną referencją wszystkich metod, pól, wartości domyślnych i błędów.
Nagłówki C++ pozostają źródłem dokładnych sygnatur. Porównanie nazw klas
pomaga znaleźć braki słownika, ale samo wystąpienie nazwy nie dowodzi
poprawności ani wystarczającej głębokości opisu.

Osobnej pełnej weryfikacji wymagają nadal: kompilacja wszystkich fragmentów
tutorialowych, zgodność każdej opcji JSON i zmiennej środowiskowej, kompletna
specyfikacja ograniczeń loaderów (warianty glTF/3DS/MD2 i uszkodzone pliki)
oraz zachowanie na różnych sterownikach i platformach. Przykładowe czasy
wydajności nie zastępują pomiarów na opisanym sprzęcie.

Zależności dostarczone jako źródła (`tiny_gltf.h`, `vk_mem_alloc.h`,
`stb_vorbis.c`) nie są własnym publicznym API tego silnika i nie zostały
opisane klasa po klasie. Rozdziały wyjaśniają sposób ich wykorzystania.

Przy zmianie kodu aktualizuj jednocześnie rozdział użycia i lekcję mechanizmu,
jeżeli zmienia się jego zasada. Szczególnie wrażliwe miejsca to wersjonowanie
grafów, nowe odwołania `Ref`, listy pól zapisu, layouty CPU/HLSL i zależności
między przebiegami. Dopisanie samej nazwy funkcji do spisu nie domyka takiej zmiany.

## 5. Komentarze w kodzie (stan 2026-12-06)

Dokumentacja w `doc/` opisuje mechanizmy; drugi poziom nauki to **komentarze w kodzie**. Zasada: nad każdą
funkcją 1-3 zdania "co robi i po co", a trudniejsze fragmenty (wzory, kolejność kroków, synchronizacja,
pułapki) mają komentarz w środku funkcji - np. `PhysicsWorld::step`, `RendererImpl::render`,
`buildDirectionalCascadeMatrix`, `Ephemeris::chunk`, shadery `ao/gtao.slang` i `fog/fog_volume.slang`.

Pokrycie mierzy `tools/doc_audit.py` (heurystyka bez parsera C++: definicja funkcji ma nad sobą komentarz
`//` albo `*/`; funkcje do 3 linii i oczywiste gettery są pomijane):

```bash
python3 tools/doc_audit.py                    # podsumowanie wg katalogów (engine, examples, engine/shaders, tests)
python3 tools/doc_audit.py engine/physics     # lista nieopisanych funkcji: plik:linia nazwa (długość)
python3 tools/doc_audit.py --min-lines=1 engine   # także krótkie funkcje
```

| Stan | Opisane funkcje |
|---|---|
| przed przeglądem (2026-12) | 1706 / 2744 (62%) |
| po przeglądzie | 2708 / 2708 (100%) |

(Mianownik zmalał, bo poprawiono fałszywe trafienia heurystyki: wywołania funkcji z lambdą, makra, `std::`.)

Przy dopisywaniu komentarzy sprawdzano je z kodem - kilkanaście pierwszych wersji opisów okazało się
nieścisłych (np. kolejność formatów KTX2, miękki limiter miksera audio zamiast obcinania, mgła wolumetryczna
po obiektach przezroczystych). Komentarz, który nie zgadza się z kodem, jest gorszy niż brak komentarza:
przy zmianie funkcji zmieniaj też jej opis. Nowy kod: uruchom `doc_audit.py` na zmienionym katalogu przed
zakończeniem pracy.
