# Tekstury

Pliki: `engine/render/texture_asset_loader.*`, `renderer_textures.cpp`,
`engine/platform/image_loader.*` (SDL3_image), `engine/render/descriptor_layouts.*`,
`engine/core/types.h` (`TextureHandle`, filtry).

Tekstury przechodzą trzy etapy:

1. **Dekodowanie** pliku (BMP/TGA/DDS/KTX2) lub danych z pamięci → `TextureUploadData`
   (PNG/JPG dekoduje SDL3_image przez `platform/image_loader`),
2. **Utworzenie obrazu Vulkan** + kopiowanie danych + mipmapy,
3. **Rejestracja w tablicy bindless** → `TextureHandle` / indeks w shaderze.

---

## Formaty

| Format | Obsługa | Uwagi |
|---|---|---|
| **BMP** | 24-bit, nieskompresowany | proste, bez alfa; wiersze od dołu, padding 4 B |
| **TGA** | 24/32-bit, raw i RLE | kanał alfa, kompresja RLE |
| **DDS** | DXT1/BC1, DXT3/BC2, DXT5/BC3 | gotowe mipmapy w pliku, bez dekompresji na CPU |
| **KTX2** | przez opcjonalny libktx (`KTX::ktx`) | transkodowanie Basis do BC7/ETC2/RGBA; bez libktx jest wyjątek z podpowiedzią instalacji |
| **PNG/JPG** | SDL3_image (`platform/image_loader`) | dekodowane do RGBA8 i wysyłane przez `loadTextureFromRgba8` (np. tekstury glTF) |

DDS z mipmapami jest najszybszy: dane blokowe idą wprost do VRAM, GPU
dekompresuje sprzętowo. DDS bez mipmap jest dekodowany do RGBA8 na CPU,
a mipmapy generuje GPU (`vk::generateMipmaps`). Dla skompresowanych formatów BC
bez mipmap (np. KTX2 z `generateMipmaps = false`) renderer **nie** generuje
mipmap blitem — loguje ostrzeżenie i używa tylko poziomu 0.

`TextureAssetLoader` jest napisany ręcznie dla BMP/TGA/DDS (bez stb_image), żeby
pokazać strukturę nagłówków; KTX2 deleguje do libktx. Obsługuje też
`fromRgbaPixels(width, height, pixels)` dla danych generowanych w kodzie.

---

## Ładowanie

```cpp
Renderer* r = engine.getRenderer();

TextureHandle trawa = r->loadTexture("trawa", "assets/textures/trawa.dds", /*mirroredRepeat*/ true);
TextureHandle skala = r->loadTexture("skala", "assets/textures/skala.bmp");

// z pamięci (np. heightmapa terenu):
TextureHandle hm = r->loadTextureFromMemory("heightmap", dane, width, height);

// gotowe piksele RGBA8 (np. obraz z PNG/JPG albo glTF):
TextureHandle img = r->loadTextureFromRgba8("obraz", pikseleRgba, width, height, /*mirroredRepeat*/ false);
```

`loadTexture` obsługuje `.bmp`, `.tga`, `.dds` i `.ktx2`:

1. `TextureAssetLoader::load(path, physicalDevice)`,
2. `uploadTexture` → `VulkanImage::create2D` (obraz + alokacja VMA + widoki,
   RAII), staging `VulkanBuffer`, `vkCmdCopyBufferToImage`,
3. mipmapy (jeśli ich brak i format na to pozwala),
4. `VulkanSampler` przejmuje własność samplera, a `registerTextureInBindless`
   dopisuje wpis w `textures[]`,
5. zwraca `TextureHandle` (rejestruje w `AssetRegistry`).

PNG/JPG nie przechodzą przez `TextureAssetLoader::load` — `platform/image_loader`
dekoduje je SDL3_image do `ImageRgba`, a `loadTextureFromRgba8` wysyła piksele
przez `TextureAssetLoader::fromRgbaPixels` i dalej przez `uploadTexture`.

Obraz i sampler są właścicielami RAII. Po podmianie tekstury stara generacja
trafia do `retireTexture` i jest zwalniana dopiero po potwierdzeniu przez
timeline oraz podmianie deskryptorów wszystkich slotów — bez `vkDeviceWaitIdle`
(szczegóły: [Backend Vulkan 1.4](01_backend_vulkan.md), [Vulkan od podstaw na kodzie tego silnika](../1_podstawy/02_vulkan_od_podstaw.md)).

### `mirroredRepeat`

Dla terenu i dużych powierzchni włączane, żeby szew kafelkowania nie był widoczny.
Dla GUI/UI — `false` (zwykle `ClampToEdge`).

### `disableAlpha`

Wymusza pełną nieprzezroczystość (przydatne, gdy BMP/TGA ma śmieciowy kanał alfa).

---

## Filtrowanie i adresowanie

```cpp
engine.getRenderer()->setTextureFilter(TextureFilter::Anisotropic16x);
```

| `TextureFilter` | Efekt |
|---|---|
| `Nearest` | pikselowy retro look |
| `Linear` | wygładzanie |
| `Trilinear` | linear + mipmapy |
| `Anisotropic2x..16x` | najlepsza jakość skośnych powierzchni |

Adresowanie (`AddressMode`): `Repeat`, `MirroredRepeat`, `ClampToEdge`.
Sampler jest tworzony razem z obrazem; `vk::createSampler` i
`vk::createClampSampler(device, filtr)` zwracają uchwyt, który przejmuje
`VulkanSampler` (RAII, zwalniany po potwierdzeniu użycia przez timeline).
Shadery czytają wszystkie tekstury jednym samplerem - `globalSampler`, czyli samplerem elementu 0 (domyślna tekstura 1x1).
Dlatego powstaje on z `vk::kAllMipLevels`: z limitem jednego poziomu każda tekstura miałaby dostępne tylko dwie największe
mipmapy i daleki teren by migotał. Mipmapy uśredniają też alfę, więc próg wycinania liści idzie przez `cutoutAlpha`
(`shared/material/cutout.slang`), która podnosi alfę o 12% na poziom - korona zachowuje gęstość z daleka.

Nie niszcz samplera ręcznie, jeśli należy do `TextureResources`.

---

## Tekstury domyślne

Renderer tworzy cztery tekstury 1×1 (bez bufora pośredniego, hostImageCopy):

| Nazwa | Zawartość |
|---|---|
| `"default"` | biała (albedo bez tekstury) |
| `"default_normal"` | płaska normalna `(0.5, 0.5, 1)` |
| `"default_orm"` | ORM (1, 1, 1): shader mnoży ją przez `roughnessFactor` i `metallicFactor`, więc bez tekstury decydują same współczynniki |
| `"default_black"` | czarna (emissive) |

Dzięki nim shader zawsze ma poprawny sampler — brak tekstury w materiale nie
kończy się błędem ani odczytem pustego deskryptora.

---

## Bindless i podmiana w locie

Bindless oznacza tu dużą tablicę deskryptorów tekstur, z której shader wybiera
zasób indeksem. Ogranicza wiązanie zestawów tekstur między obiektami.
Nie usuwa globalnego zestawu deskryptorów ani draw calli. `TextureHandle`
identyfikuje zasób w rejestrze, a renderer mapuje go na indeks tej tablicy.
Wyjaśnienie deskryptorów, flag i czasu życia:
[Vulkan od podstaw na kodzie tego silnika](../1_podstawy/02_vulkan_od_podstaw.md).

```plantuml
@startuml
title Podmiana tekstury bez vkDeviceWaitIdle
start
:nowa tekstura gotowa na GPU;
:queueDescriptorWrite(index, view, sampler, layout);
note right
  zapis trafi do setu klatki,
  gdy timeline potwierdzi zakończenie tej klatki
end note
:retireTexture(stary obraz);
:po zakończeniu zgłoszeń i podmianie wszystkich setów\napplyDescriptorWrites usuwa wpis z retiredTextures_;
stop
@enduml
```

`applyDescriptorWrites()` aktualizuje wszystkie sloty, których pracę zakończyło GPU,
bez blokowania CPU. Działa również przed pominięciem renderowania zminimalizowanego
okna. `queueDescriptorWrite` odkłada zapis na **każdy** set; stare zasoby zwalniamy
po osiągnięciu wartości timeline i potwierdzeniu podmian wszystkich deskryptorów.

**Nie używaj `vkDeviceWaitIdle`** do podmiany tekstury — zablokujesz GPU i CPU
na całą klatkę.

---

## Kopiowanie z CPU (hostImageCopy)

Dla obrazów generowanych co klatkę (minimapa, mgła wojny) nie ma sensu staging
ani polecenia GPU:

```cpp
VulkanImage img = VulkanImage::create2D(context, width, height, 1, VK_FORMAT_R8G8B8A8_UNORM,
                                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_HOST_TRANSFER_BIT);
vk::hostTransitionToCopyLayout(device, img.handle());
vk::hostCopyToImage(device, img.handle(), pixels, width, height);
```

Wymagania:

* `VK_IMAGE_USAGE_HOST_TRANSFER_BIT`,
* układ `vk::hostCopyLayout()`,
* obraz nie jest w danej chwili czytany przez GPU.

Mgła wojny ma **osobny obraz na każdą klatkę w locie**, więc CPU pisze do tej,
której GPU właśnie nie czyta. GUI (minimapa) robi tak samo.

---

## Mipmapy

`vk::generateMipmaps(cmd, image, width, height, mipLevels)`:

* poziom 0 jest w `TRANSFER_DST`,
* każdy kolejny powstaje przez `vkCmdBlitImage` (zmniejszenie o połowę),
* na końcu wszystkie poziomy są w `SHADER_READ_ONLY_OPTIMAL`.

Mipmapy zmniejszają migotanie odległych tekstur i poprawiają wydajność cache.
DDS z gotowymi mipmapami nie wymaga tego kroku. `vkCmdBlitImage` nie obsługuje
formatów skompresowanych — dla BC bez mipmap renderer loguje ostrzeżenie
(„używam tylko poziomu 0”) i nie wywołuje `generateMipmaps`.

---

## Tekstury w `10_settlers`

* warstwy terenu: trawa, piasek, skała, śnieg (DDS),
* maski warstw: DDS w skali szarości,
* minimapa: obraz RGBA tworzony z danych mapy (`GuiMgr::createImage`),
* mgła wojny: `R8` aktualizowana z CPU.

Tekstury materiałów są przekazywane jako indeksy bindless w rekordzie materiału,
a indeks mgły wojny jest w UBO. Obrazki GUI mają własny push descriptor
(`createPushSamplerSetLayout`).
Kod gry nie musi sam wiązać zestawów Vulkan dla każdego obiektu.

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| tablica bindless | osobny zestaw deskryptorów na materiał | zmiana materiału to zmiana liczby; bez tego nie byłoby serii instancji z różnymi materiałami ani promieni RT, które czytają teksturę dowolnego trafienia |
| BC1/BC3 z mipmapami w pliku | RGBA8 | 4-8 razy mniej pamięci, a karta czyta je bez rozpakowywania; mniej pamięci to też szybsze próbkowanie |
| jeden wspólny sampler | sampler przy każdej teksturze | shader podaje tylko numer tekstury; ceną jest wspólny sposób filtrowania i powtarzania |
| własne loadery BMP/TGA/DDS | biblioteka do wszystkiego | te nagłówki mają kilkadziesiąt bajtów i dobrze uczą, czym jest plik graficzny; PNG/JPG (kompresja) robi SDL3_image |
| odłożone zwalnianie | `vkDeviceWaitIdle` | czekanie na kartę zatrzymuje obraz na całą klatkę |

**Dlaczego mipmapy przyspieszają?** Bez nich sąsiednie piksele dalekiego terenu czytają teksele odległe w pamięci o tysiące bajtów i każdy odczyt chybia pamięć
podręczną. Poziom dobrany do odległości sprawia, że sąsiednie piksele czytają sąsiednie teksele - obraz mniej migocze *i* powstaje szybciej.

---

## Pułapki

* **BMP 32-bit nie jest obsługiwany** — tylko 24-bit. Użyj TGA/DDS dla alfa.
* **DDS z nieobsługiwaną kompresją** (np. BC7) — loader DDS rzuci wyjątek;
  wspierane są DXT1/3/5. KTX2 może po transkodowaniu oddać BC7 — sprawdzany jest
  format i wsparcie GPU.
* **`mirroredRepeat` na GUI** — tekst wygląda dziwnie przy krawędziach; użyj
  `ClampToEdge`.
* **Brak mipmap + minifikacja** — migotanie i aliasing. Włącz `generateMipmaps`
  (dla nieskompresowanych) albo dostarcz gotowe mipmapy; blity nie działają na BC.
* **Aktualizacja tekstury w trakcie klatki** — poczekaj na wartość timeline lub użyj
  hostImageCopy z osobną kopią na klatkę.
* **Zbyt wiele unikalnych tekstur** — limit `kBindlessTextureCount = 1024`
  (`descriptor_layouts.h`). `ensureBindlessIndex` rzuca wyjątek po przekroczeniu,
  a indeksy nie są odzyskiwane — zwolnij nieużywane tekstury świadomie.

---

← [Materiały, potoki i shadery](12_materialy.md) · [Spis treści](../README.md) · [Wydajność: poziomy jakości, pomiary i słabsze karty](14_wydajnosc.md) →
