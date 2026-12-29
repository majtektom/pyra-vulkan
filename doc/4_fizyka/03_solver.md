# Solver kontaktów: podkroki, wyspy, wątki i SIMD

Pliki: `engine/physics/physics_world.*`, `contact_solver_wide.cpp`, `contact_solver_wide_kernel.inl`, `core/cpu_features.h`.

## W skrócie

Solver dobiera impulsy tak, by żadne dwa ciała nie wchodziły w siebie. Zaczynamy od prostej pętli „popraw po kolei każdy kontakt”, a reszta rozdziału pokazuje, jak uczynić ją stabilną (podkroki, ciepły start) i szybką
(wyspy, kolorowanie, SIMD) **bez zmiany wyniku**. Podstawy wzorów są w [lekcji o ciałach sztywnych](01_lekcja_ciala_sztywne.md).

## Jeden krok świata

Silnik ma własną fizykę (`engine/physics`, osobna biblioteka `engine3d_physics` - zależy
tylko od `core/math.h`, więc testy i symulacje gier działają bez okna). Kształty: kula,
kapsuła (odcinek "obleczony" kulą - typowa postać) i pudło obracające się z ciałem (OBB);
teren to funkcja wysokości. Ciała są **statyczne** (ściany), **kinematyczne** (porusza je
gra, mają nieskończoną masę - np. postać, która pcha skrzynie) albo **dynamiczne**.

Jeden krok ma stałą długość 1/60 s (`step(dt)` zbiera czas i robi tyle kroków, ile trzeba) -
wynik nie zależy od FPS. Krok dzieli się na `substeps = 4` podkroki (h = 1/240 s), w każdym
`solverIterations = 3` iteracje. Kolejno, w każdym podkroku:

1. **Prędkości**: grawitacja i siły, tłumienie `v *= 1 / (1 + c*h)`; wypór wody.
2. **Faza szeroka**: trwała lista par z dynamicznego drzewa AABB (`aabb_tree.h`, niżej). Dalej idą
   tylko pary z ciałem "aktywnym" (w ruchu albo wyzwalacz) - para dwóch ciał, które się nie ruszają, nic nie zmienia.
3. **Faza wąska** (`collision.cpp`) daje *manifold*: normalną od A do B i do 4 punktów
   z głębokością przenikania. Kula/kapsuła - najbliższe punkty odcinków, potem test dwóch
   kul. Pudło-kula - punkt pudła najbliższy środkowi kuli (zaciśnięcie w układzie pudła).
   Pudło-pudło - **SAT**: dwa pudła są rozdzielone, jeśli istnieje oś, na której ich
   rzuty się nie nakładają; wystarczy sprawdzić 15 osi (3 ściany A, 3 ściany B, 9
   iloczynów krawędzi). Oś najmniejszego nałożenia to normalna kontaktu, a punkty to
   punkty z obcinania ścian (niżej). Kontakty są **spekulacyjne**: kształty powiększone o
   `speculativeDistance` (2 cm) dają punkty już przed dotknięciem, z ujemną głębokością (= odstęp).
4. **Solver** (*Sequential Impulses*): dla każdego punktu liczymy masę efektywną
   `1 / (1/mA + 1/mB + udział obrotu)` - ile impulsu zmienia prędkość względną o 1. W każdej
   iteracji: najpierw tarcie wszystkich punktów kontaktu (impuls ograniczony stożkiem Coulomba
   `|t| <= mu * n`), potem impulsy normalne, które zatrzymują zbliżanie się (z odbiciem `-e * vn`
   dla szybkich zderzeń). Punkt spekulacyjny pozwala na zbliżenie o odstęp w jednym kroku
   (`vn >= -odstęp / h`) i ani milimetra dalej.
   Impulsy są **sumowane** w punkcie i obcinane jako suma (`max(suma + delta, 0)`),
   nie każdy osobno - dlatego stos skrzyń zbiega do spoczynku zamiast drgać.
5. **Pozycje**: `x += v*h`, obrót przez kwaternion `q += 0,5 * h * (w,0) * q` i
   normalizację. Impulsy usuwają prędkość zbliżania, ale nie przenikanie, które już jest -
   ciała rozsuwamy o część głębokości ponad tolerancję (`penetrationSlop`) w proporcji do
   odwrotności mas.
6. **Usypianie**: ciało wolniejsze od progu przez 0,5 s zasypia (nie liczy się wcale).
   Budzi je impuls albo ruchomy sąsiad, którego AABB je dotyka.

## Stabilność

**Podkroki zamiast wielu iteracji.** Wieża 8 skrzyń przy jednym kroku 1/60 s i 10 iteracjach chwiała się i po
kilku sekundach przewracała sama z siebie: Gauss-Seidel zbiega na łańcuchu N ciał wolno, impuls przy ziemi
"dochodził" przez kilka klatek do ciężaru stosu, a po drodze przestrzeliwał (2x ciężar) i stos podskakiwał. Cztery
podkroki po 3 iteracje (12 przejść zamiast 10) - to samo co Box2D v3 i PhysX TGS: krótszy krok = mniejsze błędy na
krok, a ciepły start przenosi impulsy między podkrokami. Ta sama wieża stoi i zasypia w 4 s. Do tego dwie zmiany,
które usunęły skręcanie stosu: (1) tarcie przed impulsami normalnymi - liczone zaraz po normalnym impulsie
pierwszego narożnika "goniło" obrót, który ten impuls nadał, zanim pchnęły pozostałe narożniki; (2) punkty na zmianę
od przodu i od tyłu w kolejnych iteracjach, żeby żaden narożnik nie był zawsze pierwszy. Kontakty spekulacyjne
usuwają trzecią przyczynę: skrzynie postawione dokładnie na sobie (odstęp 0) nie miały kontaktu, przez klatkę
spadały, uderzały i odbijały - liczba punktów w stosie skakała z klatki na klatkę (23-32 zamiast 32).
Koszt: wykrywanie kontaktów 4 razy na krok (411 ciał: 0,04 -> 0,1 ms). Podkroki pomagają też CCD - kula 45 m/s
pokonuje w podkroku 19 cm, więc nie przelatuje już przez ściankę 10 cm nawet bez CCD.

**Ciepły start.** Skrzynia leżąca na ziemi potrzebuje co krok niemal tego samego impulsu. Kontakty z poprzedniego
kroku pamiętamy po parze ciał (mniejszy numer zawsze jako A - inaczej niestabilne sortowanie zamieniało pary) i po
położeniu punktu w układzie ciała A; dopasowany punkt zaczyna od zeszłego impulsu (`warmStartFactor = 1`), a
iteracje tylko go poprawiają. Pomiar: stos 5 skrzyń przy 4 iteracjach - bez ciepłego startu wali się, z nim stoi.

## Mniej liczenia

**Wyspy.** Ciała dynamiczne połączone kontaktami albo przegubami tworzą wyspę (union-find: każde ciało wskazuje
rodzica, połączenie = podpięcie korzenia pod korzeń). Teren i ciała statyczne nie łączą wysp. Wyspa zasypia, gdy
wszystkie jej ciała od `sleepDelay` prawie się nie ruszają, a ruchome ciało dotykające śpiącego budzi je
(skrzynia kopnięta spod stosu nie zostawia pozostałych w powietrzu).

**Tensor bezwładności w świecie (raz na zmianę orientacji).** Każde "I^-1 razy wektor" (masa efektywna punktu
styku, impuls w każdej iteracji solvera) wymagało obrotu wektora do układu ciała, mnożenia przez lokalne I^-1 i obrotu
z powrotem - dwa obroty kwaternionem. Teraz ciało trzyma `invInertiaWorld = R * diag(I^-1) * R^T` (`Matrix3`, core/math.h),
liczone po każdej zmianie orientacji lub masy (`refreshInertia`), i mnożenie kosztuje 9 mnożeń. Tak robią Box2D, Bullet
i Jolt. Przygotowanie kontaktów działa w dwóch częściach: liczenie (ramiona, masy efektywne, dopasowanie ciepłego startu)
równolegle, bo nie zmienia ciał, a nakładanie impulsów startowych i zdarzenia zderzeń - na jednym wątku.
Pomiar (ściana 600 skrzyń, krok fizyki): 27,8 -> 15,8 ms na jednym wątku, 12,4 -> 4,5 ms na wątkach;
12_physics `PHYS_STRESS=1500` z 7 kl./s (fizyka nie nadążała - 8 kroków na klatkę) do limitu 75 kl./s.

**Przygotowanie kontaktów bez mapy.** Ciepły start potrzebuje kontaktów tej samej pary z poprzedniego kroku. Dawniej
co podkrok budowaliśmy `unordered_map` (klucz pary -> pozycja), a każdy kontakt robił w niej wyszukanie - skok po
pamięci na kontakt. Teraz lista kontaktów jest zawsze posortowana kluczem `(a << 32) | b`: pary z fazy szerokiej są
posortowane, a kontakty z terenem (`b = kTerrainBody`, największy klucz dla danego `a`) `detectContacts` wplata za
ostatnią parą ciała. Dwie posortowane listy (z tego i z poprzedniego kroku) łączy jedno wspólne przejście, jak przy
scalaniu - kilkanaście mikrosekund na kilka tysięcy kontaktów. Do tego kierunki tarcia (`tangentBasis`, z
pierwiastkiem) liczone raz na kontakt, a masa efektywna wzorem `k = 1/m_A + 1/m_B + (r_A x d) . I_A^-1 (r_A x d) + ...`
- z tożsamości `d . (X x r) = X . (r x d)` to samo co dawny `d . ((I^-1 (r x d)) x r)`, o iloczyn wektorowy krótsze.
Ściana 600 skrzyń: przygotowanie 2,58 -> 1,91 ms na jednym wątku.

## Wątki

**Solver na wątkach: wyspy albo kolorowanie.** Sequential Impulses zmienia prędkości obu ciał pary od razu, a
następny kontakt czyta już nowe - dwa kontakty ze wspólnym ciałem dynamicznym nie mogą liczyć się naraz (wyścig).
Bezpieczne podziały pracy (`PhysicsWorld::parallelSolver`):
- `Islands` - niezależne wyspy na różnych wątkach. Nic nie daje, gdy wszystko tworzy jedną wyspę (stos, ściana, tłum).
- `Coloring` - zachłanne kolorowanie grafu kontaktów: kontakt dostaje pierwszy kolor, w którym żadne z jego ciał
  dynamicznych nie ma jeszcze kontaktu (statyczne, kinematyczne i teren nie blokują - solver ich nie zmienia).
  Kolory idą po kolei, kontakty jednego koloru równolegle. Zbieżność jak w zwykłym Sequential Impulses, wynik
  nie zależy od liczby wątków (test `coloredSolver`). Split impulse zostaje jednowątkowy (jest tani).
- `Auto` (domyślnie) - kolorowanie, gdy największa wyspa ma ponad połowę kontaktów.
Pomiar (12_physics, `PHYS_STRESS=600` - ściana 600 skrzyń): solver kontaktów 13,7 ms na jednym wątku, 6,0 ms z
wyspami, 2,3 ms z kolorowaniem; cały krok fizyki 29,9 / 10,1 / 6,7 ms.

## SIMD

**Solver SIMD: kilka kontaktów naraz (`contact_solver_wide.cpp`).** Rejestr SSE mieści 4 liczby float (AVX2 - 8, o tym niżej). Zamiast wektora
(x, y, z, pusta) trzymamy w nim tę samą wielkość z 4 różnych kontaktów - np. `normalna.x` kontaktów 0..3 (układ SoA,
struktura tablic; Box2D v3 robi tak samo). Kontakty jednego koloru nie dzielą ciał dynamicznych, więc 4 z nich liczą
się naraz bez konfliktów: prędkości ciał paczki są pobierane raz (gather), wszystkie punkty liczone instrukcjami SSE,
a wyniki zapisywane tylko ciałom dynamicznym (scatter) - statycznych i kinematycznych nikt nie zapisuje, więc wątki się
o nie nie ścigają. Kontakt z mniej niż 4 punktami i niepełna paczka mają w pustych miejscach zerowe masy efektywne:
impuls = prędkość * 0, więc nie trzeba osobnych warunków. Działania idą w tej samej kolejności co w zwykłym solverze -
wynik jest bit w bit ten sam (test `wideSolver`). Ściana 600 skrzyń: solver 7,2 -> 1,8 ms na jednym wątku.

**Wybór instrukcji w czasie działania: AVX2 albo SSE (`core/cpu_features.h`).** Program kompilujemy dla wspólnego
minimum x86-64 (SSE2), żeby działał na każdym komputerze. Nowsze procesory mają AVX2 - rejestr na 8 liczb float.
Paczka solvera ma 8 torów; obliczenia są napisane raz (`contact_solver_wide_kernel.inl`, typ rejestru `F` i liczba
torów `kLanes` podane z zewnątrz) i włączone dwa razy: w przestrzeni nazw `sse` (`__m128`, paczka liczona dwiema
połówkami) i w `avx2` (`__m256`), otoczonej `#pragma GCC push_options` / `#pragma GCC target("avx2")`. Tylko funkcje
między tymi liniami mogą zawierać instrukcje AVX2 - osobny plik .cpp z flagą `-mavx2` byłby groźny, bo wspólne funkcje
inline (np. z `math.h`) skompilowane z AVX2 mogłyby zastąpić przy linkowaniu zwykłe wersje i wywrócić program na
starym procesorze. `cpuFeatures()` pyta procesor raz (`__builtin_cpu_supports` - sprawdza też, czy system zapisuje
szerokie rejestry), `PhysicsWorld::wideLanes()` wybiera wariant (`simdLanes = 4` albo `ENGINE_SIMD=sse` - zawsze SSE).
FMA (mnożenie z dodawaniem w jednej instrukcji, jedno zaokrąglenie zamiast dwóch) celowo wyłączone - wynik AVX2, SSE
i zwykłego solvera jest bit w bit ten sam (test `wideSolver` porównuje wszystkie trzy), więc gra zachowuje się tak samo
na każdym komputerze. Ściana 600 skrzyń, jeden wątek: solver 1,89 -> 1,21 ms (krok 7,6 -> 6,95 ms); stos 1500 ciał:
solver 2,09 -> 1,57 ms. Mniej niż 2x, bo część czasu to pobieranie i zapis ciał (gather/scatter) po jednym torze.

**Wiersze ciał dla solvera SIMD (`wideBodies_`).** Paczka potrzebuje od każdego ciała 16 liczb: prędkość liniową
i kątową, 1/masę i tensor I^-1. W `RigidBody` leżą one między innymi polami (kształt, położenie, flagi), więc dawniej
każdy tor czytał je pojedynczo i układał na stosie. Teraz `buildWideBatches` kopiuje je raz na podkrok do tablicy
wierszy po 16 floatów (64 B, wyrównane - jedna linia pamięci podręcznej). Paczka wczytuje wiersz dwoma (AVX2) albo
czterema (SSE) odczytami rejestru i transponuje: z 8 wierszy "ciało = 16 liczb" robi 16 rejestrów "liczba k z 8 ciał"
(`transpose8`: przeplot par, przeplot czwórek, zamiana połówek 128-bit; SSE: `_MM_TRANSPOSE4_PS`). Zapis to transpozycja
odwrotna i zapis pierwszych 8 liczb wiersza, tylko ciałom dynamicznym. Przeguby i kontakty bez koloru liczą dalej na
`bodies_`, więc prędkości wracają tam po każdej iteracji (`storeWideVelocities`) i są wczytywane od nowa, gdy świat ma
przeguby (`loadWideVelocities`). Solver ściany: 1,33 -> 0,97 ms; AVX2 jest teraz 1,8x szybszy od SSE.

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| impulsy sekwencyjne | dokładny układ równań (LCP) | prosta pętla, którą można przerwać w dowolnej chwili; dokładny solver kosztuje sześcian liczby kontaktów |
| podkroki | więcej iteracji | pomiar: 4 x 3 stoi, 1 x 10 się przewraca |
| kolorowanie grafu | blokady na ciałach | wynik nie zależy od liczby wątków, więc błąd da się powtórzyć |
| ten sam wynik bit w bit w SSE i AVX2 | FMA i inna kolejność działań | gra zachowuje się tak samo na każdym komputerze, a test może porównać warianty wprost |
| wybór instrukcji w czasie działania | osobne wersje programu | jedna paczka działa wszędzie |

## Zobacz sam

1. `PHYS_STRESS=600` i po kolei `PHYS_SOLVER=islands`, `PHYS_SIMD=0`, `ENGINE_SIMD=sse`, `PHYS_SINGLE_THREAD=1`. Który przełącznik kosztuje najwięcej?
2. Ustaw `warmStarting = false` i 1 podkrok. Jak wysoka wieża jeszcze stoi?
3. `PHYS_DEBUG=3` koloruje wyspy. Połóż deskę między dwoma stosami - co się stanie z kolorami?

---

← [Wykrywanie kolizji: od drzewa AABB do punktów kontaktu](02_wykrywanie_kolizji.md) · [Spis treści](../README.md) · [Przeguby, ragdoll, pojazdy, postać i woda](04_przeguby_pojazdy_postac.md) →
