# Dokumentacja silnika engine3d (pyra-vulkan)

`engine3d` to edukacyjny silnik 3D w C++20 na **Vulkanie 1.4** i **SDL3**. Repo zawiera bibliotekę `libengine3d.so`, shadery w języku Slang i 16 przykładów: od jednego trójkąta po grę strategiczną,
RPG akcji, plac zabaw fizyki i grę kosmiczną.

Rozdziały o mechanizmach odpowiadają na cztery pytania: **co to daje, jak działa, dlaczego wybrano właśnie to i jak samemu to sprawdzić**. Rozdziały o API pokazują też, jak tego użyć we własnej grze.

Nieznane słowo? Zajrzyj do [słownika](slownik.md). Diagramy (PlantUML) rysuje w podglądzie VS Code lokalny serwer: `docker compose -f tools/plantuml/compose.yml up -d` ([jak włączyć](6_praktyka/05_o_dokumentacji.md#pdf-i-diagramy)). Wolisz jeden plik do czytania lub druku? `cmake --build build --target docs` składa całość w `dist/dokumentacja-engine3d.pdf` ([szczegóły](6_praktyka/05_o_dokumentacji.md#pdf-i-diagramy)).

## Od czego zacząć

| Chcę... | Czytaj po kolei |
|---|---|
| napisać pierwszą grę | [przykłady](6_praktyka/02_przyklady.md) → [architektura](1_podstawy/01_architektura.md) → [scena](1_podstawy/04_ecs_scena.md) → [zasoby](1_podstawy/05_zasoby.md) → [GUI](5_gra/01_gui.md) |
| zrozumieć, jak powstaje obraz | [Vulkan od podstaw](1_podstawy/02_vulkan_od_podstaw.md) → [przebiegi klatki](2_renderer/02_przebiegi_klatki.md) → [G-Buffer](2_renderer/03_gbuffer_i_deferred.md) → [PBR](2_renderer/05_pbr.md) → [cienie](2_renderer/06_cienie.md) → [HDR](2_renderer/08_hdr_i_obraz_koncowy.md) |
| nauczyć się optymalizować | [pomiary i jakość](2_renderer/14_wydajnosc.md) → [odrzucanie i instancing](2_renderer/10_odrzucanie_i_instancing.md) → [poziomy szczegółów](2_renderer/11_poziomy_szczegolow.md) → [solver fizyki](4_fizyka/03_solver.md) |
| zbudować świat na zewnątrz | [teren](3_swiat/01_teren.md) → [niebo](3_swiat/05_niebo.md) → [ocean](3_swiat/06_ocean.md) → [mgły](3_swiat/07_mgly.md) → [roślinność](3_swiat/08_roslinnosc_i_siatka.md) |
| zrozumieć fizykę | [lekcja](4_fizyka/01_lekcja_ciala_sztywne.md) → pozostałe rozdziały działu 4 z uruchomionym `12_physics` |
| zrobić strategię ekonomiczną | [Osadnicy](osadnicy/01_gra.md) → [algorytmy gry](osadnicy/02_algorytmy.md) → [nawigacja i tłum](5_gra/04_nawigacja_i_tlum.md) |

## Spis treści

### 1. Podstawy

Szkielet silnika: jak uruchamia się program, gdzie żyją obiekty i co daje Vulkan.

| Rozdział | O czym |
|---|---|
| [Architektura silnika](1_podstawy/01_architektura.md) | warstwy, zależności, pętla gry |
| [Vulkan od podstaw na kodzie tego silnika](1_podstawy/02_vulkan_od_podstaw.md) | swapchain, klatki w locie, bariery, deskryptory, pamięć |
| [Core: Engine — orkiestrator aplikacji](1_podstawy/03_core.md) | `Engine`, `onUpdate`, mapy JSON, ustawienia |
| [ECS-lite: encje, komponenty, scena i systemy](1_podstawy/04_ecs_scena.md) | encje, komponenty, systemy, ekstrakcja |
| [Zasoby: uchwyty, siatki, materiały, tekstury, rejestry](1_podstawy/05_zasoby.md) | uchwyty, `MeshManager`, `MeshBuilder` |
| [Narzędzia core: matematyka, szum, wątki, logi, profil, awarie](1_podstawy/06_narzedzia_core.md) | matematyka, szum, `JobSystem`, logi, profiler |
| [Platforma: SDL3, okno i wejście](1_podstawy/07_platforma.md) | okno, wejście, akcje, pad |
| [Kamera, sterowanie i picking](1_podstawy/08_kamera.md) | kamera swobodna i RTS, wskazywanie myszą |

### 2. Renderer

Droga od listy obiektów do pikseli.

| Rozdział | O czym |
|---|---|
| [Backend Vulkan 1.4](2_renderer/01_backend_vulkan.md) | kontekst, bufory, synchronizacja w kodzie |
| [Renderer i przebiegi klatki](2_renderer/02_przebiegi_klatki.md) | kolejność przebiegów i dane klatki |
| [G-Buffer i oświetlenie odroczone (deferred)](2_renderer/03_gbuffer_i_deferred.md) | dlaczego deferred, co jest w G-Bufferze |
| [Światła w klastrach](2_renderer/04_swiatla_w_klastrach.md) | setki lamp bez liczenia wszystkich |
| [PBR: jak powierzchnia odbija światło](2_renderer/05_pbr.md) | model Cooka-Torrance’a |
| [Cienie: mapy głębokości, kaskady i filtr PCF](2_renderer/06_cienie.md) | kaskady, atlas lamp, PCF, bias |
| [Światło otoczenia: niebo, odbicia i GTAO](2_renderer/07_swiatlo_otoczenia.md) | harmoniki sferyczne, IBL, GTAO |
| [HDR, bloom, tonemapowanie, FXAA i powiększanie obrazu](2_renderer/08_hdr_i_obraz_koncowy.md) | bloom, krzywe, FXAA, ekran HDR |
| [Śledzenie promieni: cienie, oświetlenie i odbicia](2_renderer/09_sledzenie_promieni.md) | cienie, światło i odbicia RT, odszumianie |
| [Odrzucanie, sortowanie i instancing](2_renderer/10_odrzucanie_i_instancing.md) | komórki, test zasłonięcia, radix sort |
| [Poziomy szczegółów: LOD, uproszczone siatki i impostory](2_renderer/11_poziomy_szczegolow.md) | LOD drzew, kwadryki, impostory |
| [Materiały, potoki i shadery](2_renderer/12_materialy.md) | materiał, szkło, lakier, relief, shadery |
| [Tekstury](2_renderer/13_tekstury.md) | formaty, bindless, mipmapy |
| [Wydajność: poziomy jakości, pomiary i słabsze karty](2_renderer/14_wydajnosc.md) | poziomy jakości, profiler, Intel Gen9 |

### 3. Świat

To, co widać: teren, modele, niebo, woda, efekty.

| Rozdział | O czym |
|---|---|
| [Teren: quadtree, LOD, zszywanie, splatting](3_swiat/01_teren.md) | quadtree, zszywanie, teselacja, warstwy |
| [Teren krok po kroku: wyprowadzenie algorytmów](3_swiat/02_teren_wyprowadzenie.md) | wzory i tabele, generatory |
| [Modele 3D: 3DS, MD2, glTF](3_swiat/03_modele.md) | 3DS, MD2, glTF |
| [Animacja: klatki, kości i mieszanie póz](3_swiat/04_animacja.md) | skinning, mieszanie póz |
| [Niebo: atmosfera, chmury, gwiazdy i skybox](3_swiat/05_niebo.md) | rozpraszanie, chmury, gwiazdy |
| [Ocean: fale FFT, odbicia i widok spod wody](3_swiat/06_ocean.md) | JONSWAP, FFT, SSR, piana, pod wodą |
| [Mgła: odległościowa, wolumetryczna i mgła wojny](3_swiat/07_mgly.md) | odległościowa, froxele, mgła wojny |
| [Roślinność i siatka pomocnicza](3_swiat/08_roslinnosc_i_siatka.md) | łąki, wiatr, siatka edytora |
| [Sprite'y](3_swiat/09_sprite.md) | animowane obrazki w 3D |
| [System cząsteczek](3_swiat/10_czastki.md) | emitery i pliki `.particle` |

### 4. Fizyka

Osobna biblioteka `engine3d_physics`, bez zależności od grafiki.

| Rozdział | O czym |
|---|---|
| [Fizyka od podstaw - lekcja na kodzie silnika](4_fizyka/01_lekcja_ciala_sztywne.md) | krok, kolizje i impulsy od zera |
| [Wykrywanie kolizji: od drzewa AABB do punktów kontaktu](4_fizyka/02_wykrywanie_kolizji.md) | drzewo AABB, SAT, GJK, CCD |
| [Solver kontaktów: podkroki, wyspy, wątki i SIMD](4_fizyka/03_solver.md) | stabilność, wątki, SIMD |
| [Przeguby, ragdoll, pojazdy, postać i woda](4_fizyka/04_przeguby_pojazdy_postac.md) | stawy, auto, postać, woda |
| [Liny i tkaniny: XPBD](4_fizyka/05_liny_i_tkaniny.md) | XPBD |
| [Rozpad brył: komórki Voronoi](4_fizyka/06_rozpad_voronoi.md) | kruszenie brył |

### 5. Gra

Interfejs, dźwięk i ruch jednostek.

| Rozdział | O czym |
|---|---|
| [GUI i HUD](5_gra/01_gui.md) | okna, HUD, paski narzędzi |
| [Czcionki i tekst 2D](5_gra/02_fonty_tekst.md) | atlas glifów, UTF-8 |
| [Dźwięk: efekty, 3D i muzyka](5_gra/03_audio.md) | mikser, dźwięk 3D, muzyka |
| [Nawigacja i AI: NavGrid (A*)](5_gra/04_nawigacja_i_tlum.md) | A*, tłum, graf dróg |

### 6. Praktyka

Budowanie, przykłady, diagnozowanie.

| Rozdział | O czym |
|---|---|
| [Budowanie, testy i wdrażanie](6_praktyka/01_budowanie.md) | CMake, testy, paczka, wszystkie zmienne `ENGINE_*` |
| [Przykłady i przepis na własną grę](6_praktyka/02_przyklady.md) | 16 przykładów i przepis na własną grę |
| [Rozwiązywanie problemów](6_praktyka/03_rozwiazywanie_problemow.md) | objawy i przyczyny |
| [Znane ograniczenia i plan rozwoju](6_praktyka/04_ograniczenia_i_plan.md) | czego brakuje i co dalej |
| [O tej dokumentacji i o komentarzach w kodzie](6_praktyka/05_o_dokumentacji.md) | jak czytać i utrzymywać opisy |

### Osadnicy

Duża gra przykładowa rozebrana na części.

| Rozdział | O czym |
|---|---|
| [10_settlers — Osadnicy (gra przykładowa)](osadnicy/01_gra.md) | zasady, sterowanie, tryby testowe |
| [Algorytmy i struktury danych w 10_settlers](osadnicy/02_algorytmy.md) | transport, rezerwacje, terytorium, AI |
| [Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry](osadnicy/03_architektura_ekonomii.md) | podział odpowiedzialności (SOLID) |
| [Osadnicy: przepływ jednej klatki](osadnicy/04_przeplyw_klatki.md) | krok po kroku przez jedną klatkę |

Poza działami: [słownik](slownik.md), [formaty plików 3DS](formaty/), [TODO](../TODO.md), [historia zmian](../changelog.md). Gry `13_space` i `14_imperium` mają własną dokumentację:
[Szlak Orbitalny](../examples/13_space/doc/), [Imperium Przekładni](../examples/14_imperium/doc/).

---

## Co potrafi silnik i dlaczego tak

Skrót całej dokumentacji: jedna linia na mechanizm.

### Obraz

| Funkcja | Jak działa | Dlaczego tak | Więcej |
|---|---|---|---|
| Deferred | geometria zapisuje cechy powierzchni, światło liczy się raz na piksel | koszt światła nie rośnie z liczbą warstw geometrii | [2.3](2_renderer/03_gbuffer_i_deferred.md) |
| Światła w klastrach | widok podzielony na 16 x 9 x 24 komórek z listami lamp | do 256 lamp; piksel liczy tylko te, które go sięgają | [2.4](2_renderer/04_swiatla_w_klastrach.md) |
| PBR | mikrościanki GGX, Fresnel, dwa parametry | jeden materiał wygląda dobrze w każdym świetle | [2.5](2_renderer/05_pbr.md) |
| Cienie | 4 kaskady słońca + atlas dla 4 lamp, filtr PCF | przewidywalna jakość na całej mapie | [2.6](2_renderer/06_cienie.md) |
| Światło otoczenia | 9 harmonik nieba, rozmyta mapa odbić, GTAO | całe niebo w kilku odczytach tekstury | [2.7](2_renderer/07_swiatlo_otoczenia.md) |
| HDR, bloom, FXAA | scena bez górnej granicy jasności, krzywa na końcu | słońce może być naprawdę jaśniejsze od śniegu | [2.8](2_renderer/08_hdr_i_obraz_koncowy.md) |
| Śledzenie promieni | ray query w compute + odszumianie | dodatek: bez obsługi RT gra działa dalej | [2.9](2_renderer/09_sledzenie_promieni.md) |
| Materiały | rekord w buforze, szkło, lakier, relief, tkanina | nowy efekt nie zmienia danych wysyłanych z obiektem | [2.12](2_renderer/12_materialy.md) |
| Tekstury bindless | jedna tablica, w materiale numer | serie instancji i promienie czytają dowolną teksturę | [2.13](2_renderer/13_tekstury.md) |

### Szybkość

| Funkcja | Jak działa | Dlaczego tak | Więcej |
|---|---|---|---|
| Komórki i test zasłonięcia | odrzucanie całych grup obiektów, głębokość zeszłych klatek | las za wzgórzem: klatka CPU 9,8 → 4,2 ms | [2.10](2_renderer/10_odrzucanie_i_instancing.md) |
| Instancing | jednakowe obiekty po sortowaniu łączą się same | gra nie musi nic grupować | [2.10](2_renderer/10_odrzucanie_i_instancing.md) |
| Uproszczone siatki | zwijanie krawędzi z błędem mniejszym niż pół piksela | niewidoczne, bez odległości do ustawiania | [2.11](2_renderer/11_poziomy_szczegolow.md) |
| Impostory | dalekie drzewo to obrazek z 13 stron | las po horyzont | [2.11](2_renderer/11_poziomy_szczegolow.md) |
| Poziomy jakości | mniejsza scena, ostre GUI, tańsze efekty | działa też na układach zintegrowanych | [2.14](2_renderer/14_wydajnosc.md) |
| Zadania równoległe | `JobSystem::parallelFor` z buforem na wątek | bez blokad w pętli | [1.6](1_podstawy/06_narzedzia_core.md) |

### Świat

| Funkcja | Jak działa | Dlaczego tak | Więcej |
|---|---|---|---|
| Teren | quadtree, zszywanie, teselacja, do 12 warstw | duża mapa bez szczelin między poziomami | [3.1](3_swiat/01_teren.md) |
| Modele i animacja | 3DS, MD2, glTF; kości na karcie, mieszanie póz | glTF do gier, starsze formaty do nauki | [3.3](3_swiat/03_modele.md), [3.4](3_swiat/04_animacja.md) |
| Niebo | rozpraszanie światła, chmury z szumu | pora dnia i pogoda bez tekstur nieba | [3.5](3_swiat/05_niebo.md) |
| Ocean | widmo z wiatru, FFT, odbicia ekranu i promieni | tysiące fal w ok. 0,1 ms | [3.6](3_swiat/06_ocean.md) |
| Mgła | odległościowa, froxele ze smugami, mgła wojny | trzy różne potrzeby, trzy różne koszty | [3.7](3_swiat/07_mgly.md) |
| Rośliny, cząstki, sprite'y | billboardy i kartki rysowane seriami | dużo drobnych rzeczy za mało rysowań | [3.8](3_swiat/08_roslinnosc_i_siatka.md), [3.9](3_swiat/09_sprite.md), [3.10](3_swiat/10_czastki.md) |

### Fizyka i gra

| Funkcja | Jak działa | Dlaczego tak | Więcej |
|---|---|---|---|
| Ciała sztywne | impulsy sekwencyjne, 4 podkroki, ciepły start | wysokie stosy stoją | [4.1](4_fizyka/01_lekcja_ciala_sztywne.md), [4.3](4_fizyka/03_solver.md) |
| Kolizje | drzewo AABB, SAT, GJK, pamięć par | większości testów nie trzeba powtarzać | [4.2](4_fizyka/02_wykrywanie_kolizji.md) |
| Przeguby, ragdoll, auto, postać | te same wiersze solvera, a auto i postać osobno | sterowność ważniejsza od dokładności | [4.4](4_fizyka/04_przeguby_pojazdy_postac.md) |
| Tkaniny i kruszenie | XPBD, komórki Voronoi | stabilne i działają z resztą fizyki | [4.5](4_fizyka/05_liny_i_tkaniny.md), [4.6](4_fizyka/06_rozpad_voronoi.md) |
| GUI i tekst | okna, HUD, atlas liter | własny wygląd i ostre napisy | [5.1](5_gra/01_gui.md), [5.2](5_gra/02_fonty_tekst.md) |
| Dźwięk | mikser, dźwięk 3D, muzyka ze strumienia | wątek audio nigdy nie czeka na grę | [5.3](5_gra/03_audio.md) |
| Nawigacja | A* na siatce, regiony, tłum, graf dróg | mapa z budynkami często się zmienia | [5.4](5_gra/04_nawigacja_i_tlum.md) |

---

## Wymagania

* C++20 (GCC 13+), CMake 3.20+
* Vulkan **1.4** (nagłówki + loader; funkcje rdzenia 1.4 są używane wprost)
* SDL3, SDL3_ttf, SDL3_image
* Slang (`slangc`, kompilacja shaderów → SPIR-V) — `tools/install_slang.sh` pobiera wydanie do
  `third_party/slang-<wersja>/` (pakiety `slang`/`slang-devel` w Fedorze to inna biblioteka, S-Lang)
* `nlohmann/json.hpp` (nagłówek)
* opcjonalnie libktx (KTX-Software) dla tekstur `.ktx2` — bez niej działają BMP/TGA/DDS i PNG/JPG

Fedora:

```bash
sudo dnf install gcc-c++ cmake vulkan-loader-devel SDL3-devel \
    SDL3_ttf-devel SDL3_image-devel json-devel
tools/install_slang.sh
```

Ubuntu 25.04+:

```bash
sudo apt install g++ cmake pkg-config curl libvulkan-dev \
    libsdl3-dev libsdl3-ttf-dev libsdl3-image-dev nlohmann-json3-dev
tools/install_slang.sh
```

## Budowanie i uruchamianie

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j11
./bin/10_settlers_example          # uruchamiaj z katalogu głównego repo!
```

Aplikacje czytają `assets/` **względem katalogu bieżącego** — dlatego uruchamiamy je
z katalogu głównego repo, nie z `bin/`. Shadery trafiają do
`bin/shaders/<bundle>/`.

Skróty:

```bash
./bin/01_rotating_triangle_example
./bin/06_terrain_example
SETTLERS_UITEST=1 ./bin/10_settlers_example
```

Pełna lista zmiennych środowiskowych i trybów testowych: [Budowanie, testy i wdrażanie](6_praktyka/01_budowanie.md).

---

## Mapa modułów

| Katalog | Odpowiedzialność | Dokumentacja |
|---|---|---|
| `engine/app/` | `Engine`, mapy JSON, ustawienia, benchmark | [1.3](1_podstawy/03_core.md) |
| `engine/core/` | encje, matematyka, szum, siatki proceduralne, logi | [1.4](1_podstawy/04_ecs_scena.md)–[1.6](1_podstawy/06_narzedzia_core.md) |
| `engine/platform/`, `camera/` | okno, klawiatura, mysz, pad, obrazy; kamery i wskazywanie | [1.7](1_podstawy/07_platforma.md), [1.8](1_podstawy/08_kamera.md) |
| `engine/scene/` | scena, hierarchia, systemy, komórki renderu | [1.4](1_podstawy/04_ecs_scena.md), [2.10](2_renderer/10_odrzucanie_i_instancing.md) |
| `engine/render/`, `engine/shaders/` | Vulkan, przebiegi, materiały, tekstury | dział 2 |
| `engine/object/` | teren, modele, niebo, ocean, rośliny | dział 3 |
| `engine/feature/` | GUI, dźwięk, cząstki, mgła, AI, kosmos | działy 3 i 5 |
| `engine/physics/` | silnik fizyki | dział 4 |

## Zależności modułów

```plantuml
@startuml
skinparam componentStyle rectangle
top to bottom direction

[examples/* (gry)] as Game
[app: Engine, mapy, ustawienia] as App
[feature: GUI, tekst, audio, cząstki, mgła, AI] as Feature
[object: teren, modele, niebo, ocean] as Object
[scene: encje w świecie, systemy] as Scene
[camera] as Camera
[render: Vulkan, przebiegi, materiały] as Render #DDEBF7
[physics] as Physics #DDEBF7
[platform: SDL3] as Platform #DDEBF7
[profiling] as Profiling #DDEBF7
[core: matematyka, encje, uchwyty] as Core #DDEBF7
[threading: JobSystem] as Threading #DDEBF7

Game --> App
App --> Feature
App --> Object
App --> Scene
Feature --> Scene
Feature --> Render
Object --> Scene
Object --> Render
Scene --> Render
Scene --> Camera
Render --> Platform
Render --> Profiling
Physics --> Profiling
Platform --> Core
Profiling --> Core
Core --> Threading
@enduml
```

Zasada: **strzałka pokazuje kierunek użycia**, a diagram pomija strzałki, które wynikają z pozostałych. Niebieskie są niższe warstwy, których kierunku pilnuje test `layers_check`. Renderer nie zna `Engine`, sceny, terenu ani GUI: dostaje gotowe `RenderScene` i `RenderView`, a dodatki
rozmawiają z nim przez interfejs `IRenderFeature`. Dzięki temu nowy efekt (np. ocean) dochodzi bez zmian w rendererze, a fizyki można użyć w teście bez okna. Między wyższymi katalogami bywają też
powroty (np. okno ustawień z `feature/gui` zna `GameSettings` z `app/`); test pilnuje tylko niższych warstw.

---

## Przepływ jednej klatki (skrót)

```plantuml
@startuml
title Klatka: od zdarzeń do prezentacji

start
:SDL3: zdarzenia okna i wejścia;
:InputSnapshot + InputActionMap;
:Engine::update();
note right
  1. onUpdate (logika gry)
  2. animacje glTF/MD2 równolegle
  3. Entity::update (komponenty)
  4. SceneManager::update ->
     systemy ECS w kolejności
  (Transform -> ... -> ekstrakcja paczek)
end note
:Engine::renderFrame();
note right
  RenderScene = paczki + światła;
  RenderView = kamera;
  MeshManager::flushUploads()
end note
:Renderer::render(scene, view);
note right
  cienie -> G-Buffer -> deferred
  -> kopia sceny -> przezroczyste
  -> mgła -> tonemapowanie HDR -> nakładka GUI
end note
:submit + present;
stop
@enduml
```

Szczegóły każdego kroku: [Architektura silnika](1_podstawy/01_architektura.md) i
[Renderer i przebiegi klatki](2_renderer/02_przebiegi_klatki.md).

---

## Pierwszy program

Minimalna aplikacja to inicjalizacja `Engine`, jedna siatka, materiał, kamera
i callback `onUpdate`.

```cpp
#include "app/engine.h"
#include "core/entity.h"
#include "scene/mesh_component.h"
#include "camera/camera_component.h"

using namespace engine3d;

int main() {
    Engine engine;
    if (!engine.initialize("moja gra", 1280, 800)) return 1;

    Scene* scene = engine.getSceneManager()->activeScene();

    MeshData tri;
    tri.vertices = {
        {{{0.0f, -0.5f, 0.0f}}, {{0, 0, 1}}, {{1, 0, 0}}, {{0.5f, 0.0f}}},
        {{{0.5f,  0.5f, 0.0f}}, {{0, 0, 1}}, {{0, 1, 0}}, {{1.0f, 1.0f}}},
        {{{-0.5f, 0.5f, 0.0f}}, {{0, 0, 1}}, {{0, 0, 1}}, {{0.0f, 1.0f}}},
    };
    tri.indices = {0, 1, 2};
    engine.getMeshManager()->loadMesh("trojkat", tri);

    Material mat;
    mat.name = "domyslny";
    const MaterialHandle matHandle = engine.getMaterialManager()->add(mat);

    Entity* e = scene->createEntity("trojkat");
    e->addComponent<MeshComponent>("trojkat")->materialHandle = matHandle;

    Entity* camE = scene->createEntity("kamera");
    CameraComponent* cam = camE->addComponent<CameraComponent>();
    camE->transform().position = {0.0f, 0.0f, 2.0f};
    scene->setActiveCamera(cam);

    engine.onUpdate = [](float dt, Engine& e) {
        if (auto* scene = e.getSceneManager()->activeScene())
            if (auto* tri = scene->getEntity("trojkat"))
                tri->transform().rotation.z += dt * 0.5f;
    };

    engine.run();
    return 0;
}
```

Krok po kroku wyjaśnia to [Przykłady i przepis na własną grę](6_praktyka/02_przyklady.md). Jeśli coś nie działa,
najpierw sprawdź [Rozwiązywanie problemów](6_praktyka/03_rozwiazywanie_problemow.md).
