# Core: `Engine` — orkiestrator aplikacji

Plik: `engine/app/engine.h`, `engine/app/engine.cpp`, `engine/app/json_map.cpp`.

`Engine` spina wszystkie podsystemy i prowadzi pętlę. Sam nie implementuje
renderowania ani logiki gry — **deleguje**:

* `Renderer` — komunikacja z GPU,
* `SceneManager` — światy i encje,
* `AssetRegistry`, `MeshManager`, `MaterialManager`,
* `Platform` — okno i wejście,
* `JobSystem` — pula wątków,
* `AudioSystem`, `TextOverlayRenderer`, `ShaderHotReload`.

Wzorzec: **fasada + orkiestrator**. Aplikacja rozmawia z jednym obiektem
`Engine`, a ten wywołuje właściwe moduły w dobrej kolejności.

---

## 0. Struktury, którymi zarządza `Engine`

| Struktura | Co to jest | Rola |
|---|---|---|
| `Engine` | Fasada i orkiestrator | Pętla, `onUpdate`, dostęp do podsystemów |
| `Platform` | Warstwa SDL3 | Okno, zdarzenia, migawka wejścia |
| `InputSnapshot` | Stan wejścia na klatkę | Spójny odczyt klawiszy/myszy |
| `InputActionMap` | Mapa akcji | Nazwy intencji → scancody |
| `GameSettings` | Ustawienia gracza | JSON + zastosowanie do silnika/audio |
| `SceneManager` | Rejestr scen | Aktywna scena, tworzenie/usuwanie |
| `Renderer` | Fasada GPU | Rysowanie klatki, zasoby, ustawienia graficzne |
| `AudioSystem` | Mikser dźwięku | Efekty, 3D, muzyka |
| `JobSystem` | Pula wątków | `parallelFor` dla zadań silnika i gry |

### `Ref`, `SlotFreeList`, `StatsTracker`

`engine/core/slot_ref.h` daje stabilne uchwyty do obiektów w wektorach:
`Ref<T>` pamięta indeks i generację slotu, a `SlotFreeList` po kwarantannie
oddaje martwe sloty nowym obiektom (generacja rośnie, więc stare odwołania
stają się `-1`). Nie ma tu wiedzy o grach ani rendererze.

`engine/core/stats_tracker.h` to generyczna historia próbek (`StatsTracker<Sample>`):
przechowuje pełną historię, pilnuje odstępu czasu i pozwala ją zapisać/odtworzyć.
Grę interesuje tylko funkcja tworząca próbkę.

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## 1. Typowe użycie

```cpp
#include "app/engine.h"

int main() {
    engine3d::Engine engine;

    if (!engine.initialize("moja gra", 1280, 800)) {
        return 1;                       // initialize loguje powód (LOG_ERROR/LOG_CRITICAL)
    }

    // ... budowa sceny, materiałów, siatek, callback onUpdate ...

    engine.run();                       // blokuje do zamknięcia okna
    return 0;                           // ~Engine -> cleanup()
}
```

`initialize` wykonuje po kolei: instalacja crash handlera → okno SDL3 → audio →
instancja Vulkan → surface i urządzenie → menedżery zasobów → renderer →
domyślna scena `"default"` → systemy ECS (`configureScene`).

Czwarty argument `initialize(..., enableValidationLayers = true)` wyłącza obie
walidacje niezależnie od zmiennych środowiskowych (używane przez testy).
Debug domyślnie włącza zwykłą walidację i `validate_sync`; w Release włączysz je
przez `ENGINE_VALIDATION=1` lub `ENGINE_SYNC_VALIDATION=1`
([Rozwiązywanie problemów](../6_praktyka/03_rozwiazywanie_problemow.md)). Raport: `Engine::validationDiagnostics()`;
stan trybu potwierdza `Engine::synchronizationValidationEnabled()`.

```plantuml
@startuml
title Engine::initialize
start
:installCrashHandler("crash");
:Platform (SDL3, okno);
:AudioSystem::init()\n(brak urządzenia = no-op);
:VulkanContext::initialize\n(instancja + debug messenger);
:VulkanContext::createSurface\n(GPU, device, command pool, VMA);
:MaterialSystem / AssetRegistry / MeshManager;
:Renderer::initialize\n(swapchain, potoki, tekstury domyślne);
:materialSystem->setFormats(...);
:TextOverlayRenderer -> addFeature;
:SceneManager::createScene("default");
:configureScene(scene);
note right
  RenderExtractionSystem
  LightSystem
  CameraExtractionSystem
  RenderFramePrepSystem
  (TransformSystem jest już dodany przez Scene)
end note
:initialized = true;
stop
@enduml
```

---

## 2. Dostęp do podsystemów

```cpp
Renderer*         r  = engine.getRenderer();
Platform*         p  = engine.getPlatform();
SceneManager*     sm = engine.getSceneManager();
Scene*            s  = sm->activeScene();
MaterialManager*  mm = engine.getMaterialManager();
MaterialSystem*   ms = engine.getMaterialSystem();
MeshManager*      meshes = engine.getMeshManager();
AssetRegistry*    assets = engine.getAssetRegistry();
JobSystem&        jobs = engine.getJobSystem();
CameraController* cam = engine.getCameraController();
AudioSystem*      audio = engine.getAudio();   // zawsze nie-null; bez urządzenia = no-op
```

`AudioSystem` jest tworzony zawsze, nawet gdy nie ma karty dźwiękowej.
Dzięki temu kod gry nie musi sprawdzać `nullptr` przy każdym `play`.

---

## 3. Wejście

`Engine` przechowuje dwie migawki:

* `previousInput_` — stan z poprzedniej klatki (do wykrycia „wciśnięto teraz”),
* `currentInput_` — stan bieżącej klatki.

Akcje nazwane definiuje `InputActionMap` (szczegóły: [Platforma: SDL3, okno i wejście](07_platforma.md)).

```cpp
engine.inputActions().bindKey("move.forward", SDL_SCANCODE_W);
engine.inputActions().bindKey("skok", SDL_SCANCODE_SPACE);

engine.onUpdate = [](float dt, Engine& e) {
    if (e.actionDown("move.forward")) { /* trzymany */ }
    if (e.actionPressed("skok"))      { /* wciśnięty w tej klatce */ }
    if (e.mousePressed(0))            { /* LPM kliknięty w tej klatce */ }
    if (e.keyPressed(SDL_SCANCODE_ESCAPE)) e.requestQuit();
};
```

Dostępne metody:

| Metoda | Znaczenie |
|---|---|
| `actionDown(name)` | akcja wciśnięta (dowolny klawisz) |
| `actionPressed(name)` | akcja wciśnięta **pierwszy raz** w tej klatce |
| `keyPressed(scancode)` | surowy klawisz, bez akcji |
| `mouseDown/ Pressed/ Released(button)` | 0 = LPM, 1 = PPM, 2 = środkowy |
| `input()` | cała `InputSnapshot` (x, y, delta, kółko, klawisze) |

Kółko myszy: używaj `input().mouseWheelF` (float). Wersja `int` akumuluje
pełne ząbki i gubi precyzję touchpadów.

---

## 4. Ustawienia graficzne i atmosfera

Ustawienia jednego podsystemu woła się wprost na nim (`getRenderer()`, `getPlatform()`, `map()`). `Engine` ma
własne metody tylko tam, gdzie zmiana dotyczy kilku części naraz (np. `setWireframeEnabled` przebudowuje też potoki
materiałów, a `setFogColor` zmienia mgłę odległościową i wolumetryczną):

```cpp
engine.getRenderer()->setShadowsEnabled(true);
engine.getRenderer()->configureDirectionalShadow(/*halfSize*/ 1200.0f, /*start*/ 0.0f, /*lambda*/ 0.6f);
engine.getRenderer()->setLightingEnabled(true);
engine.getRenderer()->setAmbientStrength(0.3f);
engine.getRenderer()->setAmbientColor(0.45f, 0.48f, 0.55f);

engine.getRenderer()->setFogEnabled(true);
engine.setFogColor(0.7f, 0.8f, 0.9f);
engine.getRenderer()->setFogStart(150.0f);
engine.getRenderer()->setFogEnd(3500.0f);

engine.getRenderer()->setWindTime(t);
engine.getRenderer()->setWindStrength(0.4f);          // roślinność
engine.setTessellationEnabled(true);
engine.getRenderer()->setTessellationLevel(4.0f);     // teren: kawałek krawędzi 48 / poziom px na ekranie (4 -> 12 px)
engine.setWireframeEnabled(false);

engine.getRenderer()->setPresentMode(PresentMode::Fifo);       // V-Sync
engine.setFrameRateLimit(0);                    // 0 = bez limitu
engine.getPlatform()->setFullscreen(true);
engine.getPlatform()->setWindowSize(1920, 1080);
```

### Mgła wojny

```cpp
engine.getRenderer()->setFogOfWar(true, originX, originZ, worldSize, /*exploredBrightness*/ 0.45f);
engine.getRenderer()->updateFogOfWar(visibility);   // kFogOfWarSize * kFogOfWarSize bajtów
```

Wartości komórek: `0` = nieodkryte, `128` = odkryte (widoczny teren, nie jednostki),
`255` = widoczne. Tekstura działa w przebiegu deferred, więc obejmuje teren,
roślinność i budynki. Szczegóły: [Mgła: odległościowa, wolumetryczna i mgła wojny](../3_swiat/07_mgly.md).

### Cienie słońca

`configureDirectionalShadow(halfSize, startDistance, splitLambda)`:

* `halfSize` — połowa zasięgu ortogonalnego cienia (im większy, tym mniejsza
  rozdzielczość na metr),
* `startDistance` — od jakiej głębokości widoku startują kaskady (kamera RTS
  widzi teren z daleka, więc nie marnujemy kaskad na pustkę),
* `splitLambda` — 0 = podział równomierny, 1 = logarytmiczny (gęściej blisko kamery).

---

## 5. `onUpdate` — logika aplikacji

```cpp
engine.onUpdate = [](float dt, Engine& e) {
    Scene* scene = e.getSceneManager()->activeScene();
    // dt w sekundach; ruch * dt = niezależny od FPS
    if (auto* entity = scene->getEntity("gracz")) {
        entity->transform().position.x += 3.0f * dt;
    }
};
```

Callback dostaje `float` w **sekundach** i jest wołany **przed**
`Scene::updateEntities` i systemami ECS. Czas klatki mierzy
`FrameClock` (`core/frame_clock.h`) jako `TimeDelta` w milisekundach (`std::chrono::duration<double, std::milli>`) i ten typ trafia do
`Component::update`; `ISceneSystem::update` nadal przyjmuje `float` w sekundach.
Dzięki kolejności zmiany transformacji zrobione w `onUpdate` są widoczne w tej
samej klatce w `TransformSystem` i renderze.

`requestQuit()` kończy pętlę po bieżącej klatce.

---

## 6. Tekst HUD i czcionki

```cpp
engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 32);
engine.setTextLabel("Witaj!", 20, 40, 1.0f, {1, 1, 1, 1});
float w = engine.measureText("Witaj!", 1.0f);
```

`loadFont` ładuje TTF i buduje atlas glifów. `setTextLabel` dodaje napis do
nakładki 2D na jedną klatkę (trzeba wołać co klatkę). Szczegóły:
[Czcionki i tekst 2D](../5_gra/02_fonty_tekst.md).

---

## 7. Shader hot reload

```cpp
engine.enableShaderHotReload(true);
```

Hot reload monitoruje `engine/shaders/` (z podkatalogami) przez `inotify`, w tle kompiluje przez `slangc`
(ten sam co build) shadery, które korzystają ze zmienionego pliku - także przez `import` - i unieważnia potoki
materiałów. Po błędzie kompilacji działa dalej poprzednia wersja. Potoki przebiegów silnika (deferred, mgła, ocean...)
powstają przy starcie, więc ich zmianę widać po ponownym uruchomieniu gry. Wymaga katalogu `bin/shaders/`.
Nie używaj w wersji wydanej graczom — to narzędzie deweloperskie.

---

## 8. Ładowanie mapy z JSON

`JsonMap::load(path, scene)` (`engine.map().load(...)`) to gotowy loader scen demonstracyjnych.
Każda sekcja jest opcjonalna; brak pola = wartość domyślna.

```json
{
  "ambient": { "strength": 0.28, "color": {"r": 0.35, "g": 0.38, "b": 0.45} },
  "fog": { "enabled": true, "color": {"r":0.57,"g":0.68,"b":0.88},
           "start": 150, "end": 3500, "density": 0.83 },
  "skydome": { "enabled": true, "time_of_day": 10, "cloud_coverage": 0.4 },
  "ocean": { "enabled": true, "water_level": 30, "wave_amplitude": 1.4 },
  "camera": { "position": {"x":0,"y":80,"z":-200},
              "target": {"x":0,"y":0,"z":0}, "fov": 45 },
  "static_models_3ds": [
    { "file": "assets/models/3ds/ludz/chlop.3ds",
      "positions": [ {"x":0,"y":0,"z":0} ],
      "scale": {"x":1,"y":1,"z":1}, "snap_to_terrain": true }
  ],
  "characters_md2": [ { "file": "assets/models/md2/goblin/goblin.md2",
                        "position": {"x":0,"y":0,"z":0} } ],
  "gltf_models": [ { "file": "assets/models/gLTF/toycar/toycar.gltf",
                     "position": {"x":0,"y":0,"z":0} } ],
  "gltf_skinned_models": [ { "file": "assets/models/gLTF/Suzanne/Suzanne.gltf" } ]
}
```

```plantuml
@startuml
title JsonMap::load
start
:wczytaj JSON;
:clear()\n(usunięcie nieba, oceanu, mgły, modeli animowanych);
:loadAtmosphere (ambient, fog);
:loadSky, loadOcean;
:loadVolumetricFog;
:loadCamera;
:load3dsModels;
:loadMd2Characters;
:loadGltfModels;
:loadSkinnedModels;
stop
@enduml
```

Modele z mapy są zwykle tworzone jako **encja-korzeń** + encje-dzieci na każdą
siatkę. Dzięki hierarchii jedna transformacja przesuwa cały model.

---

## 9. `GameSettings` — ustawienia gracza

Plik: `engine/app/game_settings.h`.

```cpp
engine3d::GameSettings s;
s.load("save/moja_gra.json");       // brak pliku = zostają domyślne
s.applyDisplay(engine, /*startup*/ true);
s.applyAudio(engine.getAudio());
s.save("save/moja_gra.json");
```

Pola: `musicOn`, `sfxOn`, `musicVolume`, `sfxVolume`, `masterVolume`,
`windowW`, `windowH`, `fullscreen`, `presentMode` (0 FIFO / 1 Immediate / 2 Mailbox),
`fpsLimit` (0 = bez limitu), `shadows`, `shadowQuality` (0 wyłączone,
1 niskie, 2 średnie, 3 wysokie).

`resolutionList(engine)` zwraca rozdzielczości mieszczące się na ekranie,
`presentModeNames()` i `shadowQualityNames()` — gotowe napisy do list wyboru w GUI.
Wartości są przycinane do bezpiecznych zakresów, więc uszkodzony plik nie
wyłączy gry.

W trybach testowych (np. `SETTLERS_UITEST`) ustawienia nie są wczytywane ani
zapisywane — testy muszą być powtarzalne.

---

## 10. Sprzątanie

`~Engine()` woła `cleanup()`:

1. `AudioSystem::shutdown()` — **przed** `SDL_Quit`.
2. `JsonMap::clear()` — usuwa niebo/ocean/mgłę/modele animowane.
3. `Renderer::cleanup()` — czeka na GPU i niszczy zasoby.
4. `TextOverlayRenderer`, `MeshManager`, `AssetRegistry`, `MaterialSystem`,
   `VulkanContext`, `Platform`.

Kolejność jest istotna: zasoby GPU muszą zniknąć przed zniszczeniem urządzenia,
a wątek audio przed zamknięciem SDL.

Synchronizacja GPU-CPU zawsze używa timeline semaphores i Synchronization 2.
Stare pole JSON `syncMode` jest ignorowane przy odczycie i pomijane przy zapisie.

---

← [Vulkan od podstaw na kodzie tego silnika](02_vulkan_od_podstaw.md) · [Spis treści](../README.md) · [ECS-lite: encje, komponenty, scena i systemy](04_ecs_scena.md) →
