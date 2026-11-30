# Szlak Orbitalny - dokumentacja

Gra o locie z wyrzutni na Modrej, przez orbitę, do lądowania na Rdzy albo na Żarze, i z powrotem. Dokumentacja odpowiada na trzy pytania:

| Plik | Pytanie |
|---|---|
| [01_fizyka_orbitalna.md](01_fizyka_orbitalna.md) | **Jakie równania?** Grawitacja, orbity, manewry, silnik rakietowy, powietrze, obrót statku - wzory, co znaczą i liczby z tej gry; pełna grawitacja (1.15), przegląd metod liczenia ruchu z pomiarami (1.18), ruch planet w pełnej grawitacji - efemeryda (1.20) |
| [02_jak_dziala_gra.md](02_jak_dziala_gra.md) | **Gdzie to jest liczone?** Co robi silnik fizyki, a co wzór Keplera i metoda Encke'a, co dzieje się w każdej klatce, mapa plików i funkcji |
| [03_podrecznik_pilota.md](03_podrecznik_pilota.md) | **Jak latać?** Krok po kroku: start, orbita, zmiany orbity, przelot, korekty, hamowanie, lądowanie - co naciskamy, co to za manewr i dlaczego |

Chcesz od razu polecieć: w menu gry wybierz **"Samouczek: pierwsza orbita"** albo zacznij od [podręcznika pilota](03_podrecznik_pilota.md). Chcesz zrozumieć kod: czytaj po kolei.

## Uruchomienie

```bash
cmake --build build -j11
./bin/13_space_example        # z katalogu głównego repo
```

W grze `H` pokazuje sterowanie, `J` włącza autopilota całej misji (warto raz obejrzeć), `M` otwiera mapę.

## Najważniejsze pojęcia

| Pojęcie | Znaczenie |
|---|---|
| **Δv** (delta-v) | zmiana prędkości, którą daje zapłon [m/s]. "Waluta" lotów kosmicznych: każdy manewr kosztuje określone Δv, a paliwo daje ograniczony zapas |
| **Apocentrum (Ap)** | najwyższy punkt orbity |
| **Perycentrum (Pe)** | najniższy punkt orbity. Poniżej powierzchni = lecisz na zderzenie |
| **Prograd / retrogr.** | kierunek zgodny z lotem / przeciwny do lotu |
| **Normalna** | prostopadle do płaszczyzny orbity |
| **Radialna** | w płaszczyźnie orbity, prostopadle do lotu, od planety |
| **Węzeł manewru** | zaplanowany zapłon: kiedy, w którą stronę i o ile zmienić prędkość |
| **Strefa wpływu** | kula wokół planety, w której jej grawitacja dominuje; względem niej liczymy ruch, a planista - tylko z nią (stożkowe) |
| **Metoda Encke'a** | jak gra liczy ruch statku: stożkowa wzorem Keplera plus mała odchyłka od pozostałych ciał, całkowana krokami ([1.15](01_fizyka_orbitalna.md#115-pełna-grawitacja-metoda-enckea)) |
| **Okno startowe** | czas, w którym planety są ustawione tak, że przelot jest tani |
| **SAS** | stabilizacja: komputer sam ustawia i trzyma kierunek dzioba |
| **Bańka** | świat silnika fizyki, który porusza się razem ze statkiem (nazwa z kodu tej gry) |

Liczby w dokumentacji pochodzą z pomiarów na bibliotece `space_sim` (lot autopilota i lot prowadzony samymi wejściami gracza).
Po zmianie mas, silników albo planet część z nich się zmieni.
