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
i pozycję świata. Deferred odtwarza `SurfaceData` i wywołuje wspólne
`shadeSurface`. Pozycja zajmuje RGBA32F, bo mała precyzja RGBA16F przy dużych
współrzędnych powodowała błędy cieni. To świadomy koszt pamięci i przepustowości.

**Koszt nadal rośnie z liczbą świateł**: shader wykonuje pętlę po maksymalnie
16 źródłach na piksel. „Jeden przebieg” nie znaczy „stały koszt niezależny od
świateł”. To nie jest clustered/tiled deferred z listą świateł na obszar ekranu.

Przezroczystość wymaga mieszania kilku powierzchni, których pojedynczy wpis
G-Buffera nie opisuje. Dlatego część przezroczysta używa forward i sortowania
od tyłu do przodu. Sortowanie obiektów nie rozwiązuje idealnie przecinających
się trójkątów. `depthPrepass` dla podglądu modelu zapisuje najbliższą głębię,
ale zmienia efekt: ukrywa dalsze warstwy zamiast mieszać je wszystkie.

Kod: [`renderer_deferred_pass.cpp`](../engine/render/renderer_deferred_pass.cpp),
[`surface_lighting.hlsl`](../assets/shaders/shared/surface_lighting.hlsl).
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

Sprawdź [`pbr.hlsl`](../assets/shaders/shared/pbr.hlsl) oraz wywołania w
`surface_lighting.hlsl`. AO przyciemnia tu składową otoczenia, emisja jest
dodawana do wyniku.

**Ambient hemisferyczny.** Światło otoczenia ma dwa kolory: od nieba
(`setAmbientColor`) i od ziemi (`setAmbientGroundColor`), mieszane według
`N.y * 0.5 + 0.5`. Powierzchnia zwrócona ku górze widzi niebo, ku dołowi ziemię.
Zbocze odwrócone od słońca (N·L ≤ 0) dostaje tylko otoczenie. Przy jednym, słabym
kolorze robi się płasko ciemne i łatwo je wziąć za rzucony cień, także przy
wyłączonych cieniach. Dopóki gra nie poda koloru ziemi, ziemia ma kolor nieba,
czyli zachowanie jest takie jak przy dawnym jednolitym otoczeniu. To przybliżenie lokalnego oświetlenia, nie śledzenie
wielokrotnych odbić. Aktualne `shadeSurface` ogranicza wynik przez `saturate`;
nie jest pełnym torem HDR z tonemappingiem.

Normal mapping zmienia normalną używaną w oświetleniu bez dodawania geometrii.
Próbka RGB mapy normalnych jest zamieniana z [0,1] do [-1,1], a następnie
przenoszona do przestrzeni świata. `perturbNormal` w
[`surface.hlsl`](../assets/shaders/shared/surface.hlsl) wyznacza bazę TBN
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
[`shadow_pcf.hlsl`](../assets/shaders/shared/shadow_pcf.hlsl).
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
`shared/shadow_pcf.hlsl`.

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
[`gbuffer_skinned.hlsl`](../assets/shaders/gbuffer/gbuffer_skinned.hlsl).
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
[`fog_volume.hlsl`](../assets/shaders/fog/fog_volume.hlsl),
[`fog_composite.hlsl`](../assets/shaders/fog/fog_composite.hlsl).
Konfiguracja: [17](17_mgly.md).

## 11. Fizyka ciał sztywnych: kontakty i impulsy sekwencyjne

Silnik ma własną fizykę (`engine/physics`, osobna biblioteka `engine3d_physics` - zależy
tylko od `core/math.h`, więc testy i symulacje gier działają bez okna). Kształty: kula,
kapsuła (odcinek "obleczony" kulą - typowa postać) i pudło obracające się z ciałem (OBB);
teren to funkcja wysokości. Ciała są **statyczne** (ściany), **kinematyczne** (porusza je
gra, mają nieskończoną masę - np. postać, która pcha skrzynie) albo **dynamiczne**.

Jeden krok ma stałą długość 1/60 s (`step(dt)` zbiera czas i robi tyle kroków, ile trzeba) -
wynik nie zależy od FPS. Kolejno:

1. **Prędkości**: grawitacja i siły, tłumienie `v *= 1 / (1 + c*h)`.
2. **Faza szeroka**: prostopadłościany otaczające (AABB) posortowane po minimum X. Dla
   każdego ciała sprawdzamy tylko następne, dopóki ich początek leży przed jego końcem
   (*sort and sweep*). Pary dwóch ciał, które się nie ruszają, pomijamy.
3. **Faza wąska** (`collision.cpp`) daje *manifold*: normalną od A do B i do 4 punktów
   z głębokością przenikania. Kula/kapsuła - najbliższe punkty odcinków, potem test dwóch
   kul. Pudło-kula - punkt pudła najbliższy środkowi kuli (zaciśnięcie w układzie pudła).
   Pudło-pudło - **SAT**: dwa pudła są rozdzielone, jeśli istnieje oś, na której ich
   rzuty się nie nakładają; wystarczy sprawdzić 15 osi (3 ściany A, 3 ściany B, 9
   iloczynów krawędzi). Oś najmniejszego nałożenia to normalna kontaktu, a punkty to
   wierzchołki jednego pudła wewnątrz drugiego.
4. **Solver** (*Sequential Impulses*): dla każdego punktu liczymy masę efektywną
   `1 / (1/mA + 1/mB + udział obrotu)` - ile impulsu zmienia prędkość względną o 1. W 10
   iteracjach: impuls tarcia ograniczony stożkiem Coulomba `|t| <= mu * n`, potem impuls
   normalny, który zatrzymuje zbliżanie się (z odbiciem `-e * vn` dla szybkich zderzeń).
   Impulsy są **sumowane** w punkcie i obcinane jako suma (`max(suma + delta, 0)`),
   nie każdy osobno - dlatego stos skrzyń zbiega do spoczynku zamiast drgać.
5. **Pozycje**: `x += v*h`, obrót przez kwaternion `q += 0,5 * h * (w,0) * q` i
   normalizację. Impulsy usuwają prędkość zbliżania, ale nie przenikanie, które już jest -
   ciała rozsuwamy o część głębokości ponad tolerancję (`penetrationSlop`) w proporcji do
   odwrotności mas.
6. **Usypianie**: ciało wolniejsze od progu przez 0,5 s zasypia (nie liczy się wcale).
   Budzi je impuls albo ruchomy sąsiad, którego AABB je dotyka.

**Przeguby i ragdoll.** Przegub kulowy wiąże punkt ciała A z punktem ciała B. Warunek "prędkości
obu punktów są równe" to trzy równania naraz, więc zamiast liczby masy efektywnej jest macierz 3x3
`K = (1/mA + 1/mB) I - [rA]x IA^-1 [rA]x - [rB]x IB^-1 [rB]x`. Solver odwraca ją raz na krok i w każdej
iteracji daje impuls `P = K^-1 * -(v_wzgl + beta/h * rozjechanie)`. Stożek wychylenia: gdy osie
zapamiętane w obu ciałach rozeszły się ponad limit, dochodzi ograniczenie kątowe wokół `n = a x b`,
które pozwala tylko wracać. Opór stawu to tarcie obrotu względnego, bez niego lalka wiotczeje jak lina.
Ciała połączone przegubem budzą się i zasypiają razem.

Ragdoll (`physics/ragdoll.h`) to 11 kapsuł (miednica, tułów, głowa, ramiona, przedramiona, uda, łydki)
z przegubami w stawach. Szablon liczy `object/gltf/gltf_ragdoll.h` ze szkieletu Mixamo. Z powrotem:
każda sterowana kość dostaje obrót `ciało * offset`, gdzie `offset = ciało^-1 * kość` jest zapamiętany
w pozie spoczynkowej. Poza lokalna to `obrót_rodzica^-1 * obrót_świata`. Przez 0,2 s poza z fizyki
miesza się z ostatnią klatką animacji (`blendPoses`), więc postać nie przeskakuje do pozy spoczynkowej.

Zapytania: `raycast` (kula i kapsuła - równanie kwadratowe, pudło - metoda płyt w układzie
pudła, teren - marsz i bisekcja), `overlapSphere`, zdarzenia zderzeń z prędkością uderzenia
(dźwięki). `PhysicsWorld` jest zwykłą wartością - gra RPG kopiuje cały świat razem z
fizyką do testów. Kąty dla `TransformComponent` z kwaternionu: `quaternionToEuler`.

Kod: [`physics_world.cpp`](../engine/physics/physics_world.cpp),
[`collision.cpp`](../engine/physics/collision.cpp), testy
[`physics_tests.cpp`](../tests/physics_tests.cpp); użycie w grze:
[`world_physics.cpp`](../examples/11_rpg/world/world_physics.cpp).
