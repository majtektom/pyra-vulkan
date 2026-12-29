# Renderer i przebiegi klatki

Pliki: `engine/render/renderer.h`, `renderer_impl.h` (prywatny),
`renderer_core.cpp`, `renderer_shadow_pass.cpp`, `renderer_gbuffer_pass.cpp`,
`renderer_deferred_pass.cpp`, `renderer_scene_copy.cpp`,
`renderer_overlay_pass.cpp`, `renderer_textures.cpp`, `renderer_lights.cpp`, `renderer_tonemap.cpp`, `renderer_effects.cpp`.
Podsystemy z własnymi zasobami, które nie znają renderera: `bloom.*`, `ambient_occlusion.*`, `final_pass.*`,
`fog_of_war.*`, `occlusion_culler.*`, `screenshot_writer.*`, `ray_tracer.*`, `image_based_lighting.*`.
Matematyka cieni bez Vulkana (test `shadow_math_tests`): `sun_shadow_cascades.*`, `local_shadows.*`.
Przebiegi geometrii: `render_pass.h`, `standard_passes.h`, `opaque_pass.cpp`,
`transparent_pass.cpp`; rysowanie paczki: `packet_draw.*`.

Renderer to **fasada** (`Renderer`) + **jedna implementacja**
(`Renderer::RendererImpl`). Klasa jest jedna, bo przebiegi dzielą zasoby
(G-Buffer, mapy cieni, UBO, deskryptory), ale metody są rozłożone po plikach
według przebiegów.

Każdy algorytm ma w tym katalogu własny rozdział; tutaj jest kolejność i powiązania przebiegów.

---

## Wejście renderera

```cpp
renderer->render(const RenderScene& scene, const RenderView& view);
```

* `RenderScene` — paczki geometrii (`opaquePackets`, `transparentPackets`,
  `shadowOnlyPackets`) + referencje do paczek rzucających cień,
* `RenderView` — `view`, `projection`, `cameraPosition`, `cameraRight`, `cameraUp`.

Renderer nie zna `Scene`, `Entity` ani `CameraComponent`. Dzięki temu jest
testowalny i można go użyć do drugiego widoku (np. minimapy).

---

## Struktury, które dostaje renderer

| Struktura | Co to jest | Rola |
|---|---|---|
| `RenderScene` | Paczki geometrii jednej klatki | Listy opaque/transparent/shadowOnly + refy casterów |
| `RenderView` | Macierze i baza kamery | `view`, `projection`, `cameraPosition`, `cameraRight/Up` |
| `RenderPacket` | Spłaszczona paczka rysowania | Bufory, transformacja, materiał, indeksy tekstur, flagi |
| `TerrainSurface` | Wspólne dane powierzchni terenu | Warstwy/maski/wysokość dzielone przez paczki |
| `IRenderFeature` | Dodatek do potoku | `preRender/render`, etap, `needsSceneColor` |
| `IRenderPass` | Przebieg geometrii | `OpaquePass`, `TransparentPass`, `TransparentDepthPrepass`; renderer trzyma je jako `opaquePass_`, `transparentPass_`, `transparentDepthPrepass_` |
| `GlobalUBO` | Dane klatki dla shaderów (wewnętrzna) | Macierze, światła, cienie, mgła, wiatr |
| `LightData` | Światło w formacie GPU (wewnętrzna) | Pozycja, kierunek, kolor, stożek, warstwa cienia |
| `SunShadowCascades`, `LocalShadowSlots` | Wybór i macierze map cieni (bez Vulkana, z testami) | Kaskady słońca i miejsca lamp w atlasie |

`Scene` (z ECS) to **świat gry**; `RenderScene` to **lista rzeczy do narysowania
w tej klatce**. Renderer dostaje tylko to drugie.

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## Kolejność i zależności

```plantuml
@startuml
title Renderer::render — sekwencja
participant "Renderer" as R
participant "GPU" as G
participant "IRenderFeature" as F
participant "Swapchain" as S

R -> R : wait na timeline klatki
R -> R : applyDescriptorWrites()
R -> S : acquireNextImage()
R -> R : resolveTerrainSurfaces()
R -> R : updateUniformBuffer()
R -> R : begin command buffer
R -> F : preRender()
R -> G : recordLightClusters
R -> G : recordRayTracingScene (BVH sceny, gdy RT włączone)
R -> G : recordShadowPass (opcjonalnie)
R -> G : recordGBufferPass
R -> G : recordAmbientOcclusion (GTAO; nie przy oświetleniu RT)
R -> G : recordRayTracedPasses - cienie / oświetlenie / odbicia RT (opcjonalnie, RayTracer)
R -> G : recordLightingPass (deferred + forward opaque)
R -> G : copySceneColor (jeśli feature potrzebuje)
R -> G : recordTransparentPass (ocean, przezroczyste, sprite, mgła wolumetryczna)
R -> G : recordBloomPass (poświata jasnych miejsc -> obraz w połowie rozdzielczości)
R -> G : recordOverlayPass (GUI, tekst, kursor -> warstwa GUI)
R -> G : recordTonemapPass (obraz HDR + warstwa GUI -> swapchain SDR/HDR)
R -> S : submit + present
@enduml
```

Dlaczego tak:

1. **Cienie przed G-Bufferem** — deferred próbkuje mapy cieni.
2. **G-Buffer przed deferred** — deferred czyta 4 tekstury. Między nimi biegną przebiegi, którym wystarcza głębokość: GTAO, mgła
   wolumetryczna, niebo w połowie rozdzielczości (`IRenderFeature::beforeLighting`) i śledzenie promieni.
3. **Kopia sceny po deferred, przed oceanem** — ocean czyta kolor i głębię.
4. **Tonemapowanie po scenie, przed nakładką** — oświetlenie, niebo, ocean i przezroczyste rysują do
   obrazu HDR `R16G16B16A16_SFLOAT` (`hdrColorImages_`, jasność może przekraczać 1). Po scenie
   `Bloom::record` (`bloom.cpp`, `post/bloom.slang`) robi poświatę jasnych miejsc (próg +
   rozmycia H/V w połowie rozdzielczości), a `FinalPass` (`final_pass.cpp`,
   `post/tonemap.slang`) dodaje ją przed krzywą i zamienia obraz na kolor ekranu.
   Krzywa: `Renderer::setToneMapping` - None (obcięcie do 1, domyślnie), ACES albo AgX.
   W tym samym przebiegu jest wygładzanie krawędzi FXAA (`shared/post/fxaa.slang`, `Renderer::setAntialiasing`,
   domyślnie włączone, `ENGINE_FXAA=0|1`): krawędź szukana jest w jasności sceny HDR (ściśniętej do 0..1),
   a piksel miesza się z sąsiadem po drugiej stronie krawędzi już PO krzywej - jasne miejsca nie dominują
   średniej. Przed nałożeniem GUI, więc napisy zostają ostre. Koszt ok. 0,065 ms (1440 x 900).
5. **Nakładka do osobnej warstwy** — GUI ma własny wyczyszczony depth i rysuje do obrazu
   `uiImages_` (`R8G8B8A8_SRGB`, czyszczony do przezroczystej czerni). Mieszanie `BlendMode::Alpha`
   zostawia w nim kolor przemnożony przez alfę i pokrycie, a przebieg końcowy nakłada go na scenę
   wzorem "over" (`scena * (1 - a) + gui`). Kolory GUI nie przechodzą więc przez krzywą
   tonemapowania, a na ekranie HDR mają jasność bieli papieru.
6. **Kodowanie dla ekranu na końcu** — `Renderer::setHdrOutput(true)` tworzy swapchain HDR
   (`OutputColorSpace`): scRGB (liniowy FP16, 1,0 = 80 nitów; sterownik opisuje biel jako 203 nity) albo HDR10 (barwy BT.2020, krzywa PQ
   w nitach). Na ekranie HDR scena do bieli papieru wygląda jak w SDR, a jaśniejsze miejsca
   (`hdrShoulder` w `tonemap.slang`) dochodzą łagodnie do jasności szczytowej ekranu
   (biel papieru 260 nitów, a na ekranie z zapasem < 1.5x wraca 203; szczyt = 203 nity x zapas jasności
   ekranu z SDL3, czyli z ustawień HDR w KDE; okno na
   ekranie SDR ma zapas 1 i wygląda dokładnie jak w SDR; na stałe: `setHdrLuminance`, `ENGINE_HDR_PEAK`).
   Podgląd, które piksele są jaśniejsze od bieli: `ENGINE_HDR_DEBUG=1` (zielony 1-2x, żółty 2-4x,
   pomarańczowy 4-8x, czerwony > 8x). Obraz HDR "widać" dzięki bloomowi (poświata słońca, emisji i odbić)
   oraz odbiciom otoczenia w `surface_lighting.slang` (niebo i plama słońca na lakierze/metalu) - bez nich
   jasne piksele są małe i ostre. Jeśli system nie ma włączonego HDR, sterownik
   nie zgłasza tych przestrzeni barw i obraz zostaje SDR (`hdrOutputActive() == false`).

Format celu koloru zależy od etapu dodatku: rysujący w scenie bierze `Renderer::colorFormat()`
(HDR), nakładka (`Stage::Overlay`) - `Renderer::overlayColorFormat()` (warstwa GUI, ta sama przy
ekranie SDR i HDR - potoków nakładek nie trzeba przebudowywać po przełączeniu).

Potoki (grafika i compute) powstają z trwałą pamięcią potoków `vk::pipelineCache()`
(`render/backend/pipeline_cache.h`): skompilowany przez sterownik kod karty jest zapisywany do
`cache/pipelines_<gra>.bin` i przy następnym starcie tylko wczytywany.

---

## Kopia sceny (`renderer_scene_copy.cpp`)

Wykonywana tylko, gdy jakiś aktywny feature ma `needsSceneColor() == true`
(np. ocean). Kopiuje:

* kolor sceny HDR → `sceneColorImages_[frame]`,
* głębię → układ `DEPTH_STENCIL_READ_ONLY_OPTIMAL` (próbkowana przez ocean).

Brak oceanu (i innego dodatku czytającego scenę) = brak kopii. Piksel HDR ma 8 bajtów, więc przy 1920 x 1080 to ok. 16 MB
mniej do przepisania w każdej klatce.

Test zasłonięcia (`ENGINE_OCCLUSION=0` wyłącza, `occlusion_culler.cpp` +
`hiz_occlusion.h`): zaraz po przejściu głębi do odczytu compute shader

Zaraz po przejściu głębi do odczytu powstają też kafle głębokości dla testu zasłonięcia - opis:
[Odrzucanie, sortowanie i instancing](10_odrzucanie_i_instancing.md).

---

## Przezroczyste i ocean (`renderer_overlay_pass.cpp`)

Część 2 klatki:

* głębia jest tylko do odczytu (test głębokości, bez zapisu),
* rysowane są materiały `blendMode != Disabled`,
* ocean (`IRenderFeature`, `AfterTransparent`) czyta kopię koloru i głębi,
* sprite'y i cząsteczki (jeśli używają forward).

Sortowanie przezroczystych: od najdalszego do najbliższego (`distanceToCamera`),
potem `renderPriority`. Materiały z `depthPrepass = true` najpierw zapisują
głębokość w części 1, dzięki czemu złożony model nie pokazuje wnętrza warstwami.

---

## Nakładka (`renderer_overlay_pass.cpp`)

Część 3:

* własny, wyczyszczony bufor głębokości (GUI ma być zawsze na wierzchu),
* `IRenderFeature` ze `Stage::Overlay`: `GuiMgr`, `TextOverlayRenderer`,
* kursor (feature GUI).

Kolejność feature'ów w overlay jest odwrócona (`rbegin`), żeby ostatnio dodany
był rysowany pierwszy (spójne z „na wierzchu”).

---

## `IRenderFeature` — rozszerzanie potoku

```cpp
class MojaMgla : public engine3d::IRenderFeature {
public:
    void init(engine3d::Renderer* r) override { /* utwórz potoki */ }
    void render(VkCommandBuffer cmd, uint32_t frame, const engine3d::RenderView& v) override {
        if (!isActive()) return;
        // nagraj rysowanie
    }
    bool isActive() const override { return wlaczona_; }
    const std::string& getName() const override { static std::string n = "MojaMgla"; return n; }
    Stage getStage() const override { return Stage::AfterTransparent; }
    bool needsSceneColor() const override { return false; }
};
```

Etapy:

| Stage | Kiedy |
|---|---|
| `BeforeOpaque` | niebo (skybox/skydome) — tło, zanim narysuje się geometria |
| `AfterOpaque` | siatka, obiekty po deferred |
| `AfterTransparent` | ocean, mgła wolumetryczna |
| `Overlay` | GUI, tekst, kursor |

`preRender` służy do rzeczy przed wszystkimi przebiegami (np. upload obrazków GUI).
`needsSceneColor` decyduje o kopii koloru sceny.

---

## `RenderPacket` i `DrawBindCache`

`RenderPacket` (skrót; pełna definicja w `render/render_types.h`):

```cpp
struct RenderPacket {
    VkBuffer vertexBuffer, indexBuffer, skinVertexBuffer, instanceBuffer;
    uint32_t indexCount, instanceCount;
    Matrix4 transform;
    std::shared_ptr<MaterialInstance> material;
    uint32_t diffuseTextureIndex, normalTextureIndex, ...;
    std::shared_ptr<TerrainSurface> terrain;
    VkBuffer boneBuffer; VkDeviceSize boneOffset, boneRange;   // kości: push descriptor
    float distanceToCamera;
    bool forwardOpaquePass, gbufferMaterialPass, castShadows, shadowOnly;
    bool hasBounds; Vec3 boundsMin, boundsMax;
};
```

Kości animacji nie są już deskryptorowym setem w paczce: `RenderPacket` niesie
`boneBuffer`, `boneOffset` i `boneRange`, a `packet_draw.cpp` podaje je push
descriptorem (set 1) przed rysowaniem animowanej siatki.

`packet_draw.h` (`DrawBindCache`) pamięta ostatnio zbindowany potok, layout i
set 0 oraz bufory wierzchołków/indeksów. Jeśli kolejna paczka używa tego samego,
nie woła `vkCmdBind*` ponownie. To ważne przy tysiącach obiektów.

**Odrzucanie przed ekstrakcją.** `RenderExtractionSystem` odwiedza tylko część

Co się dzieje z paczkami, zanim trafią do karty (odrzucanie, sortowanie, serie instancji, poziomy szczegółów):
[Odrzucanie, sortowanie i instancing](10_odrzucanie_i_instancing.md) i [Poziomy szczegółów: LOD, uproszczone siatki i impostory](11_poziomy_szczegolow.md).

`materialIndex`, instancing, `lodFade`). Układ **musi** się zgadzać z
`engine/shaders/shared/object/object_push.slang`; rekord materiału (`GpuMaterialData`) -
z `MaterialData` w `shared/material/material_data.slang`. `static_assert` pilnuje rozmiaru.

---

## Mgła wojny (`fog_of_war.cpp`)

* tekstura `R8` `kFogOfWarSize × kFogOfWarSize` (256×256),
* osobna kopia na każdą klatkę w locie (hostImageCopy),
* dane z CPU wgrywane na początku klatki, po osiągnięciu wartości timeline tej klatki,
* indeks w tablicy bindless w UBO (`fowTextureIndex`),
* shadery czytają `fogOfWarVisibility()` w `applyAtmosphere`.

Wartości: 0 = nieodkryte, 128 = odkryte, 255 = widoczne. Szczegóły:
[Mgła: odległościowa, wolumetryczna i mgła wojny](../3_swiat/07_mgly.md).

---

## Pułapki

* **Nie dodawaj świateł ponad `kMaxLights = 256`** — nadmiar jest pomijany (ostrzeżenie raz w logu),
  a w jednym klastrze mieści się 63 światła lokalne.
* **`?:` w shaderze liczy obie gałęzie** — odczyt bufora z indeksem, który ma sens tylko w jednej z nich
  (`lightIndexIn`), wychodzi poza bufor i może zawiesić kartę. Tylko `if`.
* **`depthClamp` tylko dla kaskad słońca** — w perspektywie psuje obcinanie.
* **Głębokość w G-Bufferze (cel 3) musi być 32-bitowa** — pozycja z 16 bitów daje shadow acne.
* **Cienie terenu muszą używać tej samej teselacji i wysokości** co ekran
  (`shared/object/terrain_height.slang`), inaczej pojawią się „cienie znikąd”.
* **Nie kopiuj oświetlenia do shaderów** — wszystko idzie przez
  `shared/lighting/surface_lighting.slang`.
* **Zmiana formatu załącznika** wymaga zmiany `gbufferAttachmentFormat`,
  potoku G-Buffera i shaderów — trzymaj to w jednym miejscu.

---

← [Backend Vulkan 1.4](01_backend_vulkan.md) · [Spis treści](../README.md) · [G-Buffer i oświetlenie odroczone (deferred)](03_gbuffer_i_deferred.md) →
