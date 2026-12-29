# PBR: jak powierzchnia odbija światło

## W skrócie

Każdy materiał opisują trzy liczby o fizycznym znaczeniu: kolor (albedo), metaliczność i chropowatość. Jeden wzór - model Cooka-Torrance'a -
liczy z nich odbicie, więc ten sam kamień wygląda poprawnie w słońcu, przy świecy i pod chmurami.

Pliki: `shared/lighting/pbr.slang` (wzory), `shared/lighting/surface_lighting.slang` (użycie), `shared/lighting/layer_brdf.slang` (meszek, opalizacja),
`shared/material/surface.slang` (`SurfaceData`, normal mapping).

## Problem

Dawne modele (Phong, Blinn) mają „siłę połysku” i „wykładnik”, które trzeba dobierać osobno do każdego oświetlenia. Materiał ustawiony
w południe świecił o zmierzchu, a chropowata powierzchnia potrafiła odbić więcej światła, niż na nią padło.

## Jak działa

Powierzchnia to w mikroskali dużo małych lusterek (mikrościanek). Światło trafia do oka tylko od tych, których normalna leży dokładnie w połowie
drogi między kierunkiem do światła `L` a kierunkiem do kamery `V`. Ten kierunek to `H = normalize(L + V)`.

```
            D(H) * F(V,H) * G(L,V)
odbicie = --------------------------        światło = (kd * albedo / π + odbicie) * barwa * (N·L)
              4 (N·L) (N·V)
```

| Człon | Pytanie | Wzór w silniku |
|---|---|---|
| `D` rozkład (GGX) | ile lusterek jest ustawionych wzdłuż `H`? | `a² / (π d²)`, `d = (N·H)² (a² - 1) + 1`, `a = roughness²` |
| `G` geometria (Smith) | ile z nich nie zasłania się nawzajem? | iloczyn `x / (x (1-k) + k)` dla `N·L` i `N·V`, `k = (roughness + 1)² / 8` |
| `F` Fresnel (Schlick) | jaka część światła odbija się pod tym kątem? | `F0 + (1 - F0) (1 - V·H)⁵` |

`F0` to odbicie na wprost: 4% dla dielektryków (plastik, drewno, kamień), a dla metali - ich kolor. Metal nie ma części rozproszonej
(`kd = 0`), bo pochłania światło, które w niego wejdzie. Pod ostrym kątem `F` dąży do 1: dlatego każda gładka podłoga pod światło
wygląda jak lustro.

* **albedo** — kolor bazowy (tekstura × `color`),
* **metallic** — 0 = dielektryk (plastik, drewno), 1 = metal (`metallicFactor` x kanał B
  tekstury ORM; bez tekstury domyślna ORM ma wszędzie 1, więc decyduje sam współczynnik),
* **roughness** — 0 = lustro, 1 = mat,
* **AO** — zaciemnienie zakamarków,
* **emissive** — światło emitowane przez powierzchnię,
* **normal map** — drobne nierówności bez geometrii.

Wzór na oświecenie jest w `engine/shaders/shared/lighting/pbr.slang` (Cook–Torrance).
Nie duplikuj go w shaderach — `surface_lighting.slang` woła go raz dla całej sceny.

### Blending i głębokość

### Mapa normalnych

Normal mapping zmienia normalną używaną w oświetleniu bez dodawania geometrii.
Próbka RGB mapy normalnych jest zamieniana z [0,1] do [-1,1], a następnie
przenoszona do przestrzeni świata. `perturbNormal` w
[`surface.slang`](../../engine/shaders/shared/material/surface.slang) wyznacza bazę TBN
(styczna, bitangens, normalna) z pochodnych pozycji świata i UV `ddx/ddy`.
Dlatego nie wymaga tangentów w podstawowym formacie `Vertex`. Nie zmienia
sylwetki obiektu ani jego cienia geometrycznego. Materiały: [Materiały, potoki i shadery](12_materialy.md).

## Implementacja: kilka szczegółów wydajności

* `D`, `G` i mianownik `4 (N·L)(N·V)` składają się w wyrażenie z **jednym dzieleniem** - dzielenie na karcie jest kilka razy droższe od mnożenia.
* `H` nie jest liczone jawnie: `N·H` i `V·H` wynikają z iloczynów `N·L`, `N·V` i `L·V`, więc odpada normalizacja wektora na każde światło.
* `LightData.direction` jest znormalizowany już na CPU (`setLights`), shader go nie normalizuje.
* Metal szczotkowany (anizotropia) ma osobną, droższą odmianę `D` i `G` według glTF - liczy się tylko w ścieżce forward.

## Dlaczego tak

| Rozwiązanie | Zaleta | Wada |
|---|---|---|
| Blinn-Phong | najtańszy | parametry bez znaczenia fizycznego, materiał trzeba stroić do sceny |
| **Cook-Torrance z GGX** | standard glTF i większości silników: modele z sieci wyglądają od razu dobrze; GGX ma długi „ogon”, więc połysk ma naturalną poświatę | kilka razy więcej działań na światło |
| rozproszenie Orena-Nayara, Disneya | lepsza matowa glina, tkaniny | różnica trudna do zauważenia, koszt w każdym świetle |

Rozproszenie jest więc najprostsze (Lambert, `albedo / π`), a wysiłek poszedł w odbicia - to po nich oko poznaje materiał.

## Koszt i ograniczenia

* Jedno odbicie od mikrościanek: przy dużej chropowatości metal wychodzi trochę za ciemny (brak wielokrotnych odbić między lusterkami).
* Normal mapping nie zmienia sylwetki ani cienia. Od tego są paralaksa i teselacja z przemieszczeniem - [Materiały, potoki i shadery](12_materialy.md).

## Zobacz sam

1. `LM_VIEW=2 ./bin/15_lights_materials_example` - galeria wszystkich materiałów.
2. Panel F6, podgląd „samo światło” - scena bez kolorów, tylko kształt światła.
3. Ćwiczenie: zamień `a = roughness * roughness` na `a = roughness` i obejrzyj rząd kul. Która połowa zakresu chropowatości „znika”?

Literatura: B. Walter i in., *Microfacet Models for Refraction* (2007, GGX); B. Karis, *Real Shading in Unreal Engine 4* (2013);
specyfikacja glTF 2.0, dodatek B.

---

← [Światła w klastrach](04_swiatla_w_klastrach.md) · [Spis treści](../README.md) · [Cienie: mapy głębokości, kaskady i filtr PCF](06_cienie.md) →
