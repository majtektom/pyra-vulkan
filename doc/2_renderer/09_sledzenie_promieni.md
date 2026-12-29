# Śledzenie promieni: cienie, oświetlenie i odbicia

## W skrócie

Rasteryzacja wie tylko, co widać na ekranie i w mapach cieni. Promień może zapytać o cokolwiek: „czy to światło jest zasłonięte?”, „co widać w tej posadzce?”,
„jakiego koloru jest ściana obok?”. Karta z obsługą `VK_KHR_ray_query` odpowiada na takie pytania z normalnego shadera. Każdy z trzech efektów włącza się osobno,
a bez obsługi RT gra działa na mapach cieni, GTAO i mapie nieba.

## Problem

Promieni jest zawsze za mało: na jeden piksel stać nas na jeden, a gładki półcień czy światło odbite to średnia z setek. Całe RT w grach to sztuka **odszumiania** -
jak z jednego promienia na piksel zrobić obraz bez ziarna i bez smużenia.

| Efekt | Zastępuje | Jak usuwa szum |
|---|---|---|
| cienie | mapy cieni w deferred | wzór próbek 4 x 4 + okno sąsiadów; bez historii |
| oświetlenie (jedno odbicie) | światło otoczenia i GTAO | średnia z 32 klatek + rozmycie à-trous |
| odbicia | mapę nieba w odbiciach | krótka historia przycięta do sąsiadów + rozmycie zależne od chropowatości |

## Jak działa: szczegóły i pomiary

Karta z `VK_KHR_ray_query` + `VK_KHR_acceleration_structure` (i `shaderInt64`) może liczyć część
oświetlenia promieniami. Przełączniki: panel F6 (listy "Oświetlenie" i "Cienie"),
`Renderer::setRayTracedLighting` / `setRayTracedShadows`, od startu `ENGINE_RT_GI=1`, `ENGINE_RT_SHADOWS=1`;
`ENGINE_RAYTRACING=0` wyłącza RT całkiem. `Renderer::rayTracingSupported()` mówi, czy karta to umie.

**Ray query** to zapytanie "co leży na drodze promienia" zadane z dowolnego shadera (tu compute), bez osobnego
potoku RT z tablicą shaderów. Pyta strukturę przyspieszającą sceny:

* **BLAS** (bottom level) - drzewo BVH trójkątów jednej siatki, budowane raz na siatkę (klucz: bufory
  wierzchołków i indeksów + liczba indeksów). Bufor wycofany przez `MeshManager` (nadpisanie, `updateMesh`,
  usunięcie) kasuje swoje BLAS (`forgetRayTracingBuffer`) - siatki animowane na CPU (MD2) dostają nowy BLAS.
* **Postać z kośćmi** - bufor siatki ma pozę spoczynkową, więc compute `rt/rt_skin.slang` liczy wierzchołki w bieżącej
  pozie (ten sam wzór co `gbuffer_skinned.slang`) do bufora na klatkę w locie, a BLAS jest co klatkę tylko
  dopasowywany (refit, `ALLOW_UPDATE`); co 30 dopasowań budowany od nowa.
  100 postaci w 08_game: 2,56 ms (budowa co klatkę) -> 0,72 ms.
* **TLAS** (top level) - lista obiektów klatki: BLAS + macierz + numer opisu obiektu (`RtInstanceData`: adresy
  wierzchołków i indeksów, rekord materiału, flagi). Paczki z OSOBNEJ listy `RenderScene::gatherRayTracingPackets`
  (ekstrakcja zbiera ją, gdy `Renderer::rayTracingSceneNeeded()`): cała geometria nieprzezroczysta - także obiekty
  z `castShadows = false` i przy wyłączonych cieniach (wcześniej BVH powstawało z listy cieni, więc klawisz K w 07
  zostawiał pusty TLAS, a obiekty bez cienia były dla promieni niewidzialne). Przezroczyste - tylko rzucające cień;
  zatrzymują promień z szansą równą swojej alfie (przezroczystość stochastyczna, flaga 4 w `RtInstanceData`,
  `rtAlphaThreshold` w `rt_common.slang`): cienie RT mają próg różny w każdym pikselu okna 4 x 4 (półcień miękkich
  cieni uśrednia go do cienia o sile ~alfa), oświetlenie i odbicia - losowy co klatkę (średnia w czasie). Wcześniej
  szkło o alfie >= 0,5 było dla promieni pełną bryłą (czarny cień, nieprzezroczyste w odbiciu).
  TLAS buduje się od nowa tylko po zmianie listy obiektów albo po budowie / dopasowaniu jakiegoś BLAS
  (`RayTracer::TlasContent`) - w nieruchomej scenie zostaje poprzedni (0,10 -> 0 ms); wystarczy jeden ruchomy obiekt,
  żeby wrócił pełny koszt.
  Poza kadrem do BVH trafiają komórki bliżej kamery niż zasięg cieni słońca (`ShadowCullVolumes::rayTracingReach`,
  `ENGINE_RT_REACH=<j>`) ORAZ wszystkie komórki, które i tak są odwiedzane dla cieni (ich paczki idą na obie listy) -
  `ENGINE_RT_REACH` ogranicza więc tylko geometrię spoza obszaru cieni. Zasięg liczy `updateUniformBuffer` po
  ekstrakcji, więc pierwsza klatka po włączeniu RT bierze go z poprzedniej (jednorazowo za mało obiektów).
  Koszt osobnej listy (08_game, las, widok pomiarowy): TLAS 3786 -> 5417 obiektów (ok. 840 to obiekty bez cienia
  w kadrze - drobna roślinność, ok. 790 komórki poza kadrem w zasięgu), budowa BVH +0,012 ms, oświetlenie RT
  +0,06 ms (mediana z 3 przebiegów); w 07 różnica w granicach szumu. Dalsze tło nie odbija się i nie zasłania. Poza BVH: cząsteczki i sprite'y (bufor instancji
  siatki - kwadraty zwrócone do kamery). Test regresji: `render_scene_tests`, 07 `SHADOWS_OFF=1` (licznik
  "RT obiekty" w `ENGINE_PROFILE=1`).

Pliki: całe RT to osobna klasa `RayTracer` (`render/ray_tracer.h`): `ray_tracer.cpp` (potoki, obrazy, przełączniki),
`ray_tracer_scene.cpp` (BVH), `ray_tracer_passes.cpp` (przebiegi). Renderer zna ją tylko przez `renderer_raytracing.cpp`:
podaje dane klatki (`RtFrameInputs` - set klatki, widoki G-Buffera, rozmiar ekranu, profiler) i wpisuje gotowe wyniki
(`shadowMaskView`, `penumbraView`, `lightingView`, `reflectionsView`) do tablicy bindless. Shadery `engine/shaders/rt/*.slang`,
odczyt w deferred `shared/raytracing/rt_lighting.slang`.

**Cienie RT** (`rt/rt_shadows.slang`, pełna rozdzielczość): z każdego piksela G-Buffera jeden promień do każdego
światła z listy jego klastra (kierunkowe + lokalne, do 84 - cała lista klastra: 63 lokalne + do 21 kierunkowych).
Wynik - maska bitów "światło k widzi piksel" w obrazie RGBA32F (3 x 24 bity + numer klastra w 12 bitach i 12 bitów
maski w czwartej liczbie; pakowanie i odczyt w jednym miejscu - `shared/raytracing/rt_shadow_encoding.slang`, wspólnym dla
shaderów RT i deferred; obrazy przebiegów - `rt/rt_shadow_common.slang`). Bez klastrów (`ENGINE_LIGHT_CLUSTERS=0`) światła dalsze niż 84. świecą bez cienia. Deferred bierze listę świateł z TEGO SAMEGO klastra (`lightsInCluster`),
więc bity odpowiadają kolejnym światłom pętli w `shadeSurface`. Cień ma każde światło (nie tylko 4 z atlasu),
ostry na każdą odległość, bez kaskad i trądziku. Promień do światła lokalnego kończy się `kPointShadowNear`
przed nim (klosz lampy nie zasłania własnego światła - jak w mapie cieni). Światło schowane w bryle (pod autem)
jest teraz zasłonięte - mapy cieni tego nie widziały. Obiekty forward (szkło, przezroczyste, materiały forward)
nie mają piksela w masce i zostają przy mapach cieni: gdy w kadrze nie ma żadnego (`RenderScene::forwardShadedCount`),
`assignShadowSlots` nie daje światłom lokalnym ćwiartek atlasu i atlasu się nie rysuje; gdy są - atlas jest
liczony jak bez RT (powierzchnie deferred i tak biorą cień z promieni). Ocean (dodatek renderera, nie paczka) się
nie liczy. Kaskady słońca rysujemy zawsze: czyta je mgła wolumetryczna (promienie słońca) i obiekty forward.

**Miękkie cienie RT** (domyślnie włączone; `Renderer::setRayTracedSoftShadows`, F6 "Cienie: RT miękkie",
`ENGINE_RT_SOFT_SHADOWS=0|1`). Światło ma rozmiar - `LightComponent::sourceSize`: promień świecącej kuli światła
lokalnego (domyślnie 0,1) albo promień kątowy tarczy słońca w stopniach (domyślnie 0,5; prawdziwe 0,27). Punkt, który
widzi tylko część tarczy, leży w półcieniu - półcień jest tym szerszy, im dalej od rzucającego (przy styku cień
zostaje ostry). Zapis na GPU: słońce - tangens kąta w `params.x`, lokalne - promień w `lightViewProj[1]` na przekątnej
(`lightSourceSize` w `light_types.slang`).
1. `mainShadows` (`rt/rt_shadows.slang`; punkt tarczy i promień - `rt_shadow_ray_common.slang`) - promień każdego piksela biegnie do innego kawałka tarczy: tarcza podzielona na 16 równych części
   (siatka 4 x 4 przeniesiona na koło mapowaniem koncentrycznym), piksel (x, y) bierze część wg macierzy Bayera
   z (x % 4, y % 4) i stałe przesunięcie w niej (próbkowanie przeplatane). Każde okno 4 x 4 pikseli zawiera więc
   wszystkie 16 części raz. Maska bitów ma ten sam układ co przy cieniach ostrych. Dodatkowo obraz `shadowOccluder`
   (RG16F): odległość do przeszkody pierwszego zasłoniętego światła i jego numer (flaga "pierwsze trafienie kończy"
   daje dowolne trafienie, nie najbliższe - do szacunku wystarcza).
2. `mainShadowWindow` (`rt/rt_shadow_window.slang`, osobny przebieg compute, sekcja profilera "RT: półcień") - maski kafelka 8 x 8 z obwódką
   (11 x 11) w pamięci grupy; okno 4 x 4 piksela (przesunięcia -2..1): jeśli wszyscy sąsiedzi z tego samego klastra
   mają te same bity - półcienia nie ma (większość ekranu), zapis 0. Sąsiad z innego klastra liczy się tylko dla
   świateł kierunkowych (ich bity 0..directionalLightCount-1 są takie same w każdym klastrze) - bez tego brzeg cienia
   słońca miał "schodek" na każdej granicy klastra na ekranie (co 80 px i na granicach plastrów głębokości). Inaczej zostają sąsiedzi na płaszczyźnie piksela
   (cień tła nie rozlewa się na obiekt przed nim) i dla do 4 świateł z różnymi bitami zapis `rtEncodeSoft` (część
   całkowita = numer światła + 1, ułamek = widoczność). Dalsze światła półcienia piksela dostają jego ostry bit.
   Grupa zapisuje też znacznik kafelka "jest tu półcień" (obraz 1/8 rozdzielczości) i promień rozmycia piksela:
   szerokość półcienia jak w PCSS (miękkie mapy cieni) - podobne trójkąty, `2R x dOcc / (D - dOcc)` dla kuli
   o promieniu R w odległości D (słońce: `2 x dOcc x tan(promień kątowy)`), podzielona przez cos kąta padania
   i rozmiar piksela w świecie (`2 x głębokość / (proj[1][1] x wysokość ekranu)`); `dOcc` - średnia odległość
   przeszkody tego światła u sąsiadów okna (`penumbraPixels`, `blurRadiusFor`). Promień = 1/3 szerokości, 1-3 px.
3. `mainShadowBlur` (`rt/rt_shadow_blur.slang`, "RT: rozmycie półcienia") - 16 poziomów okna 4 x 4 to ziarno na szerokim półcieniu (cień daleko
   od rzucającego - wazon na ścianie w 07 wyglądał na poszarpany), więc półcień jest rozmywany namiotem o promieniu
   piksela z kroku 2 (1 px przy styku - cień zostaje ostry, 3 px = 7 x 7 na szerokim półcieniu): kafelek 14 x 14 do
   pamięci grupy, rozmycie poziome do pamięci grupy (promień wpisu), pionowe do wyniku (promień piksela). Tylko
   sąsiedzi na płaszczyźnie piksela i z tego samego klastra (dla świateł kierunkowych - z dowolnego); sąsiad bez półcienia dla danego światła daje swój ostry bit, więc półcień
   przechodzi płynnie w pełny cień. Grupy bez znacznika kafelka zapisują 0 bez wczytywania czegokolwiek.
4. Deferred - `rtShadowValue` (`rt_lighting.slang`): numer światła w jednym z 4 kanałów - widoczność, inaczej bit piksela.
Wynik: gładki półcień z jednego promienia na piksel, bez historii - nic nie smuży przy ruchu świateł i kamery ani nie
miga (wzór próbek jest stały w czasie). Uśrednianie w samym deferred (16 masek sąsiadów) kosztowało tam 0,15-0,22 ms
także poza półcieniem (większy shader oświetlenia), stąd przebiegi compute. Rozmycie - próby: 7 x 7 w jednym kroku
0,25 ms (przepustowość pamięci grupy), dwa przebiegi 1D przez obraz podobnie (odczyty pamięci), rozdzielnie w pamięci
grupy: 5 x 5 0,16 ms, ale na brzegu zostawało drobne ziarno; 7 x 7 kilka setnych ms więcej, ale rozmywało też cień
przy styku - stąd promień wg szerokości półcienia (koszt jak stałe 7 x 7; promień do 5 px - kafelek 18 x 18 - dawał
prawie ten sam obraz za +0,3 ms). Dodatkowe promienie
pikseli półcienia (8 na światło, do innych kawałków tarczy) wygładzały brzeg podobnie jak 7 x 7, ale kosztowały
+0,7 ms klatki w 15 i +1,5 ms w 08 - odrzucone. Koszt miękkich względem ostrych (cała klatka GPU, RTX 3060 Ti,
1440 x 900 / 1280 x 800): 07 +0,33 ms, 15 (122 światła) +0,44 ms, 08 z lasem +0,60 ms (las to półcień prawie
wszędzie). Dalsza oszczędność możliwa: połączenie kroków 2 i 3 w jeden przebieg (maski wczytane raz). Zrzuty
z 07 do porównań: `SHADOWS_CAM=x,y,z,celX,celY,celZ` + `SHADOWS_TIME=2` (światła zatrzymane) + `SHADOWS_RENDER_DEBUG=1`
(panel wyłącza obracanie kamery myszą).

**Oświetlenie RT** (globalne oświetlenie, jedno odbicie; połowa rozdzielczości):
Trafiona powierzchnia oświetlona jest słońcem (drugi promień) i jednym światłem lokalnym: `localLightAt`
(`rt_common.slang`) przechodzi listę świateł - klastra punktu, gdy leży w kadrze (`insideClusterGrid`; pełna lista
klastra), inaczej wszystkie lokalne - i losuje jedno z szansą proporcjonalną do jego wkładu bez cienia
(ważone losowanie rezerwuarem), puszcza do niego promień cienia i dzieli wynik przez szansę wyboru - średnia
w czasie daje sumę wszystkich świateł. Świecące materiały (emisja) oświetlają otoczenie tą samą drogą.

1. `rt_gi.slang` `mainTrace` - jeden promień na piksel w losowym kierunku (rozkład cosinusowy). Pudło - niebo;
   trafienie - barwa powierzchni (materiał x kolor wierzchołków x tekstura z mipa 4; teren - pierwsza warstwa),
   jej normalna, świecenie i drugi promień: czy słońce ją widzi.
2. `rt_gi_denoise.slang` `mainShade` - światło z kierunku promienia: niebo `ambientLight(kierunek)` albo
   `barwa x (słońce x cos / pi + niebo x 0,5) + świecenie`. 0,5 (`hitSkyScale`) to zgrubne "punkt trafienia widzi
   połowę nieba" - jedno odbicie nie wie, ile nieba widzi trafiona powierzchnia; `ENGINE_RT_HIT_SKY=<0..1>` - strojenie.
3. `mainTemporal` - średnia w czasie (reprojekcja macierzą poprzedniej klatki; inna głębokość/normalna = od nowa,
   do 32 klatek). BEZ przycinania historii do zakresu sąsiadów: przy jednym promieniu na piksel małe świecące
   rzeczy (neon) trafia w danej klatce mało który promień, zakres sąsiadów jest zwykle prawie zerowy i przycinanie
   (próbowane: średnia +- 2 odchylenia z okna 5 x 5) gasiło ich poświatę. Ceną jest opóźnienie przy nagłej zmianie
   światła (do 32 klatek).
4. `mainFilter` x 4 - rozmycie à-trous (odstępy 1, 2, 4, 8) z wagami głębokości i normalnej. To najdroższa część
   oświetlenia RT (więcej niż same promienie), bo czyta najwięcej pamięci. Dwie rzeczy, które ją skracają: próbki
   w rombie (13) zamiast w kwadracie 5 x 5 (25) - pominięte rogi mają razem 14% wagi - i obraz geometrii
   w RGBA16F zamiast RGBA32F. Całe oświetlenie RT w 16_sky_ocean: 0,56 -> 0,34 ms, obraz bez widocznej różnicy.

Kierunki promieni idą z ciągu R2 (niskiej rozbieżności) z przesunięciem na piksel: kolejne klatki pokrywają
półsferę równomiernie, więc średnia w czasie zbiega się szybciej niż przy losowaniu (białym szumie).

**Odbicia RT** (`rt/rt_reflect.slang` + `rt_reflect_denoise.slang`, połowa rozdzielczości): bez RT gładka powierzchnia
odbija mapę nieba (IBL) - posadzka w pokoju pokazuje niebo zamiast ścian. Z każdego piksela o chropowatości do 0,7
leci promień w kierunku odbicia, rozrzucony wg rozkładu mikrościanek GGX widocznych z kierunku kamery (VNDF, Heitz
2018; przy chropowatości 0 - dokładne lustro). Zwykłe losowanie mikrościanek przy patrzeniu pod kątem często dawało
odbicie pod powierzchnię, zastępowane lustrem - rozjaśniało brzegi.
Trafiona powierzchnia jest cieniowana jak w oświetleniu RT (słońce z promieniem cienia, jedno światło lokalne, niebo,
świecenie - `traceRadiance` w `rt_radiance_common.slang`), pudło daje mapę nieba. Teren ma kolor wszystkich swoich warstw
i dokładne przecięcie z mapą wysokości (`terrainCrossing`). Te same promienie uzupełniają odbicia w wodzie ([Ocean: fale FFT, odbicia i widok spod wody](../3_swiat/06_ocean.md)). Odbicie przesuwa się po powierzchni razem
z kamerą, więc średnia w czasie jest krótka (lustro 4 klatki, chropowate do 24) i przycinana do zakresu bieżących
wartości sąsiadów (bez smug). Rozmycie 2 x 5 x 5 rośnie z chropowatością. Wynik "przemnożony przez wagę" (waga
gaśnie między chropowatością 0,6 a 0,7) - deferred dzieli przez nią po filtrowaniu dwuliniowym i miesza z IBL
w `environmentSpecular`. Gdy w kadrze nie ma ani jednej powierzchni z promieniem (sam teren, matowe ściany), odszumianie
nie biegnie: przebieg promieni wpisuje do bufora `reflectDispatch_` liczbę grup następnych kroków
(`vkCmdDispatchIndirect`), a zero grup to brak pracy - 0,12 -> 0,05 ms. Lakier (clearcoat) zostaje przy IBL - promień liczony jest dla chropowatości podłoża.

Wynik zastępuje w `shadeSurface` światło otoczenia `ambientLight(N) x GTAO` (`s.rtIrradiance`) - GTAO nie jest
wtedy liczone (promienie widzą też to, co poza ekranem).

**Teren w BVH**: BVH ma siatkę CPU terenu, a ekran - teren teselowany z mapy wysokości (siatka CPU jest wtedy
o poziom rzadsza i jej duże trójkąty wystają nad powierzchnię - zbocze zacieniało samo siebie). Teren jest w TLAS
jako "nie pełny" i o trafieniu decyduje shader (`acceptCandidate`): teselowany - punkt musi leżeć pod prawdziwą
powierzchnią (`terrainHeightAt`, ta sama funkcja co ekran i mapy cieni), bez teselacji - pomijane są trafienia bliżej
niż `1 + 0,01 x odległość` od piksela (początku promienia - tam siatka BVH różni się od narysowanej; dalsze
trafienia są na tej samej siatce, którą widać). Obiekty z dziurami z alfy (`alphaTested`: siatki dwustronne,
przezroczyste i z teksturą koloru z przezroczystymi tekselami - `uploadTexture` sprawdza alfę przy wczytaniu) - test
alfy tekstury, jak w G-Bufferze; ta sama reguła wybiera próg alfy w mapach cieni.

Koszt (RTX 3060 Ti, 1440 x 900): 08_game, widok z lasem i 100 postaciami - BVH 0,72 ms, cienie RT 0,33 ms,
oświetlenie RT 0,72 ms (klatka GPU 3,1 -> 4,8 ms; mapy cieni dalej liczone dla obiektów forward);
15_lights_materials (122 światła) - BVH 0,11 ms, cienie RT 0,45 ms, oświetlenie RT 0,53 ms.

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| ray query w compute | osobny potok RT z tablicą shaderów | jeden shader czytany od góry do dołu, brak tablicy powiązań; potok RT opłaca się przy wielu różnych materiałach trafień |
| RT jako dodatek do rasteryzacji | pełny path tracing | pierwszy punkt z G-Buffera jest darmowy i bez szumu; gra działa też na starszych kartach |
| cienie bez historii | uśrednianie w czasie (np. SVGF) | ruchome lampy nie zostawiają smug; stały wzór próbek nie miga |
| oświetlenie z historią 32 klatek | więcej promieni | światło odbite zmienia się wolno, więc opóźnienie prawie nie przeszkadza, a promień kosztuje w każdej klatce |
| bez przycinania historii w oświetleniu | przycinanie do sąsiadów (jak w odbiciach) | próba zgasiła poświatę małych neonów - trafia w nie mało który promień |
| jedno losowe światło w punkcie trafienia | wszystkie światła | przy 122 lampach koszt byłby 122 razy większy; wagą losowania jest wkład lampy, więc średnia się zgadza |
| jedno odbicie światła | wiele odbić | drugie odbicie widać głównie w zamkniętych białych pokojach |

Pozycje „próba” i liczby w opisach miękkich cieni pochodzą z pomiarów; wybór ray query i zakresu efektów to decyzja projektowa.

## Zobacz sam

1. `SHADOWS_RENDER_DEBUG=1 ./bin/07_shadows_example`, klawisze `R` (cienie), `G` (oświetlenie), `T` (odbicia).
2. Stań przy czerwonej ścianie z `G`. Skąd na podłodze czerwony odcień? Zasłoń ścianę - co się dzieje i po ilu klatkach?
3. `ENGINE_RT_SOFT_SHADOWS=0`: jak zmienia się cień wazonu daleko od niego, a jak tuż przy podstawie?
4. `ENGINE_GPU_PROFILE=1`: która część oświetlenia RT jest droższa - promienie czy odszumianie?

Literatura: E. Heitz, *Sampling the GGX Distribution of Visible Normals* (2018); C. Schied i in., *SVGF* (2017); H. Dammertz i in., *Edge-Avoiding À-Trous
Wavelet Transform* (2010); R. Fernando, *Percentage-Closer Soft Shadows* (2005).

---

← [HDR, bloom, tonemapowanie, FXAA i powiększanie obrazu](08_hdr_i_obraz_koncowy.md) · [Spis treści](../README.md) · [Odrzucanie, sortowanie i instancing](10_odrzucanie_i_instancing.md) →
