# Nawigacja i AI: `NavGrid` (A*)

Plik: `engine/feature/ai/nav_grid.*`.

`NavGrid` to siatka 2D na płaszczyźnie XZ z wyszukiwaniem ścieżek A*. Służy do
RTS-ów i gier ekonomicznych, gdzie jednostki chodzą po terenie, a budynki są
przeszkodami.

---

## Najważniejsze struktury

| Struktura | Co to jest | Rola |
|---|---|---|
| `NavGrid` | Siatka 2D XZ | A*, przeszkody, regiony dostępności |
| `findPath` (metoda) | Wyszukiwanie ścieżki | Zwraca wygładzone punkty świata |
| `addObstacle` / `removeObstacle` | Przeszkody dynamiczne | Licznik referencji dla nakładających się obiektów |
| `computeRegions` / `regionAt` / `sameRegion` | Spójne obszary | Tanie sprawdzenie „czy da się dojść” |
| `Crowd` (`feature/ai/crowd.*`) | Rozpychanie tłumu | Odsuwanie nakładających się jednostek, ustępowanie miejsca |
| `RoadNetwork` (`feature/ai/road_network.h`) | Ważony graf | Dijkstra z cache dla tras i logistyki |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## Model siatki

```cpp
NavGrid grid;
grid.init(/*width*/ 128, /*height*/ 128, /*cellSize*/ 4.0f, /*origin*/ {-256, 0, -256});
```

* komórka `(cx, cz)` ma środek `cellCenter`,
* `origin` to lewy-dolny narożnik (XZ),
* ruch 8-kierunkowy **bez ścinania narożników** (nie da się przejść „po skosie”
  między dwiema zajętymi komórkami).

Dwa rodzaje blokad:

| Blokada | Ustawianie | Zastosowanie |
|---|---|---|
| statyczna | `setStaticBlocked(cx, cz, true)` | woda, strome zbocze |
| dynamiczna | `addObstacle/removeObstacle` | budynki, skały, drzewa |

Przeszkody dynamiczne mają **licznik referencji**: dwie nakładające się
przeszkody (np. budynek + ozdobnik) nie odblokują terenu po usunięciu jednej.

```cpp
grid.addObstacle(minX, minZ, maxX, maxZ);
grid.removeObstacle(minX, minZ, maxX, maxZ);
bool wolne = grid.isAreaFree(minX, minZ, maxX, maxZ);
```

---

## Ścieżki

```cpp
std::vector<Vec3> path;
bool ok = grid.findPath(from, to, path, /*allowPartial*/ true, /*maxExpanded*/ 40000);
```

Wynik:

* punkty świata, `y = 0` (wysokość ustala gra, np. `Terrain::getHeight`),
* ścieżka **wygładzona**: zbędne punkty pośrednie są usuwane, jeśli linia prosta
  jest przechodnia,
* start w zablokowanej komórce (np. jednostka wychodząca z budynku) jest
  przesuwany do najbliższej przechodniej (`findNearestWalkable`, promień 6),
* gdy cel jest zablokowany — ścieżka prowadzi do najbliższej przechodniej komórki
  (`findNearestWalkable`, promień 12),
* gdy cel nieosiągalny i `allowPartial == false` — `false`; przy
  `allowPartial == true` ścieżka prowadzi do najbliższego osiągniętego punktu.

`lineWalkable(a, b)` sprawdza odcinek (bez ścinania narożników).

### A* w skrócie

```plantuml
@startuml
title findPath
start
:komórka startowa i celowa;
if (start == cel?) then (tak)
  :pusta ścieżka;
  stop
endif
:otwarta lista (priority queue);
:gScore[start] = 0;
repeat
  :zdejmij węzeł o najmniejszym f;
  if (to cel?) then (tak)
    break
  endif
  :dla 8 sąsiadów przechodnich;
  :policz g = gScore + koszt;
  if (lepszy g?) then (tak)
    :zapisz rodzica i f = g + heurystyka;
  endif
repeat while (otwarta lista niepusta)
:odtwórz ścieżkę po rodzicach;
:wygładź (lineWalkable);
:zwróć punkty;
stop
@enduml
```

Heurystyka jest **oktylna**: `dx + dz + (sqrt(2) - 2) * min(dx,dz)`, dla
kosztu ruchu prostego 1 i skośnego √2. `maxExpanded` chroni przed długimi
wyszukiwaniami w labiryntach. Wyjaśnienie `g`, `h`, dopuszczalnej heurystyki
i znaczników odwiedzin jest niżej.

Bufory robocze (`gScore_`, `parent_`, `visitStamp_`, `closedStamp_`) są polami
`mutable` — `findPath` jest logicznie `const` i ponownie używa tych tablic.
Nie oznacza to braku wszystkich alokacji (np. kolejki i wyniku) ani możliwości
równoczesnego wywoływania na jednym `NavGrid` z wielu wątków.

---

## Regiony dostępności

```cpp
grid.computeRegions(/*includeObstacles*/ true);

int r1 = grid.regionAt(a.x, a.z);
int r2 = grid.regionAt(b.x, b.z);
bool osiagalne = (r1 >= 0 && r1 == r2);
bool tenSam = grid.sameRegion(a, b);   // to samo w jednym wywołaniu
```

`computeRegions` robi BFS po przechodnich komórkach (4-sąsiedztwo, zgodnie z A*
bez ścinania narożników) i nadaje numery spójnym obszarem. To tanie sprawdzenie
„czy w ogóle da się dojść” — np. przed postawieniem budynku w odciętej dolinie.

`includeObstacles = true` uwzględnia też budynki/skały. Po zmianie przeszkód
trzeba przeliczyć regiony (albo zaakceptować chwilową nieaktualność).

---

## Integracja z grą

```cpp
// po wygenerowaniu terenu:
for (int z = 0; z < grid.height(); ++z)
    for (int x = 0; x < grid.width(); ++x) {
        Vec3 c = grid.cellCenter(x, z);
        const float h = terrain.getHeight(c.x, c.z);
        const float slope = ...;   // z normalnej
        grid.setStaticBlocked(x, z, h < waterLevel || slope > maxSlope);
    }

// po postawieniu budynku:
grid.addObstacle(b.minX, b.minZ, b.maxX, b.maxZ);

// ruch jednostki:
std::vector<Vec3> path;
if (grid.findPath(unit.pos, target, path)) {
    unit.path = std::move(path);
    unit.pathIndex = 0;
}
```

W `10_settlers` `NavGrid` jest w `World`, a jednostki dostają ścieżki i idą po
nich, wygładzając ruch (`setPath` w `world_movement.cpp` wybiera linię prostą
albo A*, `followPath` przesuwa jednostkę). Regiony służą do sprawdzania, czy
nowy budynek nie odcina osady.

---

## Wydajność

* `findPath` na 128×128 to zwykle mikrosekundy; na 512×512 może być milisekundy.
* Nie licz ścieżki co klatkę dla każdej jednostki — licz przy zmianie celu lub
  co N kroków.
* `computeRegions` jest O(liczba komórek) — wołaj po większych zmianach mapy,
  nie co klatkę.
* `maxExpanded` ustaw rozsądnie (np. 20000–40000). Zbyt mały = brak ścieżki
  w dużych labiryntach.
* `lineWalkable` wygładza ścieżkę, ale nie omija dynamicznie pojawiających się
  przeszkód w trakcie ruchu. Ruch musi mieć własne „odepchnij się od przeszkody”.

---

## Jak działa A* i skąd bierze się heurystyka

**Po co A*?** Dijkstra bada według kosztu od startu; przy pojedynczym celu
można skierować wyszukiwanie w jego stronę. A* wybiera najmniejsze
`f = g + h`: g jest dotychczasowym kosztem, h dolnym oszacowaniem kosztu do celu.
W `NavGrid` ruch prosty kosztuje 1, skośny około √2, a heurystyka oktylna to
`dx + dz + (√2 − 2) × min(dx,dz)`. Odpowiada kosztowi marszu po pustej siatce
8-kierunkowej. Niedoszacowanie pozwala zachować własność najkrótszej ścieżki
w grafie przy pełnym wyszukiwaniu do celu.

Przeszkody mogą drogę wydłużyć, a ograniczenie `maxExpanded` może przerwać
poszukiwanie przed celem. Ścieżka częściowa, przesunięcie zablokowanego celu
do wolnej komórki i późniejsze wygładzanie wymagają interpretacji wyniku przez
grę — `true` nie zawsze oznacza dojście do pierwotnego punktu rozkazu.

Zamiast zerować tablice robocze całej siatki przy każdym zapytaniu, kod
zwiększa `stamp_`. Wartość pola jest aktualna, jeśli `visitStamp_[i]` ma bieżący
numer. `closedStamp_` analogicznie oznacza przetworzone komórki. Po zawinięciu
licznika znaczniki są czyszczone. Bufory są ponownie używane, lecz wynikowa
ścieżka i lokalne struktury wyszukiwania nadal mogą alokować pamięć.
To nie jest cache ścieżek ani gwarancja bezpieczeństwa równoległych zapytań
na jednym `NavGrid` — `mutable` bufory są wspólne.

## Pułapki

* **Wysokość Y** — `findPath` zwraca `y = 0`; ustaw `y = terrain.getHeight(x,z)`
  dopiero przy ruchu.
* **Brak `computeRegions`** — `regionAt` zwraca -1.
* **Zmiana statycznych blokad bez przeliczenia regionów** — stare numery.
* **Przeszkody poza siatką** — `forEachCellInRect` je przytnie, ale sprawdzaj
  zakres, jeśli zależy ci na błędach.
* **Cel w wodzie** — użyj `findNearestWalkable` albo sprawdź `isWalkableWorld`
  przed wydaniem rozkazu.
* **Zbyt gęsta siatka** — więcej pamięci i wolniejsze A*; 2–4 jednostki świata
  na komórkę to typowy kompromis dla RTS.

---

## `Crowd` — rozpychanie jednostek

`engine/feature/ai/crowd.*` nie zna klas `Unit` ani `Building`. Gra w adapterze
wypełnia `Crowd::Agent`:

* `pos` — wskaźnik na pozycję świata (Crowd może ją poprawić),
* `radius` — promień kolizji,
* `fixed` — pracujący, nie ustępuje,
* `walking` — idący; stojący mu ustępuje (`pathTarget` zostaje dla zgodności, fizyka go nie używa),
* `passThrough` — przeciskanie (ignoruje kolizje),
* `trappedExempt` — nie wypychaj z zablokowanej komórki (np. rolnik na polu).

`update(dt, gather)` woła `gather` maksymalnie 20 razy/s. Każdy agent jest kulą (promień × 0,9, wszystkie na
y = 0) w osobnym świecie **silnika fizyki**, który trzyma je w drzewie AABB i podaje sąsiadów. Rozsuwanie to
**metoda Jacobiego**: każdy agent osobno sumuje, o ile wypychają go nakładające się kule sąsiadów (połowa nakładania
na wywołanie), i przesuwa tylko siebie - tylko na przechodnią komórkę siatki nawigacji. Zapisy się nie krzyżują, więc
agenci liczą się równolegle na wątkach (`setTaskSystem`), bez kolorowania kontaktów i bez pełnego kroku solvera.
Kto komu ustępuje, wynika z odwrotności mas (wypchnięcie dzielone w proporcji `w_a / (w_a + w_b)`):

| Agent | Masa | Skutek |
|---|---|---|
| `fixed` (pracujący) | nieskończona | stoi, inni go omijają |
| idący | 8 (`kWalkerMass`) | przepycha się przez stojących |
| stojący | 1 | ustępuje idącemu, rozsuwa się z innymi stojącymi |
| `passThrough` | - | przechodzi przez innych |

Potem jednostki z zablokowanych komórek są wypychane na najbliższą wolną (jak dotąd). To samo drzewo AABB odpowiada
na pytanie, kto jest w pobliżu: `forEachNear(środek, promień, zapas, fn)` - Osadnicy szukają tak wroga w zasięgu.
Pełny solver fizyki (Sequential Impulses z kolorowaniem, [Solver kontaktów: podkroki, wyspy, wątki i SIMD](../4_fizyka/03_solver.md)) jest lepszy dla stosów i skrzyń; dla tłumu kul
na płaszczyźnie wystarcza Jacobi, który od razu dzieli się na wątki. Pomiar (Osadnicy, 418 jednostek w ciasnym
starcie, x8): krok solvera fizyki 0,96 ms jednowątkowo, 0,62 ms na wątkach, Jacobi 0,29 ms. Osadnicy mają cienki
adapter `UnitCrowd` w przykładzie.

## `RoadNetwork` — graf tras

`engine/feature/ai/road_network.h` to nagłówkowy, ważony graf z leniwą Dijkstrą.
`replaceGraph()` unieważnia cache, a `from(source)` zwraca odległości i ostatnią
krawędź do odtworzenia trasy. Graf nie zna flag, towarów ani renderera — gra
buduje go ze swoich dróg.

## `StockLedger` — księgowanie zapasów

`engine/feature/economy/stock_ledger.h` to szablon bez wiedzy o grze: `StockViewT` sumuje zapasy magazynów, a `StockLedgerT` pobiera koszt (najpierw z zamku, potem z pozostałych), odkłada towar i płaci za naprawy. Typy budynków
i towarów podaje gra przez `Policy`. Zastosowanie: [Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry](../osadnicy/03_architektura_ekonomii.md).

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| siatka komórek | siatka nawigacyjna z trójkątów (navmesh) | budynki stoją na kratkach i często się zmieniają; navmesh trzeba by przeliczać po każdej budowie |
| A* na jednostkę | pole przepływu (flow field) | jednostki idą w różne miejsca; pole opłaca się, gdy setki idą do jednego celu |
| regiony policzone wcześniej | samo A* | „nie da się dojść” to najgorszy przypadek A*: przeszukuje całą wyspę |
| Dijkstra z pamięcią dla dróg | A* | transport pyta o odległości do wielu magazynów naraz, a graf zmienia się rzadko |
| tłum metodą Jacobiego | pełny solver fizyki | zmierzone 0,29 zamiast 0,62 ms i brak konfliktów między wątkami |
| | unikanie z wyprzedzeniem (RVO) | ładniejszy ruch, ale trudniej wytłumaczyć, dlaczego ktoś skręcił |

---

← [Dźwięk: efekty, 3D i muzyka](03_audio.md) · [Spis treści](../README.md) · [Budowanie, testy i wdrażanie](../6_praktyka/01_budowanie.md) →
