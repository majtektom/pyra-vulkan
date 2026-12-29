# Niebo: atmosfera, chmury, gwiazdy i skybox

Pliki: `engine/object/skydome_renderer.*`, `sky_atmosphere.*`, `cloud_noise.*`, `skybox_renderer.*`,
`engine/feature/space/space_sky.*`, `engine/shaders/shared/sky/`.

## W skrócie

Kolor nieba nie jest namalowany, tylko policzony: światło słońca rozprasza się na cząsteczkach powietrza. Z tego jednego modelu wynikają błękit w południe, czerwony zachód, barwa
światła na ziemi i odbicia w metalu. Sama gra podaje tylko godzinę i pogodę.

## Dlaczego niebo jest niebieskie: model

Promień z kamery przechodzi przez atmosferę. W każdym punkcie drogi część światła słonecznego skręca w stronę oka:

```
kolor = Σ (po krokach) światło słońca w punkcie * rozproszenie * przepuszczalność(punkt → oko) * krok
przepuszczalność = exp(-gęstość powietrza zebrana po drodze)
```

* **Rayleigh** (cząsteczki gazu) rozprasza niebieskie światło ok. 6 razy mocniej niż czerwone. Stąd błękit z boku i czerwień, gdy słońce świeci przez grubą warstwę powietrza.
* **Mie** (pył, para) rozprasza wszystkie barwy podobnie i głównie do przodu. Stąd jasna poświata wokół tarczy.

Dokładnie trzeba by w każdym punkcie policzyć drugą sumę - drogę do słońca. Zastępuje ją **funkcja Chapmana**: gotowy wzór na ilość powietrza wzdłuż ukośnej drogi w atmosferze
wykładniczej. Zostaje jedna pętla do 24 kroków, a i ona liczy się tylko w tablicy 256 x 128 raz na klatkę.

---

## Skydome — niebo z chmurami

Dynamiczne niebo z chmurami, słońcem i cyklem dnia.

```cpp
auto skydome = std::make_shared<SkydomeRenderer>();
SkydomeConfig cfg;
cfg.enabled = true;
cfg.timeOfDay = 10.0f;          // godzina 0..24
cfg.cloudCoverage = 0.4f;
cfg.cloudSpeed0 = 0.3f;
cfg.cloudSpeed1 = 0.15f;
cfg.cloudScale0 = 1200.0f;
cfg.cloudScale1 = 800.0f;
cfg.sunElevation = 50.0f;
cfg.enableSunLight = true;      // skydome dostarcza kierunek/kolor słońca

skydome->configure(cfg, shaderPath("skydome"), "skydome");
skydome->setEnabled(true);
engine.getRenderer()->addFeature(skydome);

// co klatkę:
skydome->setTime(czasGry);
```

**Koszt na GPU.** Kolor nieba (rozpraszanie w atmosferze, 24 kroki wzdłuż promienia) zależy tylko od kierunku
patrzenia względem słońca, więc `preRender` liczy go raz na klatkę compute do małej tablicy 256 x 128
(`mainSkyLut` w `skydome.slang`, sky-view LUT) - piksel nieba tylko ją odczytuje (`skyColor`). Obraz trafia do tablicy
bindless przez `Renderer::bindFeatureImage`. `ENGINE_SKY_LUT=0` - liczenie wprost (porównania). Najdroższe są chmury
(do trzech przekrojów cumulusów + próbka w stronę słońca do cienia własnego), więc ich szum jest czytany z dwóch gotowych
tekstur (`object/cloud_noise.*`), a nie liczony w pikselu. Gwiazdy i plamy burzy liczą się tylko w nocy / w burzy. Uwaga przy pomiarach: niebo i oświetlenie deferred wykonują się na karcie
częściowo równolegle - czas jednego przebiegu w `[profil GPU]` zawiera kawałek drugiego.

Mimo nazwy nie ma geometrii kopuły: niebo to jeden trójkąt na cały ekran, a kierunek patrzenia liczy się
dla każdego piksela z macierzy kamery (dawna kopuła była siatką nad kwadratem i w narożnikach nie schodziła
pod horyzont - prześwitywało czarne tło). Pod horyzontem widać przygaszony dalszy ciąg zamglonego horyzontu.

Kolor nieba nie pochodzi z tabeli pór dnia, tylko z **fizyki rozpraszania światła w atmosferze** - tego
samego rachunku, którym 13_space rysuje atmosferę planet (`shared/sky/atmosphere_scatter.slang`). Kamera stoi
na planecie otoczonej powietrzem, a kolor piksela to światło słońca rozproszone po drodze: Rayleigh daje
błękit (niebieski rozprasza się ok. 6x silniej niż czerwony), Mie - jasną poświatę wokół słońca. Świt,
czerwony zachód i ciemnienie po zmierzchu wynikają same z położenia słońca. Gdy niebo ciemnieje,
prześwitują przez nie gwiazdy i droga mleczna z nieba kosmosu (`shared/sky/night_sky.slang`).

**Chmury** leżą na warstwach na stałej wysokości nad poziomem 0 (`cloudHeight`) - kamera może się do nich
zbliżyć, wlecieć między nie albo wznieść ponad nie. Niebo jest tłem sceny, więc chmury między kamerą a
terenem (widziane z góry, przed szczytem wysokiej góry) dorysowuje drugi przebieg `SkydomeClouds`
(dodawany automatycznie przez `SkydomeRenderer`, po scenie): czyta głębokość sceny i rysuje tylko chmury
bliższe niż obiekt. Warstwa jest wycinkiem kuli o mocnej krzywiźnie (promień
ok. 60x wysokości chmur - mocniej niż na prawdziwej planecie, ale prawie płasko): nad głową chmury są duże, ku
horyzontowi maleją i schodzą w dół jak kopuła nieba. Promień patrzenia przecina warstwę, a szum mówi, ile
w tym miejscu chmury:

* cumulusy (`cloudHeight`, domyślnie 1500 jednostek; wielkość `cloudScale0`: 1200 - dużo drobnych, 3000-5000 - kilka dużych) - mają grubość: trzy przekroje (spód, środek, mniejszy
  i jaśniejszy wierzch) składane od kamery w górę, więc przy horyzoncie widać pionową budowę kłębu; kształt z szumu fbm ze zniekształconą dziedziną
  (`cumulusWarp`), kłęby z szumu komórkowego; cień własny z gęstości sprawdzonej w stronę słońca,
  srebrzysty brzeg pod słońce, ciemny spód grubych chmur,
* cirrusy (2,2x wyżej, `cirrus` 0..1) - smugi rozciągnięte wzdłuż wiatru; o zmierzchu świecą najdłużej,
* burza (`storminess` 0..1, domyślnie -1 = sama rośnie z zachmurzeniem od ok. 0,6) - gęstsze chmury, ciemne
  płaty spodu i błyskawice; przyciemnia też słońce i otoczenie (`getStorminess()`).

Kolor słońca na chmurach liczony jest na ich wysokości - o zachodzie chmury świecą pomarańczowo, gdy przy
ziemi jest już szaro.

Parametry powietrza: `SkyAtmosphere` (`object/sky_atmosphere.h`, domyślnie jak na Modrej z 13_space),
`skydome->setAtmosphere(...)`, jasność gwiazd `setStarBrightness(gwiazdy, drogaMleczna)`.

Oświetlenie sceny liczy ten sam model na CPU (`skySunTransmittance`, `skyRadiance`), więc pasuje do
narysowanego nieba: `getSunDirection()`, `getSunColor()` (barwa po przejściu przez powietrze),
`getSunIntensity()`, `getAmbientStrength()`, `getAmbientColor()` (kolor zenitu) i `getHorizonColor()` -
kolor nieba przy horyzoncie, np. na kolor mgły (06_terrain: teren w oddali zlewa się z niebem, w nocy
mgła ciemnieje). Wysokość słońca w tych funkcjach liczy się z jego kierunku.

Do porównań zrzutów: `ENGINE_SKY_HOUR=<godzina>` (stała pora dnia w każdej grze) i
`ENGINE_SKY_CLOUDS=<0..1>` (stałe zachmurzenie), `ENGINE_SKY_STORM=<0..1>` (stała burza).

### Skąd się biorą chmury

Szum jest policzony raz do dwóch małych tekstur (`cloud_noise.*`): siatki wartości i siatki komórkowej. Shader składa z nich kilka skal naraz (fbm), a współrzędne przesuwa innym szumem, dzięki
czemu kłęby mają strzępiaste brzegi zamiast okrągłych plam. Światło słońca skręca w chmurze głównie do przodu (funkcja fazowa Henyeya-Greensteina), stąd srebrzysty brzeg pod słońce.

### Połowa rozdzielczości i VRS

Niebo jest gładkie, więc liczenie go w każdym pikselu to strata. Karta z VRS liczy jeden wynik na blok 2 x 2. Bez VRS przebieg `beforeLighting` rysuje niebo do obrazu 1/2 x 1/2, tylko w pustych pikselach,
a `fragmentUpscale` je powiększa i dokłada w pełnej rozdzielczości to, co drobne: gwiazdy i tarczę słońca.

---

## Skybox — panorama z tekstur

Sześcian otaczający scenę z teksturami (DDS; `.ktx2` przy silniku zbudowanym z
libktx). Tańszy i prostszy niż skydome, ale statyczny.

```cpp
const std::string dir = "assets/skybox/noc";
auto skybox = std::make_shared<SkyboxRenderer>();

SkyboxConfig cfg;
cfg.enabled = true;
cfg.size = 3500.0f;
cfg.verticalOffset = 100.0f;

skybox->configure(cfg, shaderPath("skybox"));
skybox->setTextureHandles(
    renderer->loadTexture("skybox_fb", dir + "/box_12.dds"),
    renderer->loadTexture("skybox_lr", dir + "/box_34.dds"),
    renderer->loadTexture("skybox_top", dir + "/box_5.dds"));
skybox->setEnabled(true);
skybox->setExposure(0.5f);
renderer->addFeature(skybox);
```

Shader przesuwa skybox o pozycję kamery (kamera zawsze w środku) i wyłącza zapis
głębokości, więc niebo nie zasłania świata.

`skybox` vs `skydome`:

| | Skybox | Skydome |
|---|---|---|
| źródło | tekstury DDS | proceduralne chmury |
| koszt | bardzo mały | większy (szum) |
| pora dnia | statyczna | animowana |
| użycie | tło, menu, sceny statyczne | gry z cyklem dnia |

---

## Kosmos: `SpaceSkyFeature` i `AtmosphereFeature`

Dla 13_space są dwa przebiegi pełnoekranowe: gwiazdy, droga mleczna i słońce **przed** sceną oraz atmosfery planet **po** niej. Atmosfera czyta głębokość, więc zamgla dalekie góry i świeci wokół
tarczy planety widzianej z orbity. To ten sam moduł rozpraszania co skydome (`atmosphere_scatter.slang`), z kamerą wewnątrz powłoki albo na zewnątrz. Naraz rysują się najwyżej dwie atmosfery.

Gwiazdy (`night_sky.slang`) powstają z trzech warstw komórek na ścianach sześcianu: w każdej komórce szum decyduje, czy jest w niej gwiazda, gdzie i jak jasna. Nie potrzeba tekstury nieba
i nie ma szwów.

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| pojedyncze rozpraszanie liczone w locie | wielokrotne z tablicami (Bruneton, Hillaire) | kilkadziesiąt linii zamiast czterech tablic; ceną jest trochę za ciemne niebo po zachodzie |
| tablica zależna od kierunku | liczenie w każdym pikselu | wynik jest gładki, więc 32 tys. próbek wystarcza dla milionów pikseli |
| trójkąt na cały ekran | kopuła z siatki | brak dziur przy horyzoncie i zależności od zasięgu kamery |
| chmury jako 3 przekroje | ray marching w objętości | kilka próbek zamiast kilkudziesięciu; w środku chmury nie widać prawdziwej głębi |
| światło sceny z tego samego modelu | ręczna tabela barw na godziny | słońce, mgła, odbicia i niebo zawsze do siebie pasują |

## Zobacz sam

1. `./bin/16_sky_ocean_example`: przesuwaj godzinę. O której znika błękit i dlaczego najpierw przy słońcu?
2. `ENGINE_SKY_HOUR=12`, `18.5`, `23` z `ENGINE_SKY_CLOUDS=0` i `0.8`.
3. `ENGINE_SKY_LUT=0`: porównaj obraz i czas nieba w `ENGINE_GPU_PROFILE=1`.
4. `ENGINE_VRS=0`: co stało się z czasem i czy widać różnicę?

Literatura: T. Nishita i in., *Display of the Earth Taking into Account Atmospheric Scattering* (1993); S. Hillaire, *A Scalable and Production Ready Sky and Atmosphere Rendering
Technique* (2020).

---

← [Animacja: klatki, kości i mieszanie póz](04_animacja.md) · [Spis treści](../README.md) · [Ocean: fale FFT, odbicia i widok spod wody](06_ocean.md) →
