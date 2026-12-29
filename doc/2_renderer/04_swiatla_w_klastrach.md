# Światła w klastrach

## W skrócie

Bryłę widzenia kamery dzielimy na 3456 małych pudełek. Raz na klatkę karta wpisuje do każdego listę świateł, które do niego sięgają, a piksel
przechodzi tylko po liście swojego pudełka. Dzięki temu scena może mieć 256 świateł, choć piksel liczy zwykle kilka.

## Problem

Deferred liczy światło raz na piksel, ale nadal **dla każdego światła**. Przy 122 lampach i 1,3 mln pikseli to 160 mln obliczeń na klatkę,
z których prawie wszystkie dają zero, bo lampa świeci na drugim końcu sceny.

## Jak działa

**Koszt rośnie z liczbą świateł, które sięgają piksela** - dlatego światła są
w klastrach (clustered shading). „Jeden przebieg” nie znaczy „stały koszt
niezależny od świateł”: bez klastrów każdy piksel liczyłby pętlę po wszystkich
256 światłach, choć zwykle sięga go kilka.

**Klastry.** Bryłę widzenia kamery tniemy na 16 x 9 kafli ekranu i 24 plastry
głębokości - razem 3456 pudełek. Plastry rosną wykładniczo z odległością
(`z_i = near * (far/near)^(i/24)`), więc każdy ma podobny rozmiar na ekranie
i w głąb. Raz na klatkę compute (jeden wątek na pudełko) sprawdza każde światło
lokalne: czy jego kula zasięgu przecina pudełko (najbliższy punkt pudełka
do środka kuli bliżej niż promień), i zapisuje pasujące indeksy na liście
klastra. Piksel liczy swój klaster z pozycji na ekranie i głębokości
(`clusterIndexAt`) i przechodzi tylko po tej liście. Koszt budowy: 3456 x liczba
świateł prostych testów (0,09 ms przy 250 światłach) zamiast pętli po 250
światłach w każdym z milionów pikseli. To ta sama idea co Forward+ (tiled), ale
z podziałem także w głąb - kafel ekranu zawierający bliską ścianę i daleki

## Tłumienie światła

Fizyczne światło słabnie z kwadratem odległości, ale nigdy nie spada do zera - a klaster musi wiedzieć, gdzie lampa się kończy. Dlatego
(`light_eval.slang`):

```
R = range * 2,5                         zasięg (kLightReachFactor)
osłabienie = 1 / (1 + (d / range)²)     w odległości range zostaje połowa jasności
okno       = (1 - (d / R)⁴)²            łagodnie sprowadza wynik do zera w R
```

`range` jest więc odległością połowy jasności, a nie końcem światła. Ta sama liczba `R` wyznacza kulę do klastrów i zasięg mapy cieni -
gdyby światło sięgało dalej niż jego mapa cieni, cień miałby ucięty brzeg.

## Implementacja

Kod: [`renderer_lights.cpp`](../../engine/render/renderer_lights.cpp),
[`light_cluster_build.slang`](../../engine/shaders/lighting/light_cluster_build.slang),
[`light_clusters.slang`](../../engine/shaders/shared/lighting/light_clusters.slang).

* Światła (do `kMaxLights = 256`) leżą w buforze `sceneLights` (binding 6 setu 0), kierunkowe na początku
  (`directionalLightCount` w UBO) - te liczy każdy piksel.
* Widok dzielimy na 16 x 9 kafli ekranu x 24 plastry głębokości. Plastry rosną logarytmicznie
  (`clusterNear * exp(z / clusterLogScale)`, 0,5 .. 3000 j.), bo z bliska klastry muszą być małe, a w oddali
  światło i tak zajmuje mało pikseli.
* Compute `mainClusters` (przebieg "klastry świateł", jeden wątek na klaster) liczy pudełko klastra w układzie
  kamery i zapisuje do `lightClusters` (binding 7) listę świateł lokalnych, których kula `range * kLightReachFactor`
  je przecina: `[liczba, 63 indeksy]` (64 słowa na klaster).
* `shadeSurface`: `LightRange r = lightsAt(s.worldPos); for (k < r.total) sceneLights[lightIndexIn(r, k)]` -
  ten sam kod dla deferred, przezroczystych i wody.
* Klaster ma najwyżej 63 światła - przy większym tłoku najdalsze w kolejności listy giną (mapa cieplna
  pokazuje taki klaster na biało).
* `ENGINE_LIGHT_CLUSTERS=0` - każdy piksel liczy wszystkie światła (porównanie), `ENGINE_LIGHT_CLUSTERS_DEBUG=1`
  lub ptaszek w panelu F6 - mapa cieplna (granat 0, zieleń, czerwień 16+ świateł).
* 122 światła w 15_lights_materials (widok 1, noc): klatka GPU 13,2 ms bez klastrów, 3,3 ms z nimi (oświetlenie
  10,7 -> 1,8 ms, przezroczystość 1,07 -> 0,12 ms, budowa klastrów 0,05 ms).
* Cień dostają najwyżej 4 światła lokalne (`assignShadowSlots`): najpierw wyższy `LightComponent::shadowPriority`,
  potem najbliższe punktowi `Renderer::setShadowFocus` (11_rpg: bohater; domyślnie kamera). Miejsca w atlasie są
  stałe: światło, które przestaje być potrzebne, wygasza cień przez 0,3 s, zanim odda ćwiartkę, a nowe swój
  rozjaśnia - siła cienia jedzie w `lightViewProj[1][0][0]` (dla świateł lokalnych nieużywana macierz).
  Światło z miejscem liczy się o 25% zasięgu bliżej (bez przerzucania cienia przy drobnych ruchach).
  `castShadows = false` - światło nigdy nie dostaje cienia.
* Mgła wolumetryczna korzysta z tych samych list: froxel dodaje światło lamp swojego klastra
  (`localLightsInFog`, bez cieni) razy `fogLocalLights.x` (`JsonMap::setVolumetricFogLightGlow`, mapa `fog.lightGlow`,

## Dlaczego tak

| Rozwiązanie | Zaleta | Wada |
|---|---|---|
| pętla po wszystkich światłach | kilka linii kodu | koszt = piksele x światła |
| bryły świateł (rysowanie kuli na lampę) | proste, używane w starszych silnikach deferred | każda kula czyta cały G-Buffer od nowa; przezroczystość zostaje bez świateł |
| kafle ekranu (Forward+) | jedna lista na kafel, prosta budowa | kafel na krawędzi obiektu zbiera lampy z całej głębokości |
| **klastry (kafle + plastry głębokości)** | ta sama lista dla deferred, przezroczystych, wody i mgły | stały rozmiar listy (63 światła), trochę pamięci |

O wyborze zdecydowało to, że listę czytają **cztery różne efekty**. Przy kaflach ekranu mgła wolumetryczna, która potrzebuje świateł w środku
powietrza, nie miałaby z czego skorzystać. Zysk potwierdza pomiar: 122 światła, klatka 13,2 → 3,3 ms.

Plastry głębokości rosną wykładniczo, bo wtedy klaster ma podobny kształt blisko i daleko. Równe plastry byłyby z bliska
zbyt grube, a w oddali niepotrzebnie cienkie.

## Koszt i ograniczenia

* Budowa ok. 0,05-0,09 ms przy 120-250 światłach.
* Klaster mieści 63 lampy; nadmiar przepada. Mapa cieplna pokazuje takie miejsca na biało.
* Lampy zgaszone (`intensity` 0) nie trafiają do bufora wcale.
* Odczyt bufora tylko w `if`, nigdy w `?:` - w module Slanga `?:` liczy obie strony, a zły indeks potrafi zawiesić kartę.

## Zobacz sam

1. `LM_VIEW=1 LM_RENDER_DEBUG=1 ./bin/15_lights_materials_example`, w panelu ptaszek „mapa klastrów”.
2. `ENGINE_LIGHT_CLUSTERS=0 ENGINE_GPU_PROFILE=1` - ile kosztuje oświetlenie bez klastrów?
3. Ćwiczenie: zmniejsz liczbę plastrów z 24 do 1 (to już kafle ekranu). Gdzie na mapie cieplnej przybyło świateł?

---

← [G-Buffer i oświetlenie odroczone (deferred)](03_gbuffer_i_deferred.md) · [Spis treści](../README.md) · [PBR: jak powierzchnia odbija światło](05_pbr.md) →
