# Rozpad brył: komórki Voronoi

Plik: `engine/physics/fracture.*`. Przykład: strefa rozbijania w `12_physics`.

Jak rozbić kamień na wiarygodne odłamki? **Diagram Voronoi**: losujemy wewnątrz bryły punkty-**zarodki**. Komórka
zarodka to wszystkie punkty bryły, którym ten zarodek jest najbliższy. Komórki wypełniają bryłę bez szczelin
i bez nakładania - idealne odłamki.

Jak policzyć komórkę? Zaczynamy od **całej bryły** i obcinamy ją **płaszczyzną dwusieczną** z każdym innym
zarodkiem ("połowa drogi między mną a sąsiadem", normalna wzdłuż różnicy zarodków). Kluczowa obserwacja:
**bryła wypukła obcięta płaszczyzną jest dalej wypukła** - więc każdy odłamek jest otoczką wypukłą (`ConvexHull`),
zwykłym kształtem fizyki, który toczy się i leży jak kamień (GJK obsłuży go bez zmian).

Obcinanie wielościanu płaszczyzną (`fracture.cpp`): każdą ścianę-wielokąt przycinamy jak w algorytmie
**Sutherlanda-Hodgmana** (wierzchołki po dobrej stronie zostają, krawędź przecinająca płaszczyznę daje nowy
wierzchołek w punkcie przecięcia). Wszystkie punkty przecięcia leżą na płaszczyźnie - układamy je kątem wokół
ich środka i dostajemy nową ścianę: **przełom**. `FracturePiece::outerFace` pamięta, która ściana jest
powierzchnią bryły, a która przełomem (gra rysuje przełom jaśniej).

Żeby wyglądało naturalnie, część zarodków (`impactFraction` = 60%) skupia się przy miejscu uderzenia - tam odłamki
są drobne, dalej duże. Okruchy mniejsze niż `minVolumeFraction` bryły są pomijane.

**Zachowanie fizyki** (`fractureBody`): masa odłamka = masa bryły × jego objętość / objętość bryły (gęstość ta
sama); prędkość odłamka = prędkość **punktu** bryły, w którym leży jego środek (`v + w × r` - obracająca się bryła
rozrzuca odłamki na boki), plus rozrzut `burstSpeed` od miejsca uderzenia. Pęd się zgadza, ruch jest ciągły.

**Kiedy pękać?** Decyduje gra. 12_physics liczy energię uderzenia ze zdarzeń zderzeń (`contactEvents`,
`ContactEvent::impulse` to prędkość zbliżania v [m/s]):

```
E = 0,5 * μ * v²,    μ = m1 * m2 / (m1 + m2)    (masa zredukowana; przy ziemi/ścianie μ = masa bryły)
```

Kula 2 kg przy 45 m/s - ok. 2 kJ, rozbija; blok 15 kg spadający z 3 m - ok. 0,45 kJ, zostaje cały (próg 600 J,
`kBreakEnergy` w `demo_fracture.cpp`).

**Pułapka**: slot usuniętego ciała może dostać pierwszy odłamek (ponowne użycie identyfikatorów). Gra musi
zapomnieć stare `BodyId` **przed** rozbiciem. Koszt: ok. 0,4 ms na 14 odłamków.

## Dlaczego tak

| Metoda | Dlaczego nie albo dlaczego tak |
|---|---|
| odłamki przygotowane w programie graficznym | pełna kontrola wyglądu, ale każdy obiekt trzeba przygotować ręcznie i zawsze pęka tak samo |
| cięcie losowymi płaszczyznami | proste, lecz daje długie, regularne kliny |
| **Voronoi wokół uderzenia** | każdy odłamek jest wypukły, więc od razu działa w fizyce, a drobnica skupia się w miejscu trafienia |
| metoda elementów skończonych | prawdziwe naprężenia, o rzędy wielkości wolniejsza |

Ograniczenie: rozbijać można pudła i otoczki wypukłe. Wklęsłą bryłę trzeba najpierw złożyć z wypukłych części.

## Zobacz sam

Ustaw 4, 14 i 60 zarodków. Kiedy odłamki przestają wyglądać jak kamień, a zaczynają jak żwir? Sprawdź czas rozbicia w `ENGINE_PROFILE=1`.

---

← [Liny i tkaniny: XPBD](05_liny_i_tkaniny.md) · [Spis treści](../README.md) · [GUI i HUD](../5_gra/01_gui.md) →
