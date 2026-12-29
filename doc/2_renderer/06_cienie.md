# Cienie: mapy głębokości, kaskady i filtr PCF

## W skrócie

Cień to pytanie: „czy między tym punktem a światłem coś stoi?”. Silnik rysuje scenę jeszcze raz z punktu widzenia światła, zapamiętuje samą
głębokość i porównuje z nią każdy oświetlany punkt. Słońce ma cztery takie mapy (kaskady) o rosnącym zasięgu, a cztery wybrane lampy
dzielą się jednym atlasem.

Pliki: `render/renderer_shadow_pass.cpp` (nagrywanie), `render/sun_shadow_cascades.*` i `render/local_shadows.*` (matematyka bez Vulkana,
test `shadow_math_tests`), `render/shadow_layout.h` (rozmiary), `shared/shadows/*.slang` (odczyt). Cienie ze śledzenia promieni to
[osobny rozdział](09_sledzenie_promieni.md).

## Problem

Mapa cieni ma skończoną liczbę tekseli. Z tego biorą się wszystkie kłopoty:

* jedna mapa na całą wyspę daje przy nogach bohatera teksel wielkości metra - cień z klocków;
* powierzchnia trafia w teksel, którego głębokość zmierzono obok, więc zacienia samą siebie w paski (**shadow acne**);
* za duża poprawka na paski odkleja cień od obiektu (**peter panning**);
* gdy kamera się porusza, teksele wypadają w innych miejscach świata i brzeg cienia drży.

## Jak działa

### 1. Porównanie głębokości

Punkt świata rzucamy macierzą światła: `x, y` to miejsce na mapie, `z` to jego odległość od światła. Jeśli mapa ma w tym miejscu mniejszą
głębokość, coś stoi bliżej światła, więc punkt jest w cieniu.

### 2. Kaskady słońca

Zasięg cieni dzielimy na 4 przedziały wzdłuż wzroku. Granice liczy *Practical Split Scheme*:

```
c_log[i] = near * (far / near)^(i/4)            każda kaskada ma podobną ostrość na ekranie
c_uni[i] = near + (far - near) * i/4            równe kawałki
granica  = λ * c_log + (1 - λ) * c_uni          λ = splitLambda (ustawia gra)
```

Sam podział logarytmiczny daje pierwszej kaskadzie kilka metrów, równomierny - za mało szczegółów z bliska. `λ` pozwala wybrać punkt pomiędzy.

Dla każdego przedziału (`SunShadowCascades::aim`):

1. **Kula, a nie prostopadłościan.** Wycinek bryły widzenia opisujemy kulą. Kula nie zmienia rozmiaru, gdy kamera się obraca, więc teksel ma stale tę
   samą wielkość w świecie. Promień zaokrąglamy do 1/16, żeby drobne błędy obliczeń nie zmieniały skali.
2. **Przyciąganie do siatki tekseli.** Środek mapy przesuwa się tylko o całe teksele. Brzeg cienia trafia wtedy zawsze w te same punkty świata
   i nie drży podczas ruchu.
3. **Zakres z tego, co widać.** Kamera wysoko nad terenem nie widzi nic w pierwszych 200 m. Renderer mierzy najbliższą i najdalszą widoczną geometrię
   (`setVisibleRange`) i tylko ten odcinek dzieli na kaskady. Zmiana jest wygładzana w czasie, a duży skok (ponad 50%) przyjmowany od razu.

Kierunek słońca zmienia się płynnie, bez zaokrąglania. Zaokrąglony kierunek dawałby nieruchome brzegi, ale cały cień przeskakiwałby co chwilę.

### 3. Światła lokalne: jedna tekstura na cztery lampy

Reflektor to jeden widok perspektywiczny w swojej ćwiartce atlasu (1024 x 1024). Lampa punktowa świeci we wszystkie strony, więc jeden widok
nie wystarcza:

Światło punktowe świeci we wszystkie strony, więc jeden widok perspektywiczny (nawet 120 stopni) obejmuje
tylko część otoczenia - cień od nisko zawieszonego światła (ognisko) urywał się po kilku jednostkach.
Każde światło punktowe dostaje więc **kostkę**: 6 widoków po 90 stopni (+X, -X, +Y, -Y, +Z, -Z) narysowanych
w kafelkach 3x2 swojej ćwiartki atlasu świateł lokalnych. Shader nie potrzebuje 6 macierzy: wybiera ścianę
po osi, wzdłuż której kierunek światło -> punkt jest najdłuższy, i liczy współrzędne jak `lookAt` + `perspective`
(głębokość `F/(F-n) - F*n/((F-n)*d)`). Koszt: 6 przebiegów cieni na światło punktowe (każdy z własnym cullingiem),
rozdzielczość ściany = 1/6 ćwiartki. Kod: `pointShadowFaceMatrix` w `renderer_shadow_pass.cpp`,
`projectPointShadow` w `shared/shadows/shadow_projection.slang`.

Która lampa dostaje miejsce (`LocalShadowSlots`): najpierw wyższy `LightComponent::shadowPriority`, potem bliższa punktowi
`Renderer::setShadowFocus` (bohater albo kamera). Lampa, która już ma miejsce, liczy się o 25% zasięgu bliżej, żeby dwie podobne lampy nie wyrywały
go sobie co klatkę. Zmiana nie jest nagła: stary cień gaśnie przez 0,3 s i dopiero wtedy ćwiartkę przejmuje następna lampa.

### 4. Bias i przesunięcie wzdłuż normalnej

Dwie poprawki, obie liczone **w tekselach kaskady**, a nie w metrach (`shadow_projection.slang`):

* *normal offset*: punkt odsuwa się od powierzchni o 1,5-4 teksele, tym więcej, im płasko pada światło;
* *bias głębokości*: porównywana głębokość maleje o 0,6 + 0,6 · tan(kąta padania) teksela.

Rozmiar teksela wynika z macierzy (`2 / (długość jej wiersza x rozmiar mapy)`), więc jedna para liczb działa w każdej kaskadzie i w każdej grze.
Stały bias w metrach trzeba by stroić osobno dla każdej z nich.

### 5. PCF: miękki brzeg

Uśredniamy **wyniki porównań**, a nie głębokości: średnia głębokość wazonu i ściany za nim nie znaczy nic. Sampler porównujący robi to sprzętowo dla
kwadratu 2 x 2, więc jeden odczyt to cztery porównania (`shadow_filter.slang`):

| Preset | Słońce blisko | Słońce daleko | Lampy | Kaskady | Lampy z cieniem |
|---|---|---|---|---|---|
| Wyłączone | - | - | - | 0 | 0 |
| Niskie | 1 odczyt | 1 odczyt | 9 | 2 | 1 |
| Średnie | 4 (namiot 3 x 3) | 4 | 9 | 3 | 2 |
| Wysokie | 9 (wagi 1-2-1) | 4 | 9 | 4 | 4 |

Rozstaw próbek w cieniu lampy rośnie z odległością od niej (0,75 → 2 teksele), więc cień z dala od rzucającego jest miększy. To przybliżenie, a nie prawdziwy
półcień: ten daje [śledzenie promieni](09_sledzenie_promieni.md).

### 6. Szwy i koniec zasięgu

Ostatnie 10% kaskady miesza się z następną (inaczej widać linię, za którą cień nagle traci ostrość). Na ostatnich 15% całego zasięgu cień
słońca zanika, a cień lampy - na ostatnich 20% jej zasięgu. Gdy słońce jest przy samym horyzoncie, cienie gasną razem z nim.

## Implementacja

Jedna **tablica tekstur** głębokości `D32`, 2048 x 2048, 5 warstw: 0-3 to kaskady, 4 to atlas 2 x 2 lamp. Razem ok. 80 MB; osobna mapa
2048² w czterech warstwach dla każdego z 16 świateł zajęłaby ponad 1 GB.

Kolejność pracy w klatce:

1. CPU wybiera światła i liczy macierze.
2. `JobSystem` odrzuca casterów osobno dla każdej kaskady i lampy. Zostają obiekty, które mogą rzucić cień **na coś widocznego**: porównujemy je z obszarem
   odbiorców (`CascadeReceivers` - otoczka wycinka widoku, zaczynająca się od 90% poprzedniej kaskady, bo tam zaczyna się mieszanie).
3. Lista idzie do karty seriami instancji. Pełne bryły w ogóle nie mają shadera pikseli, a liście mają go tylko dla testu alfy.
4. Teren rzuca cień osobnym potokiem `terrain_shadow` - tą samą teselacją i funkcją wysokości, co na ekranie.

`depthClamp` (obiekt przed bliską płaszczyzną zostaje spłaszczony, a nie ucięty) działa tylko dla kaskad: w rzucie równoległym nic nie psuje, w perspektywie
lampy zniekształca trójkąty.

Dalekie kaskady co drugą klatkę (`SunShadowCascades::tryReuse`): dwie ostatnie z czterech kaskad (przy mniejszej liczbie
kaskad - sama ostatnia) obejmują duży obszar, a przy małym ruchu kamery ich zawartość prawie się nie zmienia. Mapa zostaje
z poprzedniej klatki (bariera zachowuje zawartość warstwy), jeśli nowi odbiorcy, rzuceni STARĄ macierzą, mieszczą się
w starym kwadracie mapy, w starej otoczce odbiorców poszerzonej o `kReuseMargin` + 8 tekseli i nie sięgają głębiej, a
słońce obróciło się o mniej niż ok. 0,1°. Żeby to się udawało przy ruchu kamery, świeżo rysowana daleka kaskada bierze
casterów z takim samym zapasem (`ShadowCullTask::extraMargin`, `depthSlack`). Obie rysują się na zmianę, więc klatki
kosztują po równo. Co `ENGINE_SHADOW_FAR_INTERVAL` klatek (domyślnie 2, 1 = zawsze świeże) kaskada jest rysowana od nowa.
Profiler: "kaskady z poprzedniej klatki (procent)" - udział wszystkich kaskad.

## Dlaczego tak

| Rozwiązanie | Zaleta | Wada |
|---|---|---|
| bryły cienia (stencil shadow volumes) | idealnie ostry brzeg, brak tekseli | wypełnia ogromne powierzchnie ekranu, nie obsługuje liści z alfy, brak miękkich krawędzi |
| jedna mapa z odkształceniem perspektywy (PSM, TSM) | jedna mapa zamiast czterech | jakość zależy od kąta kamery, cienie „pływają” |
| **kaskady + PCF** | przewidywalna jakość, dobrze odrzuca się obiekty | geometria rysowana do 4 razy |
| wariancyjne mapy cieni (VSM, EVSM) | filtruje się jak zwykłą teksturę | światło przecieka tam, gdzie nakładają się dwa cienie; więcej pamięci |
| wirtualne mapy cieni | ostrość co do piksela | własne stronicowanie pamięci - materiał na osobny silnik |
| śledzenie promieni | dokładne, cień każdej lampy, prawdziwy półcień | wymaga karty z ray query |

Kaskady wygrały, bo problemy mają znane i naprawialne lokalnie, a każda z powyższych poprawek to kilka linii do przeczytania. Dwie decyzje pochodzą z pomiarów:

* **dalekie kaskady co drugą klatkę** - to najdroższe mapy (obejmują najwięcej obiektów), a zmieniają się najmniej;
* **zawsze 9 próbek przy lampach** - zejście do 4 dało różnicę mniejszą od szumu pomiaru, a gorszy półcień.

## Koszt i ograniczenia

* Koszt to głównie liczba **obiektów i tekseli z testem alfy**, a nie liczba próbek.
* Cztery lampy z cieniem naraz; pozostałe świecą przez ściany.
* Ściana kostki lampy ma 1/6 jej ćwiartki, więc cień dużej lampy jest wyraźnie mniej ostry niż cień reflektora.
* PCF nie zna rozmiaru źródła światła: wysoki słup ma tak samo miękki cień przy podstawie, jak na końcu.

## Zobacz sam

1. `SHADOWS_RENDER_DEBUG=1 ./bin/07_shadows_example`, podgląd 11 (kaskady) i 14 (same mapy cieni).
2. `ENGINE_SHADOW_FAR_INTERVAL=1` oraz domyślne 2: porównaj sekcję „cienie” w `ENGINE_GPU_PROFILE=1`.
3. `ENGINE_SHADOW_RECEIVER_CULL=0` - ile dodatkowych obiektów trafia do map?
4. Ćwiczenie: ustaw w `shadow_projection.slang` przesunięcie i bias na 0. Obejrzyj paski, potem przywracaj po jednej poprawce.

Literatura: F. Zhang i in., *Parallel-Split Shadow Maps* (2006); M. Valient, *Stable Rendering of Cascaded Shadow Maps* (ShaderX6).

---

← [PBR: jak powierzchnia odbija światło](05_pbr.md) · [Spis treści](../README.md) · [Światło otoczenia: niebo, odbicia i GTAO](07_swiatlo_otoczenia.md) →
