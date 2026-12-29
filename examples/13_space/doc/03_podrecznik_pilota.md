# 3. Podręcznik pilota

Każdy etap: **co robimy**, **co naciskamy**, **dlaczego**. Liczby pochodzą z lotu prowadzonego samymi wejściami gracza, bez autopilota.

## 3.1. Przyrządy i klawisze

| Klawisz | Działanie |
|---|---|
| `Spacja` | na wyrzutni: zapłon. **W locie: odrzucenie stopnia** |
| `Z` / `X` | pełny ciąg / silnik stop |
| `Shift` / `Ctrl` | ciąg więcej / mniej |
| `W` `S` / `A` `D` / `Q` `E` | pochylenie / odchylenie / obrót wokół osi |
| `1` / `2` | dziób: prograd / retrogr. |
| `3` / `4` | dziób: normalna / antynormalna |
| `5` / `6` | dziób: od planety / do planety |
| `7` / `8` / `9` | dziób: na manewr / na cel / pionowo |
| `T` | SAS: utrzymuj / wyłącz |
| `.` / `,` | czas szybciej / wolniej |
| `M` | mapa i planowanie manewrów |
| mysz (przeciąganie) / strzałki | obrót kamery lub mapy; kółko / `PageUp`, `PageDown` - odległość |
| `Tab` / `O` | zmiana celu / zaplanuj przelot do celu |
| `G` / `P` | nogi / spadochron (tylko lądownik) |
| `F5` / `F9` | szybki zapis / wczytanie - **używaj przed każdym trudnym etapem**. `F5` zapisuje też na dysk: po ponownym uruchomieniu gry `F9` w locie albo "Wczytaj zapisany lot" w menu |
| `N` / `L` / `K` / `J` | autopilot: manewr / start / lądowanie / cała misja |
| "Nachylenie" + "Zmień i" na mapie | orbita nachylona / biegunowa (3.14); `L` startuje z tym nachyleniem |
| `U` / `V` / `B` / `0` / `Y` | rozłączenie / tryb cumowania / prędkość względem stopnia / oś złącza / autopilot cumowania (3.13) |
| żółte kółko / strzałka "Baza" | lądowisko na powierzchni; wskaźnik hamowania mówi, ile przed / za bazą się zatrzymasz (3.15) |

### Pad

| Pad | Działanie |
|---|---|
| lewa gałka | pochylenie (w przód - dziób w dół, jak `W`) i odchylenie; mały wychył obraca wolniej |
| `LB` / `RB` | obrót wokół osi |
| `RT` / `LT` | ciąg więcej / mniej |
| `A` / `B` | zapłon i **odrzucenie stopnia** / silnik stop |
| `X` | SAS: utrzymuj / wyłącz |
| krzyżak prawo / lewo | dziób: prograd / retrogr. |
| krzyżak góra / dół | czas szybciej / wolniej |
| prawa gałka, `View` + `RB` / `LB` | obrót kamery i mapy, odległość |
| wciśnięta lewa / prawa gałka | nogi / kamera przypięta do statku |
| `Y` | mapa: lewa gałka - kursor, `A` - klik, `RT` / `LT` - przybliżenie, `B` - zamknij |
| `View` + `X` / `Y` / `A` | zaplanuj przelot / wykonaj manewry / cała misja autopilotem |
| `View` + krzyżak: lewo / dół / góra / prawo | autopilot: start / lądowanie; zmiana celu; tryb cumowania |
| `View` + `B` | spadochron |
| `Menu` / `View` + `Menu` | pauza / pomoc pada |

Odłączenie pada w locie (także rozładowana bateria) włącza pauzę. Rzadsze polecenia (kierunki `3`-`9`, rozłączenie, zapis) są tylko na klawiaturze.

### Guziki SAS nad kulą

Rząd guzików nad kulą to te same tryby co klawisze `T`, `1`-`9`: utrzymaj, prograd, retrogr., normalna, antynormalna, radialnie od / do planety,
manewr, cel, pionowo. Symbol na guziku = symbol na kuli, cyfra w rogu = klawisz. Po najechaniu myszą pojawia się opis: co robi dany kierunek i do
czego się przydaje. Aktywny tryb ma zieloną ramkę; przygaszone guziki nie mają teraz sensu (brak węzła manewru, brak celu).

### Kula (sztuczny horyzont)

W prawym dolnym rogu, także na mapie. Z lewej łuk ciągu, z prawej paliwo stopnia. Pokazuje kierunki wokół statku. **Pomarańczowy znak w środku to dziób.** Niebieska połowa = niebo, brązowa = ziemia, biała gruba linia = horyzont.

| Znacznik | Znaczenie | Klawisz |
|---|---|---|
| zielone kółko z kreskami | prograd - tam lecisz | `1` |
| zielone kółko z X | retrogr. - stamtąd lecisz | `2` |
| fioletowe trójkąty | normalna / antynormalna | `3` / `4` |
| błękitne kółka | radialna: od / do planety | `5` / `6` |
| niebieski trójramienny | kierunek manewru | `7` |
| różowy krzyż z kółkiem | cel podróży | `8` |

Ster przesuwa dziób w stronę klawisza: `S` - ku górze kuli, `W` - ku dołowi, `D` - w prawo, `A` - w lewo.
Stery działają względem **statku**, nie kamery. Na wyrzutni rakieta stoi tak, że góra kuli to wschód (`E`), dół - zachód (`W`), prawo - północ (`N`), lewo - południe (`S`). Dlatego
na wschód pochyla klawisz `S` (zbieżność z literą południa na kuli jest przypadkowa). Znacznik po drugiej stronie kuli jest niewidoczny.

### Pułapki, które trzeba znać

1. **`Spacja` drugi raz odrzuca pierwszy stopień.** Na starcie naciśnij ją raz.
2. **Po odrzuceniu stopnia ciąg spada do zera** - naciśnij `Z`. To nie błąd: gra celowo zamyka przepustnicę, żeby stopnie rozeszły się spokojnie.
3. **Ruszenie sterów przełącza SAS na "utrzymuj"** - po korekcie wybierz kierunek ponownie. Stery i `Shift`/`Ctrl` wyłączają też autopilota.
4. **Na szynach (czas x10+) statek się nie obraca.** Najpierw ustaw dziób, potem przyspieszaj.
5. **Zapłonu nie zaczynaj wcześniej niż 60 s przed czasem** - licznik "MANEWR" nie będzie wtedy odejmował.

---

## 3.2. Start i wejście na orbitę

> **Co to za manewr:** zakręt grawitacyjny, potem okrąg w apocentrum.
> **Dlaczego:** orbita to prędkość w bok (ok. 1250 m/s), a nie wysokość. Pionowo lecimy tylko tyle, żeby wyjść z najgęstszego powietrza.
> **Koszt:** ok. 2240 m/s (pierwszy stopień wystarcza i jeszcze trochę zostaje).

> **Samouczek w grze:** menu **"Samouczek: pierwsza orbita"** prowadzi przez tę tabelę krok po kroku. Panel u góry ekranu mówi, co
> nacisnąć, dlaczego, i pokazuje liczbę, na którą trzeba patrzeć (np. "Apocentrum 31 km / 50 km"). Krok zalicza się sam, gdy lot to
> potwierdzi, więc można też wyprzedzać polecenia. `F9` wraca do zapisu z wyrzutni, `R` zaczyna samouczek od nowa.

![Profil startu](rysunki/start_na_orbite.svg)

| # | Kiedy | Co zrobić | Dlaczego |
|---|---|---|---|
| 1 | wyrzutnia | `F5`, potem `Spacja` (raz) | zapłon z pełnym ciągiem; zaczepy zrywają się, gdy ciąg przewyższy ciężar |
| 2 | wysokość **500 m** | przytrzymaj `S` przez **ok. 0,8 s** i puść | dziób pochyla się na wschód (litera `E` u góry kuli) i zatrzymuje ok. 18° od pionu |
| 3 | ok. **6-7 s później** | `1` (prograd) | zielone kółko dogoniło dziób. Odtąd dziób jest zawsze w kierunku lotu, a grawitacja sama zakrzywia tor |
| 4 | Apocentrum na HUD = **50 km** | `X` | statek ma energię, żeby dolecieć na 50 km. Dalsze paliwo lepiej zużyć na górze |
| 5 | wysokość **32 km** | `M`, przycisk **"Okrąg w Ap"**, `M` | nad atmosferą tor już się nie zmieni - można planować |
| 6 | od razu | `7` | dziób na manewr |
| 7 | "Zapłon za" = **00:00** | `Z` | zapłon wypada symetrycznie wokół Ap |
| 8 | MANEWR < **40 m/s** | `Ctrl` do ok. 30%, potem kilka procent | łatwiej trafić w zero |
| 9 | MANEWR < **1 m/s** | `X`, potem na mapie **"Usuń"** | gotowe. W locie wzorcowym: Ap 49,5 km, Pe 48,5 km |

**Dlaczego na wschód?** Planeta w tej grze się nie obraca, więc nie daje darmowej prędkości jak Ziemia. Chodzi o kierunek obiegu: Perła, Modra i
Rdza krążą w tę samą stronę. Start na wschód daje orbitę zgodną z nimi, w tej samej płaszczyźnie - a to warunek taniego przelotu.

**Dlaczego nie zrobić okręgu od razu?** Prędkość dodana w perycentrum podnosi apocentrum, a dodana w apocentrum podnosi perycentrum. Po punkcie 4 statek ma Ap = 50 km,
ale Pe ok. 155 km **pod ziemią**. Żeby podnieść Pe, trzeba zapalić silnik po drugiej stronie orbity, czyli w Ap.

**Czy to manewr Hohmanna?** Zasada jest ta sama, a drugi zapłon ("Okrąg w Ap") to dokładnie druga połowa Hohmanna. Różni się pierwsza połowa:

| | Hohmann | Start z wyrzutni |
|---|---|---|
| zaczynamy | z orbity kołowej | stojąc na ziemi |
| zapłon 1 | krótki, poziomo, w perycentrum elipsy | 76 s wznoszenia, na końcu tor 33° nad horyzontem |
| elipsa | styczna do starej orbity | przecina ziemię, Pe ok. 155 km pod powierzchnią |
| zapłon 2 | w Ap, okrąg | w Ap, okrąg - **tak samo** |

Prawdziwy Hohmann z powierzchni wyglądałby tak: rozpędzić się poziomo przy ziemi do 1476 m/s i dodać w Ap tylko 71 m/s, razem ok. 1550 m/s. To najtańsze
na papierze, ale w grze są powietrze i góry, a rakieta rozpędza się ponad minutę. Dlatego lecimy najpierw stromo, mamy przy odcięciu silnika tylko 974 m/s, a w Ap musimy
dołożyć aż ok. 550 m/s. Ręczny Hohmann między dwiema orbitami jest w [3.3](#manewr-hohmanna-z-niskiej-orbity-na-wysoką).

### Kontrolne wartości wznoszenia

| Czas | Wysokość | Prędkość | Tor od pionu | q | Ap |
|---|---|---|---|---|---|
| 10 s | 0,3 km | 63 m/s | 0° | 2 kPa | 0,5 km |
| 20 s | 1,3 km | 134 m/s | 18° | 8 kPa | 2 km |
| 40 s | 5,2 km | 333 m/s | 38° | 18 kPa | 9 km |
| 60 s | 11,8 km | 636 m/s | 51° | 13 kPa | 23 km |
| 76 s | 19 km | 974 m/s | 57° | 3 kPa | **50 km → `X`** |
| 191 s | 49,4 km | 706 m/s | 90° | 0 | szczyt |

### Coś poszło nie tak

Ten sam lot z różnym czasem trzymania `S` (od 500 m; `1` po 6 s - po 8 s wynik jest ten sam):

| `S` | Dziób od pionu | Wznoszenie | Okrąg w Ap | Razem | Ocena |
|---|---|---|---|---|---|
| 0,3 s | 3° | 1410 | 1151 | 2561 m/s | prawie pionowo, drogo |
| 0,5 s | 8° | 1453 | 978 | 2431 m/s | dobrze |
| 0,7 s | 14° | 1581 | 716 | 2297 m/s | bardzo dobrze |
| **0,8 s** | **18°** | **1696** | **548** | **2244 m/s** | **lot wzorcowy z tego rozdziału** |
| 0,9 s | 22° | 1850 | 365 | 2214 m/s | najtaniej, ale blisko granicy |
| 1,0 s | 26° | 2016 | 219 | 2235 m/s | Ap spada do 45 km, zanim wyjdziesz z powietrza; q 26 kPa |
| 1,3 s | 36° | - | - | - | za płasko - rakieta spada |

Im płaszej, tym mniej zostaje do dołożenia w Ap. Różnica między 0,7 a 0,8 s jest duża (716 i 548 m/s w Ap), ale **suma** prawie ta sama - nie musisz trafić idealnie.

- Za stromo? Naciśnij `S` jeszcze raz, krótko, i po chwili znów `1`.
- Za płasko (mała prędkość pionowa, wysokość < 10 km)? `9` (pion) na kilka sekund, potem `1`.
- Skończyło się paliwo stopnia? `X`, `Spacja`, `Z`.
- Ap po wyjściu z atmosfery spadło o kilkaset metrów? To opór - normalne.

---

## 3.3. Zmiana orbity

> **Reguła do zapamiętania:** zapłon zmienia **przeciwną** stronę orbity.

| Chcę | Gdzie zapalić | Kierunek |
|---|---|---|
| podnieść apocentrum | w perycentrum | `1` prograd |
| obniżyć apocentrum | w perycentrum | `2` retrogr. |
| podnieść perycentrum | w apocentrum | `1` prograd |
| obniżyć perycentrum (zejść) | w apocentrum | `2` retrogr. |
| zrobić okrąg | w Ap (podnosi Pe) albo w Pe (obniża Ap) | przyciski "Okrąg w Ap/Pe" |
| ustawić Ap na wybranej wysokości | w perycentrum | "Wysokość" + **"Ustaw Ap"** |
| ustawić Pe na wybranej wysokości | w apocentrum | "Wysokość" + **"Ustaw Pe"** |
| okrąg na wybranej wysokości | dwa zapłony | "Wysokość" + **"Hohmann"** |
| zmienić nachylenie | tam, gdzie tor przecina docelową płaszczyznę, najlepiej wysoko | `3` / `4` |

### Edytor manewrów

1. `M` - mapa. Przeciąganie lewym lub prawym przyciskiem (albo strzałki) obraca, kółko (albo `PageUp`/`PageDown`) przybliża, środkowy przycisk przesuwa. Guziki u góry ustawiają środek:
   "Statek", gwiazdę albo planetę. Trasa jest rysowana względem planety, a po oddaleniu względem gwiazdy; blade kółka to przyszłe położenia planet. Biały trójkąt pokazuje kierunek lotu statku, pomarańczowa kreska - dziób.
2. Kliknij (bez przeciągania) w dowolnym miejscu orbity - powstaje węzeł (pomarańczowe kółko). **Kolejne kliknięcie dodaje następny manewr** - na obecnej
   orbicie (przed pierwszym) albo na przerywanym torze po manewrach, także na torze za tym, który właśnie się wykonuje. Manewry tworzą listę wykonywaną
   po kolei. Edytujesz jeden - **wybrany** (duże kółko z uchwytami); pozostałe mają małe kółko z numerem, czasem i Δv - kliknięcie w nie wybiera,
   tak samo `<` `>` w nagłówku panelu ("2 / 3").
   **Guziki planisty od wybranego miejsca:** gdy wybrany manewr ma 0 m/s (świeżo kliknięty), "Okrąg w Ap/Pe", "Hohmann", "Ustaw Ap/Pe"
   i "Zmień i" liczą od jego miejsca na zaplanowanym torze i zastępują go (wcześniejsze manewry zostają). Kliknięty przed strefą celu
   podróży (np. na torze wokół Zorzy tuż przed Rdzą) - liczą od wejścia w strefę celu. Przykład: przelot `O` na Rdzę, klik na torze przy
   Rdzy, **"Okrąg w Pe"** - wejście na orbitę Rdzy; gdy przelot celuje w samą planetę, "Okrąg w Pe" daje dwa zapłony (podniesienie
   perycentrum na bezpieczną wysokość i okrąg). W innych przypadkach guziki liczą od obecnej orbity i zastępują cały plan
   ("Przelot O", "Asysta", "Spotkanie" - zawsze).
3. **Uchwyty** wokół węzła (te same symbole co na kuli): zielone prograd / retrogr., fioletowe normalna / antynormalna, niebieskie radialnie.
   Chwyć uchwyt i odciągnij mysz **od węzła** - prędkość w tym kierunku rośnie, tym szybciej, im dalej odciągniesz (kilka pikseli = dziesiąte
   części m/s, ponad 100 px = setki m/s na sekundę). Przesunięcie w stronę węzła ją zmniejsza. Chwycenie samego węzła przesuwa go po torze, między
   sąsiednimi manewrami (kolejność zapłonów zostaje; zmiana **Czasu** przyciskami może ją zmienić - lista sama się przestawia).
   Dokładnie, po 1 m/s: przyciski `-- - + ++` przy **Prograd**, **Normalna**, **Radialna** i **Czas**. Przerywana pomarańczowa linia to tor po manewrze.
4. Wykonanie: `7` → przyspiesz czas `.` (sam zwolni 20 s przed zapłonem) → w zerze `Z` → przy końcu zmniejsz ciąg → `X` → "Usuń" (usuwa wybrany
   manewr - po wykonaniu pierwszego wybrany jest właśnie on). Albo `N`: autopilot wykona wszystkie manewry po kolei. W trakcie zapłonu możesz dalej
   planować: przerywany tor liczy się z tym, co z zapłonu jeszcze zostało.

**Ćwiczenie** (menu: "Misja z orbity Modrej"): kliknij tor, Prograd +50. Druga strona orbity podniesie się z 48 do ok. 92 km. Potem zrób to samo z
Radialną i Normalną i porównaj z [tabelą w rozdziale 1.7](01_fizyka_orbitalna.md#17-manewry-co-daje-zapłon-w-każdym-kierunku).

### Manewr Hohmanna: z niskiej orbity na wysoką

> **Co to za manewr:** dwa zapłony prograd. Pierwszy wydłuża okrąg w elipsę, która sięga nowej wysokości. Drugi, w jej apocentrum, robi okrąg.
> **Dlaczego dwa:** jeden zapłon zawsze zostawia statek na torze, który wraca do miejsca zapłonu. Po pierwszym perycentrum nadal jest nisko.
> **Dlaczego tak:** to najtańsze przejście dwoma zapłonami między okręgami w jednej płaszczyźnie. Ceną jest czas - pół obiegu elipsy.

Przykład: 48 km → 320 km (menu "Misja z orbity Modrej"). Wzory są w [rozdziale 1.8](01_fizyka_orbitalna.md#18-przelot-hohmanna); w praktyce wystarczy mapa.

**Guzikiem** (komputer planuje oba zapłony):

| # | Co zrobić | Wynik |
|---|---|---|
| 1 | `M`, w wierszu **Wysokość** ustaw 320 km (`+`/`-` po 1 km, `++`/`--` po 20 km; przytrzymaj mysz) | |
| 2 | **"Hohmann"** | dwa węzły: 206 m/s i 170 m/s; na mapie "2 za ..." |
| 3 | `7`, `.`, zapłon, `X`, **"Usuń"** | usunięty zostaje tylko pierwszy (wybrany) węzeł - HUD przechodzi na drugi |
| 4 | jeszcze raz `7`, `.`, zapłon, `X`, "Usuń" | okrąg ok. 319 km |

Zamiast 3-4: `N` - autopilot wykona oba zapłony. Zmiana pierwszego węzła w edytorze kasuje drugi, bo był policzony dla niezmienionego pierwszego.
Gdy orbita jest elipsą, komputer sprawdza start z Pe i z Ap i wybiera tańszy.

**Ręcznie** (żeby zobaczyć, co robi guzik):

| # | Co zrobić | Wynik w locie próbnym |
|---|---|---|
| 1 | `M`, kliknij tor (gdziekolwiek, kilka minut przed statkiem), **Prograd +206** - dodawaj, aż Ap na mapie = 320 km | węzeł 206 m/s |
| 2 | `7`, `.`, zapłon 18 s, `X`, "Usuń" | Ap 319 km, Pe 48 km, 1460 m/s |
| 3 | `M`, **"Okrąg w Ap"** | 170 m/s, za ok. 19 min |
| 4 | `7`, `.`, zapłon, `X`, "Usuń" | Ap 319 km, Pe 318 km, 869 m/s |

Razem 376 m/s. Dwa razy przyspieszyliśmy, a na końcu statek leci **wolniej** (869 zamiast 1258 m/s): w drodze pod górę grawitacja zabrała więcej prędkości,
niż dał silnik.

**Z powrotem w dół** guzikiem tak samo (Wysokość 48 km), ręcznie z zapłonami retrogr.: Prograd **−170** (Pe schodzi na 48 km), potem **"Okrąg w Pe"** (−206). Wzorcowo: Ap 48,3 km, Pe 47,8 km.

**Gdzie jeszcze spotkasz Hohmanna w tej grze:**

| Przelot | Zapłon 1 | Zapłon 2 |
|---|---|---|
| wejście na orbitę (3.2) | start wynosi Ap na 50 km | "Okrąg w Ap" - druga połowa Hohmanna |
| Modra → Perła (3.8) | ok. 355 m/s prograd | hamowanie przy Perle zamiast okręgu wokół Modrej |
| Modra → Rdza (3.4, 3.6) | 464 m/s prograd, wokół **Zorzy** | hamowanie przy Rdzy zamiast okręgu wokół Zorzy |

W dwóch ostatnich drugi zapłon robimy względem **celu**, w jego perycentrum: cel i tak przyciąga statek, a nisko hamuje się taniej (efekt Obertha).
Przy celu, który się porusza, dochodzi jeszcze okno startowe. `O` dla Perły liczy zwykłego Hohmanna i tylko go dostraja, żeby trafić obok księżyca. Dla
Rdzy zaczyna od czasu przelotu Hohmanna, sprawdza przeloty krótsze i dłuższe (75-128%) zagadnieniem Lamberta i wybiera najtańszy (z małą karą za długie czekanie na okno).

---

## 3.4. Przelot na Rdzę

> **Co to za manewr:** ucieczka z orbity na elipsę Hohmanna wokół Zorzy.
> **Dlaczego jeden zapłon prograd:** trzeba uciec z Modrej i mieć jeszcze ok. 205 m/s nadwyżki w kierunku jej lotu. Z niskiej orbity robi się to razem i najtaniej (efekt Obertha).
> **Koszt:** ok. 465 m/s.

| # | Co zrobić | Dlaczego |
|---|---|---|
| 1 | `Tab`, aż cel = Rdza; `F5` | |
| 2 | `O` | komputer szuka okna startowego. Pierwsze wypada ok. 3 h po starcie gry |
| 3 | `M` - obejrzyj tor; `Zorza` u góry pokazuje cały układ | węzeł leży tam, skąd tor ucieczki wyjdzie w kierunku ruchu Modrej |
| 4 | `7`, poczekaj, aż dziób stanie | na szynach statek się nie obróci |
| 5 | `.` do x1000 | czekamy prawie 3 h; zwolni samo |
| 6 | zapłon jak w 3.3 | w trakcie skończy się stopień 1: `Spacja`, `Z` |
| 7 | `.` do x5000, aż pojawi się "Strefa wpływu: Zorza" | ok. 2 h 55 min lotu do granicy strefy |

**Kiedy okno?** Gdy Rdza jest ok. 45,7° przed Modrą. Przegapione okno wraca po 72 h gry.

**Dlaczego zapłon w tym miejscu orbity?** Po zapłonie tor zakręca wokół planety prawie o połowę obiegu, więc zapłon wypada po przeciwnej stronie Modrej niż miejsce
wyjścia ze strefy. Na Rdzę (orbita dalsza od Zorzy) planista wychodzi po **zewnętrznej** stronie strefy, więc zapala po stronie dziennej; na Żar (orbita bliższa) - wychodzi po
stronie Zorzy, więc zapala po stronie nocnej.

---

## 3.5. Korekta kursu

> **Co to za manewr:** mały zapłon w połowie drogi, w dowolnym kierunku.
> **Dlaczego:** zapłon trwał 19 s, a plan zakładał chwilę; strefy wpływu to przybliżenie. Mały błąd na starcie to tysiące kilometrów u celu.
> Im wcześniej poprawka, tym tańsza - odchyłka ma więcej czasu, by narosnąć w dobrą stronę.
> **Koszt:** od kilku do 25 m/s.

1. Po wyjściu ze strefy Modrej: `M` → **"Korekta"** (węzeł za 4 min).
2. `7`, zapłon, `X`, "Usuń". Przy takich małych Δv ustaw ciąg kilka procent.
3. Sprawdź panel celu: **"Zbliżenie"** zielone = przelecisz przez strefę Rdzy. Czerwone "kurs na zderzenie" też jest dobre na tym etapie - poprawisz w 3.6.
4. `.` do x5000-x20000 (ok. 22 h lotu). Czas zwolni po wejściu w strefę Rdzy.

Chcesz dokładniej? Powtórz "Korektę" w połowie drogi.

---

## 3.6. Przylot i hamowanie na orbitę

> **Co to za manewr:** (a) ustawienie perycentrum, (b) hamowanie w perycentrum.
> **Dlaczego (a):** perycentrum musi leżeć nad atmosferą i górami, ale nisko. Daleko od planety przesunięcie go kosztuje grosze.
> **Dlaczego (b):** statek wpada w strefę Rdzy po torze, który z niej wychodzi (hiperbola albo bardzo wydłużona elipsa), i **bez hamowania wyleci**. W perycentrum jest najszybszy, więc zapłon zabiera najwięcej energii.
> **Koszt:** 1-2 m/s + ok. 200 m/s.

| # | Co zrobić | Wzorzec |
|---|---|---|
| 1 | zaraz po "Strefa wpływu: Rdza": `M` → **"Korekta"** | węzeł 1 m/s radialnie, Pe z 30 km na 34 km |
| 2 | wykonaj (mały ciąg), "Usuń" | |
| 3 | **"Okrąg w Pe"** | 200 m/s retrogr., za ok. 2 h 50 min |
| 4 | `7`, `.` do x200-x1000, zapłon | po nim Ap 34,9 km, Pe 34,1 km |

Przegapiłeś perycentrum? Dopóki jesteś w strefie: `2` i pełny ciąg od razu, aż Ap przestanie być "ucieczka". Będzie drożej, ale zostaniesz.

---

## 3.7. Lądowanie na Rdzy

> **Co to za manewr:** zejście z orbity, hamowanie wsteczne, pionowe opadanie na silniku.
> **Dlaczego na silniku:** atmosfera Rdzy ma 1,5% gęstości modrańskiej - spadochron nie wystarczy.
> **Koszt:** 56 m/s zejście + 950-1100 m/s lądowanie. Lądownik ma 3008 m/s.

Ćwiczenie w menu: **"Lądowanie na Rdzy"** (start z orbity, sam lądownik).

| # | Kiedy | Co zrobić | Dlaczego |
|---|---|---|---|
| 1 | po dziennej stronie; `F5` | `2`, po obrocie ciąg ok. 40%, aż zapas spadnie o **56 m/s**, `X` | Pe schodzi ok. 10 km pod powierzchnię |
| 2 | wysokość > 22,5 km | `.` do x10 | niżej szyny są zablokowane |
| 3 | ok. 20 km | `Spacja` (odrzuć stopień 2), `G` (nogi), `2` | nogi amortyzują do 9 m/s, kadłub tylko do 4,5 |
| 4 | nad terenem **5-7 km**, ok. 560 m/s | `Z` | statek leci prawie poziomo. Retrogr. gasi bok i opadanie naraz |
| 5 | prędkość ok. 100 m/s | ciąg ok. **20-25%** | tyle równoważy ciężar lądownika na Rdzy |
| 6 | dalej wg tabeli | reguluj `Shift`/`Ctrl` | nie zeruj prędkości wysoko - wiszenie pali paliwo |
| 7 | pozioma < 1,5 m/s i prędkość < 12 m/s | `9` (pion) | znacznik retrogr. ucieka: gdy opadasz wolno, nawet mały ruch w bok mocno go przechyla, a po odbiciu w górę przeskakuje na dół kuli i `2` obracałoby statek do góry nogami |
| 8 | dotknięcie: **prędkość pionowa skacze do zera** | `X` | |

**Wskaźnik hamowania** (pasek nad dolną krawędzią ekranu, gdy opadasz) liczy na bieżąco, gdzie statek się zatrzyma, jeśli **teraz** dasz pełny ciąg
przeciwnie do lotu. Czekaj z hamowaniem, aż liczba spadnie do ok. 1-2 km (kreska na pasku to 300 m), i wtedy `Z`. "HAMUJ!" znaczy, że już najwyższy czas, a "Nie zdążysz" -
że pełny ciąg nie wystarczy. Wskaźnik liczy z oporem powietrza i z obecnymi stopniami (wypalony odpada).

| Nad terenem | Prędkość najwyżej |
|---|---|
| > 3 km | 100 m/s |
| 1-3 km | 50 m/s |
| 300-1000 m | 25 m/s |
| 100-300 m | 10 m/s |
| 30-100 m | 5 m/s |
| < 30 m | 2 m/s |

Nie czekaj z wyłączeniem silnika na "Nad terenem 0": przyrząd mierzy pod środkiem statku i na zboczu nogi staną wcześniej.

**Wybór miejsca.** W próbach według tej tabeli wszystkie lądowania na zboczach do 25° się udały; wywrócenia i rozbicia zdarzały się na zboczach ok. 30° i bardziej stromych.
Widzisz stromiznę? Przerwij opadanie (ciąg 25%), `S`/`W`/`A`/`D` pochyl o kilka stopni w stronę płaskiego, potem `2`, żeby zgasić prędkość, i `9`.

**Dlaczego hamować późno?** Każda sekunda w locie kosztuje $g$ = 3,5 m/s. Hamowanie od 5 km zużyło średnio 948 m/s, od 7 km - 1069 m/s. Ale zbyt późno =
krater. Początkujący: 7 km; z wprawą: 5 km.

---

## 3.8. Perła (księżyc)

> **Co to za manewr:** Hohmann wokół Modrej. Nie trzeba uciekać ani czekać godzinami.
> **Koszt:** ok. 355 m/s + korekta kilka m/s + hamowanie ok. 175 m/s (wzory; Perła krąży 1100 km od Modrej). Lądowanie ok. 450-470 m/s.

1. Z orbity Modrej: `Tab` → Perła, `O` - węzeł za najwyżej kilkadziesiąt minut. Zapłon prograd.
2. Przelot ok. 46 min. Po "Strefa wpływu: Perła": "Korekta", potem "Okrąg w Pe".
3. Lądowanie jak na Rdzy, ale grawitacja to 1,4 m/s²: zejście ok. **28 m/s**, ciąg równowagi ok. **10%**, hamowanie od ok. 5 km nad terenem. Nie ma
   atmosfery, więc spadochronu też nie.

Przy ciągu 100% przyspieszenie to 12 m/s² - łatwo polecieć z powrotem w górę. Używaj małych wartości.

---

## 3.9. Powrót na Modrą i spadochron

> **Co to za manewr:** start z Rdzy, przelot w drugą stronę, orbita Modrej, zejście w atmosferę, spadochron.
> **Dlaczego wystarczy paliwa:** po lądowaniu na Rdzy zostaje ok. 1900-2350 m/s, a powrót kosztuje ok. 1715. Najdroższe hamowanie - z 1250 m/s na orbicie do zera -
> robi za darmo powietrze.

Misja w menu: **"Powrót z Rdzy na Modrą"**. Samo lądowanie: **"Ćwiczenie: lądowanie na Modrej"**. Po lądowaniu na Rdzy cel podróży sam przełącza się na Modrą; `J` wykonuje cały powrót.

| # | Etap | Co zrobić | Koszt (autopilot) |
|---|---|---|---|
| 1 | start z Rdzy | `L` albo ręcznie: `Z`, od 300 m przechyl dziób ku literze `E`, `G` (schowaj nogi), dalej jak w 3.2; `X` przy Ap = 45 km, "Okrąg w Ap" | ok. 920 m/s |
| 2 | przelot | `Tab` = Modra, `O`, zapłon. Okno bywa odległe (do 72 h) - `.` | ok. 200 m/s |
| 3 | korekta | za strefą Rdzy "Korekta" | do 55 m/s |
| 4 | przylot | w strefie Modrej "Korekta", potem "Okrąg w Pe" | ok. 3 + 472 m/s |
| 5 | zejście | **Wysokość** ok. 13 km, **"Ustaw Pe"**, zapłon | ok. 48 m/s |
| 6 | atmosfera | `2` (retrogr.), odrzuć stopnie, `G`. Hamuje powietrze, przeciążenie do ok. 7 g | 0 |
| 7 | spadochron | niżej opisane | 15-100 m/s |

**Oszczędnie, bez orbity:** w kroku 4 zamiast okręgu ustaw od razu Pe ok. 13 km ("Ustaw Pe" w apocentrum albo węzeł radialny). Autopilot robi tak sam, gdy na orbitę nie starczy paliwa.

### Spadochron

Pe ok. 12-13 km leży **głęboko** w atmosferze (jej granica to 32 km), więc lądownik hamuje w jednym przelocie. Spadochron (`P`) otwiera się tylko poniżej q = 7 kPa, a powyżej
9 kPa się zrywa. Lądownik z pełnymi zbiornikami spada tak szybko, że q samo nie zejdzie poniżej 10 kPa: na wysokości **3 km zapal silnik** (`Z`, dziób retrogr.), aż q spadnie
poniżej 6 kPa, potem `X`, `P` i `9`. Kosztuje to ok. 80 m/s. Przy 40% paliwa silnik nie jest potrzebny. Otwieraj ok. **2 km** nad terenem - wyżej opada się bardzo długo.
Pod czaszą lądownik opada 4-7 m/s, a nogi znoszą 9 m/s. Po lądowaniu czasza odcina się sama. Na morzu to **wodowanie** - powierzchnia wody jest dla statku twarda jak ląd (bez wyporu).

**Autopilot `K` nad Modrą** robi to wszystko: wybiera zejście, po którym lądowisko wypada na lądzie i w dzień (liczy tor z oporem powietrza), w razie potrzeby dohamowuje
silnikiem, otwiera spadochron i łagodzi przyziemienie.

### Nagrzewanie przy wejściu w atmosferę

Szybki statek spręża powietrze przed sobą, a gorący gaz grzeje poszycie (panel **Poszycie** po lewej, pojawia się powyżej 400 K).
Strumień ciepła rośnie jak **v³** (2 razy szybciej = 8 razy goręcej) i maleje z pierwiastkiem promienia czoła - tępe dno lądownika
grzeje się ok. 2,4 razy słabiej niż dziób. Dno ma **osłonę ablacyjną**: dopóki ma materiał, trzyma 1150 K, a nadmiar ciepła ją
zużywa (pasek **Osłona dna**). Poszycie rozpada się przy **1600 K** (ostrzeżenie przy 80%).

Pomiary (lądownik wchodzi w atmosferę Modrej na 33 km; test `heatingTests`):

| Wejście | Dnem do przodu (`2`) | Dziobem (`1`) |
|---|---|---|
| z orbity, 1250 m/s, 1,5° w dół | 644 K, osłona nietknięta | 1025 K - bezpiecznie |
| 2000 m/s, 20° | - | 1501 K - ostrzeżenie, na granicy |
| 2800 m/s, 20° (powrót wprost z planety) | 1150 K, zużyte 12% osłony | **spłonął** na 19 km |
| 4000 m/s, 45° | 1150 K, zużyte 43% osłony | - |

Zwykły powrót przez orbitę jest więc bezpieczny w każdym ustawieniu. Przy powrocie **prosto w atmosferę z dużą prędkością** obróć
dno do przodu (`2`) przed granicą atmosfery i wchodź łagodnie (wyższe Pe - hamowanie w rzadszym powietrzu). Na szynach poza
atmosferą poszycie stygnie. Wzory i stałe: `sim/heating.h`.

### Powrót z Perły

Cel Modra, `O`: zapłon ok. 137 m/s **przeciwnie do ruchu Perły**. Statek wychodzi ze strefy wolniejszy od Perły, więc opada na Modrą po elipsie o Pe 47 km. Dalej jak kroki 4-7
(okrąg ok. 395 m/s albo prosto w atmosferę).

---

## 3.10. Budżet Δv całej misji

| Etap | Koszt (lot ręczny) | Zostaje |
|---|---|---|
| start | | 8377 m/s |
| wejście na orbitę Modrej | 2243 | 6134 |
| ucieczka na Rdzę | 464 | 5670 |
| korekty | 16 | 5654 |
| orbita Rdzy | 200 | 5454 |
| zejście z orbity | 56 | 5398 |
| odrzucenie prawie pełnego stopnia 2 | przepada 2390 | 3008 (sam lądownik) |
| lądowanie (hamowanie od 9 km) | 1079 | **1929** |

Koszt to różnica zapasu przed i po. Od planu różni się o 1-2 m/s, bo silnik wyłącza się ręcznie tuż przed albo tuż po zerze.

Autopilot hamuje teraz **drugim stopniem** aż do 1,2 km nad terenem i dopiero wtedy go odrzuca, więc lądownikowi zostaje ok. 2550-2730 m/s zamiast 2000-2300.
Ręcznie: nie odrzucaj stopnia 2 na orbicie, hamuj nim i odrzuć go (`Spacja`) nisko, ale przed przyziemieniem - nie ma nóg.

Zapas jest duży. Ambitne wersje: zostaw stopień 2 na orbicie (3.13); poleć najpierw na Perłę; wystartuj z Rdzy z powrotem na orbitę.

## 3.11. Najczęstsze kłopoty

| Objaw | Przyczyna i rada |
|---|---|
| "Nie można przyspieszyć czasu: ..." | komunikat mówi dlaczego: silnik pracuje, atmosfera, za nisko |
| dziób kręci się przy końcu manewru | zostało < 1 m/s i kierunek reszty skacze - `X`, wystarczy |
| MANEWR rośnie zamiast maleć | lecisz w złą stronę (dziób nie na `7`) albo przestrzeliłeś - `X` |
| Pe "pod ziemią" | lecisz na zderzenie: zapal prograd w apocentrum |
| `O` mówi "Plan wymaga zamkniętej orbity parkingowej" | orbita za wysoka albo nie jest zamknięta - zrób okrąg nisko |
| `O` mówi "Najpierw wróć na orbitę planety..." | jesteś przy księżycu; planetę wybiera się z orbity wokół planety |
| "Korekta możliwa dopiero na torze do celu" | tor nie prowadzi do układu celu (np. statek nie opuszcza strefy planety) - najpierw `O` albo "Asysta" |
| statek się kręci | `T` (SAS), poczekaj; w powietrzu zmniejsz ciąg |

---

## 3.12. Żar i Popiół

> **Żar** krąży bliżej Zorzy niż Modra (24 tys. km), nie ma powietrza, a jego równiny przecinają szczeliny z lawą. **Popiół** to jego mały księżyc.
> Misja w menu: **"Na Żar i z powrotem"**; ćwiczenia: lądowanie na Żarze i na Popiele.

**Co jest inaczej niż przy Rdzy?** Lecimy **w dół** grawitacji gwiazdy. Statek ma opuścić Modrą wolniejszy od niej, więc zaczyna opadać w stronę Zorzy, rozpędza się i przy Żarze
leci **szybciej** od planety. W oknie startowym Żar jest za Modrą (97°), bo krąży prędzej i ją dogania. Okno wraca co 30 h; pierwsze ok. 2 h po starcie gry.

| Etap | Koszt (lot ręczny do zejścia, dalej autopilot) | Zostaje |
|---|---|---|
| orbita Modrej | 2243 | 6134 |
| `Tab` = Żar, `O`, zapłon prograd; stopień 1 kończy się w trakcie (`Spacja`, `Z`) | 464 | 5670 |
| "Korekta" za strefą Modrej, lot ok. 10 h | 25 | 5645 |
| w strefie Żaru "Korekta", potem "Okrąg w Pe" (17 km) | 232 | 5413 |
| zejście retrogr. | 46 | 5367 |
| odrzucenie stopnia 2 | przepada 2359 | 3008 |
| lądowanie na silniku jak na Rdzy (g = 4,5; ciąg równowagi ok. 37%) | ok. 900 | **ok. 2110** |
| start z Żaru na orbitę | ok. 1040 | 1070 |
| `O` na Modrą + korekty | ok. 290 | 780 |
| orbita Modrej albo prosto w atmosferę, spadochron | do 570 | ok. 200 |

Powrót jest wykonalny, ale **z małym zapasem** - nie marnuj paliwa przy lądowaniu (albo leć z cumowaniem, 3.13). Zabraknie na orbitę Modrej? Ustaw Pe ok. 13 km i wejdź prosto w atmosferę (3.9).

**Żar jest cięższy od Rdzy** i nie hamuje powietrzem: zacznij hamować 5-7 km nad terenem przy ok. 680 m/s.

### Popiół

| | Popiół |
|---|---|
| promień / grawitacja | 25 km / 1,6 m/s² |
| odległość od Żaru | 350 km |
| strefa wpływu | 71 km (niecałe 3 promienie!) |
| orbita 9,5 km | 170 m/s |
| ucieczka z powierzchni | 283 m/s |

1. Z orbity Żaru 60 km: `Tab` = Popiół, `O` - ok. 105 m/s. Przelot ok. 25 min. Z wyższej orbity (np. 90 km) wystarczy ok. 90 m/s.
   Orbita musi leżeć pod strefą wpływu Popiołu z zapasem: apocentrum poniżej ok. 134 km nad Żarem (komputer poda dokładną liczbę, gdy będzie za wysoko).
2. W strefie "Korekta", "Okrąg w Pe" (ok. 60 m/s). Strefa jest mała, więc jest na to tylko ok. 10 min - nie przyspieszaj czasu ponad x50.
3. Lądowanie: ciąg równowagi **ok. 14%** (grawitacja dwa razy większa niż na Perle dawniej, ale wciąż słaba).

Powrót na Żar: `O` z celem Żar (ok. 70 m/s), okrąg ok. 180 m/s. Prosto z Modrej na Popiół komputer nie planuje - najpierw orbita Żaru.

**Niska orbita Popiołu się rozpada.** Popiół krąży tuż przy Żarze, a jego sfera Hilla (obszar, w którym naprawdę rządzi on, a nie Żar) ma tylko ok. 64 km. Pływy Żaru w kilka
minut wydłużają orbitę 9,5 km, a po ok. 22 min perycentrum jest pod powierzchnią. Nie czekaj długo na orbicie: patrz na Pe i w razie czego "Okrąg w Ap". Autopilot przed
czekaniem na okno startowe sprawdza prognozę i sam wyrównuje orbitę ("Utrzymanie orbity (pływy)").

**Nie po drodze.** Tor do perycentrum może zahaczyć o księżyc (Popiół przy Żarze, Perła przy Modrej). Na mapie widać wtedy "Popiół za ..." przed Pe. Autopilot omija to wyższym perycentrum;
ręcznie ustaw inne Pe ("Wysokość" + "Ustaw Pe" albo węzeł radialny).

---

## 3.13. Drugi stopień na orbicie i cumowanie

> **Co to za manewr:** zamiast odrzucać drugi stopień z resztą paliwa, zostawiamy go na orbicie. Ląduje sam lądownik, potem wraca i cumuje. Tak latano na Księżyc.
> **Dlaczego:** paliwo na drogę powrotną nie musi lądować i startować razem z lądownikiem. Po zacumowaniu zostaje ok. **4400 m/s** zamiast ok. 1300.
> **Cena:** spotkanie i cumowanie to najtrudniejszy manewr w grze.

**Wybór należy do Ciebie:**

| | Po staremu | Z cumowaniem |
|---|---|---|
| w locie | `Spacja` odrzuca stopień na zawsze | `U` zostawia go na orbicie |
| w menu | "Stopień 2: odrzucany (łatwiej)" | "Stopień 2: zostaje, cumowanie" - misje dostają dwa cele, a `J` i `K` same rozłączają i cumują |

Cele cumowania można pominąć: jeśli w trakcie odrzucisz stopień, misja toczy się dalej po staremu. Zacznij od menu **"Ćwiczenie: cumowanie na orbicie"**.

### Rozłączenie (`U`)

Tylko na stałej orbicie (nad atmosferą i górami), z wyłączonym silnikiem i po odrzuceniu stopnia 1. Lądownik tankuje przy tym do pełna ze stopnia 2 (zostaje mu najmniej 800 kg).
Odczekaj, aż się rozejdziecie, zanim zapalisz silnik - **nie kieruj ciągu w stronę stopnia**.

### Powrót na orbitę i spotkanie

> **Dlaczego nie wystarczy lecieć prosto do celu?** Na orbicie przyspieszenie "do przodu" podnosi orbitę i **spowalnia** obieg. Żeby dogonić stopień przed sobą, trzeba zejść niżej; żeby poczekać
> na ten z tyłu - wznieść się wyżej. Komputer liczy to zagadnieniem Lamberta wokół jednej planety.

| # | Co zrobić | Wynik w locie autopilota |
|---|---|---|
| 1 | `L` albo start ręczny na orbitę wyższą niż stopień (45 km wobec 36 km) | ok. 920 m/s |
| 2 | `M`, **"Spotkanie"** | dwa węzły: ok. 10-30 m/s i 7-30 m/s; mapa pokazuje "spotkanie ... za ..." |
| 3 | pierwszy węzeł jak zwykle (`7`, `.`, zapłon, `X`, "Usuń") | |
| 4 | **"Usuń"** stary drugi węzeł i **"Wyrównaj"** - przelicza go po niedokładnym zapłonie | |
| 5 | wykonaj wyrównanie | 100-500 m od stopnia, prędkość względna ok. 0 |

Stopień daleko na tej samej orbicie? "Spotkanie" zaplanuje najpierw zmianę okresu obiegu; po niej naciśnij je jeszcze raz. `N` wykonuje węzły, `Y` robi wszystko do końca.

### Cumowanie

Lądownik cumuje **dołem** do góry stopnia (tak samo stał w rakiecie), więc dziób ma patrzeć **od** stopnia, a Ty cofasz.

1. `G` - schowaj nogi (z nogami zaczepy nie złapią).
2. `V` - tryb cumowania: stery **przesuwają** statek. `A`/`D` w bok, `W`/`S` w górę i w dół kuli, `Ctrl` do stopnia, `Shift` od niego. SAS sam ustawia oś (`0`).
3. `B` - prędkość i znaczniki względem stopnia.
4. Na celowniku **kółko z krzyżykiem to oś złącza**, niebieska kreska - Twój ruch w bok. Przesuwaj się w stronę kółka, aż stanie na środku ("W bok" poniżej 0,3 m).
5. Dopiero na osi cofaj: do 30 m najwyżej 1 m/s, od 8 m najwyżej 0,4 m/s, na końcu **0,2 m/s**.
6. Poniżej 5 m łagodny magnes pomaga, a przy **0,35 m, kącie do 6° i prędkości do 0,4 m/s** zaczepy łapią.

| Objaw | Rada |
|---|---|
| "Wzdłuż osi" ujemne | jesteś z boku albo pod stopniem: odsuń się na 25 m w bok i obejdź łukiem nad złącze |
| kółko ucieka | za duża prędkość w bok - krótkie naciśnięcia, patrz na niebieską kreskę |
| odbiłeś się | uderzenie ponad 4,5 m/s rozbija, lżejsze tylko odpycha - odsuń się i spróbuj znów |
| nie łapie | nogi wysunięte, kąt ponad 6° albo tuż po rozłączeniu (trzeba się raz oddalić na 6 m) |

W próbach pilot zastępczy (klawisze pełne włącz/wyłącz, decyzja co 0,3-0,6 s) zacumował 10 na 10 razy z 60-800 m: 2-9 minut, 8-19 kg paliwa.

### Dokąd to pozwala dolecieć

Autopilot z włączonym cumowaniem wykonał w jednym locie Modra - Rdza - Żar - Modra (zostało 983 m/s) i Modra - Żar - Rdza - Modra (1214 m/s). Bez cumowania powrót z samego Żaru kończył
się zapasem ok. 200 m/s.

---

## 3.14. Orbity nachylone i biegunowe

> **Nachylenie** (`i` na HUD) to kąt między płaszczyzną orbity a równikiem, w którego płaszczyźnie krążą planety i księżyce: 0° - z ich obiegiem, 90° - **biegunowa** (nad oboma
> biegunami, statek widzi z czasem całą planetę), 180° - wsteczna.
> **Geostacjonarnej** w tej grze nie ma: wymaga obracającej się planety (wisi się nad jednym punktem, bo obieg trwa tyle co doba).

### Od razu przy starcie - za darmo

Wyrzutnia stoi na równiku, więc nachylenie wybiera się **kierunkiem startu**: na wschód 0°, na północ 90°, na zachód 180°. Planety się nie obracają, więc każdy kierunek kosztuje
tyle samo (autopilot: 2221 m/s dla 0°, 30°, 90° i 150°). Na Ziemi start na wschód jest tańszy o ok. 400 m/s.

- **Autopilot:** `M`, w wierszu **Nachylenie** ustaw kąt, zamknij mapę, `L`.
- **Ręcznie:** jak w 3.2, ale zamiast `S` (na wschód) pochyl dziób w stronę `N` na kuli (`D`), potem `1`. Ćwiczenie w menu: **"Start na orbitę biegunową"**.

Z innej szerokości geograficznej najmniejsze możliwe nachylenie to ta szerokość - autopilot wybierze wtedy najbliższe.

### Na orbicie - drogo

> **Co to za manewr:** zapłon w poprzek lotu (normalna / antynormalna) w **węźle orbity**, czyli w miejscu, gdzie statek przecina równik.
> **Dlaczego w węźle:** tylko tam obrót płaszczyzny zmienia samo nachylenie. Gdzie indziej zmienia też kierunek, w którym orbita przecina równik.
> **Koszt:** $2\,v \sin(\Delta i / 2)$ - na orbicie 48 km (1258 m/s): 30° = **651 m/s**, 90° = **1779 m/s**, 180° (odwrócenie obiegu) = 2516 m/s.

1. `M` - na mapie fioletowe znaczniki **"węzeł wstępujący"** (tu statek przechodzi przez równik na północ) i **"węzeł zstępujący"**.
2. **Nachylenie** ustaw na cel, **"Zmień i"** - węzeł manewru w tańszym z węzłów orbity.
3. `7`, zapłon jak zwykle (`N` - autopilot).

Ćwiczenie w menu: **"Zmiana nachylenia orbity"** (z 0° na 30°, z dokładnością 2°).

**Dlaczego tak drogo?** Zmienia się **kierunek** prędkości, nie jej wartość: przy 90° trzeba zgasić całą prędkość "na wschód" i nadać taką samą "na północ". Dlatego:
- dużą zmianę płaszczyzny rób **wysoko** (lecisz wolniej) albo od razu wystartuj w dobrą stronę,
- zapłon 1779 m/s trwa ponad 2 minuty, ok. 10% obiegu - kierunek lotu zmienia się w trakcie i orbita wychodzi niedokładna (w próbie Pe spadło z 48 do 30 km).
  Edytor manewrów ostrzega, gdy zapłon trwa ponad 6% obiegu. Lepiej podzielić go na dwa węzły po połowie, w obu węzłach orbity.

Przeloty na inne planety i spotkania zakładają orbitę w płaszczyźnie planet - z orbity biegunowej najpierw wróć do 0°.

## 3.15. Lądowanie precyzyjne przy bazie

Każde ciało ma **bazę**: płaski plac na równiku (jasne koło o promieniu 30 m z ciemnym brzegiem, wokół wyrównany teren na ok. 250 m).
Na Modrej bazą jest wyrzutnia. Miejsce gra wybiera sama: najrówniejszy punkt równika (`PlanetTerrain::chooseBaseSite`).

Po każdym lądowaniu tabliczka pokazuje **ocenę**:

| Medal | Odległość od środka bazy |
|---|---|
| złoto | do 50 m |
| srebro | do 250 m |
| brąz | do 1000 m |

Przyziemienie szybsze niż 3 m/s obniża medal o jeden stopień. Tabliczka podaje też zapas Δv - im więcej zostało, tym lepiej poleciałeś.
Ćwiczenia lądowania mają cel dodatkowy **"baza (do 250 m)"**, a w menu jest osobne ćwiczenie **"Lądowanie przy bazie"** (na Rdzy)
(start 2,5 km nad terenem, 1,5 km od bazy).

### Przyrządy

- **Żółte kółko "Baza 1,4 km"** - baza w polu widzenia. Gdy jest poza kadrem, przy krawędzi ekranu pojawia się **strzałka** w jej stronę.
- **Wskaźnik hamowania** (3.7) ma drugą linię: **"Stop 300 m przed bazą"** / **"za bazą"** - gdzie zatrzymasz się przy pełnym
  hamowaniu, zaczętym teraz.

### Jak trafić

> **Dlaczego to w ogóle działa:** orbita w płaszczyźnie równika przechodzi nad bazą przy każdym obiegu (planety się nie obracają).
> Wystarczy więc wybrać **chwilę** zapłonu zejścia - kierunek jest zawsze ten sam (przeciwnie do lotu).

1. **Orbita równikowa** (nachylenie 0°). Na orbicie nachylonej baza leży pod torem tylko w węzłach.
2. **Zapłon zejścia długo przed bazą.** Od zapłonu do przyziemienia mija 9-12 minut, a statek w tym czasie przelatuje prawie jedną
   trzecią obiegu - zapłon nad bazą kończy się lądowaniem daleko za nią. Autopilot odpala przeciwnie do lotu, gdy baza jest ok. **110°**
   przed statkiem (Rdza z orbity 38 km: 196 km po powierzchni, Perła 94 km, Żar 206 km, Popiół 47 km). Potem patrz na wskaźnik: poniżej
   40 km nad terenem pokazuje, gdzie skończy się hamowanie, a gdy to miejsce wypada bliżej niż 30 km od bazy - także "przed / za bazą".
3. **"Za bazą"** - lecisz za daleko: zacznij hamować wcześniej (krótki zapłon teraz). **"Przed bazą"** - za krótko: poczekaj z hamowaniem.
4. **Ostatnie kilkaset metrów:** wytrać prędkość w bok, ustaw się nad jasnym kołem i opadaj pionowo ok. 2 m/s (`K` - autopilot zrobi
   to sam i nadleci nad bazę, jeśli jest bliżej niż 2,5 km).

### Ile to kosztuje

Autopilot (`K` z orbity) szuka chwili zapłonu tak, żeby przewidziany koniec hamowania wypadł na bazie: najpierw przegląda chwile
co ułamek obiegu, potem zawęża najlepszą metodą złotego podziału (`Autopilot::landingPoint`, `autopilot_landing.cpp`). Z pomiarów (`tests/space_tests.cpp`): **2-6 m od środka bazy** na
Rdzy, Perle, Żarze i Popiele, przyziemienie 1,5-2,3 m/s. Celowanie nie kosztuje paliwa - zmienia tylko chwilę zapłonu.

Na Modrej autopilot schodzi przez atmosferę na spadochronie: wiatru nie ma, ale opór zależy od gęstości powietrza, której prognoza nie zna
dokładnie, więc trafia **1,5-2 km** od wyrzutni (srebro / brąz wymagają tu silnika na ostatnim odcinku).


---

## 3.16. Asysta grawitacyjna Perły

> **Co to za manewr:** zamiast uciekać z Modrej prosto do celu, lecisz najpierw obok Perły
> ([1.16](01_fizyka_orbitalna.md#116-asysta-grawitacyjna-przelot-obok-księżyca)). Perła jest mała i szybka (600 m/s), więc sam przelot
> zmienia prędkość o kilka m/s - opłaca się tylko przy niektórych celach i oknach. **Koszt** w drodze na Żar z orbity 45 km: cały lot
> ok. 720 zamiast 790 m/s, do tego korekta przed przelotem kilka m/s.

1. Orbita parkingowa wokół Modrej w płaszczyźnie planet (0°), cel `Tab` = Żar.
2. `M` → **"Asysta"** (panel planowania; planista sam wybiera, kogo minąć). Komunikat porównuje koszt całego lotu w pełnej grawitacji.
   Gdy asysta się nie opłaca albo Perła stoi w złym miejscu, planista mówi to wprost i nie zmienia węzła - wtedy zwykłe `O`. Na Rdzę
   zwykle odpowiada "brak dobrego przelotu".
   Liczenie trwa kilka sekund i idzie w tle (guzik pokazuje "Liczę...", gra się nie zatrzymuje).
3. Na mapie przy wyjściu ze strefy Perły jest podpis **"asysta +N m/s"**: o tyle przelot zmieni prędkość względem Modrej
   (zielony - przyspiesza, pomarańczowy - hamuje). Ten sam podpis widać przy każdym torze przez strefę księżyca albo planety - także ręcznym.
4. `7`, `N` (albo zapłon ręcznie). Zapłon nigdy nie wychodzi idealnie, a tor przez Perłę jest bardzo czuły.
5. **Zaraz po zapłonie** `M` → **"Korekta"**: przed przelotem planista poprawia cały tor naraz (przelot i dalszą drogę do celu),
   zwykle kilka m/s. Wykonaj ją, zanim wlecisz w strefę Perły - później ta sama poprawka kosztuje więcej.
6. Dalej jak w 3.5: po wyjściu ze strefy Modrej jeszcze jedna "Korekta", przylot i hamowanie.

Wskazówka: Perła obiega Modrą w 3,2 h - przy niektórych oknach nie ma dobrego przelotu ("brak dobrego przelotu w tym oknie startowym").

---

## 3.17. Iskra, Grom i Szron - dalej tylko z asystą

> **Po co:** trzy nowe ciała, do których lot wprost jest drogi albo bardzo długi, a przelot obok innej planety robi część pracy
> za silnik ([1.17](01_fizyka_orbitalna.md#117-asysta-przy-planecie-iskra-i-szron)). Najłatwiej: menu → **"Misja: Iskra (asysta Żaru)"**
> albo **"Misja: Szron (asysta Gromu)"** - start z orbity Modrej, `J` leci całość z asystą.

| Ciało | Gdzie | Grawitacja | Uwagi |
|---|---|---|---|
| **Iskra** | 12 mln m od Zorzy (Modra: 40 mln m) | 2,5 m/s² | spieczona, bez powietrza; statek nadlatuje szybko - hamowanie drogie |
| **Grom** | 160 mln m | 12,5 m/s² | olbrzym w gęstej atmosferze; wylądować się nie da, służy jako "proca" |
| **Szron** | 450 mln m | 1,0 m/s² | lodowa, ciemno (daleko od gwiazdy); lot ok. 11-17 dni gry |

Koszt z orbity Modrej 45 km (pomiar autopilota, `tests/space_tests.cpp`) - ile paliwa zostaje **na orbicie celu**:

| Cel | Wprost | Z asystą | Zysk | Czas lotu |
|---|---|---|---|---|
| Iskra | - | - (przez Żar) | **ok. +450 m/s** | ok. 15 h wprost, 13 h lotu z asystą (start po oknie) |
| Szron | - | - | planista odmawia asysty Gromu (w pełnej grawitacji droższa) - autopilot leci wprost | ok. 26 dni |

Asysta oszczędza paliwo, ale **wydłuża lot** - jak w prawdziwych misjach (sondy do Merkurego krążą latami między Wenus i Ziemią).

### Ręcznie

1. Orbita parkingowa Modrej (0°), `Tab` = Iskra albo Szron.
2. `M` → **"Asysta"** - planista sam sprawdzi Perłę i planety po drodze i wybierze najtańszy przelot. Komunikat:
   *"Asysta Żaru: 828 m/s zamiast 1136 m/s (zapłon + hamowanie), lot 21 h"*. Okna: na Iskrę zaraz po starcie gry (ok. 3 h), na Szron
   po ok. 8 h - potem następne.
3. Zapłon (`7`, `N`). Na mapie przy planecie przelotu podpis "asysta -843 m/s" (Iskra: przelot **hamuje** - tor ma zejść w stronę
   Zorzy) albo "asysta +597 m/s" (Szron: Grom wyrzuca statek dalej).
4. **Korekty są tu ważniejsze niż zwykle.** Po wyjściu ze strefy Modrej "Korekta" (zachowuje przelot), w połowie drogi do planety
   przelotu jeszcze jedna, i ostatnia zaraz po wejściu w jej strefę. Przelot 36 km nad Żarem zmienia prędkość o 850 m/s - błąd
   perycentrum o kilka kilometrów to setki m/s przy celu.
5. Po wyjściu ze strefy planety przelotu: "Korekta" jak w 3.5, przylot i hamowanie.

Uwaga na stronę przelotu: ten sam przelot 36 km nad Żarem, ale z drugiej strony planety, **przyspiesza** zamiast hamować. Autopilot
pamięta stronę z planu (`FlybyInfo::turn`); patrz na znak w podpisie "asysta".

## 3.18. Pełna grawitacja - co widać w locie

Statek czuje wszystkie ciała naraz ([1.15](01_fizyka_orbitalna.md#115-pełna-grawitacja-metoda-enckea)). W praktyce:

- **Mapa pokazuje prawdziwy tor** - policzony krokami ze wszystkimi ciałami, a nie wzorem jednej orbity.
- **Guzik "Asysta" mówi prawdę o pełnej grawitacji.** Porównuje przelot z asystą i wprost w tym modelu, w którym lecisz, razem z korektami. Na Rdzę
  (przez Perłę) i na Szron (przez Grom) odpowie, że asysta się nie opłaca; na Iskrę przez Żar oszczędza ok. 1000 m/s.
- **Ap i Pe na HUD powoli pływają**, nawet bez silnika: to orbita chwilowa, a gwiazda i księżyce ją zmieniają. Przy Modrej o metry na obieg, przy Popiele o kilometry na minutę.
- **Plan "O" uwzględnia zaburzenia** (komputer liczy na stożkowych, a potem dopracowuje zapłon w pełnym modelu). Dlatego zapłon na Rdzę to ok. 472 m/s, a nie 468: Modra
  przyciąga statek jeszcze za granicą swojej strefy.
- **Korekty bywają większe** niż w dawnym modelu - zwłaszcza przy asyście Perły (przelot daje inny zysk niż na stożkowych, korekta ok. 25 m/s).
- **Iskra ma małą strefę** (270 km), a pływy gwiazdy są przy niej silne: po hamowaniu orbita bywa wydłużona i potrzebny jest drugi, krótki zapłon.

## 3.19. Misja: punkt L1 (Modra - Perła)

> Start na orbicie Modrej (48 km). Cele: **dolot do L1** (bliżej niż 25 km, wolniej niż 10 m/s względem punktu) i **10 minut w L1**
> bez przerwy. Fizyka: [1.19](01_fizyka_orbitalna.md#119-punkt-lagrangea-l1).

Pod listą celów HUD pokazuje odległość i prędkość względem L1 oraz czas w punkcie (zielone - jesteś w nim). Na mapie żółty znacznik
"L1" przy Perle, a po zaplanowaniu przelotu drugi - tam, gdzie punkt będzie w chwili przylotu.

1. `O` - planista liczy przelot: dwa zapłony (ok. 330 + 120 m/s), lot ok. 40 min. `N` wykonuje oba (albo sam, jak przy Hohmannie).
2. Po drugim zapłonie jesteś zwykle kilkanaście km od punktu i kilka m/s od jego prędkości - cel 1 zaliczony.
3. **Utrzymanie.** L1 jest niestabilny - po kilkunastu minutach statek zaczyna odpływać coraz szybciej. Przy punkcie `O` planuje
   korektę: zapłon za 40 s, po którym wrócisz do L1 za kwadrans. Rób ją, gdy odległość rośnie (np. co 10 minut, przyspieszając czas
   między korektami). Pierwsza korekta ok. 15 m/s, następne ok. 1-2 m/s.
4. Ręcznie: tryb cumowania (`V`) i silniczki manewrowe - leć "pod prąd" odchylenia, aż prędkość względem L1 spadnie poniżej 1 m/s.

`J` - autopilot robi całą misję (przelot, wyrównanie, korekty co 10 minut). Zużywa ok. 465 m/s.

