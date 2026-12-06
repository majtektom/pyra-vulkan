# 2. Jak działa gra i gdzie co jest liczone

Wzory są w [rozdziale 1](01_fizyka_orbitalna.md). Tu: który kod je liczy, kiedy i na jakich liczbach.

## 2.1. Dwie fizyki naraz

Gra łączy dwa sposoby liczenia ruchu:

| | Wzór Keplera | Silnik fizyki `PhysicsWorld` |
|---|---|---|
| Co liczy | ruch po orbicie (grawitacja) | ciąg, opór, obroty, zderzenia, tarcie, przeguby |
| Liczby | `double` (16 cyfr) | `float` (7 cyfr) |
| Jak | od razu wynik dla dowolnego czasu | krok po kroku (1/60 s = 4 podkroki) |
| Zalety | zero narastającego błędu, działa przy x100 000 | umie wszystko, czego nie opisuje wzór |
| Wady | tylko grawitacja jednego ciała | traci dokładność daleko od (0, 0, 0) |
| Gdzie | [`sim/kepler.*`](../sim/kepler.h) | [`engine/physics/`](../../../engine/physics/physics_world.h) |

Dlaczego nie sam silnik fizyki? 40 000 km od gwiazdy `float` ma rozdzielczość **4 metrów** - statek skakałby po ekranie. Dlatego świat fizyki
jest małą **bańką wokół statku**. Jej środek (`origin_`, `double`) przesuwa się razem ze statkiem, a w środku liczby są małe.

$$ \vec r_{statek} = \underbrace{\texttt{origin\_}}_{double} + \underbrace{\text{położenie w bańce}}_{float}, \qquad \vec v_{statek} = \underbrace{\texttt{frameVel\_}}_{double} + \underbrace{\text{prędkość w bańce}}_{float} $$

Ten rachunek to `FlightSim::state()` - korzysta z niego wszystko: HUD, mapa, autopilot, planowanie.

## 2.2. Trzy tryby ruchu

![Trzy tryby ruchu](rysunki/trzy_tryby_ruchu.svg)

### Surface - przy ziemi

Bańka stoi względem planety. Planety się nie obracają ([1.14](01_fizyka_orbitalna.md#114-czego-gra-nie-symuluje)), więc w modelu gry to układ inercjalny - bez sił pozornych.
Gdyby dodać obrót planety, trzeba by tu doliczyć siłę odśrodkową i Coriolisa. `PhysicsWorld` dostaje zwykłą grawitację o kierunku i wartości z miejsca statku
(`gravityAcceleration` - z pływami innych ciał). Pod statkiem są kolidery terenu
(siatki trójkątów), wyrzutnia i wieża. Gdy statek odleci 800 m od środka bańki, `shiftOrigin` przesuwa środek. Ciała nieruchome dostają wtedy
położenia liczone od nowa z `double`, więc błędy nie narastają.

Obowiązuje do 6000 m nad terenem, a z góry włącza się przy 4500 m. Dwa różne progi, żeby tryb nie migotał.

### FreeFall - w locie

Najciekawszy pomysł w grze. **Bańka spada swobodnie po orbicie razem ze statkiem**, a w spadającym układzie grawitacji nie czuć - jak na stacji
kosmicznej. Dlatego grawitacja świata fizyki jest zerem, a planetę uwzględnia wzór. W każdym kroku:

1. `PhysicsWorld::step` - ciąg i opór zmieniają prędkość statku **w bańce**,
2. `propagatePerturbed(origin_, frameVel_)` - bańka przesuwa się po swojej orbicie: stożkowa wzorem plus odchyłka od pozostałych ciał (metoda Encke'a,
   [1.15](01_fizyka_orbitalna.md#115-pełna-grawitacja-metoda-enckea)),
3. `recenterFreeFall` - bańka przeskakuje na statek i przejmuje jego prędkość; w środku znów jest prawie zero.

Gdy silnik nie pracuje, prędkość w bańce jest zerowa i zostaje sam ruch po orbicie - liczony poza fizyką, więc nie traci dokładności. Test: po 300 s lotu
odchyłka od tego samego ruchu policzonego dużymi krokami poniżej 0,5 m (w praktyce ułamek milimetra).

**Pływy.** Wszystko w bańce spada z przyspieszeniem jej środka, czyli statku. Obiekt odległy o $\Delta\vec r$ powinien jednak czuć trochę inną grawitację:

$$ \Delta\vec a = \vec a(\vec r + \Delta\vec r) - \vec a(\vec r), \qquad \Delta a \approx \frac{2\,\Delta r}{r}\,g \ \ (\text{w pionie}) $$

`updateDebris` dokłada tę różnicę jako siłę każdemu odrzuconemu stopniowi i odłamkowi. Statku nie dotyczy (jest w środku bańki). Błąd toru stopnia odrzuconego na orbicie 48 km,
w zależności od kierunku odrzucenia:

| Czas od odrzucenia | Bez pływów | Z pływami |
|---|---|---|
| 60 s | 3-6 m | poniżej 1 cm |
| 120 s | 23-46 m | ok. 1 cm |
| 235 s (zaraz potem znika) | 160-310 m | 1-4 cm |

Przy ziemi (Surface) bańka nie spada i wszystkie ciała mają jeden wektor grawitacji, z miejsca statku.

### Rails - "na szynach" (przyspieszenie czasu x10 i więcej)

Fizyka stoi, statek przesuwa sam ruch po orbicie krokami `enckeStep` (`advanceRailsPerturbed`, kilka sekund przy planecie, minuty między planetami).
Warunki (`canUseRails`): silnik wyłączony, statek ponad atmosferą i ponad górami (Modra 32 km,
Rdza 22 km, Perła 5 km), nie w trybie Surface - albo stoi na ziemi - i nie opada tuż nad progiem szyn (inaczej szyny włączałyby się i od razu wyłączały w każdej
klatce, a czas by stał). Nikt nie obraca statku, więc dziób zostaje tam, gdzie był.

Progi Surface liczą się **nad terenem**, a progi szyn **od poziomu 0**, więc na Perle (brak atmosfery) decyduje surowszy z nich. Przy wznoszeniu szyny działają dopiero 6 km nad
terenem, przy opadaniu - do 5 km nad poziomem 0 albo 4,5 km nad terenem. Nad wzgórzem 1460 m: w górę od 7460 m, w dół do ok. 5960 m. Na Modrej i Rdzy zawsze decyduje atmosfera.

Przed skokiem `computeRailsLimits` sprawdza, co się po drodze wydarzy: granica strefy wpływu, atmosfera, węzeł manewru. Wersja stożkowa (`advanceRails`) skacze dokładnie do
zdarzenia; wersja z zaburzeniami sprawdza strefę i wysokość po każdym kroku, a zejście pod próg szyn doprecyzowuje bisekcją. Zmiana strefy to tylko zmiana układu odniesienia
(ruch ten sam), więc nie trzeba w nią trafiać co do sekundy. Przed zapłonem czas zwalnia sam **20 s wcześniej**.

Zaparkowany stopień ([2.8](#28-stopień-czekający-na-orbicie)) leci tym samym ruchem co statek (`advanceParked`, doganiany co sekundę gry).

Mnożniki x2 i x4 to nadal pełna fizyka, tylko więcej kroków na klatkę.

Siła i moment zadane przed krokiem działają przez **wszystkie 4 podkroki** (`PhysicsWorld::step` zeruje je na końcu) i mają przez ten czas stały kierunek w świecie. Lądownik
obraca się najwyżej ok. 34°/s, czyli 0,6° na krok - różnica kierunku ciągu jest do pominięcia.

*Kod:* [`flight_sim.cpp`](../sim/flight_sim.cpp) - `fixedStep`, `enterFreeFall`, `enterSurface`, `recenterFreeFall`, `shiftOrigin`,
`advanceRails`, `advanceRailsPerturbed`, `computeRailsLimits`, `advanceParked`; grawitacja - [`gravity.cpp`](../sim/gravity.cpp).

**Ruch planet.** Położenia ciał (`SolarSystem::relativeState`) to odczyt z efemerydy ([`ephemeris.cpp`](../sim/ephemeris.cpp), fizyka:
[1.20](01_fizyka_orbitalna.md#120-ruch-planet-w-pełnej-grawitacji-efemeryda)): planety, księżyce i gwiazda całkowane razem (RK4, krok 20 s), co kilka
kroków próbka (położenie, prędkość, przyspieszenie), między próbkami wielomian Hermite'a 5. stopnia. Liczy się kawałkami na żądanie (ok. 1 ms na 23 h gry);
kawałki są wspólne dla kopii `SolarSystem` (zapis gry, wątek planowania) i chronione muteksem przy dopisywaniu - odczyt bez blokady.

## 2.3. Jedna klatka gry

```text
SpaceApp::update(dt)                                   app/app_core.cpp
 ├─ handleFlightInput      klawisze -> FlightControls   app/app_input.cpp
 │                         (ciąg 0..1, ster x/y/z, tryb SAS)
 ├─ Autopilot::update      (gdy włączony) wpisuje to samo do FlightControls
 ├─ FlightSim::update      sim/flight_sim.cpp
 │   ├─ czas x10+  -> advanceRails: propagate() i koniec
 │   └─ czas x1..x4 -> kilka razy fixedStep() (co 1/60 s):
 │       ├─ applyForces       ciąg (burn), masa, opór, spadochron   flight_control.cpp
 │       ├─ applyAttitude     SAS -> moment obrotowy                flight_control.cpp
 │       ├─ PhysicsWorld::step(1/60)     4 podkroki: prędkości -> kontakty -> przeguby -> położenia
 │       ├─ FreeFall: propagate(bańka)
 │       ├─ przeciążenie = (zmiana prędkości - grawitacja) / g0
 │       ├─ processContacts   zaczepy, lądowanie, rozbicie          flight_vessel.cpp
 │       ├─ checkImpact       zderzenie wykryte po skoku prędkości
 │       └─ zmiana trybu / checkSoi
 ├─ processEvents          zdarzenia lotu -> komunikaty, dźwięki, efekty
 ├─ updateObjectives       cele misji
 ├─ updateMap              predict(): tor na mapę i zbliżenie do celu (0,12 s / 0,6 s)
 └─ updateSun, syncModels, drawHud ...                 grafika
```

Symulacja nie wie nic o oknie ani grafice: to osobna biblioteka `space_sim`. Dlatego testy przelatują całą misję bez karty graficznej w sekundę.

## 2.4. Z czego gra korzysta w silniku fizyki

| Element gry | Funkcja silnika fizyki | Gdzie |
|---|---|---|
| Statek | ciało dynamiczne, `CompoundShape` z otoczek wypukłych (`ConvexHull`) zbiorników i pudeł nóg | `stackShape`, `createShip` |
| Ubywanie paliwa | co krok `invMass` i bezwładność = masa × `inertiaPerMass` | `updateMass` |
| Ciąg | `applyForce` wzdłuż dzioba | `applyForces` |
| Opór, spadochron | `applyForceAt` poza środkiem masy (stąd prostowanie rakiety) | `applyAerodynamics` |
| SAS i stery | `applyTorque` | `applyAttitude` |
| Zaczepy wyrzutni | 4 liny: przegub `Distance` z `rope` i `breakForce` 36 kN | `createClamps` |
| Ramię wieży | `Hinge` z limitem i silnikiem | `createPad` |
| Odrzucenie stopnia | jedno ciało zamienia się w dwa, równe i przeciwne impulsy (pęd zachowany) | `stage` |
| Teren | `TriangleMesh` z najdrobniejszych kafli, 3×3 pod statkiem i przed nim | `updateTerrainColliders` |
| Przyziemienie | tarcie, `contactInfos` (statek dotyka i od 1 s stoi) | `processContacts` |
| Rozbicie | `contactEvents` - prędkość zderzenia ponad 4,5 m/s (kadłub) albo 9 m/s (nogi) | `processContacts` |
| Szybkie uderzenie | CCD, żeby nie przelecieć przez cienką siatkę | `checkImpact` |
| Odłamki | 18 pudeł rozrzuconych prędkością początkową | `destroyShip` |
| Pływy działające na odłamki | `applyForce`: różnica grawitacji × masa | `updateDebris` |

Funkcje wyrzutni, stopni i terenu są w [`flight_vessel.cpp`](../sim/flight_vessel.cpp), sił - w [`flight_control.cpp`](../sim/flight_control.cpp).

**Zaczepy.** Nikt nie pisze "jeśli ciąg > X, to start". Silnik fizyki sam liczy siłę w linach i zrywa je po przekroczeniu `breakForce`. Liny mają 3 cm luzu, więc gdy ciąg
minimalnie przewyższy ciężar, rakieta rusza i **szarpie** nimi - a siła szarpnięcia (zatrzymanie 32 ton w 1/240 s) jest dużo większa niż sama nadwyżka ciągu. W praktyce decyduje
więc ciąg/ciężar > 1: rakieta waży 321 kN, a pełny ciąg stopnia 1 **na poziomie morza** to 514 kN (560 kN w próżni × 280/305), czyli próg to ok. 63%. Przy 60% rakieta
stoi 13 s, aż ubędzie paliwa.

**Teren.** Kafle fizyki to te same wierzchołki, które rysuje grafika ([`PlanetTerrain::buildTile`](../sim/planet_terrain.cpp)), więc nogi stoją na
tym, co widać. Kolidery powstają dopiero nisko (ok. 120 m + zapas zależny od prędkości opadania).

## 2.5. Gdzie jest policzona dana liczba

| Na ekranie | Skąd |
|---|---|
| Apocentrum, Perycentrum, "za", e, i | `computeElements(state, mu)` - [`kepler.cpp`](../sim/kepler.cpp); rysuje `drawFlightHud` w [`app_hud.cpp`](../app/app_hud.cpp) |
| Wysokość | odległość od środka − promień planety (od poziomu morza) |
| Nad terenem | jak wyżej − `PlanetTerrain::height` − dół statku (z nogami); mierzone **pod środkiem** statku |
| Przeciążenie | `gForce_` w `fixedStep`: przyspieszenie bez grawitacji |
| q | `dynamicPressure_` w `applyAerodynamics` |
| Poszycie, dno/dziób, Osłona dna | `HeatState` ([`heating.h`](../sim/heating.h)): `FlightSim::updateHeating` wołane z `applyAerodynamics` co krok; panel od 400 K |
| Zapas zmiany prędkości | `Vessel::totalDeltaV` (w próżni) |
| ciąg/ciężar | `availableThrust / (mass · g)`, g z miejsca statku |
| Zapłon za | `nodeBurnStart` = czas węzła − pół czasu zapłonu |
| MANEWR (pozostało) | `nodeRemaining`: przy zapłonie odejmuje `ciąg/masa·dt` w kierunku dzioba |
| Zbliżenie | `TrajectoryPredictor::closestApproach` |
| Linie toru na mapie | `TrajectoryPredictor::predict`, rysuje `drawOrbitPath` w [`app_map.cpp`](../app/app_map.cpp) (edytor manewrów: [`app_node_editor.cpp`](../app/app_node_editor.cpp)) |
| Lista manewrów | `FlightSim::nodes` (posortowana po czasie; autopilot `N` wykonuje po kolei, prognoza stosuje wszystkie; w trakcie zapłonu `FlightSim::predict` zamienia pierwszy na resztę zapłonu). Edytor ([`app_node_editor.cpp`](../app/app_node_editor.cpp)): wybrany manewr pamiętany po chwili zapłonu (`selectedNodeTime_` - po wykonaniu pierwszego indeksy się przesuwają), `pathTimeAt` - klik na obecnej orbicie albo torze za manewrami, `nodeSpot` - n-ty odcinek "Maneuver" prognozy to n-ty manewr, `dragTimeAt` - przesuwanie między sąsiadami |
| Znaczniki na kuli | `orbitFrame` + obrót do układu statku - [`app_navball.cpp`](../app/app_navball.cpp) |

## 2.6. Prognoza toru

`predict` buduje listę odcinków. Każdy odcinek to jedna krzywa wokół jednego ciała i kończy się zdarzeniem:

```text
Modra: okrąg ──(węzeł manewru)──> Modra: ucieczka ──(wyjście ze strefy)──> Zorza: elipsa
     ──(wejście w strefę Rdzy)──> Rdza: hiperbola ──(uderzenie / wyjście / obieg)
```

- wyjście ze strefy i uderzenie: wzór (`timeToRadius`),
- wejście w strefę księżyca lub planety: próbkowanie odległości co krok krótszy niż przelot przez strefę, potem bisekcja (`findSoiEntry`),
- węzeł: `propagate` do chwili zapłonu i dodanie Δv.

**Układ odniesienia mapy.** Planety się poruszają, więc ten sam tor wygląda inaczej względem Modrej i względem Zorzy. Zanim statek wyjdzie ze strefy, Modra przesuwa się o
kilkadziesiąt tysięcy km. Mapa rysuje więc całą trasę w **jednym** układzie (`mapFrame`): blisko planety - względem niej, po oddaleniu - względem ciała nadrzędnego. Dzięki temu odcinki
zawsze się łączą, a blade kółka pokazują, gdzie planeta będzie w chwili zapłonu, wyjścia i spotkania. Orbita powtarzana w kółko jest rysowana wokół ciała w jednym miejscu, bo w
układzie gwiazdy byłaby spiralą (`segmentPoint`).

**Tor zaburzony** (`predictPerturbed` w [`trajectory_perturbed.cpp`](../sim/trajectory_perturbed.cpp), domyślnie dla mapy, HUD i autopilota - `FlightSim::predict`): tor
liczony krokami Encke'a ze wszystkimi ciałami, a zdarzenia (strefa, uderzenie, węzeł) wyszukiwane po każdym kroku i doprecyzowane bisekcją. Wynik ma tę samą postać - listę
odcinków - więc mapa i autopilot czytają go tak samo. Odcinek toru zaburzonego trzyma stan (t, r, v) po każdym kroku Encke'a
(`TrajectorySegment::samples`), a `at(t)` interpoluje między sąsiednimi próbkami wielomianem Hermite'a (zna położenie i prędkość na obu
końcach; przy kroku ok. 1/125 obiegu błąd poniżej 0,1 m). Szukanie największego zbliżenia i perycentrum (`closestApproach`, `lowestPoint`,
`findFlybys`) przegląda próbki, a minimum doprecyzowuje złotym podziałem - lot do Szronu: 5 odcinków, ok. 5000 próbek, zbliżenie 0,13 ms.
(Wcześniej tor dzielony był na setki krótkich stożkowych "stycznych" z poprawką końca - ponad 300 odcinków i ok. 12 ms na zbliżenie.)
Elementy orbity odcinka (`elements`) to orbita chwilowa na jego początku - do rysowania orbity powtarzanej w kółko. Podpisy Pe i Ap na mapie
toru zaburzonego biorą się z próbek (pierwsze minimum i maksimum odległości), bo orbita chwilowa przy silnych pływach pokazywałaby je obok
rysowanej linii. Mapa liczy prognozę co 0,12 s, ale przy dalekim celu (dwie prognozy po ok. 20 ms) rzadziej - najwyżej ok. 10% czasu gry.

Planista dalej liczy na stożkowych (szybko, `TrajectoryPredictor(system)` bez drugiego argumentu), a jego plany dopracowuje `Planner::refine` - [1.15](01_fizyka_orbitalna.md#115-pełna-grawitacja-metoda-enckea).

Mapa i autopilot korzystają z tej samej prognozy co ruch statku, więc statek leci tam, gdzie pokazuje mapa.

## 2.7. Komputer pokładowy (planista) i autopilot

[`Planner`](../sim/planner.h) tylko **liczy węzły**, niczym nie steruje:

| Funkcja | W grze | Metoda |
|---|---|---|
| `circularize` | "Okrąg w Ap / Pe" | vis-viva w apsydzie |
| `setOppositeApsis` | "Ustaw Ap / Pe" | vis-viva w przeciwnej apsydzie |
| `hohmann` | "Hohmann" | vis-viva na elipsie przelotowej; dwa węzły, tańsza z dwóch apsyd |
| `transfer` → `interplanetary` | `O`, cel: planeta | Lambert po siatce dat + Nelder-Mead (koszt zapłonu, hamowania i korekty) |
| `transfer` → `toChild` | `O`, cel: księżyc | Hohmann + Nelder-Mead, celuje obok księżyca |
| `correction` | "Korekta" w drodze | Lambert do punktu obok celu |
| `bestAssist` | "Asysta" | próbuje księżyców naszej planety i planet leżących między startem a celem, wybiera najtańszy plan (w osobnym wątku); decyzja asysta/wprost w pełnym modelu (`exactCost`, każdy plan dopracowany i surowy, najtańsza z korekt), przy dużej obietnicy na stożkowych i porażce w pełnym modelu - druga próba pół obiegu później |
| `planetAssist` | asysta planety (Żar, Grom) | Lambert dla dwóch odcinków (start - planeta przelotu - cel) po siatce dat i czasów; przelot bez silnika: \|vin\| = \|vout\|, obrót najwyżej 2 asin(1/e); odcinki nie mogą zahaczać o inne planety; potem zapłon ucieczki, celowanie z właściwej strony i Nelder-Mead na pełnej prognozie |
| `assisted` | asysta księżyca (Perła) | przelot bezpośredni jako okno startowe; zapłony, po których tor przecina orbitę księżyca przy nim (siatka chwil i sił zapłonu); 4 najlepsze dostraja Nelder-Mead na pełnej prognozie przez strefy; plan tylko, gdy tańszy |
| `correctionVia` | "Korekta" przed przelotem obok księżyca | Nelder-Mead po trzech składowych Δv na pełnej prognozie (zapłon + hamowanie + minięcie) |
| `transfer` → `toParent` | `O`, cel: planeta, gdy statek krąży wokół jej księżyca | ucieczka przeciwnie do ruchu księżyca + Nelder-Mead |
| `changeInclination` | "Nachylenie" + "Zmień i" | obrót prędkości wokół promienia w węźle orbity (tańszy z dwóch) |
| `tunePeriapsis` | "Korekta" w strefie celu | najmniejsze Δv radialne albo wzdłuż lotu dające żądane Pe |
| `circularizeAt` | autopilot po niedokładnym hamowaniu, utrzymanie orbity | okrąg na wysokości, na której statek będzie w danej chwili |
| `refine` | każdy plan przelotu i korekty (autopilot, `O`, "Asysta", "Korekta") | metoda strzałów w pełnym modelu: Levenberg-Marquardt dopasowuje płaszczyznę B prawdziwego toru do stożkowego ([1.15](01_fizyka_orbitalna.md#115-pełna-grawitacja-metoda-enckea)) |
| `correctionExact` | "Korekta" w drodze (najpierw ona) | korekta od razu w pełnym modelu: cel - bezpieczne perycentrum; start z siatki małych zapłonów, gdy tor mija cel daleko |
| `toLagrange`, `holdL1`, `aimAtL1` | misja L1: `O`, autopilot `AutoTask::Lagrange` | Hohmann do wysokości L1 w chwili, gdy punkt tam jest; Newton w pełnym modelu: zapłon, po którym statek jest w L1 w zadanej chwili ([1.19](01_fizyka_orbitalna.md#119-punkt-lagrangea-l1)) |
| `refinePeriapsis` | korekta perycentrum w strefie celu | sieczne po sile zapłonu `tunePeriapsis`, cel - prawdziwe perycentrum (z pływami) |

[`Autopilot`](../sim/autopilot.h) to automat stanów, który steruje **wyłącznie tak jak gracz**: przepustnica, kierunek dzioba, stopnie, czas. Nie
przesuwa statku - jeśli coś źle policzy, rozbije się.

```text
Ascent → Coast → Node → PlanTransfer → TransferNode → WaitExit → PlanCorrection → CorrectionNode
         (TransferNode ⇄ KeepOrbit: orbita nie dotrwa do zapłonu - najpierw okrąg, potem plan od nowa)
  → WaitEncounter → TuneNode → WaitCapture ⇄ CaptureNode → Deorbit → DeorbitNode
      → Braking → Descent → Touchdown     (Rdza, Perła: na silniku)
      → Entry → Chute → Touchdown         (Modra: atmosfera i spadochron)
```

Co autopilot robi inaczej przy pełnej grawitacji (model Encke):

- **wyjście ze strefy** odczytuje z prognozy toru, a nie ze stożkowej (`timeToSoiExit`): w drodze do Żaru pływ gwiazdy sam wyciąga statek ze strefy Modrej, choć według
  stożkowej orbita byłaby zamknięta; po drodze pomija przeloty przez strefy księżyców,
- **korekty** liczy najpierw `correctionExact`, a gdy nie zbiega - plan ze stożkowych dopracowany `refine`; celuje w ciało asysty, jeśli przelot jeszcze przed nami
  (`correctionAim`),
- **wejście na orbitę**: po hamowaniu sprawdza orbitę jeszcze raz (`WaitCapture`). Długie hamowanie po stałym kierunku zostawia ją mimośrodową - przy małej strefie Iskry
  apocentrum wypadało poza strefą. Gdy statek nie ucieknie, wystarczy (zejście i tak zaczyna się z każdej orbity), chyba że stopień 2 ma czekać - wtedy orbita musi być
  stała, nad atmosferą (jak w `canUndock`),
  Przy granicy strefy orbita chwilowa kłamie (pływ Zorzy, Perła: perycentrum 47 km wyglądało jak -40 km), więc dalej niż 0,3 strefy autopilot pyta
  o perycentrum prognozę w pełnym modelu; gdy jest dobre - podlatuje bliżej i dopiero tam decyduje (dawniej poprawiał je w kółko albo robił okrąg
  na granicy strefy),
- **utrzymanie orbity** (`orbitDecaysBefore`, krok `KeepOrbit`): przed czekaniem na okno startowe sprawdza, czy orbita dotrwa do zapłonu (Popiół: nie dotrwa),
- **zejście z orbity przy bazie**: przegląd całego obiegu w pełnym modelu (32 próbki) i złoty podział; przy silnych pływach perycentrum zejścia 0,8 promienia.

Hamowanie przewiduje `FlightSim::predictBrake` (krok 0,25 s: ciąg przeciwnie do lotu, grawitacja, opór, odrzucanie wypalonych stopni). Z tej samej funkcji korzysta
autopilot (z odrzuceniem stopnia 2 na 1,2 km) i wskaźnik na HUD; test porównuje ją z hamowaniem w silniku fizyki (różnica poniżej 10 m).

O wyborze decyduje `FlightSim::chuteLands`: czy pod czaszą lądownik opada wolniej niż 8 m/s. Lądowisko w atmosferze przewiduje `predictEntry`, które całkuje tor z oporem;
zmierzona różnica względem prawdziwego lądowania to ok. 2 km.

## 2.8. Stopień czekający na orbicie

`ParkedStage` w [`flight_sim.h`](../sim/flight_sim.h), kod w [`flight_dock.cpp`](../sim/flight_dock.cpp). Ma dwie postaci:

- **daleko** (ponad 2,6 km, na szynach albo gdy statek jest przy ziemi): sam stan orbity; położenie = `propagate` (wzór Keplera),
- **blisko** (poniżej 1,8 km): zwykła bryła w `PhysicsWorld`, z pływami i własnym trzymaniem kierunku.

Rozłączenie zamienia jedną bryłę w dwie, cumowanie dwie w jedną - w obu przypadkach pęd jest zachowany. Paliwo obu części siedzi cały czas w jednym `Vessel`; zmienia się tylko numer aktywnego
stopnia, więc po zacumowaniu wraca dokładnie ten sam zestaw. `dockInfo` liczy przyrządy (odległość złączy, odsunięcie, kąt, prędkość). Magnes to siła równa i przeciwna na obie bryły.

Silniczki manewrowe (1200 N) przykładają siłę w środku masy w układzie statku. Autopilot cumowania ([`updateDocking`](../sim/autopilot_dock.cpp)) wybiera punkt docelowy (obok, nad złączem,
w złączu) i prędkość, z której zdąży wyhamować.

Spotkanie (`Planner::rendezvous`) to Lambert po siatce (chwila startu, czas lotu) wokół jednej planety; gdy obie orbity mają ten sam okres, najpierw zmienia okres.

## 2.8a. Baza i ocena lądowania

| Co | Gdzie |
|---|---|
| wybór miejsca bazy (najrówniejszy punkt równika), wyrównanie terenu i jasny plac | `PlanetTerrain::chooseBaseSite`, `solidHeight`, `colorAt` (`planet_terrain.cpp`) |
| odległość od bazy po powierzchni (łuk koła wielkiego) | `FlightSim::baseDistance` (`flight_control.cpp`) |
| prędkość w chwili pierwszego dotknięcia gruntu | `FlightSim::touchdownSpeed` (`flight_vessel.cpp`) |
| medale i progi | `scoreLanding` (`sim/landing_score.h` - sama reguła, sprawdzana w testach) |
| celowanie autopilota: chwila zapłonu zejścia | `Autopilot::startDescent`, `landingPoint` (`autopilot_landing.cpp`) |
| tabliczka, znacznik "Baza", linia "przed / za bazą" | `reportLanding`, `drawLandingReport`, `drawBaseMarker`, `drawBrakeGauge` (`app_hud.cpp`) |
| cel dodatkowy "przy bazie" | `Goal::BaseLanding` (`app_missions.cpp`) |

Samouczek "Pierwsza orbita" (`app_tutorial.cpp`): kroki `TutorialStep`, teksty `kSteps`, warunek zaliczenia każdego kroku
`tutorialStepDone` (patrzy na stan lotu - SAS, Ap, węzeł manewru - a nie na naciśnięte klawisze). `SPACE_TEST=tutorial` uruchamia
"pilota zastępczego" (`runTutorialTest` w `app_tests.cpp`), który przechodzi samouczek samymi klawiszami i myszą, jak gracz.

## 2.9. Szybki zapis i zapis na dysk

Cały `FlightSim` (razem z `PhysicsWorld`) jest zwykłą wartością, więc zapis `F5` w pamięci to kopia obiektu, a `F9` - przypisanie. Dlatego nowe pole stanu nie może
być wskaźnikiem do wnętrza obiektu.

Ta kopia znika po wyjściu z gry, więc `F5` zapisuje lot także do pliku `save/space_save.json`. Świata fizyki (bryły, przeguby, kafle
terenu) nie da się wprost zapisać, więc na dysk idzie tylko to, z czego da się go zbudować od nowa (`FlightRecord`, `sim/flight_record.h`):

| W pliku | Po wczytaniu |
|---|---|
| ciało, czas lotu, położenie i prędkość środka masy, orientacja, obroty | `FlightSim::restore` stawia statek w tym samym trybie bańki (przy ziemi / swobodny spadek); kafle terenu i wyrzutnię dobuduje |
| czas czekający na następny krok fizyki (`pending`) | bez niego odtworzony lot przesuwa się o ułamek kroku 1/60 s - przy 1258 m/s to 21 m po dwóch minutach |
| aktywny stopień, paliwo, nogi, spadochron, przepustnica, SAS, plan manewrów, cel | to samo |
| stopień czekający na orbicie (orbita, orientacja) | lata dalej wzorem Keplera, bryłą staje się, gdy statek podleci bliżej niż 1,8 km |
| (aplikacja) misja, odhaczone cele, samouczek | `SpaceApp::loadFlight` (`app_save.cpp`) zaczyna misję od nowa i odhacza cele z pliku |

Nie są zapisywane odłamki i odrzucone stopnie lecące obok statku. Test `recordTests` (`tests/space_tests.cpp`) leci oryginałem i
odtworzonym lotem po 120 s - różnica 0 m. Nowe pole stanu, które ma przetrwać wyjście z gry, trzeba dopisać w `FlightRecord`,
`record`, `restore` i obu funkcjach JSON.

## 2.10. Co zmienić, żeby poeksperymentować

| Chcę zmienić | Plik |
|---|---|
| masy, ciąg, Isp stopni | `stageDefs` w [`vessel.cpp`](../sim/vessel.cpp) |
| nowa planeta albo księżyc | `BodyIndex`, `TerrainKind` w [`bodies.h`](../sim/bodies.h), dane w `bodies.cpp`, kształt i kolor (`rawHeight`, `colorAt`) w [`planet_terrain.cpp`](../sim/planet_terrain.cpp), odmiana nazwy (`bodyNames`) w `app_core.cpp` |
| planety: grawitacja, orbity, atmosfery | konstruktor `SolarSystem` w [`bodies.cpp`](../sim/bodies.cpp) |
| opór, spadochron, regulator SAS | [`flight_control.cpp`](../sim/flight_control.cpp) |
| wytrzymałość (4,5 / 9 m/s), zaczepy | [`flight_vessel.cpp`](../sim/flight_vessel.cpp) |
| wysokość orbity autopilota (45 km) | `orbitAltitude` w [`autopilot.h`](../sim/autopilot.h) |
| sprawdzenie planisty przelotów | `./bin/space_plan_check` ([`tools/plan_check.cpp`](../tools/plan_check.cpp)): plan spod `O` (transfer + refine) dla orbity zwykłej i wstecznej, 4 celów i 4 chwil startu - czy tor w pełnym modelu wchodzi w strefę celu; `-v` wypisuje wszystkie, `./bin/space_plan_check 4 180 5000` - jeden przypadek (cel, nachylenie, start) |
| nowy rodzaj manewru | funkcja w [`planner.cpp`](../sim/planner.cpp) (wokół jednego ciała) albo [`planner_transfer.cpp`](../sim/planner_transfer.cpp) (przeloty) + przycisk w `drawNodeEditor` ([`app_node_editor.cpp`](../app/app_node_editor.cpp)) |

Po zmianie:

```bash
cmake --build build --target space_tests -j11 && ./bin/space_tests    # bez okna, kilka sekund
SPACE_TEST=1 ./bin/13_space_example                                   # w oknie, z klawiszami
```

`F3` w grze pokazuje bryły fizyki, liczbę ciał i tryb bańki.
