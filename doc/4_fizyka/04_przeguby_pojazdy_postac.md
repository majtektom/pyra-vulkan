# Przeguby, ragdoll, pojazdy, postać i woda

Pliki: `engine/physics/physics_world.*` (`createJoint`), `ragdoll.*`, `vehicle.*`, `character_controller.*`, `object/gltf/gltf_ragdoll.*`.

## W skrócie

Kontakt mówi solverowi „nie zbliżajcie się”. Przegub to ten sam mechanizm z innym zdaniem: „te dwa punkty mają być razem” albo „obracajcie się tylko wokół tej osi”. Pojazd i postać gracza celowo **nie** są zwykłymi bryłami, bo gra
potrzebuje sterowności, a nie dokładności.

## Przeguby

**Przeguby i ragdoll.** Przegub kulowy wiąże punkt ciała A z punktem ciała B. Warunek "prędkości
obu punktów są równe" to trzy równania naraz, więc zamiast liczby masy efektywnej jest macierz 3x3
`K = (1/mA + 1/mB) I - [rA]x IA^-1 [rA]x - [rB]x IB^-1 [rB]x`. Solver odwraca ją raz na krok i w każdej
iteracji daje impuls `P = K^-1 * -(v_wzgl + beta/h * rozjechanie)`. Stożek wychylenia: gdy osie
zapamiętane w obu ciałach rozeszły się ponad limit, dochodzi ograniczenie kątowe wokół `n = a x b`,
które pozwala tylko wracać. Opór stawu to tarcie obrotu względnego, bez niego lalka wiotczeje jak lina.
Ciała połączone przegubem budzą się i zasypiają razem.

**Inne przeguby (`JointType`).** Każde dodatkowe ograniczenie to "wiersz": jeden kierunek (Jakobian - jak prędkości
ciał wpływają na jedną liczbę, np. prędkość kątową wokół osi), granice impulsu `[lower, upper]` i miękkość. Solver
każdy wiersz rozwiązuje jak punkt kontaktu w 1D. *Zawias* (`Hinge`, drzwi, koło) = punkt kulowy + 2 wiersze kątowe
blokujące obrót poza osią; *limit kąta* to wiersz z jednostronną granicą (dopuszcza ruch od limitu, "spekulacyjnie"
pozwala dojść do limitu w jednym kroku), *silnik* - wiersz z celem prędkości i granicą `maxMotorForce * h`.
*Suwak* (`Slider`, winda, tłok) = 3 wiersze kątowe (bez obrotu) + 2 liniowe (ruch tylko wzdłuż osi) + limit i silnik.
*Odległość* (`Distance`): pręt (stała długość), lina (`rope` - tylko nie dłużej) albo sprężyna (`frequencyHz`,
`dampingRatio` - miękki wiersz: współczynniki z równania oscylatora, jak w Box2D). Ciała połączone przegubem nie
zderzają się ze sobą (drzwi i futryna, kabina i szyb). Przeciążony przegub można zerwać: `breakForce` /
`breakTorque` (0 = nigdy), reakcja liczona z impulsów solvera w podkroku / h; zdarzenia w `jointBreakEvents`,
a przegub znika przed korektą pozycji (lina urywa się pod ciężarem, zawias od zbyt mocnego silnika).

## Ragdoll ze szkieletu

Ragdoll (`physics/ragdoll.h`) to 11 kapsuł (miednica, tułów, głowa, ramiona, przedramiona, uda, łydki)
z przegubami w stawach. Szablon liczy `object/gltf/gltf_ragdoll.h` ze szkieletu Mixamo. Z powrotem:
każda sterowana kość dostaje obrót `ciało * offset`, gdzie `offset = ciało^-1 * kość` jest zapamiętany
w pozie spoczynkowej. Poza lokalna to `obrót_rodzica^-1 * obrót_świata`. Przez 0,2 s poza z fizyki
miesza się z ostatnią klatką animacji (`blendPoses`), więc postać nie przeskakuje do pozy spoczynkowej.

## Kontroler postaci

**Kontroler postaci (`character_controller.h`)** - "zderz się i ślizgaj": wypchnięcie z przeszkód (`penetrations`),
ruch poziomy rzutem kapsuły - przy trafieniu dojście do przeszkody i rzut pozostałego ruchu na jej płaszczyznę
(ściana: normalna spłaszczona do poziomu), próba wejścia na stopień (podnieś - przesuń - opuść, wygrywa wersja, która
zaszła dalej), ruch pionowy i dociągnięcie do ziemi. Powierzchnia stromsza niż `maxSlopeDegrees` jest ścianą.
Tryb `wallsOnly` (RPG: wysokość postaci to teren) - tylko ślizg poziomy po przeszkodach.

## Pojazd

**Pojazd na promieniach (`vehicle.h`).** Koła nie są ciałami - każde to promień z punktu mocowania zawieszenia w dół
(wzdłuż osi nadwozia). Ugięcie sprężyny `x = długość + promień - odległość trafienia`, siła `F = k*x + c*v_ściskania`
(tylko pchanie, z limitem) przyłożona w punkcie styku - nadwozie samo się pochyla przy hamowaniu i w zakrętach.
Opona: prędkość nadwozia w punkcie styku rozkładamy na kierunek koła (obrócony o kąt skrętu, rzutowany na
płaszczyznę podłoża) i bok. Siła boczna `-v_bok * m_koła / dt` (połowa - bez przeregulowania) gasi poślizg w bok,
wzdłużna to napęd (dzielony między koła napędzane) i hamulec (nie mocniej niż do zatrzymania). Obie razem obcina
koło tarcia `|F| <= mu * F_zawieszenia` - koło mocniej dociśnięte trzyma lepiej, za ostry skręt przy dużej prędkości
= poślizg. Siłę boczną przykładamy wyżej niż punkt styku (`rollInfluence`), bo przyłożona przy ziemi przewraca auto w
każdym zakręcie - tak robią prawie wszystkie gry. Siły są stałe przez cały krok 1/60 s (wszystkie podkroki):
sztywność 40 000 N/m przy masie 300 kg na koło to częstotliwość ~1,8 Hz, krok jest dla niej wystarczająco krótki.

## Wyzwalacze i woda

**Wyzwalacze i woda.** Wyzwalacz (`BodyDesc::isTrigger`) nie odpycha, tylko zgłasza wejście i wyjście ciał
(`triggerEvents`): lista par "wyzwalacz - ciało w środku" z tego kroku jest posortowana i porównywana z poprzednią -
nowe pary to wejścia, zniknięte - wyjścia. Woda (`addWater`: poziom, prostopadłościan, gęstość, opór, prąd):
dla kuli i pudła część zanurzona jest liczona **analitycznie** (czasza kuli; pudło obcinane płaszczyzną wody,
objętość i środek z twierdzenia o dywergencji), dla pozostałych kształtów na siatce 5x5x5 próbek. Wypór
`gęstość * V_zanurzone * g` jest przyłożony w środku zanurzonej części (dlatego deska się prostuje, a sześcian
gęstości 0,5 pływa krawędzią do góry - tak jak w rzeczywistości), opór liniowy i kątowy proporcjonalny do
zanurzenia, prąd pcha ciało z prędkością wody.

## Duże światy

**Duże światy i siły zewnętrzne.**
- `shiftOrigin(offset, velocityOffset)` - floating origin: float ma ok. 7 cyfr, więc przy współrzędnych 40 000 km
  krok to metry. Gra trzyma prawdziwy początek w double i przenosi go do gracza; silnik przesuwa ciała, drzewo AABB,
  wodę i pamięć kontaktów, a z prędkością - zmienia układ odniesienia na poruszający się (13_space: bańka na orbicie).
- `setGravityField(funkcja)` - przyspieszenie zależne od miejsca zamiast stałego wektora: planeta, pływy (13_space:
  różnica grawitacji między odłamkiem a statkiem), studnia grawitacyjna.
- `applyDrag` / `applyDragAt` - opór powietrza `F = -1/2 rho |v| v Cd*A` względem wiatru, ograniczony tak, żeby
  w jednym kroku nie odwrócił prędkości; z punktem zaczepienia daje też moment (spadochron).

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| koła jako promienie | koła jako walce na zawiasach | walce podskakują na krawędziach trójkątów i wymagają małych kroków; promień daje jedną, dobrze zachowującą się siłę |
| postać kinematyczna | kapsuła sterowana siłami | gracz oczekuje natychmiastowego zatrzymania i wchodzenia na stopnie, a nie ślizgania i przewracania |
| 11 kapsuł ragdolla | każda kość osobno | palce i kręgi nic nie wnoszą do upadku, a wydłużają łańcuch, na którym solver zbiega wolno |
| wypór z objętości zanurzonej | pływaki w kilku punktach | deska sama się prostuje, bez ręcznego rozstawiania punktów |
| przesuwanie początku świata | cała fizyka w `double` | `float` mieści dwa razy więcej liczb w rejestrze SIMD, a z dala od gracza dokładność nie jest potrzebna |

## Zobacz sam

`./bin/12_physics_example` ma osobną strefę dla każdego z tych tematów. Zmień `rollInfluence` pojazdu na 1 i skręć przy pełnej prędkości, a potem zerwij linę, ustawiając małe `breakForce`.

---

← [Solver kontaktów: podkroki, wyspy, wątki i SIMD](03_solver.md) · [Spis treści](../README.md) · [Liny i tkaniny: XPBD](05_liny_i_tkaniny.md) →
