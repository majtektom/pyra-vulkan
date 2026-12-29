# G-Buffer i oświetlenie odroczone (deferred)

## W skrócie

Geometria nie liczy światła. Najpierw zapisuje do kilku obrazów **cechy powierzchni** (kolor, normalną, chropowatość, głębokość), a potem
jeden trójkąt na cały ekran liczy światło raz na piksel - tylko dla powierzchni, którą naprawdę widać.

Pliki: `render/renderer_gbuffer_pass.cpp`, `renderer_deferred_pass.cpp`, `renderer_lights.cpp`, shadery `gbuffer/`, `deferred/`,
`shared/material/gbuffer_output.slang`, `shared/lighting/surface_lighting.slang`.

## Problem

Las to dziesiątki nakładających się kartek liści. W zwykłym rysowaniu (*forward*) każda z nich liczyłaby pełne oświetlenie: słońce z cieniem,
kilkanaście lamp, odbicia, mgłę - a na końcu zostaje jedna. W lesie 08_game shader G-Buffera liczy się średnio kilkanaście razy
na piksel ekranu (podgląd nr 13 w panelu F6), więc tyle razy drożej kosztowałoby też światło.

## Jak działa

**Co to jest deferred?** Najpierw geometria zapisuje cechy powierzchni
(G-Buffer), a następny przebieg oblicza światło na podstawie tych cech.
**Po co?** Nie trzeba dla każdego nakładającego się nieprzezroczystego
trójkąta ponownie wykonywać pełnego oświetlenia — po ustaleniu widocznej
powierzchni oświetlamy piksel.

Ten silnik zapisuje albedo/metaliczność, normalną/chropowatość, AO/emisję
i głębokość w układzie kamery (28 B na piksel). Deferred odtwarza z głębokości
pozycję świata, potem `SurfaceData`, i wywołuje wspólne `shadeSurface`.
Głębokość jest w 32-bitowym floacie, bo mała precyzja RGBA16F przy dużych
współrzędnych powodowała błędy cieni (dawniej cała pozycja w RGBA32F - 16 B).

Przezroczystość wymaga mieszania kilku powierzchni, których pojedynczy wpis G-Buffera nie opisuje. Dlatego część przezroczysta używa forward
i sortowania od tyłu do przodu. Sortowanie obiektów nie rozwiązuje idealnie przecinających się trójkątów. `depthPrepass` dla podglądu modelu
zapisuje najbliższą głębię, ale zmienia efekt: ukrywa dalsze warstwy, zamiast mieszać je wszystkie.

## Implementacja: G-Buffer

Cztery tekstury koloru + głębia sceny (rozmiar `sceneExtent()`):

| Załącznik | Format | Zawartość |
|---|---|---|
| 0 | `RGBA8 sRGB` | albedo RGB + metaliczność A |
| 1 | `RGBA16F` | normalna świata (zakodowana 0..1) + chropowatość A |
| 2 | `RGBA16F` | AO w R + emisja GBA |
| 3 | `RG32F` | głębokość w układzie kamery (0 = tło) + lakier |

Razem 28 bajtów na piksel (dawniej 40: albedo w RGBA16F i cała pozycja świata w
RGBA32F). Każdy piksel liści zapisuje G-Buffer kilka razy (nakładające się
kartki), a deferred i GTAO go czytają - mniej bajtów to krótsze przebiegi
(las 08_game: G-Buffer 1,73 -> 1,64 ms, oświetlenie 1,25 -> 1,1 ms).

**Pozycja świata z głębokości.** `packGBuffer` zapisuje tylko odległość wzdłuż
osi widzenia (`-z` w układzie kamery). `gbufferWorldPosition(uv, głębokość)`
odtwarza punkt: promień przez środek piksela w układzie kamery wynika z macierzy
rzutu (`x = (ndc.x + P02) / P00 * głębokość`), obrót do świata to `R^T` z macierzy
widoku, na końcu dodajemy pozycję kamery. Liczymy względem kamery, nie przez
`invViewProj` - punkt bliskiej płaszczyzny ma współrzędne ~300 i ułamki
milimetra kierunku zginęłyby w zaokrągleniu.

**Dlaczego głębokość w 32 bitach?** `RGBA16F` ma 11 bitów mantysy; przy
współrzędnych ~300 krok to 0,25 jednostki. Cienie liczone z takiej pozycji miały
regularne paski (shadow acne) niezależnie od biasu. 32-bitowy float rozwiązuje
problem - dla głębokości tak samo jak dawniej dla całej pozycji.

Geometria nieprzezroczysta (`MaterialCompiler::writesGBuffer`) zapisuje G-Buffer.
Kolejność rysowania:

* grupa 0 — zwykłe siatki (sortowane po pierścieniach odległości, potem po
  potoku, żeby ograniczyć zmiany stanu),
* grupa 1 — animowane (skinning),
* grupa 2 — własny materiał zapisujący G-Buffer (teren z teselacją).

**Sortowanie liczbą.** Kolejność wynika z jednego 48-bitowego klucza na paczkę
(`sortGBufferDraws`): od najstarszych bitów grupa, numer potoku, pierścień

Sortowanie i serie instancji: [Odrzucanie, sortowanie i instancing](10_odrzucanie_i_instancing.md).

## Implementacja: oświetlenie

Pełnoekranowy trójkąt (bez bufora wierzchołków — pozycje z `SV_VertexID`):

1. próbkuje 4 tekstury G-Buffera,
2. odtwarza `SurfaceData` (albedo, metal, roughness, AO, emisja, normalna, worldPos),
3. woła `shadeSurface` (PBR, światła, cienie) i `applyAtmosphere` (mgła, mgła wojny),
4. zapisuje kolor do obrazu HDR sceny (`hdrColorImages_`).

Mapa cieni jest w **secie 1** (push descriptors). Forward opaque (jeśli jest)
rysuje się w tym samym przebiegu.

**GTAO** (`ambient_occlusion.cpp`, `ao/gtao.slang`) - zasłonięcie światła otoczenia

Pełny ekran rysuje jeden trójkąt większy od ekranu, a nie dwa: przy dwóch trójkątach piksele wzdłuż przekątnej liczyłyby się podwójnie
(karta cieniuje blokami 2 x 2).

Oświetlenie jest napisane **raz**, w `shadeSurface`. Wołają je deferred, obiekty przezroczyste, szkło i materiały, których G-Buffer nie pomieści
(meszek, opalizacja, metal szczotkowany - `MaterialShaderParams::forwardShading`). Dlatego nowy efekt świetlny dopisuje się w jednym miejscu.

## Dlaczego tak

| Rozwiązanie | Zaleta | Wada |
|---|---|---|
| forward | prosty, obsługuje przezroczystość i sprzętowy antyaliasing MSAA | płaci za światło zasłoniętych powierzchni |
| forward+ (klastry + wstępny przebieg głębokości) | jak wyżej, bez płacenia za zasłonięte | geometria rysowana dwa razy; GTAO i śledzenie promieni i tak potrzebują normalnych w obrazie |
| **deferred + klastry** (ten silnik) | światło raz na piksel; głębokość i normalne gotowe dla GTAO, promieni, mgły i podglądów | 28 bajtów na piksel do zapisania i odczytania, brak MSAA, osobna ścieżka dla przezroczystych |
| visibility buffer (numer trójkąta w pikselu) | najmniej pamięci, świetny przy drobnych trójkątach | shader musi sam odtworzyć UV i ich pochodne - dużo trudniejszy kod |

Rozstrzygnęło to, że większość efektów silnika (GTAO, cienie i oświetlenie RT, mgła do najdalszego punktu, test zasłonięcia) i tak czyta
głębokość i normalne. Brak MSAA uzupełnia [FXAA w przebiegu końcowym](08_hdr_i_obraz_koncowy.md).

**Dlaczego głębokość, a nie pozycja świata.** Cała pozycja to 16 bajtów, a wynika z głębokości i położenia piksela. Zejście z 40 do 28 bajtów
skróciło w lesie 08_game G-Buffer z 1,73 do 1,64 ms, a oświetlenie z 1,25 do 1,1 ms.

## Koszt i ograniczenia

* G-Buffer kosztuje zależnie od **liczby zapisanych pikseli**, nie tylko trójkątów - pomaga sortowanie od przodu i test zasłonięcia.
* Karta słaba na przepustowość pamięci płaci więcej niż za same obliczenia ([Wydajność: poziomy jakości, pomiary i słabsze karty](14_wydajnosc.md)).
* Nowe pole w G-Bufferze to dodatkowe bajty dla **każdego** piksela, dlatego rzadkie cechy materiału idą ścieżką forward.

## Zobacz sam

1. `GAME08_RENDER_DEBUG=1 ./bin/08_game_example` (panel F6) i lista „Podgląd”: albedo, normalne, głębia, chropowatość.
2. Podgląd 13 (overdraw) w lesie: ile razy liczył się każdy piksel?
3. Ćwiczenie: w `packGBuffer` pomnóż normalną przez -1. Co zmieni się w słońcu, a co w cieniu? Dlaczego?

---

← [Renderer i przebiegi klatki](02_przebiegi_klatki.md) · [Spis treści](../README.md) · [Światła w klastrach](04_swiatla_w_klastrach.md) →
