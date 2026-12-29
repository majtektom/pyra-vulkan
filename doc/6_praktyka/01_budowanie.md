# Budowanie, testy i wdrażanie

Pliki: `CMakeLists.txt`, `cmake/*`, `engine/CMakeLists.txt`,
`examples/*/CMakeLists.txt`, `tests/*`, `tools/build_release.sh`.

---

## Struktura projektu

```text
CMakeLists.txt          — projekt, tryb budowania, testy
engine/                 — biblioteka libengine3d.so
examples/NN_nazwa/      — aplikacje (każda linkuje engine3d)
cmake/                  — ProjectSettings.cmake, ShaderBundles.cmake
assets/                 — tekstury, modele, dźwięki, mapy
tests/                  — testy bez okna (matematyka cieni, siatki, fizyka, teren, glTF, reguły gier...)
tools/build_release.sh  — paczka dla innych (kontener Ubuntu)
bin/                    — wynik: libengine3d.so, libengine3d_physics.so, libengine3d_profiling.so, przykłady, skompilowane shaders/
```

`examples/` są budowane jako osobne binarki. Każda ma własny
`CMakeLists.txt` z `target_link_libraries(... PRIVATE engine3d)`.

---

## Budowanie

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j11
```

Tryby:

* `Release` — `-O2`, walidacja Vulkan wyłączona, `-g1` (tablice linii dla
  raportu awarii),
* `Debug` — `-g`, bez optymalizacji, walidacja domyślnie włączona.

Wynik:

```text
bin/libengine3d.so
bin/libengine3d_physics.so
bin/libengine3d_profiling.so
bin/01_rotating_triangle_example
bin/... (pozostałe)
bin/shaders/<bundle>/*.spv
```

### Shadery

`cmake/ShaderBundles.cmake` kompiluje wszystkie shadery jednym kompilatorem - **Slang** (`slangc`):
wszystkie shadery są w natywnym Slangu (`.slang`; rozszerzenie `.hlsl` nie jest przyjmowane). `tools/install_slang.sh` pobiera
wydanie do `third_party/slang-<wersja>/` (CMake szuka tam, potem w `PATH`). Flagi: `-profile spirv_1_6`,
`-fvk-use-entrypoint-name` (punkt wejścia = nazwa funkcji), `-matrix-layout-column-major`,
`-warnings-disable 39001,41012` (tekstura + sampler pod jednym bindingiem to celowo jeden deskryptor
"combined image sampler"; dopisywanie możliwości SPIR-V do profilu). Zamiast `register(t0, space0)`
piszemy `[[vk::binding(0, 0)]]`. Slang zamienia `f16tof32` na typ half i `discard` na demote, a
`SV_InstanceID` czyta przez parametry rysowania - stąd wymagane funkcje karty `shaderFloat16`,
`shaderInt16`, `shaderDemoteToHelperInvocation`, `shaderDrawParameters` (`VulkanContext`).

`add_shader_bundle(nazwa plik=źródło@entry ...)` tworzy target
`<nazwa>_shaders` i katalog `bin/shaders/<nazwa>/`.

Zmiana pliku z `engine/shaders/shared/*.slang` lub `*_common.slang` przebudowuje
wszystkie shadery (CMake śledzi moduły jawnie, bo nie analizuje `import`).

### Tekstury

Obrazy PNG/JPG (mapy wysokości i tekstury glTF) dekoduje `platform/image_loader`
przez SDL3_image; tekstury glTF trafiają potem do `Renderer::loadTextureFromRgba8`.
Pliki ładowane bezpośrednio przez `Renderer::loadTexture` obsługuje
`TextureAssetLoader`: BMP, TGA, DDS oraz `.ktx2` (wymaga **libktx**).
libktx jest opcjonalny: CMake szuka `KTX::ktx`, biblioteki systemowej albo pakietu
w `third_party/KTX-Software-*`. Bez niego plik `.ktx2` kończy się czytelnym błędem
z podpowiedzią instalacji. DDS/KTX2 mogą nieść gotowe mipmapy; skompresowanych
formatów BC bez mipmap silnik nie uzupełnia i używa tylko poziomu 0 (ostrzeżenie w logu).

### Nowy przykład

```cmake
# examples/CMakeLists.txt
add_subdirectory(11_moja_gra)
```

```cmake
# examples/11_moja_gra/CMakeLists.txt
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE engine3d)
```

Nowy plik `.cpp` dopisz do `add_executable`. Uruchamiaj z katalogu głównego repo
(ścieżki `assets/` są względne).

---

## `ENGINE3D_PORTABLE` i paczka

```bash
tools/build_release.sh
# wynik: dist/osadnicy-linux-x86_64.tar.gz
```

Skrypt:

* buduje w kontenerze **Ubuntu 25.04** (starsza glibc = działa na nowszych),
* `-DENGINE3D_PORTABLE=ON` — statyczne `libstdc++`/`libgcc` (u odbiorcy nie
  trzeba tej samej wersji kompilatora),
* `-DENGINE3D_OUTPUT_DIR=...` — osobny katalog wyjścia, nie miesza się z `bin/`,
* kopiuje `libengine3d.so`, `libengine3d_physics.so` i `libengine3d_profiling.so` obok binarki (RUNPATH `$ORIGIN`),
* pakuje tylko assety używane przez grę (~40 MB) i skrypt `uruchom.sh`.

Biblioteka C (glibc) zostaje dynamiczna — binarka działa na systemie, na którym
ją zbudowano, i nowszych. Dlatego budujemy w starszym Ubuntu, a nie na
najnowszej Fedorze. Wymagane **glibc 2.38+**.

Wymagania u odbiorcy: sterownik Vulkan 1.4 (NVIDIA 550+, Mesa 25+) oraz SDL3,
SDL3_ttf i SDL3_image:

```bash
# Ubuntu 25.04+
sudo apt install libsdl3-0 libsdl3-ttf0 libsdl3-image0 libvulkan1 mesa-vulkan-drivers

# Fedora
sudo dnf install SDL3 SDL3_ttf SDL3_image vulkan-loader mesa-vulkan-drivers
```

`libktx` nie jest wymagany do zbudowania silnika ani do uruchomienia gry, która
nie używa `.ktx2`. Jest potrzebny tylko przy budowaniu z obsługą KTX2 (nagłówek
`ktx.h` i biblioteka `ktx`; alternatywnie pakiet z `third_party/`).

Zawartość paczki:

```text
osadnicy/
  uruchom.sh
  bin/10_settlers_example
  bin/libengine3d.so
  bin/shaders/
  assets/...
```

Uruchomienie u odbiorcy: `./uruchom.sh` (skrypt przechodzi do katalogu paczki,
bo ścieżki `assets/` są względne).

---

## Testy

```bash
ctest --test-dir build --output-on-failure
# albo:
./bin/scene_hierarchy_tests
```

`tests/scene_hierarchy_tests.cpp` sprawdza m.in.:

* hierarchię parent/child i ochronę przed cyklami,
* polityki usuwania,
* sanityzację lokalnych wolumenów mgły.

Pozostałe testy bez okna: `game_settings_tests` (zapis/odczyt ustawień, w tym
`linearFog`), `settlers_repair_tests` (reguły naprawy), `queue_timeline_tests`
(oś timeline i zawijanie licznika), `resource_retirement_tests` (odroczone
zwalnianie), `vulkan_image_tests` (własność obrazu, widoków i alokacji VMA),
`validation_config_tests` (wybór walidacji) oraz `gpu_profiler_tests`
(niezależne zakresy zapytań i opóźniony odczyt). Test okna
`synchronization_validation_gpu_tests` jest budowany zawsze, ale rejestruje się
w CTest dopiero z opcją:

```bash
cmake -S . -B build -DENGINE3D_ENABLE_GPU_TESTS=ON
```

Testy gry (`10_settlers`) są wbudowane w aplikację:

```bash
SETTLERS_UITEST=1 ./bin/10_settlers_example
# kończy się linią: koniec, błędów: N
```

---

## Uruchamianie i zmienne środowiskowe

```bash
./bin/10_settlers_example
```

Zawsze z katalogu głównego repo. Najważniejsze zmienne:

| Zmienna | Działanie |
|---|---|
| `ENGINE_VALIDATION=1` | walidacja Vulkan (wolno, do debugowania renderera) |
| `ENGINE_VALIDATION=0` | wyłącza walidację nawet w Debug |
| `ENGINE_SYNC_VALIDATION=1` | walidacja synchronizacji także w Release (Debug ma ją domyślnie) |
| `ENGINE_SYNC_VALIDATION=0` | wyłącza `validate_sync` (z `ENGINE_VALIDATION=1` zostaje zwykła walidacja) |
| `ENGINE_QUALITY=low\|medium\|high` | poziom jakości grafiki na jedno uruchomienie (podać przy porównaniach) |
| `ENGINE_RENDER_SCALE=0.5..1` | sama rozdzielczość sceny względem ekranu |
| `ENGINE_PROFILE=1` | profil CPU i GPU co 3 s (`[profil] ...`, `[profil GPU] ...`) |
| `ENGINE_GPU_PROFILE=1` | tylko czasy GPU z timestamp queries (`[profil GPU] ...`) |
| `ENGINE_GPU_PROFILE=0` | przy `ENGINE_PROFILE=1` zostawia same pomiary CPU |
| `ENGINE_DISABLE_TRANSFER_QUEUE=1` | uploady siatek na kolejce graficznej (punkt odniesienia) |
| `ENGINE_CRASH_TEST=segv\|abort\|throw` | test raportu awarii |

Zasada dla wszystkich zmiennych `ENGINE_*` (`engine/core/env.h`): pusta wartość (`ENGINE_X=`) znaczy to samo co
brak zmiennej, a przełącznik wyłącza tylko `0` - każda inna wartość (`1`, `2`, `yes`, nawet `no`) go włącza. Zapis
`=0|1` w opisach to tylko dwie typowe wartości. Pełny spis: [Wszystkie zmienne `ENGINE_*`](#wszystkie-zmienne-engine_).

Przykłady mają własne zmienne z własnym przedrostkiem:

| Zmienna | Działanie |
|---|---|
| `SETTLERS_UITEST=1` | test UI + symulacji |
| `SETTLERS_UITEST_KEEP=1` | nie zamyka okna po teście |
| `SETTLERS_AUTOPLAY=<s>` | AI gra za obie strony |
| `SETTLERS_SPEED=<x>` | mnożnik czasu (1..24) |
| `SETTLERS_AILOG=1` | decyzje AI w logu |
| `SETTLERS_FLAGDUMP=1` | wypis flag na końcu autoplay |
| `SETTLERS_DEBUG=1\|2` | tryb debug od startu (jak F3) |
| `SETTLERS_OPEN=settings\|controls\|help\|demo\|economy\|game` | otwiera okno / startuje grę |
| `SETTLERS_PLACE=<n>` | tryb stawiania budynku |
| `SETTLERS_HOVERBAR=<n>` | kursor nad przyciskiem paska |
| `SETTLERS_CAMERA=<odl>` | odległość kamery |
| `SETTLERS_SHOWCASE=1` | wszystkie budynki obok siebie |
| `SETTLERS_SAVEAT=<s>` | zapis w danej sekundzie autoplay |
| `SETTLERS_OPEN=load` (+ `SETTLERS_LOAD=<plik>`) | start z zapisu |
| `SETTLERS_SEED=<n>` | stała mapa (powtarzalne testy) |
| `SETTLERS_AIFOG=0` | AI bez mgły wojny |
| `SETTLERS_NOFOG=1` | bez mgły wojny (zrzuty) |
| `SETTLERS_STRESS=<n>` | dodatkowi osadnicy (wydajność) |
| `SETTLERS_SELECT=barracks` | gotowe koszary zaznaczone |
| `GAME08_MAP=demo.map` | przykład 08: mapa |
| `GAME08_HOUR=12` | przykład 08: godzina |
| `GAME08_CAMY=900` | przykład 08: wysokość kamery |
| `GAME08_NOLIGHT=1` / `GAME08_NOFOG=1` | przykład 08: bez światła/mgły |

W trybach testowych ustawienia gracza nie są wczytywane ani zapisywane.

### Wszystkie zmienne `ENGINE_*`

Zmienna wygrywa z ustawieniem gry. Tabela pochodzi z przeszukania kodu (`env::` w `engine/`).

| Obszar | Zmienne |
|---|---|
| **Jakość i ekran** | `ENGINE_QUALITY=low\|medium\|high`, `ENGINE_RENDER_SCALE=0.5..1`, `ENGINE_NOVSYNC=1`, `ENGINE_ANISOTROPY=1..16`, `ENGINE_VRS=0` |
| **Wejście** | `ENGINE_GAMEPAD=0` (bez padów) |
| **Cienie** | `ENGINE_SHADOW_FAR_INTERVAL=<klatki>`, `ENGINE_SHADOW_RECEIVER_CULL=0` |
| **Światło otoczenia** | `ENGINE_AO=0`, `ENGINE_AO_RADIUS`, `ENGINE_AO_STRENGTH`, `ENGINE_AMBIENT_SH=0`, `ENGINE_IBL=0`, `ENGINE_IBL_INTENSITY`, `ENGINE_IBL_INTERVAL` |
| **Światła lokalne** | `ENGINE_LIGHT_CLUSTERS=0` |
| **Obraz końcowy** | `ENGINE_TONEMAP=none\|aces\|agx`, `ENGINE_EXPOSURE`, `ENGINE_FXAA=0\|1`, `ENGINE_BLOOM=0`, `ENGINE_BLOOM_INTENSITY`, `ENGINE_BLOOM_THRESHOLD`, `ENGINE_BLOOM_KNEE` |
| **Ekran HDR** | `ENGINE_HDR=0\|1`, `ENGINE_HDR_PEAK=<nity>`, `ENGINE_HDR_PAPER_WHITE=<nity>` |
| **Śledzenie promieni** | `ENGINE_RAYTRACING=0`, `ENGINE_RT_SHADOWS=1`, `ENGINE_RT_GI=1`, `ENGINE_RT_REFLECTIONS=1`, `ENGINE_RT_SOFT_SHADOWS=0`, `ENGINE_RT_REACH=<zasięg>`, `ENGINE_RT_HIT_SKY=0..1` |
| **Odrzucanie i rysowanie** | `ENGINE_OCCLUSION=0`, `ENGINE_RENDER_CELLS=0`, `ENGINE_FRUSTUM_CULL=0`, `ENGINE_INSTANCING=0`, `ENGINE_STATIC_CHECK=<klatki>` |
| **Szczegóły siatek** | `ENGINE_LOD=0`, `ENGINE_LOD_SCALE`, `ENGINE_LOD_FADE=0`, `ENGINE_MESH_DETAIL=<piksele>`, `ENGINE_IMPOSTOR_DUMP=<katalog>`, `ENGINE_DISPLACEMENT=0` |
| **Teren** | `ENGINE_TESSELLATION=0`, `ENGINE_TERRAIN_EDGE_PIXELS` |
| **Niebo** | `ENGINE_SKY_HOUR`, `ENGINE_SKY_CLOUDS=0..1`, `ENGINE_SKY_STORM=0..1`, `ENGINE_SKY_LUT=0` |
| **Woda i mgła** | `ENGINE_OCEAN_WIND=prędkość[,kierunek[,rozbieg]]`, `ENGINE_OCEAN_SSR=0`, `ENGINE_FOG_SHADOWS=0`, `ENGINE_FOG_LIGHTS=<siła>` |
| **Podglądy** | `ENGINE_DEBUG_VIEW=1..15`, `ENGINE_AO_DEBUG=1`, `ENGINE_IBL_DEBUG=1`, `ENGINE_HDR_DEBUG=1`, `ENGINE_LIGHT_CLUSTERS_DEBUG=1`, `ENGINE_WIREFRAME=1` |
| **Pomiary** | `ENGINE_PROFILE=1`, `ENGINE_GPU_PROFILE=1`, `ENGINE_GPU_STATS=0`, `ENGINE_BENCHMARK=<s>`, `ENGINE_BENCHMARK_WARMUP`, `ENGINE_BENCHMARK_OUT`, `ENGINE_BENCHMARK_LABEL` |
| **Zrzut ekranu** | `ENGINE_SCREENSHOT=<plik.png>`, `ENGINE_SCREENSHOT_TIME=<s>` |
| **Diagnostyka** | `ENGINE_VALIDATION=0\|1`, `ENGINE_SYNC_VALIDATION=0\|1`, `ENGINE_ROBUSTNESS=0\|1\|2`, `ENGINE_DEBUG_LABELS=0`, `ENGINE_CRASH_TEST=segv\|abort\|throw` |
| **Sprzęt i pamięć podręczna** | `ENGINE_PIPELINE_CACHE=0\|<plik>`, `ENGINE_DISABLE_TRANSFER_QUEUE=1`, `ENGINE_SIMD=sse` |

---

## Debugowanie

### Walidacja

```bash
ENGINE_VALIDATION=1 ./bin/06_terrain_example 2>&1 | grep -i validation
```

Po zmianach w rendererze **zawsze** uruchom z walidacją i sprawdź log.
W Release zwykła walidacja jest wyłączona, bo zjadała ~90% czasu klatki na CPU;
Debug domyślnie włącza ją razem z `validate_sync` (i `syncval_shader_accesses_heuristic` - bez niego warstwa nie widzi,
co czytają i zapisują shadery). W Release sprawdzanie
synchronizacji włączysz przez `ENGINE_SYNC_VALIDATION=1`, a samą zwykłą walidację
zostawisz przez `ENGINE_VALIDATION=1 ENGINE_SYNC_VALIDATION=0`. Szczegóły i test GPU:
[Rozwiązywanie problemów](03_rozwiazywanie_problemow.md).

### Profiler

```bash
ENGINE_PROFILE=1 ./bin/10_settlers_example       # CPU + GPU
ENGINE_GPU_PROFILE=1 ./bin/10_settlers_example   # tylko GPU
```

Czasy CPU to sekcje (`update`, `render.cienie`, `render.gbuffer`,
`render.deferred`, `render.submit`, ...). Czasy GPU pochodzą z timestamp queries
i pojawiają się w linii `[profil GPU]` (cała klatka i przebiegi). Najpierw
znajdź wąskie gardło, potem optymalizuj.

### Raport awarii

Po crashu zajrzyj do `crash/<program>_<data>.log`. Zawiera miejsce awarii,
stos i ostatnie wpisy logu. Test: `ENGINE_CRASH_TEST=segv`.

### Build z sanitizerami

```bash
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DENGINE3D_SANITIZE=address -DENGINE3D_OUTPUT_DIR=$PWD/build-asan/bin
cmake --build build-asan -j11 && ctest --test-dir build-asan --output-on-failure
```

`address` (ASan + UBSan) łapie wyjścia poza tablicę, użycie zwolnionej pamięci i niezdefiniowane zachowanie.
`thread` (ThreadSanitizer, osobny katalog budowania) łapie wyścigi wątków - tylko w testach bez okna, bo nie
współpracuje ze sterownikiem NVIDIA (wewnętrzny błąd przy starcie).

---

## Zrzuty ekranu

```bash
./bin/10_settlers_example &
sleep 5
spectacle -a -b -n -o /tmp/zrzut.png
```

`spectacle -a` łapie **aktywne** okno — jeśli w tle działa inna gra, zrzut może
pokazać nie to. Sprawdź czas/stan.

---

## Zasady pracy z repo

* Komentarze w kodzie i komunikaty gry po polsku.
* Nowa funkcja gry = test w `tests_*.cpp` (wywołany z `runUiTestStep` w `app_tests.cpp`), wpis w `README.md`, `changelog.md`
  i pomoc w grze (`kControls`, `drawHelp`).
* Nie commituj bez wyraźnej prośby.
* Zasoby przydatne innym grom (GUI, ustawienia, szum, matematyka) trafiają do
  `engine/`, nie do przykładu.

---

## Checklist przed commitem

1. `cmake --build build -j11` — bez błędów i ostrzeżeń (`-Wall -Wextra`), `ctest --test-dir build -j6`.
2. `SETTLERS_UITEST=1 ./bin/10_settlers_example` — kilka razy (mapy losowe).
3. `SETTLERS_AUTOPLAY=900 SETTLERS_SPEED=24` — AI kończy partię.
4. `ENGINE_VALIDATION=1` na przykładzie, którego dotyczy zmiana.
5. Jeśli zmieniałeś renderer — sprawdź `[profil]`, czy nie ma regresji.
6. Zaktualizuj dokumentację modułu, którego dotyczy zmiana.

---

← [Nawigacja i AI: NavGrid (A*)](../5_gra/04_nawigacja_i_tlum.md) · [Spis treści](../README.md) · [Przykłady i przepis na własną grę](02_przyklady.md) →
