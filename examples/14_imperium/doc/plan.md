# 14_imperium — plan gry „Imperium Przekładni”

Strategia czasu rzeczywistego z aktywną pauzą. Gra prowadzi od osady z kilkunastoma ludźmi do
zautomatyzowanego mocarstwa przez **sześć epok**. Łączy cztery filary:

| Filar | Co trafia do gry | Rola w pętli |
|---|---|---|
| **Fizyczna logistyka** (jak 10_settlers) | tragarze niosą każdy towar po drogach, flagi, składy, brak wspólnego magazynu | fundament Epok I–II, potem „ostatnia mila” |
| **Piramida mieszkańców** | klasy awansują przez zaspokajanie potrzeb, handel między wyspami | motor gospodarki: wyższe klasy chcą coraz bardziej złożonych towarów |
| **Sieci i przepustowość** | wały, taśmociągi, podajniki, kolej, sieć elektryczna, rury, roboty | skalowanie: każda epoka usuwa wąskie gardło poprzedniej |
| **Epoki, nauka, granice** | drzewko technologii i ustrojów, nauka i kultura jako fizyczne towary, terytorium, sąsiedzi | cel i progresja: wejście w kolejną epokę to wielki projekt |

To **jedyny dokument planu**: projekt rozgrywki wszystkich epok, architektura, etapy pracy i testy.
**Epoki I–II (v1) to specyfikacja do wdrożenia** — tabele budynków, kosztów i technologii. **Epoki III–VI to
koncepcja** (kierunek, łańcuchy, mechaniki); przed etapem E9 / E12 / E15 / E18 dana epoka dostaje pełne tabele
jak §8–9: koszty technologii, budynki z recepturami, reguły klas.
Wszystkie liczby to **wartości startowe do strojenia** pomiarem (`IMP_AUTOPLAY`, log wydajności łańcuchów).

**Stan wdrożenia (2026-12-08):** symulacja Epok I–II (E0–E4 w zakresie gospodarki), aplikacja z teksturowanymi
budynkami, rywal AI, autoplay, testy — opis w [jak_dziala_gra.md](jak_dziala_gra.md). Zmiany liczb po strojeniu:
start 20 osadników, Chata na 8 osób, tabliczka 2 pkt / księga 10 pkt, tragarz bierze 2 sztuki z flagi, drogi
mogą przechodzić przez las (drzewa na trasie znikają), Młyn / Piekarnię / Kuźnię obsługują Osadnicy. Brakuje:
rzeki i śnieg (E3a), wozy i bruk (E5), wały (E6), morze (E7), ustroje (E8), ludzie glTF; AI nie kończy Epoki I.

**Spis treści:** 1. Decyzje · 2. Teoria przewodnia · 3. Silnik i gra · 4. Warstwy i pliki · 5. Model symulacji ·
6. Fundament logistyki · 7. Pory roku, zdarzenia, presja · 8–13. Epoki I–VI · 14. Etapy pracy ·
15. Tryby uruchomienia · 16. Balans i wydajność · 17. Ryzyka · 18. Decyzje podjęte

---

## 1. Decyzje projektowe

| Sprawa | Decyzja | Dlaczego |
|---|---|---|
| Katalog / binarka | `examples/14_imperium`, `14_imperium_example`, zmienne `IMP_*` | jak inne przykłady |
| Wersje | **v1 = Epoki I–II** (wygrana: warunek wejścia w Ep. III), **v2 = III–IV**, **v3 = V–VI** | każda wersja jest grywalną całością; dane od początku zostawiają miejsce na kolejne |
| MVP | pierwszy pokazywalny wycinek **po E3a**: wyspa główna, pełna Epoka I z rzekami i zimą (cel „przetrwaj zimę” wymaga E3a) | da się zagrać i ocenić dużo wcześniej |
| Grafika | **bardziej szczegółowa niż w 10_settlers:** budynki z teksturami (drewno, kamień, tynk, strzecha, dachówka, cegła), drzewa i roślinność z teksturami (modele z 11_rpg), ludzie jako modele glTF z animacjami (chodzenie, niesienie, praca) | gra ma pokazywać pracę ludzi i różnicę epok; ten sam silnik ma już tekstury, glTF i `GltfAnimator` |
| Tragarze | **jak w 10_settlers:** wspólna pula, tragarz bierze zlecenie i niesie towar **całą trasą** od źródła do celu; flagi to miejsca odbioru i odkładania; liczba tragarzy w oknie Gospodarka (−/+/Auto) | model sprawdzony w Osadnikach; „tragarz na odcinek, od flagi do flagi” był tam odrzucony (bezczynni tragarze, korki) |
| Rdzeń logistyki | **w grze** (`examples/14_imperium/logistics/`), przeniesiony i dostosowany z 10_settlers; tak samo terytorium, taśmociągi, kolej, sieci mocy i roboty | to mechanika gier RTS/ekonomicznych, a nie ogólna część silnika; silnik dostaje tylko rzeczy przydatne wielu gatunkom |
| Mieszkańcy | domy nie dostają towarów pojedynczo: tragarze zanoszą towary do **Targu** (z limitem pojemności), domy w zasięgu konsumują z jego zapasu | 500 domów x 5 potrzeb nie zatka dróg |
| Praca | budynek potrzebuje robotników danej klasy z domów w zasięgu; jawna rezerwacja zwalniana przy awansie/śmierci | klasy mają sens ekonomiczny; brak „robotników-duchów” |
| Czas | stały krok 0,1 s, prędkości x1/x2/x4/x8, aktywna pauza; render interpoluje ruch, limit kroków na klatkę | determinizm, testy bez okna, płynny ruch, brak zapętlenia klatki przy x8 |
| Mapa | **jedna duża mapa na całą grę:** dwie duże wyspy główne (gracz i rywal) + kilka mniejszych wysp do zasiedlenia (surowce, kolonie), z **rzekami**; dalekie wyspy osiągalne dopiero lepszymi statkami | stała scena dla wszystkich epok; wyścig o małe wyspy to oś rywalizacji |
| Przeciwnik | **rywal AI od początku gry** na drugiej wyspie głównej, na tych samych zasadach co gracz (bez dochodu biernego, ta sama ekonomia); w v1 rywalizacja bez wojny: wyścig o małe wyspy, handel, umowy, granice; neutralni kupcy; wojna logistyczna jako opcja partii od Ep. IV | AI bez oszukiwania (zasada z Osadników); przeciwnik daje presję od pierwszej minuty |
| Presja | pory roku, zdarzenia (pożar, epidemia, susza, sztorm), niezadowolenie dzielnic, ceny kupców, ekspansja sąsiada; od Ep. IV zanieczyszczenie | sama piaskownica bez presji nie daje decyzji |
| Kierunek gry | **cele epoki** (lista zadań) = samouczek pierwszej godziny + kolejność dla bota | gra z ~110 towarami potrzebuje prowadzenia |
| Złoto | ma odpływy: utrzymanie budynków i granic, kupno technologii, dzierżawa, opłaty portowe | bez odpływów handel trywializuje ekonomię |
| Przejście epoki | zawsze **wielki projekt** budowany z fizycznie dostarczonych towarów + technologie + liczba mieszkańców danej klasy | jedna, czytelna zasada dla wszystkich epok |
| Pola uprawne | farmy, pastwiska, winnice, plantacje mają **poletka stawiane przez gracza obok budynku** (w jego zasięgu, jak moduły w grach typu Anno); wydajność zależy od liczby poletek; rolnik chodzi na poletko siać i zbierać, uprawa rośnie widocznie (etapy wzrostu, pory roku) | pola widać na mapie i zajmują miejsce — decyzja przestrzenna, nie tylko liczba |
| Dokumentacja | cała dokumentacja gry w `examples/14_imperium/doc/`; nowe elementy silnika — w `doc/` silnika | jak 13_space |

---

## 2. Teoria przewodnia: hierarchiczne sieci logistyki

Każda epoka dokłada **warstwę sieci**, która rozwiązuje wąskie gardło poprzedniej. Stare warstwy nie
znikają — zostają tam, gdzie skala jest mała.

| Warstwa | Ep. I | Ep. II | Ep. III | Ep. IV | Ep. V | Ep. VI |
|---|---|---|---|---|---|---|
| **Ostatnia mila** (budynek↔flaga↔skład) | tragarze | + bruk, osły, taczki | tragarze | tragarze | tragarze | **roboty logistyczne** w strefach fabryk |
| **Lokalna automatyzacja** (budynek→budynek) | — | — | **przenośnik mechaniczny** + podajnik (napęd z wału) | przenośnik parowy, rozdzielacze | przenośnik elektryczny, sortery | szybkie taśmy, roboty |
| **Regionalna** (skład→skład) | — | wozy | kolej konna | **kolej parowa** z sygnałami | ciężarówki, kolej elektryczna | kolej wielotorowa z sygnałami ścieżkowymi |
| **Globalna** (wyspa↔wyspa) | — | koga | galeon, kolonie | parowiec | frachtowiec | kontenerowiec |
| **Energia** | mięśnie, opał | **wały** (koło wodne, wiatrak) | przekładnie, większe koła | maszyna parowa | **sieć elektryczna**, rury | elektrownie, sieć inteligentna |

Gracz projektuje **huby** — składy, stacje, porty, węzły przeładunkowe — a nie pojedyncze przejazdy.
Liczba, którą optymalizuje, to **przepustowość (sztuki na minutę)**, widoczna na każdym węźle.

---

## 3. Silnik i gra: co gdzie

**Gotowe w silniku (`engine/`):** `feature/ai/road_network.h` (graf z pamięcią Dijkstry), `core/slot_ref.h`
(`Ref<T>`/`SlotFreeList`), `feature/ai/nav_grid` (A*), `feature/ai/crowd`, `object/terrain` +
`applyTerrainLayers`, ocean, skydome z porą dnia, roślinność, modele glTF z teksturami i animacją
(`GltfAnimator`), impostory i LOD, komórki renderu, instancing, `core/noise.h`, GUI (`GuiToolbar`, `GuiCard`,
`GameSettingsWindow`, `ShapeOverlay`, `PixelIcon`, `GuiGraph`), `ParticleSystem`, `AudioSystem`,
`RtsCameraController`, `camera_picking`, `GameSettings`.

**Zasada podziału:** silnik dostaje tylko to, co przyda się grom różnych gatunków. Mechaniki gier
ekonomicznych (tragarze, zlecenia, terytorium, taśmociągi, kolej, sieci mocy, roboty) zostają w grze,
w katalogu `logistics/` i `world/` — jak w 10_settlers.

**Do dopisania w silniku**, w kolejności potrzeb:

| Kiedy | Element silnika | Opis |
|---|---|---|
| E0 | `object/terrain_islands.h` | maska dużej mapy: wyspy główne + małe wyspy (szum + odległość od środków) dla `Terrain::setHeightmap` |
| E0 | duży teren | sprawdzenie i ewentualne poprawki wydajności jednego dużego terenu (LOD, komórki, cienie przy dużym oddaleniu) |
| E1 | `MeshBuilder` z UV i atlasem tekstur | wszystkie bryły z poprawnym UV, materiał z atlasem (deski, kamień, tynk, strzecha, dachówka, cegła); budynki z części z teksturami |
| E2 | tłumy postaci glTF | wiele animowanych postaci naraz: wspólne klipy, LOD animacji (dalekie postacie rzadziej liczone, najdalsze bez szkieletu), instancing szkieletów |
| E2 | pola uprawne | rysowanie tysięcy roślin uprawnych z instancingiem i etapem wzrostu jako parametrem (bez przebudowy siatek) |
| E3a | `object/river` | rzeki: wcięcie koryta w mapie wysokości, powierzchnia wody wzdłuż ścieżki, kierunek i siła nurtu |
| E3a | pory roku w renderze | śnieg na terenie i dachach (warstwa sterowana parametrem), barwa roślinności, zamarzająca woda |
| E7 | `feature/ai/water_routes` | trasa statku po wodzie z `NavGrid` + wygładzenie |
| E12 | `feature/sim/diffusion_grid.h` | siatka dyfuzji (zanieczyszczenie, hałas, atrakcyjność) z aktualizacją na wątkach |
| E17 | widok strategiczny | nakładka mapy politycznej i logistycznej przy dużym oddaleniu, LOD do symboli |

**W grze (`examples/14_imperium/logistics/`, `world/`):** rdzeń logistyki dostosowany z 10_settlers
(zlecenia z finansowaniem i rezerwacją, automat tragarza, przydział zadań, trasy, **wiele rozłącznych
sieci** — `NetworkId` od E1, `TransportLeg` od E5 (wozy) i w pełni od E7 (statki)), terytorium, sieć mocy (`FlowNetwork` — wały, para, prąd, rury), pas
taśmociągu w kodowaniu odstępów (E10), kolej z sygnałami (E13), roboty logistyczne (E19). Każdy z nich ma
testy bez okna w `tests/imperium_tests.cpp`.

---

## 4. Warstwy i pliki (jak w Osadnikach)

```
examples/14_imperium/
  main.cpp                    tylko main() + mapa plików
  CMakeLists.txt              biblioteka imperium_rules (bez okna) + binarka
  rules/  imp_defs.h          typy: Good, BuildingType, Recipe, ClassDef, NeedDef, TechDef, EpochDef...
          defs_epoch1..6.cpp  tabele każdej epoki (towary, budynki, receptury, potrzeby, technologie)
          needs.h/.cpp        wzrost / awans / spadek klasy (czyste funkcje)
          tech_tree.h/.cpp    drzewko technologii i ustrojów, warunki epok, wielkie projekty
          seasons.h/.cpp      kalendarz, pory roku, mnożniki produkcji
  logistics/ transport*.cpp  rdzeń logistyki (z 10_settlers): zlecenia, tragarze, sieci, TransportLeg
          flow_network.h      sieć mocy (wały, para, prąd, rury)
          belt_lane.h, rail.cpp, robots.cpp   taśmociągi, kolej, roboty (późniejsze epoki)
          territory.cpp       terytorium
  model/  world_state.h       dane: Flag, Road, Carrier, Building, FieldPlot, House, Market, Depot, Vehicle, Ship, Port,
                              Shaft, BeltLane, Train, Signal, PowerLine, Pipe, Robot, TransportLeg...
  world/  imp_world.h + world_*.cpp   symulacja (bez wejścia, GUI, silnika renderującego)
          world_roads.cpp       flagi, drogi, mosty, sieci (adapter do logistics/)
          world_goods.cpp       zlecenia, rezerwacje, limity zapasów, TransportLeg
          world_production.cpp  warsztaty, receptury, robotnicy, produkty uboczne
          world_fields.cpp      poletka uprawne, pastwiska, wzrost upraw, praca rolników
          world_population.cpp  domy, targi, potrzeby, awans, zadowolenie
          world_science.cpp     nauka, kultura, granice, ustroje, wielkie projekty
          world_seasons.cpp     pory roku, zdarzenia (pożar, epidemia, susza, sztorm)
          world_power.cpp       wały, para, sieć elektryczna (FlowNetwork)
          world_sea.cpp         porty, stocznie, statki, trasy, kupcy, piraci
          world_belts.cpp       taśmociągi, podajniki, rozdzielacze (Ep. III+)
          world_rail.cpp        kolej, stacje, sygnały, rozkłady (Ep. III+)
          world_pollution.cpp   zanieczyszczenie, atrakcyjność (Ep. IV+)
          world_fluids.cpp      rury, zbiorniki, rafinerie (Ep. V+)
          world_robots.cpp      roboty logistyczne (Ep. VI)
          world_save.cpp        zapis/wczytanie (lista pól jak w Osadnikach)
  ai/     rival_ai.cpp          rywal (planista potrzeb jak AI Osadników), merchant_ai.cpp (kupcy, piraci)
          autoplay_bot.cpp      bot grający za gracza wg celów epoki
  app/    imp_app.h + app_*.cpp  prezentacja: modele, kamera, wejście, HUD, panele, dźwięk, cząsteczki
          app_buildings.cpp     budynki z części z teksturami, warianty epok, etapy budowy
          app_people.cpp        postacie glTF: animacje chodzenia, niesienia (towar w rękach), pracy
          app_fields.cpp        rysowanie poletek i upraw (etapy wzrostu, pory roku)
  test/   app_tests.cpp + tests_*.cpp   test UI + testy symulacji
  doc/    plan.md (ten plik), potem: jak_dziala_gra.md, lancuchy.md, logistyka.md, podrecznik.md
tests/imperium_tests.cpp      testy bez okna (ctest) na imperium_rules + world
```

`World` nie zna `Engine`. Teren dostaje przez interfejs `TerrainQuery` (jak 11_rpg), a zdarzenia
(dźwięk, komunikat, efekt) zgłasza do kolejek, które czyta aplikacja.

---

## 5. Model symulacji — wspólne struktury

- **Towar:** `enum class Good : uint8_t` + tabela `goodDef` (nazwa, kolor, waga, epoka, ikona).
  Łącznie ok. 110 towarów w sześciu epokach; miejsce na 255.
- **Usługa:** woda ze studni, kultura, higiena, prąd w domu — **nie są towarami**, działają zasięgiem
  budynku (mniej ruchu na drogach).
- **Sieć (`NetworkId`):** każda flaga, skład i budynek należy do jednej sieci dróg. Wyspa, brzeg rzeki bez
  mostu albo odcięta dzielnica to osobne sieci. Zlecenie między sieciami rozbija się na **`TransportLeg`**:
  tragarz → bufor portu/stacji → statek/pociąg/wóz → bufor → tragarz → cel. Bufory mają limity i priorytety.
- **Flaga:** węzeł grafu dróg; przy budynku miejsce odkładania wyrobów i odbioru (pełna flaga wstrzymuje warsztat).
- **Odcinek drogi:** dwie flagi, łamana, długość, poziom (ścieżka / bruk / asfalt), most.
- **Tragarz (pula, jak w 10_settlers):** wolny tragarz dostaje zlecenie, idzie do źródła, bierze towar i niesie
  go całą trasą do celu; ruch wzdłuż łamanych z `RoadNetwork`, bez A*.
- **Zlecenie transportu:** (towar, skąd, dokąd) z finansowaniem i rezerwacją; odbiory z flag i dostawy
  prosto z flag. Przydział: najbliższy wolny tragarz po odległości w sieci (pamięć Dijkstry).
- **Budynek:** typ, budowa (dostarczone/potrzebne), wejścia i wyjścia z limitami, robotnicy, moc (0..1),
  postęp receptury, `StallReason`. Receptura może mieć **kilka wyjść** (produkty uboczne) i proporcje wejść.
- **Poletko (`FieldPlot`):** należy do farmy, pastwiska, winnicy albo plantacji; stawiane przez gracza
  w zasięgu budynku (np. farma 4–8 poletek 3×3, pastwisko 2–4 większych). Stan: zasiane / rośnie (etap 0..1) /
  gotowe / zebrane; rolnik idzie na poletko, sieje i zbiera, plon trafia na flagę farmy. Wzrost zależy od
  pory roku, suszy i nawadniania; zimą poletka leżą odłogiem. Wydajność farmy = liczba poletek x plon.
- **Dom i Targ:** dom: klasa, mieszkańcy, zaspokojenie każdej potrzeby, zadowolenie. Targ: zapas z limitem,
  zasięg; domy co N kroków konsumują z zapasu. Karta domu pokazuje **pokrycie %**.
- **Zadowolenie → wydajność:** zaspokojone potrzeby luksusowe dzielnicy przyspieszają jej robotników
  (do +25%), głodna dzielnica spowalnia zakłady (x0,75).
- **Pojazdy** (wóz, pociąg, ciężarówka, statek): pętla przystanków z regułami „załaduj X do N / wyładuj
  wszystko / czekaj na pełny”, ładownia, paliwo od Ep. IV (węgiel, potem ropa — dowożone fizycznie).
- **Sieci przepływu** (`FlowNetwork`): wały, para, prąd, ciecze — źródła, odbiorcy, przepustowość połączeń,
  proporcjonalny podział przy przeciążeniu.
- **Nauka i kultura:** tabliczki, księgi, dzienniki badań, dyski danych to zwykłe towary; liczą się po
  fizycznym dostarczeniu do Biblioteki / Uniwersytetu / Laboratorium / Centrum Danych.
- **Terytorium:** budowa kopalń, lasów, pól i pastwisk **tylko na własnym terenie**; kultura i strażnice go
  poszerzają, sąsiad konkuruje.
- **Powody:** każda trudna do zobaczenia decyzja ma enum — `StallReason` (brak surowca, robotników,
  tragarzy, mocy, paliwa, pełna flaga, kopalnia bez jedzenia, zima, wyłączony), `NeedState`, `UpgradeBlock`.

---

## 6. Fundament logistyki (wspólny dla wszystkich epok)

| Pojęcie | Wartość / zasada |
|---|---|
| Prędkość tragarza | pusty 2,5 m/s, objuczony 2,0 m/s; bruk +40%, asfalt +60% |
| Pojemność tragarza | 1 sztuka (taczka 2, osioł 2 i wolniej 1,6 m/s) |
| Przepustowość 1 tragarza | ~8–11 szt./min na krótkiej trasie (z powrotem) |
| Pojemność flagi | 8 towarów; pełna flaga wstrzymuje źródło |
| Teren drogi | każde nachylenie; nie wolno tylko w wysokich górach (> 32 m, skała) - trasa woli łagodne zbocza (koszt w A*) |

**Automat tragarza:** wolny → czeka na zlecenie → idzie do źródła → bierze 1 sztukę → niesie do celu →
oddaje → wraca do puli. Usunięta droga w trakcie niesienia: tragarz szuka nowej trasy, a bez niej odkłada
towar na najbliższej fladze (towar nie ginie). Brak wolnego tragarza → zlecenie czeka (`NoCarrier`),
kolejka widoczna na HUD.

**Budowa budynku:** plac budowy → fizyczna dostawa materiałów (deski i kamień; od Ep. II też narzędzia,
później cegła, stal, beton) → budowniczy z puli pracuje → gotowy budynek potrzebuje robotników.

**Podgląd wąskich gardeł:** kolor flag (zielona < 50%, żółta 50–80%, czerwona > 80%), bezczynni i zajęci
tragarze, **panel przepływów** (każdy towar: produkcja i zużycie na minutę, największy niedobór na górze),
przepustowość każdego węzła, karta budynku z `StallReason`, tryb debug z trasami.

---

## 7. Pory roku, zdarzenia i presja

**Kalendarz:** rok = 24 min gry przy x1 (4 pory po 6 min). Zima jest pierwszym „przeciwnikiem” gry.

| Pora | Skutki |
|---|---|
| Wiosna | sadzenie pól, przyrost owiec x1,5 |
| Lato | pełne plony, susza możliwa (pola −50% bez nawadniania) |
| Jesień | zbiory: pola oddają cały plon naraz (piki transportu!) |
| Zima | pola i pastwiska stoją, rybacy −50%, rzeki zamarzają (koło wodne stoi, piesi chodzą po lodzie), domy zużywają **opał** (od Ep. IV węgiel); bez zapasów dom traci mieszkańców |

**Zdarzenia** (częstość rośnie z gęstością zabudowy, ostrzeżenie przed skutkiem):

| Zdarzenie | Od epoki | Przyczyna | Ochrona |
|---|---|---|---|
| Pożar | I | gęsta zabudowa drewniana, piece | Studnia w zasięgu, potem Straż ogniowa; cegła zmniejsza ryzyko |
| Epidemia | II | gęstość bez higieny | Łaźnia, potem Szpital, wodociąg |
| Susza | II | lato, losowo | nawadnianie (rowy z rzeki, pompy) |
| Sztorm | II | morze | port osłonięty, większe statki |
| Piraci | III | szlaki morskie | eskorta, fort przybrzeżny |
| Strajk | IV | niezadowoleni Robotnicy | potrzeby, ustroje |
| Smog / choroby płuc | IV | zanieczyszczenie | filtry, odległość dzielnic od przemysłu |
| Awaria sieci | V | przeciążenie sieci elektrycznej | zapas mocy, transformatory |
| Awaria reaktora | VI | brak chłodzenia / dostaw | ciągłe dostawy wody i części |

**Miękka porażka:** nie ma ekranu przegranej, ale dzielnice pustoszeją, kupcy obniżają ceny skupu przy
nadpodaży, sąsiad obejmuje potrzebne wyspy, a zadłużenie (ujemne złoto) wyłącza utrzymywane budynki.

**Cele epoki:** 8–12 zadań na epokę („nakarm 30 Osadników”, „zbuduj Bibliotekę”, „przetrwaj zimę bez
utraty mieszkańców”). Pierwsze cele są samouczkiem (podświetlenie przycisku, krótki tekst). Bot autoplay
wykonuje je po kolei.

---

## 8. EPOKA I — Pradawna Osada (Antyk)

**Miks:** ~70% logistyka, ~20% granice i nauka, ~10% potrzeby mieszkańców.
**Wąskie gardło, które zostawia:** tragarze nie nadążają przy kilkudziesięciu warsztatach.

### 8.1 Start i cel
- Wóz osadniczy (po rozłożeniu = **Ratusz / Skład Główny**), 12 osadników, zapas: 30 desek, 30 kamienia, 10 ryb.
- Rywal startuje tak samo na drugiej wyspie głównej; w Ep. I jest za morzem i widać go tylko w statystykach
  i na podglądzie mapy (porównanie ludności, nauki, kultury).
- Cel: technologia **Obróbka Żelaza**, Biblioteka, 1 Strażnica, ≥ 50 Osadników, przetrwana pierwsza zima.

### 8.2 Klasa: Osadnicy (poziom 1) — Chata Osadnika, 4 osoby

| Potrzeba | Zaspokaja | Typ | Brak |
|---|---|---|---|
| Woda | Studnia w zasięgu (usługa) | podstawowa | brak wzrostu, powolny spadek |
| Żywność | Ryba **lub** Mięso (Targ) | podstawowa | spadek populacji |
| Opał (zima) | Kłody (Targ) | sezonowa | zimą spadek populacji |
| Odzież | Odzież skórzana | rozwojowa | blokuje awans |
| Wspólnota | Ognisko Rady (usługa) | rozwojowa | wolniejszy przyrost |

Wzrost: woda + żywność → 1 osoba / 30 s do 4. Spadek: brak żywności → 1 osoba / 40 s.
Zadowolenie z potrzeb rozwojowych: mnożnik przyrostu 0,5–1,5.

### 8.3 Budynki (koszt deski/kamień)

| Budynek | Koszt | Wejście → Wyjście | Cykl | Rob. | Uwagi |
|---|---|---|---|---|---|
| Ratusz / Skład | start | magazyn | — | 0 | 3×3 |
| Chata Osadnika | 6/4 | mieszka 4 | — | — | 2×2 |
| Studnia | 2/6 | usługa: woda | — | 0 | zasięg |
| Targ | 6/4 | przyjmuje towary potrzeb | — | 1 | zasięg, limit zapasu |
| Ognisko Rady | 3/3 | usługa: wspólnota + kultura | — | 0 | zasięg |
| Chata Rybaka | 4/2 | → Ryba | 10 s | 1 | nad wodą |
| Chata Łowczego | 4/2 | → Mięso + Skóra | 12 s | 1 | w lesie |
| Chata Drwala | 4/1 | → Kłody | 6 s | 1 | przy lesie |
| Leśniczy | 2/1 | sadzi drzewa | 15 s | 1 | **bez technologii** (potrzebny od E1); sadzi w swoim zasięgu, drzewa rosną widocznie |
| Tartak | 6/2 | Kłody → Deski | 3 s | 1 | |
| Kamieniołom | 4/4 | → Kamień | 8 s | 1 | złoże wyczerpywalne |
| Garbarz | 5/3 | Skóra → Odzież skórzana | 10 s | 1 | |
| Glinianka | 4/2 | → Glina | 8 s | 1 | nad wodą/rzeką |
| Skryptorium | 6/3 | Glina → Tabliczka | 12 s | 1 | **dostępne od startu** |
| Biblioteka | 8/6 | Tabliczki → Nauka | — | 1 | **dostępna od startu** |
| Mielerz | 4/3 | Kłody → Węgiel drzewny | 12 s | 1 | |
| Kopalnia rudy brązu | 5/4 | → Ruda brązu | 9 s | 1 | złoże, na własnym terenie |
| Odlewnia brązu | 8/6 | Ruda brązu + Węgiel drzewny → Brąz | 14 s | 2 | |
| Brązownik | 7/5 | Brąz → Włócznia | 10 s | 1 | |
| Strażnica | 6/6 | Włócznia + Żywność → wojak | — | 1 | przesuwa granicę |
| Kapliczka | 4/6 | usługa: wspólnota + kultura | — | 0 | po Ognisku |

**Towary Epoki I (13):** kłody, deski, kamień, ryba, mięso, skóra, odzież skórzana, glina, tabliczka,
węgiel drzewny, ruda brązu, brąz, włócznia. Opał = kłody (jeden towar paliwa w Ep. I).
Zmiana względem wcześniejszego projektu: miedź i cyna połączone w **rudę brązu**; len, płótno i cegła
przechodzą do Ep. II, amfory usunięte (nie miały celu poza ozdobą łańcucha).

### 8.4 Łańcuchy

```
Kłody ─Tartak─► Deski ─► budowa
Kłody ─Mielerz─► Węgiel drzewny ─┐
Ruda brązu ──────────────────────┴─Odlewnia─► Brąz ─Brązownik─► Włócznia ─► Strażnica
Mięso + Skóra (Łowca) ; Skóra ─Garbarz─► Odzież skórzana ─► Targ
Ryba / Mięso / Kłody (opał) ─► Targ ─► domy
Glina ─Skryptorium─► Tabliczka ─Biblioteka─► Nauka
```

### 8.5 Nauka, kultura, granice
- Tabliczka liczy się **dopiero po odłożeniu w Bibliotece**. Jeden aktywny cel nauki, pozostałe w kolejce
  dostają x0,25. Brak Biblioteki = tabliczki zapychają flagę Skryptorium (czytelny błąd).
- Kultura z Ogniska i Kapliczki poszerza granice wokół Ratusza; Strażnica zajmuje teren i złoża.

Bez technologii od startu: Ratusz, Chata, Studnia, Targ, Ognisko, Rybak, Łowca, Drwal, Leśniczy, Tartak,
Kamieniołom, Glinianka, Skryptorium, Biblioteka.

| Technologia | Koszt | Wymaga | Odblokowuje |
|---|---|---|---|
| Obróbka Drewna | 20 | — | ulepszony Tartak (+50%), Drwal z piłą (+25%) |
| Garbarstwo | 30 | — | Garbarz |
| Kapliczki | 30 | — | Kapliczka |
| Koło i Oś | 50 | Obróbka Drewna | taczka tragarza |
| Szkutnictwo Przybrzeżne | 60 | Obróbka Drewna | łódź rybacka (+50% połowu), molo |
| Rolnictwo | 40 | — | wymagane dla farm Ep. II |
| Brązownictwo | 80 | — | Kopalnia, Mielerz, Odlewnia, Brązownik, Strażnica |
| **Obróbka Żelaza** | 120 | Brązownictwo | **wejście w Epokę II** |

### 8.6 Przejście: wielki projekt **Kamienny Krąg** (kamień 40, deski 20, brąz 10) + Obróbka Żelaza +
50 Osadników + Biblioteka + Strażnica. Komunikat „Nowa Epoka”, stare budynki zostają.

### 8.7 Testy Epoki I
Towar przechodzi sieć 5 flag (licznik sztuk się zgadza); pełna flaga wstrzymuje warsztat; usunięta droga
nie gubi towaru; budowa tylko z dostarczonych materiałów; za mało tragarzy = kolejka bez zakleszczenia; dom
bez wody nie rośnie; zimą dom bez opału traci ludzi; Odlewnia stoi bez węgla; tabliczka liczy się po
dostarczeniu; Strażnica odblokowuje kopalnię na nowym złożu; budowa poza terytorium zabroniona.

---

## 9. EPOKA II — Wiek Rzemiosła i Żagli (Średniowiecze)

**Miks:** ~45% potrzeby i handel, ~35% logistyka, ~20% granice i ustroje.
**Wąskie gardło, które zostawia:** przemysł potrzebuje coraz więcej rąk i transportu niż daje osada.

### 9.1 Klasa: Mieszczanie (poziom 2) — Kamienica, 10 osób

| Potrzeba | Zaspokaja | Poziom |
|---|---|---|
| wszystkie potrzeby Osadnika | jak wyżej | podstawowa |
| Chleb | Piekarnia → Targ | rozwojowa |
| Piwo | Browar → Tawerna (usługa) | rozwojowa |
| Ubranie wełniane | Krawiec → Targ | rozwojowa |
| Świątynia, Łaźnia | usługi | rozwojowe |

Awans Chata → Kamienica: wszystkie potrzeby naraz; awans podnosi limit do 10 i zmienia model.

### 9.2 Budynki (koszt deski/kamień/narzędzia)

| Budynek | Koszt | Wejście → Wyjście | Cykl | Rob. | Uwagi |
|---|---|---|---|---|---|
| Kamienica | 10/6/0 + cegła 4 | mieszka 10 | — | — | awans |
| Cegielnia | 6/4/1 | Glina + Kłody → Cegła | 10 s | 1 | budowa Ep. II, mniejsze ryzyko pożaru |
| Świątynia | 10/8/3 | usługa + kultura | — | 1 | |
| Łaźnia | 8/8/3 | usługa: higiena | — | 1 | przeciw epidemii |
| Farma Pszenicy / Jęczmienia / Chmielu / Lnu | 6/2/1 | → plon | wzrost ~3 min | 1–2 | + 4–8 poletek 3×3 stawianych obok (koszt poletka: 1 deska); zimą stoją |
| Młyn | 10/4/3 | Pszenica → Mąka | 6 s | 1 | moc z wału |
| Piekarnia | 8/4/2 | Mąka + Kłody → Chleb | 8 s | 1 | |
| Browar | 8/4/3 | Jęczmień + Chmiel → Piwo | 12 s | 1 | |
| Tawerna | 8/6/2 | Piwo → usługa + kultura | — | 1 | |
| Farma Owiec | 6/2/1 | → Wełna | 18 s | 1 | + 2–4 pastwiska (płot) z widocznymi owcami |
| Przędzalnia | 8/3/2 | Wełna → Tkanina wełniana | 6 s | 1 | moc z wału |
| Krawiec | 6/3/2 | Tkanina wełniana → Ubranie wełniane | 8 s | 1 | |
| Tkacz lnu | 5/2/1 | Len → Płótno | 8 s | 1 | żagle |
| Kopalnia Żelaza | 8/6/**brąz 3** | → Ruda żelaza | 9 s | 1 | **zjada** chleb lub mięso; koszt w brązie — patrz §9.3 rozruch |
| Huta Żelaza | 12/8/**brąz 4** | Ruda żelaza + Węgiel drzewny → Sztabka | 14 s | 2 | koszt w brązie |
| Kuźnia Narzędzi | 10/6/**brąz 4** | Sztabka + Kłody → Narzędzia | 12 s | 1 | moc z wału; koszt w brązie |
| Płatnerz | 10/6/4 | Sztabka → Miecz i tarcza | 12 s | 1 | wojsko później |
| Popielnik | 4/2/0 | Kłody → Potaż | 10 s | 1 | |
| Piaskownia | 4/2/1 | → Piasek | 8 s | 1 | brzeg |
| Huta Szkła | 10/6/4 | Piasek + Potaż → Szkło | 12 s | 1 | |
| Papiernia | 10/4/3 | Kłody → Papier | 10 s | 1 | nad rzeką, moc z wału |
| Skryptorium Średniowieczne | 8/4/3 | Papier → Księga | 12 s | 1 | 1 księga = 5 tabliczek |
| Uniwersytet | 16/10/6 | Księgi + Szkło → Nauka, kultura | — | 2 | wielki projekt epoki |
| Koło Wodne / Wiatrak | 8/6/3, 6/4/3 | → moc | — | 0 | rzeka / wzgórze; zimą koło stoi |
| Wał transmisyjny | 1/0/0 za odcinek | przesyła moc | — | — | proste odcinki, podpory |
| Stajnia Osłów | 6/4/2 | → osioł w puli | — | 1 | |
| Wozownia, Skład Regionalny | 10/6/3, 10/6/2 | wozy 8 szt., huby | — | 1 / 0 | |
| Port, Stocznia | 14/10/5, 16/10/6 | Deski + Płótno + Narzędzia → Koga | — | 1 / 2 | nad wodą |

**Towary Epoki II (ok. 22 nowe):** cegła, pszenica, mąka, chleb, jęczmień, chmiel, piwo, wełna, tkanina
wełniana, ubranie wełniane, len, płótno, ruda żelaza, sztabka żelaza, narzędzia, miecz i tarcza, potaż,
piasek, szkło, papier, księga, złoto.

### 9.3 Najważniejsze mechanizmy
- **Narzędzia jako materiał budowy:** bez narzędzi nie powstaną budynki Ep. II → pętla żelazo → narzędzia → rozwój.
- **Rozruch narzędzi (bez martwej pętli):** łańcuch, który robi narzędzia (Kopalnia Żelaza, Huta, Kuźnia),
  kosztuje **brąz** z Ep. I zamiast narzędzi, a Kuźnię, Młyn i Piekarnię obsługują Osadnicy (Mieszczanie powstają
  dopiero z awansu chat). Pierwsze narzędzia są więc dostępne od razu z gospodarki Ep. I — bez „darów epoki”.
  **Zasada dla wszystkich epok:** budynek produkujący towar X nie może kosztować X, a każdy towar z kosztów
  budowy epoki musi być osiągalny z budynków poprzedniej epoki. Pilnuje tego test statyczny tabel
  (`epochBootstrapTest`: graf „koszt budowy → kto produkuje” bez cykli od stanu startowego epoki).
- **Logistyka:** bruk (+40%), osły i taczki w puli, **wozy** skład→skład bez zatrzymywania na flagach,
  **przeładunek** z regułami „przyjmij/oddaj do N” i priorytetem wejścia, **limity zapasów** na budynkach i
  składach. Rozdział ról: tragarz = ostatnia mila, wóz = magistrala, statek = między wyspami.
- **Energia mechaniczna:** koło wodne (rzeka, zimą stoi), wiatrak (wzgórze, zmienny wiatr), wały;
  odbiorca z mocą x2 szybciej i bez opału; przeciążenie dzieli moc proporcjonalnie.
- **Morze:** wyspy surowcowe (bogata ruda żelaza, chmiel, owce), port + skład zakłada nową sieć, koga
  (ładownia 4 × 20) na pętli przystanków, `TransportLeg` przez bufory portów.
- **Kupcy i złoto:** neutralne statki kupują nadwyżki (cena spada przy nadpodaży); złoto idzie na
  utrzymanie, technologie, dzierżawę, opłaty portowe.
- **Rywal (od startu):** buduje na swojej wyspie głównej tą samą ekonomią; w Ep. II wysyła kogi po małe
  wyspy — kto pierwszy postawi port i strażnicę, ten ma wyspę. Umowy handlowe z rywalem, bez wojny.
- **Ustroje** (kultura, wykluczające się karty): Cechy Rzemieślnicze (+25% kuźnie i tkalnie, −10%
  zadowolenia), Wolny Handel Morski (+2 miejsca ładunku, −15% ceł), Prawo Osadnicze (szybsze zajmowanie
  terenu, wolniejsza asymilacja) i 3–4 inne.

### 9.4 Technologie Epoki II

Nauka: tabliczka = 1 punkt, **księga = 5 punktów**. Bez technologii od wejścia w Ep. II: Kamienica,
Kopalnia Żelaza, Huta Żelaza, Kuźnia Narzędzi (odblokowuje je Obróbka Żelaza z Ep. I), Targowisko większe (limit x2).

| Technologia | Koszt | Wymaga | Odblokowuje |
|---|---|---|---|
| Ceglarstwo | 80 | — | Cegielnia (cegła potrzebna do awansu w Kamienicę) |
| Młynarstwo | 100 | Rolnictwo | Farma Pszenicy z poletkami, Młyn, Piekarnia |
| Piwowarstwo | 120 | Rolnictwo | Farma Jęczmienia, Farma Chmielu, Browar, Tawerna |
| Hodowla | 120 | Rolnictwo | Farma Owiec z pastwiskami, Przędzalnia, Krawiec |
| Religia | 100 | — | Świątynia |
| Higiena | 100 | Ceglarstwo | Łaźnia |
| Brukowanie | 80 | — | Droga brukowana |
| Hodowla Osłów | 80 | Hodowla | Stajnia Osłów |
| Wozy i Składy | 120 | Koło i Oś | Wozownia, Skład Regionalny, przeładunek |
| Limity Zapasów | 60 | — | limity na budynkach i składach |
| Mechanika Wodna | 150 | — | Koło Wodne, Wał transmisyjny |
| Wiatraki | 120 | Mechanika Wodna | Wiatrak, Młyn z mocą |
| Tkactwo Lnu | 80 | Rolnictwo | Farma Lnu, Tkacz lnu (płótno na żagle) |
| Szkutnictwo Morskie | 180 | Szkutnictwo Przybrzeżne, Tkactwo Lnu | Port, Stocznia, Koga |
| Szklarstwo | 150 | Ceglarstwo | Popielnik, Piaskownia, Huta Szkła |
| Papiernictwo | 150 | Mechanika Wodna | Papiernia, Skryptorium Średniowieczne (księgi) |
| Płatnerstwo | 120 | — | Płatnerz |
| Prawo Miejskie | 100 | Religia | karty ustrojów (Rada Miejska) |
| **Mechanika Precyzyjna** | 300 | Mechanika Wodna, Płatnerstwo | warunek Ep. III; w Ep. III: Warsztat Przekładni, Zegarmistrz |
| **Nawigacja Oceaniczna** | 300 | Szkutnictwo Morskie | warunek Ep. III; w Ep. III: Galeon |
| **Chemia Podstawowa** | 300 | Szklarstwo, Papiernictwo | warunek Ep. III; w Ep. III: Saletrzarnia, Prochownia (bada się księgami w Ep. II — wiedza „alchemików” z hut szkła; saletra i siarka pojawiają się dopiero w Ep. III) |

Łącznie ok. 2 600 punktów (≈ 520 ksiąg) — przy 3–4 skryptoriach średniowiecznych ok. 60–70 min nauki.

### 9.5 Przejście: wielki projekt **Uniwersytet** (zasilany Księgami i Szkłem) + Mechanika Precyzyjna,
Nawigacja Oceaniczna, Chemia Podstawowa + 200 Mieszczan (strojenie do ~90 min gry). **Koniec wersji v1.**

### 9.6 Testy Epoki II
Awans wymaga wszystkich potrzeb (po kolei brak każdej blokuje); kopalnia żelaza stoi bez żywności; budowa
czeka na narzędzia; **rozruch: z samego stanu po Ep. I (bez narzędzi) da się dojść do Kuźni i pierwszych
narzędzi**; `epochBootstrapTest` dla tabel każdej epoki; targ z limitem nie przyjmuje nadwyżki, dwa targi obsłużą dwie dzielnice; bruk skraca
dostawę; wóz jedzie skład→skład bez flag; przeładunek respektuje priorytet; podział mocy przy przeciążeniu;
przerwany wał odcina odbiorców; zimą koło wodne stoi; statek przewozi rudę w pętli; `TransportLeg` nie gubi
towaru między wyspami; kupiec płaci za nadwyżkę; złoto ma odpływ; epidemia bez Łaźni.

---

## 10. EPOKA III — Wiek Odkryć i Przekładni (Renesans)

> **Koncepcja, nie specyfikacja** (dotyczy też §11–13): technologie bez kosztów, budynki bez tabel. Pełna
> specyfikacja powstaje przed rozpoczęciem etapów danej wersji.

**Miks:** ~35% handel i kolonie, ~35% pierwsza automatyzacja, ~30% nauka i dyplomacja.
**Wąskie gardło, które zostawia:** moc z rzek i wiatru nie wystarcza; drewno się kończy.

### 10.1 Klasa: Inżynierowie (poziom 3) — Dom Inżyniera, 16 osób
Potrzeby ponad Mieszczan: **szkło okienne**, **gazety** (Drukarnia), **zegarki** (Zegarmistrz),
**przyprawy** (z kolonii), **wino** (winnice na ciepłej wyspie, beczki), usługi: **Szkoła** (warunek awansu)
i **Teatr**. Inżynierowie obsługują warsztaty precyzyjne i stacje napędowe przenośników (moc + operator).

### 10.2 Nowe łańcuchy
```
Sztabka żelaza ─Warsztat Przekładni─► Koła zębate ─► przenośniki, podajniki, zegarki, maszyny
Papier + Sadza (Mielerz) ─Drukarnia─► Gazety
Koła zębate + Szkło + Mosiądz ─Zegarmistrz─► Zegarki
Szkło ─Szlifiernia─► Soczewki ─► Luneta (nawigacja), Obserwatorium (nauka)
Winogrona ─Tłocznia─► Moszcz ; Deski + Sztabka ─Bednarz─► Beczki ; Moszcz + Beczki ─Piwnica─► Wino
Saletra (saletrzarnia) + Siarka (wulkaniczna wyspa) + Węgiel drzewny ─Prochownia─► Proch ─► kopalnie (szybsze), forty
Miedź + Cynk ─Odlewnia─► Mosiądz
Węgiel kamienny (pierwsze kopalnie) ─► kuźnie i huty (zamiast węgla drzewnego, las odpoczywa)
```

### 10.3 Logistyka i energia
- **Przenośnik mechaniczny** (taśmociąg, ~1,5 szt./s) i **podajnik** (ramię zabiera z budynku i kładzie na
  taśmę): lokalna automatyzacja między sąsiednimi budynkami. Odcinek taśmy rusza, gdy jego **stacja napędowa**
  ma **moc z wału i operatora (1 Inżynier)**; sama taśma i podajniki ludzi nie potrzebują. Przekładnie łączą
  świat wałów z taśmami (stąd tytuł gry).
- **Kolej konna** (drewniane szyny, wagony ciągnięte przez konie, 20 szt.): kopalnia → skład.
- **Galeon** (6 × 30): dociera do dalekich małych wysp tej samej mapy (wcześniej zbyt daleko dla kogi) — kolonie z przyprawami, winogronami, siarką.
- **Piraci:** napadają statki bez eskorty; fort przybrzeżny, eskorta, uzbrojony galeon.

### 10.4 Dyplomacja: rywal (obecny od początku gry) wchodzi w Ep. III razem z graczem albo przed nim.
Nowe narzędzia: umowy handlowe z cłami, granice morskie, embargo, wykup małej wyspy. Konflikt bez armii lądowej.

### 10.5 Technologie: Druk, Przekładnie, Mechanika Precyzyjna, Optyka, Kartografia, Bankowość (kredyt z
odsetkami), Proch, Kolej Konna, Mosiądz, Górnictwo Węgla, **Maszyna Parowa** (wejście w Ep. IV).

### 10.6 Przejście: wielki projekt **Akademia Nauk** (zegarki, soczewki, księgi, mosiądz) + Maszyna Parowa
+ 150 Inżynierów. (Punkt kontrolny w środku wersji v2 — gra zapisuje się i można grać dalej.)

### 10.7 Testy: przenośnik stoi bez mocy wału; podajnik nie bierze z pustego budynku; taśma się zapełnia i
cofa produkcję; kolej konna wozi więcej niż tragarze na tej samej trasie (pomiar); piraci zabierają ładunek
bez eskorty; rywal nie dostaje towarów znikąd (bilans jak gracza).

---

## 11. EPOKA IV — Rewolucja Przemysłowa

**Miks:** ~45% automatyzacja i kolej, ~30% potrzeby (dwie gałęzie społeczne), ~25% ekologia i wojna.
**Wąskie gardło, które zostawia:** węgiel i para nie skalują się dalej, a zanieczyszczenie dusi miasta.

### 11.1 Klasy
- **Robotnicy** (gałąź z Osadników, Dom Robotniczy, 12 osób): obsługują fabryki, znoszą zanieczyszczenie.
  Potrzeby: chleb, **konserwy**, piwo, **ubranie robocze**, **węgiel do ogrzewania** (zima), Kościół, Szpital.
- **Inżynierowie** dostają nowe potrzeby: **kolej pasażerska** (dojazd do pracy), **kawa**, **oświetlenie
  gazowe** (gaz z Koksowni rurami), Opera. Mieszkają daleko od dymu.

### 11.2 Nowe łańcuchy
```
Węgiel ─Koksownia─► Koks + Gaz + Smoła
Ruda żelaza + Koks ─Wielki Piec─► Surówka ─Stalownia─► Stal
Stal ─Fabryka Maszyn─► Maszyny parowe, Parowozy, Szyny
Blacha (Walcownia) + Żywność ─Konserwiarnia─► Konserwy
Bawełna (kolonia) ─Przędzalnia mechaniczna─► Tkanina ─► Ubranie robocze
Wapień + Glina ─Cementownia─► Cement ─► budynki Ep. IV
Kawa (kolonia) ─Palarnia─► Kawa
```

### 11.3 Logistyka i energia
- **Maszyna parowa** (węgiel + woda → moc) — źródło dla wałów, przenośników i fabryk, bez rzeki.
- **Kolej parowa:** tory, stacje, **sygnały blokowe**, rozkład z warunkami („jedź, gdy pełny”, „czekaj
  60 s”); parowóz tankuje węgiel i wodę na stacjach (dowożone fizycznie). Pociągi pasażerskie wożą
  robotników do fabryk — zasięg pracy rośnie z siecią kolei.
- **Przenośnik parowy** (~3 szt./s), **rozdzielacze** i taśmy wielotorowe.
- **Parowiec** — niezależny od wiatru, potrzebuje węgla w portach.

### 11.4 Zanieczyszczenie i ekologia
Kominy i hałdy wypuszczają zanieczyszczenie do **siatki dyfuzji**; obniża ono atrakcyjność dzielnic
i zdrowie. Inżynierowie nie zamieszkają w zadymionej dzielnicy → gracz rozdziela **wyspy przemysłowe**
i **wyspy mieszkalno-naukowe** i łączy je flotą. Wycinka i kopalnie odkrywkowe zmieniają teren.

### 11.5 Wojna logistyczna (moduł, opcjonalny w ustawieniach partii)
Bez sterowania pojedynczymi żołnierzami: **forty i baterie** zużywają amunicję i żywność dowożone
fizycznie (koleją, statkiem). Odcięcie dostaw unieruchamia front. Rywal może zająć wyspę, której
garnizon nie dostaje zaopatrzenia. Cel: obrona i blokada, nie podbój świata.

### 11.6 Technologie: Koksowanie, Stal, Kolej, Sygnalizacja, Konserwowanie, Mechanizacja Przędzalnictwa,
Cement, Parowiec, Gazownictwo, Higiena Miejska, **Elektromagnetyzm** (wejście w Ep. V).

### 11.7 Przejście: wielki projekt **Pałac Wystawowy** (stal, szkło, maszyny parowe) + Elektromagnetyzm
+ 300 Robotników i 200 Inżynierów. **Koniec wersji v2.**

### 11.8 Testy: sygnał blokowy nie wpuszcza dwóch pociągów na blok; brak węgla na stacji zatrzymuje
parowóz; pociąg pasażerski poszerza zasięg pracy; zanieczyszczenie obniża atrakcyjność i blokuje awans
Inżynierów; fort bez amunicji przestaje się bronić; zimą dom robotniczy bez węgla traci ludzi.

---

## 12. EPOKA V — Wiek Elektryczności

**Miks:** ~40% sieci (prąd, rury), ~35% nauka i Uczeni, ~25% handel i dyplomacja.
**Wąskie gardło, które zostawia:** fabryki potrzebują tylu robotników, że brakuje ludzi do nauki.

### 12.1 Klasa: Uczeni (poziom 4) — Willa / Apartament, 20 osób
Nie produkują towarów — **generują naukę w Laboratoriach** (zużywając aparaturę i odczynniki).
Potrzeby: **prąd w domu** (usługa sieci), **radio**, **telefon**, odzież modna, kawa, czekolada,
**tramwaj** w zasięgu, Uniwersytet, Szpital, Kino. Wszystkie niższe klasy chcą prądu i światła elektrycznego.

### 12.2 Nowe łańcuchy
```
Węgiel / Woda (zapora na rzece) ─Elektrownia─► Prąd ─sieć wysokiego napięcia─► odbiorcy
Ropa (szyb) ─rurociąg─► Rafineria ─► Paliwo + Asfalt + Smary
Smoła / Ropa ─Zakłady Chemiczne─► Kwas, Nawozy (pola +50%), Tworzywa
Miedź ─Walcownia drutu─► Drut ─► sieć, silniki elektryczne
Szkło + Drut + Tworzywa ─Fabryka Lamp─► Lampy elektronowe ─► Radio, Telefon
Kakao (kolonia) + Cukier ─► Czekolada
Aparatura (Szkło, Drut, Stal) + Odczynniki (chemia) ─► Laboratorium (Uczeni) ─► Dzienniki badań ─► Nauka
```

### 12.3 Logistyka i energia
- **Sieć elektryczna** (`FlowNetwork` z przepustowością linii): elektrownie, słupy, transformatory;
  przeciążenie = spadek mocy, awaria przy dużym przeciążeniu.
- **Rury:** ropa, woda, gaz, chemikalia; pompy, zbiorniki, przepustowość rury.
- **Przenośnik elektryczny** (~6 szt./s), sortery (filtr towaru), podajniki szybkie.
- **Ciężarówki** na drogach asfaltowych (regionalnie zamiast wozów), **kolej elektryczna**, **tramwaje**
  wożące ludzi, **frachtowiec**.
- **Widok strategiczny:** przy dużym oddaleniu mapa polityczna i logistyczna (sieci, przepływy, granice).

### 12.4 Technologie: Elektryfikacja, Sieć Przesyłowa, Zapory, Rafinacja, Chemia Organiczna, Nawozy,
Silnik Spalinowy, Radio, Telefonia, Tworzywa, Medycyna, **Elektronika** (wejście w Ep. VI).

### 12.5 Przejście: wielki projekt **Centrum Badawcze** (lampy, drut, aparatura, beton) + Elektronika +
200 Uczonych.

### 12.6 Testy: przeciążona sieć dzieli moc proporcjonalnie; przerwana linia odcina dzielnicę; rura ma
limit przepustowości; rafineria zatrzymuje się, gdy jeden produkt uboczny nie ma odbiorcy (sedno łańcuchów
z wieloma wyjściami); Laboratorium bez Uczonych nie daje nauki; tramwaj poszerza zasięg dzielnicy.

---

## 13. EPOKA VI — Wiek Automatyzacji

**Miks:** ~50% automatyzacja w pełnej skali, ~30% wielkie projekty, ~20% ekologia i dyplomacja.

### 13.1 Mieszkańcy
Nowej klasy nie ma. **Uczeni** chcą: komputerów, samochodów, telewizji, opieki zdrowotnej, czystego
powietrza. **Automatyzacja** zmniejsza liczbę robotników w zakładach z robotami — wolni Robotnicy mogą się
przekwalifikować w Szkołach Technicznych (awans do Inżyniera), zamiast odejść.

### 13.2 Nowe łańcuchy
```
Piasek ─Huta Krzemu─► Krzem ─Fabryka Półprzewodników (czysta woda, prąd)─► Mikroprocesory
Mikroprocesory + Tworzywa + Drut ─► Komputery, Telewizory, Roboty, Sterowniki
Stal + Paliwo + Opony (kauczuk) ─Fabryka Samochodów─► Samochody
Uran (kopalnia) ─Zakład wzbogacania─► Paliwo jądrowe ─Elektrownia jądrowa (ciągłe chłodzenie)─► Prąd
Mikroprocesory + Chłodzenie + Prąd ─Superkomputer─► Dyski danych ─Centrum Danych─► Nauka
Filtry, Oczyszczalnie ─► spadek zanieczyszczenia (odzyskanie wysp przemysłowych)
```

### 13.3 Logistyka
- **Roboty logistyczne** w strefie zasięgu węzła: przejmują ostatnią milę w strefach fabryk (tragarze
  zostają w dzielnicach mieszkalnych i rolniczych).
- **Kolej wielotorowa z sygnałami ścieżkowymi**, stacje z wieloma peronami.
- **Kontenery:** 1 kontener = 20 sztuk jednego towaru; kontenerowce, dźwigi portowe, wagony kontenerowe —
  jedna jednostka przeładunku dla statku, pociągu i ciężarówki.
- **Szybkie taśmy** (~15 szt./s) — cel wydajności: 100 tys. przedmiotów na taśmach.

### 13.4 Wielkie projekty końcowe (zwycięstwo, do wyboru jeden)
- **Winda Orbitalna** — kilka etapów, tysiące elementów (stal kompozytowa, sterowniki, ogniwa), każdy
  etap dowieziony fizycznie.
- **Reaktor Fuzyjny** — ciągłe dostawy chłodzenia, prądu i mikroprocesorów przez cały czas budowy.
- **Złoty Wiek** (zwycięstwo kultury) — utrzymanie wysokiego zadowolenia wszystkich klas przez 2 lata gry.

### 13.5 Testy: robot nie wylatuje poza strefę; sygnał ścieżkowy nie zakleszcza skrzyżowania; kontener
przechodzi statek → pociąg → ciężarówkę bez utraty zawartości; reaktor bez chłodzenia wyłącza się
awaryjnie (zdarzenie, nie wybuch bez ostrzeżenia); wydajność: 100 tys. przedmiotów, 200 pociągów,
2000 robotów przy symulacji < 4 ms na klatkę.

---

## 14. Etapy pracy

Każdy etap kończy się grywalną, sprawdzoną wersją: build bez ostrzeżeń, `ctest`, `IMP_UITEST=1` (kilka
razy), autoplay od E2, walidacja Vulkan po zmianach renderu, zrzut `ENGINE_SCREENSHOT`, aktualizacja
`doc/`, README, changelog i pomocy w grze.

### Wersja v1 — Epoki I–II

| Etap | Zawartość | Silnik | Testy / weryfikacja |
|---|---|---|---|
| **E0** Szkielet | katalog, `imperium_rules`, menu z `GameSettingsWindow`, duża mapa (2 wyspy główne + małe), ocean, niebo, kamera RTS | `terrain_islands`, duży teren | zrzut `IMP_OPEN=game`, walidacja, pomiar klatki na całej mapie |
| **E1** Drogi i tragarze | `logistics/` dostosowane z 10_settlers (`NetworkId` w danych: zlecenie nie wychodzi poza swoją sieć), Ratusz-skład, flagi, drogi, pula tragarzy, budowa, Drwal/Leśniczy/Tartak/Kamieniołom, okno Gospodarka, panel przepływów, **zapis/wczytanie**; pierwsze budynki z teksturami | `MeshBuilder` z UV i atlasem | niezmienniki: zachowanie towarów, brak zakleszczeń, gwarancja dostawy; **hash stanu** (determinizm); zapis → wczytanie → zapis identyczny, także w trakcie niesienia |
| **E2** Osadnicy i rywal | domy, Studnia, Rybak, Łowca, Targ, Ognisko, potrzeby, robotnicy, postacie glTF (niesienie, praca), **cele epoki i samouczek**, **bot autoplay**, **rywal AI na swojej wyspie** (te same funkcje poleceń co gracz), `IMP_STRESS` | tłumy postaci glTF | potrzeby, robotnicy, autoplay dochodzi do 30 Osadników |
| **E3** Pełna Ep. I | Garbarz, Glinianka, Skryptorium, Biblioteka, brąz, Strażnice, kultura i granice, drzewko technologii, Kamienny Krąg | — | testy §8.7 |
| **E3a** Rzeki i pory roku | rzeki i mosty na mapie, kalendarz, zima (opał, zamarzanie), pożar | `object/river`, pory roku w renderze | zima bez opału, most łączy sieci, pożar gaśnie przy Studni |
| | **MVP — pierwsza wersja do pokazania** | | |
| **E3b** UX | encyklopedia łańcuchów, karty budynków z powodami, podpowiedzi, przegląd po epoce | — | test UI całego samouczka |
| **E4** Ep. II gospodarka | Mieszczanie, **farmy z poletkami** i pastwiska, chleb, piwo, wełna, cegła, żelazo, narzędzia jako materiał, szkło, papier, księgi, epidemia | — | testy §9.6 (część gospodarcza), poletka: plon rośnie z liczbą poletek, zimą odłóg |
| **E5** Logistyka Ep. II | bruk, osły, taczki, wozy, składy, przeładunek, limity zapasów; **`TransportLeg`** (tragarz → skład → wóz → skład → tragarz) | — | pomiary przepustowości, 300 tragarzy + 30 wozów w profilu |
| **E6** Energia | koła wodne, wiatraki, wały (`logistics/flow_network.h`) | — | podział mocy, przerwany wał, zima |
| **E7** Morze | port, stocznia, koga, trasy, zasiedlanie małych wysp (wyścig z rywalem), kupcy, złoto, umowy z rywalem, sztorm | `water_routes` | `TransportLeg` między wyspami, kupcy, odpływy złota |
| **E8** Koniec v1 | ustroje, Uniwersytet, ekran zwycięstwa, balans (~90 min), dokumentacja | — | autoplay przechodzi całą v1 |

### Wersja v2 — Epoki III–IV

| Etap | Zawartość | Silnik |
|---|---|---|
| **E9** Ep. III gospodarka | Inżynierowie, przekładnie, druk, zegarki, optyka, winnice (poletka), proch, węgiel kamienny, kolonie na dalekich wyspach | — |
| **E10** Pierwsza automatyzacja | przenośniki mechaniczne, podajniki, kolej konna (`logistics/belt_lane.h`) | — |
| **E11** Odkrycia i dyplomacja | galeon, piraci, forty przybrzeżne, cła, embargo, wykup wysp, Akademia Nauk | — |
| **E12** Ep. IV przemysł | Robotnicy, koks, stal, maszyny parowe, cement, konserwy, zanieczyszczenie | `diffusion_grid` |
| **E13** Kolej | tory, stacje, sygnały blokowe, rozkłady, pociągi pasażerskie, parowce (`logistics/rail.cpp`) | — |
| **E14** Wojna logistyczna i koniec v2 | forty, baterie, zaopatrzenie, blokady, Pałac Wystawowy | — |

### Wersja v3 — Epoki V–VI

| Etap | Zawartość | Silnik |
|---|---|---|
| **E15** Prąd i Uczeni | elektrownie, sieć (FlowNetwork z przepustowością linii), zapory, laboratoria, Uczeni | — |
| **E16** Ropa i chemia | szyby, rury (FlowNetwork dla cieczy), rafinerie, chemia, ciężarówki, asfalt, tramwaje | — |
| **E17** Widok strategiczny | mapa polityczna i logistyczna, Centrum Badawcze | nakładka strategiczna |
| **E18** Elektronika | krzem, mikroprocesory, komputery, samochody, energia jądrowa | — |
| **E19** Pełna automatyzacja | roboty logistyczne, kontenery, sygnały ścieżkowe, szybkie taśmy (`logistics/`) | — |
| **E20** Finał | wielkie projekty, Złoty Wiek, oczyszczanie środowiska, balans całej gry | — |

---

## 15. Tryby uruchomienia (wzór z Osadników)

| Zmienna | Działanie |
|---|---|
| `IMP_UITEST=1` | test UI (zdarzenia SDL) + testy symulacji, kończy się `koniec, błędów: N` |
| `IMP_AUTOPLAY=<s>` + `IMP_SPEED=<x>` | bot gra wg celów epoki, log `[autoplay]` co 30 s gry (ludność, wąskie gardła, przepustowość) |
| `IMP_OPEN=game\|settings\|tech\|ship\|economy` | od razu partia / okno |
| `IMP_SEED=<n>` | stała mapa |
| `IMP_EPOCH=<1..6>` | start od danej epoki z gotową osadą (zrzuty, testy bez grania poprzednich) |
| `IMP_SEASON=winter\|summer...` | start w danej porze roku |
| `IMP_STRESS=<n>` | n dodatkowych mieszkańców i tragarzy (pomiar wydajności) |
| `IMP_SHOWCASE=1` | wszystkie budynki epoki w rzędzie (zrzuty modeli) |
| `IMP_DEBUG=1` | trasy towarów, zapełnienie flag, powody postoju, sieci |
| `IMP_SAVEAT=<s>`, `IMP_OPEN=load` | zapis w chwili gry / start z zapisu |

---

## 16. Balans i wydajność (cele startowe)

| | Ep. I | Ep. II | Ep. III | Ep. IV | Ep. V | Ep. VI |
|---|---|---|---|---|---|---|
| Mieszkańcy | 50–80 | 200–500 | 800 | 2 000 | 4 000 | 6 000 |
| Tragarze / pojazdy | 20–40 | 120 + 30 wozów | 200 + kolej konna | 300 + 50 pociągów | 300 + 100 pociągów + ciężarówki | 300 + 200 pociągów + 2 000 robotów |
| Przedmioty na taśmach | — | — | 2 000 | 20 000 | 50 000 | 100 000 |
| Czas epoki (autoplay) | 30–40 min | ~50 min | ~60 min | ~70 min | ~70 min | ~80 min |
| Symulacja CPU (x8) | < 1 ms | < 2 ms | < 2 ms | < 3 ms | < 3 ms | < 4 ms |

Dźwignie strojenia: czasy cykli, prędkości, pojemności flag i targów, koszty technologii i ustrojów,
warunki epok, częstość zdarzeń. Wszystko w `rules/defs_epoch*.cpp`; w trybie deweloperskim strojenie z
JSON bez przebudowy. Testy „łańcuch nie stoi przez 10 min gry” dla każdego łańcucha.

---

## 17. Ryzyka

| Ryzyko | Co robimy |
|---|---|
| Gospodarka korkuje się bez widocznej przyczyny | `StallReason`, kolor flag, panel przepływów, przepustowość węzłów; testy dla każdego łańcucha |
| Logistyka przeniesiona z 10_settlers gubi poprawki | przy przenoszeniu spisać znane błędy i decyzje z Osadników (pula, odbiory z flag, limity); własne testy niezmienników od E1 |
| Transport między sieciami gubi towar | `NetworkId` w danych od E1, `TransportLeg` z buforami od E5 (wozy), rozszerzony w E7 (statki); testy niezmienników i stanu w locie |
| Zapis gry dopisywany na końcu | zapis od E1, test „zapis → wczytanie → zapis identyczny” rośnie z każdym etapem |
| Brak presji i kierunku | pory roku, zdarzenia, cele epoki od E2, miękka porażka |
| UI przy ~110 towarach | panel przepływów, encyklopedia, etap UX (E3b), ikony `PixelIcon` |
| Za dużo jednostek dla CPU | tragarze po łamanych z pamięci tras, domy bez ruchu (Targ), taśmy w kodowaniu odstępów, pomiar co etap z `IMP_STRESS` |
| Za dużo budynków do zamodelowania z teksturami | generator budynków z części z UV + atlas tekstur (warianty epok przez zamianę tekstur dachu i ścian); darmowe modele CC0 tam, gdzie generator nie wystarczy |
| Setki animowanych postaci | LOD animacji, wspólne klipy, instancing; daleko postać bez szkieletu albo impostor; pomiar z `IMP_STRESS` od E2 |
| Tysiące roślin na poletkach | instancing z etapem wzrostu jako parametrem, bez przebudowy siatek |
| Jedna duża mapa obciąża render | pomiar od E0 (cała mapa, oddalona kamera), komórki renderu, impostory, test zasłonięcia |
| Rywal od startu „oszukuje” albo jest bezradny | **AI wydaje polecenia tymi samymi funkcjami co gracz** (postaw budynek, drogę, poletko, zlecenie, trasę statku) i nie zmienia stanu świata wprost; zakaz dochodu biernego i darmowych towarów; trudność tylko przez decyzje i zapasy startowe; test **„rywal nie dostaje towarów znikąd”** (każda sztuka u rywala ma źródło w produkcji, handlu albo zapasie startowym) od E2; autoplay obu stron porównuje tempo rozwoju |
| Niedeterminizm | stały krok, hash stanu w testach, interpolacja tylko w renderze |
| Rozrost zakresu | wersje v1/v2/v3, MVP po E3a, każdy etap grywalny |

---

## 18. Decyzje podjęte

1. **Rdzeń logistyki, terytorium, taśmociągi, kolej, sieci mocy i roboty — w grze**, nie w silniku
   (mechanika gier RTS; silnik dostaje tylko rzeczy ogólne).
2. **Jedna duża mapa** na całą grę: dwie wyspy główne (gracz i rywal) + kilka małych do zasiedlenia.
3. **Rywal AI od początku**, ta sama ekonomia co gracz; w v1 bez wojny.
4. **Grafika szczegółowa:** budynki i drzewa z teksturami, ludzie jako animowane modele glTF.
5. **Poletka uprawne** stawiane przez gracza obok farm, pastwisk, winnic i plantacji.
6. **Wojna logistyczna** (Ep. IV) — opcja przy zakładaniu partii.
7. **Rok = 24 min gry** (4 pory po 6 min); surowość zimy do strojenia po E3a.
8. **Zwycięstwo w Ep. VI** — trzy warianty do wyboru: Winda Orbitalna, Reaktor Fuzyjny, Złoty Wiek.
