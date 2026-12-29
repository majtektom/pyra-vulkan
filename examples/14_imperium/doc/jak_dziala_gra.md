# Imperium Przekładni — jak działa gra (stan v1, Epoki I–II)

Opis dla osoby, która chce zrozumieć kod gry. Plan całości (sześć epok): [plan.md](plan.md).

## Warstwy

| Katalog | Co robi | Zależy od |
|---|---|---|
| `rules/imp_defs.*` | wszystkie liczby: towary, budynki (koszt, receptura, robotnicy, zasięg), technologie, klasy mieszkańców, epoki, pory roku | nic |
| `model/world_state.h` | dane obiektów: `Person`, `Building`, `Flag`, `Road`, `Order`, `ResourceNode`, `FieldPlot`, `FactionState` | `rules/` |
| `world/` | symulacja (klasa `World`) — stały krok 0,1 s, bez okna i grafiki | `rules/`, `model/`, `core/math.h`, `feature/ai/road_network.h` |
| `ai/rival_ai.*` | komputerowy gracz (rywal i bot autoplay) — wydaje te same polecenia co gracz | `world/` |
| `app/` | grafika, wejście, HUD (`ImperiumApp`) — czyta świat i wydaje mu polecenia | silnik + `world/` |

Symulacja jest w bibliotece `imperium_sim`, którą linkują też testy bez okna (`tests/imperium_tests.cpp`).

## Krok symulacji (`World::step`, `world_update.cpp`)

1. Po zmianie dróg — sieci (składowe grafu) i graf Dijkstry; po zmianie granic — terytorium.
2. Co sekundę, dla każdej frakcji: zamówienia budynków (`createOrders`), robotnicy i budowniczy (`assignWorkers`),
   tragarze (`manageCarriers`), domy i potrzeby (`updatePopulation`), kultura (`updateScience`), epoka (`checkEpoch`).
3. Co pół sekundy: opłacanie zleceń i przydział tragarzy (`updateTransport`).
4. W każdym kroku: wzrost drzew i upraw, budynki (budowa, produkcja), ludzie (automaty tragarza i pracownika).

## Transport (jak w Osadnikach) — `world_transport.cpp`

- **Zlecenie** (`Order`) = 1–2 sztuki towaru do budynku. Budynki zamawiają same: plac budowy — materiały,
  warsztat — wejścia receptury, targ — towary potrzeb mieszkańców, biblioteka — tabliczki i księgi.
- **Opłacenie** (`fundOrder`): najbliższy magazyn z towarem (towar zdjęty) albo flaga z wolnym towarem
  (rezerwacja) w tej samej sieci dróg. Towar z flagi producenta idzie prosto do odbiorcy, bez Ratusza.
- **Tragarz** (wspólna pula) bierze najlepsze zadanie: dostawę (premia za wiek zlecenia) albo odbiór
  wyrobów z flagi do magazynu (do 2 sztuk). Niesie towar **całą trasą** po drogach.
- **Tragarze nie zabierają ludzi** potrzebnych do pracy: najwyżej 2/5 Osadników; przy braku rąk najpierw
  odchodzą pracownicy mniej ważnych warsztatów, a nie tragarze (bez transportu osada głoduje).

## Mieszkańcy — `world_population.cpp`

- Dom ma klasę (Osadnicy, Mieszczanie), mieszkańców i zaspokojenie każdej potrzeby (0..1).
- Potrzeby towarowe zaspokaja **Targ** w zasięgu (domy zużywają jego zapas), usługi — budynki w zasięgu
  (studnia, ognisko, świątynia, łaźnia, tawerna).
- Wzrost: woda + jedzenie (+ zimą opał), zapas jedzenia na targu, najwyżej jeden przybysz na 6 s na frakcję.
- Odpływ: brak jedzenia przez 90 s — dom traci mieszkańca (brak opału zimą tylko wstrzymuje wzrost).
- Awans Chata → Kamienica (Ep. II): pełna chata, wszystkie potrzeby Osadników, dowiezione cegły i materiały.

## Produkcja — `world_production.cpp`

- Drogi: po każdym zboczu (A* woli łagodne - stromizna podnosi koszt), zakazane tylko w wysokich górach
  (`kRoadMaxHeight` = 32 m) i przez skały; przez las wolno (drzewa na trasie znikają).
- Budowa: budowniczy na placu, postęp nie wyprzedza dowiezionych materiałów.
- Zbieracze (drwal, kamieniarz, łowca) chodzą do surowca, leśniczy sadzi sadzonki, farmer sieje i zbiera
  **poletka** stawiane obok farmy (klawisz P przy zaznaczonej farmie).
- Warsztaty: receptura (wejścia → wyjścia, cykl); wyrób na flagę, pełna flaga wstrzymuje warsztat.
- `StallReason` — powód postoju na karcie budynku.

## Nauka, kultura, epoki — `world_science.cpp`

- Tabliczka (2 pkt) / księga (10 pkt) liczy się dopiero po dostarczeniu do Biblioteki.
- Kultura (ognisko, kapliczka, strażnice...) poszerza granice wokół Ratusza; obsadzona Strażnica zajmuje teren.
- Epoka I → II: Kamienny Krąg + Obróbka Żelaza + 50 Osadników + Biblioteka + obsadzona Strażnica.
- Koniec v1: Uniwersytet + 3 technologie + 200 Mieszczan.

## Sterowanie

WASD / strzałki / krawędź ekranu — kamera, Q/E i środkowy przycisk — obrót, kółko — przybliżenie;
pasek na dole — budynki (Shift — kilka), 1–9 — szybkie budynki Ep. I; przycisk Droga / T — droga (klik flagi
startowej, potem kolejne punkty; po postawieniu budynku tryb drogi włącza się sam od jego flagi, koniec przyciąga się
do flagi w promieniu 4 m), przycisk Flaga / F — flaga; drogi są malowane w terenie (warstwa z maską, `syncRoads`);
farma — przycisk „Stawiaj poletka” na karcie; LPM na budynku — karta, Delete — rozbiórka, P przy farmie — poletka; R — technologie,
I — gospodarka (tragarze − / + / auto), G — statystyki (produkcja i zużycie na minutę); te same okna
otwiera menu w prawym górnym rogu (Technologie - drzewko jak w Civilization, Statystyki, Gospodarka, Pomoc, Menu); [ ] — prędkość, P — pauza, ESC — menu pauzy; F5/F8 — zapis/wczytanie; F1 — pomoc.

Pad (`updatePadLayout`): lewa gałka — kursor, prawa — kamera, `A` / `X` — LPM / PPM, `B` — anuluj, `LB`/`RB` — obrót, `RT`/`LT` — zoom, `Y` — droga;
przycisk `View` pokazuje całą listę.

## Tryby testowe

| Zmienna | Działanie |
|---|---|
| `IMP_UITEST=1` | test UI (zdarzenia SDL): stawianie, droga, budowa, technologie, zapis, pauza — `koniec, błędów: N` |
| `IMP_AUTOPLAY=<s>` + `IMP_SPEED=<x>` | komputer gra za gracza i rywala, log `[autoplay]` co 30 s gry |
| `IMP_OPEN=game\|tech\|stats\|economy\|settings` | od razu partia / okno |
| `IMP_SHOWCASE=1` | wszystkie budynki obu epok gotowe przy Ratuszu (zrzuty modeli) |
| `IMP_SEED=<n>`, `IMP_CAMERA=<odl>` | stała mapa, odległość kamery |
| `./bin/imperium_tests` (`IMP_TESTS_ONLY=<grupa>`, `IMP_LONG_MINUTES=<n>`, `IMP_AILOG=1`) | testy symulacji bez okna |

## Znane ograniczenia (stan na 2026-12-08)

- Gospodarka **komputerowego gracza** ma cykle głodu i w 2 godziny gry nie kończy Epoki I (dochodzi do
  Obróbki Żelaza, obsadzonej Strażnicy i ~120 mieszkańców, ale Kamiennego Kręgu nie kończy).
- Nie ma jeszcze: rzek, śniegu i pożarów (E3a), wozów, bruku i osłów (E5), wałów napędowych (E6), morza,
  portów i kupców (E7), ustrojów (E8); ludzie są modelami z brył (glTF — później).
