# Liny i tkaniny: XPBD

Plik: `engine/physics/cloth.*`. Przykład: strefa tkanin w `12_physics` (flaga, lina, hamak).

## W skrócie

Tkanina to siatka punktów połączonych więzami długości. Metoda XPBD poprawia od razu położenia punktów, więc nie „wybucha” przy sztywnym materiale tak jak układ sprężyn.

Tkanina to siatka **cząstek** (punktów z masą) połączonych **więzami odległości**. Można by je łączyć sprężynami
(siła ~ rozciągnięcie), ale sztywna sprężyna wymaga bardzo małego kroku - inaczej "wybucha". **XPBD**
(*Extended Position Based Dynamics*) poprawia od razu **położenia**:

```
1. przewidywanie:  v += (g + wiatr/opór) * h ;  x_stare = x ;  x += v * h
2. dla każdego więzu C = |x1 - x2| - L  (o ile jest za długi/za krótki):
       α̃ = α / h²                         α - podatność [m/N]: 0 = nierozciągliwy
       Δλ = -C / (w1 + w2 + α̃)            w = 1/masa (przypięta cząstka: w = 0)
       x1 += w1 * Δλ * n ;  x2 -= w2 * Δλ * n      n - kierunek od x2 do x1
3. prędkość z przesunięcia:  v = (x - x_stare) / h
```

Dlaczego to działa: więz przesuwa oba końce wzdłuż łączącej je linii, lżejszy bardziej (tak samo impulsy solvera
brył dzielą się wg mas). Podatność `α` zamienia twardy więz w miękką sprężynę o **sztywności niezależnej od
kroku i liczby iteracji** - to jest "X" w XPBD; zwykłe PBD miękło przy większej liczbie iteracji.

**Małe kroki** (*small steps*, Müller i in. 2019): zamiast jednego kroku z 30 iteracjami - 32 kroki z jedną
iteracją (`ClothSettings::substeps`). Błąd maleje szybciej z długością kroku niż z liczbą iteracji. Pomiar
z komentarza w kodzie: hamak ze skrzynią 5 kg przy 6 krokach - skrzynia przelatuje, 16 - drga ±3 cm, 32 - leży.
Flaga i lina wystarczą 12-16.

Rodzaje więzów tkaniny (`Kind`): **rozciąganie** (sąsiedzi w siatce, `stretchCompliance = 0`), **ścinanie**
(przekątne, trochę miękkie) i **zginanie** (co druga cząstka, miękkie - materiał fałduje się zamiast łamać).

**Sprzężenie z bryłami** - najtrudniejsza część:

- *Zderzenia*: raz na klatkę każda cząstka pyta świat (`PhysicsWorld::penetrations` - kula cząstki powiększona
  o drogę w tej klatce) i każde trafienie zamienia w **płaszczyznę**, której cząstka nie przekroczy w żadnym małym
  kroku. Płaszczyzna ciała ruchomego płynie z jego prędkością.
- *Dwustronność*: gdy cząstka naciska na ciało dynamiczne, ciało dostaje przeciwny impuls. Ile "ustępuje" ciało,
  mówi jego **masa uogólniona** w punkcie: `1/m + (r × n) · I^-1 (r × n)` (`bodyInverseMass` w `cloth.cpp`) -
  dokładnie ten sam składnik co w masie efektywnej kontaktu. Tak hamak łapie skrzynię, a skrzynia naciąga hamak.
- *Bez odbijania*: korekta położenia zamienia się w kroku 3 w prędkość - cząstka i skrzynia "odskakiwałyby" od
  siebie i energia rosłaby. Dlatego po każdym kroku prędkość rozdzielania aktywnego kontaktu jest zerowana
  (zderzenie niesprężyste, `contactVelocities`).

**Kolejność w grze**: `cloth.step(dt, world)` **przed** `world.step(dt)` - impulsy tkaniny zmieniają prędkości ciał,
które świat zaraz przecałkuje.

```cpp
Cloth flag = Cloth::sheet(róg, {2.2f, 0, 0}, {0, -1.4f, 0}, 18, 12, 0.5f);   // 18 x 12 cząstek, 0,5 kg
for (int j = 0; j < flag.rows(); ++j) flag.pin(flag.index(0, j), flag.position(flag.index(0, j)));   // przy maszcie
flag.settings().wind = {6, 0, 0};
// co klatkę:
flag.step(dt, world);  world.step(dt);
meshes->updateMesh("flaga", siatkaZ(flag.positions(), flag.triangles()));      // siatka zmieniana co klatkę
```

Chwyt myszą (12_physics, prawy przycisk): `raycast` znajduje cząstkę pod kursorem, `grab`/`moveGrab` ciągną ją
**miękkim** więzem do punktu (`grabCompliance`) - siła rośnie z odległością jak sprężyna, więc przypiętą flagę da
się naciągnąć, ale nie wyrwać z zaczepów.

**Ograniczenia**: brak zderzeń tkaniny z samą sobą; ciało podtrzymywane przez tkaninę nie zasypia; koszt rośnie
z `substeps` x liczba więzów.

## Dlaczego tak

| Metoda | Zaleta | Wada |
|---|---|---|
| sprężyny + jawne całkowanie | kilkanaście linii kodu | sztywna tkanina wymaga bardzo małych kroków |
| całkowanie niejawne (Baraff, Witkin) | duże kroki, sztywny materiał | układ równań w każdym kroku |
| PBD | stabilne i proste | sztywność zależy od liczby iteracji |
| **XPBD z małymi krokami** | stabilne, a sztywność ma jednostkę fizyczną | koszt rośnie z liczbą podkroków |

Tkanina nie używa solvera brył: tam zmieniamy prędkości, tutaj położenia. Łączy je wymiana impulsów w punktach styku.
Podkroków jest tyle, ile wymaga najtrudniejszy przypadek: flaga 16, hamak ze skrzynią 32.

Literatura: M. Macklin, M. Müller i in., *XPBD* (2016) oraz *Small Steps in Physics Simulation* (2019).

---

← [Przeguby, ragdoll, pojazdy, postać i woda](04_przeguby_pojazdy_postac.md) · [Spis treści](../README.md) · [Rozpad brył: komórki Voronoi](06_rozpad_voronoi.md) →
