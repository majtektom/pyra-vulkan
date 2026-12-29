# Wydajność: poziomy jakości, pomiary i słabsze karty

## W skrócie

Najpierw pomiar, potem zmiana. Ten rozdział pokazuje, czym mierzyć (profiler, benchmark, podglądy F6), jak silnik dopasowuje się do karty
i czego nauczyły pomiary na zintegrowanym układzie Intela.

Trzy pytania, które warto zadać przed każdą optymalizacją:

1. **Kto czeka: procesor czy karta?** Gdy `render.czekanie na GPU` jest duże, skracanie kodu C++ nic nie da.
2. **Za co karta płaci: piksele, trójkąty czy pamięć?** Zmniejsz `ENGINE_RENDER_SCALE` do 0,5. Jeśli czas prawie nie spadł, to nie piksele.
3. **Czy różnica jest większa od szumu?** Powtórz pomiar. Rozrzut to ok. 0,05 ms na przebieg.

---

## Jakość grafiki na słabszym sprzęcie

Jeden poziom (`Renderer::setGraphicsQuality`, `render/graphics_quality.h`) rozdziela oszczędności między efekty:

| | Niska | Średnia | Wysoka |
|---|---|---|---|
| Rozdzielczość sceny (bok) | 67% | 85% | 100% |
| Cienie | niskie | średnie | wysokie |
| GTAO, bloom | nie | tak | tak |
| Odbicia sceny w wodzie (SSR) | nie | tak | tak |
| Chmury | 1 przekrój, bez kłębów | 2 przekroje, duże kłęby | 3 przekroje, wszystkie kłęby |
| Siatka mgły wolumetrycznej | 80 × 45 | 106 × 60 | 160 × 90 |
| Odległości LOD | × 0,6 | × 0,8 | × 1 |
| Błąd uproszczonych siatek | 1 px | 0,75 px | 0,5 px |
| Teselacja terenu | × 0,6 | × 0,75 | × 1 |

Na starcie renderer pyta kartę (`recommendedQuality()`): układ zintegrowany dostaje Niską, osobna karta z pamięcią poniżej
3,5 GB Średnią, reszta Wysoką. Gracz zmienia poziom w ustawieniach, a w panelu F6 widać od razu, ile daje.
`ENGINE_QUALITY=low|medium|high` i `ENGINE_RENDER_SCALE=0.5..1` wygrywają z grą.

**Skala rozdzielczości** to największa oszczędność: 67% boku to 45% pikseli do pocieniowania. Scena (G-Buffer, głębokość,
HDR, przezroczyste) ma rozmiar `sceneExtent()`, a GUI i obraz końcowy `extent()`, więc napisy zostają ostre. Przebieg końcowy
powiększa scenę filtrem liniowym i lekko ją wyostrza, nie wychodząc poza zakres czterech sąsiadów - bez jasnych obwódek
(`upscaledDisplayColor`, `post/tonemap.slang`). FXAA przesuwa wtedy punkt odczytu w stronę sąsiada zamiast mieszać dwa kolory.

Dodatki (niebo, mgła, ocean) czytają `Renderer::qualityPreset()` co klatkę, więc zmiana działa bez ich ponownego tworzenia.

---

## Profilowanie przebiegów (CPU i GPU)

`ENGINE_PROFILE=1` daje czasy CPU:

```text
[profil] klatka 16.4 ms | update 9.1 | gra 8.3 | render.cienie 2.0 |
         render.gbuffer 1.1 | render.deferred 2.3 | render.przezr. 0.4 |
         render.submit 0.2 | render.present 0.1
```

Czasy GPU (`vkCmdWriteTimestamp2`) włącza `ENGINE_GPU_PROFILE=1`; raport
`[profil GPU]` podaje średnie ms i liczbę próbek dla całej klatki oraz przebiegów
(cienie, G-Buffer, oświetlenie, kopia sceny, przezroczystość, nakładki).
`ENGINE_PROFILE=1` włącza oba pomiary naraz, a `Renderer::gpuProfile()` udostępnia
ostatnią zakończoną próbkę. Format raportu:
[Rozwiązywanie problemów](../6_praktyka/03_rozwiazywanie_problemow.md).

Porównanie "przed/po" bez ręcznego czytania logów - pomiar `ENGINE_BENCHMARK=<sekundy>` (`app/benchmark.h`):
rozgrzewka (`ENGINE_BENCHMARK_WARMUP`, domyślnie 3 s), potem zbieranie czasu każdej klatki i każdej nowej próbki
GPU, na końcu podsumowanie `[benchmark]` (średnia, mediana, 95. i 99. percentyl klatki, przebiegi GPU od
najdroższego), wiersze dopisane do CSV i wyjście z programu. Tryb sam wyłącza VSync i włącza pomiar GPU.

```bash
GAME08_MAP=demo.map GAME08_FOREST=3 GAME08_CAM=-110,290,-110,400,180,400 \
  ENGINE_BENCHMARK=8 ENGINE_BENCHMARK_LABEL=przed ./bin/08_game_example
# ... zmiana w kodzie, przebudowa ...
GAME08_MAP=demo.map ... ENGINE_BENCHMARK=8 ENGINE_BENCHMARK_LABEL=po ./bin/08_game_example
python3 tools/bench_compare.py przed po        # tabela miar i zmiana w ms i %
```

Rozrzut między uruchomieniami to ok. 0,05 ms na przebieg (niebo zmienia się z porą dnia i chmurami) - mniejsze
różnice warto potwierdzić drugim pomiarem.

Każda sekcja profilera GPU jest też etykietą Vulkan (`VK_EXT_debug_utils`, `render/backend/debug_utils.h`):
RenderDoc i Nsight pokazują przebiegi pod tymi samymi nazwami ("cienie", "G-Buffer", "oświetlenie",
"SkydomeRenderer.draw"...), a obrazy (G-Buffer, scena HDR, mapa cieni, tekstury), bufory siatek i potoki mają
nazwy widoczne w narzędziach i w komunikatach walidacji. Własny fragment: `vk::DebugLabel label(cmd, "nazwa");`,
nazwa obiektu: `VulkanImage::setName`, `VulkanBuffer::setName`, `vk::setObjectName`. Rozszerzenie jest włączane
zawsze, gdy jest dostępne; `ENGINE_DEBUG_LABELS=0` wyłącza etykiety.

Statystyki potoku (pipeline statistics queries, gdy karta ma `pipelineStatisticsQuery`): przy przebiegach w raporcie
`[profil GPU]` i w `[benchmark]` stoi `[px x11.83, trójk. 1664 tys.]` - ile razy shader pikseli liczył się na jeden
piksel ekranu (overdraw; dla cieni to teksele map cieni względem pikseli ekranu) i ile trójkątów przeszło przez
obcinanie. G-Buffer z `px x11` znaczy, że las rysuje się wiele razy w tym samym miejscu - zysk da sortowanie od
przodu albo test zasłonięcia, nie tańszy shader. Zapytania nie mogą się zagnieżdżać, więc sekcja "klatka" ich nie
ma; CSV benchmarku dostaje wiersze `px:<przebieg>` i `trojkaty:<przebieg>`. `ENGINE_GPU_STATS=0` wyłącza.

Zgrubne cieniowanie (VRS, `VK_KHR_fragment_shading_rate`, gdy karta je ma): potok zbudowany z
`GraphicsPipelineBuilder::coarseShading(2, 2)` liczy shader pikseli raz na blok 2 x 2, a test głębokości i krawędzie
trójkątów zostają w pełnej rozdzielczości. Używa go niebo w dzień (`SkydomeRenderer`, 0,57 -> 0,15 ms w 08_game);
nocą niebo wraca do pełnego potoku, bo gwiazdy w blokach 2 x 2 byłyby kwadratowe. Nie nadaje się do przebiegów,
które same porównują głębię w shaderze (chmury przed terenem, mgła) - ich krawędzie dostałyby schodki.
`ENGINE_VRS=0` - porównanie (wyłącza też niebo w połowie rozdzielczości na kartach bez VRS).

Panel debugowania w grze (`RenderDebugWindow`, F6 w 08_game, 03_flyaround i 15_lights_materials) pokazuje ten sam
raport na ekranie (czas klatki GPU, 12 najdroższych przebiegów z overdrawem i trójkątami) i ma ptaszki do przełączania
efektów (klastry, mapa klastrów, GTAO, IBL, SH, FXAA, bloom, VRS, cienie, siatka) - porównanie "z efektem / bez" bez
restartu. Otwarcie włącza pomiar GPU (`Renderer::enableGpuProfiling`, bez wpisów w logu).

Lista "Podgląd" w panelu (`Renderer::setDebugView`, `RenderDebugView` w `renderer.h`; od startu
`ENGINE_DEBUG_VIEW=<numer>`) pokazuje zamiast obrazu dane, z których renderer go liczy:

| Nr | Podgląd | Co widać |
|---|---|---|
| 1 | Albedo | kolor materiału bez światła (tekstura x kolor) |
| 2 | Normalne | normalna w świecie: x czerwień, y zieleń, z błękit (podłoga zielona) |
| 3 | Głębia | odległość od kamery: biało blisko, ciemno przy końcu zasięgu cieni; linie co podwojenie odległości |
| 4, 5 | Chropowatość, metaliczność | szarość = wartość 0..1 |
| 6 | AO | mapa AO materiału razy GTAO (dawne `ENGINE_AO_DEBUG`) |
| 7, 8 | Emisja, lakier | świecenie własne, siła warstwy lakieru |
| 9 | Samo światło | cała scena jasnoszara i matowa - tylko światła, cienie i otoczenie |
| 10 | Cień słońca | biel - oświetlone, czerń - w cieniu |
| 11 | Kaskady cieni | kaskada słońca: czerwona, zielona, niebieska, żółta; szara - poza zasięgiem cieni |
| 12 | Odbicia (IBL) | każda powierzchnia jak lustro - sama mapa otoczenia (dawne `ENGINE_IBL_DEBUG`) |
| 13 | Overdraw G-Buffera | ile razy shader G-Buffera policzył piksel: granat 1, błękit 2, zieleń 3, żółć 4, pomarańcz 6, czerwień 8, biel 12+; obiekty forward (szkło, meszek) czarne |
| 14 | Mapy cieni | kaskady słońca (ramki w barwach podglądu 11) i atlas 2 x 2 świateł lokalnych; jasno - blisko światła, kontrast dobrany do pola |
| 15 | Mapa jasności HDR | ile razy piksel jest jaśniejszy od bieli (dawne `ENGINE_HDR_DEBUG`) |

Overdraw: w tym trybie `packGBuffer` wpisuje 1 do celu normalnej, a potoki piszące G-Buffer (zwykłe siatki w rendererze
i materiały terenu w `MaterialCompiler`) są przebudowane z mieszaniem dodającym na tym celu (`independentBlend`) -
po przebiegu cel trzyma liczbę fragmentów, które przeszły test głębokości (early-Z zostaje - shader nie pisze do
pamięci). Dlatego zmiana idzie przez `Engine::setRenderDebugView`, nie wprost do renderera. Mapy cieni rysuje
przebieg końcowy (`shadowMapPreview` w `post/tonemap.slang`, mapa podpięta z samplerem bez porównania).

Widoki 1-12 liczy `shadeSurface` (`surfaceDebugColor` w `shared/lighting/surface_debug.slang`) - ten sam kod dla G-Buffera
w deferred i dla obiektów forward (szkło, woda), bez mgły (`applyAtmosphere`, `fog_composite`). Wartości trafiają na
ekran bez tonemapowania, ekspozycji, bloomu i FXAA; szarości są podniesione do potęgi 2,2, żeby jasność na ekranie
sRGB odpowiadała liczbie (chropowatość 0,5 = szarość 50%). Numer w UBO: `debugView` (`globals.slang`).

Gdy klatka jest wolna, patrz najpierw na `render.cienie` i `render.deferred`
(liczba świateł, rozmiar G-Buffera, rozdzielczość cieni), potem na `update`.

---

## Koszt na słabszej karcie (Intel UHD Gen9)

Pomiary na zintegrowanym układzie pokazały kilka rzeczy, których na dużej karcie nie widać:

* **Szerokość wykonania shadera.** Intel kompiluje shader pikseli dla 8 albo 16 pikseli naraz. Gdy brakuje rejestrów,
  zostaje przy 8 (ten sam kod liczył się wtedy ok. 1/3 dłużej), a najgorsze shadery zrzucają rejestry do pamięci. Pomaga usunięcie kodu rzadkich trybów
  (`shared/frame/shader_variant.slang`: stałe specjalizacji, `GraphicsPipelineBuilder::fragmentConstant`) - zwykły `if` od UBO
  zostawia ten kod w rejestrach. Potok pełny jest wybierany tylko dla podglądów F6, RT i trybu bez świateł
  (`rareLightingActive`), osobno w deferred i w potokach materiałów (szkło). Drugi wariant materiału powstaje w tle zaraz po
  pierwszym (`MaterialCompiler::getOrCreatePipeline`) - inaczej pierwsze włączenie podglądu zatrzymywało obraz na sekundy. Podgląd kompilacji:
  `INTEL_DEBUG=fs,cs MESA_SHADER_CACHE_DISABLE=true ENGINE_PIPELINE_CACHE=0`.
* **Kolejność obliczeń.** O rejestrach decyduje to, ile liczb żyje naraz w najgorszym miejscu, więc oświetlenie i woda są
  ułożone tak: najpierw cienie (`shadowsForLighting` w `sun_shadow.slang` - filtr mapy cieni jest najbardziej pamięciożerny,
  a potrzebuje samego położenia i normalnej), potem materiał, a każdy policzony składnik światła trafia od razu do jednej sumy.
  Cztery cienie lamp jadą przez pętlę spakowane w jednym `uint` (`shadowOfLamp`). Pętla po miejscach atlasu ma `[loop]` -
  sterownik sam ją rozwijał, w cztery kopie filtra. Odczyt `float4` z tekstury albo bufora zajmuje komplet rejestrów, dopóki żyje
  choć jedna jego składowa, więc `unpackDirectLight` czyta pola światła dopiero wtedy, gdy są potrzebne.
  Tak samo rozwinięte cztery próbki nieba na gładkiej tafli (`skyReflection`) trzymały cztery odczyty naraz - też `[loop]`.
  Wartość potrzebną przed drogim fragmentem i po nim czasem lepiej policzyć dwa razy (`backgroundUV` w `ocean.slang`).
  Sprawdzenie: `INTEL_SIMD_DEBUG=fs16` obok `INTEL_DEBUG=fs` - w logu ma być `SIMD16 ... 0:0 spills:fills`.
* **Co nie pomogło.** Test stożka reflektora przed czytaniem jego mapy cieni: mapa i tak obejmuje tylko kwadrat opisany na
  stożku, a punkty poza nią nie robią żadnej próbki. 4 próbki zamiast 9 w cieniach lamp: różnica poniżej szumu pomiaru
  (15_lights_materials, 07_shadows, 16_sky_ocean nocą), a półcienie są gorsze.
* **Tekstury zastępcze 1x1.** Pierwsze cztery numery bindless to biała, płaska normalna, ORM i czarna; `sampleOrSolid`
  (`shared/frame/bindless.slang`) zwraca ich wartość bez odczytu.
* **Praca tylko tam, gdzie ją widać.** `IRenderFeature::beforeLighting` woła dodatki po G-Bufferze, a
  `Renderer::bindGBufferDepth` daje im jego głębokość: niebo liczy się w połowie rozdzielczości i tylko w pustych
  pikselach (karta bez VRS; tarcza słońca i gwiazdy zawsze w pełnej - `fragmentUpscale`, a alfa małego obrazu mówi, ile ich
  światła przepuszczają chmury), a mgła wolumetryczna do najdalszego widocznego punktu.
  `Renderer::visibleSceneBounds` (w shaderach `sceneMin*`/`sceneMax*`) to pudełko obiektów w kadrze: chmury przed terenem nie
  są rysowane, gdy wszystko leży pod nimi, a promień odbicia w wodzie kończy się na granicy sceny. Przezroczystych obiektów
  w pudełku nie ma - nie zapisują głębokości, więc te efekty i tak ich nie widzą. Koszt: 0,11 ms przy lesie na całym terenie.
* **Gather a sampler.** `Gather` nie filtruje, ale przy samplerze LINEAR Vulkan i tak wymaga od formatu obsługi filtrowania
  liniowego (dla 32-bitowych nie każda karta ją ma). GTAO i kafle głębokości biorą więc sampler NEAREST, a `bindGBufferDepth`,
  czytany wspólnym samplerem liniowym, najpierw pyta kartę i bez obsługi zwraca `kNoGBufferDepth`.
* **Pamięć zamiast rachunków.** GTAO z o połowę mniejszą liczbą instrukcji liczyło się tak samo długo - dopiero mała
  jednokanałowa kopia głębokości (`mainHalfDepth`) dała 2,2 -> 1,7 ms.
* **Zegar karty.** Układ zmienia zegar w trakcie pomiaru (tu 730-1150 MHz) - czasy porównywać po przeliczeniu na ten sam
  zegar (`/sys/class/drm/card*/gt/gt0/rps_act_freq_mhz`).

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| trzy gotowe poziomy | kilkanaście suwaków | gracz nie musi wiedzieć, czym jest GTAO; mieszankę można nadal ustawić w kodzie (`setQualityPreset`) |
| skala rozdzielczości jako główna dźwignia | wyłączanie efektów po kolei | skraca wszystkie przebiegi pikselowe naraz, a GUI zostaje ostre |
| wybór poziomu wg karty | krótki test wydajności na starcie | rodzaj karty i ilość pamięci znane są od razu; test wydłużałby start i mógłby dać inny wynik za każdym razem |
| zapytania o czas w każdej sekcji | zewnętrzny profiler | wynik jest w logu i w grze; RenderDoc i Nsight nadal widzą te same nazwy sekcji |
| preset czytany co klatkę | kopia w każdym efekcie | zmiana poziomu działa od razu i nie ma dwóch źródeł prawdy |

## Zobacz sam

1. `ENGINE_BENCHMARK=8` na `ENGINE_QUALITY=low`, `medium` i `high` z trzema etykietami, potem `python3 tools/bench_compare.py`.
   Które przebiegi skróciły się proporcjonalnie do liczby pikseli, a które wcale?
2. Podgląd 13 (overdraw) w lesie: gdzie jest biało? Porównaj z `px x` przy G-Bufferze.
3. Zmierz to samo z `ENGINE_VALIDATION=1` i bez. Dlaczego z walidacją nie wolno mierzyć?

---

← [Tekstury](13_tekstury.md) · [Spis treści](../README.md) · [Teren: quadtree, LOD, zszywanie, splatting](../3_swiat/01_teren.md) →
