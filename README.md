# engine3d (pyra-vulkan)

Edukacyjny silnik 3D w **C++20** na **Vulkan 1.4** i **SDL3**.

Silnik pokazuje od środka, jak działa nowoczesny renderer (deferred PBR, cienie,
bindless, teren LOD, animacje szkieletowe, opcjonalnie cienie i oświetlenie ze śledzenia promieni) i jak złożyć z niego grę: scenę ECS,
kamerę, GUI, dźwięk, nawigację i zapis stanu.

## Szybki start

Wymagania: GCC 13+, CMake 3.20+, Vulkan 1.4, SDL3 + SDL3_ttf + SDL3_image,
kompilator shaderów Slang (`tools/install_slang.sh` pobiera go do `third_party/`), `nlohmann/json.hpp`. Obsługa tekstur `.ktx2` jest opcjonalna
i wymaga libktx (KTX-Software); bez niego silnik używa BMP/TGA/DDS oraz PNG/JPG.

```bash
tools/install_slang.sh            # raz: slangc do third_party/slang-<wersja>/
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
| `03_flyaround` | modele 3DS/MD2/glTF (także animowane; goblin MD2 wygładzony teselacją), skybox, kamera FPS |
| `05_gui_demo` | okna, widgety, HUD |
| `06_terrain` | teren LOD, splatting, ocean sterowany wiatrem (strzałki, `N`/`M`), mgła |
| `07_shadows` | światła i cienie |
| `09_vegetation` | roślinność i wiatr |
| `10_settlers` | pełna gra RTS z AI, ekonomią i mgłą wojny |
| `12_physics` | plac zabaw własnego silnika fizyki: stosy, przeguby (most i huśtawka na zawiasach, kołyska Newtona i druga na dwóch linach), ragdoll, CCD, kontroler postaci, basen z wodą i wyzwalaczem, domino z dwoma łukami, laboratorium (rzut, wahadło, sprężyna, odbicia), wielowątkowa fizyka + profil silnika (ENGINE_PROFILE=1; PHYS_SINGLE_THREAD=1 wyłącza wątki), zerwalna lina i ruchoma platforma, auto na promieniach, liny i tkaniny XPBD (flaga na wietrze, hamak łapiący skrzynię, skrzynia na linie), rozpad brył Voronoi (mur, kolumny i kryształ pękają od kuli, pocisku i wybuchu); strzelanie, chwytanie i rzucanie ciałami, wybuchy; debuger fizyki (F3) |
| `11_rpg` | RPG akcji z kamerą z trzeciej osoby: postać glTF z animacjami zgranymi z ruchem, walka z goblinami, dwie misje (druga z wybuchami beczek z prochem), własna fizyka (skrzynie, beczki, ragdolle z kości modelu), doba z nocą: latarnie, świecące okna, pochodnie i łuna w mgle |
| `15_lights_materials` | światła i materiały: galeria kul (szkło, metale, lakier, emisja, mapy, triplanar, paralaksa, metal szczotkowany, wypukłości bez teselacji i z teselacją) z napisami, samochodzik ToyCar (lakier, szyby, meszek z glTF) i ponad 120 świateł naraz - ruchome, zmieniające barwę, reflektory z cieniem, parkiet 8 x 8, świetliki; dzień / noc (N), widoki 1-4 |
| `16_sky_ocean` | niebo i ocean sterowane suwakami: wiatr, rozbieg, wysokość i prędkość fal, piana, poziom i przejrzystość wody, pora dnia, chmury, burza; wyspa z zatoką odbija się w wodzie (lista: samo niebo, SSR albo promienie RT), pochodnie i halogeny na brzegu świecą na wodę, światło otoczenia RT, lista jakości grafiki, dwie listy gotowych ustawień: 10 mórz (1-0) i 11 rodzajów nieba (Shift + 1-0), wypis ustawień do mapy JSON |
| `13_space` | gra kosmiczna "Szlak Orbitalny" na silniku fizyki, misje na dwie planety (dalej i bliżej gwiazdy) i z powrotem, na Iskrę z asystą grawitacyjną Żaru i na daleki Szron (planista porównuje asystę z lotem wprost w pełnej grawitacji - metoda Encke'a; planety, księżyce i gwiazda też przyciągają się nawzajem), do punktu Lagrange'a L1 między Modrą a Perłą z utrzymaniem się w nim: start trzystopniowej rakiety, zakręt grawitacyjny, orbita, okno startowe i przelot na drugą planetę, korekty kursu, lądowanie na nogach (także precyzyjne przy bazie, z medalami), cumowanie do stopnia czekającego na orbicie, powrót przez atmosferę z nagrzewaniem poszycia (osłona ablacyjna dna, wejście dziobem przy dużej prędkości spala statek) na spadochronie; mapa z planowaniem wielu manewrów naraz (klik na torze dodaje kolejny, także w trakcie zapłonu), przyspieszenie czasu, autopilot etapów i całej misji (`J`, `SPACE_TEST=1`), samouczek pierwszej orbity; opis fizyki i podręcznik pilota: [examples/13_space/doc](examples/13_space/doc/README.md) |

W Osadnikach zamek zapewnia 30 miejsc dla ludności, a każdy ukończony dom
zwiększa limit o 15 (maksymalnie 500 osób na stronę).
Pracujące warsztaty Osadników widać po efektach cząsteczkowych (wióry z tartaku, dym huty i kuźni, pył kopalń);
efekty w obu grach wyłącza pole **Ustawienia → Grafika → Cząsteczki**.
W Osadnikach mgła wolumetryczna jest wyłączona na stałe. Mgłę liniową można przełączać
w **Ustawienia → Grafika → Mgła liniowa** (także podczas pauzy).
Domyślnie jest włączona; wybór jest zapisywany. Mgła wojny działa niezależnie.
Na monitorze lub telewizorze HDR (z HDR włączonym w ustawieniach systemu, np. KDE → Ekran) pole
**Ustawienia → Grafika → HDR** włącza prawdziwy obraz HDR: zwykła biel zostaje jak dotąd, a jasne miejsca
(słońce odbite w wodzie, niebo) świecą jaśniej. Jasne miejsca dostają poświatę (bloom), a metale i lakier
odbijają prawdziwe niebo z chmurami (mapa otoczenia IBL odświeżana co pół sekundy; `ENGINE_IBL=0` wyłącza,
`ENGINE_IBL_DEBUG=1` pokazuje każdą powierzchnię jak lustro). Bez HDR w systemie pole wraca do stanu wyłączonego.
**Słabszy sprzęt:** lista **Jakość grafiki** (Niska / Średnia / Wysoka) w ustawieniach gry. Przy pierwszym uruchomieniu
poziom dobiera się do karty: układ zintegrowany - Niska, karta z pamięcią poniżej 3,5 GB - Średnia, mocniejsza - Wysoka.
Napisy i menu mają zawsze pełną rozdzielczość. `ENGINE_QUALITY=low|medium|high` wymusza poziom na jedno uruchomienie,
`ENGINE_RENDER_SCALE=0.5..1` samą rozdzielczość sceny.

Panel debugowania renderera (przełączanie efektów, czasy GPU na ekranie): F6 w `03_flyaround` i `08_game`.

Do testów: `ENGINE_HDR=1` (gry bez opcji HDR, np. 03_flyaround, 08_game), jasność
`ENGINE_HDR_PEAK=<nity>` i `ENGINE_HDR_PAPER_WHITE=<nity>`;
bloom: `ENGINE_BLOOM=0`, `ENGINE_BLOOM_INTENSITY`, `ENGINE_BLOOM_THRESHOLD`, `ENGINE_BLOOM_KNEE`.

Wszystkie przykłady z kamerą swobodną i gry działają też z padem Xbox, po kablu i bezprzewodowo. Listę przycisków w 10, 11, 12 i 14 pokazuje przycisk View
(w 13_space View + Menu); opis: [doc/1_podstawy/07_platforma.md](doc/1_podstawy/07_platforma.md).

## Imperium Przekładni (14_imperium)

Strategia o logistyce przez epoki: drogi i tragarze jak w Osadnikach, domy z potrzebami i targi, łańcuchy
produkcji, nauka z fizycznie dostarczanych tabliczek, terytorium i pory roku; rywal AI na drugiej wyspie.
Wersja startowa obejmuje Epoki I–II. Uruchomienie: `./bin/14_imperium_example`, pomoc w grze: F1.
Plan i opis kodu: `examples/14_imperium/doc/`.

## Dokumentacja

**[doc/README.md](doc/README.md)** — dokumentacja modułów, opis API,
lekcje mechanizmów i algorytmów oraz diagramy.
Wersja PDF: `cmake --build build --target docs` → `dist/dokumentacja-engine3d.pdf`.

Najważniejsze punkty wejścia:

* [podstawy](doc/1_podstawy/01_architektura.md): architektura, [Vulkan od zera](doc/1_podstawy/02_vulkan_od_podstaw.md), scena, zasoby
* [renderer](doc/2_renderer/02_przebiegi_klatki.md): deferred, klastry świateł, PBR, cienie, śledzenie promieni, HDR, [wydajność](doc/2_renderer/14_wydajnosc.md)
* [świat](doc/3_swiat/01_teren.md): teren, modele, animacja, niebo, ocean, mgła, cząstki
* [fizyka](doc/4_fizyka/01_lekcja_ciala_sztywne.md): lekcja od zera, kolizje, solver, tkaniny, kruszenie
* [gra](doc/5_gra/01_gui.md): GUI, tekst, dźwięk, nawigacja
* [praktyka](doc/6_praktyka/02_przyklady.md): pierwsza gra, [budowanie](doc/6_praktyka/01_budowanie.md), [rozwiązywanie problemów](doc/6_praktyka/03_rozwiazywanie_problemow.md), [ograniczenia i plan](doc/6_praktyka/04_ograniczenia_i_plan.md)
* [Osadnicy](doc/osadnicy/01_gra.md): zasady gry, [algorytmy](doc/osadnicy/02_algorytmy.md), [architektura ekonomii i AI](doc/osadnicy/03_architektura_ekonomii.md)
* [słownik pojęć](doc/slownik.md)

## Licencja

Kod silnika i przykładów jest dostępny za darmo na licencji **MIT** —
szczegóły w [LICENSE](LICENSE).

Biblioteki firm trzecich, czcionki, modele 3D, tekstury, muzyka i efekty
dźwiękowe mają własne licencje. Pełny wykaz, autorzy i lista zasobów bez
udokumentowanej licencji znajdują się w
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Muzyka i efekty w
`10_settlers` są na licencji CC0 — szczegóły:
`assets/sound/settlers/CREDITS.md`.
