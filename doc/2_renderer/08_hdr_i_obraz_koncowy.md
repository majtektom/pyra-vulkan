# HDR, bloom, tonemapowanie, FXAA i powiększanie obrazu

## W skrócie

Scena jest liczona w jasnościach bez górnej granicy (HDR), a dopiero ostatni przebieg zamienia je na kolory monitora. Ten sam przebieg
dodaje poświatę jasnych miejsc, wygładza krawędzie, powiększa obraz z niższej rozdzielczości i nakłada GUI.

Pliki: `render/bloom.*`, `render/final_pass.*`, `render/hdr_luminance.h`, `render/backend/vulkan_swapchain.cpp` (`OutputColorSpace`),
shadery `post/bloom.slang`, `post/tonemap.slang`, `shared/post/fxaa.slang`.

## Problem

Słońce jest setki razy jaśniejsze od trawy, a zwykły obraz ma 256 poziomów na kanał. Gdyby oświetlenie pisało wprost na ekran, wszystko powyżej 1 zostałoby
ucięte: lampa, śnieg i słońce miałyby tę samą biel, a żaden efekt nie wiedziałby już, co z nich naprawdę świeci.

## Droga piksela

```
scena (RGBA16F, liniowo, bez granicy)
   ├─ bloom: próg → rozmycia w połowie rozdzielczości
   ▼
przebieg końcowy: powiększenie + bloom → ekspozycja → krzywa → FXAA → + warstwa GUI → kodowanie dla ekranu
```

## Bloom

Oko i obiektyw rozpraszają bardzo jasne światło, więc poświata mówi „to jest jaśniejsze, niż monitor umie pokazać”.

1. Z obrazu sceny zostaje nadmiar ponad próg; łagodne „kolano” zamiast ostrego cięcia usuwa migotanie pikseli na granicy progu.
2. Rozmycie Gaussa na przemian poziomo i pionowo, w połowie rozdzielczości. Dwuwymiarowy Gauss to dwa jednowymiarowe, więc 9 x 9 = 81 próbek zamienia się w 9 + 9.
3. Z tych 9 zostaje **5 odczytów**: punkt między dwoma tekselami czytany filtrem liniowym daje ich średnią ważoną. Wynik jest ten sam, bo wagi dobiera
   samo przesunięcie punktu.

Dodanie następuje przed krzywą, więc poświata przechodzi przez nią razem z resztą obrazu.

## Tonemapowanie

| Krzywa | Charakter | Kiedy |
|---|---|---|
| None (domyślnie) | obcięcie do 1 | wierne kolory gier strategicznych i stylizowanych |
| ACES (wzór Narkowicza) | filmowy kontrast, łagodne światła | dramatyczne sceny; jaskrawe kolory zmieniają odcień |
| AgX | światła bledną, zamiast zmieniać kolor | ognie i neony |

`Renderer::setToneMapping(krzywa, ekspozycja)`, na próbę `ENGINE_TONEMAP=none|aces|agx` i `ENGINE_EXPOSURE`.

## FXAA: wygładzanie krawędzi

Deferred nie może użyć sprzętowego MSAA bez kosztownego G-Buffera w kilku próbkach, więc krawędzie poprawiamy w gotowym obrazie:

1. Kontrast jasności z sąsiadami mniejszy niż 1/8 jasności lokalnej (i 1/32 bezwzględnie) - to nie krawędź, koniec. Tak odpada większość ekranu.
2. Z drugich różnic wynika, czy krawędź jest bardziej pozioma, czy pionowa.
3. Idziemy wzdłuż niej w obie strony do 10 kroków i szukamy końców „schodka”.
4. Im bliżej końca, tym więcej koloru bierzemy z drugiej strony krawędzi.

Jasność sceny HDR jest przed porównaniem ściśnięta do 0..1 (`l / (1 + l)`), a kolory mieszają się **już po krzywej** - inaczej jeden piksel słońca zdominowałby
średnią. FXAA działa przed nałożeniem GUI, więc napisy pozostają ostre.

## Mniejsza rozdzielczość sceny i powiększanie

Przy skali 0,67 karta cieniuje 45% pikseli. `upscaledDisplayColor` powiększa obraz filtrem liniowym, a potem lekko go wyostrza (siła 0,5). Wynik nie może
wyjść poza najmniejszą i największą wartość czterech sąsiadów, więc wokół ciemnych gałęzi na tle nieba nie powstają jasne obwódki.

## GUI jako osobna warstwa

Okna i napisy rysują się do własnego obrazu, zawsze w pełnej rozdzielczości ekranu, i trafiają na scenę wzorem `scena * (1 - a) + gui`. Dzięki temu krzywa nie
zmienia barw interfejsu, mniejsza skala sceny nie rozmywa napisów, a na ekranie HDR GUI ma jasność kartki papieru, a nie słońca.

## Wyjście HDR na monitor

`Renderer::setHdrOutput(true)` tworzy swapchain HDR (`OutputColorSpace`) w jednym z dwóch zapisów:

* **scRGB** - liczby liniowe FP16, gdzie 1,0 to 80 nitów,
* **HDR10** - barwy BT.2020 i krzywa PQ, w której liczba oznacza wprost jasność w nitach.

Do bieli papieru (260 nitów, a na ekranie z małym zapasem jasności 203) scena wygląda jak w SDR. Jaśniejsze miejsca `hdrShoulder` prowadzi
łagodnie do szczytu ekranu, którego wartość podaje SDL3 z ustawień systemu. Bez włączonego HDR w systemie obraz zostaje SDR
(`hdrOutputActive() == false`). Efekt „widać” głównie dzięki bloomowi i odbiciom: same jasne piksele są małe i ostre.
Ustawienia ręczne: `setHdrLuminance`, `ENGINE_HDR=1`, `ENGINE_HDR_PEAK`, `ENGINE_HDR_PAPER_WHITE`.

## Trochę o formatach

Format celu koloru zależy od etapu dodatku: rysujący w scenie bierze `Renderer::colorFormat()`
(HDR), nakładka (`Stage::Overlay`) - `Renderer::overlayColorFormat()` (warstwa GUI, ta sama przy
ekranie SDR i HDR - potoków nakładek nie trzeba przebudowywać po przełączeniu).

## Dlaczego tak

| Zagadnienie | Wybór | Odrzucone i dlaczego |
|---|---|---|
| format sceny | RGBA16F | R11G11B10F: połowa pamięci, ale brak alfy i gorszy błękit nieba; RGBA32F: dwa razy więcej danych bez widocznej różnicy |
| wygładzanie | FXAA | MSAA: G-Buffer w 4 próbkach to 4 razy więcej pamięci i osobne cieniowanie krawędzi; TAA: lepiej usuwa migotanie, ale wymaga wektorów ruchu i smuży za szybkimi obiektami |
| powiększanie | liniowe + ograniczone wyostrzenie | FSR 2/DLSS: lepszy obraz, ale zewnętrzna biblioteka i też wektory ruchu |
| liczba przebiegów | jeden końcowy | osobne przebiegi na krzywą, FXAA i GUI to kilka zapisów i odczytów całego ekranu więcej |
| domyślna krzywa | None | gry powstały przed HDR - włączenie krzywej zmieniłoby ich dobrane kolory |

FXAA kosztuje ok. 0,065 ms (1440 x 900). TAA dałoby lepszy obraz w ruchu; jego brak to świadomy wybór prostszego kodu, a nie wynik pomiaru.

## Koszt i ograniczenia

* Brak automatycznej ekspozycji: jasność ustawia gra.
* FXAA nie usuwa migotania cienkich drutów w ruchu, bo widzi jedną klatkę.
* Jaskrawe światła przy None mogą zmieniać odcień (kanały obcinane są osobno).

## Zobacz sam

1. `ENGINE_TONEMAP=aces` i `agx` z `ENGINE_EXPOSURE=2` nocą w 15_lights_materials: porównaj neony.
2. `ENGINE_HDR_DEBUG=1`: które miejsca są jaśniejsze od bieli?
3. `ENGINE_RENDER_SCALE=0.5` i `1`: przyjrzyj się krawędziom dachów i napisom GUI.
4. Ćwiczenie: usuń w `upscaledDisplayColor` ograniczenie do sąsiadów i obejrzyj gałęzie na tle nieba.

---

← [Światło otoczenia: niebo, odbicia i GTAO](07_swiatlo_otoczenia.md) · [Spis treści](../README.md) · [Śledzenie promieni: cienie, oświetlenie i odbicia](09_sledzenie_promieni.md) →
