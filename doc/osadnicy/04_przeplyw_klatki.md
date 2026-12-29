# Osadnicy: przepływ jednej klatki

Pierwsze pytanie przy czytaniu dużej gry brzmi: **co się dzieje w każdej klatce i w jakiej kolejności?**
Ta strona prowadzi od pętli silnika do konkretnych funkcji gry. Odnośniki prowadzą do plików,
a szczegóły algorytmów są w [Algorytmy i struktury danych w 10_settlers](02_algorytmy.md), odpowiedzialności klas w [Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry](03_architektura_ekonomii.md).

## Od silnika do świata

```
Engine (pętla)                       engine/app/engine.cpp
 └─ onUpdate(dt)  ->  SettlersApp::update            app_core.cpp
     ├─ wejście gracza, kamera, HUD                  app_input.cpp, app_hud.cpp
     └─ advanceSimulation(dt)                        app_core.cpp
         ├─ World::simulate(krok)  x N               world_update.cpp   (stan gry)
         └─ World::present(dt)     x 1               world_update.cpp   (grafika)
```

`advanceSimulation` dzieli czas gry tej klatki (`dt` × prędkość) na krótkie kroki (najwyżej 0,05 s,
najwyżej 12 na klatkę). Przy prędkości x24 `simulate` biegnie wiele razy, a `present` zawsze raz.
**Zasada:** `simulate` zmienia stan gry i nie dotyka grafiki, `present` tylko pokazuje stan.

## Jeden krok symulacji: `World::simulate`

| # | Krok | Funkcja | Plik |
|---|---|---|---|
| 1 | (szukanie wrogów w pobliżu korzysta z drzewa AABB fizyki z kroku 4 - bez osobnej przebudowy) | - | unit_crowd.h |
| 2 | zapasy frakcji, ludność, nowi osadnicy, przydział prac | `refreshFactionResources`, `updateFactions` → `dispatchJobs` | world_economy.cpp, world_jobs.cpp |
| 3 | każda jednostka: automat stanów | `updateUnit` → `updateSettler` / `updateSoldier` / `Transport::updateCarrier` | world_settlers.cpp, world_combat.cpp, transport_carrier.cpp |
| 4 | tłum: rozpychanie solverem fizyki (kule jednostek), ustępowanie | `UnitCrowd::update` → `Crowd::update` | unit_crowd.cpp, engine/feature/ai/crowd.cpp |
| 5 | budynki (kroki poniżej) | `updateBuildings` | world_update.cpp |
| 6 | flagi i transport: rozładunek przy magazynie, zlecenia dla tragarzy | `updateFlags` → `Transport::assignTransportJobs` | world_logistics.cpp, transport_dispatch.cpp |
| 7 | pociski, efekty, drzewa i skały | `updateProjectiles`, `updateEffects`, `updateNodes` | world_combat.cpp, world_update.cpp |
| 8 | komputerowy przeciwnik | `AiPlanner::update` | ai_planner.cpp |
| 9 | skutki zmiany granic: pożar, przejęcie dróg, łup | `Territory::simulate` | territory_capture.cpp |
| 10 | zwycięstwo | `checkVictory` | world_update.cpp |

### Krok 5 w szczegółach - `updateBuildings`

Pętla po budynkach to spis treści, każdy krok to osobna funkcja:

```cpp
refreshRepairState(b);                 // stan naprawy
if (b.sleeping) continue;              // uśpiony warsztat nic nie robi
updateWorkshopFlow(id, dt);            // flaga pełna? zamówienie wejść (co 1 s), ostrzeżenie o braku
updateWorkResourceCheck(b, dt);        // drwal / kamieniarz: czy są jeszcze surowce (co 2 s)
if (koszary) {
    updateAutoRecruit(id, dt);         // auto-rekrutacja uzupełnia kolejkę
    updateBarracksTraining(id, dt);    // osadnik -> koszary -> szkolenie -> promoteToSoldier
}
updateBuildingDefense(id, dt);         // wieża z załogą i zamek strzelają
```

Rytm tych kroków (1 s, 2 s) i odstępy między powtórzeniami komunikatów są stałymi w
[`settlers_defs.h`](../../examples/10_settlers/rules/settlers_defs.h) (`kInputRequestInterval`, `kProblemMessageInterval`...).

### Krok 6 w szczegółach - przydział tragarza

`Transport::assignTransportJobs` dla każdego czekającego tragarza porównuje dwie oferty:

1. `bestPickup` - flaga z towarem do zabrania (bliżej i więcej towaru = lepiej),
2. `bestDelivery` - opłacone zlecenie dostawy (place budowy mają lekką premię).

Wygrywa niższa ocena: `startDelivery` albo `startPickup` (ten wybiera magazyn `nearestStoreWithRoom`
i rodzaj towaru). Wybór „najlepszego kandydata” to w całym kodzie [`ArgMin`](../../engine/core/arg_min.h)
z silnika - zamiast ręcznego `float best = 1e9f; if (d < best) ...`.

### Krok 9 w szczegółach - zmiana granic

Wieża powstała, padła albo została zdobyta → `markTerritoryChanged()`. W najbliższym kroku
`Territory::applyChanges`:

1. `burnBuildingsOnLostLand` - budynki na cudzym już terenie płoną, zdobywca dostaje łup
   (`salvageOf` kosztu + zapasy),
2. `takeOverRoadsOnLostLand` - flagi i drogi w całości na nowym terenie przechodzą na zdobywcę
   (`World::transferFlag`), drogi przecinające granicę znikają,
3. `dropLoot` - łup na flagi zdobywcy (najpierw połączone z siecią), w razie potrzeby nowe flagi
   ([`searchRings`](../../engine/core/ring_search.h)).

## Raz na klatkę: `World::present`

| Krok | Funkcja | Plik |
|---|---|---|
| mgła wojny (kilka razy na sekundę czasu rzeczywistego) | `updateFogOfWar` | world_fog.cpp |
| słupki granic, gdy granice albo odkryty teren się zmieniły | `Territory::present` | territory.cpp |
| pozycje, obroty i animacje modeli | `syncVisuals`, `presentNodes` | world_update.cpp |
| modele towarów na flagach | `syncFlagVisuals` | world_roads.cpp |

## Komunikaty dla gracza

Świat mówi, **co** się stało, a nie jakim kolorem to pokazać:

```cpp
if (b.faction == kPlayer && messageDue(b.repairMsgTime, kRepairMessageInterval))
    pushMessage("Naprawa wstrzymana - brak desek", MsgKind::Warning);
```

`MsgKind` (Info, Good, Warning, Danger, Neutral) ma jedną tabelę kolorów w `world_state.h`,
a `messageDue` pilnuje, żeby ten sam problem nie zalewał ekranu.

## Testy

`SETTLERS_UITEST=1` - scenariusz w [`app_tests.cpp`](../../examples/10_settlers/test/app_tests.cpp) wstrzykuje zdarzenia
myszy i klawiatury, a w jednej klatce uruchamia testy symulacji z `tests_economy.cpp`, `tests_military.cpp`
i `tests_systems.cpp`. Testy biegną kolejno na **jednym świecie** - test, który zostawia ślady albo zależy od
stanu mapy, sam przygotowuje warunki (np. wycina drzewa wokół myśliwego, zeruje mgłę przez
`TestAccess::forgetExplored`). Do wnętrza `World` testy wchodzą tylko przez
[`world_test_access.h`](../../examples/10_settlers/test/world_test_access.h).

---

← [Ekonomia i AI: odpowiedzialności, SOLID i rozszerzanie gry](03_architektura_ekonomii.md) · [Spis treści](../README.md)
