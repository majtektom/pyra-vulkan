# Fizyka od podstaw - lekcja na kodzie silnika

Ten rozdział jest **lekcją**: prowadzi od pojęć (ciało, krok, kolizja, impuls) do kodu w `engine/physics/`
i przykładu `examples/12_physics`. Szczegóły implementacji i pomiary (drzewo AABB, SIMD, kolorowanie, pamięć
kolizji par) są w następnych rozdziałach: [Wykrywanie kolizji: od drzewa AABB do punktów kontaktu](02_wykrywanie_kolizji.md), [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md),
[Przeguby, ragdoll, pojazdy, postać i woda](04_przeguby_pojazdy_postac.md). Osobno opisane są [liny i tkaniny](05_liny_i_tkaniny.md)
oraz [rozpad brył](06_rozpad_voronoi.md).

Czytaj z otwartym kodem: każda funkcja w `engine/physics/` ma komentarz "co i po co", a trudniejsze fragmenty
(np. `solveRow`, `PhysicsWorld::step`, GJK) są objaśnione w środku.

---

## Ciało sztywne: co trzeba pamiętać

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

## Krok czasu: dlaczego stały i dlaczego podkroki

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
iteracjach chwiała się - mniejszy krok zmniejsza błąd każdego przejścia. Pomiary i uzasadnienie: [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md),
akapit "Podkroki zamiast wielu iteracji".

## Kolizje w dwóch fazach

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
  (*support*). Gdy bryły już się przenikają, GJK nie mówi, jak głęboko - głębokość i normalną daje wtedy SAT po ścianach
  i krawędziach brył. (Popularna w tym miejscu metoda EPA okazała się u nas niestabilna.)

Kontakty są **spekulacyjne**: kształty powiększone o 2 cm dają punkty jeszcze przed dotknięciem (z ujemną głębokością
= odstępem). Solver pozwala zbliżyć się najwyżej o ten odstęp - szybka skrzynia zatrzyma się na ścianie, zamiast
w nią wjechać.

## Solver: impulsy zamiast sił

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

## Usypianie, wyspy, CCD - w skrócie

- **Usypianie**: ciało wolniejsze od progu przez 0,5 s nie jest liczone. Budzi je impuls albo ruchomy sąsiad.
- **Wyspy**: ciała połączone kontaktami/przegubami tworzą wyspę (union-find). Wyspa zasypia tylko w całości
  i może być liczona na osobnym wątku.
- **CCD** (*ciągłe wykrywanie kolizji*): szybki pocisk w jednym kroku przeskoczyłby cienką ścianę. Dla szybkich ciał
  silnik sprawdza całą drogę w kroku (`continuousCollision`).

Szczegóły, kolorowanie grafu kontaktów (solver na wątkach) i SIMD: [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md).

## Ćwiczenia z 12_physics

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

- [Wykrywanie kolizji: od drzewa AABB do punktów kontaktu](02_wykrywanie_kolizji.md) - drzewo AABB, SAT, GJK, obcinanie ścian, siatki trójkątów.
- [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md) - podkroki, ciepły start, wątki i SIMD, z pomiarami.
- [Przeguby, ragdoll, pojazdy, postać i woda](04_przeguby_pojazdy_postac.md) - stawy, auto, ragdoll, woda.
- [Liny i tkaniny: XPBD](05_liny_i_tkaniny.md) i [Rozpad brył: komórki Voronoi](06_rozpad_voronoi.md).
- `examples/13_space/doc/` - fizyka w skali układu planet.
- Literatura: E. Catto, *Iterative Dynamics with Temporal Coherence* (GDC 2005); C. Ericson, *Real-Time Collision Detection* (2005).

---

← [System cząsteczek](../3_swiat/10_czastki.md) · [Spis treści](../README.md) · [Wykrywanie kolizji: od drzewa AABB do punktów kontaktu](02_wykrywanie_kolizji.md) →
