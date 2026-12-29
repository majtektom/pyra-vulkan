# Znane ograniczenia i plan rozwoju

Co silnik dziś umie słabiej, jak to obejść i co warto dopisać. Drobniejsze zadania są w [TODO.md](../../TODO.md), a wykonane prace w [changelog.md](../../changelog.md).

## 1. Rendering

| Ograniczenie | Skutek | Obejście |
|---|---|---|
| tablica bindless ma 1024 miejsca, a miejsca po usuniętych teksturach nie wracają | wyjątek po przekroczeniu limitu | łączyć klatki animacji w atlasy, nie tworzyć tekstur w pętli |
| tekstury BC bez mipmap zostają na poziomie 0 | migotanie w oddali (ostrzeżenie w logu) | zapisywać DDS/KTX2 z mipmapami |
| jedna mgła na mapę JSON | mapa wybiera wolumetryczną albo liniową | przełączniki w kodzie działają niezależnie |
| ocean rysuje się po przezroczystych i ich nie widzi | dym i szkło nad wodą są zamalowane | nie stawiać ich na tle morza |
| kamera przecinająca taflę | cały ekran widać „nad” albo „pod” wodą | - |
| cienie lamp mają 4 miejsca | dalsze lampy świecą przez ściany | `shadowPriority`, `setShadowFocus`, cienie RT |
| brak MSAA i TAA | cienkie druty migoczą w ruchu | FXAA, wyższa skala rozdzielczości |
| poziomy terenu przeskakują | bez teselacji zmianę LOD widać jako lekkie „pyknięcie” | teselacja albo większe `setLodDistanceScale` |
| odbicia i oświetlenie RT mają jedno odbicie światła | zamknięte pokoje są za ciemne | światło otoczenia, dodatkowe lampy |
| przezroczyste obiekty nie zapisują głębokości | złożony model pokazuje swoje wnętrze | `Material::depthPrepass` |

## 2. Wydajność procesora

* **Nagrywanie poleceń na jednym wątku.** Ekstrakcja i odrzucanie są równoległe, samo nagrywanie nie.
* **Roślina to encja.** Karta rysuje je seriami, ale CPU musi przejść każdą widoczną. Przy 150 tys. roślin to główny koszt klatki.
* **Wgrywanie tekstur pojedynczo.** Każda tekstura to osobne zgłoszenie i czekanie, więc start dużej sceny trwa dłużej, niż musi.

## 3. Dane i logika

* Ścieżki `assets/...` są względne: uruchamiaj programy z głównego katalogu repo albo z katalogu paczki.
* `JsonMap::load` nie usuwa encji poprzedniej mapy. Używaj osobnej sceny na mapę.
* Po zmianie mapy wysokości trzeba wywołać `buildMesh` i `uploadTo`.
* `.ktx2` wymaga biblioteki libktx w czasie budowania.
* Tekstury osadzone w glTF rozpakowują się w całości do RGBA8, co chwilowo zużywa pamięć.
* Szkielet ma najwyżej 64 kości.

## 4. Plan rozwoju

Pomysły ułożone od najlepszego stosunku zysku do pracy:

1. **Automatyczna ekspozycja** - histogram jasności w compute i powolne dopasowanie; HDR i krzywe już są.
2. **Kępy roślin** - jedna encja na kilkadziesiąt roślin, z buforem instancji. Usuwa główny koszt CPU w lesie.
3. **Asynchroniczne wczytywanie** - dekodowanie na `JobSystem`, wgrywanie partiami przez kolejkę transferową, tekstura zastępcza do czasu gotowości.
4. **Wielowątkowe nagrywanie poleceń** - osobne bufory poleceń na kaskady i G-Buffer.
5. **Render graph** - przebiegi deklarują, co czytają i piszą, a bariery powstają same. Dziś kolejność i bariery są pisane ręcznie, co jest czytelne do nauki, ale trudniejsze do rozbudowy.
6. **Wektory ruchu i TAA** - otwierają też drogę do lepszego powiększania obrazu.
7. **Mesh shadery i odrzucanie na karcie** - klastry trójkątów zamiast całych siatek.
8. **ECS w ciągłych tablicach** - dane jednego typu obok siebie w pamięci.

W Osadnikach brakuje animacji szkieletowych osadników; chodzenie i machanie są zrobione przesuwaniem części modelu.

---

← [Rozwiązywanie problemów](03_rozwiazywanie_problemow.md) · [Spis treści](../README.md) · [O tej dokumentacji i o komentarzach w kodzie](05_o_dokumentacji.md) →
