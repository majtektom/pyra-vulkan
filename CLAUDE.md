# pyra-vulkan (engine3d) — wskazówki dla agenta

Silnik 3D w C++20 na Vulkan 1.4 (wymagany - bez ścieżek dla 1.3; dynamic rendering, deferred PBR) + SDL3, z przykładami-grami.
Komentarze w kodzie i komunikaty gry piszemy **po polsku**, z myślą o osobie, która się uczy.

## Budowanie i uruchamianie

```bash
cmake --build build -j11          # cały projekt (silnik, shadery, przykłady)
./bin/10_settlers_example         # uruchamiać z katalogu głównego repo (ścieżki assets/ są względne)
```

- Binarki trafiają do `bin/`. Shadery są częścią silnika: źródła w `engine/shaders/`, kompiluje je **Slang** (`slangc`;
  `tools/install_slang.sh` pobiera go do `third_party/slang-<wersja>/` - pakiety `slang`/`slang-devel` Fedory to inna
  biblioteka) do `bin/shaders/`. Ścieżka w kodzie tylko przez `shaderPath("ao/gtao.comp.spv")` / `shaderPath("skydome")`
  (`render/shader_path.h`), nie literał `"bin/shaders/..."`.
  Wszystkie shadery są w natywnym Slangu (`.slang`, wpis `nazwa.comp.slang=katalog/plik.slang@funkcja`; `.hlsl` nie jest
  przyjmowane - włączałoby tryb zgodności HLSL). Push constants (i bufory kości) to `struct` + `[[vk::push_constant]] ConstantBuffer<T> push;` - pola
  czytane z prefiksem `push.` (`push.model`, kości `bones.`); tylko UBO klatki w `globals.slang` zostało `cbuffer` (pola bez
  prefiksu, czytane w setkach miejsc). Pliki wspólne to MODUŁY: `import shared.frame.globals;`
  (nie `#include`, bez strażników `#ifndef`); import nie przechodzi dalej - plik importuje wszystko, czego sam używa.
  Moduł, który potrzebuje pól push constants shadera rysującego, deklaruje funkcję `extern`, a moduł bloku ją `export`uje
  (`currentMaterialIndex` - `material_data`; `drawModel/drawInstanceBase/drawUseInstances` - `instancing`; dostawcy:
  `object_push`, `shadow_push`, `displacement_shadow`, `rt_common`). W module `?:` z wartości funkcji to select (obie
  gałęzie) - odczyt bufora tylko w `if`. Bindingi tylko `[[vk::binding(n, set)]]` (nie `register`); tekstura + sampler pod jednym bindingiem = jeden
  combined image sampler (ostrzeżenie 39001 wyłączone). Skille Slanga: `slang-port-hlsl`, `slang-port-hlsl-templates`,
  `slang-numeric-generics` (`.agents/skills/`). Slang wymaga funkcji karty `shaderFloat16`/`shaderInt16` (f16tof32),
  `shaderDemoteToHelperInvocation` (discard), `shaderDrawParameters` (SV_InstanceID) - sprawdza je wybór karty.
- Tekstury: BMP/TGA/DDS przez `TextureAssetLoader`, `.ktx2` przez opcjonalny libktx (KTX::ktx, biblioteka systemowa albo
  `third_party/KTX-Software-*`), PNG/JPG przez SDL3_image (`platform/image_loader`). Bez libktx `.ktx2` zgłasza błąd z podpowiedzią.
- Przeładowanie shaderów w grze (`ShaderHotReload`, `engine.enableShaderHotReload(true)`: 06, 09) bierze spis plików z `bin/shaders/<paczka>/bundle.txt`
  (pisze go `add_shader_bundle`) i idzie za `import`; flagi slangc są w dwóch miejscach - `ShaderBundles.cmake` i `ShaderHotReload::compile`.
- `cmake/ShaderBundles.cmake` śledzi też `shared/*/*.slang` i `*/*_common.slang` — zmiana modułu przebudowuje shadery.
  Moduły wspólne leżą w `shared/<przeznaczenie>/` (`frame`, `object`, `material`, `lighting`, `shadows`, `raytracing`, `sky`,
  `math`, `post` - opis w `engine/shaders/shared/README.md`); import z katalogiem: `import shared.lighting.pbr;`.
- Nowy przykład: katalog w `examples/NN_nazwa/` + `add_subdirectory` w `examples/CMakeLists.txt`,
  `target_link_libraries(... PRIVATE engine3d)`. Nowy plik .cpp przykładu trzeba dopisać do jego `CMakeLists.txt`.
- Optymalizacje całego programu (opcje CMake, domyślnie wyłączone - przebudowa po zmianie pliku 4 s -> 13 s):
  `-DENGINE3D_LTO=ON` (LTO) i `-DENGINE3D_PGO=generate|use` (profil z `tools/pgo_train.sh <bin>`, oba kroki w tym
  samym katalogu budowania, np. `build-pgo`). Osadnicy: klatka CPU 1,90 -> 1,66 ms (LTO) -> 1,61 ms (PGO+LTO);
  fizyka bez zmian. Paczka wydania buduje z LTO.
- Paczka dla innych: `tools/build_release.sh` (kontener Ubuntu 25.04, `-DENGINE3D_PORTABLE=ON` = statyczne
  libstdc++/libgcc, `-DENGINE3D_OUTPUT_DIR` = osobny katalog wyjścia) → `dist/osadnicy-linux-x86_64.tar.gz`.
  Binarki mają RUNPATH `$ORIGIN` (libengine3d.so, libengine3d_physics.so i libengine3d_profiling.so obok binarki). Zależności systemowe: Vulkan, SDL3, SDL3_ttf, SDL3_image
  (użytkownik woli biblioteki z rodziny SDL3 zamiast własnych/nagłówkowych zamienników - czcionki SDL3_ttf, obrazy
  SDL3_image; OGG zostaje na stb_vorbis, bo SDL3_sound/SDL3_mixer nie ma w pakietach Ubuntu). Nie budować paczki na
  hoście: glibc Fedory jest za nowa dla Ubuntu.
- Projekt buduje się bez ostrzeżeń (`-Wall -Wextra`). Sanitizery: `-DENGINE3D_SANITIZE=address|thread` w osobnym katalogu budowania
  (doc/6_praktyka/01_budowanie.md); `thread` tylko dla testów bez okna.
- Awaria programu: raport w `crash/<program>_<data>.log` (miejsce awarii plik:linia, stos, ostatnie wpisy logu) -
  zacznij od niego; test raportu: `ENGINE_CRASH_TEST=segv|abort|throw`. `-Werror=format`: argumenty printf muszą
  pasować do formatu (`Ref<T>` -> `.get()`).
- Vulkan 1.4 wymagany (wybór karty sprawdza też pushDescriptor, hostImageCopy, synchronization2) - funkcji rdzenia
  1.4 używamy wprost, bez wersji zapasowych. Bariery: `vk::imageBarrier(s)` / `vk::memoryBarrier` (synchronizacja 2,
  vulkan_util.h), nie `vkCmdPipelineBarrier`. Deskryptory zmieniane przy rysowaniu: push descriptors
  (`vk::pushImageSamplers`, set z `VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT`) zamiast puli i setów na klatkę.
  Obrazy aktualizowane z CPU (mgła wojny, obrazki GUI): `VK_IMAGE_USAGE_HOST_TRANSFER_BIT` + `vk::hostCopyToImage`
  po potwierdzeniu wartości timeline klatki, układ `vk::hostCopyLayout()` (także w deskryptorze). Jednorazowe obrazy
  (tekstury 1x1, atlas czcionki) też z CPU: `hostTransitionToCopyLayout` + `hostCopyToImage`, bez bufora pośredniego.
- Deskryptory: zapisy przez `vk::imageWrite` / `vk::bufferWrite` / `vk::accelerationStructureWrite` (`vulkan_util.h`), nie ręczne
  `VkWriteDescriptorSet`; sprzątanie potoków `vk::destroyPipeline/destroyPipelineLayout/destroyDescriptorSetLayout(device, a_, b_)`
  (niszczy tylko istniejące, zeruje uchwyt; wspólny szablon `vk::destroyHandles`). Zmienne środowiskowe: `core/env.h` (pusta wartość = brak
  zmiennej; `env::flag` - "0" wyłącza, każda inna wartość włącza - jedna zasada dla wszystkich przełączników, `env::number`, `env::integer`, `env::string`, `env::get` - surowy tekst, `env::isSet` w setterach -
  zmienna wygrywa z grą), nie `getenv` + `atof` (`getenv` jest tylko w `env.h` - także przykłady i testy z własnymi
  prefiksami `GAME08_`, `SETTLERS_`... idą przez `env::`; ziarno mapy: `env::unsignedInteger`; zmienna z wartością, której
  sama obecność coś włącza (`SETTLERS_AUTOPLAY=<s>`, `SETTLERS_PLACE=0`) - `env::isSet`, nie `env::flag`). Lambda dla
  `FunctionRef` (`core/function_ref.h`) musi być nazwaną zmienną - tymczasowa się nie skompiluje. Nowy przebieg RT: metoda `RayTracer` z
  `traceRays` / `runDenoiseStep` (`ray_tracer_passes.cpp`); nowy obraz RT = numer w `RayTracer::TargetId` + wiersz `kTargetSpecs`.
- Obrazy, samplery i bufory: `VulkanImage`/`VulkanSampler`/`VulkanBuffer` (`render/backend/vulkan_*.h`, RAII + VMA) -
  nie tworzyć `VkImage`/`VkSampler`/`VkBuffer`/`VkDeviceMemory` ręcznie. Bufory hosta: konstruktor + `upload`/`uploadAt`, odczyt
  przez `map()` (wskaźnik ważny do zniszczenia bufora - nie odmapowywać: blok VMA jest wspólny z innymi buforami),
  dane stałe do VRAM: `VulkanBuffer::createDeviceLocal(context, data, size, usage)`. Stara generacja tekstury idzie do
  `retireTexture` i żyje do wartości timeline oraz podmiany deskryptorów wszystkich slotów. Zwalnianie buforów siatek
  i zasobów GPU: kolejka retirement (`resource_retirement.h`) na wspólnej osi `graphicsTimeline()`, bez `vkDeviceWaitIdle`.
- Układy deskryptorów: tylko `render/descriptor_layouts.*` (`createFrameDescriptorSetLayout`, `createBoneDescriptorSetLayout`,
  `createPushSamplerSetLayout`, dowolne typy push descriptors: `createPushSetLayout(device, {typy...}, etapy, nazwa)`) - nie kopiować bindingów do renderera i `MaterialCompiler`. Limit bindless to
  `kBindlessTextureCount = 1024`, a `ensureBindlessIndex` rzuca wyjątek po przekroczeniu.
- Uploady siatek: `MeshManager::flushUploads` wysyła partie na osobną kolejkę transferową, jeśli karta ją ma;
  grafika czeka na `transferTimeline()` i robi acquire. Diagnostyka `MeshManager::uploadStats()`, a
  `ENGINE_DISABLE_TRANSFER_QUEUE=1` wymusza ścieżkę graficzną.
- Nowy potok graficzny: `vk::GraphicsPipelineBuilder` + `vk::createPipelineLayout` + `vk::ShaderModule` (RAII, plik
  .spv) z `render/pipeline_builder.h` - podaje się tylko różnice od ustawień domyślnych (TRIANGLE_LIST, cull BACK,
  depth LESS z zapisem, bez mieszania, viewport/scissor dynamiczne). Nie pisać ręcznie `VkGraphicsPipelineCreateInfo`.
  Mieszanie: `vk::BlendMode` (Opaque/Alpha/Premultiplied/Additive), inne przez `customBlend`. Zgrubne cieniowanie (VRS, opcjonalne `VK_KHR_fragment_shading_rate`): `.coarseShading(2, 2)` - tylko dla gładkich przebiegów z testem głębokości w sprzęcie (niebo w dzień; nie dla shaderów porównujących głębię same - chmury, mgła), `ENGINE_VRS=0` (wyłącza też niebo w 1/2 rozdzielczości).
  Instancing G-Buffera i cieni robi renderer sam (serie po sortowaniu: ta sama siatka i push constants materiału poza
  macierzą i `lodFade`); nowy shader wierzchołków zwykłych siatek bierze macierz przez `objectModel(SV_InstanceID)`
  (`shared/object/instancing.slang`), nie wprost `model`, a przejście LOD przez `objectLodFade` (`shared/object/lod_fade.slang`, do
  piksela jako `nointerpolation`). Dane różne w obrębie serii = pole `GpuInstanceData` (`push_constants.h`) i
  `InstanceData` w `shared/frame/instance_data.slang`, nie push constants; nowe pole materiału w push constants = też w `materialBatchHash`.
  `ENGINE_INSTANCING=0` - rysowanie pojedynczo. Jednorazowe polecenia
  GPU przy tworzeniu zasobów: `vk::beginOneTimeCommands/endOneTimeCommands`. Sampler: `vk::createSampler` /
  `vk::createClampSampler(device, filtr)`. Dane kości animacji (binding 1): `SkinVertex` (core/types.h).
- Przykłady: kamera swobodna `FlyCamera::bindDefaultKeys` + `FlyCamera::update(engine, dt, prędkość)`
  (camera/fly_camera.h), wyjście `if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();`. Budowa sceny jako
  osobne funkcje-kroki wołane z `main`, nie jedno długie `main`. Mapa JSON: klasa `JsonMap`
  (`app/json_map.*`, sekcja = funkcja), dostęp `engine.map().load(...)`, `.skydome()`, `.ocean()`. Ustawienia podsystemu woła się wprost na nim -
  `engine.getRenderer()->setShadowsEnabled(...)`, `engine.getPlatform()->setFullscreen(...)`; nie dopisywać do `Engine` metod, które tylko przekazują wywołanie dalej.
- GTAO (klasa `AmbientOcclusion`, `ambient_occlusion.cpp`, `ao/gtao.slang`): po G-Bufferze, wynik w bindless "gtao", deferred mnoży nim tylko
  światło otoczenia (`s.ao`). Promień w jednostkach świata - gra ustawia `Renderer::setAmbientOcclusion(true, promień,
  siła)` do swojej skali (08_game 8, domyślnie 3); próbki czytają małą kopię głębokości (`mainHalfDepth`), nie G-Buffer; `ENGINE_AO=0`, `ENGINE_AO_RADIUS/STRENGTH` (wygrywają z grą),
  `ENGINE_AO_DEBUG=1` - samo AO (materiał x GTAO; podgląd panelu F6). Punkty wejścia compute mają nazwy funkcji HLSL (`pName` = "mainAo", nie "main").
- Śledzenie promieni (ray query, opcjonalne - `rayTracingSupported()`; doc/2_renderer/09_sledzenie_promieni.md): podsystem `RayTracer` (`render/ray_tracer.h` -
  własne potoki, obrazy i BVH; renderer trzyma go jako `unique_ptr` (`renderer_impl.h` tylko go zapowiada), podaje mu `RtFrameInputs`
  i wpisuje wyniki do bindless w `renderer_raytracing.cpp` - numery bindless `rtSlots_` ustala raz `createRayTracing`; poza nimi
  nie dopisywać pól RT do `RendererImpl`): `ray_tracer_scene.cpp` buduje
  BVH (BLAS raz na siatkę, postacie z kośćmi: skinning `rt/rt_skin.slang` + refit, TLAS od nowa tylko po zmianie listy obiektów albo BLAS - `TlasContent`, z OSOBNEJ listy
  `RenderScene::gatherRayTracingPackets` - niezależnej od cieni i `castShadows`; poza kadrem komórki w zasięgu cieni
  słońca, `ENGINE_RT_REACH`; test `render_scene_tests`, 07 `SHADOWS_OFF=1`; test alfy w BVH i mapach cieni:
  `alphaTested` - też tekstura z przezroczystymi tekselami),
  `ray_tracer_passes.cpp` - cienie RT (`rt/rt_shadows.slang` promienie, `rt_shadow_window.slang`, `rt_shadow_blur.slang`; format maski i kanałów
  półcienia - `shared/raytracing/rt_shadow_encoding.slang`, wspólny z deferred; miękkie domyślnie - rozmiar źródła `LightComponent::sourceSize`,
  promienie pikseli okna 4 x 4 do 16 kawałków tarczy światła, `mainShadowWindow` liczy półcień do 4 świateł piksela,
  `mainShadowBlur` rozmywa go z promieniem 1-3 px wg szerokości półcienia (odległość przeszkody `shadowOccluder` -> `blurRadiusFor`, wzór jak PCSS; tylko kafelki ze znacznikiem półcienia; sąsiad z innego klastra tylko dla świateł kierunkowych - ich bity są wspólne), deferred czyta `rtShadowValue`; `setRayTracedSoftShadows`, `ENGINE_RT_SOFT_SHADOWS=0`; maska bitów świateł listy klastra, deferred bierze listę
  przez `lightsInCluster`; maska 84 bity = cała lista klastra; przy cieniach RT światła lokalne nie dostają atlasu map cieni - `assignShadowSlots` - chyba że w kadrze są obiekty forward (`forwardShadedCount`), kaskady słońca zostają dla mgły) i oświetlenie RT (`rt/rt_gi.slang` promienie + `rt_gi_denoise.slang` światło/czas/à-trous,
  zastępuje `ambientLight x GTAO`) i odbicia RT (`rt/rt_reflect.slang` promień odbicia z rozrzutem GGX do chropowatości 0,7 + `rt_reflect_denoise.slang` - historia przycinana do sąsiadów, zastępuje mapę nieba w `environmentSpecular`, lakier zostaje przy IBL). Funkcje cieniowania trafienia (`hitAlbedoOf`, `localLightAt` - jedno światło lokalne losowane wg wkładu) w `rt_common.slang`, piksel G-Buffera w `rt_pixel_common.slang`, cały promień odbicia ze światłem trafienia `traceRadiance` w `rt_radiance_common.slang` (wspólne z wodą). Odczyt w deferred: `shared/raytracing/rt_lighting.slang` -> pola `rt*` w `SurfaceData`.
  Panel F6: listy "Oświetlenie"/"Cienie"/"Odbicia"; `ENGINE_RT_GI=1`, `ENGINE_RT_SHADOWS=1`, `ENGINE_RT_REFLECTIONS=1`, `ENGINE_RAYTRACING=0`. Bufory siatek
  mają przy RT adres GPU (`MeshManager::rtUsage_`), wycofany bufor kasuje BLAS (`setBufferRetiredCallback`). Teren w BVH
  to rzadsza siatka CPU - o trafieniu terenu decyduje `acceptCandidate` (`rt_common.slang`, `terrainHeightAt`), w odbiciach `terrainCrossing` (szuka przecięcia z mapą
  wysokości - samo odrzucanie punktów nad terenem zostawia dziury). Dodatek śledzący promienie we własnym shaderze pikseli:
  `Renderer::rayTracingSceneSetLayout` (set 1) + `bindRayTracingScene`.
- Słabsza karta (Intel Gen9; doc/2_renderer/14_wydajnosc.md): kod rzadkich trybów w shaderach pod stałą specjalizacji (`shared/frame/shader_variant.slang`,
  `GraphicsPipelineBuilder::fragmentConstant`), nie pod samym `if` od UBO - inaczej shader liczy 8 zamiast 16 pikseli naraz; nowy rzadki tryb
  oświetlenia = `kRareLightingModes` + `rareLightingActive()` (z podglądów F6 tylko `isSurfaceDebugView`) (materiały: drugi wariant kompiluje się w tle, `MaterialCompiler` - `buildPipeline` czyta tylko kopię `BuildSettings`; nowy shader bez świateł dopisać w `hasLightingVariants`), przebiegu końcowego = `kFinalRareModes` (`FinalPass`). Oświetlenie i woda mieszczą się w 16 pikselach
  dzięki kolejności: cienie PRZED pętlą świateł (`shadowsForLighting` -> `shadowOfLight`, w UBO `shadowedLight*`), składniki światła od razu do jednej sumy - nie czytać map cieni w pętli i po zmianie
  sprawdzić w podglądzie kompilacji `SIMD16 ... 0:0 spills`; światło bierze się z bufora numerem: `unpackDirectLight(lightIndex, ...)`, same lampy `unpackLocalLight`. Zgaszone lampy (`intensity` 0) pomija `setLights`. Numery bindless 0-3 to tekstury zastępcze - czytać przez `sampleOrSolid`. Efekt liczony tylko
  w widocznych miejscach: `IRenderFeature::beforeLighting` + `Renderer::bindGBufferDepth` (niebo w 1/2 rozdzielczości bez VRS - drobne punkty, jak gwiazdy, dokłada w pełnej `fragmentUpscale`; mgła), `Renderer::visibleSceneBounds`
  / `sceneMin*`, `sceneMax*` w UBO (pudełko obiektów w kadrze). Szum chmur to tekstury z `object/cloud_noise.*`. Czasy GPU przeliczać na wspólny
  zegar (`/sys/class/drm/card*/gt/gt0/rps_act_freq_mhz`); `INTEL_DEBUG=fs,cs` - podgląd kompilacji; `ENGINE_ANISOTROPY=1..16` - pomiar filtrowania.
- Etykiety Vulkan (RenderDoc/Nsight): sekcje profilera GPU (`gpuProfiler_->scope`) są też etykietami; własne -
  `vk::DebugLabel`, nazwy obiektów `VulkanImage::setName`/`VulkanBuffer::setName`/`vk::setObjectName`
  (`render/backend/debug_utils.h`, bez zależności od biblioteki Vulkana - linkują go testy). `ENGINE_DEBUG_LABELS=0` wyłącza.
- Potoki tworzyć z `vk::pipelineCache()` (robią to `GraphicsPipelineBuilder::build` i `vk::createComputePipeline`) -
  trwała pamięć potoków `cache/pipelines_<gra>.bin` (`render/backend/pipeline_cache.*`, kontrola nagłówka karty;
  `ENGINE_PIPELINE_CACHE=0|<ścieżka>`). Na NVIDII sterownik ma własną (`__GL_SHADER_DISK_CACHE=0` - pomiar bez niej).
- HDR: scena (oświetlenie, niebo, ocean, mgła, przezroczyste) rysuje do `hdrColorImages_` (R16G16B16A16_SFLOAT),
  `recordTonemapPass` przenosi ją na swapchain, po nim tylko nakładki. Potok dodatku rysującego w scenie:
  `renderer->colorFormat()` (HDR), nakładki `Stage::Overlay` (GUI, tekst): `renderer->overlayColorFormat()` (swapchain).
  `Renderer::setToneMapping(None|Aces|AgX, ekspozycja)` - domyślnie None (jak przed HDR); `ENGINE_TONEMAP=none|aces|agx`,
  `ENGINE_EXPOSURE` wygrywają z grą. FXAA (`shared/post/fxaa.slang`) w tym samym przebiegu, przed GUI, mieszanie po krzywej:
  `Renderer::setAntialiasing`, `GameSettings::antialiasing` (ptaszek "Wygładzanie"), `ENGINE_FXAA=0|1`. Kolor sceny dla oceanu (`ocean_scene_color`) też jest HDR.
  GUI rysuje do warstwy `uiImages_` (R8G8B8A8_SRGB, kolor przemnożony przez alfę), przebieg końcowy nakłada ją na scenę.
  Wyjście HDR na ekran: `Renderer::setHdrOutput` (`GameSettings::hdr`, ptaszek w `GameSettingsWindow`, `ENGINE_HDR=0|1`) -
  swapchain scRGB albo HDR10 (`OutputColorSpace`, `vulkan_swapchain.cpp`), kodowanie w `post/tonemap.slang`; działa
  tylko z HDR włączonym w systemie (KDE); szczyt jasności z zapasu ekranu (SDL3 `SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT`), biel papieru 260 nitów (na ekranie z zapasem < 1.5x wraca 203, żeby nie przepalać); `ENGINE_HDR_DEBUG=1` - mapa pikseli jaśniejszych od bieli. Bloom (klasa `Bloom`, `bloom.cpp`, `post/bloom.slang`): próg + rozmycia H/V w połowie rozdzielczości, dodawany w tonemapowaniu (`ENGINE_BLOOM=0`, `ENGINE_BLOOM_INTENSITY/THRESHOLD/KNEE`). `environment_lighting.slang` ma `environmentSpecular` - odbicia otoczenia z mapy IBL (klasa `ImageBasedLighting`, `render/image_based_lighting.h` - obrazy, potoki,
  ustawienia; renderer trzyma ją jako `unique_ptr`, podaje `IblCaptureInputs` i wpisuje wyniki do deskryptorów w `renderer_ibl.cpp`: niebo co 30 klatek do sześcianu 128 + rozmycie compute `ibl/ibl_prefilter.slang`, binding 4 setu 0 `environmentMap`, poziom mip = chropowatość; niebo-feature musi mieć `drawsEnvironment`/`renderEnvironmentFace`; niebo `SkydomeRenderer` czyta kolor atmosfery z tablicy 256x128 liczonej compute w `preRender` - `mainSkyLut`, `ENGINE_SKY_LUT=0`; obraz dodatku do bindless: `Renderer::bindFeatureImage`), bez nieba stare przybliżenie (barwy otoczenia + plama słońca); dla niemetali waga wygasa z chropowatością, więc liście/trawa ich nie dostają. `ENGINE_IBL=0`, `ENGINE_IBL_DEBUG=1` (podgląd mapy), `ENGINE_IBL_INTERVAL/INTENSITY`. Światło otoczenia (rozproszone) z tego samego nieba: 9 harmonik sferycznych (`mainSh`, `shared/math/sh9.slang`, `ambientShIndex` w UBO) -> `ambientLight(N)` w `environment_lighting.slang`, skalowane tak, by powierzchnia patrząca w górę miała dawne `ambientColor * ambientStrength`; bez nieba dwie barwy góra/dół; `ENGINE_AMBIENT_SH=0` - porównanie. Domyślna tekstura ORM = (1,1,1): `metallicFactor`/`roughnessFactor` działają bez tekstury. Push constants: `TonemapPush` (final_pass.cpp) / `Bloom::Push` (bloom.cpp) = struktury `ConstantBuffer` w shaderach.
- Światła w klastrach (`renderer_lights.cpp`, `lighting/light_cluster_build.slang`, `shared/lighting/light_clusters.slang`):
  do 256 świateł (`kMaxLights`) w buforze `sceneLights` (binding 6 setu 0, kierunkowe pierwsze), compute co klatkę
  wpisuje do 16x9x24 klastrów (binding 7) światła lokalne sięgające klastra (maks. 63). Nowa pętla po światłach w
  shaderze: `lightsAt(pozycja)` + `lightIndexIn` - nie `for (i < lightCount)`. W HLSL `?:` liczy obie gałęzie -
  odczyt bufora tylko w `if` (inaczej zawieszenie karty). `ENGINE_LIGHT_CLUSTERS=0`, `ENGINE_LIGHT_CLUSTERS_DEBUG=1`
  (mapa cieplna); pokaz ponad 120 świateł: 15_lights_materials. Cień: atlas ma 4 miejsca - dostają je światła wg
  `LightComponent::shadowPriority`, potem najbliższe `Renderer::setShadowFocus` (bohater; domyślnie kamera), z płynnym
  przejściem 0,3 s (siła w `lightViewProj[1][0][0]` świateł lokalnych); `castShadows = false` - nigdy. Mgła wolumetryczna świeci wokół świateł lokalnych (te same klastry): `JsonMap::setVolumetricFogLightGlow`,
  mapa `fog.lightGlow`, `ENGINE_FOG_LIGHTS=<siła>|0`; plastry froxeli w odległości t^2 x zasięg (zmiana rozkładu =
  `fog_volume.slang` i `fog_composite.slang` razem). `VK_KHR_robustness2`: `ENGINE_ROBUSTNESS=0|1|2` (domyślnie 1 -
  obrazy i puste deskryptory, 2 - też bufory).
- Jakość grafiki (`render/graphics_quality.h`, `renderer_quality.cpp`, doc/2_renderer/14_wydajnosc.md): `Renderer::setGraphicsQuality(Low|Medium|High)` ustawia cały
  `GraphicsQualityPreset` (skala rozdzielczości sceny, chmury, siatka mgły, LOD, teselacja terenu, pozwolenie na GTAO/bloom/SSR wody) i cienie;
  własna mieszanka - `setQualityPreset`. Start: `recommendedQuality()` wg karty (zintegrowana - Low). High = pełny obraz, nic nie obcina.
  Zmiana skali/VSync przed pierwszą klatką czeka na nią (`requestSwapChainRebuild` - jedna przebudowa na start), ten sam preset drugi raz nic nie robi.
  Nowy kosztowny efekt = pole presetu, czytane co klatkę z `renderer_->qualityPreset()` (nie kopiować go do dodatku przy tworzeniu).
  `ENGINE_QUALITY=low|medium|high`, `ENGINE_RENDER_SCALE=0.5..1`; do porównań wydajności i zrzutów ZAWSZE podać `ENGINE_QUALITY`.
  Dwa rozmiary: `sceneExtent()` (G-Buffer, głębokość swapchaina, HDR, przezroczyste, odbicia) i `extent()` (GUI z własną głębokością
  `uiDepthImage_`, przebieg końcowy, zrzut) - nowy przebieg w scenie bierze `sceneExtent()`/`sceneViewport()`. Powiększanie: `upscaledDisplayColor` w `post/tonemap.slang`.
  Gry: `GameSettings::graphicsQuality` (-1 = dobierz do karty) + lista w `GameSettingsWindow`.
- Pad (`platform/gamepad_device.*` - SDL3, `gamepad_mapper.*`; doc/1_podstawy/07_platforma.md): pad udaje klawisze i mysz według `GamepadLayout`
  (`engine.gamepad().setGameLayout` / `setCursorLayout` - wybór wg widoczności kursora GUI), więc gra nie sprawdza pada osobno. Nowy klawisz gry = rozważyć przycisk w układzie i wiersz w `kPadControls`
  (`drawGamepadHelp`, otwiera View). Ruch płynny: `bindPadAxis` + `actionValue`, nie `actionDown`. Układ zmieniać tylko przy zmianie trybu, nie co klatkę (zmiana blokuje trzymane
  przyciski do puszczenia). Kursor z gałki: `InputSnapshot::padCursor` (wtedy bez przewijania krawędzią). Testy: wirtualny pad SDL (`gamepad_tests`, 11_rpg `VirtualPad`); `ENGINE_GAMEPAD=0`,
  okno w tle: `SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1`.
- Panel debugowania renderera `RenderDebugWindow` (`feature/gui/render_debug_window.h`): F6 w 08_game
  (`GAME08_RENDER_DEBUG=1`), 03_flyaround (`FLY_RENDER_DEBUG=1`), 07_shadows (`SHADOWS_RENDER_DEBUG=1`, kamera do zrzutów `SHADOWS_CAM=x,y,z,celX,celY,celZ`) i 15_lights_materials (`LM_RENDER_DEBUG=1`) - ptaszki efektów i czasy GPU na ekranie; ptaszki "VSync" i "Limit FPS" (`Engine::frameRateLimit`) - pomiar bez czekania na monitor.
  Nowy przełącznik efektu renderera = setter + getter w `Renderer` i ptaszek w panelu. Lista "Podgląd" =
  `Renderer::setDebugView(RenderDebugView)` (`ENGINE_DEBUG_VIEW=<numer>`): albedo, normalne, głębia, chropowatość,
  metaliczność, AO, emisja, lakier, samo światło, cień słońca, kaskady, odbicia IBL (liczy `shadeSurface` - deferred
  i forward razem, `surfaceDebugColor` w `surface_debug.slang`), overdraw G-Buffera (`packGBuffer` pisze 1, potoki
  dodają na celu 1 - przebudowa; gry przełączają przez `Engine::setRenderDebugView`), mapy cieni i mapa HDR (tonemap).
  Nowy podgląd = wartość enum (renderer.h), stała `kDebug*` w `shared/frame/debug_views.slang` i nazwa w `renderDebugViewName`.
  Ptaszek "Siatka" w panelu idzie przez `Engine::setWireframeEnabled` (sam renderer nie przełącza potoków terenu). Dawne `ENGINE_AO/IBL/HDR_DEBUG` to ten sam tryb.
- Paczki klatki: `Scene::frameRenderScene()` (`RenderScene` - listy nieprzezroczyste/przezroczyste/tylko cień);
  ekstrakcja wpisuje do nich wprost (`addPacket(RenderPacket&&)`), `Engine::renderFrame` podaje ją rendererowi.
- Walidacja Vulkan jest WYŁĄCZONA w buildzie Release (zjadała ~90% czasu klatki na CPU); Debug domyślnie włącza
  zwykłą walidację razem z `validate_sync`. Po zmianach w renderze uruchomić z `ENGINE_VALIDATION=1` (albo w Release
  z `ENGINE_SYNC_VALIDATION=1`) i sprawdzić log pod kątem `Validation`. Raport: `Engine::validationDiagnostics()`.
- Duże sceny: systemy przechodzą listy `Scene::entitiesWith<T>()` (typy z szybkich slotów), nie `getEntities()` co klatkę;
  `updateEntities` woła tylko encje z komponentem nadpisującym `update`. Nieruchome modele w komórkach renderu
  `TransformSystem` sprawdza po kolei (1/16 na klatkę, `ENGINE_STATIC_CHECK`) - przesunięcie widać z opóźnieniem.
- Odrzucanie w ekstrakcji: komórki nieruchomych modeli (bloki 8 x 8 komórek odrzucane jednym testem) (`scene/render_cells.h`, `MeshComponent::stationary` - ustawia
  `spawnStaticModel`; obiekt w komórce nie może zmieniać `meshName`/`lods`, przesunięcie jest wykrywane) i paczki
  poza kadrem jako `shadowOnly`. `ENGINE_RENDER_CELLS=0`, `ENGINE_FRUSTUM_CULL=0` - porównania. W odwiedzanej komórce `gather` odrzuca też pojedyncze obiekty
  za ich odległością rysowania (`CellEntity::drawDistance`, obiekty od najdalej widocznego - pętla kończy się na pierwszym za dalekim).
  Sortowanie paczek G-Buffera i cieni: klucz 48-bitowy + `radixSort` (`core/radix_sort.h`) - nowe kryterium sortowania = bity w kluczu
  (`sortGBufferDraws`/`sortShadowDraws`); skrót buforów w kluczu może kolidować, serie i tak porównują prawdziwe bufory. Encja z
  `spawnStaticModel` to korzeń z pierwszą częścią modelu, dalsze części - dzieci.
- Profiler klatki: `ENGINE_PROFILE=1` (co 3 s `[profil]` - czasy CPU sekcji: update gry, sekcje świata, nagrywanie
  cieni/G-Buffer, czekanie na GPU, liczba paczek) oraz `[profil GPU]` z timestamp queries. Samo GPU:
  `ENGINE_GPU_PROFILE=1`; ostatnia próbka w `Renderer::gpuProfile()`. Statystyki potoku przy przebiegach `[px x.., trójk. ..]` (overdraw i trójkąty; zapytania nie mogą się zagnieżdżać - sekcja "klatka" ich nie ma), `ENGINE_GPU_STATS=0` wyłącza. Czasy GPU mierzyć z `ENGINE_NOVSYNC=1` (wygrywa z
  ustawieniami gry) - z VSync albo limitem FPS z ustawień gry (Osadnicy: 60; `ENGINE_BENCHMARK` go zdejmuje) karta czeka, obniża zegary i mniej pracy często nie skraca czasu przebiegu. W kodzie CPU: `PROFILE_SCOPE("nazwa")` lub
  `Profiler::get().lap()`. Porównania przed/po: `ENGINE_BENCHMARK=<s>` (rozgrzewka `ENGINE_BENCHMARK_WARMUP`, domyślnie 3 s;
  sam wyłącza VSync i włącza pomiar GPU; na końcu `[benchmark]` w logu, wiersze do `bench/benchmark.csv` -
  `ENGINE_BENCHMARK_OUT`, etykieta `ENGINE_BENCHMARK_LABEL`; program się kończy), zestawienie
  `python3 tools/bench_compare.py [plik.csv] [etykiety]` (`app/benchmark.h`). Dwie dalekie kaskady słońca co `ENGINE_SHADOW_FAR_INTERVAL` klatek, na zmianę (domyślnie 2, `SunShadowCascades::tryReuse`, `reused(kaskada)`);
  test zasłonięcia (kafle głębokości ukończonej klatki, `render/hiz_occlusion.h`) - całe komórki w ekstrakcji
  (`RenderCells::gather`) i paczki przed G-Bufferem; `ENGINE_OCCLUSION=0` wyłącza.
  Osadnicy: `SETTLERS_NOVSYNC=1`, `SETTLERS_SLOWAT=<s>` (autoplay zwalnia do x1), `SETTLERS_STRESS=<n>`.

## Układ silnika (`engine/`)

Niższa warstwa nie dołącza plików z wyższej (`threading` < `core` < `profiling`, `platform`, `physics` < `render` < reszta) - pilnuje tego test
`layers_check` (`tools/check_layers.py`). Wynik `VkResult` sprawdzać przez `vk::check` (`render/backend/vk_check.h`), nie ignorować.

| Katalog | Zawartość |
|---|---|
| `app/` | `Engine` (pętla, `onUpdate`, wejście/akcje, tekst HUD `loadFont(ścieżka, wysokość)` / `setTextLabel(tekst, x, y, skala, kolor)`), `JsonMap`, `game_settings` (`GameSettings`: dźwięk/okno/VSync/FPS/cienie/mgła liniowa, JSON load/save, apply), `Benchmark` |
| `core/` | podstawy bez Vulkana i gry: `Entity`/`Component`/`TransformComponent` (typy pytane co klatkę przez systemy mają szybkie sloty `detail::FastComponentTypes` w `entity.h` - nowy taki typ dopisać tam; `TransformSystem` liczy macierz tylko po zmianie, `worldCache`), `MeshBuilder` (proceduralne low-poly z kolorem w wierzchołkach, m.in. `makeQuad`, bryła obrotowa `lathe`; `setUvScale` - UV z położenia dla brył z teksturą), `math.h` (szablon `Vec3T<T>`: `Vec3` = float, `DVec3` = double; działania operatorami `a + b * s` (funkcji `add/subtract/multiply` dla Vec3 już nie ma); `dot/cross/length/lengthSq/normalize/lerp/mulPerAxis`, zamiana precyzji jawnie `vec3Cast<float>`; `multiply(Matrix4, Matrix4)` przez SSE, macierz obiektu `composeTransform`; dla gier: `distanceXZ`, `smoothstep`, `rotateY`, `angleLerp`), `noise.h` (tylko nagłówek: `ValueNoise` 2D + fbm i kafelkowalne `fbmTiled`, `noise::random01` - powtarzalna liczba losowa zamiast `frac(sin(x)*43758)`, `noise::gradient3/fbm3/ridged3/craters3/worley3` - szum 3D, granie, kratery, szum komórkowy; używa go teren planet 13_space i `TerrainHeightmapGenerator::generateNoise`; w shaderach `shared/math/noise.slang`), `random.h` (`randomEngine/seedRandom/randomFloat/randomInt`, `thread_local` mt19937), `byte_reader.h` (`ByteReader` - odczyt plików binarnych z kontrolą długości; nowy loader czyta tylko przez niego), `frame_clock.h` (`FrameClock` - krok czasu, FPS), `arg_min.h` (`ArgMin<T>` - wybór najlepszego kandydata zamiast pętli `best = 1e9f`), `ring_search.h` (`searchRings` - miejsce najbliżej środka, pierścieniami), `types.h` (`TimeDelta` w ms jako `double`, `kFramesInFlight=3`), logger (`LOG_INFO/WARN/ERROR` - `std::format`, format sprawdza kompilator) |
| `camera/` | `CameraComponent` (`autoAspect`), `camera_picking` (`screenPointToRay`, `worldToScreen`, `rayPlaneY`, `raySphere`), `RtsCameraController` |
| `render/` | renderer: `renderer_impl.h` (prywatna klasa `RendererImpl`, opis plików) + `renderer_core.cpp` (inicjalizacja, pętla klatki, UBO) i pliki przebiegów `renderer_shadow_pass` (4 kaskady słońca + atlas 2x2 dla 4 świateł lokalnych), `renderer_gbuffer_pass`, `renderer_deferred_pass`, `renderer_scene_copy`, `renderer_overlay_pass`, `renderer_textures`, `renderer_tonemap`, `renderer_effects`; podsystemy, które nie znają renderera (własne obrazy, potoki i ustawienia; `create`/`createImages`/`destroy`/`record(...Inputs)`, w `RendererImpl` jako zapowiedziany `unique_ptr`): `Bloom`, `AmbientOcclusion`, `FinalPass`, `FogOfWar`, `OcclusionCuller`, `ScreenshotWriter`, `RayTracer`, `ImageBasedLighting` - nowy efekt = taka klasa, nie pola w `RendererImpl`; matematyka bez Vulkana z testami: `SunShadowCascades`, `LocalShadowSlots`, `HdrLuminance`; `MeshManager`; `backend/` (`VulkanContext`, `VulkanImage`/`VulkanSampler` RAII+VMA, `QueueTimeline`, `GpuProfiler`, `ValidationConfig/Diagnostics`, `resource_retirement`); `push_constants.h` (układ push constants = bloki w shaderach), materiały (`MaterialManager::add(Material)`), shadery |
| `scene/` | `Scene` (`createEntity`, `createDirectionalLight`, `setActiveCamera`), `SceneManager` |
| `feature/` | `ai/nav_grid` (A*, przeszkody zliczane, regiony), `ai/crowd` (rozpychanie tłumu metodą Jacobiego na drzewie AABB silnika fizyki - kule agentów, wypchnięcie wg odwrotności mas: idący 8, stojący 1, pracujący nieskończona; równolegle po agentach przez `setTaskSystem(&engine.getJobSystem())`; `forEachNear` - szukanie w pobliżu), `particle/` (`ParticleSystem` + `ParticleEmitter`; nowy emiter z kodu: `addEmitter(EmitterSettings{.name=..., .emitRate=..., ...})` - pola po nazwach, nie listy liczb; dym/pył `.additive = false`;
opcja gracza `GameSettings::particles` + `GameSettingsWindow::onParticlesChanged` -> `ParticleSystem::setEnabled`; emisja ciągła wokół `origin`, wyrzut `burst`; emitery dodać przed `initialize`), `audio/audio_system` (SDL3 + stb_vorbis OGG, dźwięk 3D, muzyka), `space/` (`SpaceSkyFeature` gwiazdy i słońce, `AtmosphereFeature` rozpraszanie na cały ekran), `gui/` (`ShapeOverlay` - kształty 2D; okna i widgety; overlay HUD: `addOverlayRect/Frame/Line/Bar/Text/TextCentered`; `GuiToolbar` - pasek z grupami ikon i kartą `GuiCard`; `GameSettingsWindow` - gotowe okno "Ustawienia" na `GameSettings` (nowa gra: użyć go, nie pisać własnego); `PixelIcon` - ikony pixel-art z tekstu), `particle/`, `font/`, `fog/` |
| `object/` | teren (`Terrain::raycast/getNormal/setHeightmap`; jak szybko upraszcza się z odległością: `setLodDistanceScale`; encja terenu z terrain.json: `spawnTerrainFromJson` + `addTerrainSystems`, `terrain_loader.h`; teren zbudowany w programie: `spawnTerrain`; tekstury warstw z reguł zamiast plików masek: `applyTerrainLayers`, `terrain_layers.h`), ocean, skydome (pora dnia gry: `setTimeOfDay`, nie `setTime` - ten też przesuwa godzinę; niebo = trójkąt na cały ekran (bez siatki kopuły - nie ma dziur przy horyzoncie) z rozpraszania w atmosferze `shared/sky/atmosphere_scatter.slang` + gwiazdy `shared/sky/night_sky.slang`, wspólne z 13_space; barwy słońca/otoczenia/horyzontu z tego samego modelu na CPU - `object/sky_atmosphere.h`; `ENGINE_SKY_HOUR`, `ENGINE_SKY_CLOUDS`, `ENGINE_SKY_STORM` do zrzutów; chmury na stałej wysokości nad poziomem 0, przed terenem dorysowuje je przebieg `SkydomeClouds` (dodawany sam, czyta głębokość; `JsonMap` usuwa go razem z niebem); cumulusy (3 przekroje grubości) + cirrusy na warstwach o krzywiźnie 60x wysokości chmur (prawie płaskie - gęstnieją przy horyzoncie, zasłania je kula ziemi o tej samej krzywiźnie, więc z wysoka schodzą do opuszczonego horyzontu; mapa JSON: `cloudHeight`, domyślnie 1500 nad najwyższym szczytem terenu; nocne światło otoczenia `nightAmbient`), burza `SkydomeConfig::storminess` (< 0 - z zachmurzenia), `cirrus`, `cloudHeight`, prędkość `cloudSpeed0` - droga sumowana co klatkę w `advanceClouds`), roślinność, modele 3ds/md2/gltf (modele statyczne: `static_model.h` - `loadStaticModel` + `spawnStaticModel`, skala z `height()`, środek podstawy `baseCenter()`; 3DS scala części o tym samym materiale; poziomy szczegółów: `addStaticModelLods` (siatki z `buildMeshLod`, `core/mesh_lod.h` - przerzedzanie kartek liści +
grupowanie wierzchołków), wybór w `MeshComponent::lods` wg odległości od kamery, płynne przejście ditheringiem (`RenderPacket::lodFade`,
`shared/object/lod_fade.slang` - nowy shader G-Buffera zwykłych siatek odrzuca piksele przez `lodFadeHides` w JEDNYM `discard` z progiem alfy (`shadeGBuffer`; impostory też z `impostorCardHides`) - dwa osobne zawieszały Intel Gen9), `ENGINE_LOD=0`/`ENGINE_LOD_SCALE`/`ENGINE_LOD_FADE=0`;
drzewa: gotowy zestaw `addTreeLods(engine, model, wysokość w świecie)`; impostor jako ostatni poziom: `addStaticModelImpostor` (`object/impostor.h`, wypiekanie `Renderer::bakeImpostor`, poziom z własnym
materiałem `MeshLod::material`; `ENGINE_IMPOSTOR_DUMP=<katalog>` - atlasy do PNG; 13 prostokątów, widać tylko zwrócony do patrzącego - `shared/object/impostor_cards.slang`, `Material::impostorCards`: nowy przebieg rysujący siatki musi go wybrać tak samo, inaczej korona wychodzi 2-3 razy gęstsza; atlas czytać tylko przez `impostorTexel` - mipmapy są losowane; porównanie z modelem: `ENGINE_LOD=0` i `ENGINE_LOD_SCALE=0.01`); liście 3DS z teksturą alfa to próg alfy w G-Bufferze, nie mieszanie; animacja postaci: `GltfAnimator` - klip po nazwie, przejścia, klipy jednorazowe; `GltfSkinnedInstance::setVisible` ukrywa też części) |
| `physics/` | własny silnik fizyki (biblioteka `engine3d_physics`, tylko `core/math.h`; interfejs `engine3d::TaskSystem` (`threading/task_system.h`) implementowany przez `JobSystem`; `Engine::attachPhysics` wstrzykuje wspólną pulę wątków, `PHYS_SINGLE_THREAD=1` wyłącza; `PROFILE_SCOPE` trafia do `ENGINE_PROFILE=1` jako `fizyka.*`; teren w trybie równoległym musi być thread-safe): `PhysicsWorld` (ciała statyczne/kinematyczne/dynamiczne; tensor bezwładności w świecie `invInertiaWorld` - po ręcznej zmianie orientacji/masy ciała odświeża go `refreshInertia` albo początek podkroku; duże światy `shiftOrigin(przesunięcie, prędkość)`, pole grawitacji `setGravityField`, opór powietrza `applyDrag/applyDragAt`, `step(dt)` stały krok 1/60 = 4 podkroki x 3 iteracje (`substeps`, `solverIterations`; kontakty spekulacyjne `speculativeDistance`), faza szeroka: trwała lista par grubych AABB `broadPairs_` (o nowe pary pyta drzewo tylko ciało z przebudowanym liściem - `markProxyMoved`), zapytania przez drzewo AABB `aabb_tree.h` (szeroka kopia 4-kierunkowa SIMD po `prepareQueries()` - wołać przed serią wielu zapytań, nie równolegle z nimi; po zmianie drzewa zapytania idą binarnym), `raycast`, `overlapSphere`, `contactEvents`, warstwy `layer`/`collidesWith`), `collision.h` (kula/kapsuła/pudło OBB/teren jako `HeightFunction`), `quaternionToEuler` (kolejność `TransformComponent`), przeguby `createJoint` (`JointType`: Ball - stożek + opór, Hinge/Slider - limit i silnik, Distance - pręt/lina/sprężyna), wyzwalacze `isTrigger` + `triggerEvents`, woda `addWater` (wypór), siatka trójkątów `Shape::triangleMesh(TriangleMesh::create(...))` (tylko statyczna, `triangle_mesh.h`), otoczka wypukła `Shape::convex(ConvexHull::create(punkty))` i kształt złożony `Shape::compoundOf(CompoundShape::create(części))` (ciało stawiać w `środek + centerOffset()`), GJK `gjk.h` + SAT, wiele manifoldów na parę `collideMulti`; pojazd na promieniach `vehicle.h` (`Vehicle::update` przed `step`, `applyForceAt`), `collisionGroup`, `ragdoll.h` (`spawnRagdoll`); liny i tkaniny XPBD `cloth.h` (`Cloth::rope/sheet`, `pin`/`attach` do ciała, `cloth.step(dt, world)` PRZED `world.step` - impulsy tkaniny zmieniają prędkości ciał; zderzenia z ciałami/terenem przez `penetrations` raz na klatkę, dwustronne; koszt rośnie z `substeps` x liczba więzów - hamak ze skrzynią potrzebuje 32 kroków, flaga 16; siatkę rysuje gra przez `updateMesh`; chwyt myszą `raycast` + `grab`/`moveGrab`/`release`); rozpad Voronoi `fracture.h` (`voronoiFracture` - odłamki pudła/otoczki jako `ConvexHull` + `outerFace` (powierzchnia czy przełom), `fractureBody` - podmiana ciała na odłamki z zachowaniem masy i pędu; slot usuniętego ciała może dostać pierwszy odłamek - gra zapomina stare id PRZED rozbiciem; ok. 0,4 ms na 14 odłamków; 12_physics: energia uderzenia z `contactEvents` - `ContactEvent::impulse` to prędkość zbliżania [m/s]); rzut kształtu `shapeCast`/`sphereCast`, `penetrations`; kontroler postaci `character_controller.h` (`moveCharacter`: ślizg, stopnie, zbocza, `wallsOnly`); CCD, ciepły start, wyspy (`continuousCollision`, `warmStarting`; lista `contacts_` jest zawsze posortowana kluczem pary `contactKey` - teren wpleciony za parami ciała - bo ciepły start szuka poprzednich kontaktów jednym przejściem obu list; nowe źródło kontaktów musi zachować ten porządek; pamięć kolizji par z pudłami `contactCaching` (`ContactCache` w `SolverContact`: zaczepienia punktów na obu ciałach, położenie B względem A i parametry kształtów z ostatniego pełnego testu; pełny test co `cacheRefreshSubsteps` podkroków, `cachedPairs()`; 12_physics `PHYS_CACHE=0`)); solver kontaktów SIMD `simdSolver` (`contact_solver_wide.cpp` - kolory + paczki po 8 kontaktów: AVX2 albo 2 x SSE, wybór w czasie działania wg `core/cpu_features.h` (`cpuFeatures()`, `ENGINE_SIMD=sse` wymusza SSE; `simdLanes`, `wideLanes()`); obliczenia raz w `contact_solver_wide_kernel.inl`, włączone dla SSE i w `#pragma GCC target("avx2")`; ciała paczki z wierszy `wideBodies_` (64 B, transpozycja w rejestrach) - prędkości wracają do `bodies_` po każdej iteracji, nowy kod liczący na `bodies_` w trakcie iteracji solvera musi to uwzględnić (`loadWideVelocities`); bez FMA - wynik bit w bit jak zwykły solver; 12_physics `PHYS_SIMD=0|4`); solver kontaktów na wątkach `parallelSolver` (`Islands`/`Coloring` - kolorowanie grafu kontaktów dla jednej dużej wyspy/`Auto`; 12_physics: Coloring, `PHYS_STRESS=<n>` ściana skrzyń, `PHYS_SOLVER=islands`); ragdoll ze szkieletu Mixamo: `object/gltf/gltf_ragdoll.h` (`buildHumanoidRagdollRig`, `computeRagdollPose`); debuger fizyki: `physics_debug.h` (`buildDebugLines`) + `feature/gui/debug_lines_overlay.h` (`drawDebugLines3D`); testy `tests/physics_tests.cpp`; przykład-plac zabaw `examples/12_physics` (`PHYS_TEST=1` - w teście klatka = jeden krok 1/60 s, kroki testu w klatkach; `PHYS_DEBUG=1..3`) |
| `platform/` | SDL3: okno, zdarzenia, rozmiar ekranu, pad (`GamepadDevice`, `GamepadMapper`), `image_loader` (`ImageRgba`, `loadImageRgba`/`decodeImageRgba` przez SDL3_image) |

Mgła: dwie osobne - odległościowa `Renderer::setFogEnabled` i wolumetryczna z mapy `JsonMap::setVolumetricFogEnabled` (froxele liczone po G-Bufferze, tylko do
najdalszego widocznego punktu kolumny - `IRenderFeature::beforeLighting`, liczba plasterków to stała `kFroxelSlices`, bo `GetDimensions` obrazu 3D zawiesiło Intela Gen9; czytają mapę cieni słońca = promienie słońca, `ENGINE_FOG_SHADOWS=0` wyłącza; pas przy ziemi,
doliny; stan zostaje po zmianie mapy). 08_game: osobne ptaszki w ustawieniach, `GAME08_NOFOG=1` / `GAME08_NOVFOG=1`.

Dokumentacja (spis i ścieżki nauki: `doc/README.md`): `doc/1_podstawy`, `2_renderer`, `3_swiat`, `4_fizyka`, `5_gra`, `6_praktyka`, `osadnicy`, słownik `doc/slownik.md`. Rozdział o mechanizmie mówi: co daje,
jak działa, dlaczego tak (z odrzuconymi metodami), jak sprawdzić - nowa funkcja silnika = taki opis w swoim rozdziale i wiersz w tabeli w `doc/README.md`. Tabela wszystkich zmiennych `ENGINE_*`: `doc/6_praktyka/01_budowanie.md`.
PDF: `cmake --build build --target docs` (`tools/build_docs.py`). Diagramy: bloki ```plantuml w tekście (bez plików SVG), rysuje je lokalny serwer w Dockerze
(`tools/plantuml/compose.yml`, port 8765, `.vscode/settings.json`). Test `docs_check` sprawdza odnośniki.
Historia zmian: `changelog.md`.
Każda funkcja ma komentarz "co i po co" (dla uczącej się osoby, sprawdzony z kodem) - nowy kod też; brakujące opisy:
`python3 tools/doc_audit.py <katalog>` (stan 100%).

## Pułapki (już raz rozwiązane)

- G-Buffer (`gbufferAttachmentFormat`, 28 B/piksel): albedo RGBA8 sRGB, normalna i AO/emisja RGBA16F, cel 3 = R32G32F:
  głębokość w układzie kamery (0 - tło) + lakier. Pozycję świata odtwarza `gbufferWorldPosition` (`shared/material/gbuffer_output.slang`,
  względem kamery, nie przez invViewProj); głębokość musi być 32-bitowa (RGBA16F przy współrzędnych ~300 dawało shadow acne).
- Bias/normal-offset cieni skalowany rozmiarem teksela kaskady (`projectSunShadow`/`projectLocalShadow` w `engine/shaders/shared/shadows/shadow_projection.slang`;
  filtr PCF - `shadow_filter.slang`, wybór/mieszanie kaskad i zanikanie - `shadow_pcf.slang`).
- Teren teselowany rzuca cień potokiem `terrain_shadow` (ta sama teselacja i `shared/object/terrain_height.slang` co ekran) -
  zmiana wysokości terenu w shaderze musi iść przez tę wspólną funkcję, inaczej wrócą "cienie znikąd".
- Teselacja terenu: podział KAŻDEJ krawędzi liczy `terrainEdgeTess` (`shared/object/terrain_height.slang`) z jej długości na ekranie
  (rzut przez odległość środka od kamery; kawałek `48 / poziom teselacji` px - domyślnie 12, nigdy drobniej niż teksel mapy
  wysokości, a dalej niż tam, gdzie teksel ma tyle pikseli, kawałek rośnie z odległością - siatka upraszcza się w oddali;
  `ENGINE_TERRAIN_EDGE_PIXELS`) - nie jeden współczynnik na węzeł. Siatka CPU przy teselacji jest o poziom
  rzadsza (`cpuLodOf`) i bez mnożnika nachylenia. Tryb siatki od startu do zrzutów: `ENGINE_WIREFRAME=1`; ścieżka bez teselacji (karta bez `tessellationShader` - sama
  siatka CPU z LOD): `ENGINE_TESSELLATION=0`. Sąsiednie węzły o różnym LOD muszą dzielić wspólną krawędź identycznie,
  inaczej na granicach LOD są szczeliny (06_terrain: `L` - siatka, `[`/`]` - odległość LOD). Ta sama funkcja w `terrain_shadow`.
  Normalna terenu teselowanego: `terrainNormalAt` (różnice na odległość teksela) - krótszy odstęp daje oświetlenie w "schodki".
- Światło lokalne: `range` = odległość połowy jasności; światło i jego mapa cieni sięgają `range * kLightReachFactor`
  (2,5 - stała w `renderer_impl.h` i `light_types.slang`, muszą być równe). Okno w `light_eval.slang` gasi światło do zera
  na tej odległości, cień zanika w ostatnich 20% (`shadow_pcf.slang`). Światło sięgające dalej niż mapa cieni = ucięte cienie.
- `LightData.direction` jest jednostkowy (normalizuje go `setLights` w `renderer_core.cpp`) - shadery używają go bez `normalize`;
  nowe źródło danych świateł na GPU musi to zachować.
- `depthClamp` tylko dla kaskad słońca (ortho); w mapach cieni świateł lokalnych (perspektywa) psuje obcinanie.
- Casterzy kaskady słońca odrzucani względem obszaru odbiorców (`CascadeReceivers` - wycinek widoku od 90% poprzedniej
  kaskady, bo `shadow_pcf.slang` miesza ostatnie 10%); zmiana wyboru/mieszania kaskad w shaderze = zmiana `receiverNear`
  w `sun_shadow_cascades.cpp`, inaczej na granicy kaskad zgubią się cienie. `ENGINE_SHADOW_RECEIVER_CULL=0` - porównanie.
- Cienie słońca poruszają się płynnie (bez kwantyzacji kierunku - użytkownik woli płynne niż skokowe); zasięg ustawia gra `configureDirectionalShadow`
  (Osadnicy dopasowują go do kamery co klatkę). Gdy gra nie poda `startDistance`, renderer sam zaczyna kaskady
  przy najbliższej widocznej geometrii (granice siatek i węzłów terenu) i liczy zasięg od niej.
  `08_game`: `GAME08_MAP=demo.map GAME08_HOUR=12 GAME08_CAMY=900 GAME08_NOLIGHT=1 GAME08_NOFOG=1`; widok do pomiarów
  `GAME08_CAM=-110,290,-110,400,180,400` (x,y,z,cel), gęsty las (`forest.cpp`, modele 11_rpg) - `GAME08_FOREST=<mnożnik>`, 0 wyłącza,
  `GAME08_FOREST_ALL=1` - las na całym terenie (150 tys. roślin, test odrzucania), podgląd bloków/komórek odrzucania F4
  (`GAME08_CELLS=1`, F5 - zamrożenie; silnik: `Scene::setRenderCellsDebug`)
  (użytkownik ogląda cienie z wyłączonym światłem i mgłą - tryb `lightingEnabled == 0` w deferred.slang).
- Shadery - jedno miejsce na każdą rzecz (`engine/shaders/shared/<katalog>/`, układ w `shared/README.md`):
  `globals.slang` (sam UBO klatki - `cbuffer`; nowe pole UBO = tu i w `GlobalUBO` w `renderer_impl.h`), reszta setu 0 w osobnych
  modułach: `bindless.slang` (`textures[]`, `globalSampler`), `shadow_map.slang`, `environment_map.slang`, `instance_data.slang`,
  `scene_lights.slang` (`sceneLights`, `lightClusters`), `debug_views.slang` (`kDebug*`) - shader importuje to, czego używa, `surface.slang` (`SurfaceData`, `perturbNormal`), `gbuffer_output.slang` (`packGBuffer`),
  `noise.slang` (szumy), `normal_matrix.slang` (`normalMatrix(model)` - normalne do świata, poprawne przy nierównej skali), `atmosphere_scatter.slang` (rozpraszanie w atmosferze - skydome i atmosfera planet), `night_sky.slang` (gwiazdy, droga mleczna, tarcza słońca),
  `surface_lighting.slang` (`shadeSurface` - pętla świateł, cienie, złożenie wyniku; `applyAtmosphere` - mgła i mgła
  wojny, `shadeSurfaceForward`), jego części: `environment_lighting.slang` (`environmentSpecular`, `ambientLight` - też
  dla przebiegów RT), `layer_brdf.slang` (opalizacja, meszek), `sun_shadow.slang`, `surface_debug.slang` (podglądy F6). Obiekty nieprzezroczyste (też teren - `MaterialCompiler::writesGBuffer`) zapisują
  G-Buffer, oświetlenie liczy raz deferred; przezroczyste i woda wołają te same funkcje. NIE kopiować oświetlenia
  ani cbuffer do shaderów - nowy efekt świetlny dopisuje się w `surface_lighting.slang`.
- Ocean (`ocean/ocean.slang`, `object/ocean_renderer.cpp`, doc/3_swiat/06_ocean.md): fale FFT Tessendorfa (`OceanWaves`,
  `object/ocean_waves.cpp`, compute `ocean/ocean_fft.slang` + mipmapy `ocean_mips.slang` w `preRender`; 3 kaskady 256 x 256,
  obrazy w GENERAL w bindless `ocean_displacement0..2`/`ocean_slope0..2` - shader wierzchołków czyta bindless, binding 1 ma
  etap VERTEX). Siatka: 9 zagnieżdżonych poziomów wokół kamery (`appendOceanGrid`), węzły w stałych punktach świata i płynne
  przejście między poziomami (`gridPoint` w shaderze) - węzły jadące z kamerą = drżenie tafli w ruchu (komórka 0,5 m pod kamerą, wysoka
  kamera - x2^n), wierzchołek bierze mipmapę z tekselem ~2 komórek, resztę daje normalna
  w pikselu. Tafla nie zapisuje głębokości - indeksy siatki idą pierścieniami od dalekich do kamery (też `appendOceanGrid`),
  inna kolejność = "ząbki" na grzbietach. Łaty kaskad obrócone: `kCascadeRotationDegrees` (`ocean_spectrum.h`) = `kCascadeAxis`
  (`ocean_common.slang`), mapy fal czytać przez `toPatch`/`toWorld`, w pikselu przez `sampleWaveMap` (ograniczona anizotropia - `Sample` z 16x to ponad połowa kosztu tafli; sampler podany w `bindFeatureImage` nie działa: `textures[]` czyta się zawsze samplerem elementu 0). Grubość wody z głębokości sceny za taflą (nie z `waterLevel` - grzbiet nad piaskiem dawał "brak dna"
  i błękitne trójkąty), słońce = `sceneLights[0]`. Odbić sceny nie uśredniać z sąsiednich próbek (mniej migoczą w ruchu, ale użytkownik woli ostre). SSR w połowie rozdzielczości osobnym przebiegiem w
  `IRenderFeature::afterSceneCopy` (rzadsza siatka, `reflectionMain`), tylko przy Fresnelu > ~3,5%; `ENGINE_OCEAN_SSR=0`.
  Przy `setRayTracedReflections` ten sam przebieg idzie potokiem `reflectionRtMain`: gdzie SSR nie trafia - promień w BVH.
  Światła lokalne na wodzie: `addLocalLightsOnWater` (klastry, cienie, odblask `lightSpecular` wspólny ze słońcem).
  Kamera pod wodą (niżej niż tafla z falami - `OceanWaves::surfaceHeight`, odczyt z GPU `ocean_probe.slang`, nie
  `waterLevel`; przejrzystość `OceanConfig::waterClarity`): `renderUnderwater` - mgła wody na cały ekran (2 przebiegi: mnożenie przez
  przepuszczalność, dodanie toni) + tafla od spodu bez odrzucania ścian (`underwaterMain`, okno Snella); ocean zgłasza
  `Renderer::setCameraUnderwater` (zerowane co klatkę) - nowy przebieg "powietrzny" po scenie ma go sprawdzać.
  Wody nie widać (zapytanie o widoczność wokół rysowania tafli, wynik po 3 klatkach) - bez FFT i odbić; tafla rysuje się zawsze, a tuż
  nad wodą (`nearSurface`) fale liczą się mimo to - potrzebuje ich `surfaceHeight`.
  Morze wynika z wiatru: `OceanConfig::wind` (`OceanWind`: prędkość, kierunek, rozbieg), w grze `OceanRenderer::setWind`
  (płynnie, widmo liczone w tle), `ENGINE_OCEAN_WIND=prędkość[,kierunek[,rozbieg]]`; wiatr 0-60 m/s, 0 = gładka tafla (`calmFactor`, odbicie nieba z ekranu
  `reflectedScreenSky`, `push.mirror`); widmo JONSWAP + `cos^2s` w
  `object/ocean_spectrum.*` (CPU bez Vulkana, test `ocean_spectrum_tests`); `waveHeightScale` - skala świata gry.
  Wszystkie ustawienia na żywo: `OceanRenderer::setConfig` (suwaki - 16_sky_ocean: `OCEAN_PRESET=1..10`, `OCEAN_SKY=1..11`, `OCEAN_HOUR`, `OCEAN_PANEL=0`,
  `OCEAN_CAM=x,y,z,celX,celY,celZ`); czas fal sumuje się co klatkę (`waveTime_`), nie `czas x waveSpeed` - inaczej skok fal.
  Odblask słońca wymaga światła kierunkowego w scenie (skydome rysuje samą tarczę): `addSkySun` + co klatkę `updateSkySun`
  (`object/sky_sun.h`); szerokość odblasku z `OceanWaves::slopeDeviation`.
  Piana grzbietów: `OceanConfig::breakingFoam` (0..1 przy 12 m/s, rośnie z wiatrem, od 15 m/s smugi `windStreaks`; mapa JSON `breakingFoam`, domyślnie 0 -
  tylko przy brzegu); próg w odchyleniach ściśnięcia tafli (`crestFoamThreshold`), nie stały.
  Nowe źródło piany daje tylko pokrycie 0..1, wzór robi wspólne `foamLace`; drobny szum (piana, iskry `sparkleSlope`) musi gasnąć z `footprint` -
  inaczej migocze w ruchu.
  Obrazy fal i odbić są wspólne dla klatek w locie (piana czyta poprzednią klatkę) - kolejność zapewniają bariery
  na jednej kolejce grafiki (zakres bariery obejmuje wcześniejsze zgłoszenia), jak tablica nieba `skydome_lut`.
- `globalSampler` = sampler elementu 0 tablicy bindless (`defaultTex_`, `vk::kAllMipLevels`) - czyta nim każda tekstura, sampler
  podany przy teksturze nie działa. Próg alfy liści (nowy shader z `discard`) przez `cutoutAlpha` (`shared/material/cutout.slang`) - w G-Bufferze,
  cieniach i wypiekaniu impostorów tak samo; bez tego korony łysieją z odległością (mipmapy uśredniają alfę).
- Mgła wojny czytana przez `fogOfWarVisibility()` - wspólny sampler bindless powtarza teksturę, bez sprawdzenia
  zakresu UV odkryte miejsca pojawiały się drugi raz poza mapą (ocean sięga daleko za wyspę).
- Zmiana materiału encji: po podmianie `materialHandle` wyzerować `materialInstance`.
- Materiał (`Material`): świecenie `emissionColor` x `emissionStrength` (> 1 - bloom), `uvScale`/`uvOffset`, mapowanie
  trójplanarne `triplanarScale`, paralaksa `heightMapHandle`/`parallaxDepth` (`parallaxUv` w `material_sampling.slang` -
  nowy shader zwykłych siatek czyta wszystkie tekstury w UV po paralaksie; nie dla terenu i trójplanarnego),
  przemieszczenie z teselacją `displacementHeight`/`displacementMidLevel`/`tessellationEdgePixels`/`tessellationMaxFactor`
  (ta sama `heightMapHandle`; `MaterialManager::add` wybiera wtedy program `displacement`, cienie `displacement_shadow`,
  wspólne funkcje `shared/object/displacement.slang` - podział krawędzi z jej długości na ekranie, teselacja Phonga,
  odrzucanie trójkątów poza kadrem; samo wygładzanie Phonga bez mapy: `tessellationSmoothing` (modele MD2 - 03 `goblin_smooth`;
  cień wybiera `RenderPacket::tessellated`); siatka bazowa rzadka, z WSPÓLNYMI wierzchołkami (sześcian z `box` pęka na
  krawędziach, wierzchołki bieguna kuli mają różne u - wysokość przy v = 0/1 stała), mapa wysokości miękka (ostre
  uskoki = schodki); tylko G-Buffer, bez efektów forward; `ENGINE_DISPLACEMENT=0` - porównanie), szkło `transmission`/`ior`/`refractionStrength` (tylko z `blendMode` != Disabled; czyta
  kopię sceny - `shared/material/glass.slang`), lakier `clearcoat`/`clearcoatRoughness` (w G-Bufferze drugi kanał celu 3 -
  `encodeClearcoat`; maska "jest geometria" to głębokość > 0). Rozszerzenia glTF (clearcoat, transmission, ior,
  volume, dispersion, sheen, iridescence, anisotropy, emisja z barwą mapy `emissionTextureColor`) -> `applyGltfMaterialExtensions`.
  Warstwy materiału do `SurfaceData`: `applyMaterialLayers` (`material_sampling.slang`) - nowy shader materiału woła ją. Nowe pole `SurfaceData` = wartość domyślna w `surfaceDefaults()`
  (`shared/material/surface.slang`). Meszek `sheenColor`, `subsurface`, `iridescence`, anizotropię `anisotropy`/`anisotropyRotation` (metal
  szczotkowany; kierunek z osi u tekstury - `applyMaterialAnisotropy`) liczy tylko shader forward - obiekt
  nieprzezroczysty z nimi idzie do `OpaquePass` zamiast G-Buffera (`MaterialShaderParams::forwardShading`).
  Parametry materiału leżą w BUFORZE MATERIAŁÓW klatki (binding 5 setu 0): rekord `GpuMaterialData`
  (`push_constants.h`, 240 B) = `MaterialData` w `shared/material/material_data.slang` (kolor, PBR, indeksy tekstur, lakier,
  paralaksa, dane terenu: warstwy, mapa wysokości, teselacja + pakiet 48 liczb half w 24 słowach `pack` -
  `packMaterialParams` w `render_types.h` <-> `material*()`; wolne słowa 15-23, tablicę wolno powiększyć). Rekord
  na każdy RÓŻNY materiał w klatce: `prepareRenderPacket` liczy `RenderPacket::materialHash` (`materialBatchHash`),
  `assignMaterialRecords` (renderer_textures.cpp, początek `render`) daje paczkom o tym samym skrócie wspólny
  `materialIndex` (maks. `kMaxMaterialsPerFrame` = 8192; profil "rekordy materiałów"). Push constants obiektu to tylko
  80 B (`ObjectPushConstants` = `shared/object/object_push.slang`: macierz, `materialIndex`, `instanceBase`, `useInstances`,
  `lodFade`); w shaderze `material().pole` albo `const MaterialData mat = material();`. Nowe pole materiału = rekord
  C++, `MaterialData` HLSL, `makeGpuMaterial` i `materialBatchHash`. Serie instancji G-Buffera porównują `materialIndex`.
  `uvScrollSpeed` używa `timeSeconds` z UBO. Do paczki parametry trafiają przez `MaterialShaderParams` (`render_types.h`,
  `shaderParams`). Nowy shader zwykłych siatek: tekstury przez `sampleMaterialTexture`/`materialNormal`/
  `materialEmission`, UV przez `materialUv` (`shared/material/material_sampling.slang`). Galeria wszystkich materiałów:
  15_lights_materials (`material_gallery.cpp`, `LM_VIEW=2`; kamera `LM_CAMERA=x,y,z,celX,celY,celZ`).
- Uproszczone siatki: `MeshManager::loadDetailedMesh` (glTF statyczne i z kośćmi; `core/mesh_simplify.h` - zwijanie krawędzi z kwadrykami,
  liczone w tle, wynik wpina `adoptDetailedIndices` w `beginFrame`, przed ekstrakcją) - poziomy to fragmenty TEGO SAMEGO bufora
  indeksów (`GpuMesh::detail`), więc `indexCount` (pełna siatka) to nie rozmiar bufora. Wybór: `detailRange` (`render/mesh_detail.h`, test `mesh_lod_tests`) - błąd
  poniżej pół piksela G-Buffera (`DetailUse::Look`) / teksela mapy cieni (`DetailUse::Shape` - osobne wersje z `shapeOnly`, bez szwów; cień z testem alfy bierze `Look`); luźnych kartek nie rusza (`freezeCards`); wymaga granic paczki; przy RT G-Buffer pełny.
  Rysowanie w G-Bufferze i cieniach zawsze przez `IndexRange` (serie instancji też go porównują). `ENGINE_MESH_DETAIL=<piksele>`, 0 wyłącza.
- Potoki pełnych obiektów: `alphaTested` = false (glTF `OPAQUE` pomija alfę tekstury - `GltfTextureRef::ignoreAlpha`) -> G-Buffer `gbufferOpaquePipeline_` (bez discard), cienie `ShadowPipelines::sun/local` bez shadera
  pikseli; nowy shader G-Buffera podaje `shadeGBuffer(..., cutout)`. Tylne ściany tylko przez `backFacesVisible` (dwustronny materiał i siatka otwarta albo
  z dziurami; zamknięta bryła - `isClosedMesh` - ich nie rysuje, inaczej przebija podszewka). Granice postaci: `poseBoundsMin/Max` z `setJointMatrices`.
- Siatka widoczna z obu stron (spadochron, liście, kartka): `Material::cullMode = CullMode::Disabled` - nie podwajać trójkątów. Zwykłe siatki
  idą wtedy potokiem `gbufferDoubleSidedPipeline_`, a `shadeGBuffer` odwraca normalną tylnej strony (`SV_IsFrontFace`).
- Obraz zapisywany z compute (`RWTexture*`): bez atrybutu kompilator deklaruje format `Rgba32f` - obraz innego formatu
  (np. R16G16B16A16) dostaje niezdefiniowane wartości. Dopisać `[[vk::image_format("rgba16f")]]`,
  sprawdzić `spirv-dis ... | grep TypeImage`. Wpisy walidacji w logu mają
  znacznik `[VALIDATION]` - szukać bez rozróżniania wielkości liter (`grep -ci '\[validation\]'`).
- Pozycja myszy SDL to (0,0) przed pierwszym ruchem — przewijanie krawędzią ekranu dopiero po ruchu myszy.
- Napis HUD (`setTextLabel`, `addOverlayText`): `y` = LINIA BAZOWA, nie górna krawędź - od góry prostokąta: `y + gui->letterHeight(skala)`.
  Widgety (też `GuiStaticText`) mają `x, y` w lewym górnym rogu; w widgecie `guiLetterHeight`/`guiCenteredBaseline`, nie własne `28 * 0.7`.
  Tekst w GUI podłącza `gui->useEngineText(engine)` (`gui.h`; wielkość napisów w oknach nie zależy od wysokości z `loadFont`).
- Kółko myszy: używać `InputSnapshot::mouseWheelF` (float), nie wersji int.
- Obiekty półprzezroczyste nie zapisują głębokości (w TransparentPass depth jest tylko do odczytu), więc złożony model
  z alfą pokazuje swoje wnętrze warstwami. Dla podglądów/hologramów ustaw `Material::depthPrepass = true`
  (`TransparentDepthPrepass` zapisuje głębokość w części 1 klatki, potem widać tylko najbliższą powierzchnię).
- `JobSystem::parallelFor` wykonuje też wątek wywołujący - bufory "na wątek" indeksować `jobs.currentSlot()`
  (rozmiar `threadCount() + 1`), nie `currentWorkerIndex()`.
- Podmiana tekstury / samplera, który mogą czytać klatki w locie: `retireTexture` + `queueDescriptorWrite`
  (renderer_textures.cpp), nie `vkDeviceWaitIdle`. Feature czytający kopię koloru sceny: `needsSceneColor() = true`.
- Tekstury osadzone w glTF/GLB są trzymane w pamięci (`GltfTextureRef`) i ładowane przez `loadTextureFromRgba8`;
  nie zapisywać tymczasowych BMP. Dane akcesorów czytać tylko przez `readFloats`/`accessorView` (zakresy, `byteStride`, liczby całkowite),
  uszkodzony plik = wyjątek; test `gltf_tests`. Nowe pole tekstury w glTF = `GltfTextureRef` + `source(...)` w `model_gltf.cpp`.
- Bufory GPU: nie tworzyć `VkBuffer`/`VkDeviceMemory` ręcznie - `VulkanBuffer` (host: `upload`/`uploadAt`, VRAM:
  `createDeviceLocal`). Bufory per klatka (GUI, napisy, kości, lokalne wolumeny mgły) mają własny slot na klatkę.
- `Terrain::Node::sizeXZ` to POŁOWA boku węzła - granice brać z `boundsMin/boundsMax`.
- `TerrainPlacementComponent` odświeża Y po zmianie pozycji XZ albo `Terrain::heightmapVersion()`; po `setHeightmap`
  trzeba przebudować siatkę terenu (`buildMesh`), nie tylko ustawić dane.
- Nie zakładaj kolejności GPU bez wartości timeline: upload siatek może iść osobną kolejką transferową
  (`transferTimeline()`), a grafika robi acquire dopiero po jej wartości. Zwalnianie buforów obrazów i siatek
  planuj przez `resource_retirement` na `graphicsTimeline()`, nie przez odliczanie klatek CPU.
- Push constants: struktury w `render/push_constants.h` (static_assert na rozmiar) muszą mieć ten sam układ co blok
  w shaderze - obiekt: `shared/object/object_push.slang` (dostarcza `shared/material/material_data.slang` numer rekordu), cienie: `shared/object/shadow_push.slang`
  (import, nie kopiować bloku do shadera); nowe pole dopisać w obu miejscach. Do push constants trafia tylko to, co
  różni się między rysowaniami - parametry materiału idą do rekordu w buforze materiałów.
- Dane terenu w paczce to `RenderPacket::terrain` (`TerrainSurface`, wspólny dla paczek jednego terenu); indeksy
  tekstur warstw ustala `resolveTerrainSurfaces` w `render()` (jeden wątek) - nie zmieniać go w `prepareRenderPacket`
  (wołane równolegle).
- Bufory siatek z `loadMesh` są DEVICE_LOCAL (CPU nie może ich mapować) - dane trafiają do GPU w
  `MeshManager::flushUploads` przed renderem. Siatka zmieniana co klatkę: `updateMesh` (pamięć hosta).
- `AudioSystem`: wątek audio nie bierze muteksu i nie alokuje - nowe funkcje wysyłają mu `Command` przez kolejkę;
  muzyka idzie przez wątek strumienia (`fillTrack`) i bufor pierścieniowy.
- Siatki tworzone w trakcie gry: stała nazwa + `loadMesh` (nadpisanie jest bezpieczne - stare bufory idą do retire),
  a przy usuwaniu obiektu `MeshManager::removeMesh`. Unikalne nazwy bez zwalniania = wyciek VRAM. Osadnicy: siatki
  świata mają prefiks `meshPrefix_`, `~World` zwalnia je i teren (`Terrain::releaseMeshes`).
- Osadnicy: odwołania między obiektami to `Ref<T>` (`slot_ref.h`, indeks + generacja) - nowe pole-odwołanie
  deklarować jako `Ref<...>`, nie `int`. Nowy obiekt = `freeX_.allocate(wektor, gameTime)` (ponowne użycie slotu),
  śmierć = `freeX_.release(id, gameTime)`; nie `push_back`. Indeks trzymany poza strukturami świata (lokalne listy)
  może po kwarantannie (5 s gry) wskazywać inny obiekt - sprawdzać alive na bieżąco.
- Osadnicy: AI (klasa `AiPlanner`, `ai_planner.h/.cpp`, w World pole `ai_`) zna mapę tylko przez
  `knows(f, p)` (mgła wojny AI, `fog_[f]`) - nowa decyzja AI o surowcach albo
  wrogu musi filtrować przez `knows`, inaczej AI "widzi przez mgłę". Budynki frakcji: `eco_[f].own[typ]`.
- Osadnicy: terytorium to klasa `Territory` (`territory*.cpp`, pole `territory_`); zmiana granic nie niszczy dróg wroga, tylko je przejmuje (`Territory::takeOverRoadsOnLostLand`)
  - flaga może zmienić `faction`; kod trzymający indeks flagi (tragarz `atFlag`/`jobFlag`, zlecenie `sourceFlag`)
  musi sprawdzać frakcję, nie tylko `alive`.
- Osadnicy: `World::simulate` (stan gry, kilka razy na klatkę) vs `World::present` (modele, mgła, słupki - raz na
  klatkę). Zmiana terytorium → `markTerritoryChanged()` (mapa właścicieli), zmiana flag/dróg → `transport_.roadGraphChanged()`
  (pamięć odległości `networkFrom`) - inaczej zapytania zwrócą stare wyniki.

## Przykład 10_settlers (gra RTS w stylu Osadników)

Katalogi = warstwy (include zawsze z katalogiem, np. `"rules/settlers_defs.h"`; mapa w `main.cpp`):
`model/` dane obiektów bez silnika, `rules/` reguły i balans (biblioteka `settlers_rules`, linkowana też przez testy
bez okna w `tests/` - nie może zależeć od `World` ani silnika renderującego), `world/` symulacja, `logistics/`
transport, `territory/` granice, `ai/`, `app/` aplikacja i GUI, `test/` testy UI. Nowy plik .cpp = wpis w `CMakeLists.txt`.
Podział: `World` (`world/settlers_world.h`, pliki `world_*.cpp`) = symulacja, bez wejścia i GUI; wydzielone z niej klasy
`AiPlanner` (komputerowy przeciwnik) i `Transport` (trasy po drogach, zlecenia, tragarze - `transport*.cpp`)
czytają i zmieniają świat przez referencję `w_` (są `friend` World);
`SettlersApp` (`settlers_app.h`, pliki `app_*.cpp`) = prezentacja, wejście, HUD, dźwięk, debug, testy.
Dane obiektów: `world_state.h`. Reguły niezależne od GPU: `StockView`/`StockLedger` (`stock_ledger.*`),
`ProductionPlanner` (`production_planner.*`, `economy_snapshot.h`, `ai_economy_rules.h`) i `RoadNetwork`
(`road_network.*`). `world_economy.cpp` jest adapterem księgowania, `world_logistics.cpp` obsługuje potrzeby
warsztatów i zlecenia, `world_jobs.cpp` - ludność i przydział prac. AI: `ai_planner.cpp` koordynuje,
`ai_economy.cpp` ustala priorytety, `ai_placement.cpp` szuka lokalizacji, `ai_military.cpp` prowadzi wojsko.
Efekty pracy warsztatów: `app_particles.cpp` (`workshopEffects` - punkty komina/piły/kowadła w układzie modelu z
`settlers_assets.cpp`; system budowany od nowa w `newWorld`, bo każda partia ma nową scenę).
Komunikaty: `pushMessage(tekst, MsgKind::...)` (nie kolor RGB), powtarzane - przez `messageDue(lastTime, kXxxInterval)`.
Testy UI: scenariusz `app_tests.cpp`, testy symulacji w `tests_economy/military/systems.cpp` (biegną kolejno na jednym
świecie - test sam przygotowuje warunki i sprząta), dostęp do prywatnych części `World` tylko przez `world_test_access.h`
(nie dopisywać metod `...Public` do `World`).
Testy bez okna: `cmake --build build --target settlers_economy_tests` i `ctest --test-dir build --output-on-failure`.
Przewodnik po odpowiedzialnościach: `doc/osadnicy/03_architektura_ekonomii.md`.
Panel budowy to `GuiToolbar` z silnika (`app_buildbar.cpp` dostarcza tylko ikony i treść kart).
Zasada: elementy przydatne innym grom (GUI, ustawienia, szum, matematyka) trafiają do `engine/`, a nie do przykładu.
Zapis gry (`world_save.cpp`, `app_save.cpp`): nowe pole stanu w Building/Unit/Flag/Road/FactionState = dopisać je
w odpowiednim `fields(...)` - test `saveLoadTest` (zapis -> wczytanie -> zapis identyczny) wykryje pominięcie
tylko dla pól już na liście. Obiekty odwołują się indeksami - przy wczytaniu zachowujemy kolejność i martwe pozycje.
Mapa plików i opis każdego modułu: komentarz na górze `main.cpp`, `settlers_world.h`, `settlers_app.h`.
Wszystkie liczby balansu: `settlers_defs.h/.cpp` (budynki, `productionDef` - co produkuje i zużywa warsztat,
jednostki, nazwy/kolory towarów). Nowy warsztat = wpis w obu tabelach + model (`settlers_assets.cpp`) + ikona
(`app_buildbar.cpp`) + pozycja w `kBuildMenu`; zachowanie wynika z `WorkKind`; dla AI: producent towaru w
`ProductionPlanner::plan` (`production_planner.cpp`), ewentualnie proporcja w `kAiRatios` (`ai_economy_rules.h`) - czasy pracy dostroić pomiarem (log "wydajność").
AI to planista potrzeb (bez listy budowy) - decyzje w logu `[ai]` (`SETTLERS_AILOG=1` lub autoplay).

Tryby uruchomienia (zmienne środowiskowe):

| Zmienna | Działanie |
|---|---|
| `SETTLERS_UITEST=1` | test UI (wstrzykuje zdarzenia SDL) + testy symulacji; kończy się linią `koniec, błędów: N` |
| `SETTLERS_UITEST_KEEP=1` | nie zamyka okna po teście |
| `SETTLERS_AUTOPLAY=<s>` + `SETTLERS_SPEED=<x>` | AI gra za obie strony, log `[autoplay]` co 30 s gry (budynki, place, transport, wydajność) i decyzje `[ai]` |
| `SETTLERS_AILOG=1` | decyzje AI (`[ai] ... buduje X - powód`) także w zwykłej grze |
| `SETTLERS_FLAGDUMP=1` | przy końcu autoplay wypisuje flagi z towarami |
| `SETTLERS_DEBUG=1|2` | tryb debug od startu (jak F3) |
| `SETTLERS_OPEN=settings|controls|help|demo|economy|game` | otwiera okno / rozpoczyna partię od razu |
| `SETTLERS_PLACE=<n>` | z `OPEN=game`: od razu tryb stawiania n-tego budynku (podgląd na środku ekranu) |
| `SETTLERS_HOVERBAR=<n>` | kursor nad n-tym przyciskiem paska budowy (0-8, -1 droga) - do zrzutów karty informacji |
| `SETTLERS_CAMERA=<odl>` | odległość kamery (do zrzutów ekranu) |
| `SETTLERS_SHOWCASE=1` | wszystkie budynki obok siebie (warsztaty "pracują" - zrzuty efektów cząsteczkowych) |
| `SETTLERS_SAVEAT=<s>` | z autoplay: zapis w tej chwili gry do `save/settlers_autoplay_save.json` |
| `SETTLERS_OPEN=load` (+ `SETTLERS_LOAD=<plik>`) | start od wczytania zapisu (domyślnie `save/settlers_save.json`) |
| `SETTLERS_SEED=<n>` | stała mapa (ziarno w logu "Nowa gra: ziarno mapy") - porównania AI przed/po zmianie |
| `SETTLERS_AIFOG=0` | AI bez mgły wojny (zna całą mapę) |
| `SETTLERS_NOFOG=1` | bez mgły wojny (zrzuty całej mapy; w pokazie AI i autoplay mgły i tak nie ma) |
| `SETTLERS_STRESS=<n>` | każda strona dostaje n osadników więcej (wydajność; FPS w logu autoplay) |
| `SETTLERS_SHADOW_QUALITY=0..3` | preset cieni od startu (0 wyłączone, 3 wysokie) - porównania zrzutów |
| `SETTLERS_AMBIENT=<siła>` | siła światła otoczenia (domyślnie 0,45) - strojenie jasności zboczy bez przebudowy |
| `SETTLERS_SELECT=barracks` | z `OPEN=game`: gotowe koszary obok zamku, zaznaczone (zrzut okna koszar) |

Weryfikacja zmian: build bez ostrzeżeń → `SETTLERS_UITEST=1` (kilka razy, mapy są losowe) →
`SETTLERS_AUTOPLAY=900 SETTLERS_SPEED=24` → zrzut ekranu: najlepiej z silnika `ENGINE_SCREENSHOT=plik.png
ENGINE_SCREENSHOT_TIME=<s>` (log "Zrzut ekranu zapisany", nie zależy od aktywnego okna), ewentualnie
`spectacle -a -b -n -o plik.png` po uruchomieniu gry w tle.
Testy klikające w menu bywają niestabilne, gdy użytkownik rusza prawdziwą myszą — powtórzyć przebieg.
`spectacle -a` łapie AKTYWNE okno - gdy użytkownik gra równolegle, zrzut może pokazać jego grę (sprawdź czas/stan).

Ustawienia gracza: `save/settlers_settings.json` (w trybach testowych nie są wczytywane ani zapisywane).

## Przykład 11_rpg (RPG akcji, kamera z trzeciej osoby)

Warstwy jak w Osadnikach: `rules/rpg_defs.h` (wszystkie liczby, nazwy klipów), `world/` (symulacja bez grafiki,
teren przez `TerrainQuery`, wejście jako `HeroCommand`), `app/` (`RpgApp`: modele glTF + `GltfAnimator`, kamera,
HUD), `test/`. Moment trafienia ciosu liczy symulacja (`AttackDef::impact`), animacja dostaje tempo
`czas klipu / AttackDef::duration`. Menu (`app_menus.cpp`: menu główne, pauza, sterowanie, `GameSettingsWindow`; ustawienia w `save/rpg_settings.json`),
teren z 8 warstw z reguł (`app_terrain.cpp`). Tryby: `RPG_UITEST=1` (start w menu, klika 'Nowa gra'; testy symulacji na KOPII `World`, bez śladów w grze),
`RPG_AUTOPLAY=<s>` + `RPG_SPEED=<x>` (bot przechodzi misję, log `[autoplay]`), `RPG_CAMERA=<odl>`, `RPG_OPEN=game|pause|settings|controls`, `RPG_SHOWCASE=1` (modele roślin w rzędzie), `RPG_HOUR=<godzina>` (start o danej porze; zegar `World::clockHours`, pora dnia - `app_daynight.cpp`; latarnie,
okna i pochodnie nocą - `app_lights.cpp`; `RPG_HERO_AT=house|tent` - bohater przy lampie, do zrzutów cieni).
Roślinność: modele drzew/krzewów/trawy (`app_vegetation.cpp`), drzewa to rekwizyty świata z kolizją, krzewy i trawa - dekoracja aplikacji.
Teren: `assets/teren/rpg_wyspa/terrain.json` (heightmapa wyspy, gęstsze kafelkowanie tekstur), mapa `assets/maps/rpg_dolina.map`.
Fizyka (`world/world_physics.cpp`): rekwizyty statyczne, żywe postacie = kinematyczne kapsuły (ruch liczy gra), skrzynie/beczki/mikstury
dynamiczne (`World::loose`), pokonana postać = ragdoll (`Actor::ragdoll`, szablony `World::heroRagdoll/goblinRagdoll` ustawia app przed `create`,
które je zachowuje), app rysuje go w `syncRagdoll`. Misja 2 (`DestroyPowder`/`ReportPowder`): skład `World::depot`, beczki `LooseKind::PowderBarrel`
(lont `fuse`, `explode`). Ruch goblinów i bota: `World::steer` (A* na `nav_`, `world_nav.cpp`) zamiast kierunku wprost; przeszkody przy ruchu -
kontroler postaci (`moveActor`, tryb `wallsOnly`, warstwa `layer::kStatic`), kamera - `sphereCast`. Efekty: `app_effects.cpp`
(jeden `ParticleSystem effects_`, emitery po nazwie). Studnia/starszy po stronie placu bez dróg (`plazaYaw_`) - nowe rekwizyty wioski nie mogą stać na drogach do obozu i składu.
Stałe porównywane po adresie (`AttackDef`, `EnemyDef`) muszą być `inline constexpr` w nagłówku.

## Przykład 13_space (gra kosmiczna "Szlak Orbitalny")

Warstwy: `sim/` = symulacja bez okna (biblioteka `space_sim`, testy `tests/space_tests.cpp`), `app/` = grafika, wejście, HUD,
mapa (`SpaceApp`, mapa plików w `space_app.h` i `main.cpp`). Wszystko, co dotyczy orbit, w `double` (`DVec3` = `engine3d::Vec3T<double>`, `sim/dvec3.h` dodaje tylko działania orbitalne); float tylko przy statku.
`FlightSim` (`sim/flight_sim.h`) trzyma `PhysicsWorld` jako "bańkę" wokół statku (`origin_`): Surface (przy ziemi, grawitacja, kolidery
z kafli terenu), FreeFall (bańka spada po orbicie, zero grawitacji), Rails (przyspieszenie czasu - sam ruch po orbicie).
Grawitacja: wszystkie ciała naraz metodą Encke'a (`sim/gravity.*`: stożkowa + odchyłka RK4).
Ciała też w pełnej grawitacji: efemeryda `sim/ephemeris.*` (wszystkie ciała RK4, Hermite 5. stopnia, kawałki na żądanie, wspólne dla kopii
i bezpieczne dla wątków, gra robi `prefetch` 60 dni naprzód; ok. 40 MB na rok gry) - `relativeState` z niej, wszystkie ciała naraz `absoluteStates`; `orbitRadius`/`angularSpeed`/`phase0` to tylko orbita POCZĄTKOWA (przybliżenia planisty).
Wyraz pośredni = przyciąganie wszystkich ciał w środku ciała odniesienia (także gwiazdy) - zgodne z efemerydą, bez skoku na granicy strefy.
Nowe ciało / zmiana orbity: sprawdzić stabilność (księżyc najwyżej ok. 0,3 sfery Hilla planety; test `systemTests`).
Ruch po orbicie zawsze przez `propagatePerturbed`/`FlightSim::coast`, nie `propagate`. Przy granicy strefy orbita chwilowa kłamie - perycentrum z prognozy (`lowestPoint`).
Prognoza dla mapy/autopilota: `FlightSim::predict` (tor zaburzony: odcinek trzyma próbki z każdego kroku Encke'a, `at(t)` - Hermite);
asysta czy wprost - `bestAssist` decyduje w pełnym modelu (`exactCost` + zapas na korekty; zwraca plan z `refined = true` - nie wołać `refine` drugi raz);
planista liczy na stożkowych (`TrajectoryPredictor(system)`), a jego zapłony dopracowuje `Planner::refine` / `correctionExact` /
`refinePeriapsis` (`planner_refine.cpp`) - nowy plan w autopilocie albo guziku też przez nie. Porównanie metod: `SPACE_GRAVITY_REPORT=1 ./bin/space_tests`; jedna grupa testów: `SPACE_TESTS_ONLY=autopilot ./bin/space_tests` (fragment nazwy funkcji). Bańka fizyki: przesuwanie `PhysicsWorld::shiftOrigin`, pływy - pole grawitacji silnika ustawiane tylko na czas kroku (względem statku), opór odłamków `applyDrag`. Czy plan `O` dociera do celu (orbita zwykła i wsteczna, kilka celów i chwil): `./bin/space_plan_check` (`tools/plan_check.cpp`, `-v` - wszystkie, `cel nachylenie start` - jeden przypadek).
`Autopilot` steruje tylko tak jak gracz (przepustnica, kierunek, stopnie). Planety się nie obracają, orbity w płaszczyźnie XZ.
Pliki: autopilot (`autopilot.cpp` misja, `autopilot_landing.cpp`, `autopilot_dock.cpp`), planista (`planner.cpp` wokół ciała, `planner_transfer.cpp` przeloty), mapa (`app_map.cpp`, `app_node_editor.cpp`, `map_common.h`), misje `app_missions.cpp`.
Asysta grawitacyjna: `planner_assist.cpp` (`bestAssist` wybiera ciało, `assisted` - księżyc, `planetAssist` - planeta: Lambert dla dwóch odcinków, `correctionVia` - korekta na pełnej prognozie, `findFlybys` - podpis "asysta" na mapie; liczy się w tle - `std::async`). Autopilot z `useAssist` pamięta planowany przelot (`assistBody_`, strona `turn`, chwila przylotu) - korekty celują najpierw w mijaną planetę. Prognoza wokół gwiazdy sięga 2e6 s (Szron).
Stopień czekający na orbicie: `ParkedStage` (`sim/flight_dock.cpp`) - daleko wzór Keplera, blisko (< 1,8 km) bryła; `undock`/`dock`, `dockInfo`, `Planner::rendezvous`, `Autopilot::keepStage` (przełącznik w menu).
Kopia `FlightSim` = szybki zapis (cały stan jest wartością) - nowe pole stanu nie może być wskaźnikiem do wnętrza obiektu.
Zapis na dysk: `FlightRecord` (`sim/flight_record.*`, `record`/`restore`, test `recordTests`) + `app_save.cpp` (misja, cele) - nowe pole stanu dopisać tam.
Nagrzewanie przy wejściu w atmosferę: `sim/heating.h` (wzory i stałe, `HeatState` - dno z osłoną ablacyjną i dziób), `FlightSim::updateHeating` z `applyAerodynamics`, test `heatingTests`.
Dokumentacja (wzory, gdzie co liczone, podręcznik pilota z liczbami z pomiarów): `examples/13_space/doc/` - zmiana mas, silników, planet,
klawiszy albo planisty wymaga jej aktualizacji.
Wysokość terenu: jedna funkcja `PlanetTerrain::height`, te same kafle rysuje grafika i dostaje fizyka.
Tryby: `SPACE_TEST=1` (lot ręczny klawiszami + cała misja, `koniec, błędów: N`; w testach stały krok 1/60 s na klatkę - klawisze wg numerów klatek), `SPACE_TEST=tutorial` (bot przechodzi samouczek `app_tutorial.cpp` klawiszami), `SPACE_START=tutorial|pad|orbit|high|polar|target|moon|landing|base|surface|moonsurface|return|home|dock|inner|ash|innersurface|ashsurface|sky|spark|giant|ice|sparksurface|icesurface|assistspark|assistice|lagrange|chute|entry` (chute - lądownik na spadochronie nad Modrą, do zrzutów; entry - wejście w atmosferę 2,6 km/s dnem do przodu, panel nagrzewania), `SPACE_MENU=exercises` (podmenu ćwiczeń),
`SPACE_AUTO=1`, `SPACE_MAP=1` (+ `SPACE_ASSIST=1` - plan z asystą Perły), `SPACE_HELP=1`, `SPACE_NOHUD=1`, `SPACE_DEBUG=1`, `SPACE_CAM=yaw,pitch,odl`, `SPACE_SPEED=<x>`.
Ciała: Zorza, Modra (dom), Perła, Rdza (`kTarget`), Żar (`kInner`, bliżej gwiazdy), Popiół (`kInnerMoon`), Iskra (`kSpark`, przy Zorzy - przez Żar), olbrzym Grom (`kGiant`), Szron (`kIce`, daleko - przez Grom); nowe ciało = `bodies.*` (z `genitive`), `planet_terrain.cpp`, `bodyNames`. Fazy Gromu i Szronu (`kOuterRewind`) dobrane tak, żeby okno z asystą nie zahaczało o Rdzę.
Misje: `MissionKind`/`Goal` (`newGame`, `goalReached`, `missionTarget_`). Misja L1 (`MissionKind::Lagrange`): punkt `sim/lagrange.h`, planista `planner_lagrange.cpp` (`toLagrange`, `holdL1`, `aimAtL1`), autopilot `AutoTask::Lagrange`, cele `ReachL1`/`HoldL1` (`updateL1Hold`). Baza na każdym ciele (płaski plac na równiku, na Modrej wyrzutnia):
`PlanetTerrain::baseDir`, `FlightSim::baseDistance`, ocena lądowania `sim/landing_score.h`; autopilot celuje w bazę (`Autopilot::aimAtBase`). Kursor systemowy GUI: `InputSnapshot::mouseDeltaX` jest wtedy zawsze 0 - gra liczy ruch myszy z `mouseX/Y`.
Pułapki: ciała połączone przegubem nie zderzają się (zaczepy wyrzutni trzyma osobne ciało `anchor_`, nie platforma); blok push
constants to `[[vk::push_constant]] ConstantBuffer<T> push;` (pola z prefiksem `push.`); swapchain jest sRGB - kolory HUD liniowe
(ciemne = bardzo małe wartości); mgła odległości wyłączona (`setFogEnabled(false)` po `applyAll`), bo zastępuje ją atmosfera;
kosmos wymaga `Renderer::setSunHorizonEnabled(false)`, inaczej światło z dołu (y < 0) nie rzuca cieni;
`LightComponent::direction` światła kierunkowego to kierunek DO słońca.

## Przykład 14_imperium („Imperium Przekładni”, Epoki I–II)

Plan sześciu epok i decyzje: `examples/14_imperium/doc/plan.md`, opis kodu: `doc/jak_dziala_gra.md` (cała dokumentacja
gry w katalogu gry). Warstwy: `rules/imp_defs.*` (wszystkie liczby), `model/world_state.h`, `world/` (klasa `World`,
biblioteka `imperium_sim` bez okna - testy `tests/imperium_tests.cpp`, `IMP_TESTS_ONLY=<grupa>`), `ai/rival_ai.*`, `app/`.
Logistyka RTS (zlecenia, tragarze, terytorium) jest w grze, nie w silniku. Tragarze jak w 10_settlers (pula, cała trasa,
do 2 sztuk z flagi). AI i gracz zmieniają świat tymi samymi poleceniami (`placeBuilding`, `buildRoad`, `connectFlag`,
`placeFieldPlot`, `setResearch`) - AI nie zmienia stanu wprost. Obiekty w wektorach, indeks = id, martwe zostają
(slot budynku rozebranego w kroku postawienia wraca do `freeBuildingSlots_`). Referencje do `world.buildings[...]`
nieważne po dodaniu budynku (realokacja). Nowe pole stanu = `world_save.cpp` (test zapis -> wczytanie -> zapis
identyczny). Tryby: `IMP_UITEST=1`, `IMP_AUTOPLAY=<s>` + `IMP_SPEED`, `IMP_OPEN=game|tech|stats|economy|settings`, `IMP_SHOWCASE=1` (wszystkie budynki),
`IMP_SEED`, `IMP_CAMERA`. Budynki z części `MeshBuilder::setUvScale` + tekstury proceduralne (`app_assets.cpp`). Drogi: ostatnia warstwa terenu z maską
`roadMask_` (2 px na komórkę, `syncRoads` podmienia teksturę "imp_roadmask"), nie osobne siatki. Drogi stawia gracz (AI - `connectFlag`).

## Zasady pracy

- Nie commitować bez wyraźnej prośby.
- Przy nowych funkcjach gry: dopisać test do odpowiedniego `tests_*.cpp` (i wywołanie w `runUiTestStep`), zaktualizować `README.md`, `changelog.md` i pomoc w grze (`kControls`, `drawHelp`).
- Skille projektu: `.agents/skills/` (dowiązane jako `.claude/skills/`).
