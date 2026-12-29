# Przykłady i przepis na własną grę

Katalog `examples/` to zarazem dokumentacja przez kod: każdy przykład pokazuje
jeden zestaw funkcji silnika. Czytaj je w kolejności rosnącej złożoności.

```plantuml
@startuml
title Typowa aplikacja na engine3d
package "Aplikacja" {
  [stan gry / World]
  [onUpdate: decyzje]
  [wezwania: akcje/UI]
}
package "Silnik" {
  [Engine]
  [Scene + systemy]
  [Renderer + feature'y]
  [Audio / GUI / Font]
}
[onUpdate: decyzje] --> [stan gry / World]
[stan gry / World] --> [Scene + systemy]
[Engine] --> [Renderer + feature'y]
[Engine] --> [Audio / GUI / Font]
@enduml
```

---

## Przewodnik po przykładach

| Przykład | Co pokazuje | Czytaj, gdy... |
|---|---|---|
| `01_rotating_triangle` | minimalna aplikacja: siatka, materiał, kamera, `onUpdate` | zaczynasz |
| `02_rotating_cube` | tekstura, UV, obrót 3D | chcesz teksturę |
| `03_flyaround` | skybox, 3DS, MD2, glTF (także animowane), PBR, kamera FPS | uczysz się wczytywania modeli |
| `04_particles` | system cząsteczek, pliki `.particle` | robisz efekty |
| `05_gui_demo` | wszystkie widgety, paski, okna, ustawienia | robisz interfejs |
| `06_terrain` | teren LOD, splatting, ocean, skydome, mgła | robisz świat |
| `07_shadows` | światła kierunkowe/punktowe/reflektor, cienie w pokoju z oknami i złożonymi bryłami, cienie i oświetlenie RT | robisz oświetlenie |
| `08_game` | pełna gra: menu, mapy, ECS, GUI, dźwięk | łączysz wszystko |
| `09_vegetation` | roślinność, wiatr, teren | robisz lasy/trawę |
| `10_settlers` | RTS: ekonomia, AI, transport, mgła wojny | robisz grę strategiczną |
| `11_rpg` | RPG akcji: kamera z trzeciej osoby, postać glTF z animacjami zgranymi z ruchem (`GltfAnimator`), walka, misja | robisz grę akcji z jedną postacią |
| `12_physics` | plac zabaw silnika fizyki: stosy, przeguby, ragdoll, CCD, woda, wyzwalacze, pojazd, liny i tkaniny (chwyt prawym przyciskiem), rozpad brył, debuger | uczysz się fizyki i chcesz ją przetestować; lekcja: [Fizyka od podstaw - lekcja na kodzie silnika](../4_fizyka/01_lekcja_ciala_sztywne.md) |
| `15_lights_materials` | galeria materiałów, ToyCar, ponad 120 świateł (ruch, zmiana barwy, reflektory z cieniem) | uczysz się materiałów i świateł |
| `16_sky_ocean` | niebo i ocean z panelem suwaków (`OceanRenderer::setConfig`), teren z szumu (`spawnTerrain`), odbicia w wodzie (SSR i śledzenie promieni), pochodnie i reflektory nad wodą (`lamps.cpp`) | dobierasz wygląd wody do swojej gry albo robisz panel z `GuiTrackBar` |
| `13_space` | mechanika orbitalna i lot na silniku fizyki: start, orbita, przelot między planetami, lądowanie; planety LOD, atmosfera, mapa orbit, autopilot | robisz grę kosmiczną, duży świat (double + ruchomy układ fizyki) albo lot z ciągiem i oporem; równania, mapa obliczeń i podręcznik pilota: [examples/13_space/doc](../../examples/13_space/doc/README.md) |

### 01 — minimalna aplikacja

Najważniejsze elementy:

```cpp
Engine engine;
engine.initialize("...", 800, 600);
auto* scene = engine.getSceneManager()->activeScene();

meshManager->loadMesh("triangle", mesh);
MaterialHandle mat = materialManager->add(Material{});
Entity* e = scene->createEntity("triangle");
e->addComponent<MeshComponent>("triangle")->materialHandle = mat;

CameraComponent* cam = scene->createEntity("camera")->addComponent<CameraComponent>();
scene->setActiveCamera(cam);

engine.onUpdate = [](float dt, Engine& e) { /* obrót */ };
engine.run();
```

To szkielet **każdej** aplikacji. Reszta to dodawanie komponentów, systemów,
feature'ów i logiki w `onUpdate`.

### 03 — modele

F6 (w 03, 08_game i 15) - panel debugowania renderera (`RenderDebugWindow`): ptaszki efektów, mapa klastrów
i czasy GPU na ekranie. Galeria materiałów i pokaz świateł są w `15_lights_materials` (niżej).

`03_flyaround` jest podzielony na funkcje-kroki (`setupLightingAndSky`,
`createFloorAndCubes`, `add3dsModels`, `addGoblins`, `addStaticGltf`,
`addAnimatedGltf`, ...). Modele glTF dostają tekstury przez
`GltfTextureRef::load` (pola `baseColorTexture`, `normalTexture`, `ormTexture`,
`occlusionTexture`, `emissiveTexture`) — także osadzone w GLB, bez plików
tymczasowych. CesiumMan jest wczytany w trzech wariantach zapisu: `.gltf` z osobnymi
`.bin`/JPG, `.glb` oraz `.gltf` z osadzonymi buforami i teksturami (data URI).
Robot.glb (Quaternius, CC0) pokazuje model, w którym tylko ręce mają skinning, a reszta
części jest sztywno przypięta do węzłów-kości — loader przypisuje je do najbliższej kości.
Goblin (`assets/models/gLTF/goblin/goblin.glb`, CC0, AutoSprite) to klasyczny
pojedynczy mesh ze skinningiem (22 kości) i 13 animacjami (`idle`, `jog_fwd_loop`,
`sword_attack`); jego tekstury są w WebP (`EXT_texture_webp`), dekodowane przez
SDL3_image. Hooded Blade (`assets/models/gLTF/hooded-blade/hooded-blade.glb`,
CC0, AutoSprite) ma 22 kości i 6 animacji (`idle`, `jog_fwd_loop`, `kick`,
`punch_jab`, `sprint_loop`, `walk_loop`). Każdy animowany model odtwarza po kolei
wszystkie swoje klipy (`ClipPlaylist` w przykładzie), a nie tylko jeden wybrany.
`SheenWoodLeatherSofa.glb` (CC BY 4.0) to statyczny model PBR
z `KHR_texture_transform` (transformacja UV jest wpiekana w siatkę) i materiałem
`Fringe` w trybie `alphaMode = BLEND`.
Czytaj `main()` od góry — każdy krok buduje kolejny element sceny.
Sterowanie: WASD + mysz, spacja/Ctrl, L — światło i cienie, Esc — wyjście.

### 15 — światła i materiały

Scena nocą (`LM_DAY=1` - dzień, klawisz N): galeria materiałów na środku, samochodzik ToyCar po prawej,
parkiet ze świateł po lewej. Klawisze 1-4 - widoki (całość, galeria, samochód, parkiet; `LM_VIEW=<n>` od startu),
P - pauza pokazu, `LM_TIME=<s>` - chwila pokazu na starcie (powtarzalne zrzuty), `LM_CAMERA=x,y,z,celX,celY,celZ`.

Pokaz świateł (`light_show.cpp`, 122 światła ze słońcem) liczy wszystko wprost z czasu: lampy na słupach przy
galerii (z cieniem), sześć kul krążących nad galerią, pierścień ośmiu świateł wokół auta przesuwający się po kole
barw, trzy reflektory na masztach omiatające auto (`shadowPriority = 1` - zawsze dostają mapy cieni), parkiet
8 x 8 świateł nad jasną lakierowaną posadzką (fala barwy i pulsowanie) oraz świetliki błądzące z szumu.
Świecąca kulka zmienia barwę podmianą materiału z palety 24 barw (`materialHandle` + `materialInstance.reset()`),
bo materiał w silniku jest niezmienny. `ENGINE_LIGHT_CLUSTERS_DEBUG=1` - mapa cieplna świateł w klastrach;
porównanie `ENGINE_LIGHT_CLUSTERS=0`: klatka GPU 13,2 ms bez klastrów, 3,3 ms z nimi (widok 1, RTX 3060 Ti).

ToyCar (`toy_car.cpp`) wczytuje prymitywy glTF ręcznie, z `applyGltfMaterialExtensions` (lakier, szyby, meszek) -
`loadStaticModelGltf` rozszerzeń materiałów nie przenosi.

Galeria materiałów (`material_gallery.cpp`, widok 2) to 43 kule w pięciu rzędach , szósty rząd z paralaksą (kule i kostki: cegły, bruk, płytki, blacha z nitami) , siódmy z metalem
szczotkowanym (anizotropia: stal w dwóch kierunkach, miedź, pokrywka garnka) oraz wypukłości w dwóch
rzędach - te same obiekty (kula z cegieł, mur, bruk, kamień, płytki) bez teselacji (mapa normalnych + paralaksa)
i za nimi z teselacją (przemieszczenie); para w jednej kolumnie, z napisami: szkło czyste, matowe, barwione,
mleczne, "diament" i kryształ z rozszczepieniem, przezroczystość, wycinanie alfa, hologram,
metale, lakier, emisja, kolor wierzchołków, tekstura na UV i jej skala, mapy normalnych,
chropowatości, metaliczności, emisji i AO, mapowanie trójplanarne, cieniowanie płaskie, drewno,
granit, ceramika, guma, rdza, mokre i suche, lawa (przesuwanie UV), aksamit, tkanina, wosk,
jadeit, skóra, bańka mydlana, pancerz żuka, tytan anodowany. Tekstury
są liczone w kodzie (`makeTexture`, `makeNormalMap` - mapa normalnych z mapy wysokości).

### 06 — teren

Pokazuje:

* `Terrain::loadFromJson` albo `generatePlasma`,
* `TerrainComponent` + `TerrainSystem` + `TerrainPlacementSystem`,
* splatting warstw (maski DDS),
* ocean i skydome,
* mgłę wolumetryczną w dolinach,
* zmianę generatora klawiszami 1/2/3,
* `Terrain::raycast` do wskazywania punktu myszą.

### 07 — światła

Trzy typy świateł + markery (małe siatki w miejscu świateł) w pokoju
z otwartym przodem (`room_scene.cpp`): biała ściana z oknem z kratą, czerwona
i zielona ściana boczna (zielona ze szczelinami), sufit ze świetlikiem i podłoga
w szachownicę. W środku bryły z `MeshBuilder`: kolumny z tokarki (`lathe`) i łuk
z klińców, kręte schody (kliny jako graniastosłupy - pomocnik `prism`), parawan
z kratą, wazon, torus (też `lathe` - profilem jest okrąg), wieża, kula i stożek.
Materiały (`createRoomMaterials`): lśniąca posadzka, metal, złoto, lakier i dwa
świecące - neonówka i lampa-kula; przy oświetleniu RT świecące bryły oświetlają
otoczenie, a biały reflektor omiatający ściany barwi pokój światłem odbitym
od czerwonej i zielonej ściany. `T` włącza odbicia RT - lśniąca posadzka, metalowa
kula i złoty torus odbijają pokój (okno, neonówkę, ściany) zamiast mapy nieba.
Słońce wpada tylko przez otwory, żarówka krąży wokół wieży, reflektor spod sufitu
omiata podłogę; `P` zatrzymuje ruch świateł. `F6` otwiera panel renderera
(`SHADOWS_RENDER_DEBUG=1` - od startu): wybór oświetlenia i cieni, czasy GPU
przebiegów, ptaszki "VSync" i "Limit FPS" do pomiaru bez czekania na monitor. Klawisze przełączają światła i cienie. Uczy, jak `LightSystem` zbiera światła i jak
renderer przydziela im mapy cieni. Na karcie ze śledzeniem promieni `R` zamienia
mapy cieni na cienie RT, a `G` stałe światło otoczenia na oświetlenie RT
(`Renderer::setRayTracedShadows` / `setRayTracedLighting`, [Śledzenie promieni: cienie, oświetlenie i odbicia](../2_renderer/09_sledzenie_promieni.md)) -
widać różnicę ostrości cieni, przyciemnienie u podstaw brył i barwne światło
odbite od czerwonej i zielonej ściany.

### 08 — gra

Pełny przykład integracji: menu główne, pauza, ustawienia, kilka map, ECS,
modele, teren, ocean, GUI, dźwięk. To dobry punkt wyjścia dla własnej gry
„sandbox”.

Mapy wczytuje `JsonMap::load` (sekcje `static_models_3ds`, `characters_md2`,
`gltf_models`, `gltf_skinned_models`); każdy wpis `gltf_skinned_models` tworzy
własny model. W `fog` klucz `volumetric` wybiera mgłę wolumetryczną (`true`)
albo liniową (`false`).

### 10 — Osadnicy

Największy przykład. Podział:

* `World` (`settlers_world.h`, `world_*.cpp`) — **symulacja** bez GUI i wejścia:
  jednostki, budynki, drogi, transport, ekonomia, walka, AI, mgła wojny,
* `SettlersApp` (`settlers_app.h`, `app_*.cpp`) — **prezentacja**: silnik,
  kamera, HUD, menu, dźwięk, zapis, debug, testy.

Zasada: `World` nie wie, jak wygląda ekran; `SettlersApp` nie implementuje
ekonomii. Dzięki temu symulację można testować bez okna (autoplay, UITEST).

Mapa plików jest w komentarzu na górze `main.cpp`, a opisy klas w
`settlers_world.h` i `settlers_app.h`.

---

## Przepis: nowa gra w 10 krokach

### Katalog i CMake

```text
examples/14_moja_gra/
  main.cpp
  CMakeLists.txt
```

```cmake
add_executable(moja_gra main.cpp)
target_link_libraries(moja_gra PRIVATE engine3d)
```

Dopisz `add_subdirectory(14_moja_gra)` w `examples/CMakeLists.txt`.

### Inicjalizacja

```cpp
Engine engine;
if (!engine.initialize("Moja gra", 1440, 900)) return 1;
engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 28);
engine.getRenderer()->setLightingEnabled(true);
engine.getRenderer()->setShadowsEnabled(true);
engine.getRenderer()->configureDirectionalShadow(1200.0f);
```

### Scena i kamera

```cpp
Scene* scene = engine.getSceneManager()->activeScene();
auto* cam = scene->createEntity("kamera")->addComponent<CameraComponent>();
cam->farPlane = 5000.0f;
scene->setActiveCamera(cam);
RtsCameraController rts;   // albo CameraController / FlyCamera
```

### Teren (opcjonalnie)

```cpp
auto terrain = std::make_shared<Terrain>();
terrain->generatePlasma(256, 1.2f);
terrain->smoothEdges();
terrain->setScale(5.0f, 2.0f, 20.0f, 6);   // przed buildMesh
terrain->buildMesh();
terrain->uploadTo(*engine.getMeshManager());
scene->addSystem(std::make_unique<TerrainSystem>(...));
scene->addSystem(std::make_unique<TerrainPlacementSystem>());
```

### Modele i materiały

* proceduralne: `MeshBuilder`,
* pliki: 3DS/MD2/glTF ([Modele 3D: 3DS, MD2, glTF](../3_swiat/03_modele.md)),
* każdy materiał przez `MaterialManager::add`.

### Światło i niebo

```cpp
scene->createDirectionalLight("sun", {2, 3, 2}, {1, 1, 0.9f}, 3.0f);
auto skydome = std::make_shared<SkydomeRenderer>();
skydome->configure(cfg, "bin/shaders/skydome", "skydome");
engine.getRenderer()->addFeature(skydome);
```

### Wejście

```cpp
auto& map = engine.inputActions();
map.bindKey("move.forward", SDL_SCANCODE_W);
map.bindKey("build", SDL_SCANCODE_B);

engine.onUpdate = [&](float dt, Engine& e) {
    if (e.actionPressed("build")) trybBudowy = true;
};
```

### GUI / HUD

```cpp
auto gui = std::make_shared<GuiMgr>();
gui->useEngineText(engine);
engine.getRenderer()->addFeature(gui);
auto* win = gui->addWindow("Gra", 20, 20, 300, 200);
```

### Logika

Trzymaj stan w komponentach/scenie albo we własnej klasie `World`.
Systemy (`ISceneSystem`) do rzeczy masowych, `onUpdate` do decyzji.

### Testy i uruchamianie

* `SETTLERS_UITEST`-podobny tryb: wstrzykuj zdarzenia i sprawdzaj stan,
* autoplay: AI gra za gracza,
* zrzuty ekranu: `spectacle`,
* `ENGINE_PROFILE=1` — wydajność.

---

## Wzorce, które warto powtórzyć

### „Symulacja vs prezentacja”

`World` (stan, bez Vulkana) + `App` (render, wejście, GUI). Zalety:

* testy bez okna,
* zapis/wczytanie stanu,
* możliwość podłączenia innego renderera,
* AI i balans można stroić szybciej.

### „Ref<T> zamiast wskaźników”

W `10_settlers` odwołania między obiektami to `Ref<T>` (indeks + generacja).
Slot może zostać zwolniony i ponownie użyty — `Ref` wykrywa, że obiekt nie jest
już tym samym. Nowe pole-odwołanie deklaruj jako `Ref<...>`, nie `int`.

### „Systemy zamiast ifów w pętli”

Jeśli coś dotyczy wszystkich encji (ruch, AI, pogoda), zrób `ISceneSystem`.
Jeśli dotyczy jednego obiektu — `Component::update` albo `onUpdate`.

### „Zasoby przez nazwy i uchwyty”

Nie przekazuj `VkBuffer`/`VkImage` po kodzie gry. Używaj `MeshHandle`,
`MaterialHandle`, `TextureHandle`. Renderer sam znajdzie zasób.

---

## Typowe zadania

### Dodać model na scenę

```cpp
MeshManager* meshes = engine.getMeshManager();
meshes->loadMesh("nazwa", meshData);

Material m; m.name = "mat";
MaterialHandle h = engine.getMaterialManager()->add(m);

Entity* e = scene->createEntity("obiekt");
e->addComponent<MeshComponent>("nazwa")->materialHandle = h;
e->transform().position = {x, y, z};
```

### Zmienić materiał istniejącej encji

```cpp
auto* mc = e->getComponent<MeshComponent>();
mc->materialHandle = nowyHandle;
mc->materialInstance.reset();          // WAŻNE: wyrzuć stary potok
```

### Zrobić HUD

```cpp
gui->addOverlayBar(x, y, w, h, frac, color);
gui->addOverlayText("Złoto: 120", x, y, 1.0f, color);
```

### Zrobić minimapę

```cpp
int id = gui->createImage(256, 256);
gui->updateImage(id, rgba);            // tylko gdy treść się zmieni
gui->addOverlayImage(id, x, y, 200, 200, 0.95f);
```

### Zapisać/wczytać stan

Wzór z `10_settlers`:

* zapis: ziarno mapy + listy obiektów + stan frakcji + RNG,
* wczytywanie: odtwórz mapę z ziarna, potem obiekty w tej samej kolejności,
* test `saveLoadTest`: zapis → wczytanie → zapis identyczny.

---

## Gdzie szukać dalej

* [Architektura silnika](../1_podstawy/01_architektura.md) — jak to wszystko się spina.
* [Renderer i przebiegi klatki](../2_renderer/02_przebiegi_klatki.md) — co dzieje się na GPU.
* [GUI i HUD](../5_gra/01_gui.md), [Teren: quadtree, LOD, zszywanie, splatting](../3_swiat/01_teren.md), [Modele 3D: 3DS, MD2, glTF](../3_swiat/03_modele.md).
* [Rozwiązywanie problemów](03_rozwiazywanie_problemow.md) — gdy coś nie działa.

---

← [Budowanie, testy i wdrażanie](01_budowanie.md) · [Spis treści](../README.md) · [Rozwiązywanie problemów](03_rozwiazywanie_problemow.md) →
