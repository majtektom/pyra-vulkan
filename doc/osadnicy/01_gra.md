# 10_settlers — Osadnicy (gra przykładowa)

`examples/10_settlers` to pełna gra strategiczna w stylu klasycznych „Osadników”,
zbudowana na silniku. Jest zarazem największym testem integracyjnym: pokazuje
ekonomię, transport, walkę, AI, mgłę wojny, zapis gry i debugowanie.

Opis techniczny algorytmów znajduje się w
[Algorytmy i struktury danych w 10_settlers](02_algorytmy.md): Dijkstra i cache z wersją
grafu, rezerwacje transportu, automaty jednostek, kroki symulacji, uchwyty
z generacją, rozpychanie i szukanie w pobliżu na silniku fizyki, terytorium, przyrostowa mgła i planista AI.

Podział kodu po refaktoringu, zastosowanie SOLID i instrukcja rozszerzania:
[Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry](03_architektura_ekonomii.md).

Uruchamianie:

```bash
./bin/10_settlers_example
```

Uruchamiaj z katalogu głównego repo — gra czyta `assets/` względem katalogu
bieżącego. Szczegóły budowania: [Budowanie, testy i wdrażanie](../6_praktyka/01_budowanie.md).

---

## Ekonomia i produkcja

Gospodarka opiera się na **łańcuchach produkcji** (12 towarów):

| Łańcuch | Produkcja |
|---|---|
| drewno | drwal → tartak (kłody → deski, materiał budowlany) |
| kamień | kamieniarz, kopalnia kamienia |
| żywność | farma → młyn → piekarnia (zboże → mąka → chleb), rybak, myśliwy |
| metal | kopalnie węgla i rudy (w górach, zjadają żywność) → huta (żelazo) → kuźnia (broń) |
| las | leśniczy sadzi las |

Myśliwy poluje **tylko w lesie** — potrzebne jest co najmniej **5 dojrzałych drzew obok siebie**
(w promieniu 18 jednostek). Poza lasem nie ma zwierzyny, więc myśliwy nie produkuje mięsa.

Zamek zapewnia limit 30 osób, a każdy ukończony dom dodaje 15 miejsc
(łącznie najwyżej 500 na stronę). Koszary szkolą mieczników i łuczników (ręcznie
albo **Auto-rekrutacją** z ustawioną proporcją). Rekrutacja nie tworzy nowych
ludzi: koszary biorą **wolnego osadnika**, czekają, aż dojdzie, pobierze broń
i racje żywnościowe, i wtedy zamieniają go w żołnierza. Bez wolnych osadników
kolejka czeka. Wieże poszerzają terytorium i strzelają do wrogów.

### Statystyki (F2)

Okno **Statystyki** ma zakładki: **Ludność**, **Budynki**, **Gospodarka**,
**Wojsko**. Pokazuje bieżące liczby (ludność i limit, osadnicy/wolni/pracownicy/
tragarze, wojsko, budynki z rozbiciem na typy, zapasy towarów, straty i zabici)
oraz wykresy w czasie. Historia próbek jest zbierana co 30 s gry i zapisywana
w całości razem z grą (bez limitu czasu). Silnikowe `GuiTabs` odpowiada za zakładki.

### Flagi, drogi i tragarze

* Warsztat odkłada towary na **fladze** przed wejściem (najwyżej 8). Gdy nikt
  ich nie odbiera, produkcja staje.
* Drogi łączą budynki z magazynami i przyspieszają marsz.
* Wolni tragarze (wspólna pula) niosą towar całą trasą z warsztatu do
  najbliższego magazynu z miejscem, a w drugą stronę — materiały z magazynu na
  place budowy i koszt szkolenia do koszar.
* Budowa i szkolenie postępują w miarę dostaw.
* Dostawa może wziąć towar prosto z flagi warsztatu (np. deski z tartaku na
  budowę) — działa nawet przy pełnych magazynach.

Liczbę tragarzy ustawia się w oknie **Gospodarka** (I) → zakładka **Transport**
przyciskami −/+ albo trybem Auto.

Zaznaczony warsztat można **uśpić** w oknie **Akcje**: przestaje produkować
i zwalnia pracownika do innych zadań. Nad uśpionym budynkiem pojawia się ikonka
księżyca z napisem „uśpiony”. Po wybudzeniu pracownik wraca do budynku,
a produkcja rusza od nowa. Okno Akcje pokazuje tylko działania sensowne dla
danego budynku (np. „Uśpij” tylko dla warsztatów z pracownikiem, „Wyprowadź
załogę” tylko dla wieży z załogą) i dopasowuje wysokość do ich liczby.

### Limity zapasu

W oknie **Gospodarka** (I) → zakładka **Towary** każdy towar ma **limit zapasu** (−/+). Domyślnie limitowane
są surowce, półprodukty, żywność, deski i broń: deski 40, broń 40, drewno 40,
kamień 60, zboże/mąka/węgiel/ruda/żelazo po 20, żywność po 40. Powyżej limitu
tragarze nie wnoszą towaru do magazynu, więc magazyny nie zapychają się jednym
towarem, a warsztat z pełną flagą czeka, aż ktoś zużyje jego wyroby.

Do finansowania dostaw służą zapasy magazynów oraz dostępne towary na
połączonych flagach (`spendable`, `fundOrder`). Zamek i Magazyn mieszczą
po 200 towarów, więc Magazyny warto stawiać blisko produkcji. Okno Gospodarka
ma zakładki **Towary** (limity), **Magazyny** (zapełnienie), **Transport**
(tragarze, kolejki) i **Warsztaty** (braki dróg/pracowników, przestoje). Ogólne
statystyki i wykresy są w osobnym oknie F2, żeby nie dublować widoków.

---

## Walka i terytorium

* Komputerowy przeciwnik rozbudowuje osadę i wysyła fale ataku.
* Fala AI kończy się sukcesem, gdy zniszczy budynek wroga albo zdobędzie wieżę.
  Po nieudanej fali AI odkłada większą armię na następną (kara rośnie o 3,
  ale wymagana armia nie przekracza połowy ludności frakcji).
* Osadnicy nie walczą: gdy w pobliżu pojawi się wrogie wojsko, porzucają pracę i
  uciekają pod najbliższą wieżę albo do zamku. Reagują, gdy są w zasięgu ataku wroga:
  łucznik strzela z dystansu (ok. 55 j.), miecznik dopiero z bliska; żołnierze w wieżach
  nie liczą się jako zagrożenie polowe. Jeśli schronienie jest atakowane (także z dystansu),
  szukają innej wieży lub zamku dalej od wroga; gdy takiego nie ma - uciekają w pole.
  Tłok pod wieżą nie blokuje ucieczki: bliskość ściany też liczy się jako dotarcie do schronienia.
  Wieże i zamki nie strzelają do cywilnych osadników na ich własnym terytorium - tylko do
  żołnierzy albo osadników, którzy weszli na ziemię niczyją lub wroga.
* Obrońca na **własnym terytorium** dostaje o 17,5% mniej obrażeń; na ziemi wroga
  walczy bez tego bonusu.
* Po wybiciu tragarzy warsztat z pełną flagą oddaje jednego pracownika do puli
  tragarzy - transport rusza bez burzenia budynków. Nadmiar tragarzy wraca później
  do warsztatów sam.
* Naprawa bierze deski z magazynów, a gdy ich tam nie ma - z wolnych desek na
  flagach połączonych drogami. Jeśli brakuje wolnych osadników, naprawę może
  przejąć pracownik warsztatu z pełną flagą (i tak nie produkuje).
  Naprawiane są również małe rzeczywiste uszkodzenia. Końcówki błędów obliczeń
  poniżej 0,01 PŻ są wyrównywane do pełnego zdrowia, także przy wczytaniu
  starszego zapisu; nie wymagają dodatkowej deski.
* Wygrywa ten, kto zniszczy wrogi zamek.
* Wieża przy granicy odbiera wrogowi pas ziemi (granica wypada w połowie
  nakładania się zasięgów). Budynki na przejętym terenie płoną, a zdobywca
  zastaje **łup**: połowę kosztu budowy każdego spalonego budynku (z placu budowy -
  połowę dowiezionych materiałów) i w całości jego zapasy (towary wejściowe
  warsztatu, zapas magazynu, towary z wrogich flag). Drogi i flagi wroga leżące
  w całości na przejętym terenie **przechodzą na zdobywcę** (drogi przecinające
  nową granicę znikają), a łup trafia na te flagi - wystarczy jedną drogą połączyć
  przejętą sieć z własną, a tragarze zaniosą go do magazynu (AI robi to sama).
  Nowa flaga z łupem powstaje tylko, gdy w pobliżu nie ma miejsca.
* Wieża strzela tylko wtedy, gdy ma **załogę** (do 3 żołnierzy). Wolni
  żołnierze obsadzają puste wieże sami; PPM na własnej wieży wysyła zaznaczonych.
* Wrogiej wieży się nie burzy — **szturmuje się ją** (PPM): obrońcy wychodzą do
  walki, a żołnierz, który wejdzie do pustej wieży, przejmuje ją razem
  z otaczającym terenem.
* Po zwycięstwie przycisk **Graj dalej** przełącza w wolną grę — osadę można
  rozbudowywać bez końca (zapis też działa).

---

## Mgła wojny

* Teren poza zasięgiem wzroku twoich ludzi jest czarny, dopóki go nie odkryjesz.
* Odkryty, ale bez zwiadu — przyciemniony: widać teren i zapamiętane budynki
  wroga, nie widać jego wojska.
* Najdalej widzą łucznicy, wieże i zamek.
* Teren, roślinność, budynki, morze i minimapa są przyciemniane tą samą teksturą
  widoczności.
* Komputer też gra w mgle: zna tylko teren odkryty przez swoich ludzi, wysyła
  zwiadowcę (łucznika), rozbudowuje się w stronę znanych lasów i skał, a falę
  ataku kieruje dopiero na budynek, który już zobaczył.
* Po zakończeniu gry mgła wojny znika na stałe: cała mapa jest widoczna także
  po kliknięciu **Oglądaj mapę** i w wolnej grze po **Graj dalej**.

Implementacja: [Mgła: odległościowa, wolumetryczna i mgła wojny](../3_swiat/07_mgly.md).

---

## AI

AI **nie ma listy budowy**. Co kilka sekund czyta te same statystyki co gracz
(braki towarów, przestoje, zapasy, ludność) i stawia to, czego brakuje, pilnując
proporcji warsztatów:

* 1 tartak obsługuje 4 drwali,
* 1 leśniczy wystarcza na 3 drwali,
* 1 młyn na 3 farmy.

Najpierw pilnuje rdzenia gospodarki: drwal, tartak, kamieniarz (jeśli na jeden
nie ma miejsca, próbuje następnego). Wieżę poszerzającą teren stawia dopiero,
gdy ma własne źródło kamienia — wcześniej potrafiła zjeść startowy kamień
i AI nie miało za co postawić kamieniarza ani tartaku. Wyczerpanych
kamieniarzy burzy. Gra na tych samych zasadach co gracz — bez darmowych
surowców. Decyzje AI można śledzić w logu `[ai]` (`SETTLERS_AILOG=1`).

---

## Sterowanie

| Wejście | Działanie |
|---|---|
| WSAD / krawędź ekranu | kamera |
| Q/E / środkowy przycisk | obrót |
| kółko myszy | zoom |
| LPM | zaznaczanie (ramka) |
| PPM | ruch / atak |
| Ctrl+PPM | marsz bojowy |
| 1–9 | budowa |
| T | droga |
| R | obrót budynku |
| Del | zburzenie / usunięcie flagi |
| Tab | całe wojsko |
| I | gospodarka |
| M | muzyka |
| F1 | pomoc |
| Esc | pauza |

Padem: lewa gałka prowadzi kursor, prawa przesuwa kamerę, `A` to LPM, `X` — PPM, `B` — anuluj, `LB`/`RB` — obrót, `RT`/`LT` — zoom, `Y` — droga.
Całą listę pokazuje w grze przycisk `View`.

Budowanie: dolny pasek z ikonami budynków pogrupowanymi tematycznie. Po
najechaniu pojawia się karta z opisem i kosztem.

Menu główne i pauza mają okna **Ustawienia** (muzyka/efekty, głośności,
rozdzielczość, pełny ekran, VSync, synchronizacja GPU-CPU, limit FPS, cienie,
mgła liniowa — zapis w `save/settlers_settings.json`) oraz **Sterowanie** z pełną
listą klawiszy.

---

## Zapis i wczytywanie

* **Zapis**: F5 albo przycisk w menu pauzy otwiera listę slotów. Wybierz istniejący zapis i kliknij
  **Zapisz** (nadpisze go) albo **Nowy zapis** (utworzy nowy plik z datą i godziną).
* **Wczytanie**: F8 albo przycisk w menu głównym / pauzie otwiera listę zapisów. Wybierz slot i kliknij
  **Wczytaj**.
* Pliki: `save/settlers_save_RRRRMMDD_GGMMSS.json`. Starszy `save/settlers_save.json` jest pokazywany
  jako **Szybki zapis**.
* Lista pokazuje nazwę, czas gry i poziom trudności; kółko myszy przewija listę.

Zapis zawiera:

* ziarno mapy (z niego odtwarza się teren, lasy i skały),
* listy budynków, jednostek, flag, dróg i zleceń transportu,
* stan obu stron i zmiany w surowcach mapy,
* stan generatora losowego.

Zapis pozwala kontynuować stan gospodarki i jednostek. Nie zachowuje pocisków
ani efektów, a dane pochodne są odtwarzane, więc nie gwarantuje identycznego
przebiegu klatka po klatce. Szczegóły serializacji i jej testu: [Algorytmy i struktury danych w 10_settlers](02_algorytmy.md).

---

## Czas, tryby i debugowanie

* Prędkość czasu: **[** i **]** (x1, x2, x4, x8, x16, x24) albo przycisk
  w menu pauzy.
* W menu głównym **Pokaz: AI kontra AI** — komputer gra za obie strony,
  a gracz ogląda (domyślnie x4).
* **F3** przełącza tryby debug: 1 — ścieżki, cele, stany jednostek, wejścia
  budynków, panel statystyk; 2 — dodatkowo siatka kolizji wokół kamery.
* **F9** zrzuca do konsoli pełny stan zaznaczonych i zawieszonych jednostek.
* `SETTLERS_DEBUG=1|2` włącza tryb debug od startu.
* Symulacja sama wykrywa zawieszone jednostki (log `[zawieszenie]`) i próbuje je
  odblokować.

Tryby testowe:

```bash
SETTLERS_AUTOPLAY=<sekundy> SETTLERS_SPEED=<mnożnik> ./bin/10_settlers_example
SETTLERS_UITEST=1 ./bin/10_settlers_example
```

`SETTLERS_AUTOPLAY` — AI gra za obie strony, stan w logu. `SETTLERS_UITEST=1`
wstrzykuje zdarzenia klawiatury/myszy i sprawdza picking, budowanie,
zaznaczanie i rozkazy; kończy się linią `koniec, błędów: N`.

Pełna lista zmiennych: [Budowanie, testy i wdrażanie](../6_praktyka/01_budowanie.md).

---

## Kod i architektura

Kod jest podzielony na:

* `World` (`settlers_world.h`, pliki `world_*.cpp`) — **symulacja** bez wejścia
  i GUI: jednostki, budynki, drogi, transport, ekonomia, walka, AI, mgła,
* `Transport` (`transport*.cpp`) — adapter tras, finansowanie, przydział
  i automat tragarza; operuje na danych `World`,
* `AiPlanner` (`ai_*.cpp`) — koordynacja, decyzje gospodarcze, lokalizacja
  budynków, zwiad i wojsko,
* `ProductionPlanner` — reguły produkcji; `StockView`/`StockLedger`
  (`stock_ledger.h`) to cienka polityka do silnikowego księgowania zapasów,
  a `RoadNetwork`, `Crowd` i `StatsTracker` są już w silniku,
* `SettlersApp` (`settlers_app.h`, pliki `app_*.cpp`) — **prezentacja**: silnik,
  kamera, HUD, menu, dźwięk, zapis, debug, testy.

Zasada podziału: decyzje gospodarcze należą do świata, obsługa ekranu do
aplikacji. `simulate` i `present` rozdzielają częstotliwość aktualizacji,
ale `World` nadal korzysta z `Engine`, encji i siatek. Obecne autoplay i UITEST
uruchamiają aplikację z oknem i Vulkanem; nie są osobnym trybem headless.

Mapa plików i kolejność czytania: komentarz na początku
`examples/10_settlers/main.cpp`; opisy klas w `settlers_world.h` i
`settlers_app.h`.

Powiązane moduły silnika:

* [Nawigacja i AI: NavGrid (A*)](../5_gra/04_nawigacja_i_tlum.md) — `NavGrid`, A*, regiony,
* [Teren: quadtree, LOD, zszywanie, splatting](../3_swiat/01_teren.md) — teren, raycast, splatting,
* [GUI i HUD](../5_gra/01_gui.md) — HUD, minimapa, `GuiToolbar`,
* [Dźwięk: efekty, 3D i muzyka](../5_gra/03_audio.md) — efekty 3D i muzyka,
* [ECS-lite: encje, komponenty, scena i systemy](../1_podstawy/04_ecs_scena.md) — encje i systemy.

---

## Zasoby i licencje

Muzyka (RandomMind) i efekty (Kenney) są na licencji **CC0** — szczegóły:
`assets/sound/settlers/CREDITS.md`.

---

← [O tej dokumentacji i o komentarzach w kodzie](../6_praktyka/05_o_dokumentacji.md) · [Spis treści](../README.md) · [Algorytmy i struktury danych w 10_settlers](02_algorytmy.md) →
