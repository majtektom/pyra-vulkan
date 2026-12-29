# Ocean: fale FFT, odbicia i widok spod wody

Pliki: `engine/object/ocean_renderer.*`, `ocean_waves.*`, `ocean_spectrum.*`, `engine/shaders/ocean/`.

## W skrócie

Morze to suma tysięcy fal. Ich wysokości wynikają z wiatru, a odwrotna transformata Fouriera (FFT) sumuje je wszystkie w ułamku milisekundy. Resztę wyglądu wody dają odbicie nieba i brzegu, załamanie dna,
odblask słońca i piana.

## Pomysł: dlaczego FFT

Jedna fala to `h(x, t) = a * cos(k·x - ωt)`, gdzie `k` wskazuje kierunek i gęstość grzbietów. Prawdziwe morze potrzebuje ich dziesiątek tysięcy. Sumowanie wprost w siatce 256 x 256 kosztuje

```
65 536 punktów * 65 536 fal ≈ 4,3 miliarda działań
FFT:  N² * log₂(N²) = 65 536 * 16 ≈ 1 milion działań
```

FFT wykorzystuje to, że fale mają długości „pasujące” do łaty (jej bok to całkowita liczba okresów), więc wspólne części sum liczą się raz. Skutek uboczny: łata się powtarza. Dlatego są trzy, o różnych
rozmiarach i obrotach - powtórzenia nie wypadają w tych samych miejscach.

Dwie własności prawdziwej wody dostajemy ze wzorów za darmo:

* **dyspersja** `ω = √(g·k)`: długie fale biegną szybciej od krótkich, więc grzbiety się wyprzedzają,
* **ostre grzbiety**: punkty tafli przesuwają się też w poziomie, w stronę grzbietu.

---

Tafla wody z falami, odbiciami i załamaniem, rysowana wokół kamery (fale do ok. 8 km, dalej płaski pas do horyzontu). Wymaga
kopii koloru sceny (`needsSceneColor() == true`).

```cpp
auto ocean = std::make_shared<OceanRenderer>();
OceanConfig cfg;
cfg.enabled = true;
cfg.waterLevel = 30.0f;
cfg.wind = {.speed = 10.0f, .directionDegrees = 37.0f, .fetchKm = 100.0f};  // z wiatru wynika całe morze
cfg.waveHeightScale = 1.0f; // mnożnik wysokości względem prawdziwego morza (skala świata gry)
cfg.peakEnhancement = 3.3f; // gamma JONSWAP: 1 - fale wymieszane, 7 - bardzo regularna długa fala
cfg.waveSpeed = 1.0f;       // 1 = prędkość fal na głębokiej wodzie
cfg.breakingFoam = 0.5f;    // piana na łamiących się grzbietach przy wietrze 12 m/s: 0 - tylko przy brzegu
cfg.waterClarity = 1.0f;    // przejrzystość wody: 0,3 - mętna, 1 - typowa, 3 - tropikalna laguna

ocean->configure(cfg, shaderPath("ocean"), "ocean");
ocean->setEnabled(true);
engine.getRenderer()->addFeature(ocean);

// co klatkę:
ocean->setTime(czasGry);
// w dowolnej chwili - zmiana pogody (morze dochodzi do nowego wiatru płynnie, w kilka sekund):
ocean->setWind({.speed = 20.0f, .directionDegrees = 90.0f, .fetchKm = 200.0f});
```

Wszystkie ustawienia naraz w trakcie gry: `ocean->setConfig(cfg)` (można co klatkę; bieżące - `config()`), odbicia
terenu: `setReflectionsEnabled`. Najwygodniej dobrać je suwakami w przykładzie `16_sky_ocean` - przycisk "JSON mapy do
logu" wypisuje gotową sekcję `ocean` do pliku mapy.

**Sterowanie wiatrem.** Trzy liczby: prędkość [m/s], kierunek (dokąd wieje: 0 = +X, 90 = +Z) i rozbieg - droga wiatru
nad wodą [km]. Mały rozbieg (jezioro, zatoka) daje krótkie, niskie fale nawet przy silnym wietrze:

| Wiatr | Rozbieg | Długość fali szczytowej | Wysokość znacząca |
|---|---|---|---|
| 5 m/s | 20 km | 13 m | 0,4 m |
| 10 m/s | 100 km | 61 m | 1,6 m |
| 20 m/s | 200 km | 153 m | 4,6 m |

Mapa JSON: `windSpeed`, `windDirection`, `windFetch`, `waveHeightScale`, `peakEnhancement`, `waveSpeed`, `breakingFoam`,
`waterClarity`.
`ENGINE_OCEAN_WIND=prędkość[,kierunek[,rozbieg]]` wygrywa z grą. Na żywo: `16_sky_ocean` (suwaki), `06_terrain` (strzałki i `N`/`M`).

Jak to działa (`object/ocean_renderer.cpp`, `object/ocean_waves.cpp`, shadery `ocean/ocean.slang`,
`ocean/ocean_fft.slang`, `ocean/ocean_mips.slang`). Klatka ma trzy kroki:

| Krok | Gdzie | Co robi |
|---|---|---|
| fale | `preRender` (compute) | widmo -> odwrotna FFT -> mapy przesunięcia i nachylenia + mipmapy |
| odbicia | `afterSceneCopy` (połowa rozdzielczości) | promień po obrazie sceny (SSR), przy odbiciach RT także w BVH, do własnego obrazu |
| tafla | `render` (po przezroczystych) | załamanie, kolor toni, odbicia, odblask słońca, piana |

Gdy wody nie widać (za wzgórzem, za plecami), pierwsze dwa kroki odpadają. Mówi o tym sama karta: wokół rysowania tafli jest
zapytanie o widoczność (occlusion query), a jego wynik znamy po 3 klatkach. Tafla rysuje się więc zawsze - inaczej nie byłoby
wiadomo, kiedy znowu ją widać - ale niewidoczna idzie rzadszą siatką, bo zapytaniu wystarcza jej kształt.

* **Fale FFT (metoda Tessendorfa).** Morze to suma tysięcy fal z widma JONSWAP (wzór z pomiarów na
  Morzu Północnym: fala szczytowa i wysokość wynikają z wiatru i rozbiegu, a `gamma` wyostrza szczyt - fale są
  bardziej regularne), każda z losową amplitudą i fazą. Kierunki rozkłada `cos^2s` (Hasselmann): długie fale idą
  prawie równo z wiatrem, krótkie rozchodzą się na boki. Liczy to `buildOceanSpectrum` (`object/ocean_spectrum.cpp`,
  CPU, bez Vulkana - test `ocean_spectrum_tests`). Co klatkę każda fala obraca
  fazę z prędkością `omega = sqrt(g k)`, a odwrotna FFT (radix-4 w pamięci współdzielonej grupy: najpierw wiersze,
  potem kolumny) liczy sumę wszystkich fal naraz w 256 x 256 punktach łaty. Są 3 łaty ("kaskady") - 8 fal
  szczytowych, 1/12 i 1/48 tego - długie, średnie i krótkie fale (do kilku cm). Każda łata jest obrócona o inny kąt
  (17, 47 i 77 stopni - `kCascadeRotationDegrees` i te same kąty w `kCascadeAxis` shadera): ułożone równo z osiami
  świata powtarzałyby się wspólnymi rzędami i w blasku niskiego słońca widać byłoby pionowe pasy. Wynik: obraz przesunięcia (x, wysokość, z, piana) i nachylenia każdej kaskady, z mipmapami.
  Przesunięcie poziome (`-lambda D`) zbiera punkty tafli w grzbiety - ostre grzbiety i płaskie doliny;
  `lambda` (choppiness) to 1, a przy bardzo stromych falach mniej (typowe ściśnięcie tafli najwyżej ok. 30%).
  Średnia i mała kaskada mają minimalne nachylenie (0,1 i 0,2 przy 10 m/s, rośnie z wiatrem - Cox i Munk) - inaczej długa, łagodna fala dawała taflę jak lustro. Animacja powtarza się co 1200 s (pulsacje zaokrąglone),
  więc czas w shaderze nie rośnie bez końca. Koszt na RTX 3060 Ti: ok. 0,1-0,25 ms (FFT + mipmapy w compute); nieruchoma tafla (wiatr 0, pauza) nie liczy się wcale.
* **Zmiana wiatru w trakcie gry.** `OceanWaves::followWind` przesuwa bieżący wiatr w stronę zadanego (stała czasowa
  4 s) i liczy nowe widmo w tle (`std::async`, ok. 12-16 ms poza wątkiem gry). Losowe fazy fal są stałe, więc fale
  rosną i skręcają, a nie są losowane od nowa. Rozmiary łat zostają, dopóki fala szczytowa się w nich mieści
  (`cascadesFit`); przy bardzo dużej zmianie (cisza -> sztorm) są dobierane od nowa - widać wtedy jeden skok.
* **Cisza.** Przy wietrze 0 tafla jest zupełnie gładka, a fale pojawiają się stopniowo do 2 m/s (`calmFactor` - wzory JONSWAP
  same dałyby drobne fale przy każdym wietrze). Gładka woda to lustro, a mapa otoczenia ma na to za mało pikseli: promień
  odbicia, który nie trafił w teren, bierze niebo z obrazu ekranu (`reflectedScreenSky`), poza ekranem zostaje
  wygładzona mapa. Na falach ta ścieżka się wyłącza (`mirror` z typowego nachylenia fal).
* **Siatka wokół kamery.** 9 zagnieżdżonych poziomów (`appendOceanGrid`): pierwszy ma komórki 0,5 m i sięga 32 m od
  kamery, każdy następny jest dwa razy większy i ma dwa razy większe komórki (ostatni: 128 m, zasięg 8 km).
  Węzły każdego poziomu stoją zawsze w tych samych punktach świata - wielokrotnościach jego komórki (`gridPoint`
  w shaderze). Gdyby siatka po prostu jechała z kamerą, jej dalekie węzły czytałyby fale co klatkę w innych
  punktach i cała tafla drżałaby w ruchu. Ku brzegowi poziomu nieparzyste węzły zsuwają się płynnie do parzystych,
  aż zostanie kratka następnego poziomu - przejścia nie widać i nie ma szczelin. Wysoko nad wodą (kamera RTS) cała
  siatka rośnie skokami x2 (komórka pod kamerą >= 0,004 x wysokość), żeby nie rysować trójkątów mniejszych od piksela.
  Shader wierzchołków czyta mapy przesunięcia z mipmapy, na której teksel ma ok. 2 komórki - krótszej fali siatka
  nie odda (byłyby kanciaste "diamenty"); resztę daje normalna w pikselu.
  Tafla czyta głębokość sceny, więc sama jej nie zapisuje - o tym, która fala zasłania którą, decyduje kolejność
  rysowania. Trójkąty leżą w buforze indeksów pierścieniami od najdalszego do kamery (algorytm malarza); rysowane
  rzędami dawałyby "ząbki" na grzbietach, gdzie dalsza fala przebija przez bliższą.
* **Normalna** z nachyleń wszystkich kaskad (`sampleWaves`; krótsze kaskady przyciszone - "małe fale na fali"),
  nachylenie po przesunięciu `dY/dX = dY/dx / (1 - ściśnięcie)`. Mipmapy i filtr anizotropowy same uśredniają fale
  mniejsze od piksela, a woda w oddali robi się "chropowata" (szerszy odblask). Anizotropia jest ograniczona
  (`waveFootprint`: nachylenie 4x, wysokość i piana 2x): pełne 16x przy 6 odczytach na piksel było ponad połową
  kosztu tafli, a różnicy nie widać nawet przy kamerze tuż nad wodą (gładka tafla: 0,67 -> 0,41 ms).
* **Grubość wody** z głębokości sceny za taflą: płycizna jest prawie przezroczysta (turkusowa), dno głębsze niż
  ok. 15 m znika w kolorze toni. Gdzie wody prawie nie ma (grzbiet fali nad piaskiem), tafla płynnie przechodzi
  w samą scenę.
* **Światło**: słońce = pierwsze światło kierunkowe (`sceneLights[0]`, z cieniem z kaskad) - odblask GGX na falach;
  kolor toni oświetla słońce i światło nieba (`ambientLight`), więc nocą woda ciemnieje.
* **Lampy** (`addLocalLightsOnWater`): światła lokalne z klastra piksela, z zasięgiem, stożkiem i cieniem jak dla reszty
  sceny. Dają odblask na falach (ten sam wzór co słońce - ścieżka światła od reflektora), rozświetlają toń i pianę.
* **Szerokość odblasku słońca** rośnie z wiatrem: CPU podaje typowe nachylenie fal (`slopeDeviation`), a nachylenia,
  których nie widać w normalnej piksela (z daleka prawie wszystkie), trafiają do chropowatości GGX. Nachylenie ma górną
  granicę (`kMaxGlintSlope`) - inaczej przy ogromnych falach odblask rozmyłby się do zera. Spokojna woda ma
  wąską, jasną ścieżkę, wzburzona szeroką i rozsypaną. Uwaga: skydome rysuje tylko tarczę słońca - bez światła
  kierunkowego w scenie odblasku nie ma. Dodają je `addSkySun` i (co klatkę) `updateSkySun` (`object/sky_sun.h`).
* **Iskry** blisko kamery: normalna odblasku jest prawie pełna, chropowatość mała, a do tego dochodzą zmarszczki krótsze niż
  fale z FFT (`sparkleSlope` - najdrobniejsza kaskada w pomniejszeniu). Używa ich tylko odblask, nie odbicie nieba.
  Dalej, gdzie iskra byłaby mniejsza od piksela, zostaje gładka ścieżka światła.
* **Normalna odbić** jest spłaszczona w stronę pionu (45%) - przy stromych falach pełna normalna rozrzuca odbicia
  (białe pasy, iskry, odbicie brzegu jako szum); kształt fal dalej widać w załamaniu i geometrii. Promień SSR
  idzie z normalnej spłaszczonej jeszcze raz - brzeg odbija się wtedy jednym pasem, a nie kolorowymi plamkami.
* **Odbicie sceny (SSR) w połowie rozdzielczości**: osobny przebieg (`IRenderFeature::afterSceneCopy` - po
  oświetleniu i kopii sceny, przed przezroczystymi) rysuje rzadszą siatkę (komórki 2 x większe) do obrazu
  RGBA16F 1/2 x 1/2 z własną głębokością: kolor odbicia x pewność trafienia i pewność (`reflectionMain`). Promień
  liczy się tylko przy płaskim spojrzeniu (Fresnel powyżej ok. 3,5% - z góry woda odbija 2%); stromo w dół
  shader wychodzi przed odczytem map fal. Tafla czyta ten obraz (`push.displacementIndex.w`), a gdzie pewność
  < 1 - niebo z mapy otoczenia (IBL) z ograniczoną jasnością (tarczę słońca daje odblask GGX). `ENGINE_OCEAN_SSR=0`
  wyłącza SSR (samo niebo). Jasność odbitych lamp jest przycięta (`limitedSky`), bo odblask lampy
  na wodzie liczy osobno `addLocalLightsOnWater`. Promień ma 40 rosnących kroków i sięga ok. 4,6 km - odbijają się też dalekie góry.
* **Odbicia RT w wodzie** (`Renderer::setRayTracedReflections`, `ENGINE_RT_REFLECTIONS=1`): SSR zna tylko to, co widać na
  ekranie, więc przy krawędziach kadru odbicie gaśnie, a góry za kadrem nie odbijają się wcale. Oceanu nie ma w G-Bufferze,
  dlatego zwykły przebieg odbić RT go nie obejmuje - promień w BVH śle sam shader pikseli przebiegu odbić
  (`reflectionRtMain`), tylko tam, gdzie SSR nie ma pewnego trafienia. Trafienie cieniuje `traceRadiance`
  (`rt/rt_radiance_common.slang`, wspólne z `rt_reflect.slang`). Teren w BVH to rzadsza siatka niż na ekranie, więc
  prawdziwe przecięcie znajduje `terrainCrossing` krokami po mapie wysokości - bez tego w stokach były dziury.
  Potok ma własny układ z BVH w secie 1 (`Renderer::rayTracingSceneSetLayout`, `bindRayTracingScene`).
* **Piana** na grzbietach, gdzie tafla się ściska (wyznacznik pochodnych przesunięcia `J`, liczony w FFT; piana
  zanika ok. 1,5 s). Próg ściśnięcia liczy CPU w odchyleniach tego morza (`crestFoamThreshold`) z `breakingFoam`
  (0..1; w mapie JSON domyślnie 0 - piana tylko przy brzegu) i wiatru: poniżej 3 m/s grzyw nie ma, w sztormie jest
  ich najwięcej. Od ok. 15 m/s dochodzą długie smugi piany wzdłuż wiatru (`windStreaks`) - po nich poznaje się sztorm.
  Trzecia piana leży przy brzegu: zwarta na krawędzi wody, dalej coraz rzadsza, do głębokości 2 m (`kShoreFoamDepth`), z pasami
  przyboju biegnącymi ku płyciźnie. Grzywy, smugi i brzeg dają tylko **pokrycie** (0..1), a wspólny wzór robi z niego `foamLace`:
  dwie warstwy szumu komórkowego (`worley2`) płynące z różną prędkością tworzą sieć nitek z dziurami, próg `smoothstep`
  spada z pokryciem (rzadka piana to nitki, gęsta - biel z dziurkami), a drobny szum dodaje pęcherzyki. Położenie jest
  wygięte szumem, bo bez tego widać równy "plaster miodu". Każda warstwa przechodzi w średnią, gdy jej oczka zbliżają się
  do rozmiaru piksela - inaczej piana migocze w ruchu. Wzór liczy się tylko tam, gdzie piana jest.

Koszt GPU (RTX 3060 Ti, 1440 x 900, pełny zegar karty): Osadnicy, kamera 700 m - fale 0,11 ms + odbicia 0,06 ms + tafla
0,27 ms = ok. 0,45 ms; 16_sky_ocean - fale 0,11 ms + odbicia ok. 0,2-0,25 ms + tafla 0,35-0,5 ms = ok. 0,7-0,8 ms.
Mierzyć przez `ENGINE_BENCHMARK`: w zwykłej grze limit FPS usypia kartę (zegar spada z ok. 1900 do 500-1000 MHz)
i te same obliczenia wychodzą 2-3 razy dłuższe.
Sekcje profilu GPU: `OceanRenderer.pre`,
`po kopii sceny (odbicia wody)`, `OceanRenderer.draw`.

Ocean jest rysowany po deferred, więc widzi już oświetloną scenę. Kopia koloru
jest wykonywana tylko, gdy ocean jest aktywny.

**Kamera pod wodą** (`OceanRenderer::cameraUnderwater` - kamera niżej niż tafla w tym miejscu, razem z falami; w grzbiecie
wysokiej fali bywa to wiele metrów nad `waterLevel`). Wysokość fali zna tylko GPU, więc po policzeniu map jeden wątek
compute (`ocean_probe.slang`) zapisuje ją dla położenia kamery do małego bufora, a CPU czyta wynik sprzed 3 klatek
i przedłuża go do teraz według ostatniej zmiany (`OceanWaves::surfaceHeight`, średni błąd ok. 2 cm przy falach 25 m). Siatka tafli jest rysowana z odrzucaniem tylnych ścian, więc spod wody zwykły potok jej
nie pokaże - `render` wybiera wtedy osobną ścieżkę (`renderUnderwater`):

| Krok | Shader (`ocean.slang`) | Co robi |
|---|---|---|
| mgła wody 1 | `underwaterAbsorbMain` | cały ekran, mieszanie `cel x kolor źródła`: obraz x przepuszczalność `exp(-pochłanianie x droga)` - każdy kanał osobno (czerwień ginie najszybciej) |
| mgła wody 2 | `underwaterScatterMain` | cały ekran, mieszanie dodające: + światło rozproszone w toni (jaśniejsze w górę, ciemniejsze w dół, słabnie z głębokością kamery) |
| tafla od spodu | `underwaterMain` | potok bez odrzucania ścian; okno Snella (do ok. 49 stopni od pionu widać kopię sceny nad wodą), dalej całkowite wewnętrzne odbicie toni |

Mgła potrzebuje dwóch przebiegów, bo zwykłe mieszanie alfa ma jedną przepuszczalność na trzy kanały. Droga światła =
odległość od kamery + 0,35 głębokości punktu (`kDepthLightPath`: światło z góry słabnie z głębokością wolniej niż
obraz, bo rozproszone dalej idzie w dół); pochłanianie i barwa toni są wspólne z widokiem z góry (`waterTransmittance`),
a `waterClarity` dzieli pochłanianie - widać dalej i światło dociera głębiej. Przebieg odbić SSR wtedy odpada, a ocean zgłasza `Renderer::setCameraUnderwater` -
mgła wolumetryczna i chmury przed terenem (`SkydomeClouds`) się nie rysują (dodałyby mgłę powietrza na drogę przez
wodę). Koszt (06_terrain): ok. 0,1 ms zamiast ok. 0,35 ms nad wodą. Ograniczenie: kamera przecinająca taflę
widzi cały ekran z jednej strony - nie ma obrazu w połowie nad, w połowie pod wodą.

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| FFT | suma kilku-kilkunastu gotowych fal | regularny, powtarzalny wzór; każda dodatkowa fala kosztuje w każdym wierzchołku |
| JONSWAP | prostsze widma dla morza w pełni rozwiniętego | rozbieg odróżnia zatokę od oceanu, a gamma reguluje regularność fal |
| 3 kaskady 256² | jedna 1024² | tyle samo szczegółów przy 1/5 punktów i bez widocznego powtarzania |
| własna siatka zagnieżdżona | siatka w przestrzeni ekranu | nie drży przy obrocie kamery |
| odbicia SSR w połowie rozdzielczości | druga scena odbita w lustrze (planar) | planar rysuje cały świat drugi raz; ceną SSR jest brak odbić tego, co poza ekranem (uzupełnia je RT) |
| piana z wyznacznika przesunięcia | tekstura piany na szczytach | biel pojawia się dokładnie tam, gdzie tafla się zawija, i zostaje za falą |

Odblask słońca i ostrość odbić dobierano na oko, porównując zrzuty. Uśrednianie odbić zmniejszało migotanie w ruchu, ale obraz tracił ostrość, więc go nie ma.

## Zobacz sam

`./bin/16_sky_ocean_example` ma suwaki do wszystkiego, co opisano wyżej:

1. Ustaw rozbieg 5 km i 500 km przy tym samym wietrze. Co zmieniło się w długości fal?
2. Wiatr 0: dlaczego tafla musi wtedy czytać niebo z ekranu, a nie z mapy otoczenia?
3. `ENGINE_WIREFRAME=1`: znajdź granice poziomów siatki i sprawdź, czy węzły stoją w miejscu, gdy lecisz do przodu.
4. `ENGINE_OCEAN_SSR=0`: co znika z odbicia, a co zostaje?

Literatura: J. Tessendorf, *Simulating Ocean Water* (2001); K. Hasselmann i in., *JONSWAP* (1973); C. Cox, W. Munk, *Measurement of the Roughness of the Sea Surface* (1954).

---

← [Niebo: atmosfera, chmury, gwiazdy i skybox](05_niebo.md) · [Spis treści](../README.md) · [Mgła: odległościowa, wolumetryczna i mgła wojny](07_mgly.md) →
