# Wykrywanie kolizji: od drzewa AABB do punktów kontaktu

Pliki: `engine/physics/aabb_tree.*`, `collision.*`, `gjk.*`, `convex_hull.*`, `triangle_mesh.*`, `compound_shape.*`. Testy: `physics_tests`.

## W skrócie

Tysiąc skrzyń to pół miliona par. **Faza szeroka** odrzuca prawie wszystkie tanim testem pudełek, a **faza wąska** liczy dla reszty dokładną normalną i do 4 punktów styku. Najwięcej zysku dało nie przyspieszenie testów, tylko
ich niepowtarzanie: trwała lista par i pamięć wyniku dla skrzyń, które stoją.

| Etap | Dostaje | Oddaje |
|---|---|---|
| drzewo AABB | wszystkie ciała | pary, których pudełka się przecinają |
| test pary (SAT, GJK, wzory dla kul) | dwa kształty | normalna i głębokość |
| obcinanie ścian | dwie stykające się ściany | do 4 punktów kontaktu |
| pamięć kolizji | wynik sprzed chwili | ten sam wynik, przesunięty z ciałami |

## Faza szeroka

**Drzewo AABB (BVH, `aabb_tree.h`).** Liście to ciała z ich prostopadłościanami otaczającymi, węzły wewnętrzne -
prostopadłościany obejmujące oba poddrzewa. Zapytanie "co przecina ten AABB / ten promień" schodzi tylko do gałęzi,
które przecina - ok. log N węzłów zamiast N ciał. Wstawianie wybiera miejsce najmniejszego przyrostu powierzchni
(heurystyka SAH: koszt zapytania rośnie z powierzchnią węzłów), obroty jak w drzewie AVL trzymają wysokość ~2 log2 N
(1000 liści - wysokość 12). Ruchome ciała mają "gruby" AABB z zapasem (część grubości ciała + droga w kierunku ruchu):
dopóki prawdziwy AABB mieści się w grubym, liść się nie zmienia. Z drzewa korzystają faza szeroka i wszystkie
zapytania (`raycast` - przechodzenie promieniem z obcinaniem do najbliższego trafienia, `shapeCast`, `penetrations`,
`overlapSphere`, CCD). Ten sam algorytm co `b2DynamicTree` w Box2D.

**Szeroka kopia drzewa do zapytań (BVH 4-kierunkowe, SIMD).** Drzewo binarne łatwo zmieniać, ale zapytanie skacze
po pamięci: jeden węzeł = jedno pudło, węzły rozrzucone w tablicy w kolejności wstawiania. `AabbTree::prepareQueries()`
spłaszcza je do węzłów `WideNode` po 4 dzieci: węzeł szeroki zbiera potomków węzła binarnego, rozwijając zawsze
wewnętrznego o największej powierzchni, aż będzie ich 4. Pudła dzieci leżą kolumnami (`loX[4]`, `loY[4]`, ...), więc
jedna instrukcja SSE porównuje tę samą współrzędną czterech pudeł, a `_mm_movemask_ps` daje maskę trafionych.
Węzeł ma 128 bajtów (dwie linie pamięci podręcznej), drzewo jest dwa razy płytsze, a węzły leżą w kolejności
schodzenia. Pudła są kopiowane z drzewa binarnego, więc zbiór wyników jest identyczny - zmienia się tylko kolejność.
Promień odwiedza trafione dzieci od najbliższego (stos z odległością wejścia - pudło dalsze niż skrócone `maxT`
odpada bez ponownego testu). Pomiar (pudła 0,8 m, ok. 1-2 trafienia na zapytanie):

| Liście | zapytanie: binarne -> szerokie | promień | przebudowa kopii |
|---|---|---|---|
| 1 000 | 310 -> 76 ns | 710 -> 243 ns | 16 µs |
| 20 000 | 1061 -> 257 ns | 2784 -> 850 ns | 480 µs |
| 100 000 | 2526 -> 498 ns | 5159 -> 1402 ns | ok. 7 ms (pierwsza) |

Każda zmiana drzewa (`insert`/`remove`/`move`, który przebudował liść) unieważnia kopię - do następnego
`prepareQueries()` zapytania idą drzewem binarnym, z tym samym wynikiem. Przebudowa kosztuje ok. 20 ns na liść,
więc woła ją ten, kto wie, ile zapytań nadchodzi: siatka trójkątów raz po zbudowaniu, tłum (`Crowd`) przed
rozpychaniem (zapytanie na każdego agenta) i po nim (`forEachNear` gry), faza szeroka w `updateBroadPairs`, gdy
przebudowanych ciał jest co najmniej 1/16 wszystkich (po wstawieniu ciał, duży ruch - inaczej kilkanaście zapytań
nie zwróci kosztu przebudowy). `prepareQueries` nie wolno wołać równolegle z zapytaniami. W kroku fizyki zysk jest
niemierzalny (faza szeroka po trwałej liście par i tak jest tania), w Osadnikach (1000 osadników) rozpychanie
0,065 -> 0,06 ms na klatkę; najwięcej dostają promienie po dużych siatkach trójkątów i gry z wieloma zapytaniami.

**Trwała lista par zamiast zapytań w każdym podkroku.** Dawniej każde ruchome ciało w każdym podkroku pytało drzewo
o sąsiadów. W stosie 1500 ciał to 6000 zapytań na klatkę po ok. 2 µs (w gęstym stosie grube AABB węzłów nachodzą
na siebie, więc zapytanie schodzi do wielu gałęzi), a każdą parę dwóch ruchomych ciał znajdowano dwa razy. Razem
ok. 15 ms na klatkę, choć sama faza wąska to 5 ms. Spostrzeżenie (Box2D: "move buffer"): para grubych AABB może
się pojawić tylko wtedy, gdy któryś z nich się zmienił, a gruby AABB zmienia się rzadko - w tym stosie u kilkunastu
ciał na klatkę. Dlatego `broadPairs_` trzyma posortowaną listę par, których grube AABB się przecinają.
O nowe pary pytają drzewo tylko ciała, których liść się przebudował (`movedProxies_`: nowe ciało, `tree_.move` zwróciło
true, zmiana typu). Przy przeglądzie listy w każdym podkroku wypadają pary z martwym ciałem albo rozłącznymi grubymi
AABB, a do fazy wąskiej idą te, w których jedno ciało jest aktywne i przecinają się dokładne AABB. Zbiór par jest
dokładnie taki sam jak ze starych zapytań (gruby AABB zawiera dokładny), tylko w innej, stałej kolejności.
Zapytania, przegląd i faza wąska działają na wątkach w paczkach o stałym rozmiarze, a worki paczek scalamy
po kolei - wynik jest bit w bit ten sam na jednym wątku i na wielu (test `broadphasePairs`).
Stos 1500 kul, kapsuł i pudeł, jeden wątek: detekcja 18,8 -> 6 ms, krok 21,7 -> 11,5 ms.

## Faza wąska: pudła

**Pudło-pudło: SAT na macierzy cosinusów.** 15 osi (3 ściany A, 3 ściany B, 9 iloczynów krawędzi) korzysta z tych
samych liczb: `R[i][j] = a_i . b_j` i odstępu środków w układzie A. Rzut pudła na oś to wtedy kilka mnożeń przez `|R|`
(np. oś ściany A nr i: `hB0 |R[i][0]| + hB1 |R[i][1]| + hB2 |R[i][2]|`), a nie 6 iloczynów skalarnych ("Real-Time Collision
Detection", 4.4). Gdy wygrywa oś krawędź-krawędź `a_i x b_j`, punkt kontaktu to środek między najbliższymi punktami tych
dwóch krawędzi. Obcinanie ściany padającej (Sutherland-Hodgman) działa na tablicy 12 punktów - czworokąt po czterech
obcięciach ma najwyżej 8 wierzchołków, więc alokacje nie są potrzebne. Para: 635 -> 328 ns.

**Punkty kontaktu pudło-pudło: obcinanie ścian.** Gdy SAT wybierze oś ściany, ściana pudła prostopadła do
normalnej jest *ścianą odniesienia*, a najbardziej przeciwna ściana drugiego pudła - *ścianą padającą*. Czworokąt
ściany padającej obcinamy czterema płaszczyznami boków ściany odniesienia (Sutherland-Hodgman, z małą tolerancją
- narożnik leżący dokładnie na granicy nie może zginąć przez błąd zaokrąglenia), a punkty pod ścianą odniesienia
są kontaktami. Z większej liczby zostają 4 o największej podstawie (najgłębszy, najdalszy od niego, najdalszy od
ich prostej z każdej strony). Lekko przechylona skrzynia ma więc nadal 4 punkty podparcia - przy prostym "wierzchołki
wewnątrz drugiego pudła" zostawały 2-3 i wysoki stos się walił.

**Pamięć kolizji par (`contactCaching`).** Faza wąska to największy koszt kroku przy skrzyniach: pełny test pudło-pudło
(SAT + obcinanie ściany + wybór 4 punktów) to ok. 350 ns, a w ścianie 600 skrzyń jest ok. 1700 par w każdym z 4 podkroków.
Wynik testu zależy jednak tylko od dwóch kształtów i położenia B względem A, a leżąca skrzynia drga o ułamki milimetra.
Po pełnym teście zapamiętujemy więc (w `SolverContact::cache`) położenie i obrót B w układzie A, normalną w układzie A
i każdy punkt jako dwa zaczepienia: punkt na powierzchni A w układzie A i punkt na powierzchni B w układzie B (punkt
manifoldu leży w połowie przenikania, więc zaczepienia to punkt +- pół głębokości wzdłuż normalnej). W kolejnym podkroku
para, która względem tamtej chwili przesunęła się mniej niż o 5 mm i obróciła mniej niż o 0,01 rad, nie liczy testu:
zaczepienia przenosimy do świata z bieżącymi położeniami ciał, a głębokość to `dot(pA - pB, n)`. Ciała, które się
zbliżą, mają głębszy kontakt, rozsuwające się - płytszy albo żaden (odstęp większy niż zapas spekulacyjny).
Porównujemy zawsze z chwilą PEŁNEGO testu, więc przybliżenie nie narasta z podkroku na podkrok. Dodatkowo pełny test
wraca co 4 podkroki: z punktami zamrożonymi na dłużej leżące na sobie skrzynie powoli spychały ścianę w bok (22 cm w 5 s
przy 30 rzędach) - ta sama obserwacja stoi za liczeniem kolizji raz na krok w Box2D v3. Ściana: krok 7,2 -> 5,8 ms.
Odrzucone: obcinanie ściany w układzie 2D ściany odniesienia (jak Box2D) - zysku nie było, bo koszt obcinania to
rozgałęzienia zależne od danych (narożniki skrzyń leżą dokładnie na granicach obcinania), a nie arytmetyka.

## Faza wąska: inne kształty

**GJK i SAT.** Bryła wypukła = rdzeń + promień (kula = punkt + r, kapsuła = odcinek + r, pudło i otoczka - wierzchołki,
r = 0). GJK potrzebuje od bryły tylko punktu podparcia (najdalszego w kierunku) i szuka w różnicy Minkowskiego A - B
punktu najbliższego początkowi przez coraz mniejsze sympleksy - daje odległość rdzeni i najbliższe punkty; odległość
mniejsza od sumy promieni = kontakt (kula na otoczce). Gdy rdzenie się przenikają (dwa wielościany zawsze, gdy się
dotykają), głębokość liczy SAT: osie = normalne ścian obu brył i iloczyny kierunków ich krawędzi (otoczka pamięta
różne kierunki krawędzi - sześcian ma 12 krawędzi, ale 3 kierunki). Oś najmniejszego nałożenia to normalna, punkty -
z obcięcia ściany jednej bryły bokami ściany drugiej (jak pudło-pudło), a przy osi krawędziowej - punkt między
krawędziami. Ogólny algorytm głębokości EPA okazał się niestabilny dla brył bardzo różnej wielkości (podłoga 100 m
i kamień 1 m dawały normalną "w bok") - SAT jest dokładny i prosty, kosztem czasu dla otoczek z wieloma krawędziami.

**Otoczka wypukła (`ShapeType::Convex`).** Budowa przyrostowa: czworościan z 4 skrajnych punktów, potem każdy punkt
na zewnątrz - ściany, które "widzi" (punkt przed ich płaszczyzną), znikają, a krawędzie na granicy widocznych
(horyzont - krawędź, której sąsiednia ściana nie jest widoczna) łączymy z nowym punktem. Trójkąty jednej płaszczyzny
łączymy w wielokąt (otoczka 2D wierzchołków w płaszczyźnie) - kontakt "ściana na ścianie" potrzebuje całej ściany
sześcianu, nie połowy. Masa: wielościan dzielimy na czworościany (punkt wewnątrz + trójkąt ściany); objętość =
iloczyn mieszany / 6, środek masy - średnia ważona środków, tensor bezwładności z kowariancji czworościanu, potem
przesunięcie do środka masy (Steiner). Bierzemy przekątną tensora (przybliżenie).

**Kształt złożony (`ShapeType::Compound`).** Części (kształty wypukłe z położeniem i obrotem) poruszają się razem jak
jedno ciało. Masa części proporcjonalna do objętości, bezwładność całości = suma tensorów części obróconych do układu
bryły (`R * diag * R^T`) plus `m * (|d|^2 * 1 - d d^T)` dla części odsuniętej o d od środka masy (twierdzenie Steinera).
Kolizje - każda część osobno, więc jedna para ciał ma kilka manifoldów (`collideMulti`): stół stoi na 4 nogach i każda
noga ma własne punkty. Ciepły start szuka pasującego punktu we wszystkich zeszłych kontaktach pary o zgodnej normalnej.

**Siatka trójkątów (`ShapeType::Mesh`).** Nieruchoma powierzchnia o dowolnym kształcie - sama powierzchnia, bez
wnętrza i masy. Kształt wypukły przenosimy do układu siatki (odwrotny obrót ciała siatki), drzewo AABB nad trójkątami
daje kandydatów z AABB kształtu, a każdy trójkąt to osobny test: kula - najbliższy punkt trójkąta (obszary Woronoja
wierzchołków, krawędzi i wnętrza, Ericson 5.1.5), kapsuła - kule w końcach i w punkcie odcinka najbliższym trójkątowi,
pudło - SAT na 13 osiach (normalna trójkąta, 3 osie pudła, 9 iloczynów krawędzi); punkty to narożniki pudła za
płaszczyzną trójkąta nad jego wnętrzem i wierzchołki trójkąta wewnątrz pudła (głębokość = droga do wyjścia z pudła
wzdłuż normalnej). Kontakty z wielu trójkątów łączymy w grupy o podobnej normalnej - jeden manifold ma jedną
normalną, a skrzynia w rowku V dotyka dwóch zboczy naraz, więc dostaje dwa kontakty.
*Krawędzie wewnętrzne*: kula tocząca się po płaskiej siatce dotyka też krawędzi sąsiedniego trójkąta, a normalna
z krawędzi jest lekko przechylona - kula podskakuje na każdym szwie ("ghost collisions"). Gdy normalna z krawędzi
lub wierzchołka jest bliska normalnej ściany (kula nad trójkątem, a nie z jego boku), bierzemy normalną ściany.
Z boku (zewnętrzna krawędź schodka) normalna krawędzi zostaje.

## Szybkie ciała i zapytania

**CCD (ciągłe wykrywanie kolizji).** W kroku 1/60 s skrzynia lecąca 60 j./s przesuwa się o 1 j. - przez cieńszą
ścianę przeleci, bo w żadnym kroku się z nią nie przenika. Ciało, które w kroku przesunęło się o więcej niż połowę
swojej grubości (`shapeThickness`), rzucamy po przebytej drodze między ciałami statycznymi i kinematycznymi; przy
trafieniu zostaje w miejscu styku, a prędkość w głąb przeszkody zamienia się w odbicie.

**Rzut kształtu (`shapeCast`, `castShape`).** Kształt przesuwany o wektor: próbki co pół grubości cieńszego
kształtu (żaden nie przeskoczy przez drugi między próbkami), po pierwszej próbce z przenikaniem - bisekcja do
miejsca styku. Wolniejsze od wzorów dokładnych, ale jeden kod dla wszystkich par i terenu. Kształt, który na
starcie już się przenika, a ruch od przeszkody oddala, nie jest blokowany (da się z przeszkody wyjść).

Zapytania (kandydaci z drzewa AABB): `raycast` (kula i kapsuła - równanie kwadratowe, pudło - metoda płyt w układzie
pudła, teren - marsz i bisekcja), `overlapSphere`, zdarzenia zderzeń z prędkością uderzenia
(dźwięki). `PhysicsWorld` jest zwykłą wartością - gra RPG kopiuje cały świat razem z
fizyką do testów. Kąty dla `TransformComponent` z kwaternionu: `quaternionToEuler`.

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| dynamiczne drzewo AABB | siatka o stałej komórce | podłoga 100 m i kamyk 5 cm w jednym świecie; siatka wymaga podobnych rozmiarów |
| | sweep and prune (sortowanie wzdłuż osi) | przegrywa, gdy wiele ciał nakłada się w jednej osi, np. w stosie |
| SAT dla pudeł | GJK dla wszystkiego | dla dwóch pudeł 15 osi to stały, mały koszt, a normalna ściany jest dokładna |
| SAT dla głębokości otoczek | EPA | EPA dawał złą normalną przy bryłach bardzo różnej wielkości |
| kontakty spekulacyjne | same przenikające się pary | stos nie traci i nie odzyskuje kontaktów co klatkę |
| własny silnik | Jolt, Bullet, PhysX | cel projektu to nauka; gotowa biblioteka byłaby szybsza i lepiej sprawdzona, ale zamknęłaby temat w jednym wywołaniu |

## Zobacz sam

1. `PHYS_DEBUG=2 ./bin/12_physics_example`: szerokie („grube”) pudełka i kontakty. Kiedy pudełko śpiącej skrzyni się zmienia?
2. `PHYS_CACHE=0 PHYS_STRESS=600`: ile kosztuje faza wąska bez pamięci par?
3. Wyłącz `continuousCollision` i wystrzel kulę w cienką ścianę.

---

← [Fizyka od podstaw - lekcja na kodzie silnika](01_lekcja_ciala_sztywne.md) · [Spis treści](../README.md) · [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md) →
