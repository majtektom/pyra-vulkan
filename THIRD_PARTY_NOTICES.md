# Licencje i podziękowania

Projekt **engine3d (pyra-vulkan)** jest dostępny za darmo na licencji **MIT**
(plik [LICENSE](LICENSE)). Licencja MIT obejmuje **kod silnika i przykłady
napisane na potrzeby tego projektu**. Nie obejmuje automatycznie bibliotek
firm trzecich, czcionek, modeli 3D, tekstur, muzyki ani efektów dźwiękowych —
te mają własne licencje opisane poniżej.

---

## 1. Kod firm trzecich

| Biblioteka | Wersja | Licencja | Miejsce / sposób użycia |
|---|---|---|---|
| Vulkan-Headers + Vulkan-Loader | 1.4.350 (system) | Apache-2.0 (część plików MIT) | `find_package(Vulkan)`, linkowane dynamicznie |
| SDL3 | 3.4.20 (system) | Zlib | okno, wejście, audio, Vulkan surface |
| SDL3_image | 3.4.8 (system) | Zlib | `engine/platform/image_loader`, PNG/JPG |
| SDL3_ttf | 3.2.2 (system) | Zlib (z FreeType i HarfBuzz — ich licencje w pakiecie systemowym) | rasteryzacja czcionek |
| nlohmann/json | 3.12.0 (system) | MIT | ustawienia, mapy, zapisy gry |
| tinygltf | v2.9.* | MIT | `engine/object/gltf/tiny_gltf.h` |
| base64 (w tinygltf) | — | Zlib-podobna (René Nyffenegger) | osadzone w `tiny_gltf.h` |
| dlib URI decode (w tinygltf) | — | Boost Software License 1.0 | osadzone w `tiny_gltf.h` |
| stb_vorbis | 1.22 | MIT **lub** public domain (wybieramy public domain) | `engine/feature/audio/stb_vorbis.c` |
| Vulkan Memory Allocator (VMA) | 3.4.0-development | MIT | `engine/render/backend/vk_mem_alloc.h` |
| KTX-Software / libktx | 5.0.0-rc2 | Apache-2.0 | opcjonalne `.ktx2`; `third_party/KTX-Software-*` lub biblioteka systemowa |

Uwagi:

- `tiny_gltf.h` domyślnie potrafi używać `nlohmann/json.hpp` oraz `stb_image.h`.
  W naszym kodzie `stb_image` jest wyłączony makrami
  `TINYGLTF_NO_STB_IMAGE` / `TINYGLTF_NO_STB_IMAGE_WRITE`, a obrazy glTF
  dekoduje SDL3_image.
- `libktx` jest opcjonalne. Jeśli jest linkowane z paczki
  `third_party/KTX-Software-*`, obowiązuje licencja Apache-2.0 oraz licencje
  bibliotek zależnych (m.in. zstd, Basis Universal) — pełny zestaw znajduje się
  w repozytorium KTX-Software.
- Pełne teksty licencji MIT, Apache-2.0 i Zlib znajdują się w nagłówkach
  odpowiednich plików źródłowych oraz w katalogu `LICENSES/`. Przy publikacji
  binarki należy dołączyć `LICENSE`, ten plik, `LICENSES/Apache-2.0.txt`
  i `LICENSES/Zlib.txt`.

### Narzędzia budowania (nie są linkowane ani dystrybuowane)

| Narzędzie | Licencja | Rola |
|---|---|---|
| `glslangValidator` | BSD-3-Clause oraz licencje komponentów (BSD-2, Apache-2.0, GPL-3.0-or-later — patrz pakiet `glslang-tools`) | kompilacja HLSL → SPIR-V |
| `dxc` (opcjonalny) | Apache-2.0 z wyjątkiem LLVM (wg repozytorium DirectXShaderCompiler) | alternatywna kompilacja HLSL |
| CMake, GCC/Clang, ninja/make | własne licencje open source | budowanie projektu |

---

## 2. Czcionki

W `assets/fonts/` jest **Liberation Serif Regular**:

| Plik | Licencja | Źródło |
|---|---|---|
| `LiberationSerif-Regular.ttf` | **SIL Open Font License 1.1** | Liberation Fonts 2.1.5, https://github.com/liberationfonts/liberation-fonts/releases/tag/2.1.5 |

Czcionka ma polskie znaki (Latin Extended-A: ą, ć, ę, ł, ń, ó, ś, ź, ż) i jest
metrycznie zgodna z Times New Roman. Pełny tekst licencji:
[`LICENSES/OFL-1.1.txt`](LICENSES/OFL-1.1.txt); szczegóły i suma kontrolna:
[`assets/fonts/README.md`](assets/fonts/README.md).

Dawne pliki `times.ttf`, `comic.ttf` i `l_10646.ttf` (Monotype, Microsoft,
Bigelow & Holmes) zostały **usunięte** — były czcionkami własnościowymi
i nie mogły być rozpowszechniane z projektem.

---

## 3. Modele 3D

| Zasób | Licencja | Autor / źródło |
|---|---|---|
| `assets/models/gLTF/CesiumMan/**` | **CC BY 4.0** (wymagana atrybucja) + warunki znaku Cesium | Cesium, Khronos glTF Sample Models; `assets/models/gLTF/CesiumMan/README.md` |
| `assets/models/gLTF/toycar/bin/ToyCar.glb` | **CC0 1.0** | Guido Odendahl; materiały: Eric Chadwick (informacja w glTF `asset.copyright`) |
| `assets/models/gLTF/animated-robot/Robot.glb` | **CC0 1.0** | Quaternius; `assets/models/gLTF/animated-robot/License.txt` |
| `assets/models/gLTF/goblin/goblin.glb` | **CC0 1.0 Universal** | AutoSprite, https://www.autosprite.io/free-3d-models/goblin; `assets/models/gLTF/goblin/LICENSE.txt` |
| `assets/models/gLTF/hooded-blade/hooded-blade.glb` | **CC0 1.0 Universal** | AutoSprite, https://www.autosprite.io/free-3d-models/hooded-blade; `assets/models/gLTF/hooded-blade/LICENSE.txt` |
| `assets/models/gLTF/SheenWoodLeatherSofa.glb` | **CC BY 4.0** (wymagana atrybucja) | © 2024 Darmstadt Graphics Group GmbH, zmiany: Eric Chadwick; oryginał: Fran Calvente (CC0, Polyhaven) — informacja w glTF `asset.copyright` |
| `assets/models/md2/goblin/**` | **brak udokumentowanej licencji** | Quake II MD2; brak pliku licencji w katalogu |
| `assets/models/3ds/**` | **brak udokumentowanej licencji** | stare modele 3DS i tekstury DDS |
| `assets/models/md2/{Ogro,droideka,q2mdl-*,Sodf8,faerie,sydney,zolnierz}` | **brak jednoznacznej licencji**; pliki `*.txt` zawierają autorów i prośby o kredyt, ale nie wolne licencje | autorzy opisani w plikach `*.txt` w podkatalogach |
| `assets/models/gLTF/{Suzanne,DiffuseTransmissionPlant.glb,pixellabs-glb-3347.glb}` | **brak udokumentowanej licencji**; nieużywane przez obecne przykłady | do weryfikacji lub usunięcia |

Uwagi:

- `CesiumMan` wymaga atrybucji: Cesium / Khronos glTF Sample Models, licencja
  CC BY 4.0. Nie usuwaj informacji o autorze z dokumentacji.
- `SheenWoodLeatherSofa.glb` wymaga atrybucji CC BY 4.0. Informacja o autorach
  jest w polu `asset.copyright` w pliku GLB; zachowaj ją przy dystrybucji.
- Katalogi modeli MD2 zawierają też pliki `.wav` i tekstury PCX; ich licencje
  są tak samo nieudokumentowane jak modele.

---

## 4. Muzyka i efekty dźwiękowe

| Zasób | Licencja | Autor / źródło |
|---|---|---|
| `assets/sound/settlers/music/*.ogg` | **CC0 1.0** | RandomMind, OpenGameArt.org — szczegóły w `assets/sound/settlers/CREDITS.md` |
| `assets/sound/settlers/sfx/*.ogg` | **CC0 1.0** | Kenney (kenney.nl) — `assets/sound/settlers/LICENSE_kenney.txt` |
| `assets/models/md2/**/*.wav` | **brak udokumentowanej licencji** | dźwięki dołączone do starych modeli MD2; nieużywane |

Dokładny podział muzyki i SFX w `10_settlers` znajduje się w
`assets/sound/settlers/CREDITS.md`. Oryginalne pliki WAV zostały
przekonwertowane do Ogg Vorbis (`ffmpeg`, `-q:a 4`); konwersja nie zmienia
licencji utworów.

---

## 5. Pełne teksty licencji

- MIT: [LICENSE](LICENSE) (nasz kod) oraz nagłówki `tiny_gltf.h`,
  `vk_mem_alloc.h`, `nlohmann/json.hpp`.
- stb_vorbis: tekst obu wariantów (MIT i public domain) na końcu
  `engine/feature/audio/stb_vorbis.c`.
- Apache-2.0: [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)
  (Vulkan, KTX-Software).
- Zlib: [LICENSES/Zlib.txt](LICENSES/Zlib.txt) (SDL3, SDL3_image, SDL3_ttf).
- SIL OFL 1.1: [LICENSES/OFL-1.1.txt](LICENSES/OFL-1.1.txt) (Liberation Serif).
- CC0 1.0: https://creativecommons.org/publicdomain/zero/1.0/
- CC BY 4.0: https://creativecommons.org/licenses/by/4.0/
- Boost 1.0: https://www.boost.org/LICENSE_1_0.txt (fragment URI decode w tinygltf).
