# Roślinność i siatka pomocnicza

Pliki: `engine/object/vegetation/*`, `grid_renderer.*`, shader `vegetation/vegetation.slang`.

W silniku są dwa sposoby na rośliny:

| | `VegetationSystem` | modele z `spawnStaticModel` + `addTreeLods` |
|---|---|---|
| Wygląd | źdźbła i krzewy z kilku trójkątów | modele 3DS/glTF z liśćmi |
| Ruch | wiatr w shaderze wierzchołków | nieruchome |
| Skala | łąka blisko kamery | las na całej mapie (poziomy LOD, impostory, komórki) |
| Przykład | 09_vegetation | 08_game, 11_rpg |

## Roślinność (`VegetationSystem`)

`VegetationSystem` to `ISceneSystem`, który generuje instancje roślin na terenie.

```cpp
auto veg = std::make_unique<VegetationSystem>(*meshes, *mats, *materialSystem);

VegetationSpecies trawa;
trawa.name = "trawa";
trawa.type = VegetationType::Grass;
trawa.meshName = "trawa_mesh";
trawa.materialHandle = grassMaterial;
trawa.density = 0.8f;
trawa.minScale = 0.8f;
trawa.maxScale = 1.4f;
trawa.slopeMax = 30.0f;
trawa.snapToTerrain = true;
veg->addSpecies(trawa);

veg->generate(*scene, worldSize, centerX, centerZ,
              [terrain](float x, float z) { return terrain->getHeight(x, z); });
scene->addSystem(std::move(veg));
```

Cechy:

* `density`, `minScale/maxScale`, `minHeight/maxHeight`, `slopeMax`,
* `snapToTerrain` — Y z terenu,
* `generate` i `generatePaired` korzystają ze wspólnych `slopeDegrees()` i
  `placeEntity()` (filtr nachylenia i tworzenie encji w jednym miejscu),
* dwa warianty (`generatePaired`) dla mieszanych lasów,
* wiatr: `setWindTime`, `setWindStrength` (shader `vegetation.slang`),
* gotowe siatki: `createGrassBladeMesh`, `createBushMesh`.

Renderowanie: materiał `vegetation` (alpha, dwustronny, bez zapisu głębi),
instancing. Trawa i liście używają `alphaMaskCutoff` — piksele poniżej progu są
odrzucane (bez sortowania).

**Wiatr** przesuwa wierzchołek tym mocniej, im wyżej leży na roślinie: korzeń stoi, a czubek się kołysze. Przesunięcie zależy też od miejsca w świecie, więc łąka faluje, zamiast ruszać się cała naraz.

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| encja na roślinę + automatyczne serie | osobny bufor instancji na kępę (chunk) | roślinę można usunąć, zasłonić i odrzucić jak każdy obiekt; kosztuje to CPU przy setkach tysięcy sztuk |
| próg alfy (`discard`) | mieszanie alfą | nie trzeba sortować, a trawa trafia do G-Buffera i dostaje cienie |
| ruch w shaderze | animacja na CPU | ani jeden bufor nie zmienia się co klatkę |

Las z dużej liczby roślin opisują [Odrzucanie, sortowanie i instancing](../2_renderer/10_odrzucanie_i_instancing.md) i [Poziomy szczegółów: LOD, uproszczone siatki i impostory](../2_renderer/11_poziomy_szczegolow.md).

---

## Grid — siatka pomocnicza

```cpp
auto grid = std::make_shared<GridRenderer>();
GridConfig cfg;
cfg.enabled = true;
cfg.size = 200.0f;
cfg.spacing = 10.0f;
cfg.color = {0.5f, 0.5f, 0.5f};

grid->configure(cfg, shaderPath("grid"));
grid->setEnabled(true);
renderer->addFeature(grid);
```

Rysowana po obiektach nieprzezroczystych, z testem głębokości. Przydatna
w edytorze/testach, nie w grze.

---

## Typowy zestaw sceny

```cpp
renderer->addFeature(skydome);     // BeforeOpaque
renderer->addFeature(ocean);       // AfterTransparent
renderer->addFeature(volumetricFog); // AfterTransparent
// grid tylko w debug
```

Kolejność dodawania ma znaczenie dla `Overlay` (odwrócona), ale dla
`BeforeOpaque`/`AfterTransparent` liczy się etap, nie kolejność.

## Pułapki

* **Ocean bez kopii sceny** — `needsSceneColor` musi być `true`; inaczej dostanie
  śmieci albo nie zadziała.
* **Skybox zasłania scenę** — zapis głębokości musi być wyłączony; builder robi
  to przez `.depth(true, false, LESS_OR_EQUAL)`.
* **Dwa nieba naraz** — skydome i skybox rysują to samo; wybierz jedno.
* **Roślinność na wodzie** — `minHeight` i `slopeMax` filtrują, ale sprawdź
  `waterLevel`.
* **Brak `snapToTerrain`** — rośliny wiszą/toną na zboczach.
* **Mgła wolumetryczna bez słońca** — ustaw `sunDirection`; `Engine` robi to
  automatycznie, jeśli w scenie jest światło kierunkowe.
* **Zbyt gęsta roślinność** — rysowania łączą się w serie instancji, ale każda roślina to osobna encja (koszt CPU);
  ogranicz `density`.

---

← [Mgła: odległościowa, wolumetryczna i mgła wojny](07_mgly.md) · [Spis treści](../README.md) · [Sprite'y](09_sprite.md) →
