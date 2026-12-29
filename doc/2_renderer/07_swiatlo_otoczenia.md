# Światło otoczenia: niebo, odbicia i GTAO

## W skrócie

Cień w słoneczny dzień nie jest czarny, bo świeci na niego całe niebo. Silnik składa to światło z trzech części: rozproszonego
(9 liczb opisujących jasność nieba), odbitego (rozmyta mapa nieba) i zasłonięcia zakamarków (GTAO).

Pliki: `render/image_based_lighting.*`, `render/ambient_occlusion.*`, shadery `ibl/ibl_prefilter.slang`, `ao/gtao.slang`,
`shared/lighting/environment_lighting.slang`, `shared/math/sh9.slang`.

## Problem

Dokładnie: każdy punkt powinien zsumować światło ze **wszystkich** kierunków i sprawdzić, które coś zasłania. To całka po półkuli dla każdego piksela.
Trzeba ją zastąpić czymś, co kosztuje kilka odczytów tekstury.

## Część 1: światło rozproszone

### Dwie barwy (gdy scena nie ma nieba)

**Ambient hemisferyczny.** Światło otoczenia ma dwa kolory: od nieba
(`setAmbientColor`) i od ziemi (`setAmbientGroundColor`), mieszane według
`N.y * 0.5 + 0.5`. Powierzchnia zwrócona ku górze widzi niebo, ku dołowi ziemię.
Zbocze odwrócone od słońca (N·L ≤ 0) dostaje tylko otoczenie. Przy jednym, słabym
kolorze robi się płasko ciemne i łatwo je wziąć za rzucony cień, także przy
wyłączonych cieniach. Dopóki gra nie poda koloru ziemi, ziemia ma kolor nieba,
czyli zachowanie jest takie jak przy dawnym jednolitym otoczeniu. To przybliżenie lokalnego oświetlenia, nie śledzenie
wielokrotnych odbić.

### Harmoniki sferyczne

**Otoczenie z harmonik sferycznych.** Gdy scena ma niebo przechwytywane do mapy otoczenia (IBL), dwie barwy zastępuje
prawdziwy rozkład jasności nieba. Compute `mainSh` sumuje 1536 kierunków mapy z wagą 9 funkcji bazowych
(`shared/math/sh9.slang`) - wychodzi 9 liczb RGB, coś jak "szereg Fouriera na kuli": średnia, różnice góra/dół, wschód/zachód,
północ/południe i kilka łagodnych wzorów. Matowa powierzchnia zbiera światło z całej półkuli, co rozmywa wszystkie
drobniejsze szczegóły, więc 9 liczb wystarcza (Ramamoorthi i Hanrahan, 2001). `ambientLight(N)` liczy z nich światło dla
normalnej i skaluje je tak, by powierzchnia patrząca w górę miała tyle, co dawniej `ambientColor * ambientStrength`
(jasność dobrana przez grę zostaje). O zachodzie ściana zwrócona ku słońcu dostaje ciepłą poświatę horyzontu, a
przeciwna - chłodny błękit. `ENGINE_AMBIENT_SH=0` wraca do dwóch barw. `shadeSurface` nie obcina wyniku do 1: scena jest liczona
w HDR (`R16G16B16A16_SFLOAT`), a jasność na kolor ekranu zamienia dopiero
tonemapowanie (`post/tonemap.slang`, `Renderer::setToneMapping`: None - samo
obcięcie, ACES, AgX).

## Część 2: odbicia nieba (IBL)

Lustro odbija jeden kierunek, a chropowata powierzchnia - rozmyty stożek kierunków. Zamiast losować je w każdym pikselu, rozmywamy samo niebo raz
i zapisujemy wyniki dla kilku chropowatości w kolejnych poziomach mipmap.

Krok po kroku (co 30 klatek, `ENGINE_IBL_INTERVAL`):

1. Niebo rysuje się do 6 ścian sześcianu 128 x 128.
2. Compute `ibl_prefilter.slang` liczy 6 poziomów. Dla każdego kierunku losuje próbki według rozkładu GGX (ciąg Hammersleya - równomierny, nie losowy).
   Każdą próbkę czyta z mipmapy dobranej do jej „kawałka nieba”, bo inaczej tarcza słońca zostawiałaby jasne kropki.
3. Kierunki poniżej horyzontu dostają jasność ziemi - niebo nie zna terenu.
4. `mainSh` liczy z tej samej mapy 9 współczynników do części rozproszonej.

W pikselu zostaje jeden odczyt (*split sum* - całka rozbita na dwa czynniki):

```
odbicie = mapa(kierunek odbicia, mip = roughness * 5) * envBrdfApprox(F0, roughness, N·V)
```

`envBrdfApprox` mówi, jaka część światła wraca do oka. Zwykle trzyma się ją w tablicy-teksturze; tutaj jest wzór Karisa - kilka mnożeń zamiast odczytu
i jednego zasobu mniej do utworzenia. U niemetali waga odbić gaśnie między chropowatością 0,35 a 0,7: bez tego liście i trawa dostawały mleczny nalot.

## Część 3: GTAO - zasłonięcie zakamarków

Pod stołem i w kącie pokoju widać mniejszy kawałek nieba. GTAO (*Ground Truth Ambient Occlusion*) szacuje to z samego bufora głębokości: idzie od piksela
w bok w kilku kierunkach i sprawdza, jak wysoko sięga **horyzont**.

Trzy kroki compute, wszystkie w połowie rozdzielczości:

| Krok | Co robi |
|---|---|
| `mainHalfDepth` | mała, jednokanałowa kopia głębokości - dalsze odczyty mieszczą się w pamięci podręcznej |
| `mainAo` | 2 kierunki x 2 strony x 6 kroków, coraz dłuższych; kąt horyzontu z każdej strony; wzór łuku |
| `mainBlur` | rozmycie 4 x 4, które pomija sąsiadów o innej głębokości, żeby cień stołu nie wylał się na ścianę za nim |

Dla kątów horyzontu `h1`, `h2` i kąta normalnej `n` w płaszczyźnie kierunku część widocznego nieba to:

```
łuk(h) = (cos n + 2h sin n - cos(2h - n)) / 4         widoczność = łuk(h1) + łuk(h2)
```

To dokładna całka z cosinusem, nie „liczba zasłoniętych próbek” - stąd nazwa metody. Kierunki obraca szum Bayera 4 x 4, a rozmycie uśrednia właśnie okno
4 x 4, więc widać komplet kierunków bez ziarna.

Wynik mnoży **tylko światło otoczenia** (`s.ao`). Zakamarek oświetlony wprost słońcem jest jasny i taki zostaje. Gra ustawia promień do swojej skali:
`Renderer::setAmbientOcclusion(true, promień, siła)` - 08_game ma 8 jednostek, domyślnie 3.

## Dlaczego tak

| Zagadnienie | Wybór | Odrzucone i dlaczego |
|---|---|---|
| rozproszone światło nieba | 9 harmonik | druga mapa sześcienna (irradiance): to samo, a więcej pamięci i filtr z kilkuset próbek |
| odbicia nieba | mapa przeliczana w grze | mapa z pliku: niebo ma tu porę dnia, chmury i burzę |
| zasłonięcie | GTAO | SSAO (losowe punkty w kuli): więcej próbek przy tym samym szumie i szare płaskie ściany; HBAO: bliski krewny, bez wagi cosinusa |
| zasłonięcie w RT | promienie zastępują GTAO | promień widzi też to, czego nie ma na ekranie |

Kopia głębokości wynika z pomiaru na Intelu UHD: GTAO z połową instrukcji liczyło się tak samo długo, a sama mała kopia głębokości dała 2,2 → 1,7 ms.
Wąskim gardłem była pamięć, nie rachunki.

## Koszt i ograniczenia

* GTAO: ok. 0,12 ms (08_game, 1440 x 900, RTX 3060 Ti). Niski poziom jakości je wyłącza.
* Mapa nieba nie zawiera obiektów sceny. Posadzka w pokoju odbije niebo - od tego są [odbicia RT](09_sledzenie_promieni.md).
* Jedna mapa na scenę, liczona z pozycji kamery: wnętrza dostają to samo otoczenie, co podwórko.
* GTAO nie wie o tym, co jest poza ekranem ani za innym obiektem.

## Zobacz sam

1. `ENGINE_AO_DEBUG=1` w 08_game: samo zasłonięcie. Zmień `ENGINE_AO_RADIUS` na 2 i 20.
2. `ENGINE_IBL_DEBUG=1`: każda powierzchnia jest lustrem.
3. `ENGINE_AMBIENT_SH=0` o zachodzie (`ENGINE_SKY_HOUR=18.5`): porównaj ściany od strony słońca i przeciwną.

Literatura: J. Jimenez i in., *Practical Real-Time Strategies for Accurate Indirect Occlusion* (2016); R. Ramamoorthi, P. Hanrahan, *An Efficient
Representation for Irradiance Environment Maps* (2001); B. Karis, *Real Shading in Unreal Engine 4* (2013).

---

← [Cienie: mapy głębokości, kaskady i filtr PCF](06_cienie.md) · [Spis treści](../README.md) · [HDR, bloom, tonemapowanie, FXAA i powiększanie obrazu](08_hdr_i_obraz_koncowy.md) →
