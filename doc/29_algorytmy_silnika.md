# Jak działają najważniejsze algorytmy silnika

Ten rozdział łączy opisy API z ideami potrzebnymi do samodzielnego czytania
implementacji. Synchronizacja i zasoby Vulkan mają własne wyjaśnienie
w [27](27_vulkan_od_podstaw.md), a algorytmy gry w [28](28_settlers_algorytmy.md).

## 1. Ekstrakcja sceny: po co RenderPacket

**Problem:** kod gry operuje encjami i komponentami, a GPU potrzebuje buforów,
macierzy i materiałów. Renderer przeszukujący komponenty przy każdym przebiegu
powtarzałby pracę i znał szczegóły sceny.

**Rozwiązanie:** systemy sceny obliczają transformacje i zbierają dane do
`RenderPacket`. `RenderScene` grupuje te paczki, a `RenderView` niesie kamerę.
Przebiegi czytają przygotowaną reprezentację zamiast świata gry. To oddzielenie
modelu sceny od danych potrzebnych do rysowania, nie trwała kopia całego świata:
paczki nadal odwołują się do zasobów o określonym czasie życia.

Zasoby GPU mają właścicieli RAII: bufory to `VulkanBuffer`, a obrazy i samplery
`VulkanImage`/`VulkanSampler`. Potoki materiałów unieważnia
`MaterialSystem::invalidatePipelinesForShader`, a `collectGarbage` niszczy je
dopiero po potwierdzeniu wartości timeline. Dlatego kod nie używa już ręcznego
`vk::findMemoryType`/`createBuffer` ani `vkDeviceWaitIdle` w pętli — stara
wersja zasobu żyje do zakończenia klatek w locie (`kFramesInFlight = 3`).

Transformacja lokalna opisuje obiekt względem rodzica. Transformacja świata
powstaje jako `parentWorld × local`. Dlatego transformacje trzeba obliczyć
przed ekstrakcją, a hierarchia musi być bez cykli. Przestawienie kolejności
systemów może dać obraz z poprzednimi macierzami mimo poprawnej logiki gry.

Kod i API: [03_ecs_scena.md](03_ecs_scena.md),
[`engine/scene/`](../engine/scene/).

## 2. Równoległe zakresy i bufory na wątek

**Problem:** tysiące niezależnych obiektów można przetwarzać równolegle, ale
tworzenie zadania dla każdego obiektu oraz wspólny `push_back` są kosztowne
lub wymagają blokad.

[`JobSystem::parallelFor`](../engine/core/job_system.h) dzieli zakres na
kawałki. Atomowy licznik `next` przydziela każdy kawałek jednemu wykonawcy.
Do kolejki trafia ograniczona liczba pomocników, a wątek wywołujący również
przetwarza zakresy. Czekając na zakończenie, może wykonywać zadania z kolejki.
To ogranicza narzut i ryzyko zakleszczenia przy zagnieżdżonym `parallelFor`.

Przy ekstrakcji każdy wykonawca może dopisywać do własnej listy paczek.
Po zakończeniu listy są scalane. Rozmiar tablicy list musi wynosić
`threadCount() + 1`, bo `currentSlot()` rezerwuje ostatni slot dla wątku
wywołującego. Sam `const` obiektu ani równoległe odczyty nie czynią bezpiecznym
dopisywania do wspólnego wektora.

Zysk zależy od rozmiaru pracy; zbyt małe kawałki zwiększają narzut. Nie jest
to obietnica równoległego wykonania wszystkich systemów ECS ani nagrywania
wszystkich przebiegów Vulkan na wielu wątkach. API: [05](05_narzedzia_core.md).

## 3. Deferred, forward i koszt świateł

**Co to jest deferred?** Najpierw geometria zapisuje cechy powierzchni
(G-Buffer), a następny przebieg oblicza światło na podstawie tych cech.
**Po co?** Nie trzeba dla każdego nakładającego się nieprzezroczystego
trójkąta ponownie wykonywać pełnego oświetlenia — po ustaleniu widocznej
powierzchni oświetlamy piksel.

Ten silnik zapisuje albedo/metaliczność, normalną/chropowatość, AO/emisję
i głębokość w układzie kamery (28 B na piksel). Deferred odtwarza z głębokości
pozycję świata, potem `SurfaceData`, i wywołuje wspólne `shadeSurface`.
Głębokość jest w 32-bitowym floacie, bo mała precyzja RGBA16F przy dużych
współrzędnych powodowała błędy cieni (dawniej cała pozycja w RGBA32F - 16 B).

**Koszt rośnie z liczbą świateł, które sięgają piksela** - dlatego światła są
w klastrach (clustered shading). „Jeden przebieg” nie znaczy „stały koszt
niezależny od świateł”: bez klastrów każdy piksel liczyłby pętlę po wszystkich
256 światłach, choć zwykle sięga go kilka.

**Klastry.** Bryłę widzenia kamery tniemy na 16 x 9 kafli ekranu i 24 plastry
głębokości - razem 3456 pudełek. Plastry rosną wykładniczo z odległością
(`z_i = near * (far/near)^(i/24)`), więc każdy ma podobny rozmiar na ekranie
i w głąb. Raz na klatkę compute (jeden wątek na pudełko) sprawdza każde światło
lokalne: czy jego kula zasięgu przecina pudełko (najbliższy punkt pudełka
do środka kuli bliżej niż promień), i zapisuje pasujące indeksy na liście
klastra. Piksel liczy swój klaster z pozycji na ekranie i głębokości
(`clusterIndexAt`) i przechodzi tylko po tej liście. Koszt budowy: 3456 x liczba
świateł prostych testów (0,09 ms przy 250 światłach) zamiast pętli po 250
światłach w każdym z milionów pikseli. To ta sama idea co Forward+ (tiled), ale
z podziałem także w głąb - kafel ekranu zawierający bliską ścianę i daleki
horyzont nie zbiera świateł z całej głębokości.

Przezroczystość wymaga mieszania kilku powierzchni, których pojedynczy wpis
G-Buffera nie opisuje. Dlatego część przezroczysta używa forward i sortowania
od tyłu do przodu. Sortowanie obiektów nie rozwiązuje idealnie przecinających
się trójkątów. `depthPrepass` dla podglądu modelu zapisuje najbliższą głębię,
ale zmienia efekt: ukrywa dalsze warstwy zamiast mieszać je wszystkie.

Kod: [`renderer_deferred_pass.cpp`](../engine/render/renderer_deferred_pass.cpp),
[`surface_lighting.slang`](../engine/shaders/shared/lighting/surface_lighting.slang).
Formaty i kolejność: [09](09_render_potoki.md).

## 4. PBR i normal mapping

PBR to model materiału i oświetlenia oparty na parametrach o interpretacji
fizycznej. W tej implementacji model Cooka–Torrance'a przybliża odbicie od
mikroskopijnych nierówności powierzchni:

* albedo określa barwę bazową,
* metallic rozdziela zachowanie dielektryka i metalu,
* roughness określa rozkład kierunków mikropowierzchni — większa daje szersze
  odbłyski,
* Fresnel opisuje zależność odbicia od kąta patrzenia,
* człon geometrii uwzględnia wzajemne przesłanianie mikropowierzchni.

Sprawdź [`pbr.slang`](../engine/shaders/shared/lighting/pbr.slang) oraz wywołania w
`surface_lighting.slang`. AO przyciemnia tu składową otoczenia, emisja jest
dodawana do wyniku.

**Ambient hemisferyczny.** Światło otoczenia ma dwa kolory: od nieba
(`setAmbientColor`) i od ziemi (`setAmbientGroundColor`), mieszane według
`N.y * 0.5 + 0.5`. Powierzchnia zwrócona ku górze widzi niebo, ku dołowi ziemię.
Zbocze odwrócone od słońca (N·L ≤ 0) dostaje tylko otoczenie. Przy jednym, słabym
kolorze robi się płasko ciemne i łatwo je wziąć za rzucony cień, także przy
wyłączonych cieniach. Dopóki gra nie poda koloru ziemi, ziemia ma kolor nieba,
czyli zachowanie jest takie jak przy dawnym jednolitym otoczeniu. To przybliżenie lokalnego oświetlenia, nie śledzenie
wielokrotnych odbić.

**Otoczenie z harmonik sferycznych.** Gdy scena ma niebo przechwytywane do mapy otoczenia (IBL), dwie barwy zastępuje
prawdziwy rozkład jasności nieba. Compute `mainSh` sumuje 1536 kierunków mapy z wagą 9 funkcji bazowych
(`shared/math/sh9.slang`) - wychodzi 9 liczb RGB, coś jak "szereg Fouriera na kuli": średnia, różnice góra/dół, wschód/zachód,
północ/południe i kilka łagodnych wzorów. Matowa powierzchnia zbiera światło z całej półkuli, co rozmywa wszystkie
drobniejsze szczegóły, więc 9 liczb wystarcza (Ramamoorthi i Hanrahan, 2001). `ambientLight(N)` liczy z nich światło dla
normalnej i skaluje je tak, by powierzchnia patrząca w górę miała tyle, co dawniej `ambientColor * ambientStrength`
(jasność dobrana przez grę zostaje). O zachodzie ściana zwrócona ku słońcu dostaje ciepłą poświatę horyzontu, a
przeciwna - chłodny błękit. `ENGINE_AMBIENT_SH=0` wraca do dwóch barw. `shadeSurface` nie obcina wyniku do 1: scena jest liczona
w HDR (`R16G16B16A16_SFLOAT`), a jasność na kolor ekranu zamienia dopiero
tonemapowanie (`post/tonemap.slang`, `Renderer::setToneMapping`: None - samo
obcięcie, ACES, AgX).

Normal mapping zmienia normalną używaną w oświetleniu bez dodawania geometrii.
Próbka RGB mapy normalnych jest zamieniana z [0,1] do [-1,1], a następnie
przenoszona do przestrzeni świata. `perturbNormal` w
[`surface.slang`](../engine/shaders/shared/material/surface.slang) wyznacza bazę TBN
(styczna, bitangens, normalna) z pochodnych pozycji świata i UV `ddx/ddy`.
Dlatego nie wymaga tangentów w podstawowym formacie `Vertex`. Nie zmienia
sylwetki obiektu ani jego cienia geometrycznego. Materiały: [10](10_render_materialy.md).

## 5. Mapy cieni, kaskady, PCF i bias

**Mapa cieni** zapisuje najbliższą głębokość widzianą z pozycji światła.
W oświetleniu przeliczamy punkt świata do tego samego układu i porównujemy
jego głębokość z zapisaną. Jeśli przed nim jest bliższa powierzchnia, punkt
jest w cieniu. To dodatkowy rendering geometrii z innej kamery.

**Dlaczego kaskady?** Jedna tekstura słońca rozciągnięta na całą dużą mapę
miałaby za mało szczegółów blisko gracza. Renderer dzieli zakres widoku na
cztery przedziały i dla każdego tworzy osobną projekcję ortograficzną.
Bliski przedział dostaje gęstsze próbkowanie świata. Mieszanka podziału
liniowego i logarytmicznego steruje rozkładem granic. Zakres jest dopasowywany
do widocznej geometrii, żeby nie marnować rozdzielczości na pusty obszar.

**PCF** uśrednia wyniki porównań głębokości z okolicy punktu. Sampler porównujący
z filtrem liniowym sam miesza 2×2 teksele, więc 4 próbki przesunięte o ±0,5 teksela
dają filtr namiotowy 3×3 teksele (preset Średnie, a w Wysokich dalekie kaskady
i światła lokalne). Bliska kaskada słońca w presecie Wysokie bierze 9 próbek
w ±1 teksel z wagami 1-2-1 (szerszy, miękki namiot) — tam kamera widzi cień
z bliska. Niskie to jedna próbka (twarda krawędź). Cień nie jest liczony, gdy `N·L <= 0`
(światło i tak nie oświetla piksela). Nie jest to symulacja fizycznego
półcienia zależnego od rozmiaru źródła.

**Bias i normal offset** kompensują błędy dyskretyzacji, przez które
powierzchnia zacieniałaby samą siebie (shadow acne). Kod skaluje przesunięcie
normalnej i bias rozmiarem teksela kaskady oraz kątem padania. Za duży bias
odkleja cień od obiektu. `depthClamp` ma sens w wariancie kaskad słońca;
w perspektywicznych mapach lokalnych użycie jest wyłączone.

Kod: [`renderer_shadow_pass.cpp`](../engine/render/renderer_shadow_pass.cpp),
[`shadow_projection.slang`](../engine/shaders/shared/shadows/shadow_projection.slang) (bias, rzut),
[`shadow_filter.slang`](../engine/shaders/shared/shadows/shadow_filter.slang) (PCF),
[`shadow_pcf.slang`](../engine/shaders/shared/shadows/shadow_pcf.slang) (kaskady, zanikanie).
Ograniczenie: światło punktowe ma tu jedną projekcję, a nie pełne sześć ścian
cube mapy. Tabela zasobów: [09](09_render_potoki.md).

### Cienie świateł punktowych: kostka w atlasie

Światło punktowe świeci we wszystkie strony, więc jeden widok perspektywiczny (nawet 120 stopni) obejmuje
tylko część otoczenia - cień od nisko zawieszonego światła (ognisko) urywał się po kilku jednostkach.
Każde światło punktowe dostaje więc **kostkę**: 6 widoków po 90 stopni (+X, -X, +Y, -Y, +Z, -Z) narysowanych
w kafelkach 3x2 swojej ćwiartki atlasu świateł lokalnych. Shader nie potrzebuje 6 macierzy: wybiera ścianę
po osi, wzdłuż której kierunek światło -> punkt jest najdłuższy, i liczy współrzędne jak `lookAt` + `perspective`
(głębokość `F/(F-n) - F*n/((F-n)*d)`). Koszt: 6 przebiegów cieni na światło punktowe (każdy z własnym cullingiem),
rozdzielczość ściany = 1/6 ćwiartki. Kod: `pointShadowFaceMatrix` w `renderer_shadow_pass.cpp`,
`projectPointShadow` w `shared/shadows/shadow_projection.slang`.

## 6. Teren: quadtree, LOD i zszywanie

**Heightfield** zapisuje wysokość Y jako funkcję XZ. Jest prostszy i tańszy
od dowolnej bryły, ale sam nie reprezentuje jaskiń i przewieszeń.
**Quadtree** dzieli prostokąt na cztery części, rekurencyjnie porządkując
obszary terenu. **LOD** zmniejsza liczbę trójkątów w odległych obszarach,
w których drobne szczegóły i tak zajmują mało pikseli.

W [`Terrain::update`](../engine/object/terrain/terrain.cpp) liście dostają LOD,
a kolejne przejścia korygują sąsiadów do różnicy najwyżej jednego poziomu.
Większy numer oznacza rzadszą siatkę. Przy kroku `s = 2^lod` używany jest co
s-ty wierzchołek siatki węzła.

**Dlaczego powstają szczeliny?** Gęsta krawędź ma pośredni wierzchołek,
którego rzadszy sąsiad nie ma. Po uwzględnieniu wysokości taki punkt nie musi
leżeć na prostym odcinku sąsiada: powstaje T-junction.
[`TerrainIndexGenerator`](../engine/object/terrain/terrain_index_generator.cpp)
na zszywanej krawędzi zastępuje dwie komórki wachlarzem trzech trójkątów,
używającym na brzegu co drugiego punktu. Cztery krawędzie dają 16 kombinacji.
Numer konfiguracji jest indeksem tabeli `kStitchTable`, **nie bezpośrednią
maską bitową**. `computeStitchConfig` wyszukuje odpowiednią kombinację.

**Teselacja** dodatkowo dzieli trójkąty na GPU. Nie zastępuje wyboru LOD na CPU
ani zasad spójności krawędzi. Shader cienia i shader widocznego terenu muszą
stosować tę samą funkcję wysokości, inaczej cień pochodziłby z innej powierzchni.
**Splatting** miesza warstwy tekstur wagami masek, np. trawę i skałę;
zmienia wygląd, nie kształt siatki.

API i raycast: [19](19_teren.md). Obszerne wyprowadzenie:
[detalis/teren3d.md](detalis/teren3d.md).

## 7. A*, heurystyka i znaczniki odwiedzin

**Po co A*?** Dijkstra bada według kosztu od startu; przy pojedynczym celu
można skierować wyszukiwanie w jego stronę. A* wybiera najmniejsze
`f = g + h`: g jest dotychczasowym kosztem, h dolnym oszacowaniem kosztu do celu.
W `NavGrid` ruch prosty kosztuje 1, skośny około √2, a heurystyka oktylna to
`dx + dz + (√2 − 2) × min(dx,dz)`. Odpowiada kosztowi marszu po pustej siatce
8-kierunkowej. Niedoszacowanie pozwala zachować własność najkrótszej ścieżki
w grafie przy pełnym wyszukiwaniu do celu.

Przeszkody mogą drogę wydłużyć, a ograniczenie `maxExpanded` może przerwać
poszukiwanie przed celem. Ścieżka częściowa, przesunięcie zablokowanego celu
do wolnej komórki i późniejsze wygładzanie wymagają interpretacji wyniku przez
grę — `true` nie zawsze oznacza dojście do pierwotnego punktu rozkazu.

Zamiast zerować tablice robocze całej siatki przy każdym zapytaniu, kod
zwiększa `stamp_`. Wartość pola jest aktualna, jeśli `visitStamp_[i]` ma bieżący
numer. `closedStamp_` analogicznie oznacza przetworzone komórki. Po zawinięciu
licznika znaczniki są czyszczone. Bufory są ponownie używane, lecz wynikowa
ścieżka i lokalne struktury wyszukiwania nadal mogą alokować pamięć.
To nie jest cache ścieżek ani gwarancja bezpieczeństwa równoległych zapytań
na jednym `NavGrid` — `mutable` bufory są wspólne.

API, BFS regionów i przykłady: [16](16_ai_nawigacja.md),
[`nav_grid.cpp`](../engine/feature/ai/nav_grid.cpp).

## 8. Animacja: klatki MD2 i skinning glTF

MD2 przechowuje kolejne pozy wierzchołków. Interpolacja między dwiema klatkami
pozwala uzyskać płynny ruch, ale wymaga zmieniania geometrii. Animacja
szkieletowa opisuje zamiast tego transformacje kości i wagi ich wpływu.

W glTF CPU oblicza animowane transformacje węzłów i macierze kości:
`jointWorld × inverseBind`. Macierz inverse bind cofa powiązanie z pozą
spoczynkową. Vertex shader sumuje pozycje przekształcone przez maksymalnie
cztery kości, z odpowiednimi wagami. Wagi powinny dawać łącznie 1; sama liczba
indeksów kości bez wag nie określa deformacji.

Dlatego określenie „animacja na GPU” dotyczy tu przede wszystkim deformacji
wierzchołków — nie całej oceny animacji. Dane kości muszą mieć bezpieczny
czas życia dla klatek w locie, a przebieg cieni musi wykonać ten sam skinning.
Kod: [`model_gltf.cpp`](../engine/object/gltf/model_gltf.cpp),
[`gbuffer_skinned.slang`](../engine/shaders/gbuffer/gbuffer_skinned.slang).
API i obsługiwane formaty: [20](20_modele.md).

### Przejścia między klipami: mieszanie póz

Postać w grze nie odtwarza jednego klipu - biegnie, staje, zadaje cios. Przełączenie klipu z klatki na
klatkę daje skok pozy. Dlatego ocena animacji ma trzy kroki:

1. `sampleAnimationPose` - klip w chwili t daje **pozę**: lokalne T/R/S każdego węzła,
2. `blendPoses(a, b, w)` - dwie pozy tego samego szkieletu mieszamy: pozycja i skala liniowo, rotacja
   znormalizowanym lerpem kwaternionów (po krótszej drodze - kwaternion `q` i `-q` to ten sam obrót),
3. `poseToJointMatrices` - złożenie macierzy świata od korzenia i `świat × inverseBind` dla każdej kości.

Mieszamy pozy lokalne, a nie gotowe macierze kości: liniowa mieszanka dwóch macierzy obrotu nie jest
obrotem (ściska i skaluje kości), a lerp kwaternionów zostaje obrotem. `GltfAnimator`
([`gltf_animator.h`](../engine/object/gltf/gltf_animator.h)) trzyma klip bieżący i poprzedni, przez czas
przejścia (np. 0,2 s) waga rośnie od 0 do 1. Klip jednorazowy (cios) zatrzymuje się na ostatniej klatce
i zgłasza `finished()`; tempo (`setSpeed`) gra ustawia tak, by kroki pasowały do prędkości postaci
(prędkość / naturalna prędkość klipu), a cios trwał tyle, ile atak w symulacji. Przykład: `11_rpg`.

## 9. Audio: kolejka SPSC i bufor pierścieniowy

**Problem:** callback audio musi dostarczyć próbki w terminie. Czekanie na
dysk, alokację albo mutex gry może spowodować trzaski lub przerwę.

Kod gry wysyła krótkie polecenia przez kolejkę **SPSC** (jeden producent,
jeden konsument). Producent wpisuje element, a potem publikuje nową pozycję
`head` z semantyką release. Konsument odczytuje ją z acquire, aby zobaczyć
również wcześniej zapisane dane. Po zużyciu przesuwa `tail`. Gdy kolejka jest
pełna, `push` zwraca `false` — to ograniczona kolejka, nie nieskończony magazyn
poleceń i nie kolejka dla wielu równoczesnych producentów.

Muzykę dekoduje osobny wątek do bufora pierścieniowego próbek. Odczyt i zapis
zawijają się po końcu tablicy, więc nie trzeba przesuwać całego dźwięku po
każdym odczycie. Ten bufor rozdziela nierówny czas dekodowania od regularnego
tempa urządzenia. Nadal trzeba obsługiwać niedobór danych i koniec utworu.

Kod: [`audio_system.cpp`](../engine/feature/audio/audio_system.cpp).
Użycie, dźwięk 3D i muzyka: [14](14_audio.md).

## 10. Froxele: dlaczego mgła ma teksturę 3D

Mgła odległościowa miesza kolor według dystansu do powierzchni. Nie opisuje
rozkładu oświetlonej mgły **pomiędzy** kamerą a powierzchnią.
Mgła wolumetryczna dzieli przestrzeń widoku na froxele, czyli komórki 3D
związane z kamerą. Compute wyznacza gęstość i rozproszenie, a następnie całkuje
kolumnę od kamery do każdego plasterka. Dla odcinka długości `ds` i gęstości
`d` transmitancja (część światła, która przechodzi) wynosi `exp(-d*ds)`.
Kolejny odcinek dodaje światło osłabione transmitancją wcześniejszych odcinków.
Tekstura 3D zawiera już skumulowane RGB i transmitancję w A.

Composite odtwarza dystans do powierzchni z głębi i pobiera **jedną próbkę
gotowej całki** dla tego dystansu. Wynik to `kolor sceny × transmitancja +
światło mgły`; nie wykonuje drugiego marszu po wszystkich froxelach na piksel.

Zaletą jest wielokrotne użycie zgrubnie obliczonej objętości przez piksele
ekranu. Koszt i dokładność zależą od rozdzielczości siatki oraz próbkowania;
małe objętości mogą tracić szczegóły. Nie jest to mgła wojny, która przechowuje
wiedzę frakcji o mapie. Kod:
[`fog_volume.slang`](../engine/shaders/fog/fog_volume.slang),
[`fog_composite.slang`](../engine/shaders/fog/fog_composite.slang).
Konfiguracja: [17](17_mgly.md).

## 11. Fizyka ciał sztywnych: kontakty i impulsy sekwencyjne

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

**Drzewo AABB (BVH, `aabb_tree.h`).** Liście to ciała z ich prostopadłościanami otaczającymi, węzły wewnętrzne -
prostopadłościany obejmujące oba poddrzewa. Zapytanie "co przecina ten AABB / ten promień" schodzi tylko do gałęzi,
które przecina - ok. log N węzłów zamiast N ciał. Wstawianie wybiera miejsce najmniejszego przyrostu powierzchni
(heurystyka SAH: koszt zapytania rośnie z powierzchnią węzłów), obroty jak w drzewie AVL trzymają wysokość ~2 log2 N
(1000 liści - wysokość 12). Ruchome ciała mają "gruby" AABB z zapasem (część grubości ciała + droga w kierunku ruchu):
dopóki prawdziwy AABB mieści się w grubym, liść się nie zmienia. Z drzewa korzystają faza szeroka i wszystkie
zapytania (`raycast` - przechodzenie promieniem z obcinaniem do najbliższego trafienia, `shapeCast`, `penetrations`,
`overlapSphere`, CCD). Ten sam algorytm co `b2DynamicTree` w Box2D.

**Szeroka kopia drzewa do zapytań (BVH 4-kierunkowe, SIMD).** Drzewo binarne łatwo zmieniać, ale zapytanie skacze
po pamięci: jeden węzeł = jedno pudło, węzły rozrzucone w tablicy w kolejności wstawiania. `AabbTree::prepareQueries()`
spłaszcza je do węzłów `WideNode` po 4 dzieci: węzeł szeroki zbiera potomków węzła binarnego, rozwijając zawsze
wewnętrznego o największej powierzchni, aż będzie ich 4. Pudła dzieci leżą kolumnami (`loX[4]`, `loY[4]`, ...), więc
jedna instrukcja SSE porównuje tę samą współrzędną czterech pudeł, a `_mm_movemask_ps` daje maskę trafionych.
Węzeł ma 128 bajtów (dwie linie pamięci podręcznej), drzewo jest dwa razy płytsze, a węzły leżą w kolejności
schodzenia. Pudła są kopiowane z drzewa binarnego, więc zbiór wyników jest identyczny - zmienia się tylko kolejność.
Promień odwiedza trafione dzieci od najbliższego (stos z odległością wejścia - pudło dalsze niż skrócone `maxT`
odpada bez ponownego testu). Pomiar (pudła 0,8 m, ok. 1-2 trafienia na zapytanie):

| Liście | zapytanie: binarne -> szerokie | promień | przebudowa kopii |
|---|---|---|---|
| 1 000 | 310 -> 76 ns | 710 -> 243 ns | 16 µs |
| 20 000 | 1061 -> 257 ns | 2784 -> 850 ns | 480 µs |
| 100 000 | 2526 -> 498 ns | 5159 -> 1402 ns | ok. 7 ms (pierwsza) |

Każda zmiana drzewa (`insert`/`remove`/`move`, który przebudował liść) unieważnia kopię - do następnego
`prepareQueries()` zapytania idą drzewem binarnym, z tym samym wynikiem. Przebudowa kosztuje ok. 20 ns na liść,
więc woła ją ten, kto wie, ile zapytań nadchodzi: siatka trójkątów raz po zbudowaniu, tłum (`Crowd`) przed
rozpychaniem (zapytanie na każdego agenta) i po nim (`forEachNear` gry), faza szeroka w `updateBroadPairs`, gdy
przebudowanych ciał jest co najmniej 1/16 wszystkich (po wstawieniu ciał, duży ruch - inaczej kilkanaście zapytań
nie zwróci kosztu przebudowy). `prepareQueries` nie wolno wołać równolegle z zapytaniami. W kroku fizyki zysk jest
niemierzalny (faza szeroka po trwałej liście par i tak jest tania), w Osadnikach (1000 osadników) rozpychanie
0,065 -> 0,06 ms na klatkę; najwięcej dostają promienie po dużych siatkach trójkątów i gry z wieloma zapytaniami.

**Trwała lista par zamiast zapytań w każdym podkroku.** Dawniej każde ruchome ciało w każdym podkroku pytało drzewo
o sąsiadów. W stosie 1500 ciał to 6000 zapytań na klatkę po ok. 2 µs (w gęstym stosie grube AABB węzłów nachodzą
na siebie, więc zapytanie schodzi do wielu gałęzi), a każdą parę dwóch ruchomych ciał znajdowano dwa razy. Razem
ok. 15 ms na klatkę, choć sama faza wąska to 5 ms. Spostrzeżenie (Box2D: "move buffer"): para grubych AABB może
się pojawić tylko wtedy, gdy któryś z nich się zmienił, a gruby AABB zmienia się rzadko - w tym stosie u kilkunastu
ciał na klatkę. Dlatego `broadPairs_` trzyma posortowaną listę par, których grube AABB się przecinają.
O nowe pary pytają drzewo tylko ciała, których liść się przebudował (`movedProxies_`: nowe ciało, `tree_.move` zwróciło
true, zmiana typu). Przy przeglądzie listy w każdym podkroku wypadają pary z martwym ciałem albo rozłącznymi grubymi
AABB, a do fazy wąskiej idą te, w których jedno ciało jest aktywne i przecinają się dokładne AABB. Zbiór par jest
dokładnie taki sam jak ze starych zapytań (gruby AABB zawiera dokładny), tylko w innej, stałej kolejności.
Zapytania, przegląd i faza wąska działają na wątkach w paczkach o stałym rozmiarze, a worki paczek scalamy
po kolei - wynik jest bit w bit ten sam na jednym wątku i na wielu (test `broadphasePairs`).
Stos 1500 kul, kapsuł i pudeł, jeden wątek: detekcja 18,8 -> 6 ms, krok 21,7 -> 11,5 ms.

**Siatka trójkątów (`ShapeType::Mesh`).** Nieruchoma powierzchnia o dowolnym kształcie - sama powierzchnia, bez
wnętrza i masy. Kształt wypukły przenosimy do układu siatki (odwrotny obrót ciała siatki), drzewo AABB nad trójkątami
daje kandydatów z AABB kształtu, a każdy trójkąt to osobny test: kula - najbliższy punkt trójkąta (obszary Woronoja
wierzchołków, krawędzi i wnętrza, Ericson 5.1.5), kapsuła - kule w końcach i w punkcie odcinka najbliższym trójkątowi,
pudło - SAT na 13 osiach (normalna trójkąta, 3 osie pudła, 9 iloczynów krawędzi); punkty to narożniki pudła za
płaszczyzną trójkąta nad jego wnętrzem i wierzchołki trójkąta wewnątrz pudła (głębokość = droga do wyjścia z pudła
wzdłuż normalnej). Kontakty z wielu trójkątów łączymy w grupy o podobnej normalnej - jeden manifold ma jedną
normalną, a skrzynia w rowku V dotyka dwóch zboczy naraz, więc dostaje dwa kontakty.
*Krawędzie wewnętrzne*: kula tocząca się po płaskiej siatce dotyka też krawędzi sąsiedniego trójkąta, a normalna
z krawędzi jest lekko przechylona - kula podskakuje na każdym szwie ("ghost collisions"). Gdy normalna z krawędzi
lub wierzchołka jest bliska normalnej ściany (kula nad trójkątem, a nie z jego boku), bierzemy normalną ściany.
Z boku (zewnętrzna krawędź schodka) normalna krawędzi zostaje.

**Otoczka wypukła (`ShapeType::Convex`).** Budowa przyrostowa: czworościan z 4 skrajnych punktów, potem każdy punkt
na zewnątrz - ściany, które "widzi" (punkt przed ich płaszczyzną), znikają, a krawędzie na granicy widocznych
(horyzont - krawędź, której sąsiednia ściana nie jest widoczna) łączymy z nowym punktem. Trójkąty jednej płaszczyzny
łączymy w wielokąt (otoczka 2D wierzchołków w płaszczyźnie) - kontakt "ściana na ścianie" potrzebuje całej ściany
sześcianu, nie połowy. Masa: wielościan dzielimy na czworościany (punkt wewnątrz + trójkąt ściany); objętość =
iloczyn mieszany / 6, środek masy - średnia ważona środków, tensor bezwładności z kowariancji czworościanu, potem
przesunięcie do środka masy (Steiner). Bierzemy przekątną tensora (przybliżenie).

**GJK i SAT.** Bryła wypukła = rdzeń + promień (kula = punkt + r, kapsuła = odcinek + r, pudło i otoczka - wierzchołki,
r = 0). GJK potrzebuje od bryły tylko punktu podparcia (najdalszego w kierunku) i szuka w różnicy Minkowskiego A - B
punktu najbliższego początkowi przez coraz mniejsze sympleksy - daje odległość rdzeni i najbliższe punkty; odległość
mniejsza od sumy promieni = kontakt (kula na otoczce). Gdy rdzenie się przenikają (dwa wielościany zawsze, gdy się
dotykają), głębokość liczy SAT: osie = normalne ścian obu brył i iloczyny kierunków ich krawędzi (otoczka pamięta
różne kierunki krawędzi - sześcian ma 12 krawędzi, ale 3 kierunki). Oś najmniejszego nałożenia to normalna, punkty -
z obcięcia ściany jednej bryły bokami ściany drugiej (jak pudło-pudło), a przy osi krawędziowej - punkt między
krawędziami. Ogólny algorytm głębokości EPA okazał się niestabilny dla brył bardzo różnej wielkości (podłoga 100 m
i kamień 1 m dawały normalną "w bok") - SAT jest dokładny i prosty, kosztem czasu dla otoczek z wieloma krawędziami.

**Kształt złożony (`ShapeType::Compound`).** Części (kształty wypukłe z położeniem i obrotem) poruszają się razem jak
jedno ciało. Masa części proporcjonalna do objętości, bezwładność całości = suma tensorów części obróconych do układu
bryły (`R * diag * R^T`) plus `m * (|d|^2 * 1 - d d^T)` dla części odsuniętej o d od środka masy (twierdzenie Steinera).
Kolizje - każda część osobno, więc jedna para ciał ma kilka manifoldów (`collideMulti`): stół stoi na 4 nogach i każda
noga ma własne punkty. Ciepły start szuka pasującego punktu we wszystkich zeszłych kontaktach pary o zgodnej normalnej.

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

**Punkty kontaktu pudło-pudło: obcinanie ścian.** Gdy SAT wybierze oś ściany, ściana pudła prostopadła do
normalnej jest *ścianą odniesienia*, a najbardziej przeciwna ściana drugiego pudła - *ścianą padającą*. Czworokąt
ściany padającej obcinamy czterema płaszczyznami boków ściany odniesienia (Sutherland-Hodgman, z małą tolerancją
- narożnik leżący dokładnie na granicy nie może zginąć przez błąd zaokrąglenia), a punkty pod ścianą odniesienia
są kontaktami. Z większej liczby zostają 4 o największej podstawie (najgłębszy, najdalszy od niego, najdalszy od
ich prostej z każdej strony). Lekko przechylona skrzynia ma więc nadal 4 punkty podparcia - przy prostym "wierzchołki
wewnątrz drugiego pudła" zostawały 2-3 i wysoki stos się walił.

**Ciepły start.** Skrzynia leżąca na ziemi potrzebuje co krok niemal tego samego impulsu. Kontakty z poprzedniego
kroku pamiętamy po parze ciał (mniejszy numer zawsze jako A - inaczej niestabilne sortowanie zamieniało pary) i po
położeniu punktu w układzie ciała A; dopasowany punkt zaczyna od zeszłego impulsu (`warmStartFactor = 1`), a
iteracje tylko go poprawiają. Pomiar: stos 5 skrzyń przy 4 iteracjach - bez ciepłego startu wali się, z nim stoi.

**Wyspy.** Ciała dynamiczne połączone kontaktami albo przegubami tworzą wyspę (union-find: każde ciało wskazuje
rodzica, połączenie = podpięcie korzenia pod korzeń). Teren i ciała statyczne nie łączą wysp. Wyspa zasypia, gdy
wszystkie jej ciała od `sleepDelay` prawie się nie ruszają, a ruchome ciało dotykające śpiącego budzi je
(skrzynia kopnięta spod stosu nie zostawia pozostałych w powietrzu).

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

**Tensor bezwładności w świecie (raz na zmianę orientacji).** Każde "I^-1 razy wektor" (masa efektywna punktu
styku, impuls w każdej iteracji solvera) wymagało obrotu wektora do układu ciała, mnożenia przez lokalne I^-1 i obrotu
z powrotem - dwa obroty kwaternionem. Teraz ciało trzyma `invInertiaWorld = R * diag(I^-1) * R^T` (`Matrix3`, core/math.h),
liczone po każdej zmianie orientacji lub masy (`refreshInertia`), i mnożenie kosztuje 9 mnożeń. Tak robią Box2D, Bullet
i Jolt. Przygotowanie kontaktów działa w dwóch częściach: liczenie (ramiona, masy efektywne, dopasowanie ciepłego startu)
równolegle, bo nie zmienia ciał, a nakładanie impulsów startowych i zdarzenia zderzeń - na jednym wątku.
Pomiar (ściana 600 skrzyń, krok fizyki): 27,8 -> 15,8 ms na jednym wątku, 12,4 -> 4,5 ms na wątkach;
12_physics `PHYS_STRESS=1500` z 7 kl./s (fizyka nie nadążała - 8 kroków na klatkę) do limitu 75 kl./s.

**Pudło-pudło: SAT na macierzy cosinusów.** 15 osi (3 ściany A, 3 ściany B, 9 iloczynów krawędzi) korzysta z tych
samych liczb: `R[i][j] = a_i . b_j` i odstępu środków w układzie A. Rzut pudła na oś to wtedy kilka mnożeń przez `|R|`
(np. oś ściany A nr i: `hB0 |R[i][0]| + hB1 |R[i][1]| + hB2 |R[i][2]|`), a nie 6 iloczynów skalarnych ("Real-Time Collision
Detection", 4.4). Gdy wygrywa oś krawędź-krawędź `a_i x b_j`, punkt kontaktu to środek między najbliższymi punktami tych
dwóch krawędzi. Obcinanie ściany padającej (Sutherland-Hodgman) działa na tablicy 12 punktów - czworokąt po czterech
obcięciach ma najwyżej 8 wierzchołków, więc alokacje nie są potrzebne. Para: 635 -> 328 ns.

**Solver SIMD: 4 kontakty naraz (`contact_solver_wide.cpp`).** Rejestr SSE mieści 4 liczby float. Zamiast wektora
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

**Przygotowanie kontaktów bez mapy.** Ciepły start potrzebuje kontaktów tej samej pary z poprzedniego kroku. Dawniej
co podkrok budowaliśmy `unordered_map` (klucz pary -> pozycja), a każdy kontakt robił w niej wyszukanie - skok po
pamięci na kontakt. Teraz lista kontaktów jest zawsze posortowana kluczem `(a << 32) | b`: pary z fazy szerokiej są
posortowane, a kontakty z terenem (`b = kTerrainBody`, największy klucz dla danego `a`) `detectContacts` wplata za
ostatnią parą ciała. Dwie posortowane listy (z tego i z poprzedniego kroku) łączy jedno wspólne przejście, jak przy
scalaniu - kilkanaście mikrosekund na kilka tysięcy kontaktów. Do tego kierunki tarcia (`tangentBasis`, z
pierwiastkiem) liczone raz na kontakt, a masa efektywna wzorem `k = 1/m_A + 1/m_B + (r_A x d) . I_A^-1 (r_A x d) + ...`
- z tożsamości `d . (X x r) = X . (r x d)` to samo co dawny `d . ((I^-1 (r x d)) x r)`, o iloczyn wektorowy krótsze.
Ściana 600 skrzyń: przygotowanie 2,58 -> 1,91 ms na jednym wątku.

**Pamięć kolizji par (`contactCaching`).** Faza wąska to największy koszt kroku przy skrzyniach: pełny test pudło-pudło
(SAT + obcinanie ściany + wybór 4 punktów) to ok. 350 ns, a w ścianie 600 skrzyń jest ok. 1700 par w każdym z 4 podkroków.
Wynik testu zależy jednak tylko od dwóch kształtów i położenia B względem A, a leżąca skrzynia drga o ułamki milimetra.
Po pełnym teście zapamiętujemy więc (w `SolverContact::cache`) położenie i obrót B w układzie A, normalną w układzie A
i każdy punkt jako dwa zaczepienia: punkt na powierzchni A w układzie A i punkt na powierzchni B w układzie B (punkt
manifoldu leży w połowie przenikania, więc zaczepienia to punkt +- pół głębokości wzdłuż normalnej). W kolejnym podkroku
para, która względem tamtej chwili przesunęła się mniej niż o 5 mm i obróciła mniej niż o 0,01 rad, nie liczy testu:
zaczepienia przenosimy do świata z bieżącymi położeniami ciał, a głębokość to `dot(pA - pB, n)`. Ciała, które się
zbliżą, mają głębszy kontakt, rozsuwające się - płytszy albo żaden (odstęp większy niż zapas spekulacyjny).
Porównujemy zawsze z chwilą PEŁNEGO testu, więc przybliżenie nie narasta z podkroku na podkrok. Dodatkowo pełny test
wraca co 4 podkroki: z punktami zamrożonymi na dłużej leżące na sobie skrzynie powoli spychały ścianę w bok (22 cm w 5 s
przy 30 rzędach) - ta sama obserwacja stoi za liczeniem kolizji raz na krok w Box2D v3. Ściana: krok 7,2 -> 5,8 ms.
Odrzucone: obcinanie ściany w układzie 2D ściany odniesienia (jak Box2D) - zysku nie było, bo koszt obcinania to
rozgałęzienia zależne od danych (narożniki skrzyń leżą dokładnie na granicach obcinania), a nie arytmetyka.

**Duże światy i siły zewnętrzne.**
- `shiftOrigin(offset, velocityOffset)` - floating origin: float ma ok. 7 cyfr, więc przy współrzędnych 40 000 km
  krok to metry. Gra trzyma prawdziwy początek w double i przenosi go do gracza; silnik przesuwa ciała, drzewo AABB,
  wodę i pamięć kontaktów, a z prędkością - zmienia układ odniesienia na poruszający się (13_space: bańka na orbicie).
- `setGravityField(funkcja)` - przyspieszenie zależne od miejsca zamiast stałego wektora: planeta, pływy (13_space:
  różnica grawitacji między odłamkiem a statkiem), studnia grawitacyjna.
- `applyDrag` / `applyDragAt` - opór powietrza `F = -1/2 rho |v| v Cd*A` względem wiatru, ograniczony tak, żeby
  w jednym kroku nie odwrócił prędkości; z punktem zaczepienia daje też moment (spadochron).

**CCD (ciągłe wykrywanie kolizji).** W kroku 1/60 s skrzynia lecąca 60 j./s przesuwa się o 1 j. - przez cieńszą
ścianę przeleci, bo w żadnym kroku się z nią nie przenika. Ciało, które w kroku przesunęło się o więcej niż połowę
swojej grubości (`shapeThickness`), rzucamy po przebytej drodze między ciałami statycznymi i kinematycznymi; przy
trafieniu zostaje w miejscu styku, a prędkość w głąb przeszkody zamienia się w odbicie.

**Rzut kształtu (`shapeCast`, `castShape`).** Kształt przesuwany o wektor: próbki co pół grubości cieńszego
kształtu (żaden nie przeskoczy przez drugi między próbkami), po pierwszej próbce z przenikaniem - bisekcja do
miejsca styku. Wolniejsze od wzorów dokładnych, ale jeden kod dla wszystkich par i terenu. Kształt, który na
starcie już się przenika, a ruch od przeszkody oddala, nie jest blokowany (da się z przeszkody wyjść).

**Kontroler postaci (`character_controller.h`)** - "zderz się i ślizgaj": wypchnięcie z przeszkód (`penetrations`),
ruch poziomy rzutem kapsuły - przy trafieniu dojście do przeszkody i rzut pozostałego ruchu na jej płaszczyznę
(ściana: normalna spłaszczona do poziomu), próba wejścia na stopień (podnieś - przesuń - opuść, wygrywa wersja, która
zaszła dalej), ruch pionowy i dociągnięcie do ziemi. Powierzchnia stromsza niż `maxSlopeDegrees` jest ścianą.
Tryb `wallsOnly` (RPG: wysokość postaci to teren) - tylko ślizg poziomy po przeszkodach.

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

**Wyzwalacze i woda.** Wyzwalacz (`BodyDesc::isTrigger`) nie odpycha, tylko zgłasza wejście i wyjście ciał
(`triggerEvents`): lista par "wyzwalacz - ciało w środku" z tego kroku jest posortowana i porównywana z poprzednią -
nowe pary to wejścia, zniknięte - wyjścia. Woda (`addWater`: poziom, prostopadłościan, gęstość, opór, prąd):
dla kuli i pudła część zanurzona jest liczona **analitycznie** (czasza kuli; pudło obcinane płaszczyzną wody,
objętość i środek z twierdzenia o dywergencji), dla pozostałych kształtów na siatce 5x5x5 próbek. Wypór
`gęstość * V_zanurzone * g` jest przyłożony w środku zanurzonej części (dlatego deska się prostuje, a sześcian
gęstości 0,5 pływa krawędzią do góry - tak jak w rzeczywistości), opór liniowy i kątowy proporcjonalny do
zanurzenia, prąd pcha ciało z prędkością wody.

Ragdoll (`physics/ragdoll.h`) to 11 kapsuł (miednica, tułów, głowa, ramiona, przedramiona, uda, łydki)
z przegubami w stawach. Szablon liczy `object/gltf/gltf_ragdoll.h` ze szkieletu Mixamo. Z powrotem:
każda sterowana kość dostaje obrót `ciało * offset`, gdzie `offset = ciało^-1 * kość` jest zapamiętany
w pozie spoczynkowej. Poza lokalna to `obrót_rodzica^-1 * obrót_świata`. Przez 0,2 s poza z fizyki
miesza się z ostatnią klatką animacji (`blendPoses`), więc postać nie przeskakuje do pozy spoczynkowej.

Zapytania (kandydaci z drzewa AABB): `raycast` (kula i kapsuła - równanie kwadratowe, pudło - metoda płyt w układzie
pudła, teren - marsz i bisekcja), `overlapSphere`, zdarzenia zderzeń z prędkością uderzenia
(dźwięki). `PhysicsWorld` jest zwykłą wartością - gra RPG kopiuje cały świat razem z
fizyką do testów. Kąty dla `TransformComponent` z kwaternionu: `quaternionToEuler`.

Kod: [`physics_world.cpp`](../engine/physics/physics_world.cpp),
[`collision.cpp`](../engine/physics/collision.cpp), testy
[`physics_tests.cpp`](../tests/physics_tests.cpp); użycie w grze:
[`world_physics.cpp`](../examples/11_rpg/world/world_physics.cpp).
