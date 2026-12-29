# Odrzucanie, sortowanie i instancing

## W skrócie

Najtańszy obiekt to ten, którego nie rysujemy. Zanim lista trafi do karty, przechodzi przez kilka sit: komórki świata, bryłę widzenia, odległość rysowania
i test zasłonięcia. To, co zostanie, jest sortowane i łączone w serie, żeby tysiąc jednakowych drzew było jednym poleceniem.

## Problem

Las na całym terenie w 08_game to 150 tys. roślin. Samo zapytanie każdej „czy cię widać?” kosztuje procesor milisekundy, a osobne polecenie rysowania
dla każdej - jeszcze więcej. Do tego wszystko, co stoi za wzgórzem, karta policzyłaby i zamalowała.

## Sita po kolei

```
150 tys. roślin
  │ 1. bloki 8 x 8 komórek i komórki 80 x 80 j. poza kadrem   jeden test na setki obiektów
  │ 2. komórki za wzgórzem (kafle głębokości)
  │ 3. odległość rysowania pojedynczych obiektów              lista posortowana - pętla kończy się na pierwszym za dalekim
  │ 4. paczka poza bryłą widzenia → tylko do cieni
  │ 5. pojedyncza paczka zasłonięta → nie idzie do G-Buffera
  ▼ 6. sortowanie i łączenie w serie instancji
kilkaset rysowań
```

### Komórki i ekstrakcja

**Odrzucanie przed ekstrakcją.** `RenderExtractionSystem` odwiedza tylko część
encji: nieruchome modele (`MeshComponent::stationary`, `spawnStaticModel`) leżą
w komórkach 80 x 80 j. (`scene/render_cells.h`) z granicami obiektów. Komórka w
kadrze - normalnie; poza kadrem, ale w kwadracie kaskady słońca lub zasięgu
światła z cieniem (`Renderer::shadowCullVolumes`, poprzednia klatka) i w
obszarze odbiorców tej kaskady (`render/shadow_receivers.h`; po szybkim ruchu
kamery - `receiversUsable` - same kwadraty) - jej paczki są `shadowOnly`; dalej niż najdalszy poziom LOD albo poza wszystkim -
pomijana. Przesunięty obiekt (`TransformSystem` -> `Scene::markRenderCellsMoved`)
wraca do zwykłej ścieżki, komórki przebudowuje zmiana `Scene::structureVersion`.
Każda paczka z granicami spoza stożka widoku kamery staje się `shadowOnly`
(G-Buffer jej nie rysuje). `ENGINE_RENDER_CELLS=0`, `ENGINE_FRUSTUM_CULL=0`.

### Test zasłonięcia

Test zasłonięcia (`ENGINE_OCCLUSION=0` wyłącza, `occlusion_culler.cpp` +
`hiz_occlusion.h`): zaraz po przejściu głębi do odczytu compute shader
`occlusion/depth_tiles.slang` zapisuje najdalszą i najbliższą głębokość w kaflach
16×16 px do bufora hosta slotu klatki. Dane najnowszej UKOŃCZONEJ klatki (wg
timeline) służą dwóm testom:

* ekstrakcja (`RenderCells::gather`, kopia przez `Renderer::depthTilesSnapshot`):
  blok/komórka nieruchomych modeli w kadrze, ale w całości za głębokością
  kafli, jest traktowana jak poza kadrem - obiekty tylko do cieni albo wcale
  (las za wzgórzem: klatka CPU 9,8 -> 4,2 ms),
  w odwiedzanej komórce odpadają też pojedyncze obiekty dalsze niż ich
  odległość rysowania (ostatni poziom LOD pusty - trawa, krzewy); obiekty
  komórki leżą od najdalej widocznego, więc pętla kończy się na pierwszym za
  dalekim (las 08_game: 34,6 tys. -> 11,6 tys. odwiedzanych encji),
* G-Buffer (`sortGBufferDraws`): pojedyncze paczki (też ruchome obiekty).

Test: kula opisana na pudełku rzucona macierzą tamtej klatki, prostokąt
poszerzony o kafel, wszystkie kafle muszą mieć najdalszą głębokość bliżej niż
najbliższy punkt kuli; po ruchu kamery limit paralaksy (najbliższa zasłona może
się "odsunąć"). Teren nie jest testowany. W widokach z góry zysku brak, koszt
kafli ok. 0,06 ms GPU.

**Dlaczego macierz tamtej klatki.** Głębokość pochodzi sprzed 1-3 klatek, bo CPU nie czeka na kartę. Gdyby rzucić obiekt dzisiejszą macierzą, porównywalibyśmy
dwa różne widoki. Rzucamy go więc tak, jak wyglądałby **wtedy**. Błąd zostaje po stronie bezpiecznej: kula zamiast dokładnej bryły, zapas jednego kafla i limit
paralaksy (gdy kamera przesunęła się tak, że bliska zasłona mogłaby się odsunąć o więcej niż 3/4 kafla, nie odrzucamy). Obiekt narysowany niepotrzebnie kosztuje
mikrosekundy, a brakujący od razu widać.

## Sortowanie

**Sortowanie liczbą.** Kolejność wynika z jednego 48-bitowego klucza na paczkę
(`sortGBufferDraws`): od najstarszych bitów grupa, numer potoku, pierścień
odległości (40 m), 14-bitowy skrót z bufora wierzchołków i rekordu materiału
(paczki tej samej siatki i materiału lądują obok siebie - to tworzy serie
instancji) i na końcu odległość. Klucze sortuje `radixSort` (`core/radix_sort.h`):
sortowanie pozycyjne po bajcie, bez porównań, czas liniowy - przy 9 tys. paczek
ok. 2 razy szybciej niż `std::sort`. Cienie mają podobny klucz (rodzaj, skrót
buforów siatki, tekstura - `sortShadowDraws`). Skrót może się powtórzyć dla
różnych siatek; wtedy paczki się przeplatają, ale niczego nie psują, bo
łączenie w serie porównuje prawdziwe bufory i materiał.

**Radix sort** nie porównuje elementów. Przechodzi klucze po jednym bajcie: liczy, ile razy występuje każda z 256 wartości, z sumy wylicza miejsca i przepisuje.
Osiem przejść sortuje liczby 64-bitowe w czasie proporcjonalnym do ich liczby; bajt jednakowy we wszystkich kluczach jest pomijany. Sortowanie jest stabilne,
więc kolejne przejścia nie psują poprzednich.

## Instancing

**Instancing.** Po sortowaniu kolejne paczki grupy 0 z tą samą siatką (bufory
wierzchołków i indeksów), tym samym potokiem i identycznymi push constants
materiału poza macierzą (`gbufferBatchEnd`) idą jednym `vkCmdDrawIndexed` z
liczbą instancji = długość serii (`drawGBufferInstanced`). Macierze trafiają do
bufora instancji klatki (`instanceBuffers_`, binding 3 setu 0 - `StructuredBuffer`
w `shared/frame/instance_data.slang`), a push constants dostają `instanceBase` i
`useInstances = 1`. Vertex shader bierze macierz przez `objectModel(SV_InstanceID)`
(`shared/object/instancing.slang`) - pojedyncza paczka ma `useInstances = 0` i macierz z
push constants jak dawniej. Rysujemy zawsze z `firstInstance = 0`, więc
`SV_InstanceID` liczy się od zera niezależnie od kompilatora shaderów. Te same
serie robią mapy cieni (`drawShadowCasterList`: ta sama siatka i tekstura
albedo). Bufor ma 65 536 macierzy na klatkę (zapełniony - reszta rysuje się
pojedynczo). `ENGINE_INSTANCING=0` wyłącza łączenie (porównania); profiler
podaje `rysowania G-Buffer` i `rysowania cieni`.

## Dlaczego tak

| Zagadnienie | Wybór | Alternatywy |
|---|---|---|
| podział świata | równa siatka komórek | drzewo ósemkowe: lepsze przy bardzo nierównym rozłożeniu, trudniejsze do odświeżania; na terenie obiekty leżą prawie w płaszczyźnie |
| zasłonięcie | głębokość zeszłych klatek na CPU | *occlusion queries*: jedno zapytanie na obiekt i czekanie na wynik; pełna piramida Hi-Z na karcie: świetna, ale wymaga rysowania sterowanego przez kartę |
| kto decyduje, co rysować | CPU | rysowanie pośrednie z compute i mesh shadery: brak kosztu CPU, ale lista paczek przestaje być widoczna w debugerze |
| łączenie obiektów | automatyczne serie po sortowaniu | ręczne grupy instancji: szybsze o koszt ekstrakcji, ale każda gra musiałaby je układać sama |
| sortowanie | jeden klucz liczbowy + radix | `std::sort` z porównywaniem pól: ok. 2 razy wolniej przy 9 tys. paczek |

Test zasłonięcia dał w lesie za wzgórzem 9,8 → 4,2 ms klatki CPU. Patrząc z góry nie daje nic - tam nic nie zasłania.

## Koszt i ograniczenia

* Kafle głębokości: ok. 0,06 ms karty.
* Obiekt w komórce ma stałą siatkę i listę LOD. Ruchome postacie nie leżą w komórkach.
* Każda roślina nadal jest encją z własną paczką - to główny koszt CPU w gęstym lesie.

## Zobacz sam

1. `GAME08_FOREST_ALL=1 GAME08_CELLS=1 ./bin/08_game_example`: podgląd bloków i komórek (F4), zamrożenie (F5) i obejście ich z boku.
2. Po kolei `ENGINE_OCCLUSION=0`, `ENGINE_RENDER_CELLS=0`, `ENGINE_INSTANCING=0` z `ENGINE_PROFILE=1`: który wyłączony mechanizm boli najbardziej?
3. Ćwiczenie: w `sortGBufferDraws` usuń z klucza skrót siatki. Co stanie się z liczbą „rysowania G-Buffer”?

---

← [Śledzenie promieni: cienie, oświetlenie i odbicia](09_sledzenie_promieni.md) · [Spis treści](../README.md) · [Poziomy szczegółów: LOD, uproszczone siatki i impostory](11_poziomy_szczegolow.md) →
