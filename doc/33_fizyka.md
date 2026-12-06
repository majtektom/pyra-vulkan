# Fizyka od podstaw - lekcja na kodzie silnika

Ten rozdział jest **lekcją**: prowadzi od pojęć (ciało, krok, kolizja, impuls) do kodu w `engine/physics/`
i przykładu `examples/12_physics`. Szczegóły implementacji i pomiary (drzewo AABB, SIMD, kolorowanie, pamięć
kolizji par) są w [29_algorytmy_silnika.md, rozdz. 11](29_algorytmy_silnika.md#11-fizyka-ciał-sztywnych-kontakty-i-impulsy-sekwencyjne) -
tu odsyłamy do nich, zamiast powtarzać. Nowe są tu dwa tematy, których tam nie ma: **liny i tkaniny XPBD**
oraz **rozpad brył Voronoi**.

Czytaj z otwartym kodem: każda funkcja w `engine/physics/` ma komentarz "co i po co", a trudniejsze fragmenty
(np. `solveRow`, `PhysicsWorld::step`, GJK) są objaśnione w środku.

---

## 1. Ciało sztywne: co trzeba pamiętać

Ciało sztywne nie zmienia kształtu - wystarczy znać jego **położenie środka masy** `x`, **orientację** `q`
(kwaternion), **prędkość liniową** `v` i **prędkość kątową** `w`. Do tego stałe: masa `m` i tensor bezwładności `I`
(jak trudno obrócić ciało wokół każdej osi).

W kodzie: `RigidBody` (`physics_types.h`). Silnik trzyma **odwrotności**: `invMass = 1/m`, `invInertiaLocal`.
Dzięki temu ciało nieruchome (ściana) ma po prostu `invMass = 0` - każdy wzór "impuls / masa" daje 0 bez `if`-ów.

Tensor bezwładności w świecie: `I_świat^-1 = R * I_lokalny^-1 * R^T` (R - macierz obrotu z `q`). Liczony raz na
zmianę orientacji (`invInertiaWorld`), bo solver używa go setki razy na krok.

Rodzaje ciał (`BodyType`):

| Typ | Kto je porusza | Masa w solverze | Przykład |
|---|---|---|---|
| `Static` | nikt | nieskończona | podłoga, ściany |
| `Kinematic` | gra ustawia prędkość/pozycję | nieskończona (pcha, ale nie da się popchnąć) | postać gracza w 11_rpg |
| `Dynamic` | siły i zderzenia | `mass` z `BodyDesc` | skrzynie, kule |

```cpp
BodyDesc crate;                       // pola po nazwach, reszta domyślna
crate.shape = Shape::box({0.5f, 0.5f, 0.5f});   // POŁOWY wymiarów
crate.position = {0, 3, 0};
crate.mass = 20.0f;
BodyId id = world.createBody(crate);
world.step(dt);                       // co klatkę; świat sam dzieli czas na kroki 1/60 s
```

## 2. Krok czasu: dlaczego stały i dlaczego podkroki

**Całkowanie** to przejście od stanu "teraz" do stanu "za chwilę h". Silnik używa *półjawnego Eulera*
(symplectic Euler): najpierw prędkość, potem położenie nową prędkością:

```
v += (F / m) * h          // siły (grawitacja, opór) zmieniają prędkość
x += v * h                // położenie nową prędkością - stabilniej niż starą
q += 0,5 * h * (w, 0) * q // obrót: pochodna kwaternionu, potem normalizacja
```

Dlaczego **stały** krok 1/60 s (`PhysicsWorld::kFixedStep`)? Wynik symulacji zależy od długości kroku. Przy
zmiennym kroku ta sama gra na szybkim i wolnym komputerze dawałaby inne wyniki (a testy byłyby losowe). `step(dt)`
zbiera czas w akumulatorze i robi tyle kroków po 1/60 s, ile się zmieści - reszta czeka na następną klatkę.

Dlaczego **podkroki** (4 po 1/240 s, w każdym 3 iteracje solvera)? Wieża skrzyń przy jednym kroku i wielu
iteracjach chwiała się - mniejszy krok zmniejsza błąd każdego przejścia. Pomiary i uzasadnienie: rozdz. 29, akapit
"Podkroki zamiast wielu iteracji".

## 3. Kolizje w dwóch fazach

Sprawdzenie każdej pary ciał to n² testów - przy 1000 ciał milion. Dlatego:

1. **Faza szeroka** - tanio odrzuca pary, które na pewno się nie dotykają. Każde ciało ma prostopadłościan
   otaczający (AABB), a **drzewo AABB** (`aabb_tree.h`) znajduje pary nachodzących na siebie pudełek w czasie
   ~n log n. Silnik trzyma trwałą listę par i pyta drzewo tylko o ciała, które się przesunęły.
2. **Faza wąska** - dokładny test pary (`collision.cpp`). Wynik to **manifold**: normalna kontaktu (od A do B)
   i do 4 punktów z głębokością przenikania.

Jak testować dwa kształty wypukłe:

- **Kula-kula**: odległość środków < suma promieni. Kapsuła to odcinek "obleczony" kulą - liczymy najbliższe
  punkty odcinków i wracamy do testu kul.
- **SAT** (*Separating Axis Theorem*, pudło-pudło): dwie bryły wypukłe są rozdzielone, jeśli istnieje oś, na której
  ich rzuty się nie nakładają. Dla dwóch pudeł wystarczy 15 osi. Oś najmniejszego nałożenia = normalna kontaktu.
- **GJK** (`gjk.h`, otoczki i części złożone): szuka najbliższych punktów dwóch brył przez *różnicę Minkowskiego*
  A - B (wszystkie wektory a - b). Bryły się przenikają, gdy A - B zawiera początek układu. GJK buduje sympleks
  (punkt, odcinek, trójkąt, czworościan) coraz bliżej początku, pytając tylko o "najdalszy punkt bryły w kierunku d"
  (*support*). Gdy bryły już się przenikają, **EPA** rozdmuchuje sympleks do wielościanu i znajduje głębokość.

Kontakty są **spekulacyjne**: kształty powiększone o 2 cm dają punkty jeszcze przed dotknięciem (z ujemną głębokością
= odstępem). Solver pozwala zbliżyć się najwyżej o ten odstęp - szybka skrzynia zatrzyma się na ścianie, zamiast
w nią wjechać.

## 4. Solver: impulsy zamiast sił

Kontakt to warunek "**ciała nie zbliżają się w punkcie styku**": prędkość względna wzdłuż normalnej `vn >= 0`.
Zamiast liczyć siły nacisku, solver dodaje **impulsy** (natychmiastowe zmiany pędu) tak, by warunek był spełniony.

Dla jednego punktu (r_A, r_B - wektory od środków mas do punktu, n - normalna):

```
vn = n · (vB + wB × rB - vA - wA × rA)              // prędkość zbliżania w punkcie
masa efektywna  k = 1/mA + 1/mB + n·[(IA^-1 (rA×n)) × rA] + n·[(IB^-1 (rB×n)) × rB]
impuls          λ = -vn / k                         // ile pędu trzeba, by vn = 0
suma            P = max(P + λ, 0) ; λ = P - P_stare  // kontakt tylko pcha, nigdy nie ciągnie
vA -= λ n / mA,  wA -= IA^-1 (rA × λn)  (B - z plusem)
```

`k` mówi, "jak bardzo ustępuje" para w tym punkcie: przy krawędzi skrzyni łatwiej ją obrócić niż przesunąć.
Najważniejszy trik to **obcinanie sumy** (`max(P + λ, 0)`), nie pojedynczego impulsu: w kolejnych iteracjach
impuls może się "cofnąć", jeśli wcześniej przesadził - dzięki temu stos skrzyń się uspokaja.

**Sequential Impulses** (*Gauss-Seidel*): kontakty poprawiamy po kolei, każdy widzi już zmiany poprzednich. Kilka
przejść po wszystkich kontaktach zbiega do rozwiązania całego układu. **Tarcie** to taki sam wiersz w kierunku
stycznym, z sumą ograniczoną do `|P_t| <= μ * P_n` (stożek Coulomba). **Odbicie**: cel `vn >= -e * vn_przed`.

**Ciepły start**: skrzynia leżąca na ziemi potrzebuje co krok prawie tego samego impulsu. Solver zaczyna więc od
sum z poprzedniego kroku - zbiega w 1-2 iteracjach zamiast kilkunastu.

**Split impulse** (`physics_world.cpp`): impulsy zatrzymują zbliżanie, ale nie usuwają przenikania, które już jest.
Gdyby rozsuwać ciała zwykłą prędkością, zostałaby ona po korekcie i skrzynia "odskakiwałaby" od podłogi. Dlatego
osobne *pseudo-prędkości* rozsuwają przenikanie tylko przy całkowaniu położenia i znikają po podkroku - korekta nie
dodaje energii.

Przeguby (`createJoint`, `JointType`) to te same "wiersze" z innym kierunkiem i innym celem: przegub kulowy trzyma
razem punkty dwóch ciał (3 wiersze), zawias dodatkowo blokuje 2 kierunki obrotu, lina pilnuje tylko maksymalnej
odległości (`rope = true`: jak kontakt - luźna lina nie działa). Funkcja `solveRow` w `physics_world.cpp` rozwiązuje jeden taki wiersz.

## 5. Usypianie, wyspy, CCD - w skrócie

- **Usypianie**: ciało wolniejsze od progu przez 0,5 s nie jest liczone. Budzi je impuls albo ruchomy sąsiad.
- **Wyspy**: ciała połączone kontaktami/przegubami tworzą wyspę (union-find). Wyspa zasypia tylko w całości
  i może być liczona na osobnym wątku.
- **CCD** (*ciągłe wykrywanie kolizji*): szybki pocisk w jednym kroku przeskoczyłby cienką ścianę. Dla szybkich ciał
  silnik sprawdza całą drogę w kroku (`continuousCollision`).

Szczegóły, kolorowanie grafu kontaktów (solver na wątkach) i SIMD: rozdz. 29.

## 6. Liny i tkaniny: XPBD (`cloth.h`)

Tkanina to siatka **cząstek** (punktów z masą) połączonych **więzami odległości**. Można by je łączyć sprężynami
(siła ~ rozciągnięcie), ale sztywna sprężyna wymaga bardzo małego kroku - inaczej "wybucha". **XPBD**
(*Extended Position Based Dynamics*) poprawia od razu **położenia**:

```
1. przewidywanie:  v += (g + wiatr/opór) * h ;  x_stare = x ;  x += v * h
2. dla każdego więzu C = |x1 - x2| - L  (o ile jest za długi/za krótki):
       α̃ = α / h²                         α - podatność [m/N]: 0 = nierozciągliwy
       Δλ = -C / (w1 + w2 + α̃)            w = 1/masa (przypięta cząstka: w = 0)
       x1 += w1 * Δλ * n ;  x2 -= w2 * Δλ * n      n - kierunek od x2 do x1
3. prędkość z przesunięcia:  v = (x - x_stare) / h
```

Dlaczego to działa: więz przesuwa oba końce wzdłuż łączącej je linii, lżejszy bardziej (tak samo jak impulsy
w rozdz. 4 dzieli się wg mas). Podatność `α` zamienia twardy więz w miękką sprężynę o **sztywności niezależnej od
kroku i liczby iteracji** - to jest "X" w XPBD; zwykłe PBD miękło przy większej liczbie iteracji.

**Małe kroki** (*small steps*, Müller i in. 2019): zamiast jednego kroku z 30 iteracjami - 32 kroki z jedną
iteracją (`ClothSettings::substeps`). Błąd maleje szybciej z długością kroku niż z liczbą iteracji. Pomiar
z komentarza w kodzie: hamak ze skrzynią 5 kg przy 6 krokach - skrzynia przelatuje, 16 - drga ±3 cm, 32 - leży.
Flaga i lina wystarczą 12-16.

Rodzaje więzów tkaniny (`Kind`): **rozciąganie** (sąsiedzi w siatce, `stretchCompliance = 0`), **ścinanie**
(przekątne, trochę miękkie) i **zginanie** (co druga cząstka, miękkie - materiał fałduje się zamiast łamać).

**Sprzężenie z bryłami** - najtrudniejsza część:

- *Zderzenia*: raz na klatkę każda cząstka pyta świat (`PhysicsWorld::penetrations` - kula cząstki powiększona
  o drogę w tej klatce) i każde trafienie zamienia w **płaszczyznę**, której cząstka nie przekroczy w żadnym małym
  kroku. Płaszczyzna ciała ruchomego płynie z jego prędkością.
- *Dwustronność*: gdy cząstka naciska na ciało dynamiczne, ciało dostaje przeciwny impuls. Ile "ustępuje" ciało,
  mówi jego **masa uogólniona** w punkcie: `1/m + (r × n) · I^-1 (r × n)` (`bodyInverseMass` w `cloth.cpp`) -
  dokładnie ten sam składnik co w masie efektywnej kontaktu. Tak hamak łapie skrzynię, a skrzynia naciąga hamak.
- *Bez odbijania*: korekta położenia zamienia się w kroku 3 w prędkość - cząstka i skrzynia "odskakiwałyby" od
  siebie i energia rosłaby. Dlatego po każdym kroku prędkość rozdzielania aktywnego kontaktu jest zerowana
  (zderzenie niesprężyste, `contactVelocities`).

**Kolejność w grze**: `cloth.step(dt, world)` **przed** `world.step(dt)` - impulsy tkaniny zmieniają prędkości ciał,
które świat zaraz przecałkuje.

```cpp
Cloth flag = Cloth::sheet(róg, {2.2f, 0, 0}, {0, -1.4f, 0}, 18, 12, 0.5f);   // 18 x 12 cząstek, 0,5 kg
for (int j = 0; j < flag.rows(); ++j) flag.pin(flag.index(0, j), flag.position(flag.index(0, j)));   // przy maszcie
flag.settings().wind = {6, 0, 0};
// co klatkę:
flag.step(dt, world);  world.step(dt);
meshes->updateMesh("flaga", siatkaZ(flag.positions(), flag.triangles()));      // siatka zmieniana co klatkę
```

Chwyt myszą (12_physics, prawy przycisk): `raycast` znajduje cząstkę pod kursorem, `grab`/`moveGrab` ciągną ją
**miękkim** więzem do punktu (`grabCompliance`) - siła rośnie z odległością jak sprężyna, więc przypiętą flagę da
się naciągnąć, ale nie wyrwać z zaczepów.

**Ograniczenia**: brak zderzeń tkaniny z samą sobą; ciało podtrzymywane przez tkaninę nie zasypia; koszt rośnie
z `substeps` x liczba więzów.

## 7. Rozpad brył: komórki Voronoi (`fracture.h`)

Jak rozbić kamień na wiarygodne odłamki? **Diagram Voronoi**: losujemy wewnątrz bryły punkty-**zarodki**. Komórka
zarodka to wszystkie punkty bryły, którym ten zarodek jest najbliższy. Komórki wypełniają bryłę bez szczelin
i bez nakładania - idealne odłamki.

Jak policzyć komórkę? Zaczynamy od **całej bryły** i obcinamy ją **płaszczyzną dwusieczną** z każdym innym
zarodkiem ("połowa drogi między mną a sąsiadem", normalna wzdłuż różnicy zarodków). Kluczowa obserwacja:
**bryła wypukła obcięta płaszczyzną jest dalej wypukła** - więc każdy odłamek jest otoczką wypukłą (`ConvexHull`),
zwykłym kształtem fizyki, który toczy się i leży jak kamień (GJK z rozdz. 3 obsłuży go bez zmian).

Obcinanie wielościanu płaszczyzną (`fracture.cpp`): każdą ścianę-wielokąt przycinamy jak w algorytmie
**Sutherlanda-Hodgmana** (wierzchołki po dobrej stronie zostają, krawędź przecinająca płaszczyznę daje nowy
wierzchołek w punkcie przecięcia). Wszystkie punkty przecięcia leżą na płaszczyźnie - układamy je kątem wokół
ich środka i dostajemy nową ścianę: **przełom**. `FracturePiece::outerFace` pamięta, która ściana jest
powierzchnią bryły, a która przełomem (gra rysuje przełom jaśniej).

Żeby wyglądało naturalnie, część zarodków (`impactFraction` = 60%) skupia się przy miejscu uderzenia - tam odłamki
są drobne, dalej duże. Okruchy mniejsze niż `minVolumeFraction` bryły są pomijane.

**Zachowanie fizyki** (`fractureBody`): masa odłamka = masa bryły × jego objętość / objętość bryły (gęstość ta
sama); prędkość odłamka = prędkość **punktu** bryły, w którym leży jego środek (`v + w × r` - obracająca się bryła
rozrzuca odłamki na boki), plus rozrzut `burstSpeed` od miejsca uderzenia. Pęd się zgadza, ruch jest ciągły.

**Kiedy pękać?** Decyduje gra. 12_physics liczy energię uderzenia ze zdarzeń zderzeń (`contactEvents`,
`ContactEvent::impulse` to prędkość zbliżania v [m/s]):

```
E = 0,5 * μ * v²,    μ = m1 * m2 / (m1 + m2)    (masa zredukowana; przy ziemi/ścianie μ = masa bryły)
```

Kula 2 kg przy 45 m/s - ok. 2 kJ, rozbija; blok 15 kg spadający z 3 m - ok. 0,45 kJ, zostaje cały (próg 600 J,
`kBreakEnergy` w `demo_fracture.cpp`).

**Pułapka**: slot usuniętego ciała może dostać pierwszy odłamek (ponowne użycie identyfikatorów). Gra musi
zapomnieć stare `BodyId` **przed** rozbiciem. Koszt: ok. 0,4 ms na 14 odłamków.

## 8. Ćwiczenia z 12_physics

Uruchom `./bin/12_physics_example` (z katalogu repo). Tryby: `PHYS_DEBUG=1..3` (F3: kształty, kontakty i przeguby;
+ AABB i prędkości; kolory wysp),
`PHYS_TEST=1` (testy w oknie), `PHYS_STRESS=<n>` (ściana n skrzyń).

1. **Podkroki**: w `physics_world.h` zmień `substeps` na 1 i `solverIterations` na 12. Zbuduj wieżę skrzyń - czy
   stoi tak samo pewnie?
2. **Ciepły start**: `PhysicsWorld::warmStarting = false` - obserwuj stos skrzyń. Dlaczego drga?
3. **XPBD**: w strefie tkanin zmień `bendCompliance` flagi na 0 i na 1. Jak zmienia się fałdowanie? Potem zmniejsz
   `substeps` hamaka do 8 - co się dzieje ze skrzynią?
4. **Voronoi**: zmień `impactFraction` na 0 (zarodki równo w całej bryle) i na 1. Które odłamki wyglądają
   naturalniej?
5. **Energia**: wypisz w logu `energy` z `demo_fracture.cpp` dla kilku uderzeń i sprawdź wzór na kartce.

Testy fizyki bez okna: `./bin/physics_tests` (każda grupa testów ma opis nad funkcją w `tests/physics_tests.cpp`).

## Gdzie dalej

- [29_algorytmy_silnika.md rozdz. 11](29_algorytmy_silnika.md) - drzewo AABB, otoczki, SAT i obcinanie ścian, pojazd,
  kontroler postaci, przeguby, wyzwalacze i woda, solver SIMD i na wątkach, pamięć kolizji par.
- [16_ai_nawigacja.md](16_ai_nawigacja.md) - `Crowd`: rozpychanie tłumu na silniku fizyki (metoda Jacobiego).
- `examples/13_space/doc/` - fizyka w skali układu planet: bańka wokół statku, przesuwanie początku układu
  (`shiftOrigin`), pole grawitacji.
- Literatura: E. Catto, *Iterative Dynamics with Temporal Coherence* (GDC 2005, Sequential Impulses);
  M. Macklin, M. Müller i in., *XPBD* (2016) i *Small Steps in Physics Simulation* (2019);
  G. van den Bergen, *Collision Detection in Interactive 3D Environments* (GJK).
