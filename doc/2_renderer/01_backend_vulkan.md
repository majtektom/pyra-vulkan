# Backend Vulkan 1.4

Pliki: `engine/render/backend/*`, `engine/render/vulkan_util.*`,
`engine/render/pipeline_builder.*`, `engine/render/descriptor_layouts.*`.

Silnik wymaga **Vulkan 1.4** i używa jego funkcji wprost — nie ma ścieżek
zapasowych dla 1.3. To świadoma decyzja edukacyjna: jeden nowoczesny sposób,
mniej kodu, mniej błędów.

Jeśli uczysz się tych pojęć, zacznij od
[Vulkan od podstaw](../1_podstawy/02_vulkan_od_podstaw.md): CPU/GPU, swapchain, sloty klatek,
timeline/semafory WSI, dobór barier, deskryptory i bindless. Poniżej jest opis API
i organizacji backendu w tym repozytorium.

---

## 0. Struktury backendu — co to jest

| Struktura | Co to jest | Do czego służy |
|---|---|---|
| `VulkanContext` | Właściciel instancji, karty, urządzenia, kolejek i VMA | Wybiera GPU, tworzy surface/device, udostępnia uchwyty |
| `VulkanSwapchain` | Zestaw obrazów koloru + głębi | `acquireNextImage`/`present`, przebudowa po resize |
| `VulkanBuffer` | Bufor + alokacja VMA (RAII) | `createDeviceLocal` (staging), `upload`/`uploadAt`, `handle` |
| `VulkanImage` / `VulkanSampler` | RAII na obraz (VMA + widoki) i sampler | `create2D`/`create3D`, `createView`; sprzątanie po potwierdzeniu użycia przez timeline |
| `QueueTimeline` | Rosnący licznik zgłoszeń kolejki | Wartości zgłoszeń, czekanie CPU bez fences, osobna oś transferu |
| `GpuProfiler` | Timestamp queries na sloty klatek | Czasy GPU (`ENGINE_GPU_PROFILE=1`), odczyt po timeline |
| `ValidationConfig` / `ValidationDiagnostics` | Wybór walidacji i licznik błędów | `validate_sync`, raport po `cleanup()` |
| `ImageBarrier` | Opis jednej bariery synchronization2 | Czytelne przejścia layoutu i zależności etapów |
| `TextureUploadData` | Zdekodowane piksele, format, regiony kopiowania | Wynik loadera tekstur, wejście uploadu |
| `GraphicsPipelineBuilder` | Helper tworzący `VkPipeline` | Podajesz tylko różnice od domyślnych ustawień |
| `ShaderModule` | RAII na moduł SPIR-V | Ładuje `.spv` i zwalnia go po zbudowaniu potoku |
| `VulkanPipeline` | Para `VkPipeline` + `VkPipelineLayout` | Gotowy potok; set 0 binduje `DrawBindCache` w `packet_draw.cpp` |

### `GraphicsPipelineBuilder` — co to właściwie jest

To **nie jest obiekt rysowany co klatkę** ani menedżer zasobów. To helper
używany **raz, przy tworzeniu potoku**. Potok graficzny (`VkPipeline`) jest
niezmiennym opisem całego stanu rysowania: shaderów, formatu wierzchołków,
topologii, rasteryzacji, testu głębokości, blendingu i formatów celów.
W czystym Vulkanie to ~120 linii struktur, w których łatwo pominąć pole.

Builder:

* ustawia rozsądne wartości domyślne (trójkąty, cull BACK, depth LESS,
  dynamiczny viewport/scissor, brak blendingu),
* pozwala dopisać tylko to, co wyjątkowe (np. `depthClamp`, `BlendMode::Alpha`,
  teselacja, drugi bufor wierzchołków),
* może zbudować kilka wariantów z tego samego kodu (cień słońca i cień światła
  lokalnego),
* żyje tylko w funkcji `create*Pipeline` — po `build()` można go zniszczyć.

Czego nie robi: nie alokuje pamięci, nie tworzy deskryptorów, nie binduje
potoku i nie nagrywa komend. `VkPipeline` trzeba jawnie zniszczyć w `cleanup`.

Powiązania:

```text
ShaderModule ─┐
vertex input  ├──> GraphicsPipelineBuilder ──> VkPipeline ──> VulkanPipeline
stany/formaty ┘                                              (pipeline + layout)
                                                                    │
                                                          MaterialCompiler (cache)
                                                                    │
                                                          MaterialInstance (getPipeline)
                                                                    │
                                                          packet_draw (DrawBindCache)
```

---

## 1. Inicjalizacja

```plantuml
@startuml
title VulkanContext: initialize + createSurface
start
:initialize: createInstance\n(Vulkan 1.4, debug messenger);
:Engine: createSurface(SDL3);
:pickPhysicalDevice;
note right
  wymagane: Vulkan 1.4, swapchain,
  dynamicRendering, synchronization2,
  timelineSemaphore, descriptorIndexing,
  pushDescriptor, hostImageCopy,
  formaty R8/RGBA8, teselacja (opcjonalnie),
  depthClamp (opcjonalnie)
  karta dedykowana ma pierwszeństwo
end note
:createLogicalDevice;
:createCommandPool;
:VmaAllocatorCreate;
stop
@enduml
```

`initialize` loguje używaną wersję API i powód pominięcia każdej karty. Gdy
zabraknie Vulkan 1.4, program kończy się czytelnym błędem, a nie losowym
crash em.

### Włączane cechy

| Cecha | Do czego |
|---|---|
| `dynamicRendering` | `vkCmdBeginRendering` zamiast `VkRenderPass`/framebufferów |
| `synchronization2` | bariery `vkCmdPipelineBarrier2`, czytelne etapy/dostępy |
| `timelineSemaphore` | synchronizacja GPU-CPU i zakończenie uploadów |
| `descriptorIndexing` | tablica tekstur bindless (1024 sloty) |
| `pushDescriptor` | deskryptory podawane w buforze komend (G-Buffer, kości, GUI) |
| `hostImageCopy` | kopiowanie pikseli z CPU prosto do obrazu (mgła wojny, minimapa) |
| teselacja | teren (opcjonalna, sprawdzana) |
| `depthClamp` | kaskady słońca (opcjonalny) |
| `robustness2` (KHR, zapasowo EXT) | `nullDescriptor` + `robustImageAccess2`: odczyt poza obrazem i pusty deskryptor = 0 zamiast zawieszenia; `ENGINE_ROBUSTNESS=0` wyłącza, `=2` dodaje `robustBufferAccess2` (bufory, szukanie błędów indeksów) |

---

## 2. Swapchain i klatki w locie

`VulkanSwapchain` trzyma obrazy koloru i osobne obrazy głębokości (jeden na
obraz swapchaina). `Renderer` ma `kMaxFrames = 3` klatki w locie — wartość
pochodzi z `kFramesInFlight` w `engine/core/types.h` (`Renderer::kMaxFrames = kFramesInFlight`).

```text
CPU przygotowuje klatkę N+2, GPU rysuje N, prezentacja pokazuje N-1
```

Dzięki temu CPU nie czeka na GPU po każdej klatce. Przed ponownym użyciem slotu
CPU czeka tylko na jego wartość osi timeline (`vkWaitSemaphores`), a nie na
zakończenie całego GPU.

Po zmianie rozmiaru okna `recreateSwapChain` niszczy i tworzy swapchain oraz
obrazy zależne (G-Buffer, kopia sceny). Nie rób tego w trakcie nagrywania komend.

---

## 3. Synchronizacja

Synchronizacja GPU-CPU zawsze korzysta z `vk::QueueTimeline` i `vkQueueSubmit2`.
Jedna oś kolejki graficznej ma rosnący licznik uploadów i renderowania. Każdy slot klatki zapamiętuje
swoją wartość, a CPU czeka na nią przez `vkWaitSemaphores` przed ponownym użyciem
zasobów. Upload siatek odpytuje oś swojej kolejki (osobny `transferTimeline()`, a bez
niej tę samą `graphicsTimeline()`) bez blokowania CPU — szczegóły w §5.

* `imageAvailableSemaphores_[frame]` — binarny semafor acquire, wymagany przez WSI,
* `presentReadySemaphores_[imageIndex]` — binarny semafor prezentacji, per obraz,
* `VulkanContext::graphicsTimeline()` i `timelineCounters_[frame]` — zakończenie pracy danego slotu.

Nie ma trybów Standard/Off ani fences. V-Sync ustawia `PresentMode`.

---

## 4. Pamięć — VMA i właściciele RAII

Silnik używa **Vulkan Memory Allocator (VMA)** dla buforów i obrazów.
`VulkanBuffer` (`render/backend/vulkan_resources.h`):

```cpp
// Bufor widoczny dla CPU (np. UBO, siatka zmieniana co klatkę):
VulkanBuffer buf(context, size, usage, properties);
buf.upload(dane, size);
buf.uploadAt(offset, dane, size);   // zapis fragmentu (np. slot kości)

// Bufor DEVICE_LOCAL wypełniony z CPU: staging + jednorazowe polecenie + bariera.
auto gpu = VulkanBuffer::createDeviceLocal(context, dane, size, usage);
VkBuffer handle = gpu->handle();
```

Typ pamięci dobiera VMA, a wypełnianie bufora urządzenia robi `VulkanBuffer::createDeviceLocal` (albo partia stagingu
`MeshManager`). `handle()` zwraca `VkBuffer` do barier i rysowania.

* `DEVICE_LOCAL` — pamięć lokalna urządzenia. Statyczne siatki silnika są
  wypełniane przez staging. Sam ten bit nie wyklucza `HOST_VISIBLE` na sprzęcie,
  który udostępnia obie właściwości jednocześnie.
* `HOST_VISIBLE | HOST_COHERENT` — CPU mapuje bezpośrednio. Używana do UBO i
  siatek zmienianych co klatkę (`updateMesh`).

`VmaAllocator` dobiera typ pamięci i dzieli duże bloki dla zasobów używających
VMA. `VulkanImage` posiada `VkImage`, jego alokację VMA i wszystkie utworzone
widoki. Tworzenie upraszczają `VulkanImage::create2D`/`create3D`, a widoki —
`createView(aspect, viewType = VK_IMAGE_VIEW_TYPE_2D, ...)`. Obraz niszczy
najpierw widoki, a potem obraz i alokację. Dotyczy to tekstur,
G-Buffera, głębi, cieni, kopii sceny oraz obrazów GUI, fontów i mgły.
Obrazy koloru dostarczone przez swapchain nie należą do VMA; ich widoki są objęte
RAII, a osobne obrazy głębi swapchaina tworzy VMA. `VulkanImage` nie czeka na
GPU — tekstury używane przez renderer muszą zostać przeniesione do kolejki
odroczonego zwalniania chronionej wartością timeline.

---

## 5. Uploady siatek na kolejce transferowej

`MeshManager::loadMesh` przygotowuje staging na CPU, a `flushUploads` zbiera kopie
siatek w partię. Jeśli GPU udostępnia osobną rodzinę transferową, kopie trafiają
na tę kolejkę; oś timeline transferu sygnalizuje koniec partii. Krótkie zgłoszenie
na kolejce grafiki czeka na tę wartość i przejmuje własność buforów przez bariery
release/acquire, zanim render zacznie ich używać. Staging żyje do potwierdzenia
zakończenia przez timeline grafiki. Bez osobnej rodziny działa poprzednia ścieżka
na kolejce graficznej.

To asynchroniczne względem CPU i wcześniejszych zgłoszeń grafiki, ale wczytanie
pliku, przygotowanie `MeshData` oraz zapis stagingu nadal odbywają się w wątku
wywołującym `loadMesh`. `MeshManager::uploadStats()` udostępnia liczbę partii,
wysłane bajty i czas od wysłania do wykrycia zakończenia (to opóźnienie hosta,
nie sam czas wykonania GPU). Osobna kolejka może nie przyspieszyć renderowania;
porównuj te liczniki i czas klatek na docelowych kartach.
`ENGINE_DISABLE_TRANSFER_QUEUE=1` wymusza ścieżkę graficzną jako punkt odniesienia.

## 6. Bariery (synchronizacja 2)

Bariery obrazów opisuje `vk::ImageBarrier` z nazwanymi polami:

```cpp
vk::imageBarrier(cmd, {
    .image     = img,
    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    .srcStage  = VK_PIPELINE_STAGE_2_NONE,
    .srcAccess = VK_ACCESS_2_NONE,
    .dstStage  = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
});
```

Bariera mówi: „zanim etap `dstStage` zacznie `dstAccess`, muszą skończyć się
zapisy `srcAccess` z etapów `srcStage`; przy okazji zmień układ obrazu”.
Pola czyta się jak zdanie — to główna zaleta synchronization2.

Wiele obrazów naraz: `vk::imageBarriers(cmd, tablica, count)` — jedno polecenie.
Bufory: `vk::memoryBarrier(cmd, srcStage, srcAccess, dstStage, dstAccess)`.

### Najczęstsze przejścia

| Z | Do | Kiedy |
|---|---|---|
| `UNDEFINED` | `COLOR_ATTACHMENT_OPTIMAL` | pierwsze użycie obrazu w klatce (clear) |
| `COLOR_ATTACHMENT_OPTIMAL` | `SHADER_READ_ONLY_OPTIMAL` | G-Buffer po zapisie, przed deferred |
| `COLOR_ATTACHMENT_OPTIMAL` | `TRANSFER_SRC_OPTIMAL` | kopia koloru sceny |
| `DEPTH_STENCIL_ATTACHMENT_OPTIMAL` | `DEPTH_STENCIL_READ_ONLY_OPTIMAL` | przezroczyste/ocean próbkują głębię |
| `TRANSFER_DST_OPTIMAL` | `SHADER_READ_ONLY_OPTIMAL` | tekstura po kopii |

---

## 7. Push descriptors

W Vulkanie 1.4 deskryptory można podać **wprost w buforze komend**, bez puli i
setów na każdą klatkę:

```cpp
VkDescriptorImageInfo images[4] = { ... };
vk::pushImageSamplers(cmd, layout, /*set*/ 1, images, 4);
vkCmdDraw(cmd, 3, 1, 0, 0);
```

Stosowane w:

* przebiegu deferred — 4 tekstury G-Buffera + mapa cieni (set 1),
* animacji szkieletowej — macierze kości (set 1, `pushBoneMatrices`),
* GUI i tekście — sampler obrazu (`createPushSamplerSetLayout`).

Layouty push descriptorów tworzą wspólne funkcje z
`engine/render/descriptor_layouts.*` (`createBoneDescriptorSetLayout`,
`createPushSamplerSetLayout`); renderer i `MaterialCompiler` nie mają już
własnych kopii layoutu set 0. Layout potoku musi mieć flagę
`VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT`. Dla tych setów nie ma
`vkUpdateDescriptorSets` ani `vkCmdBindDescriptorSets`.

---

## 8. Bindless

Set 0 jest wspólny dla wszystkich shaderów:

* binding 0 — UBO klatki (`GlobalUBO` z `renderer_impl.h`),
* binding 1 — tablica tekstur z samplerami (`textures[]`),
* binding 2 — mapa cieni (tekstura + sampler porównujący),
* binding 3 — dane instancji (macierze i przejścia LOD),
* binding 4 — mapa otoczenia do odbić (IBL),
* binding 5 — bufor materiałów klatki,
* binding 6 i 7 — światła sceny i listy świateł w klastrach.

Layout setu 0 tworzy `createFrameDescriptorSetLayout(device, count)` z
`engine/render/descriptor_layouts.h` — tej samej funkcji używa `Renderer` i
`MaterialCompiler`. Indeksy tekstur leżą w rekordzie materiału, a push
constants niosą numer tego rekordu. Dzięki temu jeden set obsługuje wszystkie tekstury i nie trzeba
rebindować deskryptorów między obiektami. Limit:
`kBindlessTextureCount = 1024` (`kMaxBindlessTextures` to ta sama wartość w
`renderer_impl.h`).

Tekstury dołączane są w `Renderer::registerTextureInBindless` (niżej:
`ensureBindlessIndex` i `writeBindlessImage`); podmiana w locie używa
`queueDescriptorWrite(index, view, sampler, layout)` (per klatka), a stare obrazy
trafiają do `retireTexture` (zwalniane po zakończeniu zgłoszeń i podmianie
deskryptorów wszystkich slotów). Po przekroczeniu 1024 tekstur
`ensureBindlessIndex` rzuca `std::runtime_error` z nazwą tekstury.

---

## 9. `GraphicsPipelineBuilder`

Ręczne wypełnianie `VkGraphicsPipelineCreateInfo` to ~120 linii. Builder podaje
sensowne domyślne wartości:

* `TRIANGLE_LIST`, wypełnianie, cull BACK, przód CCW,
* test i zapis głębokości `LESS` (gdy podano format),
* brak blendingu, brak MSAA,
* viewport i scissor jako stan dynamiczny.

```cpp
const vk::ShaderModule vert(device, "bin/shaders/skybox/skybox.vert.spv");
const vk::ShaderModule frag(device, "bin/shaders/skybox/skybox.frag.spv");

layout_ = vk::createPipelineLayout(device, {descriptorSetLayout}, sizeof(Push),
                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   "skybox");

pipeline_ = vk::GraphicsPipelineBuilder()
    .shaders(vert, frag)
    .vertexInput(Vertex::bindingDescription(),
                 vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
    .topology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP)
    .cull(VK_CULL_MODE_NONE)
    .depth(true, false, VK_COMPARE_OP_LESS_OR_EQUAL)
    .colorFormat(colorFormat)
    .depthFormat(depthFormat)
    .build(device, layout_, "skybox");
```

`filterVertexAttributes` usuwa z opisu atrybuty, których shader nie czyta
(kompilator je wyciął) — inaczej walidacja zgłasza ostrzeżenia wydajnościowe.

Mieszanie: `vk::BlendMode::Opaque/Alpha/Premultiplied/Additive` albo
`customBlend`. Teselacja: `.patches(3)` + etapy hull/domain przez `.shader(...)`.
Drugi bufor wierzchołków (kości, instancje) — kolejne `.vertexInput`.

Ten sam builder można zbudować dwa razy (np. mapy cieni: wariant świateł
lokalnych bez `depthClamp` i słońca z `depthClamp`).

---

## 10. Kopiowanie z CPU (hostImageCopy)

Zamiast staging + `vkCmdCopyBufferToImage` + `vkQueueWaitIdle`:

```cpp
vk::hostTransitionToCopyLayout(device, image);
vk::hostCopyToImage(device, image, pixels, width, height);
```

Wymaga `VK_IMAGE_USAGE_HOST_TRANSFER_BIT` i układu `vk::hostCopyLayout()`.
Używane przez mgłę wojny i obrazki GUI (minimapa). Obraz nie może być w tym
momencie czytany przez GPU — dlatego mgła ma osobną kopię na każdą klatkę
w locie.

---

## 11. Walidacja i debugowanie

* W Release zwykła walidacja jest **wyłączona** (zjadała ~90% czasu klatki na CPU).
  Debug domyślnie włącza ją razem z `validate_sync`.
* Po zmianach w rendererze uruchom:

```bash
ENGINE_VALIDATION=1 ./bin/06_terrain_example
```

* `ENGINE_VALIDATION=0` wyłącza walidację nawet w Debug.
* `ENGINE_SYNC_VALIDATION=1` włącza walidację i sprawdzanie synchronizacji także
  w Release; `ENGINE_SYNC_VALIDATION=0` wyłącza `validate_sync` (z
  `ENGINE_VALIDATION=1` zostaje sama zwykła walidacja).
  Konfiguracja idzie przez `VK_EXT_layer_settings`, a raport liczy
  `Engine::validationDiagnostics()` (szczegóły: [Rozwiązywanie problemów](../6_praktyka/03_rozwiazywanie_problemow.md)).
* Komunikaty walidacji trafiają do `Logger` (poziom ERROR/WARN).
* `ENGINE_PROFILE=1` pokazuje czasy sekcji klatki ([Narzędzia core: matematyka, szum, wątki, logi, profil, awarie](../1_podstawy/06_narzedzia_core.md)),
  a razem z `ENGINE_GPU_PROFILE=1` także czasy GPU z timestamp queries
  (`[profil GPU]`, `Renderer::gpuProfile()`).

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| tylko Vulkan 1.4 | ścieżki zapasowe dla 1.1-1.3 | jeden sposób na każdą rzecz: dynamic rendering, synchronization2, push descriptors i host image copy bez `if`-ów. Ceną są starsze karty |
| Vulkan zamiast OpenGL | OpenGL: mniej kodu | Vulkan pokazuje, co karta naprawdę robi (pamięć, synchronizacja), i daje ray query oraz wielowątkowe przygotowanie danych |
| dynamic rendering | `VkRenderPass` + `VkFramebuffer` | nowy przebieg to kilka linii; podprzebiegi render passów dają zysk głównie na kartach mobilnych |
| jedna oś `QueueTimeline` | fence na klatkę i osobne na uploady | na pytanie „czy karta skończyła używać X?” odpowiada porównanie dwóch liczb; odroczone zwalnianie działa tak samo dla wszystkiego |
| VMA | własny alokator | sterownik pozwala na ograniczoną liczbę alokacji, więc trzeba dzielić duże bloki - to dobrze rozwiązany problem |
| bindless (jedna tablica tekstur) | set deskryptorów na materiał | obiekty o różnych teksturach idą jedną serią instancji; ceną jest stały limit 1024 i brak odzysku numerów |
| 3 klatki w locie | 2 klatki | CPU rzadziej czeka na kartę; ceną jest więcej pamięci na bufory klatki i jedna klatka opóźnienia |

---

## 12. Pułapki

* **Zły `oldLayout`** — walidacja zgłasza błąd, a obraz może zawierać śmieci.
  Przy pierwszym użyciu w klatce używaj `UNDEFINED` tylko wtedy, gdy zawartość
  ma być wyczyszczona.
* **Brak udostępnienia wcześniejszego zapisu** — przy zależności zapis → odczyt
  dobierz `srcAccess` i `dstAccess`. Pusta maska bywa poprawna dla samej
  zależności wykonania albo braku poprzedniego użycia; zobacz [Vulkan od podstaw na kodzie tego silnika](../1_podstawy/02_vulkan_od_podstaw.md).
* **Niszczenie zasobów w trakcie klatki** — planuj przez `resource_retirement`
  na osi `graphicsTimeline()`; nie wołaj `vkDeviceWaitIdle` w pętli klatki.
* **Włączenie `depthClamp` na mapach cieni świateł lokalnych** — psuje
  obcinanie w tym wariancie perspektywicznym; używamy go tylko dla kaskad słońca.
* **Teselacja bez sprawdzenia wsparcia** — pytaj `isTessellationSupported()`;
  shadery terenu mają wariant bez teselacji.

---

← [Kamera, sterowanie i picking](../1_podstawy/08_kamera.md) · [Spis treści](../README.md) · [Renderer i przebiegi klatki](02_przebiegi_klatki.md) →
