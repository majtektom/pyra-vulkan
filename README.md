# engine3d (pyra-vulkan)

Edukacyjny silnik 3D w **C++20** na **Vulkan 1.4** i **SDL3**.

Silnik pokazuje od środka, jak działa nowoczesny renderer (deferred PBR, cienie,
bindless, teren LOD, animacje szkieletowe) i jak złożyć z niego grę: scenę ECS,
kamerę, GUI, dźwięk, nawigację i zapis stanu.

## Szybki start

Wymagania: GCC 13+, CMake 3.20+, Vulkan 1.4, SDL3 + SDL3_ttf + SDL3_image,
`glslangValidator`, `nlohmann/json.hpp`. Obsługa tekstur `.ktx2` jest opcjonalna
i wymaga libktx (KTX-Software); bez niego silnik używa BMP/TGA/DDS oraz PNG/JPG.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j11
./bin/10_settlers_example
```

Aplikacje uruchamiaj z katalogu głównego repo — ścieżki `assets/` są względne.
Lista pakietów dla Fedory i Ubuntu znajduje się w dokumentacji.

## Przykłady

| Przykład | Co pokazuje |
|---|---|
| `01_rotating_triangle` | minimalna aplikacja 3D |
| `03_flyaround` | modele 3DS/MD2/glTF, skybox, kamera FPS |
| `05_gui_demo` | okna, widgety, HUD |
| `06_terrain` | teren LOD, splatting, ocean, mgła |
| `07_shadows` | światła i cienie |
| `09_vegetation` | roślinność i wiatr |
| `10_settlers` | pełna gra RTS z AI, ekonomią i mgłą wojny |
| `11_rpg` | RPG akcji z kamerą z trzeciej osoby: postać glTF z animacjami zgranymi z ruchem, walka z goblinami, dwie misje (druga z wybuchami beczek z prochem), własna fizyka (skrzynie, beczki, ragdolle z kości modelu) |

W Osadnikach zamek zapewnia 30 miejsc dla ludności, a każdy ukończony dom
zwiększa limit o 15 (maksymalnie 500 osób na stronę).
Pracujące warsztaty Osadników widać po efektach cząsteczkowych (wióry z tartaku, dym huty i kuźni, pył kopalń);
efekty w obu grach wyłącza pole **Ustawienia → Grafika → Cząsteczki**.
W Osadnikach mgła wolumetryczna jest wyłączona na stałe. Mgłę liniową można przełączać
w **Ustawienia → Grafika → Mgła liniowa** (także podczas pauzy).
Domyślnie jest włączona; wybór jest zapisywany. Mgła wojny działa niezależnie.

## Dokumentacja

**[doc/README.md](doc/README.md)** — dokumentacja modułów, opis API,
lekcje mechanizmów i algorytmów oraz diagramy PlantUML.

Najważniejsze punkty wejścia:

* [architektura silnika](doc/01_architektura.md)
* [Vulkan od podstaw: swapchain, bariery, bindless](doc/27_vulkan_od_podstaw.md)
* [algorytmy silnika i ich uzasadnienie](doc/29_algorytmy_silnika.md)
* [pierwsza gra / przewodnik po przykładach](doc/23_przyklady.md)
* [gra Osadnicy](doc/25_settlers.md)
* [algorytmy Osadników, w tym pamięć wyników Dijkstry](doc/28_settlers_algorytmy.md)
* [architektura ekonomii i AI: SOLID i rozszerzanie gry](doc/31_settlers_architektura_ekonomii.md)
* [audyt dokumentacji i kolejność nauki](doc/30_audyt_dokumentacji.md)
* [znane ograniczenia i plan](doc/26_ograniczenia_i_plan.md)
* [rozwiązywanie problemów](doc/24_rozwiazywanie_problemow.md)

## Licencja

Kod silnika i przykładów jest dostępny za darmo na licencji **MIT** —
szczegóły w [LICENSE](LICENSE).

Biblioteki firm trzecich, czcionki, modele 3D, tekstury, muzyka i efekty
dźwiękowe mają własne licencje. Pełny wykaz, autorzy i lista zasobów bez
udokumentowanej licencji znajdują się w
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Muzyka i efekty w
`10_settlers` są na licencji CC0 — szczegóły:
`assets/sound/settlers/CREDITS.md`.
