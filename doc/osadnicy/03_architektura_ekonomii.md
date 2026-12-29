# Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry

Ten przewodnik opisuje strukturę po refaktoringu. Wyprowadzenie algorytmów
jest w [Algorytmy i struktury danych w 10_settlers](02_algorytmy.md), a tutaj uczymy się, **gdzie umieszczać
reguły i jak utrzymywać ich granice**.

## Od czego zacząć czytanie

| Plik | Odpowiedzialność | Czego szukać podczas nauki |
|---|---|---|
| [`settlers_defs.h/.cpp`](../../examples/10_settlers/rules/settlers_defs.h) | typy, koszty, produkcja i balans | `Resources`, `productionDef`, definicje budynków |
| [`world_state.h`](../../examples/10_settlers/model/world_state.h) | obiekty i stan partii | dane trwałe, `alive`, generacje, rezerwacje |
| [`stock_ledger.h`](../../examples/10_settlers/rules/stock_ledger.h) | polityka zapasów dla silnika | `StockPolicy` → `engine3d::StockViewT`/`StockLedgerT` (płatność, wpłata, naprawa) |
| [`economy_snapshot.h`](../../examples/10_settlers/rules/economy_snapshot.h) | obraz gospodarki na jeden krok AI | liczniki budynków, zatory, potrzeby, dostępne towary |
| [`production_planner.h/.cpp`](../../examples/10_settlers/rules/production_planner.cpp) | wybór brakującego ogniwa | dostawca → przetwórca, żywność kopalni, gotowość producenta |
| [`ai_economy_rules.h`](../../examples/10_settlers/rules/ai_economy_rules.h) | polityka gospodarcza AI w tabelach | proporcje, minimum gospodarki, cele zapasów, utility score |
| [`RoadNetwork`](../../engine/feature/ai/road_network.h) (silnik) | najkrótsze drogi i pamięć wyników | Dijkstra, wersjonowanie grafu, poprzednie odcinki; `transport.cpp` buduje graf |
| [`ai_planner.cpp`](../../examples/10_settlers/ai/ai_planner.cpp) | rytm i koordynacja AI | zebranie migawki, decyzje okresowe, zwiad, ataki |
| [`ai_economy.cpp`](../../examples/10_settlers/ai/ai_economy.cpp) | wybór budynku po utility score | kandydaci z reguł (pilne, rdzeń, proporcje, wojsko, braki, wzrost) i najwyższy wynik |
| [`ai_placement.cpp`](../../examples/10_settlers/ai/ai_placement.cpp) | geografia decyzji | wiedza we mgle, pozycja budynku, ekspansja i drogi |
| [`ai_military.cpp`](../../examples/10_settlers/ai/ai_military.cpp) | działania wojska AI | utility armii i zwiadu, szkolenie, fale ataków |
| [`world_economy.cpp`](../../examples/10_settlers/world/world_economy.cpp) | połączenie księgi ze światem | odświeżenie `FactionState::res`, oznaczenie zmian routingu |
| [`world_jobs.cpp`](../../examples/10_settlers/world/world_jobs.cpp) | ludność i obsada prac | rekrutacja, budowniczowie, warsztaty, minimum tragarzy |
| [`world_logistics.cpp`](../../examples/10_settlers/world/world_logistics.cpp) | zapotrzebowanie i przepływ towarów | bufor wejść, dostawy, blokady flag, statystyki |
| [`world_roads.cpp`](../../examples/10_settlers/world/world_roads.cpp) | fizyczna sieć świata | flagi, odcinki, tworzenie geometrii, łączność |
| [`transport.cpp`](../../examples/10_settlers/logistics/transport.cpp) | adapter sieci świata do grafu | przebudowa migawki po zmianie dróg, odtworzenie punktów trasy |
| [`transport_orders.cpp`](../../examples/10_settlers/logistics/transport_orders.cpp) | finansowanie dostaw | wybór źródła, rezerwacja, zwrot przed odbiorem |
| [`transport_dispatch.cpp`](../../examples/10_settlers/logistics/transport_dispatch.cpp) | przydział zadań tragarzom | priorytety odbiorów/dostaw i miejsce w magazynie |
| [`transport_carrier.cpp`](../../examples/10_settlers/logistics/transport_carrier.cpp) | wykonanie zlecenia | automat stanów i wspólne sprzątanie po przerwaniu |
| [`territory.h/.cpp`](../../examples/10_settlers/territory/territory.h), `territory_capture.cpp` | terytorium (klasa `Territory`) | właściciel punktu, słupki granic; pożar, przejęcie dróg i łup po zmianie granic |
| [`world_test_access.h`](../../examples/10_settlers/test/world_test_access.h) | wejście testów do wnętrza `World` | jedyne miejsce furtek testowych - interfejs `World` opisuje tylko grę |

`AiPlanner` i `Transport` mają metody rozłożone na kilka plików, ale pozostają
koordynatorami korzystającymi z tego samego `World`. Podział plików ułatwia
nawigację. Osobne klasy `StockLedger`, `ProductionPlanner` i `RoadNetwork`
dają dodatkowo niezależność reguł od uruchomionego silnika.

## Przepływ decyzji i danych

```plantuml
@startuml
rectangle "World:\nstan obiektów" as State
rectangle "StockView:\nzapytania o zapasy" as View
rectangle "EconomySnapshot:\nmigawka gospodarki" as Snapshot
rectangle "Tabele polityki AI" as Rules
rectangle "ProductionPlanner" as Production
rectangle "AiPlanner:\nutility score kandydatów" as AI
rectangle "Polecenia World:\nbudowa, drogi, szkolenie" as Commands
rectangle "Transport:\nźródło i rezerwacja" as Orders
rectangle "Przydział\ni automat tragarza" as Carrier
rectangle "Flagi i drogi World" as Roads
rectangle "RoadNetwork:\nDijkstra i cache" as Graph
rectangle "StockLedger:\nksięgowanie" as Ledger

State --> View
State --> Snapshot
Snapshot --> Production
Rules --> Production
Snapshot --> AI
Production --> AI
AI --> Commands
Commands --> Orders
Orders --> Carrier
Roads --> Graph
Graph --> Carrier
Commands --> Ledger
Ledger --> State
Carrier --> State
@enduml
```

`StockView` odczytuje rzeczywisty stan magazynów. `FactionState::res` to
odświeżane podsumowanie dla istniejącego kodu gry. `EconomySnapshot` jest
krótkotrwałą migawką dla AI, a nie osobnym kontem pieniędzy.
Wszystkie rezerwacje i faktyczne towary nadal należą do obiektów świata.

## Jak zastosowano SOLID

**Jedna odpowiedzialność (S).** Księgowanie nie wybiera trasy, Dijkstra nie
zna magazynu, a planista produkcji nie stawia modelu w scenie. Można zmienić
sposób wyszukiwania tras bez zmiany reguły wyboru tartaku. Można też sprawdzić
płatność bez inicjalizacji Vulkan.

**Rozszerzanie przez dane (O).** Proste źródła towarów i łańcuchy przetwórstwa
są tabelami w `production_planner.cpp`, a proporcje są współdzieloną tabelą
`kAiRatios`. Nietypowe reguły, takie jak wybór kamieniarza albo kopalni,
mają nazwane metody. Nowy wariant wymagający innych zasad dostaje jawne miejsce
w kodzie; nie trzeba budować hierarchii klas dla każdego budynku.

**Podstawialność (L).** W tych regułach nie ma hierarchii dziedziczenia.
Nie wprowadzamy jej bez rzeczywistej potrzeby zamiennych implementacji.
Wspólnymi kontraktami są wynik `BuildingType::Count` przy braku decyzji oraz
spójne znaczenie odległości i rezerwacji.

**Małe interfejsy (I).** `StockView` przyjmuje widoki danych do odczytu.
`StockLedger` udostępnia operacje zmieniające zapasy. Planista otrzymuje
migawkę gospodarki i informację o znanych skałach; nie otrzymuje całego silnika.
`findFundingSource` jest zapytaniem, a `fundOrder` wykonuje rezerwację.

**Kierunek zależności (D).** Rdzeń reguł przyjmuje zwykłe dane C++, a adaptery
`World`/`Transport` dostarczają te dane i wykonują skutki. Biblioteka
`settlers_economy` nie linkuje do `engine3d`, SDL ani Vulkan. Wykorzystuje
podstawowy typ matematyczny z nagłówka silnika. Zależność od renderowania
nie jest wymagana do sprawdzenia reguł.

## Kontrakty, których trzeba pilnować

* `StockLedger::spend` najpierw sprawdza cały koszt. Nieudana płatność nie
  powinna pobrać części zasobów. Koszty i wpłaty mają nieujemne ilości.
* Zamek jest pierwszym magazynem płatności/wpłaty, a pozostałe magazyny
  są rozpatrywane w kolejności slotów. Naprawa może zużyć wolną deskę
  z połączonej flagi; rezerwacja chroni deskę przeznaczoną na dostawę.
* `StockView` i `StockLedger` używają `std::span`. Widoki nie przeżywają
  realokacji wektorów. Adapter tworzy je na czas wywołania.
* `ProductionPlanner` czyta migawkę. Nie aktualizuje mapy, zapasów ani liczników
  AI. `producerReady` uwzględnia budowę, rozruch i zaległości transportowe.
* `RoadNetwork` otrzymuje poprawny graf z nieujemnymi wagami i indeksami
  sąsiadów wewnątrz grafu. `Transport` zachowuje kolejność sąsiadów świata,
  więc przy równych kosztach nie wprowadza dowolnej zmiany wyboru.
* Zmiana flag lub dróg nadal musi wywołać `roadGraphChanged`.
  `refreshRoadNetwork` buduje nową migawkę, a `RoadNetwork::from` przelicza
  wyniki dla potrzebnych źródeł według nowej wersji.
* Zapis gry nadal opisuje stan świata w `world_save.cpp`. Księga, widoki,
  migawka AI i cache tras nie tworzą nowego formatu zapisu.
* `units`, `orders` i pozostałe obiekty świata używają `SlotFreeList` + generacji
  (`Ref<T>`). Martwy slot jest po kwarantannie ponownie używany, więc wektor nie
  rośnie w nieskończoność. Nie kompaktujemy wektorów w trakcie gry: zmiana
  indeksów unieważniłaby `Ref`, zapis gry i odniesienia AI. Do diagnostyki służy
  log autoplay „sloty (wektor/żywe)” oraz test `slotReuseTest`.

## Utility score zamiast sztywnej kolejności

`Choice::consider(budynek, score, powód)` zbiera kandydatów, a `buildNext`
wybiera najwyższy wynik. Bazowe wyniki są w `ai_economy_rules.h`
(`kAiScoreCriticalHouse`, `kAiScoreCore`, `kAiScoreShortage`...). Reguła może
podnieść wynik za stan gospodarki — np. tartak dostaje +25, gdy desek jest
mniej niż `kAiCriticalPlanks` (5). Dzięki temu kolejność wywołań nie decyduje
o strategii, a balans zmienia się w jednym miejscu.

### Utility armii i zwiadu

`calculateArmyUtility()` w `ai_military.cpp` daje 0-50 pkt za liczebność (względem wymaganej
fali), +20 za znany cel, +10 za słaby punkt (budynek w budowie, niskie PŻ, pusta wieża)
i +20 za bezpieczną gospodarkę. Atak rusza po przekroczeniu `kArmyUtilityThreshold` (80),
a nie po 180 s; `waveTimer` służy tylko do krótkiego przegrupowania i unikania zapytań co klatkę.

`scoutUtility()` ocenia, czy jeszcze warto odkrywać mapę: nieodkryty teren, brak wiedzy
o wrogu, potrzeba celu dla armii. Zagrożenie zamku zeruje zwiad. Gdy brakuje miejsca na
drwala, candidate `Forester` dostaje wysokie utility (Forester Synergy) - posadzi drzewa
zamiast wymuszać wieżę ekspansyjną. Ostatnio nieudany typ budynku jest chwilowo pomijany
(`aiExpandFor` + `aiPlacementFailures`), żeby nie zapętlać „nie ma gdzie postawić”.

`defendTerritory()` reaguje na `lastAttackTime`/`lastAttackPos`: po ataku wysyła wolnych
żołnierzy (poza załogami wież i zwiadowcą) w rejon ataku `attackMove`, zostawiając
1–2 najbliższych zamkowi jako osłonę. Rozkaz ma cooldown, więc nie resetuje ścieżek co klatkę.

## Jak dodać nową produkcję

1. Określ towar, budynek, koszt i `productionDef` w `settlers_defs`.
   Wspólny automat pracownika wykonuje recepturę według `WorkKind`.
2. Dodaj regułę producenta lub łańcucha do `production_planner.cpp`.
   Dla przetwórcy określ proporcję w `ai_economy_rules.h`. Dobierz ją do
   rzeczywistych czasów pracy i wielkości produkcji.
3. Jeśli nowy produkt ma sterować rozwojem AI, dodaj odpowiednią potrzebę
   w `chooseByShortages` albo warunek minimum gospodarki. Każdy kandydat dostaje
   bazowy utility score i bonus za krytyczny brak; kolejność wywołań reguł
   rozstrzyga już tylko remisy (pierwszy kandydat z tym samym wynikiem wygrywa).
4. Dla specjalnego miejsca budowy rozszerz `ai_placement.cpp`, respektując
   `knows` oraz te same ograniczenia budowy co gracz.
5. Uzupełnij model, ikonę, menu i informacje dla gracza.
6. Dopisz scenariusz decyzji do testów reguł oraz scenariusz dostawy/produkcji
   do testów aplikacji. Sprawdź, czy pełny magazyn i brak wejść nie blokują
   gospodarki na stałe.

Zmiany w trwałych polach obiektów wymagają dopisania ich do `fields(...)`
w `world_save.cpp`. Samo przeniesienie deklaracji do `world_state.h` nie
zmienia ich nazw ani układu serializowanego stanu.

## Weryfikacja i dalsze granice

```bash
cmake -S . -B build
cmake --build build --target settlers_economy_tests 10_settlers_example -j4
ctest --test-dir build --output-on-failure
SETTLERS_UITEST=1 SETTLERS_SEED=424242 ./bin/10_settlers_example
SETTLERS_AUTOPLAY=900 SETTLERS_SPEED=24 SETTLERS_SEED=424242 ./bin/10_settlers_example
```

[`settlers_economy_tests.cpp`](../../tests/settlers_economy_tests.cpp) sprawdza
łańcuchy produkcji, zatory, warunki kopalni, płatności z kilku magazynów,
rezerwacje desek na flagach, pojemność magazynów oraz trasy po zmianie grafu.
Ten program działa bez okna i sterownika graficznego. UITEST nadal sprawdza
integrację z aplikacją, a autoplay pomaga ujawnić zatory po dłuższej rozbudowie.

`World` nadal łączy stan symulacji z czasem życia encji, a część decyzji AI
nadal korzysta z dostępu `friend`. Ten refaktoring oddziela reguły, które już
można sensownie testować osobno. Dalsze wydzielanie warto oprzeć na konkretnych
potrzebach, np. osobnym wykonawcy poleceń dla symulacji serwerowej albo
zamiennej strategii wojskowej. To wymaga własnych testów integracyjnych;
nie wynika automatycznie z podziału pliku.

---

← [Algorytmy i struktury danych w 10_settlers](02_algorytmy.md) · [Spis treści](../README.md) · [Osadnicy: przepływ jednej klatki](04_przeplyw_klatki.md) →
