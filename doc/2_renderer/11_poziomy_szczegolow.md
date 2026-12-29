# Poziomy szczegółów: LOD, uproszczone siatki i impostory

## W skrócie

Drzewo, które zajmuje na ekranie 20 pikseli, nie potrzebuje 5000 trójkątów. Silnik ma na to trzy narzędzia o różnym zasięgu: niewidoczne upraszczanie siatek
modeli, poziomy LOD drzew i **impostor** - obrazek udający daleki model.

| Narzędzie | Do czego | Kto wybiera moment |
|---|---|---|
| `MeshManager::loadDetailedMesh` | modele glTF, postacie | sam: błąd mniejszy niż pół piksela |
| `MeshComponent::lods` + `addTreeLods` | drzewa i krzewy z kartek liści | odległość w wysokościach drzewa |
| impostor (`addStaticModelImpostor`) | ostatni poziom drzew | jw. |
| quadtree i teselacja terenu | teren | [osobny rozdział](../3_swiat/01_teren.md) |

## Problem

Trójkąt mniejszy od piksela jest dla karty najgorszym przypadkiem: cieniuje ona blokami 2 x 2, więc za jeden widoczny piksel płaci jak za cztery. Goblin to 99 tys.
trójkątów liczonych w G-Bufferze i jeszcze raz w każdej kaskadzie cieni, także gdy ma na ekranie wysokość paznokcia.

## Upraszczanie siatek: zwijanie krawędzi z kwadrykami

Metoda Garlanda i Heckberta (`core/mesh_simplify.h`):

1. Każdy trójkąt wyznacza płaszczyznę. Suma kwadratów odległości punktu od kilku płaszczyzn to wielomian drugiego stopnia, więc mieści się w jednej małej symetrycznej
   macierzy - **kwadryce**. Wierzchołek dostaje sumę kwadryk swoich trójkątów.
2. Zwinięcie krawędzi `a→b` usuwa jeden wierzchołek i dwa trójkąty. Jego koszt to wartość sumy kwadryk w miejscu `b`: jak daleko nowa powierzchnia odejdzie od starej.
3. Zwijamy najtańsze krawędzie jako pierwsze i zapamiętujemy błąd w jednostkach siatki.

Kwadryki Hoppe'a dokładają do kosztu zmianę normalnych, UV i ruchu kości, inaczej uproszczona twarz „pływałaby” po czaszce. Pasujące do siebie wierzchołki szwu
tekstury zwijają się razem, a na końcu trójkąty są układane pod pamięć podręczną wierzchołków (Tipsify).

**Uproszczone siatki modeli glTF (niewidoczne).** Postać z pliku ma 100-150 tys.
trójkątów, a karta liczyła je w G-Bufferze i w każdej z 4 kaskad cieni, także gdy
postać miała na ekranie 30 pikseli. `MeshManager::loadDetailedMesh` dokłada do
siatki do 3 prostszych wersji (`core/mesh_simplify.h` - zwijanie krawędzi z
kwadrykami błędu). Wersje używają tych samych wierzchołków, różnią się tylko
fragmentem bufora indeksów (`MeshDetailLevel`: `firstIndex`, `indexCount`) - dlatego
działają też z kośćmi. Każda zna swój błąd w jednostkach siatki:

* wersje na ekran (`MeshDetail::look`) liczą do błędu kształt, ruch kości, przesunięcie
  tekstury i zmianę normalnych; szwów tekstury nie wolno im ruszyć,
* wersje do cieni pełnych obiektów (`MeshDetail::shape`) powstają z samego kształtu
  (`shapeOnly`: wierzchołki w tym samym miejscu sklejone, bez UV i normalnych).
  Goblin ma tyle szwów, że na ekran schodzi z 99 do 50 tys. trójkątów, a do cieni do 3 tys.

Obiekt z dziurami z alfy potrzebuje w cieniu UV, więc bierze tam wersje na ekran. Luźne
kartki (liście) zostają nietknięte (`freezeCards`) - rozrzedza je LOD drzew.

`detailRange` (`render/mesh_detail.h`) bierze najprostszą wersję, której błąd jest
mniejszy niż pół piksela w miejscu, gdzie stoi obiekt; w mapie cieni liczy się
teksel tej kaskady, więc w dalekich kaskadach siatki są najprostsze. Nie ma
odległości do ustawiania ani przejść. `ENGINE_MESH_DETAIL=<piksele>` zmienia próg,
0 - zawsze pełne siatki. Wyjątki: G-Buffer przy włączonym RT rysuje pełne siatki
(promienie trafiają w pełną siatkę BVH), a obiekty forward i teselowane zawsze.
Wersje liczą się w tle, ok. 0,5 s na postać; do tego czasu rysowana jest pełna siatka.

### Przy okazji: granice postaci i pełne obiekty

**Granice postaci z kośćmi.** Pudełko siatki w pozie spoczynkowej nic nie mówi o
postaci w ruchu, więc dawniej postać była rysowana zawsze, nawet za kamerą. Teraz
`GltfSkinnedInstance::setJointMatrices` przekształca macierzami kości pudełka
wierzchołków każdej kości (`JointBounds`) i bierze ich sumę. Wierzchołek jest średnią
ważoną swoich położeń w układach kości, więc zawsze leży w środku.

**Pełne obiekty bez testu alfy.** Materiał glTF `OPAQUE` pomija alfę tekstury
(`GltfTextureRef::ignoreAlpha`) - pliki często mają zero w nieużywanych miejscach atlasu. `discard` w shaderze każe karcie czekać z zapisem
głębokości na koniec shadera pikseli. Obiekty bez dziur z alfy (`alphaTested`) idą
więc osobnymi potokami: w G-Bufferze `gbufferOpaquePipeline_`
(`fragmentOpaqueMain`), w cieniach w ogóle bez shadera pikseli (`ShadowPipelines`).
Tylne ściany materiału dwustronnego rysujemy tylko, gdy da się je zobaczyć
(`backFacesVisible`): zamknięta bryła (`isClosedMesh`) ich nie potrzebuje.

## LOD drzew

**Poziomy szczegółów (LOD).** `MeshComponent::lods` to lista `{meshName,
fromDistance}`: od tej odległości kamery od początku układu obiektu paczka bierze
uproszczoną siatkę (pusta nazwa - obiektu dalej nie rysujemy). Wybiera
`collectRenderPackets` w ekstrakcji, więc ekran i mapy cieni dostają ten sam
poziom. `CameraExtractionSystem` działa przed `RenderExtractionSystem` - pozycja
kamery jest z tej samej klatki. Siatki poziomów buduje `buildMeshLod`
(`core/mesh_lod.h`): małe kawałki siatki (kartki liści) są przerzedzane i
powiększane o 1/sqrt(ułamka), duże - grupowane w komórkach (wierzchołki komórki
zlewają się w jeden, drobne gałązki znikają). Dla modeli statycznych:
`addStaticModelLods(engine, model, poziomy)` (`object/static_model.h`) - potem
`spawnStaticModel` kopiuje poziomy do komponentów. `ENGINE_LOD=0` - zawsze pełne
siatki, `ENGINE_LOD_SCALE=<x>` - mnożnik odległości.

**Skąd 1/√ułamka?** Gdy z czterech kartek zostaje jedna, musi zakryć cztery razy większą powierzchnię, czyli mieć dwa razy dłuższy bok - inaczej korona
łysieje z odległością.

Przejście między poziomami jest płynne: w strefie wokół granicy
(`lodFadeFraction`, 15% odległości) `collectRenderPackets` wysyła obie siatki -
znikającą z `lodFade = -t`, pojawiającą się z `lodFade = t` (t = postęp 0..1,
zaokrąglony do 1/32, żeby paczki dalej łączyły się instancingiem). Shader
G-Buffera pyta `lodFadeHides(SV_Position.xy, lodFade)` (`shared/object/lod_fade.slang`) i odrzuca piksel jednym
`discard` razem z progiem alfy (dwa osobne zawieszały kartę Intel Gen9): ten sam
szum piksela dla obu poziomów, więc piksel należy dokładnie do jednego z nich.
Cień rzuca tylko jeden poziom (przełączenie przy t = 0,5). `ENGINE_LOD_FADE=0` -
przeskok.

## Impostory

**Impostory** (`object/impostor.h`). Ostatni poziom LOD drzewa może być impostorem: 13 prostokątów z obrazem modelu
widzianego z 13 kierunków (6 z boku co 60°, 6 z ukosa 45° nad poziomem, 1 z góry). `addStaticModelImpostor` wypieka atlas
4 x 4 klatek: `Renderer::bakeImpostor` (`renderer_impostor_bake.cpp`, shader `impostor_bake`) rysuje model rzutem
prostokątnym do każdej klatki - kolor z alfą i normalną w układzie klatki (x w prawo, y w górę, z do patrzącego; tak samo
czyta ją `perturbNormal` płaskiego prostokąta). Żeby daleki las wyglądał jak z modeli, ważne są cztery rzeczy:

* **Widać tylko jeden prostokąt** - zwrócony do patrzącego. Każdy obraz zawiera całe drzewo, więc wszystkie naraz dają koronę
  2-3 razy gęstszą i kilka pni. Wybór robi `shared/object/impostor_cards.slang`: w G-Bufferze wg kamery (między sąsiednimi
  kierunkami przejście ditheringiem), w mapie cieni wg światła, w RT wg promienia (`acceptCandidate`). Zbędne prostokąty
  odpadają w shaderze wierzchołków. Materiał oznacza `Material::impostorCards`.
* **Mipmapy losowane, nie uśredniane** (`impostorMips`): piksel to jeden z czterech pikseli poprzedniego poziomu, ten sam w
  atlasie koloru i normalnych. Średnia skleja liście w plamy i wyrównuje ich normalne - znikają prześwity i połysk. Shader
  czyta atlas bez filtrowania (`shared/object/impostor_texel.slang`).
* **Normalne jak w G-Bufferze**: tylna strona trójkąta odwrócona wg `SV_IsFrontFace`, a nie zawsze do patrzącego.
* **Ten sam sampler co w grze** (element 0 tablicy bindless): inne mipmapy liści to po progu alfy inna gęstość korony.

`loadTextureFromRgba8Mips` wgrywa gotowy łańcuch. Poziom LOD może mieć własny materiał (`MeshLod::material`), więc działają
instancing, przejście LOD i oświetlenie deferred. `ENGINE_IMPOSTOR_DUMP=<katalog>` - atlasy do PNG. Porównanie z modelem:
ten sam zrzut z `ENGINE_LOD=0` (pełne modele) i `ENGINE_LOD_SCALE=0.01` (same impostory). Bufory odczytu GPU -> CPU:
`VulkanBuffer` z `HOST_CACHED` (pamięć write-combined czytała się 650 ms na 8 MB).

Gotowy zestaw dla drzew to `addTreeLods(engine, model, wysokość)`: połowa liści od 5,5 wysokości drzewa, impostor od 11.
Odległość liczymy w wysokościach, bo o widocznych szczegółach decyduje rozmiar na ekranie.

Cienie materiałów dwustronnych (liście, impostory) mają próg alfy jak G-Buffer
(próg alfy materiału), nie tylko przezroczyste. O tym, czy obiekt ma test alfy w mapach cieni i w BVH, decyduje
`alphaTested` (renderer_shadow_pass.cpp): przezroczysty, dwustronny, alfa koloru materiału < 1 albo tekstura
z przezroczystymi tekselami (alfa < 250 - sprawdzane przy wczytaniu; BC1 z alfą, BC2/3/7 zawsze) - ta sama alfa
tekstury x alfa koloru co odrzucanie w G-Bufferze.

## Dlaczego tak

| Zagadnienie | Wybór | Alternatywy |
|---|---|---|
| kryterium | błąd w pikselach (modele), wysokości drzewa (las) | stałe odległości w metrach: trzeba je dobierać do każdego modelu i rozdzielczości |
| przejście | dithering (piksele dwóch siatek się dopełniają) | mieszanie alfą: wymaga sortowania i nie działa w G-Bufferze; przeskok: widoczne „pyknięcie” |
| liście | przerzedzanie kartek + impostor | zwijanie krawędzi: osobne kartki nie mają wspólnych krawędzi, więc nie ma czego zwijać |
| impostor | 13 gotowych widoków, widać jeden | jeden obrazek obracany do kamery: obraca się razem z graczem; ośmiościenny atlas (octahedral): płynniejszy obrót, ale trzy odczyty i więcej pamięci |
| wersje siatek | fragmenty jednego bufora indeksów | osobne siatki: kopie wierzchołków i danych kości |
| klastry (Nanite) | - | najlepsze przy milionach trójkątów, ale wymaga własnego rasteryzatora i strumieniowania |

Mipmapy losowane zamiast uśrednianych, jeden widoczny prostokąt i normalne jak w G-Bufferze to poprawki znalezione przy porównaniu zrzutów, a nie z książki:
bez nich daleki las był gęstszy i ciemniejszy od bliskiego.

## Koszt i ograniczenia

* Uproszczone wersje liczą się w tle ok. 0,5 s na postać; do tego czasu rysuje się pełna siatka.
* Przy włączonym śledzeniu promieni G-Buffer zostaje pełny - promień trafia w pełną siatkę.
* Impostor nie reaguje na wiatr, a z odległości mniejszej niż kilka wysokości drzewa widać, że jest płaski.

## Zobacz sam

1. Ten sam widok lasu z `ENGINE_LOD=0`, `ENGINE_LOD_SCALE=0.01` (same impostory) i domyślnie; statystyka `trójk.` w `ENGINE_GPU_PROFILE=1`.
2. `ENGINE_LOD_FADE=0`: przejdź obok drzew i szukaj przeskoków.
3. `ENGINE_MESH_DETAIL=8`: tak wygląda dopuszczalny błąd 8 pikseli.
4. `ENGINE_IMPOSTOR_DUMP=/tmp/atlas`: obejrzyj wypieczone obrazy.

Literatura: M. Garland, P. Heckbert, *Surface Simplification Using Quadric Error Metrics* (1997); H. Hoppe, *New Quadric Metric for Simplifying Meshes with
Appearance Attributes* (1999).

---

← [Odrzucanie, sortowanie i instancing](10_odrzucanie_i_instancing.md) · [Spis treści](../README.md) · [Materiały, potoki i shadery](12_materialy.md) →
