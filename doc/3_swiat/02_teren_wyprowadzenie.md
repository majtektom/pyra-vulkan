# Teren krok po kroku: wyprowadzenie algorytmów

Rozwinięcie rozdziału [Teren: quadtree, LOD, zszywanie, splatting](01_teren.md). Kod: `engine/object/terrain/terrain.cpp`, `terrain_index_generator.cpp`,
`terrain_heightmap_generator.cpp`, `engine/shaders/shared/object/terrain_height.slang`. Testy: `terrain_tests`.

## 1. Od obrazu do drzewa

Mapa wysokości to tablica `N x N` liczb. Punkt świata zamieniamy na jej indeksy:

```
gridX = x / scaleXZ + N/2        gridZ = z / scaleXZ + N/2        y = wysokość * scaleY
```

Drzewo zaczyna się od korzenia obejmującego całość. Węzeł dzieli się na cztery, dopóki dzieci miałyby co najmniej 32 piksele boku i nie osiągnął głębokości `maxLodLevels`.
Rysują się tylko **liście**. Każdy ma własne 17 x 17 wierzchołków, czyli 16 x 16 komórek. W najmniejszym liściu komórka obejmuje więc 2 x 2 piksele mapy, a brakujący kształt
dokłada teselacja.

`Node::sizeXZ` to **połowa** boku. Granice bierz z `boundsMin` i `boundsMax`.

## 2. Który poziom szczegółów

Krok siatki na poziomie `lod` to `s = 2^lod`:

| LOD | Krok | Trójkątów w węźle (bez zszywania) |
|---|---|---|
| 0 | 1 | 512 |
| 1 | 2 | 128 |
| 2 | 4 | 32 |
| 3 | 8 | 8 |
| 4 i więcej | 16 | 2 |

Węzeł przechodzi z poziomu `p` na następny, gdy jego środek jest dalej niż:

```
próg(p) = (2 * sizeXZ * (p + 1) + 2 * sizeXZ) * mult * lodDistanceScale
```

Próg rośnie z rozmiarem węzła, bo o widocznych szczegółach decyduje kąt, pod jakim go widać.

`mult` zależy od tego, kto dodaje szczegóły:

* **bez teselacji** `mult = min(1 + 2 * nachylenie, 4)`: strome zbocze dłużej zachowuje gęstą siatkę, bo błąd wysokości rzuca się tam w oczy,
* **z teselacją** `mult = 1`: szczegóły dokłada karta, więc siatka z CPU jest nawet o jeden poziom rzadsza (`cpuLodOf`).

## 3. Sąsiedzi różnią się najwyżej o jeden poziom

Zszywanie umie połączyć krok `s` z krokiem `2s`, ale nie z `8s`. Dlatego po wyborze poziomów przechodzimy po liściach i poprawiamy:

```
powtarzaj, dopóki coś się zmienia (najwyżej 100 razy):
    jeśli lod(węzeł) > lod(sąsiad) + 1:   lod(węzeł) = lod(sąsiad) + 1
```

To **relaksacja**: poprawka jednego węzła może wymusić poprawkę następnego, ale poziomy tylko maleją, więc pętla musi się skończyć.

## 4. Skąd się bierze szczelina i jak ją zamknąć

Na wspólnej krawędzi gęstszy węzeł ma punkt `M` pomiędzy `A` i `B`, a rzadszy łączy `A` z `B` prosto. `M` ma własną wysokość, więc leży nad tym odcinkiem albo pod
nim - przez trójkątną dziurę widać niebo. To *T-junction*.

Gęstszy węzeł rezygnuje z punktów pośrednich na zszywanej krawędzi. Dwie komórki naraz pokrywa wachlarz trzech trójkątów:

```
      krawędź        wnętrze
      B ------------- +
      |  \    (3)     |
      |     \         |
      | (2)   >------ P        P - punkt po stronie wnętrza
      |     /         |
      |  /    (1)     |
      A ------------- +
```

Trójkąt (2) łączy `A` z `B` bezpośrednio, dokładnie jak sąsiad. Gdy w rogu spotykają się dwie zszywane krawędzie, skrajny trójkąt wachlarza pomijamy, bo to miejsce
pokrywa już drugi wachlarz.

Zszyta może być każda z czterech krawędzi, co daje 16 kombinacji:

| Nr | Krawędzie | Nr | Krawędzie |
|---|---|---|---|
| 0 | brak | 8 | dolna + prawa |
| 1 | lewa | 9 | prawa + górna |
| 2 | prawa | 10 | górna + lewa |
| 3 | dolna | 11 | lewa + dolna + prawa |
| 4 | górna | 12 | dolna + prawa + górna |
| 5 | lewa + prawa | 13 | prawa + górna + lewa |
| 6 | dolna + górna | 14 | górna + lewa + dolna |
| 7 | lewa + dolna | 15 | wszystkie |

Numer to **indeks tabeli** `kStitchTable`, a nie maska bitowa. Bufory indeksów powstają raz: 6 poziomów x 16 konfiguracji = 96, wspólnych dla wszystkich liści.

## 5. Teselacja: podział krawędzi na ekranie

Karta dzieli każdą krawędź trójkąta na kawałki długości ok. `48 / poziom` pikseli (domyślny poziom 4 daje 12 px). `terrainEdgeTess` liczy:

```
piksele na jednostkę = proj[1][1] * wysokość ekranu / 2 / odległość środka krawędzi
kawałki              = długość krawędzi * piksele na jednostkę / docelowe piksele
```

i ogranicza wynik do przedziału od 1 do długości krawędzi w tekselach mapy (najwyżej 64).

Dwa szczegóły decydują o braku szczelin:

* do wzoru wchodzą **tylko końce tej krawędzi**, więc oba sąsiednie trójkąty dostają tę samą liczbę,
* długość liczy się z odległości środka krawędzi, a nie z rzutu jej końców - krawędź widziana „od czoła” nie rozpada się wtedy na zero kawałków.

Dalej niż tam, gdzie teksel ma 12 pikseli, docelowy kawałek rośnie razem z odległością: odległe zbocza upraszczają się, zamiast wypełniać ekran trójkątami.

Domain shader podnosi nowe wierzchołki do wysokości z mapy, a normalną (`terrainNormalAt`) liczy z różnic wysokości odległych o jeden teksel. Krótszy odstęp trafiałby
w ten sam kawałek interpolacji i oświetlenie miałoby schodki. Przebieg cieni używa tych samych funkcji, więc cień leży dokładnie na widocznej powierzchni.

## 6. Widoczność węzłów

Od korzenia w dół: węzeł odpada, gdy kula o promieniu `1,5 * sizeXZ` leży dalej niż płaszczyzna daleka albo w całości za kamerą. To celowo zgrubny test - węzły z boku
kadru też mogą rzucać cień na to, co widać. Dokładne odrzucanie robi potem renderer, na granicach paczek.

## 7. Wysokość i promień

**`getHeight`** - interpolacja dwuliniowa czterech sąsiednich pikseli: najpierw wzdłuż x, potem wzdłuż z. Poza mapą zwraca 0, więc sprawdzaj `containsXZ`.

**`raycast`** - mapa nie ma wzoru, z którego dałoby się wyliczyć przecięcie. Idziemy więc krokami po pół komórki i pytamy, czy punkt jest jeszcze nad terenem. Po
pierwszej próbce pod powierzchnią 12 razy połowimy ostatni odcinek (bisekcja), co zmniejsza błąd 4096 razy.

## 8. Generatory

| Generator | Pomysł | Wygląd |
|---|---|---|
| `generateFault` | losowa prosta przecina mapę, jedna strona idzie w górę; kolejne uskoki są coraz mniejsze, co kilka z nich przechodzi filtr wygładzający | grzbiety i tarasy |
| `generatePlasma` | Diamond-Square: środek kwadratu to średnia rogów + losowe odchylenie, potem środki boków; z każdym podziałem odchylenie maleje `2^-roughness` razy | łagodny fraktal |
| `generateDeposition` | cząstki spadają na błądzący punkt i staczają się na niższego sąsiada; na końcu powierzchnię można odwrócić i przyciąć (`caldera`) | stożki i kratery |
| `generateNoise` | fbm ze **zniekształconą dziedziną** (współrzędne przesuwa inny szum) + granie tylko w wybranych pasmach | kręte doliny i pasma górskie |

Dlaczego jest ich cztery? Trzy pierwsze to klasyka, dobra do nauki - każdy mieści się na jednym ekranie kodu. Do gry najlepszy jest `generateNoise`: zależy tylko od ziarna,
każdy punkt liczy się osobno i nie ma rozmiaru, który psułby wynik.

`generatePlasma` działa na potęgach dwójki; inny rozmiar liczy na większej i wycina róg. Większe `roughness` szybciej wygasza drobne odchylenia, więc - wbrew nazwie - teren jest
**gładszy**.

## 9. Ćwiczenia

1. Wyłącz relaksację z punktu 3 i włącz siatkę (`L` w 06_terrain). Gdzie pojawiają się dziury?
2. Narysuj na kartce wachlarze dla konfiguracji 7. Który trójkąt trzeba pominąć i dlaczego?
3. Policz, ile kosztowałby teren 1024 x 1024 bez LOD. Porównaj ze statystyką `trójk.` w `ENGINE_GPU_PROFILE=1`.

---

← [Teren: quadtree, LOD, zszywanie, splatting](01_teren.md) · [Spis treści](../README.md) · [Modele 3D: 3DS, MD2, glTF](03_modele.md) →
