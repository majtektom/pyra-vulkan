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
| Perła (księżyc, 1100 km od Modrej) | 50 | 1,40 | 3,5·10⁹ | 374 m/s | 167 km | brak |
| Rdza (dalej od gwiazdy) | 100 | 3,50 | 3,5·10¹⁰ | 837 m/s | 2130 km | do 22 km, rzadka |
| Żar (bliżej gwiazdy) | 110 | 4,50 | 5,445·10¹⁰ | 995 m/s | 984 km | brak |
| Popiół (księżyc Żaru, 350 km od niego) | 25 | 1,60 | 1,0·10⁹ | 283 m/s | 71 km | brak |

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

**Ile kosztuje to uproszczenie?** Na granicy strefy położenie i prędkość są ciągłe (test: skok poniżej 1 cm) - zmienia się tylko siła. Ten sam zapłon 468 m/s w pełnej
grawitacji wszystkich ciał: 20 km różnicy po 1 h, 267 km na granicy strefy, 8300 km przy Rdzy. Powód jest wyżej - z prędkością 205 m/s na granicy statek **nie uciekłby**
Modrej, bo ona dalej go przyciąga. Dlatego od tej wersji statek leci w pełnej grawitacji (metoda Encke'a, [1.15](#115-pełna-grawitacja-metoda-enckea)), a strefy wpływu
zostały w dwóch rolach: mówią, **względem którego ciała** liczymy (dokładność liczb), i są szybkim modelem dla planisty, którego plany dopracowuje metoda strzałów.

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

**Nagrzewanie.** Powietrze sprężone przed statkiem jest gorące. Strumień ciepła w punkcie czołowym (wzór Suttona-Gravesa):
$$\dot q = k \sqrt{\rho / R_n}\; v^3,\qquad k = 1{,}74\cdot 10^{-4}$$
($R_n$ - promień czoła: tępe dno lądownika ok. $2r$, dziób ok. $0{,}35r$). Poszycie o pojemności cieplnej $C$ = 3000 J/(m²K)
ogrzewa $\dot q$, a chłodzi promieniowanie: $C\,\dot T = \dot q - \varepsilon\sigma(T^4 - T_0^4)$, więc temperatura dąży do równowagi
$T = (\dot q/\varepsilon\sigma)^{1/4}$. Osłona ablacyjna dna trzyma 1150 K, dopóki ma materiał (zapas 5 MJ/m²), poszycie wytrzymuje 1600 K.
Liczby dobrane do zmniejszonego układu: z orbity (1,25 km/s) bezpiecznie, powrót wprost z planet (2,8 km/s) - tylko dnem do przodu
([podręcznik, 3.9](03_podrecznik_pilota.md#nagrzewanie-przy-wejściu-w-atmosferę)). *Kod:* [`heating.h`](../sim/heating.h), `FlightSim::updateHeating`.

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

- planety się nie obracają (start na wschód nie daje darmowej prędkości) i krążą w jednej płaszczyźnie,
- statek nie przyciąga planet (ciała przyciągają się wszystkie nawzajem - [1.20](#120-ruch-planet-w-pełnej-grawitacji-efemeryda); statek czuje je wszystkie - [1.15](#115-pełna-grawitacja-metoda-enckea)). Pływy działają też na odrzucone
  stopnie i odłamki ([2.2](02_jak_dziala_gra.md#22-trzy-tryby-ruchu)), ale nie obracają statku,
- powietrze stoi, nie ma wiatru; nagrzewanie liczy tylko dwa punkty (dno i dziób), bez przewodzenia ciepła wewnątrz statku,
- środek masy rakiety nie przesuwa się w miarę spalania paliwa (zmienia się dopiero po odrzuceniu stopnia),
- odrzucone stopnie znikają po 240 s, 2,5 km od statku albo po przyspieszeniu czasu.

## 1.15. Pełna grawitacja: metoda Encke'a

Statek czuje **wszystkie ciała naraz**. Planety, księżyce i gwiazda też przyciągają się nawzajem ([1.20](#120-ruch-planet-w-pełnej-grawitacji-efemeryda)).
Przegląd innych metod i pomiary: [1.18](#118-metody-liczenia-ruchu-przegląd-i-pomiary).

### Pomysł: stożkowa plus mała odchyłka

Ruch statku rozkładamy na dwie części (Johann Encke, 1857 - tak liczono tory komet):

1. **orbitę odniesienia** - stożkową wokół ciała ze strefy wpływu, liczoną **wzorem** Keplera (1.4), dokładnie dla dowolnie długiego kroku,
2. **odchyłkę** $\delta\vec r = \vec r - \vec\rho$ od niej, którą powodują pozostałe ciała. Tylko ją całkujemy krok po kroku (RK4).

Odchyłka jest tysiące razy mniejsza od samego ruchu (przy niskiej orbicie Modrej pływ gwiazdy to 0,0012 m/s² wobec 7,4 m/s² grawitacji Modrej), więc i błąd całkowania jest
tysiące razy mniejszy, a kroki mogą być długie: kilka sekund przy planecie, kwadranse w drodze między planetami.

**Równanie odchyłki.** Prawdziwy tor przyspiesza o $-\mu\vec r/r^3 + \vec a_z$ (zaburzenie), odniesienia o $-\mu\vec\rho/\rho^3$. Różnica:

$$ \delta\ddot{\vec r} = -\frac{\mu}{\rho^3}\left(\delta\vec r + f(q)\,\vec r\right) + \vec a_z(\vec r), \qquad q = \frac{\delta\vec r\cdot(\delta\vec r - 2\vec r)}{r^2}, \qquad f(q) = q\,\frac{3 + 3q + q^2}{1 + (1+q)^{3/2}} $$

$f(q) = 1 - (\rho/r)^3$ zapisane po swojemu (wzór Battina): wprost odejmowalibyśmy dwa wektory ~7 m/s² różniące się o $10^{-9}$ i z liczby zostałoby kilka cyfr.

**Rektyfikacja w każdym kroku.** Po każdym kroku orbitę odniesienia zakładamy od nowa z bieżącego stanu, więc odchyłka zawsze startuje od zera. Dzięki temu stan statku
pozostaje zwykłym położeniem i prędkością - zapis gry, mapa, autopilot i bańka fizyki (2.2) się nie zmieniły.

**Długość kroku** (`enckeStepSize`): 1/20 czasu $\sqrt{r^3/\mu}$ wokół ciała odniesienia (ok. 1/125 obiegu) i tyle samo dla bliskiego ciała zaburzającego, a przy
przelocie obok ciała, którego przyciąganie się liczy - 1/50 czasu $d/v$ jego mijania. Przy Modrej to ok. 9 s, w drodze między planetami - kilka minut.

### Wyraz pośredni

Liczymy względem środka ciała odniesienia, a ono samo przyspiesza. Od przyciągania statku przez każde ciało odejmujemy więc jego przyciąganie **w środku ciała odniesienia**:

$$ \vec a_z = \sum_{k \neq ref} \mu_k\left(\frac{\vec r_k - \vec r}{|\vec r_k - \vec r|^3} - \frac{\vec r_k}{|\vec r_k|^3}\right) $$

Zostają siły pływowe - gwiazda przyciąga statek i Modrą prawie tak samo, liczy się tylko różnica. Drugi wyraz to dokładnie przyspieszenie ciała odniesienia - bo ciała
naprawdę poruszają się pod wpływem tych sił (1.20). Dotyczy to też gwiazdy: ją także ciągną planety (najmocniej Grom), więc i w jej układzie wyraz pośredni jest.

Dzięki temu ruch statku nie zależy od wyboru układu: zmiana strefy wpływu to tylko zmiana ciała odniesienia, a przyspieszenie na granicy zostaje to samo (zmierzone:
różnica 6·10⁻⁷ grawitacji Perły; ten sam lot liczony w strefie ciała i w układzie nadrzędnym po 20 000 s różni się o 0,02-0,4 m).

**Historia - planety na szynach.** Dawniej planety jechały po stałych okręgach i nie czuły się nawzajem. Wtedy żaden wyraz pośredni nie był spójny:
- przyspieszenie ciała z jego okręgu (samo przyciąganie gwiazdy): statek przy Rdzy czuł **pełne** przyciąganie Modrej i Gromu (ok. 0,001 m/s²), a Rdza nie. Taka stała siła z
  boku pompuje mimośród (efekt Starka): orbita 45 km schodziła w półtorej doby do 18 km,
- przyciąganie wszystkich ciał (jak teraz), choć ciało jechało po okręgu: na granicy strefy przyspieszenie **skakało** o 2-11% grawitacji ciała (Rdza 2%, Modra 5%,
  Perła 9%, Popiół 11%), a lot w strefie różnił się od lotu liczonego w układzie gwiazdy - po 11 h przy Modrej o 22 km, po 6 h przy Perle o 87 km.
Usunąć to dało się tylko, puszczając planety też w pełnej grawitacji (1.20).

### Gdzie to działa w grze

| Miejsce | Co robi |
|---|---|
| FreeFall (lot) | bańka spada krokami Encke'a zamiast samym wzorem (`propagatePerturbed`, 2.2) |
| Surface (przy ziemi) | grawitacja świata fizyki z zaburzeniami (`gravityAcceleration`) |
| Rails (przyspieszenie czasu) | kroki Encke'a; strefę i wysokość sprawdza się po każdym kroku (`advanceRailsPerturbed`) |
| Stopień czekający na orbicie | ten sam ruch co statek - inaczej po godzinach przy Perle rozjechałyby się o kilometry |
| Mapa, HUD, autopilot | prognoza toru krokami Encke'a (`predictPerturbed`, 2.6) |
| Planista | nadal stożkowe, a wynik dopracowuje metoda strzałów (niżej) |

### Planowanie: stożkowe + metoda strzałów

Optymalizacja w planiście woła prognozę tysiące razy, więc dalej liczy na stożkowych (mikrosekundy). Plan dopracowuje potem `Planner::refine` w pełnym modelu - tak planuje się
prawdziwe misje ("differential correction"):

1. z toru stożkowego bierzemy **punkt płaszczyzny B**: z której strony i jak daleko od celu ma przelecieć statek - kierunek momentu pędu względem celu razy odległość
   największego zbliżenia (przy bliskim przelocie to perycentrum),
2. lot w pełnym modelu daje ten sam punkt dla prawdziwego toru; różnica to chybienie,
3. **Levenberg-Marquardt** (między metodą Newtona a schodzeniem wzdłuż gradientu) zmienia zapłon, aż chybienie zniknie. Jakobian - z różnic skończonych (0,02 m/s).

Zapłon z orbity parkingowej zmienia siłę i składową normalną (chwila zapłonu zostaje); korekta w locie - trzy składowe. Czego próbowaliśmy i dlaczego nie działało (szczegóły w
komentarzu `planner_refine.cpp`): punkt w **ustalonej chwili** (chwila i siła zapłonu przesuwają go prawie w tę samą stronę - Newton skakał daleko), pełny wektor
perycentrum, klasyczny parametr zderzenia $|h|/v_\infty$ (przy wolnym, dalekim minięciu daje fałszywe dopasowanie), dodatkowy warunek na chwilę przylotu albo $v_\infty$
(poprawka uciekała w drogą składową normalną). Grawitacja liczy się jak dla punktu, więc tor "przez środek Żaru" wyglądał dla strzałów na poprawny - stąd **kara** za każdy
metr pod bezpieczną wysokością przy innym ciele niż cel.

Pozostałe narzędzia pełnego modelu:

- `correctionExact` - korekta w locie liczona od razu w pełnym modelu, z celem "perycentrum na bezpiecznej wysokości": za przelotem obok Perły zysk prędkości wychodzi
  inny niż na stożkowych (ok. 130 zamiast 49 m/s), więc planu ze stożkowych w ogóle nie ma czego poprawiać. Start z siatki małych zapłonów (do 20 m/s) - przelot je wzmacnia,
- `refinePeriapsis` - korekta perycentrum w strefie celu: przy Żarze pływ gwiazdy w ciągu 2000 s dolotu zepchnął "bezpieczne" 18 km pod powierzchnię,
- lądowanie przy bazie: chwila zejścia z orbity szukana w pełnym modelu, przy silnych pływach głębsze zejście (perycentrum 0,8 promienia zamiast 0,9),
- **asysta czy wprost** (`bestAssist`, `exactCost`): decyzja w modelu, w którym statek leci - każdy plan w dwóch wersjach (dopracowany
  `refine` i surowy ze stożkowych), policzony razem z korektą (przed przelotem w pełnym modelu, za przelotem w pełnym modelu albo ze stożkowych -
  liczy się najtańsza) i hamowaniem; asysta wygrywa tylko z zapasem na korekty (150 m/s albo 10%). Gdy na stożkowych obiecuje dużo, a w pełnym
  modelu odpada - jeszcze jedna próba z punktu orbity pół obiegu dalej (wynik bywa bardzo czuły na start). Wynik: Iskra przez Żar - tak (ok. 850
  zamiast 1200-1300 m/s), Szron przez Grom - nie (1205 zamiast 941 m/s), Rdza przez Perłę - brak dobrego przelotu, Żar przez Perłę - tak
  (ok. 720 zamiast 790 m/s). Na stożkowych wszystkie wyglądały na opłacalne. Projekt asysty planety ma też karę za czas lotu (25 m/s na czas
  dwóch połówek elips Hohmanna): wariant 21 h na Iskrę był na stożkowych o 5 m/s tańszy od 13 h, a w pełnym modelu w ogóle nie dolatywał,
- **utrzymanie orbity**: niska orbita Popiołu (sfera Hilla tylko ok. 64 km, bo Żar jest blisko) w kilkanaście minut zmienia się z kołowej w taką, która uderza w
  powierzchnię. Autopilot sprawdza prognozę przed czekaniem na okno startowe i w razie potrzeby najpierw wyrównuje orbitę.

### Co to dało (zmierzone)

| | Strefy wpływu | Encke |
|---|---|---|
| Tor na mapie | elipsy i hiperbole | prawdziwy tor (próbki z każdego kroku Encke'a, interpolacja Hermite'a, 2.6) |
| Zapłon na Rdzę z 45 km | 468 m/s | 472 m/s (Modra hamuje statek za granicą strefy) |
| Ten sam zapłon bez poprawki | trafia | mija Rdzę o 8300 km |
| Przelot + hamowanie przy celu | Modra→Rdza 729, Modra→Żar 706, Rdza→Modra 685, Żar→Modra 694 m/s | 741, 760, 730, 726 m/s (pływy gwiazdy przy celu; plan nie jest optymalizowany od nowa w pełnym modelu) |
| Asysta: ile więcej paliwa na orbicie celu niż przy locie wprost | Iskra 277, Szron 150 m/s | Iskra ok. 550 m/s; Szron - planista odmawia (w locie asysta wychodziła o 300 m/s droższa) |
| Autopilot trafia w bazę (6 ciał) | 2-7 m | 2-7 m (Popiół dopiero po szukaniu zejścia w pełnym modelu - wcześniej 21 km) |
| Niska orbita Modrej po 4000 s | - | 1,1 km od stożkowej |
| Niska orbita Popiołu 9,5 km | stała | po 22 min perycentrum pod powierzchnią |
| Czas testów `space_tests` | 1 min 17 s | 2 min 4 s |

Czego nadal nie ma: planety nie czują statku i się nie obracają. (Liczby w tabeli są sprzed przejścia planet na pełną grawitację - 1.20; obecne koszty przelotów:
Modra→Rdza 776, Modra→Żar 786, Rdza→Modra 760, Żar→Modra 725 m/s.)

*Kod:* [`gravity.h/.cpp`](../sim/gravity.cpp) (zaburzenia, krok Encke'a), [`trajectory_perturbed.cpp`](../sim/trajectory_perturbed.cpp) (prognoza),
[`planner_refine.cpp`](../sim/planner_refine.cpp) (strzały), [`flight_sim.cpp`](../sim/flight_sim.cpp) (`fixedStep`, `advanceRailsPerturbed`, `advanceParked`),
testy `gravityTests` w [`space_tests.cpp`](../../../tests/space_tests.cpp).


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

**Ile daje Perła.** Perła leci z prędkością 600 m/s, a $\mu$ ma ok. 110 razy mniejsze niż Modra. Od kiedy krąży bliżej Modrej (1100 km
zamiast 1600 - inaczej w pełnej grawitacji Zorza wyrywała ją z orbity, 1.20), statek mija ją szybciej i asysta daje mało: sam przelot zmienia
prędkość względem Zorzy o kilka m/s. Opłaca się w drodze na Żar: cały lot z orbity 45 km (zapłon, korekta, hamowanie) w pełnym modelu ok.
720 zamiast 790 m/s. Na Rdzę planista nie znajduje dobrego przelotu, na Szron na stożkowych obiecuje 30 m/s, a w pełnym modelu traci prawie 40.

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

## 1.18. Metody liczenia ruchu: przegląd i pomiary

Ten sam problem - jak statek porusza się w polu wielu ciał - da się liczyć na wiele sposobów. Wszystkie poniżej porównaliśmy na jednym przypadku: niska orbita Modrej (60 km),
10 obiegów (13 300 s), wszystkie ciała. Wzorzec: RK4 z krokiem 0,05 s. Liczby daje `SPACE_GRAVITY_REPORT=1 ./bin/space_tests` (funkcja `gravityMethodsReport`).

| Metoda | Krok 1 s | Krok 10 s | Krok 60 s | Sił na krok |
|---|---|---|---|---|
| Euler jawny | 626 km | 917 km | 3170 km | 1 |
| Euler półjawny (symplektyczny) | 294 m | 26 km | 565 km | 1 |
| Verlet (leapfrog) | 122 m | 12 km | 380 km | 1 |
| RK4 całego przyspieszenia (Cowell) | < 1 mm | 6,9 m | 42 km | 4 |
| **Encke (stożkowa wzorem + RK4 odchyłki)** | < 1 mm | **< 1 mm** | **0,28 m** | 4 + 2 wzory Keplera |
| same stożkowe (bez zaburzeń) | - | - | 3,6 km (błąd modelu) | 0 |

Encke przy kroku 60 s jest dokładniejszy niż RK4 przy kroku 10 s, choć liczy 6 razy mniej kroków. Powód: RK4 musi "wygiąć" cały tor wokół planety (7 m/s² co krok), a Encke
tylko maleńką odchyłkę (0,001 m/s²) - błąd metody rośnie z wielkością tego, co całkujemy.

### Analityczne

**Wzór Keplera (dwa ciała, 1.4).** Dokładny dla dowolnie długiego skoku, mikrosekundy. Wada: tylko jedno ciało. W grze: orbita odniesienia w metodzie Encke'a, planista,
wszystkie podpisy na mapie (Ap, Pe, okres).

**Strefy wpływu (patched conics, 1.5).** Kilka wzorów Keplera sklejonych na granicach stref. Tak planowano pierwsze misje i tak liczy planista (Lambert, Hohmann).
Dlaczego już nie do lotu: patrz tabela w 1.15 - ten sam zapłon w pełnym modelu mija Rdzę o 8300 km, a przy Popiele orbity są w ogóle niestabilne, czego stożkowe nie pokażą.
Został jako model planisty (szybkie liczenie i optymalizacja), a gotowy zapłon dopracowuje `Planner::refine` w pełnym modelu.

### Całkowanie całego przyspieszenia (metoda Cowella)

Najprostszy pomysł: $\ddot{\vec r} = \sum$ przyciągań, krok po kroku. Różnią się tylko sposobem robienia kroku:

- **Euler jawny** - położenie starą prędkością, prędkość starym przyspieszeniem. Błąd rośnie z każdym obiegiem i orbita się rozkręca (energia rośnie). W tabeli: nawet krok 1 s
  daje setki km. Nadaje się tylko do pokazania, że tak nie wolno.
- **Euler półjawny (symplektyczny)** - najpierw prędkość, potem położenie **nową** prędkością. Ta sama liczba działań, a energia nie ucieka: orbita zostaje orbitą, myli się
  tylko faza (gdzie na niej statek jest). Tak liczy silnik fizyki gry (`PhysicsWorld`, krok 1/60 s) - przy ziemi i w bańce to wystarcza.
- **Verlet / leapfrog ("skok żaby")** - prędkość pół kroku, położenie cały krok, prędkość drugie pół. Drugi rząd dokładności, nadal symplektyczny: standard w symulacjach
  wielu ciał i dynamice molekularnej. U nas: krok 10 s - 12 km po 10 obiegach.
- **RK4 (Runge-Kutta 4. rzędu)** - cztery próbki przyspieszenia na krok. Bardzo dokładny przy małym kroku (testy porównują nim wzór Keplera), ale nie symplektyczny: na
  bardzo długich lotach energia powoli dryfuje.
- **RK45 / Dormand-Prince** - RK4 i RK5 naraz; różnica między nimi mówi, jak duży jest błąd, więc metoda sama dobiera krok (krótki przy planecie, długi w przestrzeni).
  Standard w narzędziach inżynierskich. Nie użyliśmy, bo Encke ze swoim prostym doborem kroku jest dokładniejszy przy tej samej pracy.
- **Bulirsch-Stoer, Gauss-Jackson (metody wielokrokowe)** - bardzo dokładne przy długich, gładkich lotach (efemerydy planet, sondy NASA). Skomplikowane i źle znoszą to, co w grze
  jest codziennością: zapłony, zmiany strefy, przyspieszanie czasu w dowolnej chwili.

Wspólna wada Cowella w tej grze: całkujemy wielki ruch wokół planety, więc krok musi być mały (ułamek obiegu) nawet wtedy, gdy zaburzeń prawie nie ma, a przy x100 000
przyspieszenia czasu to setki tysięcy kroków na klatkę.

### Rozkład na ruch główny i zaburzenie

- **Encke (wybrany).** Ruch główny wzorem, całkujemy tylko odchyłkę. Długie kroki, pełna dokładność `double`, stan zostaje zwykłym położeniem i prędkością.
- **Wisdom-Holman (mieszane zmienne symplektyczne).** Krok "pół kopnięcia zaburzeniem - przelot wzorem Keplera - pół kopnięcia" (tzw. podział Stranga). Symplektyczny jak
  Verlet, a długie kroki jak Encke - standard w badaniu stabilności Układu Słonecznego na miliony lat. Nie wybraliśmy go, bo jest tylko drugiego rzędu: przy bliskim przelocie
  obok księżyca (zaburzenie porównywalne z ruchem głównym) wymaga bardzo krótkich kroków, a Encke z RK4 jest tam dokładniejszy. Gra nie liczy milionów lat, więc symplektyczność
  nie jest potrzebna.
- **Wariacja stałych (równania Lagrange'a / Gaussa).** Zamiast położenia całkujemy powolne zmiany elementów orbity (półosi, mimośrodu...). Piękne do zrozumienia, **dlaczego**
  orbita się zmienia (np. obrót elipsy), ale równania mają osobliwości przy orbicie kołowej i równikowej - a takie są w grze najczęstsze.

### Bliskie przeloty i zderzenia

- **Regularyzacja (Kustaanheimo-Stiefel, przekształcenie Sundmana).** Zmiana zmiennych i "czasu" tak, żeby przelot tuż obok punktu masy nie dawał dzielenia przez zero. W grze
  planety mają powierzchnię, a tor "przez środek planety" kończy się zderzeniem dużo wcześniej - wystarczy zatrzymać liczenie pod powierzchnią (tak robi `planner_refine.cpp`).

### Ruch samych planet

- **Stałe okręgi ("szyny", dawniej).** Przewidywalne okna startowe, zero kosztu, ale niespójne z pełną grawitacją statku (1.15, "Historia").
- **Pełne n ciał - wybrane (1.20).** Planety, księżyce i gwiazda przyciągają się nawzajem; ruch liczony raz na zapas i zapisany jako efemeryda.
- **Pełne n ciał liczone razem ze statkiem** (jeden wspólny układ równań). Najprostsze, ale krok musiałby pasować do najszybszego ruchu
  (Popiół, statek przy ziemi), a każda prognoza i każdy strzał planisty liczyłyby od nowa ruch dziewięciu ciał. Z efemerydą ruch ciał
  liczy się raz, a odczyt to wielomian (ok. 30 ns).
- **Gotowe efemerydy z teorii zaburzeń (VSOP87 itp.)** - szeregi trygonometryczne dopasowane do prawdziwego Układu Słonecznego. Dla
  wymyślonego układu trzeba by je wyprowadzić; całkowanie jest prostsze i dokładne.

### A co z silnikiem?

Zapłon w locie liczy silnik fizyki w bańce (Euler półjawny, 1/60 s), a bańka po kroku przesuwa się po orbicie (Encke). To podział "najpierw siły, potem ruch po orbicie"
(podział Liego, pierwszego rzędu). Symetryczna wersja (pół ruchu - siły - pół ruchu, podział Stranga) byłaby drugiego rzędu, ale przy kroku 1/60 s błąd i tak jest
poniżej milimetra na zapłon - nie było po co komplikować.

## 1.19. Punkt Lagrange'a L1

Między planetą a jej księżycem jest miejsce, w którym statek może "wisieć": obiegać planetę **razem z księżycem**, z tym samym
okresem, więc względem obu ciał stoi w miejscu. To punkt L1 (Joseph-Louis Lagrange, 1772). Misja w menu: **"Misja: punkt L1 (Modra - Perła)"**.

### Gdzie jest

Statek w odległości $x$ od planety, na linii planeta - księżyc ($R$ - odległość księżyca, $\omega$ - prędkość kątowa jego obiegu), żeby
krążyć z prędkością kątową księżyca, potrzebuje przyspieszenia dośrodkowego $\omega^2 x$. Daje mu je różnica przyciągań:
planeta ciągnie ku sobie, księżyc - w drugą stronę:

$$ \frac{\mu_{planety}}{x^2} - \frac{\mu_{księżyca}}{(R - x)^2} + \frac{\mu_{księżyca}}{R^2} = \omega^2 x, \qquad \omega^2 = \frac{\mu_{planety} + \mu_{księżyca}}{R^3} $$

(trzeci wyraz: liczymy względem planety, a księżyc ją też przyciąga - układ planety przyspiesza w jego stronę). $x/R$ zależy tylko od
stosunku mas, więc L1 leży zawsze w tym samym ułamku drogi do księżyca - także gdy orbita księżyca jest lekko eliptyczna (pływ Zorzy):
punkt "oddycha" razem z nią i dalej jest punktem równowagi (zagadnienie eliptyczne trzech ciał).

Bez księżyca statek na tej wysokości krążyłby szybciej niż księżyc (bliżej planety - krótszy okres). Przyciąganie księżyca "osłabia"
planetę dokładnie tyle, żeby okres wyszedł taki sam. Równanie rozwiązuje bisekcja ([`lagrange.cpp`](../sim/lagrange.cpp)):

| | Modra - Perła |
|---|---|
| L1 od Modrej | 950 km (Perła ok. 1100 km, zmienia się o kilka % - pływ Zorzy) |
| L1 od Perły | 150 km (strefa wpływu Perły: 167 km - L1 leży tuż w niej) |
| prędkość L1 (obieg z Perłą) | ok. 520 m/s |
| przybliżenie "sfery Hilla" $R\,(\mu_k / 3\mu_p)^{1/3}$ | 158 km od Perły |

### Dlaczego trzeba się w nim utrzymywać

L1 jest **siodłem**: w poprzek linii ciał siły wracają statek na miejsce, ale **wzdłuż** niej odchylenie rośnie - bliżej Perły przeważa
Perła, bliżej Modrej - Modra. Zmierzone w grze: statek odsunięty o 1 km po 4000 s jest ok. 100 km od punktu (odchylenie rośnie ok.
$e$ razy na 870 s). Postawiony dokładnie w L1 też powoli odpływa (ok. 50 m w 2000 s): pełna grawitacja gry
([1.15](#115-pełna-grawitacja-metoda-enckea)) dokłada pływ gwiazdy, który przesuwa punkt równowagi.

Dlatego prawdziwe sondy w punktach L (np. obserwatoria słońca w L1 Ziemia - Słońce) co kilka tygodni robią małe korekty. W grze:
co 10 minut zapłon, po którym statek wraca do punktu za kwadrans - po pierwszych korektach ok. 1 m/s na raz.

### Jak tam dolecieć

1. **Hohmann do wysokości L1** z niskiej orbity Modrej - ale w takiej chwili, żeby w apocentrum (pół obiegu później, po ok. 40 min)
   L1 był dokładnie tam ([`Planner::toLagrange`](../sim/planner_lagrange.cpp) szuka tej chwili jak okna startowego). Zapłon ok. 330 m/s.
2. Pod koniec przelotu przyciąga już Perła (ok. 0,07 m/s² przy L1), więc zapłon jest dopracowany w pełnym modelu: metoda Newtona
   dobiera prograde i radialną tak, żeby w chwili przylotu statek był w L1 (`aimAtL1`; składowa normalna przy przelocie o pół obiegu
   zmienia tylko płaszczyznę, nie punkt - stąd dwie niewiadome).
3. **Wyrównanie prędkości** na miejscu: w apocentrum statek ma ok. 410 m/s, a L1 - ok. 520 m/s; drugi zapłon ok. 110-130 m/s.
4. **Utrzymanie** (`holdL1`): zapłon, po którym statek wróci do L1 za 15 minut - na krótkim łuku metoda Newtona zbiega w 2-3 krokach.

Cała misja autopilotem: ok. 465 m/s (test `lagrangeTests`; plan: 456 m/s).

## 1.20. Ruch planet w pełnej grawitacji: efemeryda

Planety, księżyce i gwiazda przyciągają się nawzajem - każde ciało każde. Tak, jak naprawdę: to te same siły, które czuje statek (1.15),
więc lot w strefie dowolnego ciała jest ruchem w jednym, wspólnym świecie.

### Jak liczymy

1. **Warunki początkowe** (chwila 0): każde ciało na orbicie kołowej wokół swojego ciała nadrzędnego (`orbitRadius`, `phase0`). Planeta z
   księżycem: na okręgu jest ich **wspólny środek masy** (Modra stoi 9 km od niego, po drugiej stronie niż Perła). Prędkość obiegu z masą
   obu ciał: $v = \sqrt{(\mu_p + \mu_k)/R}$. Całość przesunięta tak, żeby środek masy całego układu stał w miejscu - gwiazda też się
   porusza (Grom ciągnie ją po okręgu o promieniu ok. 2000 km, Modra - o 100 km).
2. **Całkowanie**: wszystkie ciała naraz, RK4 ze stałym krokiem 20 s (tyle potrzebuje najszybszy - Popiół obiega Żar w 1,6 h).
3. **Zapis** co kilka kroków: położenie, prędkość i przyspieszenie ciała względem ciała nadrzędnego. Między próbkami **wielomian Hermite'a
   5. stopnia** - zgadza się z położeniem, prędkością i przyspieszeniem na obu końcach odcinka, błąd rośnie jak szósta potęga długości odcinka.
   Odcinek dobrany tak, żeby najszybsze ciało krążące wokół tego samego rodzica przebyło na nim najwyżej 0,25 rad orbity. Dlaczego najszybsze
   z rodzeństwa: gwiazdę ciągną wszystkie planety, więc względem niej nawet powolny Szron "drga" z okresem Iskry (5,7 h) i Modrej (35 h).
   Rzadkie próbki (co 23 h, jak wynikałoby z samego Szronu) dawały 40% błędu przyspieszenia.
4. **Na żądanie**, kawałkami po 22,8 h gry: pierwsze zapytanie o daleką chwilę liczy wszystkie kawałki po drodze (ok. 1 ms na kawałek,
   46 dni - 200 ms). Gra liczy je więc z wyprzedzeniem w tle (**prefetch**: 60 dni przed bieżącą chwilą), a blokada obejmuje jeden kawałek
   naraz - wątek, który potrzebuje dalszego kawałka, i wątek tła liczą na zmianę. Kawałki są wspólne dla wszystkich kopii `SolarSystem`
   (szybki zapis gry, planowanie w tle) i bezpieczne dla wątków: gotowe czyta się bez blokady.
5. **Pamięć**: ok. 110 kB na kawałek, czyli ok. 40 MB na rok gry. Policzonych kawałków nie zwalniamy (odczyt bez blokady wymaga, żeby
   kawałek nigdy nie znikał); twardy limit to ok. 21 lat gry (ok. 900 MB) - dalej ciała stają w miejscu.
6. **Odczyt w kroku Encke'a**: wyraz pośredni potrzebuje położeń wszystkich ciał. `SolarSystem::absoluteStates` odczytuje każde ciało
   raz (rodzic ma mniejszy numer niż dziecko, więc wystarczy jedna pętla), a pamięć podręczna wątku (`bodyStates` w `gravity.cpp`, 4
   ostatnie chwile) usuwa powtórki - `enckeStepSize` i początek kroku to ta sama chwila, a koniec kroku to początek następnego.
   `refine` przyspieszył z ok. 300 do ok. 190 ms. W `bestAssist` (ok. 4 s Iskra, 8 s Szron, w tle) większość czasu to projekt przelotu na
   stożkowych (siatka 76 800 projektów - teraz na kilku wątkach - i przeszukiwanie przez strefy wpływu) oraz kilka wariantów korekty
   w ocenie kosztu w pełnym modelu.

Zmierzone (test `systemTests`): przyspieszenie z tablicy zgadza się z sumą przyciągań wszystkich ciał co do 1·10⁻⁵, prędkość z pochodną
położenia co do 10⁻⁷ m/s, odczyt stanu ciała - ok. 30 ns.

### Co się zmieniło w układzie

Pierwsza próba z dawnym układem pokazała, że **nie był stabilny**:
- **księżyce** krążyły za daleko od planet: Perła 1600 km od Modrej i Popiół 500 km od Żaru to ok. 0,43 sfery Hilla planety (obszaru, w
  którym planeta, a nie gwiazda, utrzymuje księżyc). Księżyce krążące w tę samą stronę co planeta są stabilne mniej więcej do 1/3-1/2
  sfery Hilla - Popiół wyleciał z orbity po 10 h, Perła po 22 h. Teraz: Perła 1100 km, Popiół 350 km (0,3 sfery Hilla; Popiół
  dwa razy cięższy, żeby jego strefa wpływu została prawie ta sama - 71 zamiast 77 km),
- **Grom** (1,25% masy Zorzy - ciężki jak 13 Jowiszy) 110 mln m od gwiazdy rozbujał orbitę Rdzy: po 46 dniach jej odległość od Zorzy
  zmieniała się o 35%. Teraz Grom krąży 160 mln m od Zorzy.

Po zmianach całkowanie przez 460 dni nie pokazało ucieczek ani narastania. Orbity nie są już okręgami: przyciąganie ciężkiej Modrej (0,25%
masy Zorzy) rozciąga orbity Żaru i Rdzy w elipsy - odległość od gwiazdy zmienia się o ok. ±4% (Żar) i ±5-6% (Rdza); obie planety leżą blisko
rezonansu 2:1 z Modrą. Pływ Zorzy wydłuża orbity księżyców o ±4%.

### Skutki dla gry

- **Planista** liczy dalej na stożkowych z prawdziwymi położeniami ciał, a orbity początkowe (`orbitRadius`, `angularSpeed`) służą tylko
  przybliżeniom (Hohmann, okna). Plan dopracowuje pełny model. Przelot styczny do orbity Iskry jest bardzo czuły: plan ze stożkowych
  dolatuje w pełnym modelu ok. 40 min wcześniej i mija Iskrę o 6600 km - koryguje to dopiero korekta w locie (ok. 150 m/s).
- **Stożkowa ocena kosztu** bywała zła w obie strony, więc ocena asysty bierze najtańszą z kilku dróg (1.15).
- **Mapa** rysuje ślad ciała z jego prawdziwych położeń z ostatniego obiegu, nie okrąg.
- **Wejście na orbitę**: przy granicy strefy orbita chwilowa kłamie (przy Modrej perycentrum 47 km wyglądało jak -40 km - pływ Zorzy i
  przyciąganie bliższej teraz Perły), więc autopilot pyta o perycentrum prognozę w pełnym modelu i decyduje dopiero bliżej planety.
- Koszty przelotów zależą też od tego, gdzie na swojej elipsie jest cel.

*Kod:* [`ephemeris.h/.cpp`](../sim/ephemeris.cpp), [`SolarSystem`](../sim/bodies.cpp), testy `systemTests` i `gravityTests` w
[`space_tests.cpp`](../../../tests/space_tests.cpp).

