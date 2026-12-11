# changelog
## 1.0
- Silnik, bufor materiałów zamiast parametrów materiału w push constants: push constants (256 B) to kanał na dane zmienne co rysowanie, a nie na materiał, który ciągle rósł (szkło, lakier, meszek, opalizacja, anizotropia, przemieszczenie - zostało 11 wolnych słów, terenowe pola były "pożyczane" przez zwykłe siatki). Teraz push constants obiektu to 80 B (`ObjectPushConstants` = `shared/object_push.hlsl`: macierz, `materialIndex`, `instanceBase`, `useInstances`, `lodFade`), a parametry materiału leżą w buforze materiałów klatki (binding 5 setu 0, `GpuMaterialData` 240 B = `MaterialData` w nowym `shared/material_data.hlsl`): kolor, PBR, indeksy tekstur, paralaksa, lakier, dane terenu (warstwy, mapa wysokości, teselacja) i pakiet 24 słów half - każdy w swoim polu, bez współdzielenia. Rekord powstaje raz na RÓŻNY materiał w klatce: skrót `materialBatchHash` liczy równolegle `prepareRenderPacket` (`RenderPacket::materialHash`), `assignMaterialRecords` na początku `render` daje paczkom o tym samym skrócie wspólny `materialIndex` (Osadnicy 2-6 rekordów na ok. 460 paczek, las 08_game 30 rekordów na 9 tys. paczek; profil "rekordy materiałów", limit 8192). Serie instancji G-Buffera porównują numer rekordu zamiast skrótu. Teren nie potrzebuje osobnego bloku push - jego dane są w rekordzie (rekord = para materiał + teren). `DisplacementShadowPushConstants` niesie już tylko numer rekordu. `material_push.hlsl` zastąpiony przez `object_push.hlsl` + `material_data.hlsl` (w shaderze `material().pole`). `Renderer::render` przyjmuje `RenderScene&` (wpisuje `materialIndex`). Obraz bez zmian (porównanie zrzutów 03, 09, 10, 14 ze starą wersją), walidacja z synchronizacją (03, 04, 06, 07, 08, 09, 11, 13, 14) bez zgłoszeń, test UI Osadników 0 błędów; las 08_game: klatka CPU 5,9 -> 5,8 ms (przydział rekordów +0,08 ms, nagrywanie G-Buffera -0,19 ms), GPU bez wyraźnej zmiany.
- Silnik, przemieszczenie z teselacją (displacement): `Material::displacementHeight` (+ `displacementMidLevel`, `tessellationEdgePixels`, `tessellationMaxFactor`) z mapy `heightMapHandle` - `MaterialManager::add` wybiera program `displacement` (vertex -> hull -> teselator -> domain -> `shadeGBuffer`), cienie potokiem `displacement_shadow` (`DisplacementShadowPushConstants` ze słowami pakietu materiału). Wspólne `shared/displacement.hlsl`: podział krawędzi z jej długości na ekranie (bez szczelin między trójkątami), poziom mip mapy wysokości z gęstości podziału (krawędzie spójne z sąsiadem), teselacja Phonga (gładka bryła z rzadkiej siatki), odrzucanie trójkątów poza kadrem kamery / mapy cieni. Granice paczki powiększone o wysokość reliefu. Parametry w słowach 13-14 pakietu materiału. `MaterialCompiler`: wariant `<shader>_no_tess` ogólnie (teren i przemieszczenie). `ENGINE_DISPLACEMENT=0` - porównanie. 03_flyaround: wypukłości w dwóch rzędach z tymi samymi obiektami w tych samych kolumnach (`addBumpRow`) - rząd 7 bez teselacji (mapa normalnych + paralaksa, gęsta kula), za nim rząd 8 z teselacją (przemieszczenie, rzadka kula `gallery_sphere_coarse`): kula z cegieł (obrys z cegieł), mur (cegły wystają z płaszczyzny), płyta bruku (kamienie w przekroju na brzegu, cienie na fugach), kamień z szumu (paralaksa 0,4 m / przemieszczenie 0,9 m), płytki z wciętymi fugami; tekstury wspólne (`makeReliefTextures`), do przemieszczenia mapy wysokości rozmyte (`softened`), płyty z kratą `makePanel`. Koszt galerii: +0,015 ms G-Buffer, +0,12 ms cieni (kula 48 x 96 zamiast 16 x 32: +0,4 ms). Walidacja z synchronizacją bez zgłoszeń, 08_game (teren teselowany) bez zmian.
- Silnik, anizotropia - metal szczotkowany (`Material::anisotropy` 0..1, `anisotropyRotation` w radianach): odblask rozciąga się w pasek wzdłuż osi u tekstury obróconej o `anisotropyRotation` (rysy biegną w poprzek). Światło bezpośrednie: GGX anizotropowy z widocznością Smitha "height-correlated" (`pbrDirectLightAnisotropic` w `shared/pbr.hlsl`, chropowatości jak w glTF: wzdłuż kierunku rośnie do 1 z kwadratem siły); odbicie otoczenia (IBL i przybliżenie bez nieba) - "zgięta" normalna jak w glTF Sample Viewer; lakier nad metalem zostaje izotropowy. Kierunek styczny z pochodnych ekranowych (`applyMaterialAnisotropy`, `material_sampling.hlsl`) - G-Buffer go nie ma, więc obiekt z anizotropią rysuje forward `OpaquePass` (jak meszek). Loader glTF czyta `KHR_materials_anisotropy` (`anisotropyStrength`, `anisotropyRotation`; bez tekstury kierunku). Pakiet parametrów materiału ma teraz 24 słowa (48 liczb half): słowa 12-23 jadą dla zwykłych siatek w polach warstw terenu `layerTextureSets` (`kMaterialPackWords`, `materialHalf2` czyta oba miejsca) - zostało 11 wolnych słów. 03_flyaround: siódmy rząd galerii "metal szczotkowany" - stal polerowana dla porównania, stal szczotkowana w dwóch kierunkach, miedź pod 45 stopniami, pokrywka garnka (`MeshBuilder::lathe`) szczotkowana po okręgach z promienistym odblaskiem; rysy w teksturze (`makeBrushedTexture`). Walidacja i walidacja z synchronizacją bez zgłoszeń.
- Silnik, paralaksa (parallax occlusion mapping): `Material::heightMapHandle` (mapa wysokości, kanał R, biel = wierzch) i `parallaxDepth` (głębokość w jednostkach świata). `parallaxUv` (`shared/material_sampling.hlsl`) idzie promieniem wzroku w głąb reliefu 8-32 warstwami (więcej z ukosa) z liniowym dopasowaniem ostatniego odcinka; kierunek w UV z układu stycznego z pochodnych ekranowych (bez tangentów w siatkach), odczyty `SampleGrad` z pochodnymi oryginalnego UV. G-Buffer i shader forward czytają wszystkie tekstury materiału w przesuniętym UV, mapa normalnych dostaje układ styczny z UV siatki (`materialNormal(N, pozycja, uv, uvOdczytu)`). Dla zwykłych siatek mapa i głębokość jadą w polach push constants terenu (`heightmapTextureSet`, `scaleY`) - bez nowego miejsca; skrót serii instancji je uwzględnia. Wyłączona na terenie i przy mapowaniu trójplanarnym. 03_flyaround: szósty rząd galerii "relief" - cegły z samą mapą normalnych obok cegieł z paralaksą, kostki z cegieł, bruku (szum komórkowy) i blachy z nitami, płytki z głębokimi fugami (`FLY_CAMERA=0.6,1.9,-68.6,-2.3,1.3,-71.5`). Walidacja bez zgłoszeń.
- Silnik, domknięcie materiałów: barwa mapy emisji `Material::emissionTextureColor` (wolne słowo w pakiecie parametrów) - emisja glTF z teksturą zachowuje kolor `emissiveFactor` (wcześniej brany był tylko największy składnik, czerwona poświata wychodziła biała). Loader glTF czyta też `KHR_materials_sheen`, `KHR_materials_iridescence`, `KHR_materials_volume` (grubość szkła i pochłanianie barwy) i `KHR_materials_dispersion` (sofa w 03 ma teraz meszek). Wspólna `applyMaterialLayers` (`material_sampling.hlsl`) przenosi lakier/meszek/rozpraszanie/opalizację do `SurfaceData` w default, G-Buffer, roślinności i terenie: roślinność bierze transformację UV, emisję i warstwy materiału (np. `subsurface` na liściach), teren - emisję i lakier (paczki terenu kopiują `shaderParams`; wcześniej ustawienia materiału terenu i roślinności były po cichu ignorowane). Szkło nie mgli już tła drugi raz (kopia sceny ma mgłę - `shadeGlass` mgli tylko własne światło szkła); ograniczenia szkła opisane w doc/10.
- Silnik, odbicia otoczenia z prawdziwego nieba (IBL, `render/renderer_ibl.cpp`, `assets/shaders/ibl/ibl_prefilter.hlsl`): co 30 klatek niebo rysuje się do 6 ścian mapy sześciennej 128 x 128 (nowe `IRenderFeature::drawsEnvironment`/`renderEnvironmentFace` - mają je `SkydomeRenderer` i `SkyboxRenderer`; kierunki ścian `shared/cube_map.hlsl`), mipmapy blitami, potem compute rozmywa je dla 6 chropowatości (GGX importance sampling, 64 próbki, poziom źródła z kąta bryłowego próbki; pod horyzontem jasność ziemi w barwie `ambientGroundColor`, oświetlonej słońcem). `environmentSpecular` czyta mapę (binding 4 setu klatki, `TextureCube environmentMap`) z poziomu = chropowatość x 5 i mnoży przez `envBrdfApprox` (dopasowanie Karisa) - chrom i lakier odbijają chmury i zachód, chropowaty metal rozmytą plamę nieba, metal odbija zawsze (matowe niemetale jak dotąd prawie nic - liście bez niebieskich łat); słońce w odbiciu liczy już tylko światło bezpośrednie. Bez nieba, które umie się przechwycić (13_space), zostaje stare przybliżenie. Ocean odbija mapę zamiast stałego błękitu. `Renderer::setImageBasedLighting(włączone, jasność, co ile klatek)`, `ENGINE_IBL=0|1`, `ENGINE_IBL_INTENSITY`, `ENGINE_IBL_INTERVAL`, `ENGINE_IBL_DEBUG=1` - każda powierzchnia jak lustro (podgląd mapy). Koszt odświeżenia 0,22 ms GPU (Osadnicy), średnio ok. 0,007 ms na klatkę. Obraz mapy zapisywany z compute ma jawny format `[[spv::format_rgba16f]]` (glslang domyślnie deklaruje Rgba32f - walidacja zgłaszała niezdefiniowane wartości całego obrazu). Walidacja (03, 08, 09, 10, 11, 13) i walidacja z synchronizacją (03, 10, 11) bez zgłoszeń.
- Poprawka: domyślna tekstura ORM miała metaliczność 0, a shader mnoży kanał przez `metallicFactor` - materiał bez tekstury ORM nigdy nie był metalem (chrom, złoto i miedź galerii 03 wyglądały jak plastik, słupy lamp i kadłub 13_space też). Teraz B = 255 jak w glTF; z zasobów glTF zmienia to tylko frędzle sofy (`metallicFactor` 1 bez tekstury - w 03 i tak zerowane).
- Silnik, kolejne efekty materiałów (`Material`): meszek tkaniny `sheenColor`/`sheenRoughness` (rozkład "Charlie" + widoczność Neubelta, rozjaśnione brzegi także w świetle otoczenia), rozpraszanie podpowierzchniowe `subsurface` (wrap lighting z złagodzonym cieniem własnym + prześwit pod światło), opalizacja `iridescence`/`iridescenceThickness` (interferencja cienkiej warstwy dla 650/532/450 nm zmienia F0 - także w odbiciu szkła), rozszczepienie w szkle `dispersion` (kanały R/G/B z różnym IOR), przesuwanie tekstur w czasie `uvScrollSpeed` (UBO `timeSeconds`). Meszek, rozpraszanie i opalizacja nie mieszczą się w G-Bufferze - nieprzezroczysty obiekt z nimi rysuje `OpaquePass` pełnym shaderem forward (`MaterialShaderParams::forwardShading`). Parametry materiału w push constants spakowane jako liczby 16-bitowe (`core/half_float.h`, `packMaterialParams`, w HLSL `materialPack` + `material*()` z `material_push.hlsl`); `SurfaceData` ma `surfaceDefaults()` - nowe pole ustawia się w jednym miejscu.
- 03_flyaround, galeria: dwa nowe rzędy (razem 43 kule) - drewno lakierowane, granit, ceramika, guma, rdza (jedna maska: kolor + metaliczność + chropowatość), mokre i suche, mapa AO (płytki), lawa (emisja + przesuwanie UV); aksamit, tkanina, wosk, jadeit, skóra, bańka mydlana, pancerz żuka, tytan anodowany, kryształ z rozszczepieniem. Lampy nocne przesunięte między rzędy.
- Silnik, lakier (clearcoat) i rozszerzenia materiałów glTF: `Material::clearcoat`/`clearcoatRoughness` - gładka bezbarwna warstwa nad farbą (własny ostry odblask świateł i odbicie nieba w `shadeSurface`, farba pod spodem dostaje mniej światła o odbitą część Fresnela); w G-Buffer lakier jedzie w W pozycji świata (`encodeClearcoat`/`decodeClearcoat`, W >= 1 nadal = jest geometria), w push constants zwolniły mu miejsce trzy pola terenu złączone w `terrainFlags` (`terrainLayerCount()`, `terrainHeightmapEnabled()`). Loader glTF czyta `KHR_materials_clearcoat`, `KHR_materials_transmission` (szkło z załamaniem), `KHR_materials_ior`, `KHR_materials_emissive_strength` i `emissiveFactor`; `applyGltfMaterialExtensions(prim, material)` przenosi je do `Material` (używa go `GltfSkinnedModel` i 03_flyaround). ToyCar ma teraz lakierowaną karoserię i przezroczyste szyby (wcześniej szyby bez tekstury dostawały zapasową teksturę metalu). Shader forward (`default.hlsl`) odwraca normalną tylnej strony materiałów dwustronnych (`SV_IsFrontFace`, jak G-Buffer) - tylne ścianki szyb świeciły białym odbiciem (Fresnel = 1). `KHR_materials_sheen` (meszek tkaniny) jeszcze nieobsługiwany.
- 03_flyaround, dzień / noc (klawisz N, `FLY_NIGHT=1`): noc = słaby, chłodny księżyc, ciemne otoczenie i niebo oraz pięć lamp (światło punktowe z cieniem + świecąca żarówka) - cztery nad galerią materiałów i jedna przy samochodziku; widać, które materiały świecą same, a które odbijają lampy. Galeria ma nową kulę "Lakier metalik" (clearcoat).
- Silnik, nowe możliwości materiałów (`Material` w `core/types.h`, push constants `emissiveFactor`/`uvTransform`/`opticsParams`, odczyt w `shared/material_sampling.hlsl`): `emissionColor` + `emissionStrength` - stałe świecenie (wcześniej pole nie trafiało do shadera) i mnożnik mapy emisji, jasność > 1 łapie bloom; `uvScale`/`uvOffset` - powtórzenia i przesunięcie tekstur bez zmiany siatki; `triplanarScale` - mapowanie trójplanarne (kolor, mapa normalnych z mieszaniem "whiteout", metal/chropowatość, AO, emisja rzutowane z trzech osi świata, bez UV); szkło `transmission`/`ior`/`refractionStrength` (`shared/glass.hlsl`) - materiał przezroczysty czyta kopię koloru sceny sprzed przezroczystych, załamuje ją (`refract` + rzut punktu za powierzchnią) i rozmywa 16 próbkami wg chropowatości (szkło matowe), odbicie wg Fresnela, kolor barwi przepuszczone światło; kopię sceny renderer robi też wtedy, gdy w klatce jest szkło (`updateSceneColorNeeded`), UBO dostało `sceneColorTextureIndex` i `screenTexelX/Y`. Miejsce w 256 B push constants: indeksy warstw terenu spakowane po 16 bitów (`layerTextureSets`, w HLSL `layerBaseTextureSet`/`layerMaskTextureSet`). `MeshBuilder::uvSphere` - gładka kula z UV (do tekstur i map normalnych; `sphere` jest płaska, low-poly).
- 03_flyaround, galeria materiałów (`material_gallery.cpp`, za kostkami w stronę -Z): 24 kule w trzech rzędach przed tęczową ścianą - szkło czyste, matowe, barwione, mleczne i "diament" (IOR 2,42), kula półprzezroczysta, wycinanie alfa, hologram (mieszanie dodające); mat, plastik, chrom, złoto, miedź, metal chropowaty, świecąca (bloom), kolor z wierzchołków; tekstura na UV, skala UV, mapa normalnych (nity), mapa chropowatości, mapa metaliczności, mapa emisji, mapowanie trójplanarne (cegły), cieniowanie płaskie. Tekstury liczone w kodzie. Nad kulami napisy z nazwą materiału i parametrami (rzut na ekran, od najbliższych, bez nakładania). `FLY_CAMERA=x,y,z,celX,celY,celZ` - start kamery do zrzutów.
- Nowy przykład `examples/14_imperium` „Imperium Przekładni” (plan sześciu epok: `examples/14_imperium/doc/plan.md`, opis kodu: `doc/jak_dziala_gra.md`). Wersja startowa Epok I–II: symulacja bez okna (`imperium_sim`) - archipelag z wyspą gracza i rywala, drogi i flagi, wspólna pula tragarzy niosących towar całą trasą (jak w Osadnikach), zlecenia z rezerwacją, budowa z dowiezionych materiałów, domy z potrzebami i targi, usługi zasięgowe, łańcuchy Epoki I (drewno, kamień, żywność, skóra, glina, tabliczki, brąz, włócznie) i Epoki II (farmy z poletkami stawianymi obok, młyn, piekarnia, piwo, wełna, cegła, żelazo, narzędzia, szkło, papier, księgi), nauka z fizycznie dostarczanych tabliczek, kultura i terytorium, strażnice, pory roku (zima: opał, rybacy, pola), awans Chata -> Kamienica, przejście epok przez wielki projekt, zapis/wczytanie i skrót stanu (determinizm). Rywal AI wydaje te same polecenia co gracz. Aplikacja: teksturowane budynki z części (tekstury proceduralne: deski, tynk, kamień, strzecha, dachówka, cegła), drzewa z LOD i impostorami, ludzie z niesionym towarem, pasek budowy z kategoriami, karta budynku, okna technologii i gospodarki. Drogi stawia gracz (przycisk Droga / T, po postawieniu budynku tryb drogi od jego flagi, koniec przyciągany do flagi w promieniu 4 m; przycisk Flaga; drogi po każdym zboczu, zakazane tylko w wysokich górach powyżej 32 m - `kRoadMaxHeight`) i są malowane w terenie jako warstwa z maską (zawsze leżą na ziemi). Na pasku widać też budynki późniejszych epok (wyszarzone, "Dostępne w Epoce II"), farma ma na karcie przycisk "Stawiaj poletka". Każdy typ budynku ma własny model z rekwizytami (studnia z daszkiem i kołowrotem, tartak-wiata z piłą, rybak z pomostem i łodzią, kopalnia - sztolnia w pagórku, huty z piecem i żarem, kuźnie z kowadłem, farmy ze stodołą i silosem, wiatrak, trylity Kamiennego Kręgu...) i materiały wg rodzaju (deski i strzecha, cegła, tynk i dachówka, deski i gont, kamień i łupek). Menu gry w górnym pasku: Technologie (drzewko jak w Civilization - kolumny wg zależności, linie, postęp, klik = badanie), Statystyki (G - zapas, produkcja i zużycie każdego towaru na minutę), Gospodarka, Pomoc, Menu. `IMP_SHOWCASE=1` - wszystkie budynki przy Ratuszu, `IMP_OPEN=stats`. Testy: `imperium_tests` (ctest), `IMP_UITEST=1`, `IMP_AUTOPLAY`. Znany problem: komputerowy gracz nie kończy jeszcze Epoki I (cykle głodu).
- Silnik: `MeshBuilder::setUvScale(metry)` - współrzędne tekstury z położenia (rzut wg dominującej osi normalnej), bryły z teksturą bez szwów.
- Silnik, bloom i odbicia otoczenia (widoczny efekt HDR): `render/renderer_bloom.cpp` + `post/bloom.hlsl` liczą poświatę jasnych miejsc sceny (próg jasności i miękkie przejście, obraz w połowie rozdzielczości, naprzemienne rozmycia H/V Gaussa, wynik dodawany w `tonemap.hlsl` przed krzywą - na ekranie HDR poświata może przekroczyć biel papieru). `ENGINE_BLOOM=0` wyłącza, `ENGINE_BLOOM_INTENSITY/THRESHOLD/KNEE` stroją. `surface_lighting.hlsl` dodaje odbicie otoczenia bez IBL: niebo z barwy ambientu i słońce jako plama odbicia (Fresnel + wykładnik rosnący z gładkością) - lakier samochodu, metale i szkło odbijają jasne niebo/słońce, dając piksele > 1. Odbicia dostają tylko gładkie powierzchnie (roughness < ~0.5) - liście, trawa i kora nie odbijają nieba "plackami" (waga wygasa z chropowatością). `space/space_sky.hlsl` nie obcina już nieba do 1 (wcześniej `saturate` gasił tarczę słońca i cały HDR w 13_space). Biel papieru domyślnie 260 nitów (trochę jaśniejsza od SDR, żeby HDR było widać); na ekranie z zapasem jasności < 1.5x renderer wraca do 203, żeby nie przepalać obrazu (zakres treści nadal 203 nity x zapas ekranu, niezależnie od bieli papieru).
- Silnik, prawdziwe wyjście HDR na ekran/telewizor HDR: `Renderer::setHdrOutput(bool)` (opcja "HDR" w `GameSettingsWindow`, pole `GameSettings::hdr`, `ENGINE_HDR=0|1`) tworzy swapchain scRGB (liniowy FP16, `VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT`) albo HDR10 (PQ, BT.2020) z `VK_EXT_swapchain_colorspace` i metadanymi `VK_EXT_hdr_metadata`. Na ekranie HDR jasność do bieli papieru zostaje jak w SDR, a jaśniejsze miejsca (słońce w wodzie, niebo, emisja) łagodnie dochodzą do jasności szczytowej (osobno na kanał - bardzo jasne barwy blakną do bieli jak w SDR; wersja zachowująca barwę dawała pomarańczowe, słabsze słońce o zachodzie; metadane scRGB względem bieli 80 nitów) (biel papieru 203 nity = biel pulpitu, bo sterownik NVIDII opisuje scRGB kompozytorowi jako `set_luminances(0, 80, 203)`; szczyt = biel x zapas jasności ekranu z SDL3 `SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT` - z ustawień KDE, a na ekranie bez HDR zapas 1, obraz jak w SDR; `ENGINE_HDR_PEAK`, `ENGINE_HDR_PAPER_WHITE` lub `setHdrLuminance` ustalają go na stałe; log "HDR: biel ..., szczyt ..."). Mapa jasności `ENGINE_HDR_DEBUG=1` pokazuje kolorem piksele jaśniejsze od bieli - w obecnych grach jest ich mało, więc tarcza słońca (`sunDisc`) jest teraz 10 razy jaśniejsza od bieli (na SDR i tak obcięta). GUI i tekst rysują teraz do osobnej warstwy `R8G8B8A8_SRGB` (`overlayColorFormat()`, kolor przemnożony przez alfę - `BlendMode::Alpha` sumuje pokrycie w alfie), którą przebieg końcowy nakłada na scenę - potoki nakładek nie zależą od trybu ekranu. Bez HDR w systemie ptaszek wraca i gra pokazuje podpowiedź. Zrzut ekranu (`ENGINE_SCREENSHOT`) zamienia obraz HDR na sRGB. Obraz SDR bez zmian (porównanie zrzutów Osadników: 113 różnych pikseli na 1,3 mln), walidacja z synchronizacją czysta w SDR i HDR.

- Silnik, HDR i tonemapowanie (`render/renderer_tonemap.cpp`, `assets/shaders/post/tonemap.hlsl`): scena (oświetlenie deferred, niebo, ocean, mgła, przezroczyste) rysuje do obrazu `R16G16B16A16_SFLOAT` na klatkę, a przed nakładkami trójkąt na cały ekran zamienia jasność na kolor swapchaina; GUI i tekst rysują po nim, bez krzywej. `shadeSurface` nie obcina już wyniku do 1 (`max(..., 0)` zamiast `saturate`). `Renderer::setToneMapping(ToneMapping::None|Aces|AgX, ekspozycja)` - domyślnie None (samo obcięcie, wygląd gier jak dotąd); `ENGINE_TONEMAP=none|aces|agx`, `ENGINE_EXPOSURE=<x>` do porównań. Dodatki rysujące w scenie dostają format HDR z `Renderer::colorFormat()`, nakładki - `overlayColorFormat()` (swapchain). Oświetlenie nie czeka już na obraz swapchaina (pierwszy zapisuje go tonemapowanie). Koszt: tonemapowanie 0,025 ms GPU, klatka GPU 08_game 4,36 -> 4,39 ms. Walidacja z synchronizacją czysta (08_game, 10_settlers, 11_rpg, 12_physics, 13_space).
- Silnik, trwała pamięć potoków (`render/backend/pipeline_cache.*`): `VkPipelineCache` wczytywany z `cache/pipelines_<gra>.bin` (po sprawdzeniu nagłówka - ta sama karta i sterownik) i zapisywany przy zamknięciu (plik tymczasowy + rename). Używają go `GraphicsPipelineBuilder::build` i nowe `vk::createComputePipeline` (zastępuje trzy ręczne `vkCreateComputePipelines` - GTAO, kafle głębokości, mgła). `ENGINE_PIPELINE_CACHE=0` - bez pliku, `=<ścieżka>` - inny plik. 08_game przy wyłączonej pamięci sterownika NVIDIA: start do pierwszej klatki 2,6 -> 1,45 s; z pamięcią sterownika bez różnicy.
- Silnik, sortowanie G-Buffera: grupa, potok (numer w klatce) i pierścień odległości w jednym kluczu 64-bitowym, do tego skrót (siatka, materiał) i odległość - `std::sort` przestawia 24-bajtowe klucze zamiast skakać po paczkach; serie instancji porównują skrót push constants materiału (`materialBatchHash`, liczony z pól paczki) zamiast budować i porównywać 256 B na kandydata. Nagrywanie G-Buffera ok. 0,69 -> 0,64 ms; nowa sekcja profilu `gbuffer.sortowanie`. Cienie też porównują uchwyty przez `std::less`.
- Silnik, przejście poziomów LOD w seriach instancji: `lodFade` jest polem danych instancji (`GpuInstanceData` = macierz + `lodFade`, 80 B; w shaderach `InstanceData::extra.x`, `objectLodFade`), a nie push constants - obiekty w trakcie przejścia (każdy z innym `lodFade`) łączą się w jedną serię. Las 08_game: 34 siatki dawały 172 grupy materiałów, rysowania G-Buffera 1 027 -> 930.
- Silnik, ekstrakcja bez drugiego przenoszenia paczek: `Scene` trzyma `RenderScene` (`frameRenderScene()`), scalanie buforów wątków wpisuje paczki od razu na listy przebiegów (`addPacket(RenderPacket&&)`, bez kopii parametru), `RenderFramePrepSystem` liczy odległości na tych listach, `Engine::renderFrame` tylko podaje ją rendererowi. `render.paczki (renderFrame)` 0,21 -> 0,01 ms, scalanie 0,07 -> 0,11 ms.

- Silnik, porządki w ścieżce renderu: `MeshManager::findMesh` (surowy wskaźnik zamiast kopii `shared_ptr`) w paczkach obiektów, komórkach renderu i terenie - wątki ekstrakcji nie zmieniają już atomowo licznika tej samej siatki (np. jednego gatunku drzewa); teren trzyma nazwy siatek węzłów (`Node::gpuMeshName`) i buforów indeksów (`indexMeshNames_`) policzone przy wysyłaniu i nie kopiuje listy widocznych węzłów co klatkę; narożniki bryły widzenia kamery liczone raz na klatkę z tej samej odwrotności widok-rzut co UBO (wcześniej 3+ odwrotności); klucze komórek/bloków renderu na `uint64_t` (`cellKey`) zamiast przesuwania ujemnych liczb ze znakiem; sortowanie G-Buffera porównuje uchwyty Vulkana przez `std::less` (gwarantowany porządek). Obraz i wyniki bez zmian.
- Shadery, poprawne normalne przy skali różnej w osiach: nowa wspólna `normalMatrix` (`shared/normal_matrix.hlsl`) - prawdziwa odwrotność transponowanej części 3x3 macierzy modelu (iloczyny wektorowe wierszy / wyznacznik, także odbicie lustrzane). Zastępuje cztery kopie `inverseTranspose3x3` (default, gbuffer, teren, roślinność), które mimo nazwy brały samą macierz modelu - przy rozciągniętym obiekcie normalne były przekrzywione i oświetlenie krzywe. Postacie ze szkieletem (`gbuffer_skinned`) też używają jej dla macierzy encji. Przy obrocie i skali równej wynik bez zmian.
- Fizyka, chwytanie lin i tkanin: `Cloth::raycast` (promień w trójkąty tkaniny z obu stron albo w odcinki liny, zwraca najbliższą nieprzypiętą cząstkę) i `grab`/`moveGrab`/`release` - miękki więz XPBD do punktu (podatność `ClothSettings::grabCompliance`, domyślnie 1e-3 m/N), więc przypiętej tkaniny nie da się wyrwać z zaczepów, tylko naciągnąć. 12_physics: PPM chwyta bliższe z trafień - bryłę albo flagę, hamak czy linę (wcześniej promień fizyki tkanin nie widział, a pomoc obiecywała chwyt); LPM albo puszczenie PPM zwalnia. Testy `clothGrabTests` (trafienie w środek tkaniny i w linę, naciąganie, rogi zostają, po puszczeniu tkanina wraca) i w `PHYS_TEST` (chwyt flagi, ściąganie celownikiem w dół).
- Fizyka, rozpad brył metodą Voronoi (`engine/physics/fracture.h`): zarodki losowane w bryle (część skupiona przy miejscu uderzenia - tam odłamki drobne), komórka zarodka = bryła obcięta płaszczyznami dwusiecznymi z pozostałymi zarodkami (ściany przycinane jak w Sutherlandzie-Hodgmanie, przekrój jako nowa ściana), odłamek = `ConvexHull`; `outerFace` mówi, które ściany to powierzchnia bryły, a które przełom. `voronoiFracture(kształt, punkt, ustawienia)` dla pudła i otoczki wypukłej, `fractureBody` podmienia ciało na odłamki (masa wg objętości, ruch i obrót bryły + rozrzut od uderzenia). Testy w `physics_tests`: objętość odłamków = objętość bryły, 0 z 4000 punktów w dwóch odłamkach albo w żadnym, drobniejsze odłamki przy uderzeniu, ten sam podział przy tym samym ziarnie, masa i pęd zachowane, odłamki leżą spokojnie; koszt 0,38 ms na 14 odłamków. 12_physics: strefa za tkaninami (z = -34) - mur z 27 bloków, dwie kolumny i kryształ na cokole; pękają, gdy energia uderzenia 0,5 * mu * v^2 (masa zredukowana pary, prędkość zbliżania z `contactEvents`) przekroczy 600 J - kula 45 m/s rozbija blok, blok spadający z muru zostaje cały; wybuch (E) rozbija bryły bliżej niż 2,5 m, a rozrzucone bloki mogą pęknąć o ziemię. Przełomy rysowane jaśniej, odłamki mają własne siatki usuwane razem z nimi (limit 600). HUD: "Rozpad", pomoc, 3 sprawdzenia w `PHYS_TEST`.
- Fizyka, liny i tkaniny XPBD (`engine/physics/cloth.h`): cząstki połączone więzami odległości (tkanina: rozciąganie, ścinanie, zginanie; lina: rozciąganie i zginanie), metoda "małych kroków" (Müller i in. 2019 - `substeps` kroków po jednej iteracji, domyślnie 32). Zaczepy `pin` (punkt świata) i `attach` (punkt ciała sztywnego, dwustronnie - lina trzyma skrzynię, skrzynia ciągnie linę), zderzenia z ciałami i terenem przez `PhysicsWorld::penetrations` raz na klatkę (płaszczyzny płynące z ciałem, impuls dla ciała dynamicznego, tarcie, zderzenie niesprężyste), wiatr i opór na trójkąt / odcinek liny. `cloth.step(dt, world)` przed `world.step`. Testy w `physics_tests` (lina wisi i się nie rozciąga, skrzynia 20 kg na linie, tkanina na kuli, hamak łapie skrzynię i leży spokojnie, flaga na wietrze). 12_physics: strefa za mostem linowym - flaga na maszcie z porywami wiatru, hamak na 4 słupkach łapiący skrzynię 5 kg, skrzynia 15 kg na linie pod belką; sprawdzenie w `PHYS_TEST`, wiersz w pomocy. Koszt trzech tkanin ok. 1,0 ms CPU na klatkę (`fizyka.tkanina` w `ENGINE_PROFILE=1`; siły powietrza co kilka małych kroków, bez wiatru w spoczynku pomijane - z 2,5 ms przy gęstszych siatkach).
- `MeshManager::updateMesh` liczy granice siatki (AABB/sfera) jak `loadMesh` - siatka zmieniana co klatkę (tkanina) zachowywała granice z pierwszego wczytania i bywała błędnie odrzucana przez frustum/zasłonięcie.
- 13_space, nagrzewanie przy wejściu w atmosferę (`sim/heating.h`): strumień ciepła Suttona-Gravesa (~ sqrt(gęstość / promień czoła) * v^3), dno (tępe, z osłoną ablacyjną) i dziób grzeją się osobno wg ustawienia statku względem lotu, chłodzi promieniowanie; osłona trzyma 1150 K i się zużywa, poszycie rozpada się przy 1600 K (ostrzeżenie przy 80%, komunikat przy 25% osłony). Zejście z orbity bezpieczne nawet dziobem (ok. 1000 K), wejście 2,8 km/s dziobem spala statek, dnem zużywa 12% osłony. Panel "Poszycie" w HUD (po prawej, od 400 K), stan w zapisie lotu (`FlightRecord`), `SPACE_START=entry` (2,6 km/s dnem do przodu), test `heatingTests`, pomoc i podręcznik pilota (3.9), fizyka 1.10.
- Silnik, promienie słońca w mgle wolumetrycznej: froxele czytają mapę cieni słońca (kaskada wg odległości, jedna próbka porównująca, przesunięcie szumem w plasterku), więc mgła w cieniu gór i drzew dostaje tylko światło nieba - dolina za wzgórzem ma ciemniejszą mgłę, pod słońce widać jaśniejsze smugi. Compute mgły przeniesiony z `preRender` do nowego etapu `IRenderFeature::afterShadows` (po przebiegu cieni); set 0 klatki (UBO, mapa cieni, bindless) dostępny teraz także w compute. `VolumetricFogRenderer::setSunShadows`, `ENGINE_FOG_SHADOWS=0` - bez cieni w mgle. 08_game bez VSync: +0,025 ms GPU. Walidacja z synchronizacją czysta.
- Silnik, GTAO - cieniowanie otoczenia z bufora głębokości (`render/renderer_ao.cpp`, `assets/shaders/ao/gtao.hlsl`): po G-Bufferze dwa przebiegi compute w połowie rozdzielczości (kąty horyzontu w 2 kierunkach x 6 kroków, szum 4x4, rozmycie zależne od głębokości); deferred przyciemnia nim tylko światło otoczenia - kontakt drzew, postaci i budynków z ziemią, szczeliny, wnętrza koron. `Renderer::setAmbientOcclusion(włączone, promień, siła)` - promień w jednostkach świata (domyślnie 3, 08_game 8). `ENGINE_AO=0`, `ENGINE_AO_RADIUS`, `ENGINE_AO_STRENGTH` (wygrywają z ustawieniem gry), `ENGINE_AO_DEBUG=1` - podgląd samego AO. 08_game bez VSync: 0,12 ms GPU, klatka GPU 4,15 -> 4,44 ms (część to dłuższe deferred). Walidacja z synchronizacją czysta.
- Podgląd odrzucania obiektów: `Scene::setRenderCellsDebug(true)` - ekstrakcja zapisuje co klatkę stany bloków i komórek renderu (`RenderCellDebugBox`: w kadrze / tylko cienie / zasłonięte), `appendBoxLines` (`feature/gui/debug_lines_overlay.h`) zamienia pudełka na linie dla `drawDebugLines3D`. 08_game: F4 (albo `GAME08_CELLS=1`) - bloki 8 x 8 grubymi liniami, komórki cienkimi (zielone - w kadrze, niebieskie - tylko cienie, czerwone/fioletowe - zasłonięte; linie widać przez teren), liczby w dolnym rogu; F5 zamraża obraz, żeby odlecieć kamerą i obejrzeć go z boku. Rysowanie tysięcy linii kosztuje (las na całym terenie: ok. 40-70 fps z podglądem).
- Silnik, test zasłonięcia całych komórek renderu (domyślnie WŁĄCZONY, `ENGINE_OCCLUSION=0` wyłącza): ekstrakcja bierze od renderera kafle głębokości ostatniej ukończonej klatki (`Renderer::depthTilesSnapshot`) i blok/komórka w kadrze, ale w całości za nimi (np. las za wzgórzem), jest traktowana jak poza kadrem - obiekty idą tylko do cieni (jeśli cień może paść na coś widocznego) albo wcale. Las na całym terenie 08_game, niska kamera przy wzgórzu: klatka CPU 9,8 -> 4,2 ms (102 -> 239 fps), zasłoniętych 1 892 komórek, odwiedzanych encji 43 100 -> 14 734, paczek 16 456 -> 5 933; obraz bez zmian. Widoki z góry: bez zysku, koszt kafli ok. 0,06 ms GPU. Profiler: "komórki zasłonięte".
- Silnik, duże nieruchome sceny (las na całym terenie 08_game, 210 tys. encji, bez VSync): klatka CPU 32,9 -> 10,0 ms (30 -> 100 fps); zwykły las 08_game 4,8 -> 4,2 ms.
  - Scena prowadzi listy encji wg typów komponentów (`Scene::entitiesWith<T>()` dla typów z `detail::FastComponentTypes`, `entitiesWithUpdate()`), przebudowywane tylko po zmianie układu (`Scene::layoutVersion` - dodanie/usunięcie encji, `addComponent`, `setParent`/`clearParent`). `LightSystem`, `TerrainSystem`, `TerrainPlacementSystem` przechodzą tylko swoje encje (2,0 / 1,8 / 1,7 ms -> ~0).
  - `updateEntities` woła tylko encje z komponentem nadpisującym `Component::update` (wykrywane przy `addComponent`); dotąd 210 tys. encji co klatkę wołało puste funkcje (ok. 13 ms).
  - `TransformSystem`: drzewa encji w całości w komórkach renderu (modele `spawnStaticModel`) sprawdzane po kolei - co klatkę 1/16 z nich (`ENGINE_STATIC_CHECK=<n>`, 1 = co klatkę wszystkie); przesunięcie takiego modelu jest zauważane z opóźnieniem do 16 klatek (2,9 -> 0,26 ms).
  - Komórki renderu w blokach 8 x 8 (640 x 640 j.): blok za daleko na wszystkie poziomy LOD albo poza kadrem i obszarem cieni odrzuca swoje komórki jednym testem (`ekstrakcja.komórki` 1,90 -> 0,57 ms przy 44 tys. komórek; wynik identyczny).
- Silnik, test zasłonięcia obiektów (`render/hiz_occlusion.h`, `renderer_occlusion.cpp`, shader `occlusion/depth_tiles.hlsl`), (początkowo domyślnie wyłączony; teraz włączony razem z testem komórek - wpis wyżej): po G-Bufferze compute shader zapisuje najdalszą/najbliższą głębokość w kaflach 16 x 16 px, a kolejne klatki pomijają w G-Bufferze paczki w całości za nią (kula opisana na pudełku rzucona macierzą tamtej klatki, zapas kafla, limit paralaksy po ruchu kamery; cienie bez zmian). Pomiary bez VSync: 08_game widok z góry 278 z 3 486 paczek zasłoniętych, G-Buffer -0,04 ms; niska kamera za wzgórzem 275 paczek, G-Buffer 1,45 -> 1,38 ms; kafle kosztują 0,06 ms GPU, 11_rpg - 8 paczek. Na poziomie paczek zysk ≈ koszt. Test `tests/occlusion_tests.cpp`.
- Silnik, daleka kaskada cieni słońca z poprzedniej klatki (`ENGINE_SHADOW_FAR_INTERVAL`, domyślnie 2 - co druga klatka świeża, 1 - zawsze): mapa ostatniej kaskady zostaje, gdy nowe odbiorcy mieszczą się w jej starym obszarze (z zapasem), a słońce prawie się nie obróciło; świeża daleka kaskada bierze casterów z takim zapasem, żeby dało się ją użyć ponownie przy ruchu kamery. 08_game bez VSync: cienie 1,44 -> 1,14 ms i 1,21 -> 0,99 ms (dwa widoki testowe), GPU klatki 4,6 -> 4,3 ms; 11_rpg autoplay - 50% klatek z ponownym użyciem.
- Silnik, ekstrakcja paczek: materiał paczki ustalany w równoległym kroku ekstrakcji; encje, które dopiero potrzebują materiału, idą do listy na wątek i są obsługiwane po kolei potem (`ekstrakcja.materiały` 0,31 -> 0 ms, `RenderExtractionSystem` 1,07 -> 0,87 ms).
- 08_game: `GAME08_FOREST_ALL=1` - las na całym terenie (ok. 20 x 20 km): 60 000 drzew, 30 000 krzewów, 60 000 kęp trawy (razy `GAME08_FOREST`) - scena do testów odrzucania obiektów. Pierwszy pomiar (210 tys. encji): 30 fps, ograniczenie CPU - systemy przechodzące co klatkę wszystkie encje (`TransformSystem` 2,9 ms, `LightSystem` 2,0 ms, `TerrainSystem` 1,8 ms, `TerrainPlacementSystem` 1,7 ms, aktualizacja encji); GPU 11,8 ms.
- Silnik, impostory dalekich drzew (`object/impostor.h`): od zadanej odległości drzewo to 7 prostokątów (3 pionowe płaszczyzny co 60° z osobną każdą stroną + poziomy z widokiem z góry) z wypieczonym obrazem modelu. `addStaticModelImpostor(engine, model, {.distance = ...})` wypieka przy wczytywaniu atlas koloru i normalnych (`Renderer::bakeImpostor` - rzut prostokątny z 7 kierunków do atlasu 4 x 2, shader `impostor_bake`) i dopisuje impostor jako ostatni poziom LOD (część 0 - impostor z własnym materiałem, `MeshLod::material`; reszta części - nie rysuj). Normalne w atlasie sprawiają, że deferred oświetla impostor jak prawdziwe drzewo (pora dnia, cienie). Tekstury: podwójna rozdzielczość uśredniana, kolor rozlany poza obrys, własne mipmapy z zachowaniem pokrycia alfy (`impostorMips` - bez tego korona z daleka chudnie), `Renderer::loadTextureFromRgba8Mips`. Wypiekanie ok. 140 ms na gatunek (odczyt z GPU przez pamięć `HOST_CACHED` - wcześniej sam odczyt trwał 650 ms; z tej pamięci korzysta też `ENGINE_SCREENSHOT`). `ENGINE_IMPOSTOR_DUMP=<katalog>` - atlasy do PNG. Test `impostor_tests`.
- 08_game: impostory drzew od 300 j. (zamiast poziomu od 450 j.). Bez VSync: widok testowy GPU 5,4 -> 4,6 ms (cienie 1,74 -> 1,40 ms, G-Buffer 1,83 -> 1,45 ms), klatka CPU 5,6 -> 4,8 ms; widok z góry GPU 5,05 -> 4,1 ms, klatka 5,2 -> 4,3 ms. `GAME08_IMPOSTOR=<odległość>`, 0 - bez impostorów.
- Modele statyczne 3DS: liście z teksturą alfa (materiał nieprzezroczysty) rysowane z progiem alfy w G-Bufferze zamiast mieszania w przebiegu przezroczystych - jak liście glTF. Wcześniej były jaśniejsze i bledsze od otoczenia (bez odwracania normalnej tylnej strony, inne oświetlenie i mgła niż w deferred), co raziło obok impostorów i dębów. Koszt GPU bez zmian. Cienie materiałów dwustronnych mają teraz próg alfy jak G-Buffer (`shadowAlphaCutoff`).
- Silnik, komórki renderu testują też obszar odbiorców kaskady: komórka poza kadrem idzie do cieni tylko, gdy jej cień może paść na wycinek widoku tej kaskady (otoczka w płaszczyźnie mapy cieni i najgłębszy odbiorca - ten sam test co dla pojedynczych paczek w rendererze, przeniesiony do `render/shadow_receivers.h`; `ShadowCullVolumes::sunReceivers`). Dane są z poprzedniej klatki, więc zapas jest większy (10% mapy, 10% szerokości kaskady w głębokości), a po szybkim ruchu kamery (obrót > 3 stopnie, przesunięcie > 2% najmniejszej kaskady - `ShadowCullVolumes::receiversUsable`) komórki w tej klatce testują same kwadraty kaskad - bez znikających na klatkę cieni przy obrocie myszą. Las 08_game: komórki "tylko cieni" 90 -> 47 (widok z góry 143 -> 50), odwiedzane encje 12 993 -> 11 739 (13 001 -> 9 200), ekstrakcja 1,13 -> 0,93 ms w widoku z góry. Klatka bez zmian (ok. 5 ms) - scena jest teraz ograniczona przez GPU. Zrzuty identyczne (południe, rano i wieczór).
- Silnik, odrzucanie całych grup obiektów (`scene/render_cells.h`): nieruchome modele (`MeshComponent::stationary` - ustawia je `spawnStaticModel`) są pogrupowane w komórki 80 x 80 j. z granicami wszystkich obiektów (z poziomami LOD). Co klatkę test komórki zamiast każdego obiektu: w kadrze - normalnie, poza kadrem, ale w kwadracie którejś kaskady słońca albo w zasięgu światła lokalnego z cieniem (`Renderer::shadowCullVolumes`, z poprzedniej klatki, 10% zapasu) - tylko do cieni, dalej niż najdalszy poziom LOD obiektów albo poza wszystkim - pomijana bez zaglądania do obiektów. Przesunięcie obiektu z komórki zgłasza `TransformSystem` (`Scene::markRenderCellsMoved`) - obiekt wraca wtedy do zwykłej ścieżki; komórki budowane od nowa po zmianie listy encji (`Scene::structureVersion`). Przy okazji: G-Buffer nie miał odrzucania obiektów poza kadrem - rysował też to, co za kamerą. Teraz paczka poza kadrem (granice poza stożkiem widoku) staje się paczką tylko do cieni (`shadowOnly`), bez cienia - znika. Las 08_game: G-Buffer 7 594 -> 5 194 paczek (widok z góry: 9 518 -> 3 645), GPU G-Buffera 2,15 -> 1,82 ms (2,45 -> 1,55 ms), klatka CPU 5,6 -> 5,2 ms (6,2 -> 4,9 ms). Zrzuty identyczne (także przy niskim słońcu - cienie drzew spoza kadru zostają). `ENGINE_RENDER_CELLS=0`, `ENGINE_FRUSTUM_CULL=0` - porównania.
- Modele statyczne: korzeń modelu (`spawnStaticModel`) niesie od razu pierwszą część, kolejne części to dzieci - model z jedną częścią to jedna encja (dawniej korzeń bez siatki + encja na część). Las 08_game: 30 148 -> 16 638 encji, `TransformSystem` 0,35 -> 0,12 ms. Zwracany korzeń ma teraz `MeshComponent`.
- Silnik: zrzut ekranu z poziomu silnika - `ENGINE_SCREENSHOT=plik.png` (+ `ENGINE_SCREENSHOT_TIME=<s>`, domyślnie 8): gotowy obraz swapchaina kopiowany do bufora hosta i zapisany jako PNG (`saveImageRgbaPng`, SDL3_image), log "Zrzut ekranu zapisany". Działa niezależnie od tego, które okno jest aktywne - `spectacle -a` łapał okno, na którym akurat pracował użytkownik.
- Silnik, płynne przejścia poziomów LOD (dithering): w strefie przejścia (`MeshComponent::lodFadeFraction`, domyślnie 15% odległości poziomu - wokół granicy) rysowane są oba poziomy z dopełniającymi się wzorami pikseli - poziom znikający ma `RenderPacket::lodFade = -t`, pojawiający się `t`, oba z tego samego szumu piksela (`shared/lod_fade.hlsl`, szum przeplatanego gradientu), więc każdy piksel ma dokładnie jeden poziom. Kamera w ruchu: stara siatka "rozpuszcza się" w nowej zamiast przeskoku; znikanie (poziom z pustą nazwą, np. trawa w oddali) też jest płynne. Cień rzuca tylko jeden z poziomów (przełączenie w połowie przejścia) - dithering w mapie cieni dawałby migoczący cień. Postęp przejścia zaokrąglany do 1/32, żeby przechodzące drzewa jednego gatunku dalej łączyły się instancingiem (bez zaokrąglenia 1 874 rysowania zamiast 1 578, klatka CPU +0,4 ms). Las 08_game: ok. 400 paczek w strefach przejścia, koszt niemierzalny (klatka 6,4 ms z przejściami i bez). Push constants materiału: pole `lodFade` w miejsce wypełnienia. `ENGINE_LOD_FADE=0` - przeskok jak dawniej. Test wyboru poziomu i strefy w `mesh_lod_tests`.
- Silnik, poziomy szczegółów (LOD) dla obiektów w oddali. `MeshComponent::lods` - od zadanej odległości od kamery paczka bierze uproszczoną siatkę (albo, z pustą nazwą, obiekt znika); ten sam poziom dostają ekran i mapy cieni. Siatki poziomów liczy `buildMeshLod` (`core/mesh_lod.h`): siatka jest dzielona na spójne kawałki, małe (kartki liści - do 8 trójkątów) są przerzedzane i powiększane o 1/sqrt(ułamka), więc korona zasłania tyle samo; duże (pień, gałęzie) - grupowanie wierzchołków w komórkach, drobne gałązki znikają. Siatki z mniej niż 300 kartkami nie są przerzedzane (duże liście dębu po powiększeniu wyglądały jak talerze). Modele statyczne trzymają kopię siatki w pamięci (`StaticModelPart::cpuMesh`), `addStaticModelLods(engine, model, poziomy)` buduje poziomy, `spawnStaticModel` kopiuje je do komponentów. Kamera jest teraz wyciągana przed paczkami (`CameraExtractionSystem` przed `RenderExtractionSystem`), więc LOD liczy się z pozycji z tej samej klatki. `ENGINE_LOD=0` - pełne siatki, `ENGINE_LOD_SCALE=<x>` - mnożnik odległości. Test `mesh_lod_tests`.
- 08_game, LOD lasu (`forest.cpp`): drzewa od 70/180/450 j. (kartki 50/25/10%, pień coraz prościej - np. drzewko.3DS 18 400 -> 7 800 -> 3 800 -> 1 600 trójkątów), krzewy od 60/180 j. i znikają od 600 j., trawa znika od 500 j. Bez VSync, widok testowy: GPU 15,3 -> 5,3 ms (cienie 5,5 -> 1,4 ms, G-Buffer 8,1 -> 2,0 ms), klatka 15,4 -> 6,0 ms (65 -> 167 fps) - teraz ogranicza ją CPU. Zrzuty z LOD i bez - las wygląda tak samo z góry i z ziemi. `GAME08_LOD=0` - bez poziomów.

- Render, instancing: kolejne paczki z tą samą siatką i tym samym materiałem (drzewa jednego gatunku, trawa, domy Osadników) rysowane jednym poleceniem z wieloma instancjami - w G-Bufferze i w mapach cieni. Macierze obiektów idą do bufora instancji klatki (binding 3 setu 0, `StructuredBuffer` w `shared/globals.hlsl`), shader wierzchołków bierze je przez `objectModel(SV_InstanceID)` (`shared/instancing.hlsl`); push constants mają nowe pola `instanceBase` i `useInstances` (`push_constants.h`, `material_push.hlsl`, `shadow_push.hlsl`). Grę nic to nie kosztuje - łączy samo sortowanie, które już było. Las 08_game (16 543 paczki): polecenia rysowania G-Buffera 16 543 -> 1 516, cieni 7 480 -> 506, nagrywanie G-Buffera 3,3 -> 2,7 ms CPU, cieni 1,8 -> 1,4 ms; GPU G-Buffera 8,6 -> 8,1 ms. Klatka 15,9 -> 15,4 ms - scena jest ograniczona przez GPU, a las to ok. 11,5 ms GPU (bez lasu klatka 3,6 ms) - koszt to trójkąty drzew bez LOD, nie liczba poleceń. Osadnicy: 804 paczki = 223 rysowania, klatka 1,5 -> 1,3 ms. Obraz taki sam (porównanie zrzutów), walidacja z synchronizacją czysta. `ENGINE_INSTANCING=0` - rysowanie pojedynczo (porównania).

- Silnik, duże sceny (las 08_game: 13 500 roślin, ok. 30 000 encji, bez VSync): klatka 23,4 -> 15,3 ms (43 -> 65 fps). CPU przygotowania sceny 14,5 -> 3,0 ms, GPU cieni 9,2 -> 5,3 ms.
  - Szybkie sloty komponentów w `Entity` (`detail::FastComponentTypes`: siatka, teren, światło, przyklejenie do terenu, kamera): wskaźnik zapamiętany przy `addComponent`, `getComponent<T>` dla tych typów to jeden odczyt zamiast listy z `dynamic_cast` - systemy pytają o nie każdą encję co klatkę, a prawie zawsze odpowiedź brzmi "nie ma". Wynik jak dotąd (klasa pochodna też pasuje, wygrywa ostatnio dodany). LightSystem 2,46 -> 0,11 ms, materiały ekstrakcji 3,53 -> 0,35, TerrainSystem + TerrainPlacementSystem 4,1 -> 0,3.
  - `TransformSystem`: macierz świata liczona tylko po zmianie położenia/obrotu/skali albo macierzy rodzica (`TransformComponent::worldCache`, `worldVersion` - także encja wyłączona na jakiś czas widzi, że rodzic się przesunął), poddrzewa korzeni równolegle na puli wątków (od 2048 encji). 3,0 -> 0,48 ms.
  - Cienie słońca: caster jest rysowany w kaskadzie tylko, gdy jego cień może trafić w odbiorców tej kaskady - wycinek widoku kamery (z mieszaniem 10% poprzedniej kaskady, jak w `shadow_pcf.hlsl`) rzucony na płaszczyznę mapy cieni (otoczka wypukła + 16 tekseli zapasu) i nie dalej od słońca niż najdalszy odbiorca (`CascadeReceivers`, `shadowReachesReceivers`). Kwadrat kaskady jest opisany na kuli wokół wycinka, więc wcześniej rysowały się też drzewa z jego rogów i zza kamery. Obraz taki sam (porównanie zrzutów w południe, przy niskim słońcu i z drugiej strony mapy - różnią się tylko klatki animacji). `ENGINE_SHADOW_RECEIVER_CULL=0` - stare zachowanie do porównań. Osadnicy: cienie 0,26 -> 0,20 ms, klatka 1,6 -> 1,5 ms; 11_rpg: cienie 2,39 -> 2,17 ms.
- 08_game: gęsty las (`examples/08_game/forest.cpp`) - drzewa, krzewy i trawa z modeli 11_rpg (dąb glTF, drzewka 3DS, krzaczek, zestaw `plants.gltf`, trawa 3DS), 13 500 roślin w kępach z szumu, tylko na lądzie i łagodnych zboczach, z wolnym placem wokół obiektów mapy; trawa bez cieni. `GAME08_FOREST=<mnożnik>` (0 - bez lasu), `GAME08_CAM=x,y,z,celX,celY,celZ` - kamera w stałym miejscu (pomiary, zrzuty); log "Kamera: GAME08_CAM=..." podaje bieżącą. Scena testowa wydajności: 43 fps bez VSync, CPU 23 ms (ekstrakcja paczek 14,5 ms), GPU 19 ms (cienie 9,1 ms, G-Buffer 8,1 ms).
- Silnik: `ENGINE_NOVSYNC=1` - bez synchronizacji pionowej niezależnie od ustawień gry (pomiary GPU: z VSync karta obniża zegary, czasy przebiegów są zawyżone i mniej pracy często ich nie skraca).
- Render, teren w kaskadach cieni (sprawdzone, bez zmian w kodzie): ograniczenie teselacji terenu do teksela kaskady i odrzucanie łat poza kaskadą nic nie dają (1,40 -> 1,38 ms w 08_game bez lasu) - ekran teseluje teren grubiej (ok. 2,5 m) niż teksele kaskad (0,07-0,65 m). Z lasem teren to 0,65 ms z 9,1 ms cieni; resztę biorą siatki roślin w dalekich kaskadach (kaskada 3 - 5,6 ms).

## 0.9

- Budowanie, optymalizacje całego programu (opcje CMake w `cmake/ProjectSettings.cmake`, domyślnie wyłączone): `ENGINE3D_LTO=ON` - optymalizacja przy łączeniu (kompilator widzi całą bibliotekę naraz), `ENGINE3D_PGO=generate|use` - optymalizacja z profilu zebranego skryptem `tools/pgo_train.sh` (Osadnicy, RPG, plac fizyki, kosmos i testy - ok. 8 min). Pomiar (Release, GCC 16): klatka Osadników z 1000 osadnikami bez VSync 1,90 -> 1,66 ms (LTO) -> 1,61 ms (PGO+LTO), update gry 0,78 -> 0,71 ms; `space_tests` 135 -> 133 s; krok fizyki (ściana 600 skrzyń, stos 1500 ciał) bez zmian - gorące pętle to już ręczny SIMD. Koszt: przebudowa po zmianie jednego pliku 4 -> 13 s, dlatego codzienny build zostaje bez nich, a paczka wydania (`tools/build_release.sh`) buduje z LTO (bez PGO - inna wersja GCC w kontenerze i brak karty graficznej do treningu).
- Render, ocena pomysłów z listy optymalizacji: pierwszy pomiar (CPU renderu ok. 0,9 ms, culling 0,03-0,05 ms, "SIMD culling i GPU-driven nic nie dadzą") był zrobiony z VSync i w widoku bez obiektów - nieważny dla dużych scen. Z lasem 08_game (16 500 paczek) CPU ekstrakcji to 14,5 ms, a GPU cieni 9,1 ms - te pomysły (instancing, culling, rzadsze dalekie kaskady, LOD) wracają na listę, patrz `przyszlosc.md`.
- Fizyka, szeroka kopia drzewa AABB do zapytań (BVH 4-kierunkowe, `AabbTree::prepareQueries`, `PhysicsWorld::prepareQueries`): drzewo binarne spłaszczone do węzłów po 4 dzieci z pudłami w kolumnach - jedna instrukcja SSE sprawdza 4 pudła, drzewo dwa razy płytsze, węzły w kolejności schodzenia; promień odwiedza bliższe dzieci najpierw. Wyniki identyczne jak z drzewa binarnego (test w `physics_tests`), zmienia się tylko kolejność. 1000 liści: zapytanie 310 -> 76 ns, promień 710 -> 243 ns; 100 000 liści: 2,5 -> 0,5 µs i 5,2 -> 1,4 µs. Przebudowa ok. 20 ns na liść, więc woła ją właściciel przed serią zapytań: siatka trójkątów (raz), tłum (rozpychanie i `forEachNear`), faza szeroka, gdy przebudowanych ciał jest co najmniej 1/16. Po zmianie drzewa zapytania idą drzewem binarnym do następnej przebudowy. Krok fizyki bez zmian (wynik bit w bit ten sam), Osadnicy: rozpychanie 0,065 -> 0,06 ms na klatkę.
- Fizyka, pamięć kolizji par (`PhysicsWorld::contactCaching`, jak "persistent contact manifold" w PhysX): para z pudłem, która od ostatniego pełnego testu przesunęła się względem siebie o mniej niż 5 mm (i 5% grubości cieńszego kształtu) i obróciła o mniej niż 0,01 rad, nie liczy kolizji od nowa - punkty kontaktu zapamiętane jako zaczepienia na obu ciałach jadą za nimi, a głębokość liczona jest z bieżącego położenia. Pełny test co najmniej raz na krok (`cacheRefreshSubsteps = 4`) - bez tego zamrożone punkty leżących na sobie skrzyń przesuwały ścianę w bok (22 cm w 5 s). Pamięć pamięta też parametry kształtów, więc podmiana kształtu albo slotu ciała jej nie zmyli. Ściana 600 skrzyń bez usypiania, 1 wątek: krok 7,2 -> 5,8 ms; stos spadających ciał bez zmian (pary są w ruchu). Wynik nie jest bit w bit taki sam jak z pełnym testem (ściana po 5 s: średnie położenie różni się o mniej niż 1 mm). Test `contactCache`; 12_physics: `PHYS_CACHE=0` - pełny test zawsze. Sprawdzone i odrzucone: obcinanie ściany pudła w 2D (jak Box2D) i bez dzielenia modulo - bez mierzalnego zysku (koszt to rozgałęzienia, nie arytmetyka).
- Fizyka, solver SIMD: ciała paczki pobierane z osobnej, zwartej tablicy wierszy (`PhysicsWorld::wideBodies_` - 16 liczb = jedna linia pamięci podręcznej: prędkości, 1/masa, tensor I^-1) i transponowane w rejestrach (AVX2: 8 x 8, SSE: bloki 4 x 4) zamiast 16 pojedynczych odczytów na ciało z dużej struktury `RigidBody`. Prędkości wracają do `bodies_` po każdej iteracji, a wczytywane są od nowa, gdy w świecie są przeguby albo kontakty bez koloru. Wynik bit w bit ten sam (`wideSolver`, teraz z łańcuchem na przegubach; log PHYS_TEST identyczny). Solver kontaktów, 1 wątek, AVX2: ściana 1,33 -> 0,97 ms, stos 1,70 -> 1,18 ms (SSE: 2,16 -> 1,77 ms); krok ściany ok. 6,9 -> 6,4 ms, stosu 10,6 -> 9,9 ms.
- Fizyka, przygotowanie kontaktów szybsze o ok. 30%: kontakty z poprzedniego kroku (ciepły start) szukane jednym wspólnym przejściem dwóch posortowanych list zamiast `unordered_map` budowanej w każdym podkroku - kontakty z terenem są teraz wplecione między pary ciał (`detectContacts`), więc lista jest zawsze posortowana kluczem pary; kierunki tarcia liczone raz na kontakt zamiast na każdy punkt; masa efektywna wzorem `(r x d) . I^-1 (r x d)` (tożsamość iloczynu mieszanego, o jeden iloczyn wektorowy mniej - wynik różni się tylko zaokrągleniami). Ściana 600 skrzyń, 1 wątek: przygotowanie 2,58 -> 1,91 ms, pamięć kontaktów 0,30 -> 0,17 ms, krok ok. 7,5 -> 6,8 ms; stos 1500 ciał: przygotowanie 1,87 -> 1,27 ms, krok 11,3 -> 10,6 ms; na wątkach ściana 3,64 -> 3,33 ms, stos 6,17 -> 5,78 ms. Test `warmStartTerrain` (rząd skrzyń na terenie: dopasowane wszystkie punkty, także z terenem).
- Silnik, wykrywanie możliwości procesora w czasie działania (`engine/core/cpu_features.h`, `cpuFeatures()`): SSE4.1, AVX, AVX2, FMA, AVX-512 - wypisywane w logu startu ("Silnik gotowy (procesor: ...)"). `ENGINE_SIMD=sse` wyłącza warianty AVX (porównania). Program dalej kompilowany dla zwykłego x86-64 - działa na każdym procesorze.
- Fizyka, solver kontaktów SIMD w wariancie AVX2: paczki po 8 kontaktów, na procesorze z AVX2 liczone jednym rejestrem 256-bitowym, na starszym dwiema połówkami SSE. Obliczenia napisane raz (`contact_solver_wide_kernel.inl`) i skompilowane dwa razy - wersja AVX2 w `#pragma GCC target("avx2")`, wybór w `PhysicsWorld::wideLanes()` (`simdLanes`: 0 - wg procesora, 4 - zawsze SSE). Bez FMA, więc wynik bit w bit taki sam jak SSE i zwykły solver (test `wideSolver` porównuje trzy warianty). Ściana 600 skrzyń, 1 wątek: solver 1,89 -> 1,21 ms, krok 7,6 -> 6,95 ms; stos 1500 ciał: solver 2,09 -> 1,57 ms, krok 11,4 -> 10,7 ms; na wątkach ściana 3,85 -> 3,5 ms. 12_physics: `PHYS_SIMD=4` - wariant SSE do porównań.

- Fizyka, para kapsuła-pudło liczona w układzie pudła: odcinek kapsuły przenoszony raz, rzut punktu na pudło to obcięcie współrzędnych (dawniej 6 kolejnych rzutów w świecie, każdy z 3 iloczynami i dzieleniem - połowa czasu pary). 286 -> 152 ns; stos 1500 ciał, jeden wątek: detekcja 6,0 -> 5,1 ms, krok 11,4 -> 10,2 ms. Punkty i głębokości jak dotąd; normalna różni się tylko, gdy środek kuli końca kapsuły leży na samej powierzchni pudła (kierunek z wektora o długości ~0 - w obu wersjach szum).
- Fizyka, poprawka `PhysicsWorld::raycast` po terenie: marsz stałym krokiem 0,25 pomijał końcówkę promienia krótszą niż pół kroku - promień koła auta (0,78) kończył na 0,75 i ziemi tuż przed końcem zasięgu "nie widział" (przednie koło co kilka klatek traciło kontakt; test auta w 12_physics). Teraz równe kroki z ostatnią próbką na końcu promienia. Test w `raycasts`.
- Testy UI 12_physics (`PHYS_TEST`) i 13_space (`SPACE_TEST`): w trybie testu każda klatka to stały krok 1/60 s (jeden krok fizyki), niezależnie od FPS. Kroki testów są liczone w klatkach, a czas symulacji zależał od tempa rysowania (75 Hz, zacięcia) - auto, domino i "ster D" losowo nie przechodziły. Teraz kolejne przebiegi dają identyczne liczby.

- 12_physics, domino: kostki znów mogą zasypiać (wcześniej `canSleep = false`, bo "sen ucinał łańcuch w połowie"). Prawdziwa przyczyna urywania się fali to nie sen: obrotowe ramię odrzucało jedną z kul, która toczyła się ~12 j. po gładkiej ziemi i jeszcze przed popchnięciem przewracała kilka kostek przy drugim łuku - fala dochodziła do 26 z 42 i stawała (tak samo bez snu, tylko rzadziej). Ramię ma teraz niski płot (pierścień 30 segmentów, promień 7 - ramię 5 j. plus kapsuła ułożona wzdłuż niego nie dociskają już kul do płotu). Domino zasypia całe przed popchnięciem i przewraca się do końca (domino przeszło we wszystkich 15 przebiegach PHYS_TEST z płotem); nowe sprawdzenie "przed popchnięciem wszystkie kostki stoją nietknięte". Test silnika `sleepingDomino` (`physics_tests`): uśpiony rząd, słabe popchnięcie budzi kolejne kostki.

- Fizyka, faza szeroka: trwała lista par grubych AABB (`broadPairs_`, jak "move buffer" w Box2D) zamiast zapytania drzewa przez każde ruchome ciało w każdym podkroku - o nowe pary pyta drzewo tylko ciało, którego liść się przebudował (w stosie 1500 ciał kilkanaście na klatkę zamiast 6000 zapytań), każda para raz. Zapytania, przegląd listy i faza wąska na wątkach w paczkach, scalanie po kolei - ten sam wynik na jednym wątku i na wielu. Stos 1500 kul, kapsuł i pudeł, jeden wątek: detekcja 18,8 -> 6 ms, krok 21,7 -> 11,5 ms; na wątkach 5,8 -> 5,7 ms. Test `broadphasePairs` (ciało w zwolnionym slocie, statyczne zmienione na dynamiczne, teleport, 1 wątek = 4 wątki).

- Fizyka, solver kontaktów SIMD (`engine/physics/contact_solver_wide.cpp`, `PhysicsWorld::simdSolver`, domyślnie włączony od 64 kontaktów): kontakty kolorowane i pakowane po 4 w układzie SoA (rejestr SSE trzyma tę samą wielkość z 4 kontaktów), prędkości ciał paczki pobierane raz i zapisywane z powrotem tylko ciałom dynamicznym; działa też na jednym wątku. Wynik bit w bit taki sam jak zwykły solver z kolorowaniem (test `wideSolver`). Ściana 600 skrzyń, 1 wątek: solver 7,2 -> 1,8 ms, krok 13,9 -> 8,6 ms; na wątkach krok 4,4 -> 3,6 ms. 12_physics: `PHYS_SIMD=0` - zwykły solver do porównań.

- Fizyka, para pudło-pudło: test osi rozdzielających na wspólnej macierzy cosinusów osi (`R = A^T B`, test OBB Gottschalka) zamiast 6 iloczynów skalarnych i rzutu na każdą z 15 osi, obcinanie ścian na tablicach zamiast `std::vector` (5 alokacji na parę w każdym podkroku), osie pudła i jego AABB z macierzy obrotu, kontakt spekulacyjny pudeł bez kopiowania kształtów. Para: 635 -> 328 ns; detekcja ściany 600 skrzyń 5,0 -> 3,1 ms. Poprawka: punkt kontaktu krawędź-krawędź to środek między najbliższymi punktami obu krawędzi - dawniej koniec krawędzi wybierał znak iloczynu, który w teorii wynosi zero (zaokrąglenia), i punkt wypadał nawet 0,4 obok miejsca styku. Test `boxEdgeEdgeContact`.

- Fizyka, wydajność: tensor bezwładności w świecie liczony raz po zmianie orientacji (`RigidBody::invInertiaWorld`, `Matrix3` w core/math.h) zamiast dwóch obrotów kwaternionem przy każdym "I^-1 razy wektor"; przygotowanie kontaktów na wątkach (liczenie równolegle, impulsy ciepłego startu i zdarzenia na jednym wątku); szybszy `rotateVector` (rozpisany wzór zamiast dwóch iloczynów kwaternionów). Ściana 600 skrzyń: krok 27,8 -> 15,8 ms (1 wątek), 12,4 -> 4,5 ms (wątki); 12_physics `PHYS_STRESS=1500`: z 7 kl./s do limitu 75 kl./s.
- Fizyka, nowe: `PhysicsWorld::shiftOrigin(przesunięcie, prędkość)` - przesunięcie początku układu dla dużych światów (ciała, drzewo AABB, woda, pamięć kontaktów; z prędkością - zmiana układu odniesienia), `setGravityField` - grawitacja zależna od miejsca (planety, pływy), `applyDrag` / `applyDragAt` - opór powietrza z wiatrem. Testy `originShift`, `gravityField` (orbita kołowa), `airDrag` (prędkość graniczna, wiatr).
- 13_space korzysta z nich: bańka przesuwana `shiftOrigin`, pływy odłamków i zaparkowanego stopnia z pola grawitacji (liczone w każdym podkroku, względem statku), opór odłamków `applyDrag`. `SPACE_TESTS_ONLY=<grupa>` w `space_tests` - tylko wybrane testy.

- Silnik, matematyka: wektor 3D to szablon `Vec3T<T>` (`core/math.h`) - `Vec3` = float, `DVec3` = double (13_space nie ma już osobnej implementacji w `dvec3.h`, tylko alias i działania orbitalne). Operatory `+ - * /`, `+= -= *= /=`, `==`, funkcje `dot/cross/length/lengthSq/normalize/lerp/mulPerAxis/distanceXZ/rotateY` dla obu typów, zamiana precyzji tylko jawnie (`vec3Cast<float>(d)`). Funkcje `add/subtract/multiply(Vec3, float)` usunięte - ok. 390 wywołań w silniku, przykładach i testach zamienionych na operatory; operatory z `physics_types.h` usunięte (są wspólne). Ten sam kod maszynowy co dotąd - szablon i inline nic nie kosztują.
- Silnik, wydajność: mnożenie macierzy 4x4 przez SSE (cała kolumna jedną instrukcją, ok. 2x szybciej: 10 -> 5,2 ns; wynik identyczny), macierz obiektu `composeTransform` ze wzoru zamiast 4 mnożeń macierzy (`TransformComponent::getLocalMatrix`, każda encja w każdej klatce: 78 -> 22 ns, różnica wyniku < 5e-7).

- Skydome, chmury nad górami: wysokość chmur z mapy (`"cloudHeight"` w sekcji `skydome`), a bez niej 1500 jednostek nad najwyższym szczytem terenu (`Terrain::maxHeight`; 08_game: 2780 zamiast 1500 przy górach do 1280). Warstwy chmur prawie płaskie (promień krzywizny 60x zamiast 12x wysokości) - dalekie chmury ściskają się w gęsty pas przy horyzoncie, gęstość w oddali przechodzi płynnie w średnią (bez migotania szumu), chmury zasłania kula ziemi (poziom 0, ta sama krzywizna) - z wysoka schodzą aż do opuszczonego horyzontu terenu (dawniej z gór leżały na terenie, a po pierwszej poprawce urywały się na poziomie oczu); dalekie bledną w powietrzu.
- Skydome, noc: delikatne nocne światło otoczenia (poświata księżyca i gwiazd) - `SkydomeConfig::nightAmbient` (domyślnie 0,12 zamiast 0,065; w mapie `"nightAmbient"`), jaśniejsza, chłodna barwa nocnego otoczenia; scena w nocy nie jest już czarna. 08_game: nocna mgła w kolorze poświaty zamiast czerni.
- Mgła wolumetryczna w nocy: `Engine::setFogColor` ustawia też kolor mgły wolumetrycznej z mapy - gra przyciemnia kolor mgły w nocy (08_game: z siły światła otoczenia), a wolumetryczna miała stały, dzienny kolor z mapy i w ciemności świeciła jasnym pasem (wyglądała na dużo gęstszą niż w dzień).
- 08_game, mapy `demo`, `losowa`, `przyklad`, `wyspa`: słabsza mgła odległościowa (od 400 do 6000 zamiast 150-3500, gęstość 0,55 zamiast 0,83) i mocniejsza wolumetryczna (`volumetricDensity` 0,005 zamiast domyślnych 0,002) - mgła gęstnieje w dolinach i przy ziemi, a widok w dal jest czystszy.
- Mgła: osobny przełącznik mgły wolumetrycznej z mapy `Engine::setVolumetricFogEnabled` (dotąd nie dało się jej wyłączyć - zostawał gęsty pas mgły przy ziemi). 08_game: w ustawieniach dwa ptaszki - "Mgla odleglosciowa" i "Mgla wolumetryczna (przy ziemi)" (zapisywane w stanie gry), `GAME08_NOVFOG=1`.

- Teren teselowany, "schodki" w oświetleniu (08_game): normalna liczona różnicami wysokości w odstępie 0,5 jednostki - mniej niż teksel mapy wysokości, więc światło zmieniało się skokami co teksel. Teraz `terrainNormalAt` (`shared/terrain_height.hlsl`): różnice centralne na odległość jednego teksela, tą samą funkcją wysokości co położenie wierzchołka.
- Teren, szczeliny na granicach LOD przy teselacji: shader terenu (i cieni terenu) liczy podział każdej krawędzi osobno - z jej długości i odległości jej środka od kamery (`terrainEdgeTess` w `shared/terrain_height.hlsl`), a nie jeden współczynnik na węzeł zależny od jego LOD. Wspólna krawędź sąsiadów o różnym LOD była z jednej strony pocięta na kilka kawałków podniesionych do terenu, z drugiej nie - powstawały trójkątne dziury. Pełna teselacja do odległości przejścia na LOD1 (`tessellationDistance` w push constants, z `setLodDistanceScale`), dalej maleje z kwadratem odległości (w oddali jak dawniej - bez dodatkowych trójkątów). Tablica tekstur dostępna też w kontroli teselacji (`descriptor_layouts`).
- Teren: `Terrain::setLodDistanceScale` - jak szybko teren upraszcza się z odległością od kamery (mnożnik odległości przejść LOD, 0,1..10; większy - szczegóły sięgają dalej). 06_terrain: `[` / `]` (krok x1,25), wartość w napisach debug (`B`), `TERRAIN06_LOD=<mnożnik>`.
- 06_terrain: `L` - siatka (same krawędzie trójkątów: granice węzłów LOD, gęstość siatki, teselacja; `Engine::setWireframeEnabled`), do zrzutów `TERRAIN06_GEN=1..4` (start od razu z danym generatorem terenu) i `TERRAIN06_WIREFRAME=1`.

### 13_space "Szlak Orbitalny"

- Silnik, materiały dwustronne: `Material::cullMode = CullMode::Disabled` działa teraz także dla zwykłych siatek w przebiegu G-Buffera (dotąd wspólny potok zawsze odrzucał tylne ściany - ustawienie działało tylko przy własnym shaderze materiału). Renderer ma drugi wariant potoku G-Buffera bez odrzucania ścian (`gbufferDoubleSidedPipeline_`, paczka `RenderPacket::doubleSided`, `MaterialInstance::isDoubleSided`), a shader G-Buffera (`shadeGBuffer`, `SV_IsFrontFace`) odwraca normalną tylnej strony - jest oświetlona jak przednia, bez podwajania trójkątów w siatce. 13_space: spadochron widoczny od spodu (jedna warstwa czaszy, materiał dwustronny). `SPACE_START=chute` - lądownik na spadochronie nad Modrą (zrzuty).

- 13_space, HUD: czas pracy silnika krótkich zapłonów (poniżej 10 s) z dziesiątymi częściami sekundy, np. "0.4 s" - wcześniej korekty po ułamku m/s pokazywały "00:00" (panel manewru i "Razem" w edytorze).

- 13_space, planowanie od wybranego miejsca: gdy wybrany manewr ma 0 m/s (świeżo kliknięty na torze), guziki "Okrąg w Ap/Pe", "Hohmann", "Ustaw Ap/Pe" i "Zmień i" liczą od jego miejsca na zaplanowanym torze (w strefie ciała, w której wtedy jest statek; kliknięty przed strefą celu - od wejścia w nią) i zastępują go, wcześniejsze manewry zostają - wcześniej każdy guzik kasował plan i liczył od obecnej orbity (zgłoszenie: "Okrąg" przy Rdzy robił okrąg wokół Modrej). "Okrąg w Pe" przy torze w samą planetę daje dwa zapłony: podniesienie perycentrum na bezpieczną wysokość i okrąg. "Okrąg w Ap" na otwartym torze mówi, że apocentrum nie ma. Wysokość w panelu dotyczy ciała, od którego liczą guziki. Krok w teście UI.

- 13_space, mapa: można oddalić kamerę tak, że widać całą orbitę najdalszego ciała (Szron; limit 3,5 promienia jego orbity zamiast stałych 400 mln m). Tarcze ciał mają rozmiar z odległości od kamery (perspektywa), a nie z odległości do środka widoku, i rysują się od najdalszej - daleka Rdza nie przykrywa już Modrej, a gwiazda nie zalewa ekranu przy zbliżeniu; ciało, w którego środku jest kamera, nie jest rysowane. Planista: zapasowe szukanie chwili zapłonu w `refine` bierze tylko przylot w oknie tego przelotu, a strzał celuje w okno wokół znalezionego zbliżenia (Żar z orbity wstecznej). Narzędzie `space_plan_check` (`examples/13_space/tools/plan_check.cpp`): czy plan spod `O` dociera do celu w pełnym modelu - orbita zwykła i wsteczna, 4 cele, 4 chwile startu (teraz 31/32; nie dociera tylko Iskra z orbity wstecznej przy jednej chwili - tam tor poprawia korekta w locie).

- 13_space, poprawka: przelot `O` z orbity wstecznej (start na zachód, i = 180°) pokazywał powrót i uderzenie w Modrą zamiast toru na Rdzę. Plan ze stożkowych ledwo ucieka ze strefy (Modra ciągnie dalej za jej granicą), a `refine` z orbity parkingowej zmieniał tylko siłę zapłonu - dobry zapłon był 150-300 s później i o ok. 55 m/s mocniejszy. Gdy strzał chybia o ponad pół strefy celu, `refine` przegląda też chwilę zapłonu (do 1/4 obiegu) i szerszy zakres siły. Test w `transferTests`.

- 13_space, wydajność efemerydy: jeden odczyt wszystkich ciał naraz (`SolarSystem::absoluteStates`) i pamięć podręczna wątku ostatnich chwil w kroku Encke'a (`refine` ok. 190 zamiast 300 ms); efemeryda liczona w tle z wyprzedzeniem 60 dni (`prefetch`), blokada na jeden kawałek naraz, licznik pamięci (ok. 110 kB na 23 h gry, ok. 40 MB na rok); siatka projektów asysty planety na kilku wątkach; test UI (`SPACE_TEST=1`) planuje przeloty od razu, nie w tle (powtarzalność). Testy: pamięć efemerydy, prefetch = liczenie na żądanie.

- 13_space, wiele manewrów: kliknięcie na torze dodaje kolejny manewr - na obecnej orbicie albo na zaplanowanym torze za innymi manewrami (także w trakcie zapłonu poprzedniego); lista posortowana po czasie, autopilot `N` wykonuje wszystkie po kolei. Edytujemy wybrany manewr (uchwyty, panel), pozostałe mają znaczniki z numerem, czasem i Δv - klik wybiera, w panelu `<` `>` i "2 / 3"; "Usuń" kasuje tylko wybrany; przeciąganie przesuwa manewr między sąsiadami. W trakcie zapłonu prognoza liczy pierwszy manewr jako resztę zapłonu (wcześniej po chwili węzła pomijała go, a przed nią liczyła cały jeszcze raz). Poprawka: klik na torze w ogóle nie dodawał węzła (kliknięcie sprawdzane po wyzerowaniu stanu przeciągania). Testy: `multiNodeTests` (manewr dopisany w trakcie zapłonu, prognoza, wykonanie obu) i kroki w teście UI.

- 13_space, planety w pełnej grawitacji: planety, księżyce i gwiazda przyciągają się nawzajem (`sim/ephemeris.*` - całkowanie wszystkich ciał RK4 z krokiem 20 s, próbki położenia, prędkości i przyspieszenia, między nimi wielomian Hermite'a 5. stopnia; liczone kawałkami po 23 h na żądanie, wspólne dla kopii `SolarSystem` i bezpieczne dla wątków). Wyraz pośredni Encke'a jest teraz dokładnie przyspieszeniem ciała odniesienia (także gwiazdy) - zniknął skok przyspieszenia na granicy strefy (było 2-11%, jest 6·10⁻⁷), a lot w strefie ciała i w układzie nadrzędnym różni się po 20 000 s o ułamek metra (było 22-87 km). Dawny układ w pełnej grawitacji się rozpadał, więc: Perła 1100 km od Modrej (było 1600 - uciekała po 22 h), Popiół 350 km od Żaru i 2 razy cięższy (było 500 km - uciekał po 10 h), Grom 160 mln m od Zorzy (było 110 - rozbujał orbitę Rdzy o 35%). Orbity planet to lekko zmienne elipsy (Żar ±4%, Rdza ±5-6%), L1 150 km od Perły (wzór z ruchem planety, zagadnienie eliptyczne). Planista i autopilot: ocena asysty bierze tańszą z wersji planu (dopracowany / surowy) i najtańszą korektę (przed przelotem lub za nim, pełny model lub stożkowe), druga próba pół obiegu później, kara za długi wariant przelotu; okno dopasowania przelotu asysty węższe; druga korekta kursu w połowie drogi zawsze; wejście na orbitę z prawdziwego perycentrum (orbita chwilowa przy granicy strefy kłamała - autopilot robił okrąg na granicy strefy i uciekał); mapa rysuje ślad ciała z jego prawdziwych położeń. Asysta Perły opłaca się teraz w drodze na Żar (ok. 720 zamiast 790 m/s), na Rdzę już nie. Testy efemerydy (siły, stabilność 120 dni), spójności układów i nowe liczby; dokumentacja 1.20 i poprawki w 1.15-1.19, 3.8, 3.15-3.19.

- 13_space, porządki po przeglądzie: plan przelotu autopilota (asysta albo wprost + dopracowanie w pełnym modelu) liczy się w całości w tle (`Autopilot::asyncPlanning` - domyślnie wyłączone dla testów bez okna, gra włącza je w `SpaceApp::initialize`); mapa odświeża prognozę rzadziej przy dalekim celu (prognoza najwyżej ok. 10% czasu); podpisy Pe i Ap na mapie z próbek prawdziwego toru (pierwsze minimum / maksimum odległości), a nie z orbity chwilowej z początku odcinka. Sprawdzone i odrzucone: korekta w pełnym modelu (`correctionExact`) w ocenie kosztu asysty - znajdowała drogie rozwiązania lokalne i planista znów wybierał nieopłacalną asystę Gromu.

- 13_space, misja "Punkt L1 (Modra - Perła)": dolot do punktu Lagrange'a L1 (1381 km od Modrej, 219 km od Perły; `sim/lagrange.h` - równowaga przyciągań i obiegu z księżycem) i 10 minut w nim (bliżej niż 25 km, wolniej niż 10 m/s). Planista `toLagrange` (Hohmann do wysokości L1 w chwili, gdy punkt tam jest, dopracowany w pełnym modelu - `aimAtL1`, metoda Newtona) i `holdL1` (korekta: powrót do punktu za kwadrans); `O` w misji planuje przelot albo korektę, `J` - autopilot `AutoTask::Lagrange` (cała misja ok. 555 m/s). HUD: odległość, prędkość względem L1 i czas w punkcie; mapa: znacznik L1 (teraz i w chwili przylotu). `SPACE_START=lagrange`. Testy `lagrangeTests` (położenie, utrzymanie się w punkcie, niestabilność - odchylenie 1 km rośnie do 24 km w 4000 s, autopilot) i krok w teście UI. Dokumentacja 1.19 i 3.19.

- 13_space, pełna grawitacja: statek czuje wszystkie ciała naraz - metoda Encke'a (`sim/gravity.*`): stożkowa wzorem Keplera + odchyłka od pozostałych ciał całkowana RK4 (wzór Battina, rektyfikacja w każdym kroku, krok od 1/20 czasu obiegu do 1/50 czasu mijania ciała). Działa w locie (bańka), przy ziemi (grawitacja z pływami), na szynach (kroki Encke'a, strefa i wysokość sprawdzane po każdym kroku), dla czekającego stopnia i w prognozie toru (`trajectory_perturbed.cpp`, gęste próbki stanu). Wyraz pośredni z przyciągania wszystkich ciał w środku ciała odniesienia (planety na szynach nie czują się nawzajem - inaczej Modra pompowała mimośród orbity przy Rdzy). Prognoza toru zaburzonego to gęste próbki z każdego kroku (interpolacja Hermite'a; lot do Szronu: 5 odcinków zamiast ponad 300, zbliżenie 0,13 zamiast 12 ms, błąd poniżej 0,1 m). Decyzja "asysta czy wprost" w pełnym modelu (`Planner::exactCost`, zapas na korekty): Iskra przez Żar - tak, Szron przez Grom i Rdza przez Perłę - nie (na stożkowych obiecywały oszczędność, której w locie nie było). Planista liczy dalej na stożkowych, a plany dopracowuje metoda strzałów (`Planner::refine` - Levenberg-Marquardt na płaszczyźnie B, kara za przelot pod bezpieczną wysokością), korekty w locie `correctionExact`, perycentrum `refinePeriapsis`, okrąg `circularizeAt`. Autopilot: wyjście ze strefy z prognozy, drugi zapłon wejścia na orbitę, utrzymanie orbity (Popiół - niska orbita rozpada się od pływów Żaru w ok. 22 min), zejście do bazy szukane w pełnym modelu. Dokumentacja: 1.15 (jak to działa, co dało), 1.18 (przegląd metod: Euler, Verlet, RK4, RK45, Wisdom-Holman, wariacja stałych, regularyzacja - z pomiarami: przy kroku 60 s Encke 0,28 m, RK4 42 km, Verlet 380 km), 3.18 (co widać w locie); `SPACE_GRAVITY_REPORT=1 ./bin/space_tests` - tabela porównania.

- Przykład `13_space` trzystopniowa rakieta startuje z wyrzutni na Modrej, wchodzi na orbitę, czeka na okno startowe, leci na Rdzę, koryguje kurs, hamuje i ląduje na nogach; dodatkowy cel to księżyc Perła. Własny układ planetarny, ręczne sterowanie (SAS z 9 kierunkami, przyspieszenie czasu do x100 000, mapa orbit z edytorem manewrów, szybki zapis F5/F9) i autopilot pojedynczych etapów (L start, N manewr, K lądowanie) albo całej misji (J).
- Mechanika orbitalna (`sim/`, biblioteka `space_sim` bez okna i GPU, liczby `double`): propagacja Keplera na zmiennych uniwersalnych (elipsa i hiperbola), elementy orbity, zagadnienie Lamberta, strefy wpływu planet, prognoza toru przez kolejne strefy, planowanie przelotu z szukaniem okna startowego, korekty kursu, wzór Ciołkowskiego.
- Silnik fizyki: statek, odrzucone stopnie i odłamki to ciała w `PhysicsWorld`, który jest "bańką" wokół statku. Przy ziemi bańka stoi (grawitacja, kafle terenu jako siatki trójkątów, wyrzutnia, zaczepy = liny `Distance` z `breakForce`, ramię wieży na zawiasie z silnikiem, CCD), w locie spada swobodnie po orbicie Keplera (fizyka liczy ciąg, opór, obroty i zderzenia), a przy przyspieszeniu czasu zostaje sam wzór Keplera.
- Grafika: planety jako sześcian nadmuchany do kuli z kaflami LOD budowanymi w wątkach (te same kafle są koliderami), rozpraszanie w atmosferze, gwiazdy i słońce, dym i płomień silnika, HUD z kulą sztucznego horyzontu, mapa układu.
- Fizyka: solver kontaktów z kolorowaniem grafu kontaktów (`PhysicsWorld::parallelSolver` = `Coloring`/`Islands`/`Auto`): w jednym kolorze kontakty nie mają wspólnego ciała dynamicznego, więc liczą się równolegle także w jednej wielkiej wyspie (stos, ściana). 12_physics używa kolorowania, `PHYS_STRESS=<n>` - ściana n skrzyń: solver 2,3 ms zamiast 6,0 ms (wyspy) i 13,7 ms (jeden wątek). Test `coloredSolver` (ściana stoi, wynik identyczny na 1 i 4 wątkach).
- Rozpychanie tłumu (`Crowd`) metodą Jacobiego na drzewie AABB fizyki zamiast pełnego kroku solvera: każdy agent liczy swoje przesunięcie równolegle - Osadnicy, 418 jednostek: 0,29 ms (krok solvera 0,62 ms), zwykła gra ok. 0,27 ms.
- Rozpychanie tłumu na silniku fizyki: `Crowd` (engine/feature/ai) trzyma płaski `PhysicsWorld`, jednostki są w nim kulami, a jeden krok solvera rozsuwa przenikające się - o ustępowaniu decyduje masa (idący 8, stojący 1, pracujący kinematyczny, przeciskający się bez kolizji). Osadnicy: szukanie wrogów w pobliżu (`findEnemyUnitNear`, `findEnemySoldierNear`) przez drzewo AABB fizyki (`UnitCrowd::forEachUnitNear`) zamiast własnych kubełków. Krok fizyki tłumu liczy się na wspólnej puli wątków silnika (`Crowd::setTaskSystem`, Osadnicy podają `engine.getJobSystem()`, `PHYS_SINGLE_THREAD=1` - jeden wątek) z jedną iteracją solvera: ok. 0,3 ms/klatkę przy 218 jednostkach i x24 (dawne ręczne rozpychanie ok. 0,2 ms), 0,62 ms przy 418 jednostkach w ciasnym starcie.
- Szumy tylko z silnika: `ValueNoise::fbmTiled` (kafelkowalny szum - tekstura szczegółów gruntu w 13_space zamiast własnej kopii) i `noise::random01` (powtarzalna liczba losowa - odłamki rozbitego statku i gwiazdy na mapie 13_space zamiast `frac(sin(x)*43758)`). Osadnicy i RPG już wcześniej używały `ValueNoise` z silnika (teren, plamy tekstur, lasy).
- Skydome, chmury na stałej wysokości w świecie (nie "nad kamerą"): kamera może wlecieć między chmury i ponad nie; drugi przebieg `SkydomeClouds` (dodawany automatycznie, po scenie, czyta głębokość) rysuje chmury przed terenem - widziane z góry albo przed szczytem góry. Pas mgły nieba przy horyzoncie zwężony (zasłaniał chmury z wysoka). 06_terrain: `TERRAIN06_CAMY`.
- Skydome bez siatki kopuły: niebo to jeden trójkąt na cały ekran, kierunek patrzenia liczony dla każdego piksela - zniknęła czarna szczelina przy horyzoncie w narożnikach dawnej kopuły; pod horyzontem przygaszony dalszy ciąg zamglonego horyzontu (`domeScale` bez znaczenia).
- Skydome, nowe chmury: warstwy na wysokości o mocnej krzywiźnie (promień 12x wysokości chmur - układają się po łuku kopuły, maleją ku horyzontowi), cumulusy z grubością (trzy przekroje: spód, środek, wierzch) - kłębiaste cumulusy (fbm + gładki szum komórkowy `smoothWorley2`) z cieniem własnym i srebrzystym brzegiem pod słońce, wysokie cirrusy, chmury burzowe z ciemnymi płatami spodu i błyskawicami (`SkydomeConfig::storminess`, `cirrus`, `cloudHeight`; burza sama rośnie z zachmurzeniem i przyciemnia słońce), o zachodzie podświetlone na pomarańczowo. Szumy: `worley3` w `core/noise.h`, `worley2`/`smoothWorley2` w `shared/noise.hlsl`, `hash21` na całkowitym mieszaniu PCG (wersja na floatach dawała proste krawędzie przy dużych współrzędnych). `ENGINE_SKY_STORM` do zrzutów.
- Szumy w silniku: `core/noise.h` (tylko nagłówek) dostał szum gradientowy 3D, fbm, szum grzbietowy i kratery przeniesione z 13_space (teren planet korzysta z nich, wyniki bez zmian), a teren silnika nowy generator `Terrain::generateNoise` (wzgórza + kręte granie; 06_terrain - klawisz 4). Szumy dla shaderów w `shared/noise.hlsl`.
- Skydome: kolor nieba z rozpraszania Rayleigha i Mie (ten sam rachunek co atmosfera planet w 13_space, `shared/atmosphere_scatter.hlsl`) zamiast tabeli kolorów pór dnia - zachody, zmierzch i poświata wokół słońca wynikają z położenia słońca; w nocy gwiazdy i droga mleczna z nieba kosmosu (`shared/night_sky.hlsl`). Barwa słońca, otoczenia i nowy `getHorizonColor()` liczone tym samym modelem na CPU (`object/sky_atmosphere.h`), wysokość słońca z jego kierunku. Do zrzutów `ENGINE_SKY_HOUR`, `ENGINE_SKY_CLOUDS`; 06_terrain: mgła w kolorze horyzontu, `TERRAIN06_LOOKUP`, `TERRAIN06_NOFOG`.
- 13_space, nowe planety i asysta przy planetach: Iskra (tuż przy Zorzy), olbrzym Grom (gęsta atmosfera, nie do lądowania) i lodowy Szron (daleko). Do Iskry najtaniej przez Żar (z orbity 45 km na orbicie Iskry zostaje 278 m/s więcej niż przy locie wprost), do Szronu przez Grom (+150 m/s, lot ok. 17 dni). Guzik "Asysta" sam wybiera księżyc albo planetę (`Planner::bestAssist`, `planetAssist` - dwa odcinki Lamberta) i liczy w tle; autopilot z asystą (misje "Iskra (asysta Żaru)" i "Szron (asysta Gromu)", cel misji "przelot obok ...") pamięta planowany przelot i jego stronę, korekty celują najpierw w mijaną planetę. Poprawki: prognoza wokół gwiazdy do 2e6 s i korekta szukająca zbliżenia w całym obiegu (lot bezpośredni na Szron), przelot zagnieżdżony (Popiół w strefie Żaru) rozpoznawany jako jeden przelot. Menu: ćwiczenia w podmenu, guziki ciał na mapie zwężają się.
- 13_space, asysta grawitacyjna: guzik "Asysta Perły" w panelu planowania szuka przelotu obok Perły w drodze na Rdzę lub Żar (z orbity 60 km na Rdzę zapłon 406 zamiast 452 m/s) i porównuje koszt z przelotem bezpośrednim; mapa podpisuje każdy przelot przez strefę księżyca zmianą prędkości ("asysta +49 m/s"); "Korekta" działa też przed przelotem (`Planner::correctionVia` - cały tor naraz). Nazwy ciał w dopełniaczu (`CelestialBody::genitive`), `nelderMead` w `sim/nelder_mead.h`.
- 13_space, mapa, kliknięcie w dowolnym miejscu orbity tworzy węzeł (wcześniej tylko na odcinku przed istniejącym węzłem i przy zerowym ruchu myszy), wokół węzła sześć uchwytów kierunków do przeciągania (prędkość rośnie kwadratowo z odciągnięciem, uchwyty rozsuwają się, gdy kierunek patrzy w kamerę), przeciągnięcie węzła przesuwa go po orbicie. Guziki trybów SAS z symbolami z kuli i opisem po najechaniu. Planista przelotu na księżyc przyjmuje wysoką orbitę parkingową (granica: strefa wpływu księżyca, nie 60% jego orbity) - z orbity 258 km wokół Żaru na Popiół ok. 45 m/s; zbyt wysoka orbita dostaje komunikat, ile obniżyć.
- 13_space, zapis lotu na dysk: `F5` zapisuje też do `save/space_save.json` (stan lotu `FlightRecord` + misja i odhaczone cele), po ponownym uruchomieniu gry wczytuje go `F9` albo "Wczytaj zapisany lot" w menu; "Zapisz lot" w menu pauzy. `FlightSim::record/restore` budują świat fizyki od nowa (bez odłamków); odtworzony lot po 120 s leci w tym samym miejscu co oryginał (test `recordTests`).
- 13_space, samouczek "Pierwsza orbita" (pierwsza pozycja menu): 9 kroków od zapłonu do okręgu w apocentrum (jak podręcznik 3.2) - panel z poleceniem, powodem ("dlaczego") i bieżącą liczbą do obserwowania; krok zalicza stan lotu, nie naciśnięty klawisz; `R` zaczyna samouczek od nowa. `SPACE_TEST=tutorial` - "pilot zastępczy" przechodzi samouczek samymi klawiszami i myszą (orbita Ap 49,8 / Pe 49,3 km w 204 s). Znacznik bazy tylko przy opadaniu.
- 13_space, lądowanie precyzyjne: każde ciało ma bazę - płaski plac na najrówniejszym punkcie równika (na Modrej wyrzutnia). Po lądowaniu tabliczka z oceną (złoto < 50 m, srebro < 250 m, brąz < 1 km; przyziemienie > 3 m/s obniża medal; `sim/landing_score.h`), odległością, prędkością przyziemienia i zapasem Δv. Znacznik "Baza" w widoku lotu (strzałka przy krawędzi, gdy baza poza kadrem), wskaźnik hamowania mówi "stop X przed / za bazą", cel dodatkowy "przy bazie (do 250 m)" w ćwiczeniach lądowania i ćwiczenie "Lądowanie przy bazie" na Rdzy (`SPACE_START=base`). Autopilot `K` dobiera chwilę zapłonu zejścia tak, by wylądować przy bazie: 2-6 m na Rdzy, Perle, Żarze i Popiele, 1,5-2 km na spadochronie na Modrej.
- 13_space, poprawka: `computeElements` liczy apocentrum z `a(1+e)` zamiast `p/(1-e)` - przy statku stojącym na gruncie (e -> 1) wychodziła nieskończoność i autopilot startu wyłączał silnik na ziemi (powrót z lądowiska na płaskim placu).
- 13_space, porządki: podział dużych plików bez zmian działania - `autopilot.cpp` -> `autopilot_landing.cpp`, `autopilot_dock.cpp`; `planner.cpp` -> `planner_transfer.cpp`; `app_map.cpp` -> `app_node_editor.cpp` (+ `map_common.h`); `app_core.cpp` -> `app_missions.cpp`. Dokumentacja: rozdział 1.15 o pełnej grawitacji (jak jest, metoda Enckego, co by dało).
- 13_space, orbity nachylone: autopilot startu `L` leci pod zadanym nachyleniem (0-180°, biegunowa za darmo - planety się nie obracają), węzły orbity na mapie, guzik "Zmień i" (`Planner::changeInclination` - zmiana płaszczyzny w tańszym węźle), ostrzeżenie o zbyt długim zapłonie, ćwiczenia "Start na orbitę biegunową" i "Zmiana nachylenia orbity", menu w dwóch kolumnach; HUD pokazuje nachylenie 0-180° (wcześniej obieg wsteczny wyglądał jak 0°).
- 13_space: wskaźnik hamowania przy lądowaniu ("pełne hamowanie: stop X m nad terenem", "HAMUJ!", "nie zdążysz"; `FlightSim::predictBrake`, wspólne z autopilotem); autopilot hamuje drugim stopniem do 1,2 km nad terenem (lądownik zostaje z ok. 2550-2730 zamiast 2000-2300 m/s, powrót z Żaru kończy się z 780 zamiast ok. 200 m/s); widoczne i słyszalne silniczki manewrowe, stuk przy cumowaniu; wodowanie na morzu Modrej (komunikat i rozbryzg).
- 13_space, drugi stopień na orbicie i cumowanie: `U` zostawia stopień (lądownik tankuje do pełna), `V` tryb cumowania z silniczkami manewrowymi, `B`/`0` kierunki względem stopnia, `Y` autopilot spotkania i cumowania; przyrządy cumowania, orbita i spotkanie na mapie, guziki "Spotkanie" i "Wyrównaj"; przełącznik w menu "Stopień 2: odrzucany / zostaje" i ćwiczenie cumowania. Autopilot misji z cumowaniem leci np. Modra - Rdza - Żar - Modra w jednym locie.
- 13_space, autopilot: zapłon na drogę omija księżyc macierzystej planety, a nieplanowane wejście w strefę księżyca kończy się ominięciem go i powrotem do planu.
- 13_space, planeta wewnętrzna **Żar** (bliżej gwiazdy, lawa, bez powietrza) z księżycem **Popiół**: misja "Na Żar i z powrotem", ćwiczenia lądowania, teren i kolory, jaśniejsze słońce. Cele misji nie są już na sztywno dla Rdzy.
- 13_space, planista: przelot minimalizuje zapłon + hamowanie + korektę (Modra - Rdza o ok. 20-30 m/s taniej, Modra - Żar 706 zamiast 1040 m/s); geometria ucieczki liczona do granicy strefy wpływu. Autopilot omija księżyce po drodze do perycentrum i ma niższą orbitę parkingową przy małych księżycach.
- 13_space, misje: pełna misja obejmuje powrót na Modrą; nowe pozycje menu "Misja: powrót z Rdzy na Modrą" i "Ćwiczenie: lądowanie na Modrej", każda misja ma własną listę celów. `J` po lądowaniu na Rdzy wykonuje cały powrót, `O` planuje powrót z Perły (`Planner::toParent`).
- 13_space, autopilot: na Modrej hamuje w atmosferze, dohamowuje silnikiem i otwiera spadochron (lądowisko na lądzie i w dzień); przy braku paliwa na orbitę schodzi prosto w atmosferę. Poprawka lądowania na Perle, gdy pagórki skracały hamowanie (duża prędkość w bok przy ziemi).
- 13_space, kamera i mapa: przeciąganie myszą nie działało (przy kursorze systemowym silnik nie liczy przesunięcia myszy) - teraz obraca kamerę i mapę, także strzałki i PageUp/PageDown, środkowy przycisk przesuwa mapę; guzik "Statek" ustawia środek mapy na statku; kreska dzioba na mapie; podpisy planet w widoku lotu; sztuczny horyzont z ciągiem i paliwem w prawym dolnym rogu, także na mapie.
- 13_space, mapa: cała trasa jest rysowana w jednym układzie odniesienia (planeta, po oddaleniu ciało nadrzędne), więc odcinek ucieczki łączy się z dalszym lotem; blade kółka pokazują planety w chwili zapłonu, wyjścia i spotkania.
- Silnik: `Platform::setGrabOnClick` - okno z kursorem systemowym (`GuiMgr::CursorMode::System`) nie łapie kursora przy kliknięciu.
- Mapa 13_space: pole "Wysokość" i guziki "Hohmann" (dwa węzły: elipsa przelotowa i okrąg), "Ustaw Ap", "Ustaw Pe" (`Planner::hohmann`, `setOppositeApsis`); autopilot `N` wykonuje kolejne węzły. Poprawka: otwarta mapa nie odsuwa już krótkich zapłonów w czasie.
- Odrzucone stopnie i odłamki w swobodnym locie czują różnicę grawitacji względem statku (pływy) i lecą po własnych orbitach: po 235 s błąd toru 4 cm zamiast 160-310 m.
- Dokumentacja gry `examples/13_space/doc/`: równania fizyki orbitalnej z przykładami liczbowymi, opis gdzie co jest liczone (wzór Keplera i silnik fizyki), podręcznik pilota (start, orbita, manewry, przelot, lądowanie - co i dlaczego) i rysunki SVG.
- Testy: `tests/space_tests.cpp` (bez okna: orbity, Lambert, wyrzutnia i zaczepy, pęd przy odrzuceniu stopnia, strefy wpływu, lądowania, spadochron, cała misja) i `SPACE_TEST=1` (klawisze lotu ręcznego + cała misja w oknie).
- Silnik, nowe: `feature/space` (`SpaceSkyFeature`, `AtmosphereFeature`), `ShapeOverlay` (kształty 2D: linie, łuki, trójkąty, koła), `MeshBuilder::lathe` (bryła obrotowa z profilu), `Material::alphaCutoff` (domyślnie 0,5 jak dotąd; 0 dla miękkich przezroczystości), `Renderer::setSunHorizonEnabled(false)` - cienie światła kierunkowego bez reguły "słońce pod horyzontem (y < 0) nie rzuca cieni" (kosmos, gdzie oś Y nie jest "górą").
- Silnik fizyki: `PhysicsWorld::applyTorque(BodyId, Vec3)` - moment siły na cały krok (silniki obrotowe statku), obok `applyForce`/`applyForceAt`.

### Wydajność fizyki i profilowanie

- Profilowanie: `Profiler` i `PROFILE_SCOPE` są w osobnej bibliotece `libengine3d_profiling.so`; silnik fizyki (`libengine3d_physics.so`) używa ich bez własnego zegara ani własnego API profilera. `ENGINE_PROFILE=1` pokazuje w normalnym raporcie sekcje `fizyka.*` (detekcja, wypór, przygotowanie kontaktów/przegubów, wyspy, solver kontaktów/przegubów, split, CCD, sen, proxy).
- Optymalizacje: wypór pomija ciała, których AABB nie dotyka żadnej wody (wcześniej każde ciało liczyło próbki 5x5x5 w każdym podkroku); usypianie i zdarzenia wyzwalaczy liczone raz na stały krok zamiast 4x; bufory `updateSleep` bez alokacji co podkrok; reakcje przegubów liczone tylko dla przegubów z `breakForce`/`breakTorque`. Przy ~230 ciałach krok spadł z ~2,7 do ~1,6 ms (profil: detekcja ~0,45, solver kontaktów ~0,7, przygotowanie kontaktów ~0,25 ms).
- Równoległa fizyka: `PhysicsWorld::setTaskSystem` przyjmuje niezależny interfejs `engine3d::TaskSystem` (`engine/threading/task_system.h`); `JobSystem` silnika go implementuje, a `Engine::attachPhysics` wstrzykuje jedną wspólną pulę wątków (bez adapterów w grach). Faza wąska zbiera kontakty per ciało do worków i scala je w kolejności jednowątkowej, a solver kontaktów dzieli się na wyspy (przeguby i split impulse zostają sekwencyjne, bo są tanie). Kontakty połączone wspólnym ciałem są w jednej wyspie, a przeguby są rozwiązywane sekwencyjnie, więc nie ma wyścigów. `PHYS_SINGLE_THREAD=1` wyłącza równoległość do porównań. Wynik: ~1,66 ms -> ~1,20 ms przy ~230 ciałach (solver kontaktów ~0,64 -> ~0,28 ms, detekcja ~0,44 -> ~0,34 ms). Testy `PHYS_TEST=1` przechodzą w obu trybach.
- Moduły: `Profiler`/`PROFILE_SCOPE` są teraz osobną biblioteką współdzieloną `libengine3d_profiling.so` (bez zależności od silnika); `engine3d_physics` też jest `.so`. Biblioteka fizyki używa `PROFILE_SCOPE` bez własnego zegara, a `ENGINE_PROFILE=1` pokazuje sekcje `fizyka.*` w normalnym raporcie. Własny `PhysicsProfile`/F4 został usunięty - profil jest jeden, w silniku.

### Silnik fizyki: wyzwalacze, woda, zawiasy i suwaki, drzewo AABB, podkroki solvera

- Wyzwalacze (`BodyDesc::isTrigger`, `triggerEvents`, `triggerOverlaps`): strefa bez odpychania, zdarzenia wejścia i wyjścia ciał. Zapytania (promienie, rzuty kształtu, CCD) wyzwalacze pomijają.
- Woda (`addWater` / `WaterVolume`: poziom, obszar, gęstość, opór, prąd; `submergedFraction`, `shapeVolume`): wypór w środku zanurzonej części (deska się prostuje), opór i prąd proporcjonalne do zanurzenia.
- Nowe przeguby (`JointDesc::type`): zawias `Hinge` (limit kąta, silnik), suwak `Slider` (ruch wzdłuż osi, limit, silnik - winda), odległość `Distance` (pręt, lina `rope`, sprężyna `frequencyHz`/`dampingRatio`); `jointPosition`, `setJointMotor`. Ciała połączone przegubem nie zderzają się ze sobą.
- Zerwanie przeciążonego przegubu (`breakForce`, `breakTorque`): reakcja liczona z impulsów solvera w podkroku / h, `jointForce`/`jointTorque`, zdarzenia `jointBreakEvents`, `setJointBreakLimits`. Przegub znika przed korektą pozycji - lina urywa się pod ciężarem, zawias od zbyt mocnego silnika.
- Wypór analityczny dla kuli i pudła (czasza kuli; pudło obcinane płaszczyzną wody, objętość i środek z twierdzenia o dywergencji) - dokładne zanurzenie i środek wyporu bez skoków próbkowania 5x5x5; inne kształty dalej na próbkach.
- Drzewo AABB (`physics/aabb_tree.h`, BVH jak `b2DynamicTree`: wstawianie z heurystyką powierzchni, obroty AVL, grube AABB ruchomych ciał) - faza szeroka (zamiast sort-and-sweep, pyta tylko ciało w ruchu) i wszystkie zapytania świata. `broadphaseTree()` do diagnostyki. 411 ciał: 0,04 ms na krok bez podkroków.
- Solver: krok 1/60 s dzielony na 4 podkroki po 3 iteracje (`substeps`, `solverIterations`), kontakty spekulacyjne (`speculativeDistance`, `collideShapes/collideTerrain(..., margin)`), tarcie przed impulsami normalnymi i naprzemienna kolejność punktów. Wieża 8 skrzyń stała chwiejnie i po ok. 6 s przewracała się sama - teraz stoi i zasypia (test `tallTower`).
- Siatka trójkątów jako kształt kolizji (`ShapeType::Mesh`, `Shape::triangleMesh`, `physics/triangle_mesh.h`): nieruchoma powierzchnia o dowolnym kształcie (rampa, misa, skała, teren z modelu), z własnym drzewem AABB nad trójkątami (80 000 trójkątów i 100 ciał - 1,5 ms na krok). Kula i kapsuła - najbliższy punkt trójkąta, pudło - SAT na 13 osiach; kontakty z wielu trójkątów grupowane wg normalnej w osobne manifoldy (`collideMesh` - skrzynia w rowku V opiera się o oba zbocza), ciepły start dopasowuje kontakt pary po normalnej. Normalne krawędzi wewnętrznych przyciągane do normalnej trójkąta - kula nie podskakuje na szwach. Promień: Möller-Trumbore. Działa też z rzutem kształtu, kontrolerem postaci, CCD i debugerem.
- Otoczka wypukła (`ShapeType::Convex`, `Shape::convex(ConvexHull::create(punkty))`, `physics/convex_hull.h`): bryła z chmury punktów (kamień, kryształ, klin) - może być dynamiczna. Budowa przyrostowa (czworościan + horyzont), trójkąty jednej płaszczyzny łączone w ściany, masa / środek masy / bezwładność z rozkładu na czworościany (`centerOffset` - przesunięcie do środka masy), krawędzie i ich kierunki do SAT.
- Kształt złożony (`ShapeType::Compound`, `Shape::compoundOf(CompoundShape::create(części))`, `physics/compound_shape.h`): bryła z kilku kształtów wypukłych (stół, hantla, litera L), masa i bezwładność z części (twierdzenie Steinera). Kontakty każdej części to osobny manifold (`collideMulti`, `collideTerrainMulti`) - stół stoi na 4 nogach; ciepły start dopasowuje punkty we wszystkich kontaktach pary o tej samej normalnej.
- GJK (`physics/gjk.h`: odległość rdzeni z promieniem - kula, kapsuła, otoczka), SAT dla wielościanów (otoczka z pudłem, otoczką i trójkątem siatki: normalne ścian + iloczyny kierunków krawędzi) i punkty kontaktu z obcinania ścian. `rayShape` - promień dla każdego kształtu w jednym miejscu (`collision.h`). Debuger rysuje krawędzie otoczek i części kształtów złożonych.
- Pojazd na promieniach (`physics/vehicle.h`: `Vehicle`, `WheelDesc`, `VehicleDesc`): nadwozie to zwykłe ciało, koła - promienie z mocowań zawieszenia; sprężyna z tłumikiem, opona z siłą boczną gaszącą poślizg i napędem / hamulcem w kole tarcia (`skidding` - poślizg), `rollInfluence` przeciw przewracaniu w zakrętach, reakcja na ruchomym podłożu, `wheelTransform` do rysowania kół. `PhysicsWorld::applyForceAt` (siła w punkcie = siła + moment, nowe pole `RigidBody::torque`). Debuger: `addVehicleLines` (promienie zawieszenia, normalne, koła).
- 12_physics: auto (B - wsiądź/wysiądź, W/S gaz i wsteczny - S przy jeździe hamuje, A/D skręt malejący z prędkością, spacja hamulec, Shift ręczny), kamera za autem, prędkość i poślizg w HUD.
- 12_physics: druga kołyska Newtona (10 kul) na dwóch linach do dwóch belek (jak w prawdziwej kołysce): dwie liny na kulę tworzą trójkąt w poprzek rzędu, więc ręczne pchnięcie w bok nie rozhuśta kul na boki. Fizycznie dwa przeguby `Distance` do tego samego punktu na górze kuli, kule nie obracają się (`lockRotation`). Test `physics_tests`: boczne pchnięcie daje max |z| 0,18 j., a kula dalej huśta się wzdłuż rzędu; test `PHYS_TEST` sprawdza przeniesienie pędu (3,72 m/s na ostatniej kuli).
- 12_physics: kamienie (otoczki) toczące się z pagórka, kryształy, stos sześcianów-otoczek, stół ze skrzyniami na blacie, hantle i litera L.
- 12_physics: rynna i misa z siatki trójkątów (kule, kapsuły, śliskie skrzynie), `PHYS_LOOK=ex,ey,ez,tx,ty,tz` - kamera od startu.
- 12_physics: rynna i misa z siatki trójkątów dostały w modelu ściany boczne i dno (fizyka nadal to jedna powierzchnia), a rynna dodatkowo płaskie ściany z przodu i tyłu - z zewnątrz wyglądają jak lity kamień i nie widać przez nie przedmiotów po drugiej stronie. Do ścian końcowych rynny dodane są dopasowane statyczne pudła, żeby kolizja zgadzała się z modelem.
- 12_physics: domino z 42 klocków (S z dwoma łukami), wysokość 1,2 j., odstęp 0,60 j., dwie kamienne arkady nad prostymi odcinkami; pierwszy klocek jest czerwony, popchnięcie/strzał przewraca cały rząd (test `PHYS_TEST` sprawdza 42/42 po ok. 16 s).
- 12_physics: laboratorium fizyki - rzut ukośny 45° z tarczą w teoretycznym zasięgu, wahadło proste, sprężyna z widoczną grubą spiralą (rurka 3D, widoczna z każdej strony, 1 Hz i większa amplituda) i trzy kule o różnych współczynnikach odbicia. Testy `physics_tests`: `projectileMotion`, `pendulumPeriod`, `springPeriod`, `bounceRestitution` porównują pomiary z teorią (zasięg 15,27 vs 15,39; okres wahadła 3,178 vs 3,172 s; sprężyna 2,000 vs 2,000 s; odbicia e²).
- 12_physics: basen z wodą (lekkie skrzynie i kłoda pływają, kamienna skrzynia tonie) i wyzwalacz nad nim - HUD pokazuje zanurzone ciała, liczbę wejść, ciał w strefie i zerwane przeguby. Most i huśtawka używają prawdziwego zawiasu (`Hinge`) zamiast dwóch przegubów kulowych; skrzynia na zerwalnej linie spada po szarpnięciu strzałem.
- Kołyska Newtona w `12_physics`: pary ciał o restitution > 0,8 nie dostają kontaktów spekulacyjnych (`physics_world.cpp`), więc uderzenie idzie przez rząd w kolejnych podkrokach i odbija się tylko ostatnia kula. Środkowe kule po uderzeniu zasypiają (`canSleep`), co zamraża drobny szum solvera - bez tego rząd z czasem przesuwał się o kilka centymetrów i kolejne odbicia były coraz gorsze. Kule wiszą z 5 mm luzem, linki są widoczne i obracają się razem z kulami. Test `physics_tests` sprawdza 30 s pracy: dryf środka < 0,12 j., skrajne kule dalej się odbijają po 25 s.
- 12_physics: pocisk F (mała kula 200 m/s) do pokazu CCD - zwykła kula 45 m/s dzięki podkrokom nie przelatuje już przez ściankę nawet bez CCD.
- Testy `physics_tests`: wyzwalacze, wypór, typy przegubów, drzewo AABB (zgodność z przeglądaniem wszystkich, balans, ruch i usuwanie, promień), drzewo jako faza szeroka świata, wysoka wieża, siatki trójkątów (spoczynek kuli/pudła/kapsuły, kula po szwach bez podskoków, rowek V, obrócona rampa i promień, misa, kontroler postaci na rampie, duża siatka), otoczki (sześcian: ściany/objętość/bezwładność, punkty kuli, GJK i SAT, stos, ostrosłup, walec toczący się po siatce, teren), kształty złożone (środek masy stołu, stół na 4 nogach ze skrzynią, promień w blat i nogę, hantla na stole), pojazd (ugięcie m*g/4k, przyspieszanie bez znoszenia, skręt, hamowanie, ręczny na pochylni z siatki, wyboje).

### Poprawki: beczki w RPG wybuchały same i wisiały w powietrzu

- Silnik, ciepły start: ciało wciskane przez ciało kinematyczne w nieruchomą przeszkodę (goblin pchający beczkę w namiot) nie ma rozwiązania - impuls przenoszony z kroku na krok rósł (267 -> 527 -> 747...), beczka wirowała i "uderzała" z prędkością setek m/s, co zapalało proch. Kontakty z ciałami kinematycznymi nie dostają ciepłego startu, impuls startowy ma limit (`warmStartMaxSpeed`), punkt musi pasować w układach obu ciał (toczące się ciało nie dostaje zeszłego impulsu w złym miejscu), tarcie startowe rzutowane na nowe kierunki styczne, bezpiecznik prędkości kątowej (`maxAngularSpeed`). Test `physics_tests`: zgniatanie skrzyni przez ciało kinematyczne.
- RPG: beczki stawiane na wysokości terenu pod środkiem (wcześniej - pod punktami 2,7 j. od środka, więc na zboczu wisiały, a uśpione nie spadały); strażnicy składu prochu mają posterunki poza kręgiem beczek i krótszy spacer. Testy UI: beczki stoją na ziemi, 40 s ze strażnikami bez zapalonego lontu.

### Nowy przykład 12_physics: plac zabaw fizyki z debugerem

- `12_physics` (`./bin/12_physics_example`): piramida i wieża skrzyń, kule i kapsuły na pagórku (teren jako funkcja wysokości), most z desek i huśtawka (zawias Hinge), kołyska Newtona (przeguby + sprężyste zderzenia), obrotowe ramię (ciało kinematyczne), cienka stalowa ściana (CCD, klawisz X wyłącza), schody i rampy (tryb postaci C - kontroler postaci), ragdoll. Narzędzia z celownikiem: LPM - strzał kulą, PPM - chwyt i niesienie (kółko - odległość), LPM z trzymanym - rzut, E - wybuch, 1-5 - stawianie ciał i ragdolli. P / N / T - pauza, krok, zwolnione tempo; R - reset. HUD: ciała (w ruchu / uśpione), wyspy, punkty kontaktu, ciepły start, zatrzymania CCD, czas kroku fizyki.
- Debuger fizyki (F3, trzy poziomy): kształty fizyki pokolorowane wg stanu (w ruchu / uśpione / kinematyczne / statyczne), punkty kontaktu i normalne (długość wg impulsu), przeguby, AABB, prędkości, kolory wysp, siatka terenu; V - ukrycie modeli. `PHYS_TEST=1` - scenariusz testowy (strzał, chwyt, rzut, CCD wł./wył., wybuch, postać na schodach, debuger, reset, kołyska Newtona), `PHYS_DEBUG=1..3` - start z debugerem.
- Silnik: `physics/physics_debug.h` (`buildDebugLines`, `addShapeLines`, `DebugDrawOptions`), `feature/gui/debug_lines_overlay.h` (`drawDebugLines3D` - odcinki 3D na nakładce GUI z przycięciem do płaszczyzny przed kamerą), `PhysicsWorld::contactInfos` / `jointInfos` / `islandIds` / `terrain`, `raycast` z pomijanym ciałem.
- Poprawka kontrolera postaci: wchodzenie na stopnie niezależne od liczby klatek - przy krótkim kroku (144 FPS) zaokrąglony dół kapsuły opierał się o krawędź stopnia (normalna ~50 st.) i postać stała przed schodami; krawędź jest teraz podparciem, gdy krótki promień w dół za krawędzią trafia w płaską powierzchnię, a próba wejścia na stopień jest wykonywana po każdym kontakcie poziomym (test: schody przy 30, 75 i 144 FPS).
- Kontroler postaci: `CharacterMove::groundBody` / `groundVelocity` - gra wie, na jakim ciele (np. kinematycznej platformie) stoi postać i z jaką prędkością ono się porusza; demo w `12_physics` pokazuje jazdę na ruchomej platformie w trybie C.
- Poprawka siatki trójkątów: przy prawie płaskich sąsiednich trójkątach SAT wybierał normalną z osi krawędzi (prawie poziomą) i skrzynia zatrzymywała się na zboczu rynny zamiast zsunąć się na dno; osie ścian mają teraz większy zapas w wyborze normalnej. Test `PHYS_TEST`: skrzynie w rynnie dochodzą do dna.

### Silnik fizyki: rzut kształtu, kontroler postaci, CCD, ciepły start, wyspy

- `PhysicsWorld::shapeCast` / `sphereCast` (kształt przesuwany o wektor - pierwsze trafione ciało albo teren, z normalną i odległością; kształt w przeszkodzie może z niej wyjść) i `penetrations` (przenikania kształtu - do wypychania). `collision.h`: `castShape`, `castShapeTerrain` (próbki co pół grubości + bisekcja), `shapeAabb`, `shapeThickness`.
- Kontroler postaci `physics/character_controller.h` (`moveCharacter`): wypchnięcie z przeszkód, ślizg wzdłuż ścian, stopnie (`stepHeight`), limit nachylenia (`maxSlopeDegrees`), grawitacja i dociągnięcie do ziemi, tryb `wallsOnly` (tylko ślizg poziomy).
- CCD (`continuousCollision`): szybkie ciała dynamiczne nie przelatują przez cienkie przeszkody statyczne i kinematyczne (test: kula 300 j./s i ściana 0,1 j.).
- Ciepły start solvera (`warmStarting`, `warmStartFactor`): kontakty dopasowywane do poprzedniego kroku po parze ciał i punkcie w układzie ciała A; para kontaktu zawsze w stałej kolejności. Stos 5 skrzyń przy 4 iteracjach stoi (bez ciepłego startu się wali).
- Wyspy ciał (union-find po kontaktach i przegubach): wyspa zasypia razem, ruch jednego ciała budzi całą wyspę (zastępuje osobne usypianie przegubów). Diagnostyka: `islandCount`, `warmStartedPoints`, `ccdHits`.
- Poprawka kontaktu pudło-pudło: punkty z obcinania ścian (Sutherland-Hodgman) zamiast "wierzchołków wewnątrz drugiego pudła" - przechylona skrzynia ma 4 punkty podparcia; tolerancja obcinania (narożnik na granicy ginął przez zaokrąglenie - skrzynia na skrzyni miała 3 punkty i stos się przewracał); wybór 4 punktów o największej podstawie.
- RPG: ruch postaci przez kontroler (ślizg wzdłuż prawdziwych kształtów domów, namiotów i drzew zamiast okręgów `pushOutOfProps`; postać odrzucona w przeszkodę jest z niej wypychana), kamera przez `sphereCast` (nie wchodzi w budynki, drzewa ani za wzgórza). Warstwy kolizji gry: `rpg::layer` w `rpg_world.h`. Bot autoplay przechodzi obie misje w 77 s gry (wcześniej ok. 140).
- Testy `physics_tests`: rzut kształtu, kontroler (ślizg, stopnie, spadek, wypchnięcie, zbocza, tryb tylko ściany), CCD, ciepły start, punkty kontaktu, wyspy; RPG: ślizg bohatera wzdłuż ściany domu, kamera przed ścianą.

### Cząsteczki w Osadnikach, opcja "Cząsteczki"

- Osadnicy (`app_particles.cpp`): pracujące warsztaty widać - tartak sypie wiórami i trocinami, drwal wiórami spod siekiery, kamieniarz odpryskami, huta dymi gęstym ciemnym dymem i sypie iskrami z żaru, kuźnia dymi z komina i sypie iskrami spod młota, piekarnia dymi, młyn pyli mąką, kopalnie pylą z wejścia (kopalnia węgla na czarno), zawalony budynek wzbija chmurę kurzu. Efekty tylko przy pracy (pracownik w stanie `Gathering`), w okolicy kamery i tam, gdzie gracz widzi przez mgłę wojny. `SETTLERS_SHOWCASE=1` - wszystkie warsztaty "pracują" na pokaz.
- Silnik: `GameSettings::particles` (zapis w JSON) i pole "Cząsteczki" w `GameSettingsWindow` (obok mgły liniowej, `onParticlesChanged`) - Osadnicy i RPG wyłączają nim swoje efekty. `ParticleSystem::setEnabled` (wyłączony nic nie rysuje i czyści cząsteczki), `ParticleEmitter::clear`. `EmitterSettings::additive` - `false` = zwykła przezroczystość zamiast mieszania addytywnego, więc dym i pył mogą być ciemniejsze od tła (RPG: dym ogniska i wybuchu, kurz). `ParticleSystem::destroy` zwalnia siatki instancji (nowa partia Osadników tworzy nowy system - bez tego wyciek VRAM).
- Testy: test UI Osadników sprawdza 10 emiterów i wyłączenie efektów polem "Cząsteczki".

### 11_rpg "Amulet doliny" z silnikiem fizyki

- Silnik: własny silnik fizyki `engine/physics` (biblioteka `engine3d_physics`, bez gotowych bibliotek): kule, kapsuły, obracane pudła i teren jako pole wysokości; faza szeroka sort-and-sweep, SAT dla pudeł, solver impulsów sekwencyjnych z tarciem Coulomba i odbiciem, stały krok 1/60 s, usypianie, ciała statyczne / kinematyczne / dynamiczne, warstwy kolizji, `raycast`, `overlapSphere`, zdarzenia zderzeń, `quaternionToEuler`. Testy bez okna: `physics_tests` (spoczynek, stos skrzyń, odbicie, tarcie, zderzenie czołowe, promienie, kapsuła na zboczu, przewracanie). Opis algorytmu: doc/29, rozdz. 11.
- RPG z fizyką: skrzynie i beczki w wiosce i obozie - postać je pcha, cios trąca, kopnięcie (PPM) odrzuca, sterta skrzyń się rozsypuje, beczki toczą się po przewróceniu. Pokonane postacie przewracają się fizycznie od ciosu (zamiast stałej animacji upadku). Co drugi goblin i herszt zostawiają miksturę, która wylatuje, odbija się i daje się podnieść; stuknięcia przedmiotów mają dźwięk zależny od siły uderzenia. Budynki, namioty, drzewa i głazy blokują przedmioty.
- Poprawka 11_rpg: definicje ataków i przeciwników są `inline constexpr` - zwykła stała w nagłówku miała osobny adres w każdym pliku .cpp, przez co porównania `def == &kChief` zawodziły (m.in. brak komunikatu o pokonaniu herszta).

- Silnik, cząsteczki: `ParticleEmitter::burst` (jednorazowy wyrzut w punkcie), `setOrigin` (źródło w świecie), `setAcceleration` (prawdziwe przyspieszenie - iskry lecą łukiem; `setGravity` to stały dryf), `setRadialSpeed` (rozprysk we wszystkich kierunkach), `setEndColor` / `setEndSize` (wygaszanie bez pliku zdarzeń), `aliveCount`, `ParticleSystem::findEmitter`; każdy system ma własne nazwy siatek (kilka systemów w programie). Poprawka: siatka instancjonowana bez instancji nie jest rysowana (wcześniej pusty emiter rysował jedną starą cząsteczkę). Testy bez okna: `particle_tests`.
- RPG, cząsteczki: ognisko (płomienie, żar lecący łukiem, dym), wybuch beczki (ogień, iskry, dym + błysk światła zamiast bryły kuli ognia), iskry z lontu palącej się beczki, iskry trafień, pył od uderzeń skrzyń i kopnięć (`app_effects.cpp`).
- RPG, A*: siatka nawigacji (`NavGrid` z silnika) nad wioską, obozem i składem - woda i urwiska zablokowane, domy, namioty, drzewa i głazy jako przeszkody powiększone o promień postaci. Gobliny (pościg, powrót, patrol) i bot autoplay idą wprost, gdy droga jest wolna, a inaczej trasą A* (`World::steer`, `world_nav.cpp`). Testy: trasa wioska -> skład omija przeszkody, goblin obchodzi dom.


- Silnik, światła punktowe i reflektory: `range` to odległość połowy jasności (jak dotąd), a światło gaśnie płynnie do zera na `range * kLightReachFactor` (2,5) - okno `(1 - (d/R)^4)^2` w `light_eval.hlsl`. Tak samo daleko sięgają mapy cieni (kostka punktowego, rzut reflektora, wybór i culling rzucających cień) - wcześniej światło świeciło bez końca, a cień kończył się na `range`, więc urywał się ostrą krawędzią. Cień mięknie z odległością od źródła (PCF 3x3, rozstaw 0,75 -> 2 teksele) i w ostatnich 20% zasięgu płynnie zanika. RPG: ognisko `range` 22 (światło i cień do ~55 j.).

- Silnik, cząsteczki: `EmitterSettings` - wszystkie ustawienia emitera w jednej strukturze z nazwanymi polami (`name`, `maxParticles`, `emitRate`, `lifeTime`, `size`/`endSize`, `color`/`endColor`, `spawnArea`, `velocity`, `radialSpeed`, `acceleration`, `origin`, `mass`, `drift`), wypełnianej po nazwach (C++20): `particles.addEmitter({.name = "...", .emitRate = 55, ...})`. `ParticleEmitter::configure` od razu tworzy bufor cząsteczek; `createParticles` wywołane ponownie nie gubi starej tablicy. Efekty RPG (`app_effects.cpp`) opisane w ten sposób zamiast długich list liczb.

- RPG, ognisko: światło migocze jak ogień - jasność z szumu wartości (wolna fala, szybkie drganie, rzadkie przygaśnięcia od wiatru), przygaszone jest bardziej czerwone, a środek światła drga (tańczące cienie). Zasięg 70 -> 38 j. (~8 m), w nocy jaśniej, w dzień ledwie widać (`updateCampfireLight`, stałe `kCampfire*` w `rpg_defs.h`). Test: jasność zmienia się płynnie, zasięg krótki.

- Silnik, fizyka: przeguby kulowe (`createJoint`: punkt + stożek wychylenia + opór stawu, macierz masy 3x3), grupy kolizji (`collisionGroup` - części jednego ciała się nie zderzają), wspólne usypianie i budzenie ciał połączonych przegubem. `physics/ragdoll.h` - szablon ragdolla, `spawnRagdoll` / `destroyRagdoll`. Test: ragdoll pada, leży, nie rozpada się i zasypia; impuls w nogę budzi całe ciało.
- Silnik, glTF: `gltf_ragdoll.h` - `buildHumanoidRagdollRig` (szkielet Mixamo -> 11 kapsuł), `computeRagdollPose` (ciała fizyki -> poza kości), `completePose`; `GltfModel::nodeNames` / `nodeRotations`, `findNodeBySuffix`, `GltfAnimator::pose()`.
- RPG, ragdoll: pokonane gobliny i bohater padają jako ciała z kości modelu - ręce i nogi układają się na terenie, wybuch odrzuca ciała w powietrze, leżące ciało da się kopnąć. Przejście z ostatniej klatki animacji w fizykę trwa 0,2 s.
- RPG, misja 2 "Skład prochu": po oddaniu amuletu starszy wysyła bohatera do składu prochu goblinów (4 strażników, 5 beczek). Cios zapala lont beczki (3 s, beczka miga), kopnięcie posyła ją w stronę wrogów; wybuch rani postacie, odrzuca ciała, skrzynie i beczki, odpala sąsiednie beczki (reakcja łańcuchowa); beczka w wodzie zamaka. Kula ognia, błysk światła, dźwięk. Soft aim nie odwraca bohatera od beczki w zasięgu ciosu.
- RPG, poprawka: studnia, starszy i beczki stoją po stronie placu bez dróg - bohater klinował się między studnią a starszym w drodze do składu; bot autoplay obchodzi przeszkody, gdy utknie.

## 0.8

### Nowy przykład: 11_rpg "Amulet doliny"

- Silnik, cienie świateł punktowych: kostka 6 widoków po 90 stopni (kafelki 3x2 w ćwiartce atlasu świateł lokalnych) zamiast jednego widoku w dół z kątem 120 stopni. Wcześniej cień od nisko zawieszonego światła (ognisko 5 j. nad ziemią) obejmował tylko koło ok. 9 j. i urywał się ostrą krawędzią; teraz sięga do końca zasięgu światła we wszystkie strony. Shader (`shadow_pcf.hlsl`) wybiera ścianę z kierunku światło -> punkt, bez dodatkowych macierzy w UBO; `07_shadows` bez zmian w wyglądzie poza dłuższymi cieniami.

- Czas gry i pory dnia: doba trwa 20 minut (`kDayLengthSeconds`), gra startuje o 9:00; zegar "Dzień N, GG:MM" w prawym górnym rogu. Niebo, słońce (kierunek, barwa, siła), światło otoczenia i mgła idą za zegarem; w nocy słaby, chłodny księżyc i mocniejsze ognisko w obozie. `RPG_HOUR=<godzina>` - start o danej porze.
- Niebo bez jasnej łaty: kopuła skydome (ok. 12 km) była ucinana przez płaszczyznę odcięcia kamery (9 km) i w niebie widać było kolor tła jeżdżący za kamerą. Shader `skydome` rysuje teraz kopułę na końcu zakresu głębi - niezależnie od `farPlane` gry.
- Klawisz T: tempo upływu doby x1 / x10 / x60 (walka i ruch bez zmian). Chmury płyną w sekundach gry niezależnie od długości doby - `SkydomeRenderer::setCloudTime`. Test: słońce wschodzi po jednej stronie, w południe jest najwyżej, zachodzi po drugiej; w nocy tylko słaby księżyc.
- Silnik: `SkydomeRenderer::setTimeOfDay(godzina)` - czas nieba wyznacza też porę dnia (godzina = 11 + t * 0,05), metoda przelicza godzinę gry na ten czas.

- Chód ma własną animację: W - chód (`walk_loop`), Shift - bieg (`jog_fwd_loop`), Spacja - sprint (`sprint_loop`); wcześniej zwykły ruch był truchtem, a chód był schowany pod Ctrl. Test UI sprawdza klip dla każdego tempa z prawdziwych klawiszy. Licznik FPS w prawym górnym rogu (gra i menu).

- Roślinność z modeli zamiast brył z MeshBuilder: drzewa `oaktree.gltf` i `drzewko*.3DS` (wariant i wielkość zależne od miejsca), krzewy i kwiaty `krzaczek.3DS` + zestaw `plants.gltf` (plik bez tekstur - rośliny zabarwione), ok. 900 kęp `trawa.3DS` przy drodze i wokół wioski (bez cieni). `RPG_SHOWCASE=1` - wszystkie modele roślin w rzędzie z podpisami.
- Silnik: `object/static_model.h` - `loadStaticModel` (3DS / glTF), `loadStaticModelGltfPieces` (każda siatka pliku osobno), `tintStaticModel`, `spawnStaticModel`; granice modelu (`height`, `baseCenter`) do skalowania i stawiania modeli z przesuniętym początkiem układu. Loader map (`static_models_3ds`, `gltf_models`) używa tego samego kodu. Statyczny glTF bierze kolor bazowy z materiału.
- Silnik, 3DS: obiekty o tym samym materiale scalane w jedną siatkę (drzewko: 90 części -> 2; mapa `przyklad` w `08_game`: 9461 -> 661 encji); tekstura szukana także z inną końcówką (`DREWNO.BMP` -> `drewno.dds`) i w `../../textures/` obok modelu, brak tekstury trafia do logu.

- Menu gry: menu główne (Nowa gra / Kontynuuj / Ustawienia / Sterowanie / Wyjście, w tle kamera krąży nad wioską, własna muzyka), pauza pod ESC (Wróć / Ustawienia / Sterowanie / Menu główne / Wyjście), okno sterowania. Ustawienia jak w Osadnikach, zapisywane w `save/rpg_settings.json` (w trybach testowych nie). `RPG_OPEN=game|pause|settings|controls`.
- Teren z 8 warstwami tekstur liczonymi z reguł: trawa, łąka, ściółka leśna, plaża przy wodzie, żwirowa ścieżka z wioski do obozu i plac obozu, bruk na placu wioski, skała na stromych zboczach, śnieg na szczytach.
- Silnik: `GameSettingsWindow` (`feature/gui/game_settings_window.h`) - gotowe okno ustawień (dźwięk, rozdzielczość, pełny ekran, VSync, limit FPS, cienie, mgła) na `GameSettings`; Osadnicy używają go zamiast własnej kopii (ten sam układ - testy UI bez zmian). `applyTerrainLayers` (`object/terrain/terrain_layers.h`) - maski warstw terenu liczone w programie z reguł (wysokość, nachylenie, własne kształty), równolegle na `JobSystem`, bez plików pośrednich; `spawnTerrainFromJson` może zwrócić komponent terenu.

- RPG akcji z kamerą z trzeciej osoby na terenie wyspy (warstwy tekstur jak w `08_game`, gęstsze kafelkowanie w `assets/teren/rpg_wyspa`). Bohater to model glTF `hooded-blade`, przeciwnicy - `goblin` (zwykłe i herszt). Animacje dobierane do ruchu: idle / chód / trucht / sprint z tempem prędkość ÷ naturalna prędkość klipu, ciosy (szybki cios LPM, kopnięcie PPM) zsynchronizowane z momentem trafienia w symulacji, upadek po śmierci.
- Misja: rozmowa ze starszym wioski, obóz goblinów (5 obrońców + herszt), skrzynia z amuletem, powrót. AI goblinów: straż, patrol, pościg ze wspólnym alarmem, powrót po ucieczce gracza. Mikstury, regeneracja, powrót do wioski po śmierci, muzyka bitewna, liczby obrażeń, znacznik celu.
- Wioska, obóz i las rozmieszczane deterministycznie na terenie (płaskie miejsca, przejście bez wody i urwisk). Kamera nie wchodzi w budynki.
- `RPG_UITEST=1` (kamera, sterowanie z prawdziwego wejścia, cała misja i walka na kopii świata, animator), `RPG_AUTOPLAY=<s>` + `RPG_SPEED=<x>` (bot przechodzi misję), `RPG_CAMERA=<odl>`.
- Silnik: `GltfAnimator` (klipy po nazwie, płynne przejścia przez mieszanie póz, klipy jednorazowe); `sampleAnimationPose` / `blendPoses` / `poseToJointMatrices` / `findAnimation`, `GltfSkinnedInstance::setJointMatrices` i `setVisible` (ukrywa też części modelu). `spawnTerrainFromJson` / `addTerrainSystems` / `mapTerrainPath` (`object/terrain/terrain_loader.h`) - `08_game` korzysta z nich zamiast własnej kopii kodu.

### Spójny motyw GUI, tekstury i widoczność widgetów

- `GuiTheme` ustawia kolory i grubości wszystkich okien oraz kontrolek; Osadnicy używają złoto-brązowej palety spójnej z HUD. Motyw można podmienić przez `GuiMgr::setTheme`.
- Combo box ma strzałkę rozwijania (chevron), wyróżnienie wybranej pozycji i wspólne obramowanie.
- `GuiWidget::setVisible` pozwala ukrywać kontrolki; okno akcji budynku pokazuje tylko dostępne działania (zburzenie, połączenie drogą, droga, wyprowadzenie załogi, uśpienie) i dopasowuje wysokość do ich liczby.
- Nowy `GuiImage` nakłada tekstury w oknach (wycinek UV + tint); okno może mieć teksturę tła (`setBackgroundImage`), a `addOverlayImage` przyjmuje tint. Shader tekstu mnoży teksturę przez kolor wierzchołka.
- Osadnicy: paski i napisy nad budynkami (`kWorldBarDepth`, `kWorldLabel*Depth`) leżą za panelami HUD, więc nie prześwitują już przez gospodarkę, minimapę, pasek surowców i okno zaznaczenia.
- Osadnicy: czekający tragarze nie ustawiają już `ghostTimer`, więc `separateUnits` ich rozpycha — wcześniej cała grupa stała w jednym punkcie przy fladze i wyglądała jak pojedyncza znikająca jednostka, dopóki nie dostała zlecenia transportowego. Test w `app_tests.cpp` pilnuje rozstawu.
- Osadnicy: reguły tłumu przeniesione z `world_movement.cpp` do `UnitCrowd` (`unit_crowd.*`): jedno miejsce na rozpychanie, ustępowanie idącym, przeciskanie (`passThrough`) i wypychanie uwięzionych. Wojsko, osadnicy i tragarze używają tych samych zasad.
- Osadnicy: zamek przyjmuje nowego osadnika, gdy jest jedzenie i miejsce w limicie ludności — bez warunku „brakuje rąk do pracy”. Nadmiar osadników może czekać w zamku. Test `populationGrowthTest` sprawdza nabór przy zerze wakatów.
- CPU: `TransformSystem` przechodzi drzewo od korzeni bez `unordered_map` i `std::function`; `Entity` trzyma wskaźnik do `HierarchyComponent`. Culling cieni dla kaskad/świateł lokalnych idzie równolegle przez `JobSystem`, a nagrywanie `vkCmd*` zostaje na jednym wątku. Dodane profile per system ECS i faz ekstrakcji.
- Platforma: etykiety rozdzielczości pokazują proporcję, np. `2560 x 1080 (21:9)`, `1920 x 1080 (16:9)`.
- Platforma: lista rozdzielczości zawiera tryby 21:9 (2560x1080, 3440x1440, 3840x1600, 5120x2160) i 32:9 oraz wszystkie tryby fullscreen zgłaszane przez SDL dla bieżącego monitora. Tryby SDL nie są filtrowane obszarem bez paska zadań — wcześniej natywne 1920x1080 znikało z listy, gdy panel zabierał kilkadziesiąt pikseli.
- Oświetlenie: ambient hemisferyczny — `Engine::setAmbientGroundColor` (kolor od ziemi), `setAmbientColor` to teraz kolor od nieba; pole `ambientGroundColor` w UBO. Bez wywołania ziemia = niebo (inne gry wyglądają jak dawniej). Osadnicy: niebo chłodne, ziemia ciepła, siła 0,45 zamiast ~0,11 z modelu nieba — zbocza odwrócone od słońca nie są już czarne i nie udają cienia przy wyłączonych cieniach. Strojenie: `SETTLERS_AMBIENT=<siła>`.
- Ustawienia: cienie mają jedno pole `shadowQuality` (0 = wyłączone); `shadows` z dawnych plików jest tylko migrowane przy wczytaniu. Renderer liczy `shadowsEnabled()` z presetu, a wyłączenie i ponowne włączenie cieni wraca do ostatniego presetu.
- Platforma: zmiana rozdzielczości w pełnym ekranie wybiera najbliższy tryb fullscreen SDL (`SDL_GetClosestFullscreenDisplayMode`) i przebudowuje swapchain; wcześniej `SDL_SetWindowFullscreen` zostawiał rozdzielczość pulpitu.
- Silnik: `ShadowQuality` (Off/Low/Medium/High) z presetami liczby kaskad, świateł lokalnych z cieniem i próbek PCF; `Renderer::setShadowQuality`, `Engine::setShadowQuality`, `GameSettings::shadowQuality` i wybór w ustawieniach Osadników.
- Cienie: PCF 9 próbek (namiot 1-2-1) tylko dla bliskiej kaskady słońca w presecie Wysokie, dalekie kaskady i światła lokalne 4 próbki w ±0,5 teksela (ten sam namiot 3×3 co dawne 9 próbek, za cenę 4 odczytów), blending z dalszą kaskadą też tańszy, a cień nie jest próbkowany dla `N·L <= 0`. Bez zmiany rozdzielczości map i liczby kaskad — profil pokazał, że koszt siedzi w próbkowaniu oświetlenia, nie w shadow passie.
- Silnik: przeniesione generyczne moduły z Osadników — `core/slot_ref.h` (`Ref`/`SlotFreeList`), `core/stats_tracker.h`, `feature/ai/crowd.*`, `feature/ai/road_network.h`, `feature/gui/gui_graph.*` i `feature/economy/stock_ledger.h`; gry zachowują cienkie nagłówki zgodności i polityki, a dokumentacja opisuje ich API.
- Osadnicy: refactoring statystyk — `StatsTracker` (`game_stats.*`) zbiera wyłącznie próbki, a `StatsPanelWidget` (`stats_panel.*`) jest widokiem bez zależności od `SettlersApp`; zapis i testy korzystają z trackera.
- Osadnicy: okno **Gospodarka** (I) przeniesione na zakładki Towary/Magazyny/Transport/Warsztaty — limity zapasu i tragarze ustawia się na miejscu, a ogólne statystyki zostają pod F2 (bez dublowania).
- Osadnicy: okno **Statystyki** (F2) z zakładkami Ludność/Budynki/Gospodarka/Wojsko — bieżące liczby i wykresy w czasie. Próbka co 30 s gry, cała historia zapisywana w pliku gry. Dodany silnikowy widget `GuiTabs`.

- Osadnicy AI: po nieudanej fali kara rośnie o 3 (wcześniej +10 z capem 12 blokowało kolejne ataki). Wymagana armia rośnie z każdą falą i każdą porażką, ale najwyżej do połowy ludności frakcji (`kArmyMaxPopulationShare`) — większa osada wystawia większe fale, a mała nie czeka w nieskończoność. Wynik fali liczą tylko jej żołnierze (`Unit::aiWave`, w zapisie), nie obrońcy z `attackMove`. Brak znanego celu jest sprawdzany jawnie, niezależnie od progu utility.
- Osadnicy: szturm na wieżę ma priorytet nad gonieniem osadników — żołnierz z rozkazem zdobycia wieży nie przerywa go dla cywila; automatycznie najpierw wybiera wrogą wieżę w zasięgu, potem cywili. Wrogich żołnierzy nadal atakuje. Test `towerHarassTest`.
- Osadnicy: koszary nie tworzą już nowych ludzi — biorą wolnego osadnika, wysyłają go do koszar, a po dowiezieniu broni i racji zamieniają w żołnierza. Ludność się nie zwiększa, spada liczba cywilów; bez wolnych osadników kolejka czeka.
- Osadnicy: w menu pauzy przycisk prędkości ma obok osobny przycisk `-` do zwalniania czasu (wcześniej dało się tylko przyspieszać); klawisze `[`/`]` bez zmian.
- Osadnicy: bezczynni osadnicy/robotnicy/budowniczy zostają w rejonie zakończonej pracy (rozłożeni po mapie), a nowi dostają posterunek przy losowej fladze frakcji. Zadanie dostaje najbliższy człowiek zamiast ktoś biegnący spod zamku. Test `idleSpreadTest`.
- Osadnicy: nowy tragarz idzie do najbliższej połączonej flagi (nie zawsze do zamku), a czekający tragarz zostaje przy swojej połączonej fladze — obsługa trafia do najbliższego zamiast do biegnącego z zamku.
- Osadnicy: żołnierze ostrzelani przez wrogą wieżę reagują jako grupa — jeśli w rejonie jest ich więcej niż obrońców (załoga + żołnierze wroga + wieża), wszyscy szturmują, inaczej cała grupa wycofuje się poza zasięg (`reactToTowerFire`). Zasięg wieży zmniejszony ze 120 do 100; warunek fali AI i zwiększanie kolejnej grupy po porażce bez zmian. Test `towerHarassTest`.

### Zasoby GPU przez RAII, wspólne layouty i KTX2

- Usunięte `ShaderManager`, `TextureManager` oraz typy `ShaderProgram`, `ShaderManifest`, `MeshAsset`, `TextureAsset`, `RotationSpeed`, `Transform`; tekstury ładuje `Renderer::loadTexture`/`loadTextureFromMemory`/`loadTextureFromRgba8`, a shadery `vk::ShaderModule`.
- Bufory przechodzą na `VulkanBuffer` (RAII + VMA): `createDeviceLocal`, `upload`, `uploadAt`; usunięte ręczne `findMemoryType`/`createBuffer`/`createDeviceLocalBufferWithStaging`.
- Wspólne `render/descriptor_layouts.*` dla setu 0, kości (push descriptor) i samplerów nakładki — koniec z dwiema kopiami układu deskryptorów.
- Unieważnione potoki materiałów czekają w kolejce `resource_retirement` i są zwalniane przez `collectGarbage`, bez `vkDeviceWaitIdle`.
- Tekstury `.ktx2` przez opcjonalny libktx; PNG/JPG dekoduje SDL3_image (`platform/image_loader`) - także zewnętrzne pliki glTF i tekstury osadzone w GLB (bez plików tymczasowych).
- glTF: obsługa tekstur WebP (`EXT_texture_webp`), pełne mapy PBR (normal/ORM/emissive) dla modeli szkieletowych oraz UV bez odwracania V — tekstury w silniku są przechowywane od góry, tak jak w glTF.
- glTF: `KHR_texture_transform` (scale/offset/rotation) jest wpiekany w UV siatki; materiały z `alphaMode = BLEND` idą do przezroczystości.
- `03_flyaround`: dodano statyczną sofę `SheenWoodLeatherSofa.glb` (CC BY 4.0) i animowany model `hooded-blade.glb` (CC0); usunięto `BrainStem` (licencja Poser EULA).
- `03_flyaround`: animowane modele odtwarzają po kolei wszystkie swoje klipy (`ClipPlaylist`), z pomijaniem akcji o zerowej długości.
- Osadnicy AI: priorytet rdzenia gospodarki (drwal → tartak → kamieniarz), pomijanie nieosiągalnego budynku zamiast blokowania listy, a wieża poszerzająca teren dopiero po własnym źródle kamienia. Kamieniarz wydobywa kamień co 8 s (wcześniej 5 s).
- Osadnicy AI: fala ataku kończy się sukcesem przy zniszczonym budynku wroga albo zdobytej wieży; po nieudanej fali następna wymaga większej armii (kara +3, limit z ludności).
- Osadnicy: wiele slotów zapisu — lista w GUI (nazwa, czas gry, poziom), zapis do istniejącego lub nowy slot, wczytywanie wybranego zapisu; lista przewijana kółkiem myszy.
- Osadnicy: naprawione tło minimapy i panelu zaznaczonego budynku — wypełnione obramowanie leżało przed treścią i rysowało brązowe kwadraty.
- Osadnicy: myśliwy poluje tylko w lesie — minimum 5 dojrzałych drzew obok siebie (promień 18); poza lasem nie ma zwierzyny i nie produkuje mięsa.
- Osadnicy AI: wybór budynku przez utility score — reguły zgłaszają kandydatów z pilnością (np. tartak 70, przy deskach < 5 → 95), a planista bierze najwyższy wynik. Progi i wyniki w `ai_economy_rules.h`.
- Osadnicy: progi AI i transportu wyciągnięte do stałych (`kAi*`, `kTransportDispatchInterval`, `kProblemMessageInterval`); `units`/`orders` nadal używają `SlotFreeList` i generacji, bez kompakcji unieważniającej `Ref` i zapis.
- Osadnicy AI: atak i zwiad po utility score — armia 0-50 pkt, +30 za znany słaby punkt, +20 za bezpieczną gospodarkę; atak po progu 80 zamiast stałych 180 s. Zwiad ocenia odkrycie mapy, brak wiedzy o wrogu i zagrożenie zamku.
- Osadnicy AI: Forester Synergy — brak miejsca na drwala podnosi utility leśniczego (posadzi drzewa), a ostatnio nieudany typ budynku jest chwilowo pomijany zamiast pętli „nie ma gdzie postawić”.
- Osadnicy AI: po ataku na terytorium `defendTerritory()` wysyła wolnych żołnierzy (attackMove) w rejon ataku, zostawiając 1–2 przy zamku; załogi wież i zwiadowca zostają na miejscu.
- Osadnicy: uciekają dopiero w zasięgu ataku wroga — łucznicy strzelają z dystansu (ok. 55 j.), miecznicy dopiero z bliska; wojsko w wieżach (Garrison) nie liczy się jako zagrożenie polowe. Przy atakowanej wieży/zamku szukają innego schronienia dalej od wroga, a bez niego uciekają w pole; reagują też na ostrzał samego schronienia.
- Wieże i zamki nie strzelają do cywilnych osadników przebywających na własnym terytorium (nawet gdy wieża stoi przy granicy); żołnierze i osadnicy poza własną ziemią nadal są atakowani.
- `TimeDelta` ma precyzję `double` w milisekundach, a `kFramesInFlight` jest wspólnym źródłem liczby klatek w locie.
- Mgła wolumetryczna używa buforów lokalnych wolumenów per klatka i push descriptorów; doszło `setWaterLevel` oraz wybór mgły w mapie (`fog.volumetric`).

### Partie uploadów siatek przez kolejkę transferową

- Jeśli GPU udostępnia odrębną rodzinę transferową, uploady statycznych siatek idą partiami na tę kolejkę i sygnalizują monotoniczną oś timeline.
- Zgłoszenie grafiki czeka na upload i wykonuje acquire bariery Synchronization 2; bufory staging są zwalniane dopiero po ukończeniu zależnego zgłoszenia grafiki.
- Urządzenia bez osobnej rodziny transferowej zachowują ścieżkę kolejki graficznej.
- `MeshManager::uploadStats()` podaje wysłane partie i bajty oraz opóźnienie hosta od submitu do wykrycia ukończenia; nie jest to czysty pomiar czasu GPU.
- Test GPU sprawdza partie uploadów wraz z walidacją synchronizacji.

### Obrazy GPU przez VMA i RAII

- Dodany move-only `VulkanImage`, który posiada obraz, alokację VMA i utworzone widoki; `VulkanSampler` porządkuje własność samplerów tekstur.
- Przeniesione tekstury, G-Buffer, głębia, cienie, kopia sceny, mgła wojny, GUI, atlas fontów oraz głębia swapchaina.
- Obrazy swapchaina nadal należą do Vulkan, a ich widoki mają właściciela RAII.
- Stare generacje tekstur zachowują obraz i sampler do potwierdzenia użycia przez timeline oraz aktualizacji deskryptorów.
- Usunięta ręczna funkcja alokacji obrazów; awaria tworzenia VMA jest zgłaszana podczas inicjalizacji.
- Dodany test bez GPU dla własności, przenoszenia, częściowych błędów inicjalizacji i kolejności zwalniania.

### Profiler rzeczywistego czasu GPU

- `ENGINE_GPU_PROFILE=1` włącza timestamp queries; `ENGINE_PROFILE=1` włącza pomiary CPU i GPU.
- Pomiar całej klatki i przebiegów: cienie, G-Buffer, oświetlenie, kopia sceny, przezroczystość, nakładki oraz etapy aktywnych funkcji (w tym mgły).
- Osobne zakresy zapytań dla slotów klatek, odczyt po timeline bez oczekiwania na query i bez doliczania pominiętych klatek.
- Raport `[profil GPU]` zawiera średnie w ms i liczbę próbek; `Renderer::gpuProfile()` udostępnia ostatnią zakończoną klatkę.
- Obsługa okresu i szerokości licznika timestampów oraz bezpieczne wyłączenie profilera przy braku obsługi.

### Stały tryb Synchronization Validation

- Debug domyślnie włącza `validate_sync`; Release można uruchomić z `ENGINE_SYNC_VALIDATION=1`.
- Konfiguracja warstwy przez `VK_EXT_layer_settings`; brak wymaganej warstwy/rozszerzenia zgłasza błąd inicjalizacji.
- Callback liczy błędy i ostrzeżenia, a raport można zachować także po zniszczeniu silnika.
- Dodany test GPU: zmiana rozmiaru, minimalizacja/przywracanie, podmiana tekstur i samplerów, usuwanie siatek oraz celów uploadu.
- Opcja CMake `ENGINE3D_ENABLE_GPU_TESTS` rejestruje test okna w CTest.

## Czas życia zasobów według timeline

- Wspólna oś kolejki graficznej dla uploadów siatek i renderowania, należąca do VulkanContext.
- Bufory siatek wracają do puli lub są niszczone po potwierdzeniu zakończenia zgłoszeń GPU, bez odliczania klatek CPU.
- Pula gotowych buforów hosta ma limit 64 MiB / 128 buforów.
- Każda stara generacja tekstury/samplera czeka na zakończenie pracy GPU i podmianę deskryptorów wszystkich slotów.
- Odpytanie i sprzątanie zasobów działa także przy zminimalizowanym oknie.

### Synchronization 2 i timeline jako jedyna ścieżka

- Zgłoszenia GPU przez `vkQueueSubmit2`; renderer i uploady czekają na rosnące wartości timeline.
- Usunięte fences, API `SynchronizationMode` oraz wybór Standard/Timeline/Off w przykładach 05, 08 i 10.
- Pole ustawień `syncMode` jest ignorowane w starszych plikach i nie jest już zapisywane.
- Binarne semafory pozostały na wymaganej przez WSI granicy acquire/present, per slot/per obraz.

## 0.7.0

Refaktoring ekonomii i AI (bez zmiany balansu):
 - Wydzielone reguły niezależne od uruchomionego silnika: `StockView`/`StockLedger` (zapasy i płatności),
   `ProductionPlanner` (brakujące ogniwo produkcji) i `RoadNetwork` (Dijkstra z pamięcią wyników).
 - `EconomySnapshot` opisuje stan gospodarki na krok AI; proporcje i minimum gospodarki są w `ai_economy_rules.h`.
 - Kod AI podzielony na koordynację, ekonomię, lokalizację budynków i wojsko; transport na trasy,
   finansowanie, przydział i automat tragarza. Osobne pliki gospodarki, logistyki oraz obsady prac świata.
 - Dane obiektów w `world_state.h`; wybór źródła dostawy oddzielony od rezerwacji towaru.
 - Testy reguł `settlers_economy_tests` uruchamiane przez CTest bez okna, SDL i Vulkan.
 - Przewodnik po odpowiedzialnościach, przepływie danych i dodawaniu produkcji: `doc/31_settlers_architektura_ekonomii.md`.

Przykład `10_settlers` — gra strategiczna w stylu "Osadników" (budowa, ekonomia, walka z AI).

Zachowanie ludności i walka:
 - Naprawy obejmują każde rzeczywiste uszkodzenie, także powyżej dawnego progu 97% PŻ. Końcówki float
   mniejsze niż 0,01 PŻ (np. 319,99664/320 w starym zapisie) są domykane do pełna bez zużywania desek.
 - Wczytanie normalizuje te końcówki i usuwa błędną blokadę naprawy; dostępne deski lub opłacony kredyt
   ponownie odblokowują rzeczywistą naprawę. Panel zaokrągla PŻ zamiast obcinać je do niższej liczby.
 - Maksymalna ludność zwiększona z 250 do 500 osób na stronę.
 - Zamek zapewnia 30 miejsc dla ludności (wcześniej 14), a dom zwiększa limit o 15 (wcześniej 6).
 - Osadnicy uciekają przed wrogim wojskiem (nowy stan `Flee`) pod wieżę albo do zamku; gdy są tam dalej
   atakowani - szukają schronienia dalej od wroga albo uciekają w pole. Po odejściu wroga wracają do pracy.
 - Obrońca na własnym terytorium dostaje o 17,5% mniej obrażeń (`kHomeDefenseDamageReduction`); na ziemi
   wroga walczy bez bonusu.
 - Po wybiciu tragarzy warsztat z pełną flagą oddaje pracownika do puli tragarzy (`recoverCarrierShortage`),
   więc gospodarka wznawia się bez burzenia budynków; nadmiar tragarzy później wraca do warsztatów.
 - Domyślny limit zapasu desek i broni w magazynach to 40 (oba towary były wcześniej bez limitu); drewno
   pozostaje z limitem 40.
 - Uśpienie warsztatu (okno Akcje): budynek przestaje produkować i zwalnia pracownika do innych zadań;
   po wybudzeniu dispatcher przydziela pracownika ponownie i produkcja rusza. Nad uśpionym budynkiem widać
   ikonkę księżyca z podpisem „uśpiony”. Stan `sleeping` jest w zapisie gry.
 - Po zakończeniu gry mgła wojny znika na stałe (`World::revealAllFog`) - całą mapę widać w podglądzie po
   porażce i w wolnej grze po zwycięstwie; zapis i wczytanie zachowują odkrytą mapę.
 - Naprawione zabieranie pracownika warsztatu z nieaktualnym znacznikiem pełnej flagi (`recoverCarrierShortage`):
   wcześniej tartak nigdy nie kończył produkcji, bo kolejni pracownicy byli od razu przenoszeni do tragarzy.
 - Naprawa budynków korzysta z desek w magazynach **oraz** z wolnych desek na połączonych flagach
   (`spendPlankForRepair`); gdy brak wolnych ludzi, naprawę może przejąć pracownik zablokowanego warsztatu.
   Usunięte wcześniejsze samoleczenie budynków - naprawa ma znowu zużywać deski.
 - Osadnicy uciekają też przed wrogą wieżą/zamkiem, który może do nich strzelać (nie tylko przed żołnierzami);
   pod pustą własną wieżą (bez załogi, więc niestrzelającą) uciekają dalej, gdy zbliża się wroga armia.
 - Ukończony budynek ma od razu pełne PŻ (wcześniej 90% i od razu prosił o naprawę). Nieaktualny znacznik
   "brak desek do naprawy" na pełnym budynku jest czyszczony; naprawiacz nie płaci drugi raz za pełny budynek.

Czytelność kodu:
 - Komunikaty logów i wyjątków silnika oraz komentarze po polsku (ok. 120 komunikatów, 45 komentarzy); usunięta
   niedokończona klasa `VulkanImage`; poprawiony komunikat cząsteczek z pojedynczym `{` (błąd formatu w `std::vformat`)
 - Przykłady 03-07 i 09: zamiast jednego długiego `main` (do 460 linii) kroki-funkcje (niebo, teren, modele,
   kamera, HUD); wspólne `FlyCamera` (engine/camera/fly_camera.h - WASD + mysz) oraz `Engine::keyPressed` /
   `requestQuit` zamiast powtarzanej obsługi Esc przez `SDL_EVENT_QUIT`. 06 i 09: kamera startuje nad terenem
   (wcześniej w środku góry - szary ekran)
 - `Engine::loadMap` (495 linii) podzielone na sekcje pliku mapy w `engine/core/engine_map.cpp`
 - `loadGltfModel`, `ParticleSystem::load` (opis formatu .particle), `recordShadowPass`, `recordGBufferPass`
   podzielone na kroki (glTF sprawdzony: wynik identyczny dla 11 modeli)
 - Osadnicy: planista AI (`aiBuildNext`) jako reguły `aiChoose*` z `AiChoice`; panel zaznaczenia na flagę /
   budynek / jednostkę / grupę; tragarz (`updateCarrier`) według stanów; nazwane stałe leczenia i napraw
   wspólne dla symulacji i HUD (`kRecoveryDelay`, `kRepairBelowHp`)
 - Osadnicy - podział klasy World: komputerowy przeciwnik to osobna klasa `AiPlanner` (ai_planner.h/.cpp, metody bez
   przedrostka ai*), a przewóz towarów (trasy po drogach, zlecenia, tragarze) - klasa `Transport` (transport.h/.cpp).
   Obie czytają świat przez referencję; flagi, drogi i magazyny zostają w World (world_roads.cpp 1400 -> 860 linii)
 - `GuiRenderer` i skybox: czytelne nazwy zmiennych zamiast skrótów (`vb_`, `odl`, `przes`...)

Usunięte duplikaty (ok. 1800 linii kodu mniej; zachowanie bez zmian, sprawdzone walidacją i testami):
 - `vk::GraphicsPipelineBuilder` + `vk::createPipelineLayout` + `vk::ShaderModule` (RAII) - 17 potoków w 11 plikach
   (G-Buffer, cienie, deferred, materiały, niebo, ocean, siatka, GUI, tekst, mgła) bez ręcznych struktur Vulkana;
   wspólne ustawienia potoków cieni (`buildShadowPipelinePair`) i G-Buffera (`gbufferPipelineBase`)
 - shadery: jeden blok push constants materiału `shared/material_push.hlsl` (był skopiowany w 6 shaderach)
   i cieni `shared/shadow_push.hlsl` (2 shadery) - układ zgodny z `push_constants.h` w jednym miejscu
 - `SkinVertex` (core/types.h): opis danych kości był powtórzony w G-Buffer, cieniach, materiałach i glTF
 - generator indeksów terenu: 15 ręcznie rozpisanych przypadków zszywania krawędzi (745 linii) zastąpione jedną
   regułą "wachlarza" na krawędź (115 linii); wynik identyczny dla wszystkich rozmiarów siatki, LOD i konfiguracji
 - dekoder DXT1/3/5: wspólne `decodeBc1ColorBlock` / `decodeBc4AlphaBlock` zamiast trzech kopii
 - tekstury: 4 funkcje domyślnych tekstur 1x1 -> `createSolidTexture` (kopiowanie z CPU, bez bufora pośredniego);
   `loadTexture` i `loadTextureFromMemory` dzielą `uploadTexture`; atlas czcionki wgrywany jedną funkcją
   (był skopiowany przy przebudowie atlasu) przez hostImageCopy
 - jedno `vk::beginOneTimeCommands/endOneTimeCommands` zamiast 4 kopii; samplery G-Buffera i mgły przez
   `vk::createClampSampler(device, filtr)`
 - cząsteczki: wspólny krok symulacji dla wersji jednowątkowej i równoległej; Osadnicy: `dist2D` -> `distanceXZ`

Vulkan 1.4 jako minimum (bez ścieżek dla 1.3):
 - Wymagany Vulkan 1.4 z push descriptors i hostImageCopy (wybór karty sprawdza też formaty R8/RGBA8); usunięte
   `apiVersion()`, `ENGINE_VULKAN_API`, rozszerzenie KHR dla push descriptors
 - Synchronizacja 2: wszystkie 31 `vkCmdPipelineBarrier` zastąpione `vk::imageBarrier(s)/memoryBarrier`
   (pola z nazwami, etapy przy każdym obrazie); jedno `vk::generateMipmaps` zamiast dwóch kopii generowania mipmap
 - Push descriptors: oświetlenie deferred (G-Buffer + mapa cieni) i GUI (biała tekstura, obrazki) bez pul i setów
   osobnych na każdą klatkę
 - Kopiowanie obrazów z CPU (hostImageCopy): mgła wojny, obrazki GUI (minimapa) i biała tekstura GUI bez buforów
   pośrednich, poleceń GPU i `vkQueueWaitIdle` - aktualizacja minimapy i mgły to jedno `vkCopyMemoryToImage`

Vulkan 1.4 (wcześniejszy etap - zastąpiony powyżej):
 - Silnik naprawdę korzysta z Vulkan 1.4, gdy jest dostępny (minimum 1.3): wersja API = min(loader, sterownik karty,
   1.4) - wcześniej instancja prosiła o 1.4, ale urządzenie dostawało tylko cechy 1.2/1.3, a VMA miało wpisane 1.4 na
   sztywno (na sterowniku 1.3 wołałoby nieistniejące funkcje). Przy 1.4 włączane są obsługiwane cechy rdzenia 1.4
   (maintenance5/6, pushDescriptor, dynamicRenderingLocalRead, indexTypeUint8). Wybór GPU sprawdza wersję, wymagane
   cechy i swapchain, karta dedykowana ma pierwszeństwo (nie "pierwsza z listy"); log podaje używaną wersję i powód
   pominięcia innych kart. `ENGINE_VULKAN_API=1.3` - wymuszenie 1.3

Usunięty martwy kod (ok. 1100 linii; wszystko jest w historii git):
 - nieużywane zmienne i funkcje z -Wall -Wextra (m.in. model_3ds, model_gltf, sprite, skydome, przykłady 03/06/07/08)
 - całe podsystemy bez użytkowników: `LayerManager` (silnik aktualizował pustą listę warstw), zapis/wczytanie scen
   (`SceneSerializer`, `PrefabSerializer` z jego testem i metody `SceneManager::serialize*/deserialize*/…Prefab`)
 - ok. 80 nigdy niewołanych metod (gettery kamery, terenu, mgły wolumetrycznej, GUI, sprite'ów, cząsteczek,
   `Entity::getComponents/hasComponent/removeComponent`, akcje `actionReleased/bindActionKey/wasReleased`,
   `MeshBuilder::setTransform` z całym przekształceniem, kolejka i pula poleceń obliczeniowych Vulkan itd.)
 - zostawione świadomie: konfiguracja loggera (`setLevel`, `useFileBackend`…) - opisana w doc/10_logger.md

Przegląd błędów (narzędzia):
 - Sprawdzone: build z -Wall -Wextra (36 ostrzeżeń - martwy kod, porównania int/uint w pętlach; bez błędów logiki),
   ASan + UBSan (clang) na teście UI, autoplay z walką i przykładach 01-09 (0 zgłoszeń, 0 wycieków w naszym kodzie),
   build z -D_GLIBCXX_ASSERTIONS (sprawdzanie indeksów kontenerów) na teście UI i autoplay, walidacja Vulkan w Debug.
   ThreadSanitizer nie działa ze sterownikiem NVIDIA (wewnętrzny błąd TSan przy starcie).
 - Naprawione: po wprowadzeniu Ref<T> nieaktualne odwołanie daje -1 - tragarz idący z towarem do magazynu, który
   zburzono, a jego slot zajął nowy budynek, czytał buildings[-1] (wywalenie gry w długiej partii). `buildingOrDead`
   w kodzie tragarzy i zleceń, zabezpieczenia żołnierzy (wieża / cel budynek), kwarantanna slotów budynków, flag
   i dróg 30 s. Test `staleRefTest` (w buildzie z asercjami bez poprawki przerywa program, z poprawką przechodzi)

Raport awarii:
 - Naprawione wywalanie gry w widoku debug (F3): `snprintf("%d", b.worker)` po zmianie pól na `Ref<T>` dostawał
   obiekt zamiast inta (to samo w `describeUnit`). Build ma teraz `-Werror=format` - taka pomyłka nie skompiluje się
 - `installCrashHandler` (engine/core/crash_handler.*, woła go Engine::initialize): przy SIGSEGV/SIGBUS/SIGFPE/
   SIGILL/SIGABRT i nieobsłużonym wyjątku C++ zapis `crash/<program>_<data>.log` - przyczyna i adres, miejsce awarii
   (plik:linia z łańcuchem funkcji inline), stos wywołań z nazwami funkcji i liniami (addr2line z binutils), ostatnie
   64 wpisy logu; potem systemowy coredump jak wcześniej. Release budowany z `-g1` (tablice linii; binarki ~4x
   większe), symbole binarek eksportowane. Test: `ENGINE_CRASH_TEST=segv|abort|throw`

Poprawki z drugiego przeglądu:
 - `Ref<T>` pamięta wektor swojego świata (odczyt zawsze sprawdza właściwy świat, także przy dwóch światach naraz;
   `World::activate()` ustawia świat dla nowych przypisań), indeks spoza wektora = nieważny (uszkodzony zapis nie
   wyjdzie poza tablicę), wczytanie przez `Ref::setLoadedIndex` (generacja 0, bez czytania wektora)
 - `saveLoadTest` porównuje wszystkie klucze zapisu (nowe pola, np. wiedza AI o mapie, sprawdzane automatycznie)
 - AI: po "żadna wieża nie doda lądu" minuta bez wież poszerzających (bez prób i logów co 3 s)
 - AI mniej pasywne: etap "wojsko" (koszary + łańcuch broni) przed bieżącymi brakami materiałów, gdy podstawa
   gospodarki stoi; mniejsza pierwsza fala (3/4/5 wg poziomu, kolejne do +4), 1 obrońca przy małej armii;
   producenta brakującego materiału AI dobudowuje tylko, gdy ma mniej niż dwóch (wcześniej 6 kopalń kamienia "na
   wieżę" zjadało jedzenie i osada stawała); wieża obronna tylko, gdy stać na nią od razu. Autoplay (4 mapy,
   x24): każda partia kończy się zwycięstwem w 20.-30. minucie, fale od 8.-20. minuty; log `[ai]` fal i
   `[autoplay] wojsko` (wolni żołnierze, ludność, fale)

Obrona AI:
 - Wieże obronne: przy zagrożeniu (niedawny atak - frakcja pamięta, skąd przyszedł, `lastAttackPos`; albo znany
   budynek wroga bliżej niż 650) AI stawia gęsto wieże na granicy od strony zagrożenia (`aiDefenseFront`), bez wymogu
   nowego lądu. Limit wież frontu (w stożku +-35° w stronę zagrożenia): 1 + budynki/8 (max 5), +1 po ataku, nie więcej
   niż żołnierzy na załogi; tylko przy działającej gospodarce (tartak, min. 8 budynków)

Poprawki AI (wieże):
 - AI nie stawia już "stada" wież przy morzu ani pierścienia wież wokół zamku: wieża musi dodać min. 35% nowego,
   osiągalnego lądu w swoim zasięgu (`aiTowerGain`) i stać z dala od innych wież/zamku; cel rozbudowy (las, skały)
   musi być osiągalny pieszo (`landReachable` - las za wodą dawał rząd wież wzdłuż brzegu). Gdy żadna wieża nic
   nie doda, AI rezygnuje z wieży i buduje co innego; log `[ai]` podaje zysk lądu każdej wieży

Poprawki z przeglądu:
 - Osadnicy: `canPlace` sprawdza wszystkie drogi w pobliżu (wcześniej po 16 drogach pętla je pomijała - przy gęstej
   sieci budynek dawał się postawić na drodze); `removeFlag` unieważnia pamięć odległości po drogach;
   `findEnemyUnitNear` bez alokacji (kubełki przeglądane wprost); wygląd drzew i skał (skala, obrót) liczony
   w `present` raz na klatkę zamiast w każdym kroku symulacji
 - Dźwięk: `playMusic` nie dekoduje na wątku gry (pierwszą porcję robi wątek strumienia), a wątek strumienia
   dekoduje bez blokady - `playMusic`/`stopMusic` nie czekają na dekoder
 - Renderer: kopia koloru sceny tylko, gdy aktywny feature jej potrzebuje (`IRenderFeature::needsSceneColor`,
   ocean) - bez oceanu ~8 MB kopii na klatkę mniej; zmiana filtra i przeładowanie tekstury bez `vkDeviceWaitIdle`
   (deskryptor podmieniany w secie każdej klatki po jej zakończeniu, stare samplery/obrazy niszczone po klatkach
   w locie)
 - `JobSystem::parallelFor` bez alokacji na kawałek (licznik atomowy, pomocnicy z jednym wskaźnikiem, wywołujący
   też liczy i pomaga, czekając - zagnieżdżenie bez zakleszczenia; `currentSlot()` = bufor na wątek);
   animacje glTF + MD2 jednym `parallelFor`, wyniki MD2 i bufory ekstrakcji paczek używane ponownie -
   ekstrakcja paczek 0,49 -> 0,36 ms

Osadnicy:
 - Stabilne uchwyty z generacją (`slot_ref.h`): odwołania między obiektami to `Ref<T>` (indeks + generacja slotu),
   martwe sloty jednostek, budynków, flag, dróg, zleceń i sadzonek są po kwarantannie używane ponownie - wektory
   nie rosną przez całą partię, a stare odwołanie do obiektu z zajętego slotu daje -1 (wcześniej zlecenia
   transportu zajmowały martwe sloty od razu i bez generacji - tragarz mógł "przejąć" cudze zlecenie)
 - Mgła wojny dla AI: każda frakcja ma własną mapę odkrytego terenu; AI zna tylko odkryte surowce, góry i budynki
   gracza, wysyła zwiadowcę, a wież "na ślepo" stawia najwyżej kilka (dalej czeka na zwiad); zapis zachowuje
   wiedzę AI (`fogExploredAi`). `SETTLERS_AIFOG=0` - AI bez mgły (porównania)
 - AI: pamięć ekonomii (budynki frakcji według typu liczone raz na krok myślenia zamiast przeglądania wszystkich
   budynków w każdym zapytaniu), deterministyczne szukanie miejsca (pierścienie od środka zamiast 120 losowych
   prób - zwartsza osada, krótsze drogi, ten sam wynik za każdym razem)
 - `SETTLERS_SEED=<n>` - stała mapa (ziarno wypisywane w logu); testy `slotReuseTest`, `aiFogTest`; log autoplay:
   zwiad (odkryta część mapy, znane budynki wroga) i sloty (rozmiar wektora / żywe obiekty)

Nowe w silniku:
 - Renderer podzielony na pliki przebiegów: `render()` to lista kroków (cienie, G-Buffer, oświetlenie deferred,
   kopia sceny, przezroczyste, nakładka), klasa `RendererImpl` w prywatnym `renderer_impl.h`, metody w
   `renderer_shadow_pass/gbuffer_pass/deferred_pass/scene_copy/overlay_pass/textures/fog_of_war.cpp`
   (renderer_core.cpp: 3970 -> 830 linii); usunięty nieużywany `RenderOrchestrator`
 - `render/push_constants.h`: jeden układ push constants materiału (`MaterialPushConstants`, `makeMaterialPush`)
   i cieni zamiast trzech kopii; `static_assert` pilnuje rozmiaru zgodnego z shaderami
 - `RenderPacket`: dane terenu (warstwy tekstur, mapa wysokości) we wspólnym `TerrainSurface` zamiast ~300 B
   w każdej paczce; indeksy tekstur terenu liczone raz na teren, a nie dla każdej paczki
 - Siatki statyczne w pamięci karty: `loadMesh` tworzy bufory DEVICE_LOCAL, dane idą przez bufor pośredni,
   a `MeshManager::flushUploads` (Engine woła przed renderem) wysyła wszystkie kopie klatki jednym zgłoszeniem;
   `updateMesh` (siatki zmieniane co klatkę) zostaje w pamięci hosta
 - Cienie: przy wyłączonych cieniach renderer nie zbiera listy cieni ani nie liczy kaskad; lista cieni to
   odwołania zamiast kopii paczek; tańszy test "paczka w kaskadzie" (środek + rozmiar zamiast 8 narożników)
   - nagrywanie cieni 0,28 -> 0,18 ms
 - Cząsteczki liczone na puli wątków silnika (`Engine::getJobSystem`, parametr `ParticleSystem::initialize`)
   zamiast tworzenia wątków `std::async` co klatkę
 - Dźwięk w czasie rzeczywistym: wątek audio nie czeka na muteks i nie alokuje - polecenia z gry przez kolejkę
   bez blokad, muzykę OGG dekoduje osobny wątek do bufora pierścieniowego (brak trzasków przy zacięciach gry)
 - Mniej zmian stanu przy rysowaniu: `DrawBindCache` (packet_draw.h) pamięta zbindowany potok, descriptor sety
   i bufory i pomija powtórzenia; paczki G-Buffera sortowane po potoku, pierścieniu odległości i siatce
   (front-to-back, teren na końcu), paczki cieni - raz na klatkę po potoku i siatce. Przy ~1000 paczkach
   ~3500 bindowań mniej na klatkę, nagrywanie cieni 0,41 -> 0,28 ms
 - Wydajność i wycieki: `MeshManager::removeMesh/removeMeshesWithPrefix/meshCount` (bufory zwalniane bezpiecznie
   przez retire), `Terrain::releaseMeshes`; obrazki w GUI (`GuiMgr::createImage/updateImage/addOverlayImage`,
   kopia na klatkę w locie, przesył w preRender) - np. minimapa jako jedna tekstura zamiast 4096 prostokątów
 - Porządek w shaderach: jedno miejsce na każdą rzecz - `shared/globals.hlsl` (UBO, tekstury bindless, mapa cieni;
   wcześniej 12 kopii cbuffer), `shared/surface.hlsl` (`SurfaceData`, `perturbNormal` - wcześniej 4 kopie mapowania
   normalnych), `shared/gbuffer_output.hlsl` (`packGBuffer`), `shared/surface_lighting.hlsl` (`shadeSurface`,
   `applyAtmosphere` - wcześniej 4 kopie oświetlenia); teren zapisuje G-Buffer (`MaterialCompiler::writesGBuffer`,
   `RenderPacket::gbufferMaterialPass`) - światło, cienie, mgłę i mgłę wojny liczy dla niego deferred; materiał
   domyślny przezroczysty i roślinność dostały cienie (wspólna funkcja); deferred czyta mgłę wojny z tablicy
   bindless (bez osobnego wiązania); formaty G-Buffera w `render_types.h` (`gbufferAttachmentFormat`)
 - Mgła wojny (fog of war): `Renderer::setFogOfWar(enabled, origin, size, explored)` + `updateFogOfWar(dane)` -
   tekstura widoczności 256x256 (0 nieodkryte, 128 odkryte, 255 widoczne), osobna kopia na każdą klatkę w locie
   (przesył na początku klatki, bez czekania na GPU); przyciemnianie w deferred (budynki, roślinność), w shaderze
   terenu i oceanu (przez tablicę bindless, indeks w UBO) - wspólna funkcja `shared/fog_of_war.hlsl`;
   poza obszarem mapy widoczność = 0 (fix: odkryte miejsca powtarzały się na oceanie za krawędzią mapy)
 - Wydajność: warstwy walidacji Vulkana tylko w buildzie Debug albo z `ENGINE_VALIDATION=1` - w grze sprawdzały
   każde polecenie na CPU i zajmowały ~90% klatki (duża osada Osadników: 20 ms -> 1,9 ms na klatkę, GPU wcześniej
   czekało na CPU); profiler klatki `ENGINE_PROFILE=1` (`core/profiler.h`: `PROFILE_SCOPE`, `Profiler::lap/count`)
   z punktami pomiaru w pętli silnika i rendererze
 - Paczka gry do przekazania (Linux): `tools/build_release.sh` buduje w kontenerze Ubuntu 25.04 (glibc 2.38+),
   opcja CMake `ENGINE3D_PORTABLE` (statyczne libstdc++/libgcc), `ENGINE3D_OUTPUT_DIR` (katalog wyjścia),
   RUNPATH `$ORIGIN` dla wszystkich binarek (libengine3d.so obok binarki); SDL3_ttf i SDL3_image jako wymagane
   zależności - obrazy (mapy wysokości terenu, tekstury glTF przez `TinyGLTF::SetImageLoader`) wczytuje SDL3_image
   zamiast systemowego `stb_image.h`; usunięte nieużywane SDL3_sound;
   usunięte nieużywane bezwzględne ścieżki shaderów z definicji kompilacji; puste `add_dependencies` w 01/02
   (błąd w CMake z Ubuntu)
 - Cienie terenu teselowanego (fix "plam cieni znikąd" w 08_game): teren rysuje się do mapy cieni tym samym
   shaderem co na ekranie (`terrain_shadow`: teselacja + wysokość z mapy, wspólna funkcja
   `shared/terrain_height.hlsl`), więc cień powstaje z widocznej geometrii - wcześniej rzucała go siatka CPU 17x17
   (wierzchołek co 2 teksele), która w dolinach leżała nad terenem; mapa wysokości na GPU 16-bit z zaokrągleniem
   (było 8-bit z obcięciem), próbkowanie w środku teksela i zawsze mip 0; odrzucanie obiektów spoza obszaru kaskady
 - Cienie słońca: słońce pod horyzontem nie rzuca cieni (mapa cieni nie jest renderowana), przy horyzoncie cienie
   zanikają łagodnie; w trybie bez oświetlenia siła cienia zależy od siły słońca (w nocy brak cieni);
   `depthClamp` tylko w potokach kaskad słońca (osobne potoki `shadowSunPipeline_`) - obiekty przed bliską płaszczyzną
   kaskady nie znikają z mapy; światła lokalne (rzut perspektywiczny) bez depthClamp, bo wyłącza on obcinanie
   geometrii za "okiem" światła (cienie światła punktowego w 07 znikały, gdy światło zjeżdżało poniżej słupa)
 - 08_game: `GAME08_NOLIGHT=1`, `GAME08_NOFOG=1` - bez oświetlenia / mgły (podgląd samych cieni)
 - Teren rzuca cienie także spoza kadru: węzły pominięte przy rysowaniu (za kamerą), ale bliżej niż
   `Terrain::setShadowCasterDistance` (domyślnie 2000), trafiają do mapy cieni jako `RenderPacket::shadowOnly` -
   wcześniej wzgórze za kamerą nie rzucało cienia, a cień pojawiał się/znikał przy obrocie kamery
 - Automatyczne dopasowanie kaskad cieni słońca do widocznej geometrii: renderer wyznacza zakres głębokości,
   w którym w kadrze są obiekty (granice siatek `GpuMesh`/`RenderPacket::boundsMin/Max`, węzły terenu), kaskady
   zaczynają się przy najbliższej widocznej geometrii, a zasięg (`configureDirectionalShadow(halfSize)`) liczony jest
   od niej - przy oddaleniu kamery cienie nie znikają i są ostrzejsze (gry ustawiające `startDistance` > 0 bez zmian)
 - 08_game: `GAME08_CAMY=<wysokość>` - kamera wyżej nad terenem (test cieni)
 - Cienie słońca: płynny ruch razem ze słońcem (bez skokowej kwantyzacji kierunku), wygładzony w czasie zakres
   kaskad (automatyczne dopasowanie i zasięg w 10_settlers), łagodne wygaszanie w ostatnich 15% zasięgu
 - Skydome: siła słońca zależna od jego wysokości (pełna od ~18°, słabnie do horyzontu), barwa z pory dnia
   znormalizowana - wcześniej siła spadała 7x między 16:00 a 17:00 i cienie gasły długo przed zachodem
 - 08_game: `GAME08_MAP=<mapa>` i `GAME08_HOUR=<godzina>` - start od razu w grze (testy, zrzuty ekranu)
 - `Material::depthPrepass` — półprzezroczyste obiekty bez widocznego wnętrza (podglądy budowy, hologramy):
   `TransparentDepthPrepass` zapisuje najpierw samą głębokość obiektu (część 1 klatki, gdy depth jest zapisywalny),
   potem TransparentPass rysuje tylko najbliższą powierzchnię; wspólne rysowanie paczek `render/packet_draw.h`
   (OpaquePass/TransparentPass/prepass); obejście awarii sterownika NVIDIA przy `colorWriteMask = 0` (mieszanie ZERO/ONE)
 - `feature/gui/gui_toolbar.h` — `GuiToolbar` (pasek z grupami ikon, skrótami, stanem enabled/active) i `GuiCard`
   (karta informacji: tytuł, opis, żetony kosztu, ostrzeżenie); `feature/gui/gui_pixel_icon.h` — ikony pixel-art z tekstu
   z domyślną paletą; demo w `05_gui_demo`
 - `GuiMgr::addOverlayLine/addOverlayBar/addOverlayText/addOverlayTextCentered`, `setTextMeasureFn`/`measureText`
 - `core/game_settings.h` — `GameSettings`: ustawienia gracza (dźwięk, okno, VSync, synchronizacja, FPS, cienie),
   JSON load/save, stosowanie w silniku i audio, lista rozdzielczości (przeniesione z 10_settlers)
 - `core/noise.h` — `ValueNoise` (value noise + fbm), `core/math.h` — `distanceXZ`, `smoothstep`, `rotateY`, `angleLerp`
 - `camera/camera_picking.h` — `screenPointToRay`, `worldToScreen`, `rayPlaneY`, `raySphere`
 - `camera/rts_camera_controller.h` — kamera strategiczna (pan/zoom/obrót/nachylenie z wygładzaniem, granice, wysokość terenu)
 - `CameraComponent::aspectRatio` / `autoAspect` — proporcje rzutowania zgodne z oknem (wcześniej na sztywno 4:3)
 - `Terrain::raycast`, `getNormal`, `containsXZ`, `setHeightmap` (heightmapa z pamięci)
 - `feature/ai/nav_grid.h` — siatka nawigacyjna z A* (8 kierunków, przeszkody zliczane referencyjnie, wygładzanie ścieżki)
 - `core/mesh_builder.h` — budowanie siatek low-poly z prymitywów z kolorami w wierzchołkach
 - `GuiMgr::addOverlayRect/addOverlayFrame` (HUD), `isPointerOverGui`, `GuiWindow::setPosition/setSize`
 - `feature/audio/audio_system.h` — dźwięk: mikser SDL3, OGG przez stb_vorbis, dźwięk 3D, muzyka strumieniowana z przenikaniem
 - `InputSnapshot::mouseWheelF` — precyzyjne kółko myszy/touchpad (wcześniej ułamki ginęły przy rzutowaniu na int)
 - Osadnicy: optymalizacje z przeglądu - symulacja i prezentacja rozdzielone (`World::simulate` w krokach
   <= 0,05 s, najwyżej 12 na klatkę + `World::present` raz na klatkę; koniec gubienia czasu przy zacięciach),
   pamięć odległości po drogach (`networkFrom`), mapa właścicieli terenu i kubełki jednostek, przyrostowa mgła
   wojny, minimapa jako tekstura; naprawiony wyciek siatek (drogi, teren i granice starego świata zostawały
   w VRAM przy każdej budowie/rozbiórce drogi i każdym wczytaniu); testy `spatialGridTest` i liczby siatek;
   duża osada x24: 2,3 -> 1,7 ms na klatkę, 480 jednostek x24: 3,8 -> 1,5 ms
 - Osadnicy: mgła wojny i zwiad (`world_fog.cpp`) - siatka widoczności gracza 256x256 (4 x 4 j.), zasięg wzroku
   jednostek (łucznik najdalej) i budynków (zamek, wieże - dalej niż terytorium); jednostki wroga widać tylko
   w zasięgu wzroku, budynki/flagi/drogi/granice wroga - na odkrytym terenie; bez zaznaczania niewidocznego wroga,
   bez pasków zdrowia we mgle; minimapa przyciemniona; odkryty teren w zapisie gry (RLE); wyłączona w pokazie AI
   i autoplay, `SETTLERS_NOFOG=1`; AI mgły nie używa; test `fogOfWarTest`
 - Osadnicy: wolna gra po zwycięstwie - przycisk "Graj dalej" w oknie końca gry (po porażce: "Oglądaj mapę"),
   symulacja i budowa działają dalej, "Wolna gra" w górnym pasku, stan zapisywany w pliku zapisu; test `freePlayTest`
 - Osadnicy: zapis i wczytanie gry (F5 / F8, przyciski w menu głównym i pauzie, `save/settlers_save.json`) -
   `world_save.cpp`: ziarno mapy + pełne listy budynków, jednostek, flag, dróg i zleceń (z martwymi pozycjami -
   indeksy odwołań się zgadzają), stan frakcji, zmiany w surowcach (ścięte drzewa, sadzonki), stan generatora
   losowego; jedna lista pól na strukturę dla zapisu i odczytu (`fields(Archive&, T&)`); `World::create` podzielone
   na `createLand` / `createStartingBases` / `finishCreate`; zapis przez plik tymczasowy; test `saveLoadTest`
   (zapis -> wczytanie -> zapis daje identyczny stan); `SETTLERS_SAVEAT`, `SETTLERS_LOAD` + `SETTLERS_OPEN=load`
 - Osadnicy: wydajność symulacji - rozpychanie jednostek przez siatkę przestrzenną zamiast porównywania każdej
   z każdą i najwyżej 20 razy na sekundę czasu gry (500 jednostek przy x24: 11,8 ms -> 3,8 ms na klatkę);
   sekcje świata w profilerze; `SETTLERS_NOVSYNC`, `SETTLERS_SLOWAT`; FPS w logu autoplay
 - Osadnicy: limit ludności 250 na stronę (był ukryty limit 120 - domy ponad niego nic nie dawały, gra o tym nie
   mówiła); stała `kMaxPopulation`, "(maks.)" w górnym pasku, komunikat przy stawianiu Domu przy maksimum, AI nie
   stawia wtedy domów; `SETTLERS_STRESS=<n>` (n osadników więcej na stronę) i FPS w logu autoplay - pomiar wydajności
 - Osadnicy: nowe AI - planista potrzeb zamiast sztywnej listy budowy: czyta statystyki i ostrzeżenia (dostawy
   czekające na towar, zapasy, przestoje, zaległości na flagach, brak ludzi) i buduje to, czego brakuje; proporcje
   warsztatów z tabeli `kAiRatios` (1 tartak na 4 drwali, 1 leśniczy na 3 drwali, 1 młyn na 3 farmy, piekarnia /
   młyn, huta / kopalnia rudy, kuźnia / huta); burzy wyczerpanych kamieniarzy i drwali bez drzew, place bez drogi;
   drwal przy lesie, kamieniarz przy skałach, leśniczy przy drwalu; wieże w stronę brakującego lasu / skał / gór,
   gdy na terytorium brakuje miejsca; rezerwa materiałów na tartak / źródło kamienia / magazyn; Dom ponad limit
   budów przy limicie ludności; AI ustawia sobie limity zapasu desek i broni; log decyzji `[ai]` (autoplay,
   `SETTLERS_AILOG=1`), log autoplay: place budowy i wydajność warsztatów (towary/min); test `aiPlannerTest`
 - Osadnicy: balans pod proporcje AI (zmierzony): drwal wolniejszy (rąbanie 20 s), tartak 2 kłody → 4 deski
   w 2 s (`ProductionDef::outputCount`), farma wolniejsza (30 s); limity zapasu żywności (chleb/ryby/mięso po 40);
   dostawy opłacane tylko z magazynów/flag osiągalnych drogami (wcześniej plac bez drogi blokował się na zawsze);
   limit tragarzy w trybie Auto 80; prędkość gry x24
 - Osadnicy: las się nie kończy — AI stawia Leśniczego wcześnie (zaraz po drugim drwalu) i zawsze przy drwalu
   (sadzi w promieniu 60, drwal wycina w 170), a gdy drwalowi zostaje ≤10 drzew bez leśniczego obok - pilnie;
   gracz dostaje ostrzeżenie już przy 10 drzewach z podpowiedzią "postaw obok Leśniczego"; log autoplay
   `drzewa przy drwalach`
 - Osadnicy: rekrutacja automatyczna w koszarach — przełącznik "Auto-rekrutacja" i udział mieczników (−/+ co 10%,
   reszta łucznicy); kolejka (do 2) uzupełnia się sama wg proporcji, przy braku kosztu jednego typu szkoli drugi;
   naprawione okno koszar zasłaniane przez okno akcji (okna przy lewej krawędzi układane co klatkę jedno nad drugim,
   nad paskiem budowy - `layoutSideWindows`); `SETTLERS_SELECT=barracks`; test `autoRecruitTest`
 - Osadnicy: uczciwe AI — bez dochodu biernego (wcześniej dostawało deski, kamień i broń "z powietrza", więc miało
   wojsko bez kuźni); ta sama ekonomia co gracz, poziom trudności = zapasy startowe (wróg bez broni na start, bogaty
   start na Trudnym), gotowe budynki wroga na starcie i tempo fal; AI buduje łańcuch broni wcześniej (kopalnie węgla
   i rudy, huta, kuźnia), dobudowuje producenta brakującego materiału (kamieniarz/kopalnia kamienia, tartak/drwal) i
   żywność, gdy kopalnie głodują; log autoplay `budynki` (budynki każdej strony i zapasy)
 - Osadnicy: koniec zapychania magazynów — dostawy (budowy, koszary, wejścia warsztatów) opłacane także towarem
   leżącym na flagach (`TransportOrder::sourceFlag`, rezerwacja w `Flag::reserved`), więc deski z tartaku trafiają na
   budowę przy pełnych magazynach; limity zapasu per towar (`FactionState::stockLimit`, przyciski −/+ w oknie
   Gospodarka, domyślnie dla surowców i półproduktów) - powyżej limitu tragarze nie wnoszą towaru do magazynu;
   "stać nas" liczone z magazynów i wolnych towarów na flagach (`World::spendable`, także górny pasek); znacznik nad
   warsztatem podaje przyczynę (`flagBlockReason`: magazyny pełne / limit zapasu / za mało tragarzy), tryb Auto
   tragarzy liczy tylko towary, które da się zanieść; AI stawia koszary, gdy je pominęło (brak miejsca) i ich nie
   ma - wcześniej strona AI potrafiła całą grę nie mieć wojska; test `storageJamTest`
 - Osadnicy: załogi i zdobywanie wież — wieża strzela tylko z załogą (do 3 żołnierzy, w środku leczą się);
   wolni żołnierze sami obsadzają puste wieże, PPM na własnej wieży = obsadzenie, przycisk "Wyprowadź załogę";
   PPM na wrogiej wieży = szturm: obrońcy wychodzą walczyć, a żołnierz, który wejdzie do pustej wieży, przejmuje ją
   razem z terenem (drogi i flaga wieży zmieniają właściciela, cywilne budynki wroga na przejętym terenie płoną);
   AI obsadza swoje wieże, a fala ataku, której celem jest wieża, zdobywa ją zamiast burzyć;
   test `towerAssaultTest`, log autoplay `wojsko` (broń, koszary, kolejka, wieże i załogi)
 - Osadnicy: łańcuchy produkcji - 12 towarów (`CarryType`: kłody, kamień, deski, zboże, mąka, chleb, ryby, mięso,
   węgiel, ruda, żelazo, broń) i `Resources` jako tablica z pseudo-towarem "dowolna żywność" w kosztach; nowe budynki:
   Tartak, Młyn, Piekarnia, Rybak (nad wodą), Myśliwy, Kopalnia węgla, Kopalnia rudy, Huta, Kuźnia; tabela
   `productionDef` (zachowanie pracownika, wyjście, wejścia) zamiast warunków na typ budynku; warsztaty zamawiają
   wejścia z magazynów (dostawy tragarzy), kopalnie zjadają żywność, żołnierze wymagają broni; budowa i naprawy
   w deskach; pasek budowy w 6 grupach (`GuiToolbar::Style::areaLeft/areaRight`), okno gospodarki z 12 towarami,
   znacznik "brak dostaw"; AI buduje pełne łańcuchy; test `productionChainTest`
 - Osadnicy: dolny pasek budowy zamiast okna (`app_buildbar.cpp`) — ikony pixel-art w grupach Mieszkańcy/Surowce/
   Logistyka/Wojsko, karta informacji z opisem i kosztem (brakujące surowce na czerwono), klawisze skrótu na ikonach;
   panel zaznaczenia nad paskiem, okna akcji przy lewej krawędzi
 - Osadnicy: drogi, flagi i tragarze (`world_roads.cpp`) — towary z warsztatów czekają na fladze (max 8, pełna flaga
   wstrzymuje produkcję); wspólna pula tragarzy (liczba ustawiana w oknie Gospodarka (I): −/+/Auto) — wolny tragarz
   niesie towar całą trasą po drogach do najbliższego magazynu z miejscem, a materiały z magazynu na place budowy
   i koszt szkolenia do koszar (budowa/szkolenie postępują w miarę dostaw); po drogach chodzi się 1,5x szybciej;
   surowce są dostępne dopiero w magazynie (zamek/Magazyn po 200); nowy budynek Magazyn (9); budowa dróg klawiszem T
   z podglądem trasy, flagi na skrzyżowaniach, budynek postawiony przy drodze łączy się z nią; przycisk
   "Połącz drogą"; AI buduje drogi i magazyny; testy transportu, dostaw i budowy drogi myszą w SETTLERS_UITEST
 - Osadnicy: przejmowanie terenu — gdy zasięgi zamków/wież się nakładają, punkt należy do budynku, w którego zasięgu
   leży najgłębiej (`World::territoryOwnerAt`); wspólna granica z dwukolorowymi słupkami, budynki na przejętym terenie płoną
 - Osadnicy: teren jako wyspa (brzegi schodzą do morza), masywy górskie z łagodnymi zboczami (dostępne do chodzenia
   i budowy) i ośnieżonymi, niedostępnymi szczytami; nowe budynki: Kopalnia (kamień z wnętrza góry, tylko w górach)
   i Leśniczy (sadzi drzewa, które po 2 min drwal może ściąć); panel budowy 1-8; tryb SETTLERS_SHOWCASE=1
 - Mapy cieni: 5 warstw zamiast 64 (ok. 80 MB zamiast ok. 1 GB VRAM) - kaskady tylko dla słońca (pierwsze światło
   kierunkowe), światła lokalne w atlasie 2x2 (1024^2 każde, do 4 najbliższych kamerze świateł, których zasięg
   sięga obszaru cieni); przy cieniu światła lokalnego rysowane są tylko obiekty w jego zasięgu
 - Cienie: bufor pozycji świata w G-Bufferze w 32-bit float (half float dawał krok 0,25 j. przy współrzędnych ~300
   i regularne paski "shadow acne"); normal offset i bias skalowane rozmiarem teksela kaskady; podział kaskad
   "practical split" + `configureDirectionalShadow(halfSize, startDistance, splitLambda)`; zmiana wspólnych plików
   shaderów (`shared/*.hlsl`, `*_common.hlsl`) przebudowuje teraz zależne shadery
 - `Engine::mouseDown/mousePressed/mouseReleased`, obsługa środkowego przycisku myszy, `Engine::measureText`

## 0.6.0

Implementacja Volumetrycznej Mgły (Froxel-based)

assets/shaders/fog/fog_volume.hlsl — Compute shader (160×90×64 froxli):
Każda grupa wątków (1,1,64) przetwarza jeden tile ekranu we wszystkich 64 wycinkach głębi
Rekonstrukcja pozycji świata z invViewProj  
Height-based density z wykładniczym zanikaniem + proceduralny noise 3D (sin)
Integracja wzdłuż osi Z (near→far) przez groupshared memory: gromadzi rozproszone światło i transmisję
Wynik: 3D tekstura R16G16B16A16_SFLOAT (RGB = światło rozproszone, A = transmisja)
assets/shaders/fog/fog_composite.hlsl — Fullscreen triangle:
Czyta depth z bindless (ocean_scene_depth)
Próbkuje volume jako Texture3D z set=1
Output: float4(światło_rozproszone, 1-transmisja) → blend ONE/ONE_MINUS_SRC_ALPHA
engine/feature/fog/volumetric_fog_renderer.h/.cpp — IRenderFeature:
Tworzy 3D image (storage + sampled), image view (3D), sampler (linear, clamp)
Compute pipeline: set=0 → storage image, push constants (124 byte: invViewProj, cameraPos, fogColor, lightDir, params)
Fullscreen pipeline: set=0 (bindless renderer) + set=1 (combined fog volume), push constant (depth tex index)
W render(): przejście volume→GENERAL → dispatch compute → barrier GENERAL→SHADER_READ → fullscreen draw

## 0.5.0

 - system oparty na ECS (Entity-Component-System)
 - Nowy  JobSystem  (job_system.h
  Prosta, lekka pula wątków. Przy starcie tworzy  N-1  wątków roboczych (N = liczba rdzeni logicznych CPU), które czekają na zadania w kolejce. Posiada dwie kluczowe metody:
  •  submit(fn)  – zwraca  std::future<> , wątek roboczy wykonuje zadanie asynchronicznie
  •  parallelFor(count, fn)  – automatycznie dzieli zakres na chunki i rozdaje je wątkom, blokując wywołującego aż do zakończenia 
 2.  RenderExtractionSystem  – równoległe zbieranie  RenderPacket  (render_extraction_system.cpp)   To jest największy potencjalny zysk przy 200+ encjach drzew i trawy. Teraz:
  • Faza 1 (single-thread): rozwiązanie materiałów (modyfikuje stan komponentu)
  • Faza 2 (multi-thread):  collectRenderPackets()  +  resolvePacketAssetHandles()  na każdym wątku we własnym lokalnym buforze  std::vector<RenderPacket>  → zero rywalizacji o mutex      
  • Faza 3 (single-thread): scalenie buforów lokalnych do wektora sceny przez  std::move 
 
 3.  RenderFramePrepSystem  – równoległe obliczanie odległości do kamery (render_frame_prep_system.cpp)
  
  Obliczanie  distanceToCamera  dla każdej z 200+ paczek podzielone na chunki i wykonywane równolegle. Brak współdzielenia danych → brak muteksów.
  
 4. MD2 + GLTF animacje – równoległe obliczanie kości i interpolacji (engine.cpp)
  
  Każda instancja goblina MD2 (interpolacja wierzchołków CPU) i każda instancja GLTF BrainStem (ewaluacja animacji + upload macierzy kości) teraz startuje jako osobne zadanie na  JobSystem
  . Wyniki zbierane przez  std::future::get()  a upload do GPU ( updateMesh ) wykonywany jest po zebraniu wyników na głównym wątku.

## 0.4.0

system obiektów oparty na ECS (Entity-Component-System) z domieszką Data-Oriented Design
Shadow mapping — mapa cieni 2048×2048 (depth-only pass przed głównym renderingiem), PCF 3×3 dla miękkich cieni

## 0.3.2

Dynamiczne światło — Physically Based Rendering (PBR) oraz Deferred Shading (z użyciem G-Buffera)
Przykład 07_shadows — scena z podłogą + budynkami, światło krążące wokół sceny, włączone cienie, sterowanie WASD + mysz

Flow renderowania

1. G-Buffer pass      → 4 tekstury RGBA16F + depth
2. Bariera            → G-Buffer write → read
3. Swapchain render:
   a. Skybox/features → swapchain color + depth (LOAD depth z G-Buffer)
   b. Deferred pass   → fullscreen triangle, czyta G-Buffer, liczy PBR
   c. Transparent     → forward rendering
   d. Overlay         → text/GUI
4. Present
   G-Buffer (4 tekstury RGBA16F)
   RT	Zawartość
   0	baseColor.rgb + metallic
   1	worldNormal (packed) + roughness
   2	ao + emissiveStrength + pad
   3	worldPos.xyz

## 0.3.1

Dodane funkcje

1. Timeline Semaphores (Vulkan 1.3)
   - Włączona obsługa timelineSemaphore w vulkan_context.cpp:228 (VkPhysicalDeviceVulkan12Features)
   - Tryb Timeline zastępuje binarne semafory + fence'y timeline'owymi semaforami (renderer_core.cpp):
   - renderTimelineSemaphores_[2] – semafory timeline do synchronizacji CPU-GPU (vkWaitSemaphores zamiast vkWaitForFences)
   - presentReadySemaphores_[2] – binarne semafory do prezentacji (bo vkQueuePresentKHR wymaga binarnych)
   - VkTimelineSemaphoreSubmitInfo użyte w vkQueueSubmit do sygnalizowania wartości timeline
2. Async Compute Queue
   - vulkan_context.h/cpp – wykrywanie osobnej kolejki compute (jeśli GPU ją wspiera)
   - computeQueue_, computeCommandPool_, computeQueueFamily_ dostępne przez VulkanContext
3. Kontrola synchronizacji (tryby)

engine->setSynchronizationMode(SynchronizationMode::Timeline);  // Timeline semaphores
engine->setSynchronizationMode(SynchronizationMode::Standard);  // Binary semaphores + fences (domyślnie)
engine->setSynchronizationMode(SynchronizationMode::Off);       // Brak fence'ów, maks. wydajność
engine->setPresentMode(PresentMode::Immediate);  // V-Sync OFF (tearing)
engine->setPresentMode(PresentMode::Mailbox);    // V-Sync OFF (bez tearingu)
engine->setPresentMode(PresentMode::Fifo);       // V-Sync ON (domyślnie)

## 0.3.0

Bindless Rendering, Wszystkie zasoby (tekstury, bufory) są dostępne w jednym, ogromnym "tablicowym" deskryptorze. W shaderze po prostu pobierasz indeks materiału.

## 0.2.0

dodane , skydome, sprite, parciple

## 0.1.0

dodane terenu3d, modeli 3ds, md2, gltf

## 0.0.1

namiasta silnika, obsługa fontów, skybox, grid
