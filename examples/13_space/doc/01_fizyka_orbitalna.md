# 1. Fizyka: równania lotu kosmicznego

Każdy rozdział: co to znaczy → wzór → przykład z gry → gdzie w kodzie.

## 1.1. Grawitacja i parametr μ

Planeta przyciąga statek siłą, która maleje z **kwadratem odległości od środka planety** (nie od powierzchni):

$$ \vec a = -\frac{\mu}{r^3}\,\vec r, \qquad |\vec a| = \frac{\mu}{r^2}, \qquad \mu = G \cdot M $$

Masa statku się skraca - rakieta i śrubka spadają tak samo. Zamiast masy planety $M$ i stałej $G$ osobno używamy zawsze ich
iloczynu $\mu$ ("parametr grawitacyjny"). W grze wyznaczamy go z przyspieszenia na powierzchni: $\mu = g R^2$.

| Ciało | R [km] | g [m/s²] | μ [m³/s²] | prędkość ucieczki z pow. | strefa wpływu | atmosfera |
|---|---|---|---|---|---|---|
| Zorza (gwiazda) | 600 | - | 1,6·10¹⁴ | - | cały układ | - |
| Modra (dom) | 200 | 9,81 | 3,924·10¹¹ | 1981 m/s | 3613 km | do 32 km |
| Perła (księżyc) | 50 | 1,40 | 3,5·10⁹ | 374 m/s | 242 km | brak |
| Rdza (dalej od gwiazdy) | 100 | 3,50 | 3,5·10¹⁰ | 837 m/s | 2130 km | do 22 km, rzadka |
| Żar (bliżej gwiazdy) | 110 | 4,50 | 5,445·10¹⁰ | 995 m/s | 984 km | brak |
| Popiół (księżyc Żaru) | 25 | 0,80 | 5,0·10⁸ | 200 m/s | 77 km | brak |

Układ jest pomniejszony (promień Ziemi to 6371 km), żeby wejście na orbitę trwało 3 minuty, a nie kilkanaście. Prawa są te same.

*Kod:* [`SolarSystem::SolarSystem`](../sim/bodies.cpp).

## 1.2. Co to jest orbita

Orbita to **ciągłe spadanie, które nie trafia w planetę**. Statek leci w bok tak szybko, że gdy spadnie o metr, powierzchnia
(bo jest zakrzywiona) też "ucieknie" o metr. Dlatego na orbitę nie wchodzi się lecąc wysoko, tylko **lecąc szybko w bok**.
Wysokość jest potrzebna głównie po to, żeby nie hamowało powietrze.

Na orbicie kołowej grawitacja jest dokładnie siłą dośrodkową:

$$ \frac{v^2}{r} = \frac{\mu}{r^2} \quad\Rightarrow\quad v_{koło} = \sqrt{\frac{\mu}{r}}, \qquad T = 2\pi\sqrt{\frac{r^3}{\mu}} $$

Prędkość ucieczki (odlot na zawsze) jest $\sqrt 2$ razy większa: $v_{uc} = \sqrt{2\mu/r}$.

| Orbita | v kołowa | okres | grawitacja tam |
|---|---|---|---|
| Modra, 48 km | 1258 m/s | 20 min 39 s | 6,4 m/s² |
| Modra, 320 km | 869 m/s | 62 min 41 s | 1,5 m/s² |
| Perła, 15 km | 232 m/s | 29 min 20 s | 0,8 m/s² |
| Rdza, 37 km | 505 m/s | 28 min 23 s | 1,9 m/s² |

Dwa wnioski:

- **Wyżej = wolniej.** Orbita 320 km jest wolniejsza od 48 km, choć trzeba było dodać energii, żeby na nią wejść.
- Grawitacja na orbicie wcale nie znika (6,4 z 9,8 m/s²). Nieważkość bierze się stąd, że statek i wszystko w nim **spada tak samo**.
  Ten fakt jest podstawą trybu FreeFall w grze ([rozdział 2](02_jak_dziala_gra.md#22-trzy-tryby-ruchu)).

## 1.3. Kształt orbity: krzywe stożkowe

Przy jednym ciele przyciągającym tor jest zawsze krzywą stożkową z planetą w ognisku:

$$ r(\nu) = \frac{p}{1 + e\cos\nu} $$

![Elementy orbity](rysunki/elementy_orbity.svg)

$\nu$ (anomalia prawdziwa) to kąt od perycentrum, $e$ - mimośród:

| e | tor |
|---|---|
| 0 | okrąg |
| 0 … 1 | elipsa - statek wróci |
| 1 | parabola - granica ucieczki |
| > 1 | hiperbola - statek odlatuje na zawsze (albo przelatuje obok planety) |

### Dwie wielkości, które się nie zmieniają

Bez ciągu i powietrza stałe są **energia** i **moment pędu** (na kilogram masy):

$$ \varepsilon = \frac{v^2}{2} - \frac{\mu}{r}, \qquad \vec h = \vec r \times \vec v $$

Z nich wynika cała reszta:

$$ a = -\frac{\mu}{2\varepsilon}, \qquad p = \frac{h^2}{\mu}, \qquad \vec e = \frac{\vec v \times \vec h}{\mu} - \frac{\vec r}{r}, \qquad r_{Pe} = \frac{p}{1+e}, \quad r_{Ap} = \frac{p}{1-e} = a\,(1+e) $$

- $\varepsilon < 0$: za mało energii na ucieczkę - orbita zamknięta. $\varepsilon \ge 0$: ucieczka (HUD pokazuje "ucieczka").
- $\vec h$ jest prostopadły do płaszczyzny orbity. Skoro się nie zmienia, **płaszczyzna orbity stoi w miejscu**.
- $\vec e$ pokazuje ze środka planety na perycentrum. Skoro się nie zmienia, **elipsa się nie obraca**.

Położenie i prędkość w jednej chwili wyznaczają więc orbitę na zawsze. To robi `computeElements` i stąd HUD zna Ap, Pe, e, i.

> **Pułapka numeryczna:** statek stojący na gruncie ma prawie zerową prędkość, więc $h \approx 0$ i $e \approx 1$. Wtedy
> $p/(1-e)$ to "prawie zero przez prawie zero" i komputer potrafi wyliczyć nawet nieskończoność. Gra liczy Ap ze wzoru
> $a(1+e)$, który przy $e \to 1$ daje po prostu $2a$ - najwyższy punkt rzutu pionowo w górę. (Przez ten błąd autopilot
> startujący z dokładnie płaskiego lądowiska uznawał, że "apocentrum już osiągnięte", i wyłączał silnik na ziemi.)

### Równanie vis-viva - najważniejszy wzór pilota

Z zasady zachowania energii dostajemy prędkość w dowolnym miejscu orbity:

$$ v^2 = \mu\left(\frac{2}{r} - \frac{1}{a}\right) $$

Prawie każdy manewr w grze to ten wzór użyty dwa razy: *prędkość, jaką chcę mieć* minus *prędkość, jaką mam*.

**Przykład (wejście na orbitę).** Po starcie statek wznosi się do Ap = 49,4 km i ma tam 706 m/s. Orbita kołowa wymaga
$\sqrt{3{,}924\cdot10^{11} / 249\,450} = 1254$ m/s. Trzeba dodać 1254 − 706 = **548 m/s** w kierunku lotu.

*Kod:* [`computeElements`, `stateAtTrueAnomaly`](../sim/kepler.cpp), [`Planner::circularize`](../sim/planner.cpp).

## 1.4. Gdzie będę za t sekund: równanie Keplera

Statek porusza się szybko przy perycentrum i wolno przy apocentrum, więc kąt $\nu$ nie rośnie równomiernie. Dla elipsy
wprowadza się anomalię mimośrodową $E$:

$$ M = n\,t = E - e\sin E, \qquad n = \sqrt{\frac{\mu}{a^3}}, \qquad \tan\frac{E}{2} = \sqrt{\frac{1-e}{1+e}}\,\tan\frac{\nu}{2} $$

$M$ rośnie równomiernie z czasem. W stronę $\nu \to t$ to zwykłe podstawienie (`timeFromPeriapsis`). W stronę $t \to \nu$ równania
$E - e \sin E = M$ **nie da się rozwiązać wzorem** - trzeba szukać numerycznie. Hiperbola ma osobną wersję z $\sinh$.

### Zmienne uniwersalne - jeden kod na elipsę i hiperbolę

Osobne wzory dla elipsy i hiperboli psują się w pobliżu paraboli, a właśnie tam jest statek podczas ucieczki. Dlatego `propagate`
używa jednej zmiennej $\chi$ dla wszystkich torów. Niech $\alpha = 1/a$ (ujemne dla hiperboli), $z = \alpha\chi^2$:

$$ \frac{r_0 v_{r0}}{\sqrt\mu}\,\chi^2 C(z) + (1 - \alpha r_0)\,\chi^3 S(z) + r_0\,\chi = \sqrt\mu\,\Delta t $$

$C$ i $S$ to funkcje Stumpffa (wspólny zapis sin/cos i sinh/cosh). Dla elipsy ($z>0$):
$C = \frac{1-\cos\sqrt z}{z}$, $S = \frac{\sqrt z - \sin\sqrt z}{\sqrt{z^3}}$. Przy $z \approx 0$ kod liczy szereg, bo wzory dzieliłyby 0 przez 0.

Równanie rozwiązuje iteracja Laguerre'a (odmiana metody Newtona, która zbiega także z kiepskiego punktu startu). Potem nowe położenie
i prędkość to kombinacja starych:

$$ \vec r = f\,\vec r_0 + g\,\vec v_0, \qquad \vec v = \dot f\,\vec r_0 + \dot g\,\vec v_0 $$

**Po co tak, zamiast dodawać przyspieszenie co klatkę?** Całkowanie krok po kroku gromadzi błędy: po wielu obiegach orbita by się
rozjechała, a przy czasie x100 000 jeden krok trwałby ponad 1600 s - ponad cały obieg. Wzór daje od razu wynik dla dowolnego Δt.
Test porównuje go z całkowaniem RK4 (różnica poniżej 0,5 m po 600 s lotu).

*Kod:* [`propagate`, `stumpff`, `timeFromPeriapsis`, `timeToRadius`](../sim/kepler.cpp); test `keplerTests` w
[`space_tests.cpp`](../../../tests/space_tests.cpp).

## 1.5. Wiele ciał: strefy wpływu

Na statek naprawdę działają wszystkie ciała naraz, ale tego ruchu nie da się opisać wzorem. Używamy przybliżenia zwanego
**patched conics** ("zszywane stożkowe"): wokół każdej planety jest kula - strefa wpływu. W środku liczy się tylko planeta, na
zewnątrz tylko ciało nadrzędne. Promień według Laplace'a:

$$ r_{SOI} = r_{orbity}\left(\frac{\mu_{planety}}{\mu_{nadrz.}}\right)^{2/5} $$

Na granicy niczego nie przyspieszamy - tylko **zmieniamy punkt odniesienia**:

$$ \vec r_{gwiazda} = \vec r_{planeta} + \vec r_{statek}, \qquad \vec v_{gwiazda} = \vec v_{planeta} + \vec v_{statek} $$

Przykład: statek opuszcza Modrą z prędkością ok. 205 m/s względem niej. Modra pędzi wokół Zorzy 2000 m/s, więc względem gwiazdy statek
ma 2205 m/s. "Nagły" skok prędkości na HUD to tylko zmiana układu.

**Skutek uboczny.** Wewnątrz strefy energię liczymy do jej granicy, a nie do nieskończoności. Prędkość na granicy:

$$ v_{granica}^2 = v_0^2 - 2\mu\left(\frac1{r_0} - \frac1{r_{SOI}}\right) $$

Do lotu na Rdzę na granicy strefy musi zostać nie 0, lecz ok. **205 m/s** - tyle, ile wymaga przelot Hohmanna ([1.8](#18-przelot-hohmanna)). Podstawiamy
$v_{granica} = 205$ i liczymy wstecz prędkość po zapłonie na orbicie 45 km: $v_0 = 1740$ m/s. Statek ma tam już 1266 m/s, więc zapłon to **ok. 475 m/s** (planista gry
znajduje ok. 465-470). Podręcznikowy wzór z nieskończonością dałby 536 m/s.

Ciekawostka: ucieczka z samej granicy strefy wymagałaby 466 m/s, a statek ma 205. Względem samej Modrej leci więc po bardzo wydłużonej elipsie (e ≈ 0,88), którą granica
ucina, zanim statek zdąży zawrócić. Dlatego te 205 m/s to w grze prędkość **na granicy strefy**, a nie prawdziwe $v_\infty$.

**Ile kosztuje to uproszczenie?** Na granicy strefy położenie i prędkość są ciągłe (test: skok poniżej 1 cm) - zmienia się tylko siła. Porównanie tego samego zapłonu 468 m/s z
pełną grawitacją wszystkich ciał naraz (całkowanie RK4, planety na tych samych orbitach): różnica 20 km po 1 h, 267 km na granicy strefy, ale 76 tys. km przy Rdzy. Powód jest wyżej:
z prędkością 205 m/s na granicy statek w pełnym modelu **nie uciekłby** Modrej (potrzeba 466 m/s), bo ona dalej go przyciąga. W świecie gry to bez znaczenia - statek leci według tego samego
modelu, którym liczy mapa. Planując prawdziwą misję, trzeba by użyć wzoru z nieskończonością (536 m/s), a potem poprawek liczonych numerycznie.

*Kod:* [`SolarSystem::convert`](../sim/bodies.cpp), [`FlightSim::checkSoi`, `setRefBody`](../sim/flight_sim.cpp), prognoza na mapie:
[`TrajectoryPredictor::predict`, `findSoiEntry`](../sim/trajectory.cpp).

## 1.6. Silnik rakietowy: wzór Ciołkowskiego

Rakieta odpycha się od własnych spalin. Siła ciągu i zużycie paliwa:

$$ F = \dot m\, v_e, \qquad v_e = I_{sp}\, g_0, \qquad g_0 = 9{,}80665\ \mathrm{m/s^2} $$

$I_{sp}$ (impuls właściwy, w sekundach) mówi, jak oszczędny jest silnik. Zmiana prędkości po spaleniu paliwa:

$$ \Delta v = I_{sp}\, g_0 \ln\frac{m_{start}}{m_{koniec}} $$

Logarytm to zła wiadomość: dwa razy więcej paliwa **nie** daje dwa razy więcej Δv, bo paliwo trzeba rozpędzać razem ze statkiem. Stąd
stopnie - pusty zbiornik i ciężki silnik odrzucamy, zamiast je dalej wozić.

| Stopień | sucha masa | paliwo | ciąg (próżnia) | Isp próżnia / poziom morza | Δv w próżni | czas pracy |
|---|---|---|---|---|---|---|
| 1 | 2,6 t | 19,0 t | 560 kN | 305 / 280 s | 2602 m/s | 101 s |
| 2 | 1,1 t | 6,2 t | 120 kN | 345 / 190 s | 2767 m/s | 175 s |
| Lądownik | 1,5 t | 2,3 t | 46 kN | 330 / 220 s | 3008 m/s | 162 s |
| **Razem** | | **32,7 t na starcie** | | | **8377 m/s** | |

Przykład: stopień 1 spala 19 t z 32,7 t, więc $305 \cdot 9{,}80665 \cdot \ln(32{,}7/13{,}7) = 2602$ m/s.

**Powietrze psuje silnik.** Isp maleje liniowo z ciśnieniem, a ciąg razem z nim (przepływ paliwa jest stały). Stopień 2 na ziemi ma ciąg
0,61 swojego ciężaru - nie oderwałby się. Stopień 1 ma 1,60.

**Ciąg/ciężar (TWR)** = $F / (m g)$. Poniżej 1 rakieta nie wystartuje. Im wyższy, tym krócej walczymy z grawitacją. Lądownik na Rdzy ma 3,5,
na Perle 8,6 - tam łatwo go "przeciągnąć".

### Czas zapłonu i dlaczego zaczynamy przed węzłem

$$ t = \frac{m_0}{\dot m}\left(1 - e^{-\Delta v / v_e}\right) $$

Plan zakłada zmianę prędkości **w jednej chwili**, a silnik potrzebuje np. 17 s. Żeby środek zapłonu wypadł w zaplanowanym punkcie,
zaczynamy **pół czasu zapłonu wcześniej**. HUD uwzględnia to w polu "Zapłon za".

*Kod:* [`Vessel`](../sim/vessel.cpp) (`isp`, `maxThrust`, `stageDeltaV`, `burn`, `burnTime`), `FlightSim::nodeBurnStart`.

## 1.7. Manewry: co daje zapłon w każdym kierunku

Kierunki liczymy z bieżącego ruchu statku (ramka orbitalna):

$$ \hat t = \frac{\vec v}{|\vec v|}\ (\text{prograd}), \qquad \hat n = \frac{\vec r \times \vec v}{|\vec r \times \vec v|}\ (\text{normalna}), \qquad \hat s = \hat t \times \hat n\ (\text{radialna, od planety}) $$

Radialna zawsze wychodzi **od** planety. Wynika to z tożsamości iloczynów: $\hat t \times (\vec r \times \hat t) = \vec r - \hat t\,(\hat t \cdot \vec r)$, czyli $\hat s$ to po prostu
$\vec r$ bez składowej wzdłuż lotu. Iloczyn wektorowy występuje tu dwa razy, więc skrętność układu nie ma znaczenia. Wyjątek: lot dokładnie pionowy
($\vec r \parallel \vec v$), gdzie płaszczyzna orbity, a z nią normalna i radialna, jest nieokreślona.

![Skutki zapłonu](rysunki/kierunki_manewrow.svg)

Zapłon zmienia prędkość **w jednym punkcie**, a orbita jest zamknięta, więc statek wróci do tego punktu. Dlatego miejsce zapłonu
należy i do starej, i do nowej orbity, a zmienia się głównie **druga strona**.

Ten sam zapłon 50 m/s na orbicie kołowej 48 km wokół Modrej:

| Kierunek | Ap | Pe | Inne | Po co |
|---|---|---|---|---|
| prograd +50 | **91,8 km** | 48,0 km | okres 1239 → 1406 s | podnieść drugą stronę, uciec, dogonić cel |
| retrogr. −50 | 48,0 km | **12,1 km** | okres 1107 s | zejść z orbity, zahamować |
| radialna +50 | 58,3 km | 38,5 km | okres prawie bez zmian | drobna zmiana Pe, obrót elipsy |
| normalna +50 | 48,8 km | 48,0 km | nachylenie **2,3°** | zmiana płaszczyzny |

Tylko 50 m/s wstecz wystarczyło, by orbita weszła w atmosferę. Prograd i retrogr. są najskuteczniejsze; normalna jest droga:

$$ \Delta v = 2 v \sin\frac{\Delta i}{2} $$

(obrót płaszczyzny o 30° przy 1258 m/s kosztuje 651 m/s). Zmieniaj płaszczyznę tam, gdzie lecisz wolno - w apocentrum - i tylko w **węźle orbity** (na linii przecięcia płaszczyzn).
Gra liczy nachylenie od 0° do 180° (powyżej 90° obieg wsteczny); przykład z liczbami - [podręcznik, 3.14](03_podrecznik_pilota.md#314-orbity-nachylone-i-biegunowe).

*Kod:* [`orbitFrame`](../sim/kepler.cpp), [`nodeDeltaV`](../sim/trajectory.cpp).

## 1.8. Przelot Hohmanna

Najtańsze (dwoma zapłonami) przejście między dwoma okręgami $r_1$ i $r_2$ to pół elipsy stycznej do obu:

$$ a = \frac{r_1 + r_2}{2}, \quad \Delta v_1 = \sqrt{\frac{\mu}{r_1}}\left(\sqrt{\frac{2 r_2}{r_1 + r_2}} - 1\right), \quad \Delta v_2 = \sqrt{\frac{\mu}{r_2}}\left(1 - \sqrt{\frac{2 r_1}{r_1 + r_2}}\right), \quad t = \pi\sqrt{\frac{a^3}{\mu}} $$

![Przelot Hohmanna z Modrej na Rdzę](rysunki/przelot_hohmanna.svg)

Z Modrej na Rdzę (wokół Zorzy): elipsa wymaga 2205 m/s przy Modrej, a Modra leci 2000 m/s - trzeba uciec z nadwyżką **205 m/s**. U celu
statek ma 1423 m/s, Rdza 1606 m/s - **Rdza dogania statek** z prędkością 184 m/s. Przelot trwa ok. 25 h.

### Okno startowe

Rdza musi dotrzeć w miejsce spotkania równo ze statkiem. W chwili startu musi wyprzedzać Modrą o kąt

$$ \varphi = \pi\left(1 - \left(\frac{r_1 + r_2}{2 r_2}\right)^{3/2}\right) = 45{,}7^\circ $$

Takie ustawienie powtarza się co okres synodyczny $T_{syn} = \dfrac{2\pi}{|\omega_1 - \omega_2|}$ = 72 h. Gra ustawia planety tak, że pierwsze okno
na Rdzę wypada ok. 3 h po starcie, a na Żar ok. 2 h.

### Zagadnienie Lamberta

Hohmann działa tylko dla idealnego ustawienia. Ogólne pytanie: *jestem w $\vec r_1$, chcę być w $\vec r_2$ za czas t - jaką prędkością
ruszyć?* To zagadnienie Lamberta. Dla każdej wartości $z$ (jak w 1.4) da się policzyć czas przelotu. Dla lotów krótszych niż jeden obieg
($z < 4\pi^2$) rośnie on **monotonicznie** z $z$: od hiperbol ($z<0$), przez parabolę ($z=0$), po elipsy, i dąży do nieskończoności przy $z \to 4\pi^2$. Dlatego kod
znajduje właściwe $z$ **bisekcją**. Przy lotach wieloobiegowych czas ma minimum i dwa rozwiązania - tej metody nie wolno do nich użyć. Potem:

$$ \vec v_1 = \frac{\vec r_2 - f\,\vec r_1}{g} $$

Osobny przypadek to $\vec r_2$ dokładnie naprzeciw $\vec r_1$ (180°): płaszczyzna przelotu jest nieokreślona i `solveLambert` zwraca `false`. To akurat idealny Hohmann,
więc planista trafia tuż obok niego.

Komputer pokładowy (klawisz `O`) sprawdza 260 dat startu × 22 czasy przelotu, wybiera najtańszą parę, znajduje miejsce zapłonu na
orbicie, po czym dostraja chwilę i siłę zapłonu metodą Neldera-Meada na modelu stref wpływu z gry. Minimalizuje przy tym **koszt całego lotu**: zapłon + hamowanie przy celu + spodziewaną
korektę. (Szukanie samego najmniejszego minięcia dawało tory, które trafiały w cel, ale nadlatywały za szybko: na Żar razem 1040 zamiast 706 m/s.)

**Lot w stronę gwiazdy** (na Żar) to ten sam wzór z $r_2 < r_1$: zapłon 1 ma zmniejszyć prędkość wokół gwiazdy (z 2000 do 1732 m/s), a u celu statek jest szybszy od planety (2887 wobec
2582 m/s). Kąt fazowy wychodzi ujemny, −97°: cel startuje **za** Modrą i ją dogania. Okno co 30 h.

*Kod:* [`solveLambert`](../sim/kepler.cpp), [`Planner::interplanetary`, `toChild`, `correction`](../sim/planner_transfer.cpp).

## 1.9. Efekt Obertha: hamuj i przyspieszaj nisko

Energia kinetyczna to $v^2/2$, więc zapłon Δv zmienia energię o

$$ \Delta\varepsilon = v\,\Delta v + \frac{\Delta v^2}{2} $$

Ten sam zapłon daje więcej energii, gdy statek już leci szybko, czyli nisko. 400 m/s dodane na orbicie Modrej 48 km to 583 kJ/kg, na 320 km -
427 kJ/kg, na 1500 km - tylko 272 kJ/kg.

Dlatego ucieczkę robimy z niskiej orbity, a hamowanie przy celu w perycentrum. Przykład (Rdza, wzory z nieskończonością): hamowanie na orbitę
37 km prosto w perycentrum kosztuje **233 m/s**, a zatrzymanie się na 1000 km i dopiero potem zejście na 37 km - razem **397 m/s**.

## 1.10. Powietrze

Gęstość i ciśnienie maleją wykładniczo z wysokością: $\rho(h) = \rho_0\, e^{-h/H}$. Modra: $\rho_0 = 1{,}2$ kg/m³, $H = 4$ km. Rdza: 0,018 kg/m³, $H = 3{,}5$ km.

**Ciśnienie dynamiczne** ("jak mocno napiera wiatr", na HUD `q`):

$$ q = \tfrac12 \rho v^2 $$

Podczas startu najpierw rośnie (przyspieszamy), potem maleje (powietrze rzednie). Największe w przykładowym locie: 18 kPa na 5 km.

Siłę aerodynamiczną gra rozkłada w **układzie rakiety**, a nie toru: na **osiową** (wzdłuż kadłuba) i **poprzeczną** (prostopadle do kadłuba).
$\alpha$ to kąt między dziobem a lotem, $R$ - promień, $L$ - długość:

$$ F_{oś} = q \cdot 0{,}35\,\pi R^2 \cos^2\alpha \ \ (\times 2{,}2 \text{ lecąc tyłem}), \qquad F_{poprz} = q \cdot 0{,}6 \cdot 0{,}9 \cdot 2 R L \cdot \sin\alpha $$

W lotnictwie "opór" to składowa **przeciwna do lotu**, a "siła nośna" - **prostopadła do lotu**. Przy $\alpha \ne 0$ obie powstają z rzutu tych dwóch sił, więc rakieta
lecąca pod kątem dostaje też trochę siły nośnej. Wzory są uproszczone: w rzeczywistości opływ poprzeczny walca rośnie jak $\sin^2\alpha$, a smukły kadłub daje siłę
jak $\sin 2\alpha$. Liniowe $\sin\alpha$ jest proste i stabilne numerycznie.

Bok rakiety jest dużo większy niż jej czubek, więc w gęstym powietrzu **dziób trzeba trzymać blisko kierunku lotu**. Siła poprzeczna jest zaczepiona
za środkiem masy (stateczniki), więc prostuje rakietę jak chorągiewkę. Spadochron: $F = q \cdot 1500\ \mathrm{m^2}$, ograniczony do ok. 6 g.

**Prędkość graniczna.** Spadający statek przestaje przyspieszać, gdy opór równa się ciężarowi: $q\,C_dA = m g$. Dlatego $q$ przy spadaniu zależy tylko od masy
i przekroju - ciężki lądownik spada zbyt szybko na spadochron ([podręcznik, 3.9](03_podrecznik_pilota.md#39-powrót-na-modrą-i-spadochron)).

*Kod:* `CelestialBody::density/pressure` w [`bodies.cpp`](../sim/bodies.cpp), [`FlightSim::applyAerodynamics`](../sim/flight_control.cpp).

## 1.11. Straty przy starcie

Gdyby nie było powietrza i silnik działał w jednej chwili, wejście na orbitę 49,5 km kosztowałoby ok. 1550 m/s. Zmierzony lot zużył
**2240 m/s**. Różnica (ok. 700 m/s) to:

- **straty grawitacyjne** - lecąc pionowo, w każdej sekundzie tracimy $g$ = 9,8 m/s na samo "wiszenie". Strata $= \int g \sin\gamma\,dt$ ($\gamma$ - kąt toru
  nad horyzontem), więc im wcześniej lecimy poziomo, tym lepiej;
- **opór powietrza** - karze za szybki lot nisko;
- **gorszy Isp** w gęstym powietrzu.

Pierwsza strata każe się pochylać wcześnie, dwie pozostałe - najpierw wyjść wyżej. Kompromisem jest **zakręt grawitacyjny**: raz lekko pochylić
rakietę, a potem trzymać dziób w kierunku lotu. Grawitacja sama zakrzywi tor.

## 1.12. Obrót statku

Ruch obrotowy: $\vec M = I\,\dot{\vec\omega}$. Moment daje wychylana dysza (przy pracującym silniku) i silniczki obrotowe (zawsze).

Regulator SAS działa w dwóch krokach. Błąd kąta $\theta$ zamienia na żądaną prędkość obrotu, z której **zdąży wyhamować**:

$$ \omega_{cel} = \min\left(0{,}6,\ \ 0{,}65\sqrt{2\,\alpha_{max}\,\theta},\ \ 2\theta\right), \qquad \alpha_{max} = \frac{M_{max}}{I} $$

a potem liczy moment: $M = I\,(\omega_{cel} - \omega)/0{,}12\ \mathrm{s}$, obcięty do $\pm M_{max}$. Pierwiastek to wzór na drogę hamowania
($\omega^2 = 2\alpha\theta$) - ta sama zasada, co przy lądowaniu. Obrót o 180°: cała rakieta 22 s, stopień 2 + lądownik 15 s, lądownik 6 s.

*Kod:* [`FlightSim::applyAttitude`](../sim/flight_control.cpp).

## 1.13. Lądowanie: ile wcześniej hamować

Silnik musi zgasić prędkość i jednocześnie trzymać ciężar. Przy opadaniu pionowym z wysokości $h$ da się wyhamować z prędkości

$$ v_{max}(h) = \sqrt{2\,(a_{silnik} - g)\,h} $$

Przy locie po łuku nie ma prostego wzoru (masa maleje, kierunek się zmienia), więc autopilot **symuluje hamowanie naprzód** krokiem 0,25 s i
zaczyna, gdy przewidywane miejsce zatrzymania wypada ok. 380 m nad ziemią (`brakeStopHeight`). W końcówce trzyma
$v = \sqrt{2 \cdot 0{,}3\,(a - g)\,h}$, czyli 30% możliwości - reszta to zapas.

*Kod:* [`Autopilot::brakeStopHeight`, `updateBraking`, `updateDescent`](../sim/autopilot_landing.cpp), [`FlightSim::predictBrake`](../sim/flight_control.cpp).

## 1.14. Czego gra nie symuluje

- planety się nie obracają (start na wschód nie daje darmowej prędkości) i krążą po idealnych okręgach w jednej płaszczyźnie,
- działa naraz jedno ciało (strefy wpływu) - nie ma np. punktów Lagrange'a. Pływy od tego jednego ciała działają na odrzucone stopnie
  i odłamki ([2.2](02_jak_dziala_gra.md#22-trzy-tryby-ruchu)), ale nie obracają statku,
- powietrze stoi, nie ma wiatru i nagrzewania przy wejściu w atmosferę,
- środek masy rakiety nie przesuwa się w miarę spalania paliwa (zmienia się dopiero po odrzuceniu stopnia),
- odrzucone stopnie znikają po 240 s, 2,5 km od statku albo po przyspieszeniu czasu.

## 1.15. Pełna grawitacja: jak jest, jak można i co by dało

### Jak jest

Na statek działa naraz **jedno** ciało - to, w którego strefie wpływu jest (1.5). Dzięki temu ruch bez silnika to zawsze krzywa stożkowa liczona wzorem (1.4):

- przyspieszenie czasu x100 000 to jeden skok wzorem, bez błędu, który by narastał,
- tor na mapie to elipsy i hiperbole - dokładnie te, którymi statek poleci,
- planista może ze sobą porównywać tysiące wariantów (Lambert, Hohmann, vis-viva), bo każdy liczy się w mikrosekundach.

Cena to rozjazd z rzeczywistością (1.5): ten sam zapłon w pełnym modelu daje po 1 h 20 km różnicy, na granicy strefy 267 km, przy Rdzy 76 tys. km. W grze to bez
znaczenia, bo statek leci według tego samego modelu, którym liczy mapa i planista.

Kilku rzeczy nie ma wcale: nie ma pływów od gwiazdy ani od Perły, nie ma punktów Lagrange'a, a asysta grawitacyjna to dwie sklejone stożkowe.

### Jak można: całkowanie krok po kroku

**1. Siły.** Przyspieszenie od wszystkich ciał naraz:

$$ \ddot{\vec r} = -\sum_i \mu_i \frac{\vec r - \vec r_i}{|\vec r - \vec r_i|^3} $$

Liczymy nadal względem planety (dokładność `double`, krótkie liczby), ale ta planeta sama spada na gwiazdę. W jej układzie dochodzi więc **człon pośredni**: od
przyspieszenia statku odejmujemy przyspieszenie samej planety. Zostaje różnica - siła pływowa. Tak już liczymy ruch odłamków w bańce (2.2).

**2. Całkowanie.** Krok po kroku, np. RK4 (w testach gry porównujemy nim wzór Keplera, 1.4). Lepsze do długich lotów są metody **symplektyczne** (np. Verlet, "skok żaby"):
nie liczą idealnie dokładnie, ale nie "pompują" energii - orbita nie rozkręca się przez tysiące obiegów. Krok musi być **zmienny**: blisko planety krótki (sekunda),
w przestrzeni międzyplanetarnej długi (minuty) - metoda RK45 sama dobiera krok do zadanego błędu.

**3. Metoda Enckego - najbardziej pasująca do tej gry.** Bańka już spada po stożkowej wzorem Keplera. Wystarczy całkować tylko **odchyłkę** od niej, wywołaną resztą ciał.
Odchyłka jest mała (pływ od Zorzy przy orbicie 48 km: 0,0012 m/s², od Perły do 0,0007 m/s², wobec 6,4 m/s² grawitacji Modrej), więc mieści się w dokładnych liczbach i
pozwala na długie kroki. Gdy urośnie, "przepinamy" stożkową na nową (rektyfikacja). Tak liczono tory sond, zanim komputery były szybkie.

**4. Przyspieszenie czasu.** Zamiast jednego skoku - setki lub tysiące kroków na klatkę (orbita 48 km: ok. 100 kroków na obieg, czyli przy x100 000 ok. 8000 kroków na klatkę,
po kilka mikrosekund). To się mieści, ale trzeba pilnować, żeby klatka nie trwała dłużej niż czas, który ma symulować.

**5. Mapa.** Tor to już nie elipsa, tylko lista punktów z całkowania (kilka tysięcy na dobę lotu), liczona od nowa po każdej zmianie węzła - najlepiej na osobnym wątku.
Strefy wpływu zostają tylko jako podpowiedź ("tu dominuje Rdza").

**6. Planowanie.** Wzory nadal dają **pierwsze przybliżenie** (Lambert, Hohmann). Potem metoda strzałów: zapłon -> całkowanie lotu -> o ile minęliśmy cel -> poprawka zapłonu
(Newton albo Nelder-Mead, który już mamy). Każda próba to całe całkowanie lotu (milisekundy zamiast mikrosekund), więc planista musiałby liczyć w tle.

Dla porządku: planety dalej krążyłyby po swoich okręgach (efemerydy). Wpływ statku na planety pomijamy, a wpływ planet na siebie nawzajem w grze można pominąć.

### Co by to dało

| Zysk | Przykład w tym układzie |
|---|---|
| Prawdziwy koszt ucieczki | 536 zamiast 470 m/s - po wyjściu ze strefy Modra dalej przyciąga statek |
| Punkty Lagrange'a | L1 między Modrą a Zorzą ok. 3740 km od Modrej, między Perłą a Modrą ok. 230 km od Perły - miejsca, gdzie statek "wisi" przy mniejszym ciele |
| Zaburzenia orbit | Perła i Zorza powoli zmieniają orbitę parkingową (rząd setek metrów na obieg, w dużej części się uśrednia, ale np. obraca elipsę) |
| Płynne asysty grawitacyjne | przelot obok Perły jako jeden tor, a nie dwie sklejone krzywe |
| Ciekawsze trasy | przechwycenie bez hamowania (statek "wpada" na orbitę przez L1), tory z bardzo małym kosztem i długim czasem |
| Nauka | przełącznik "strefy wpływu / pełna grawitacja" i porównanie torów na mapie |

| Koszt | |
|---|---|
| Planista i autopilot | każde przeliczenie wolniejsze o rzędy wielkości; więcej korekt w drodze |
| Mapa | tor liczony w tle, bez elips i podpisów Ap/Pe wprost ze wzoru |
| Przewidywalność | po zmianie węzła tor "ustala się" dopiero po przeliczeniu |

Najtańszy pierwszy krok: tryb Enckego tylko dla **ruchu statku** (bańki) i rysowania toru, z planistą nadal na strefach wpływu. Korekty kursu nadrobiłyby różnicę, a gracz
zobaczyłby, ile one naprawdę kosztują.


## 1.16. Asysta grawitacyjna: przelot obok księżyca

W układzie księżyca przelot to zwykła hiperbola: statek wlatuje do strefy z prędkością $v_\infty$ i wylatuje z **tą samą** prędkością,
tylko obróconą o kąt

$$ \delta = 2 \arcsin \frac{1}{e}, \qquad e = 1 + \frac{r_p v_\infty^2}{\mu_{księżyca}} $$

($r_p$ - perycentrum przy księżycu). Im bliżej i wolniej, tym większy obrót. Ale księżyc sam leci wokół planety z prędkością $\vec V$,
więc względem **planety** statek ma $\vec V + \vec v_\infty$ przed przelotem i $\vec V + \vec v_\infty'$ po nim. Obrót $\vec v_\infty$
zmienia tę sumę:

- przelot **za** księżycem (od strony, z której odlatuje) obraca prędkość w stronę $\vec V$ - statek przyspiesza,
- przelot **przed** księżycem - zwalnia (tak można tanio "spaść" na planetę).

Energię daje ruch księżyca (który zwalnia o niezauważalnie mało), więc paliwa to nie kosztuje - wymaga tylko trafienia we właściwe miejsce
o właściwej porze.

**Ile daje Perła.** Perła leci z prędkością 495 m/s, a $\mu$ ma ok. 110 razy mniejsze niż Modra. Przy przelocie ok. 25 km nad nią tor
obraca się o 15-20°, a prędkość względem Modrej rośnie o **ok. 50 m/s**. Zapłon z orbity 60 km na Rdzę spada z 452 m/s do ok. 406 m/s,
cały lot (zapłon + hamowanie przy Rdzy) z 654 do 609 m/s. Mniej niż w prawdziwych misjach przy Jowiszu, ale "za darmo".

Asysta ma swoje warunki: księżyc musi stać we właściwym miejscu w oknie startowym, a tor jest bardzo czuły - błąd zapłonu o 1 m/s
przesuwa przelot o kilometry, a to zmienia kierunek wylotu. Dlatego po zapłonie zawsze robi się **korektę przed przelotem**
(zwykle 1-3 m/s).

*Kod:* [`Planner::assisted`, `correctionVia`, `findFlybys`](../sim/planner_assist.cpp).

## 1.17. Asysta przy planecie: Iskra i Szron

To samo co w 1.16, tylko przelatujemy obok planety, a "planetą" układu jest gwiazda. Planeta ma dużo większe $\mu$ niż Perła, więc
obraca tor znacznie mocniej:

- **Żar** ($\mu$ = 5,4·10¹⁰): statek nadlatuje z $v_\infty$ ≈ 650 m/s, perycentrum 36 km nad powierzchnią: $e$ ≈ 2,1, obrót ok. 56°. Przelot
  przed Żarem (od strony, w którą on leci) **odbiera** statkowi ok. 850 m/s względem Zorzy - tor schodzi do orbity Iskry. Bez asysty
  całą tę prędkość musiałby wytracić silnik: przy Iskrze statek nadlatywałby szybciej, a hamowanie byłoby droższe.
- **Grom** ($\mu$ = 2·10¹²): $v_\infty$ ≈ 340 m/s, perycentrum ok. 1900 km nad chmurami, $e$ ≈ 1,13 - obrót ok. 124°. Przelot za
  Gromem dodaje ok. 600 m/s; statek dolatuje do Szronu wolniej niż lotem wprost, więc taniej hamuje.

**Jak planuje komputer** ([`planetAssist`](../sim/planner_assist.cpp)): dwa odcinki Lamberta (1.8) - Modra → planeta przelotu
→ cel - po siatce dat startu i czasów obu odcinków. Przelot bez silnika musi spełniać dwa warunki:

$$ |\vec v_{\infty,we}| = |\vec v_{\infty,wy}|, \qquad \text{obrót} \le \delta_{max} = 2\arcsin\frac{1}{1 + r_{p,min} v_\infty^2/\mu} $$

Złamanie ich to kara w koszcie (różnicę prędkości trzeba by dopłacić silnikiem). Odcinki nie mogą też zahaczać o strefę innej planety
(np. Rdzy w drodze do Gromu) - taki przypadkowy przelot rozregulowałby tor. Potem zapłon ucieczki z orbity parkingowej, wycelowanie
w planetę przelotu z właściwej strony i dostrojenie na pełnej prognozie stref wpływu.

Uwaga: przelot przez strefę Żaru przecina orbitę jego księżyca Popiołu - czasem tor zahacza o strefę Popiołu (przelot w przelocie).
Prognoza to uwzględnia, korekty też.
