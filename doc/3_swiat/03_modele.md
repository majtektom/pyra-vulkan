# Modele 3D: 3DS, MD2, glTF

Interpolacja klatek, macierze kości i ważony skinning: [Animacja: klatki, kości i mieszanie póz](04_animacja.md).

Pliki: `engine/object/model_3ds.*`, `model_md2.*`, `gltf/model_gltf.*`,
`engine/app/json_map.cpp` (ładowanie z map).

Silnik obsługuje trzy formaty o różnych zastosowaniach:

| Format | Typ | Animacja | Uwagi |
|---|---|---|---|
| **3DS** | statyczny, wiele obiektów | brak (sekcji animacji nie czytamy) | klasyka, własny parser |
| **MD2** | statyczny + klatki | morfing na CPU | Quake II, proste postacie |
| **glTF/GLB** | PBR, materiały | szkieletowa na GPU | nowoczesny standard |

Wszystkie trafiają do `MeshManager` jako `MeshData` + `Material`, więc dalszy
potok jest wspólny.

## Najważniejsze struktury modeli

| Struktura | Co to jest | Rola |
|---|---|---|
| `Model3ds` | Zawartość pliku 3DS | Listy materiałów i obiektów |
| `Object3ds` | Obiekt 3DS | Nazwa, numer materiału, `MeshData` |
| `Material3ds` | Materiał 3DS | Kolory, tekstury, przezroczystość, `twoSided` |
| `Md2ModelData` | Model MD2 | Klatki, trójkąty, UV, siatka |
| `Md2AnimationState` | Stan animacji MD2 | Zakres klatek, prędkość, interpolacja |
| `GltfModel` | Model glTF | Prymitywy, animacje, skiny, węzły |
| `GltfPrimitive` | Część modelu glTF | `MeshData`, materiał, tekstury, jointy |
| `GltfTextureRef` | Tekstura glTF | Ścieżka pliku albo zdekodowane RGBA (GLB), `load` |
| `GltfSkinnedModel` | Model szkieletowy | Ładowanie i prymitywy instancji |
| `GltfSkinnedInstance` | Instancja animowana | Encje, bufor kości, `update` |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

```plantuml
@startuml
title Od pliku do encji
start
:load (3DS / MD2 / glTF);
:MeshData + materiały + animacje;
:MeshManager::loadMesh\n(bufory GPU);
:MaterialManager::add\n(potoki);
:Scene::createEntity;
:MeshComponent + transformacja;
:RenderExtractionSystem\n(RenderPacket);
stop
@enduml
```

---

## 3DS

```cpp
#include "object/model_3ds.h"

const std::optional<Model3ds> model = load3dsModel("assets/models/3ds/ludz/chlop.3ds");
if (!model) return;   // powód jest w logu

// materiały z pliku:
std::vector<MaterialHandle> mats;
for (const Material3ds& src : model->materials) {
    Material m = materialFrom3ds(src);
    m.name = src.name;
    if (!src.texturePath.empty()) m.textureHandle = renderer->loadTexture(m.name, src.texturePath);
    mats.push_back(materialManager->add(m));
}

// obiekty (każdy to osobna siatka):
for (size_t i = 0; i < model->objects.size(); ++i) {
    const Object3ds& obj = model->objects[i];
    const std::string meshName = "chlop_" + std::to_string(i);
    meshManager->loadMesh(meshName, obj.mesh);

    Entity* e = scene->createEntity(meshName);
    e->addComponent<MeshComponent>(meshName)->materialHandle =
        obj.materialIndex >= 0 ? mats[obj.materialIndex] : MaterialHandle{};
}
```

Prościej: `loadStaticModel` + `spawnStaticModel` (`object/static_model.h`) robią to wszystko i scalają obiekty o tym samym materiale.

`load3dsModel`:

* przechodzi drzewo kawałków (chunk = numer, długość, dane) przez `ByteReader`, który pilnuje końca danych,
* buduje `MeshData` (pozycje, normalne, UV),
* konwertuje materiały (`ambient`, `diffuse`, `specular`, `shininess`,
  przezroczystość, `twoSided`),
* rozwiązuje ścieżki tekstur względem pliku modelu,
* zwraca zwykłe struktury (`materials`, `objects`), a uszkodzony plik daje `std::nullopt` i wpis w logu.

W `03_flyaround` jest gotowa funkcja `add3dsModel`, która dodatkowo podstawia
teksturę zapasową, gdy plik z teksturą nie istnieje.

> 3DS jest formatem Z-up; loader konwertuje do Y-up silnika.

---

## MD2

```cpp
#include "object/model_md2.h"

Md2ModelData model = loadMd2Model("assets/models/md2/goblin/goblin.md2");
Md2AnimationState anim;
anim.startFrame = 0;
anim.endFrame = 20;
anim.speed = 10.0f;

MeshManager* meshes = engine.getMeshManager();
meshes->loadMesh("goblin", model.triangles);

engine.onUpdate = [&](float dt, Engine&) {
    MeshData out;
    animateMd2(model, anim, dt, out);
    meshes->updateMesh("goblin", out);   // tylko wątek główny
};
```

MD2 to **animacja klatkowa** (morfing): każda klatka ma własne pozycje
wierzchołków, a `animateMd2` interpoluje między dwiema klatkami. Wynik jest
wysyłany do bufora host-visible (`updateMesh`), bo zmienia się co klatkę.

`Engine` robi to równolegle dla wielu instancji MD2 i animowanych glTF (`JobSystem::parallelFor`).

---

## glTF / GLB

### Statyczny model

```cpp
#include "object/gltf/model_gltf.h"

GltfModel model = loadGltfModel("assets/models/gLTF/toycar/bin/ToyCar.glb");

for (size_t i = 0; i < model.primitives.size(); ++i) {
    const auto& prim = model.primitives[i];
    const std::string meshName = "auto_" + std::to_string(i);
    engine.getMeshManager()->loadMesh(meshName, prim.mesh);

    // Tekstura z pliku albo osadzona w GLB - GltfTextureRef::load wybiera źródło.
    auto load = [&](const GltfTextureRef& source, const char* suffix) {
        return source.empty() ? TextureHandle{} : source.load(*renderer, meshName + suffix);
    };
    Material m;
    m.name = prim.materialName;
    m.textureHandle = load(prim.baseColorTexture, "_albedo");
    m.normalMapHandle = load(prim.normalTexture, "_normal");
    if (m.normalMapHandle.isValid()) m.bumpIntensity = 1.0f;
    m.metallicRoughnessTextureHandle = load(prim.ormTexture, "_orm");
    m.occlusionTextureHandle = load(prim.occlusionTexture, "_occ");
    m.emissiveTextureHandle = load(prim.emissiveTexture, "_em");
    m.color = prim.baseColor;

    Entity* e = scene->createEntity(meshName);
    e->addComponent<MeshComponent>(meshName)->materialHandle =
        engine.getMaterialManager()->add(m);
}
```

`loadGltfModel` (tinygltf) obsługuje:

* geometrię (pozycje, normalne, UV, styczne),
* materiały PBR (baseColor, metallic/roughness, normal, occlusion, emissive),
* tekstury osadzone (GLB) i zewnętrzne,
* animacje i skiny (dane dla animacji szkieletowej),
* hierarchię węzłów (`nodeTransforms`, `nodeParents`).

Każda tekstura w `GltfPrimitive` to
`GltfTextureRef { std::string path; std::vector<uint8_t> rgba; uint32_t width, height; }`
(`baseColorTexture`, `normalTexture`, `ormTexture`, `occlusionTexture`,
`emissiveTexture`). `GltfTextureRef::load` wczytuje plik przez
`Renderer::loadTexture`, a teksturę osadzoną w GLB przekazuje przez
`Renderer::loadTextureFromRgba8` (dekodowanie `decodeImageRgba` z SDL3_image) —
bez zapisywania tymczasowych BMP do `/tmp`.

### Animacja szkieletowa

```cpp
GltfSkinnedModel model;
model.load(&renderer, &meshes, &materials, &assets,
           "assets/models/gLTF/goblin/goblin.glb");

GltfSkinnedInstance inst;
inst.initialize(&renderer, model);
Entity* root = inst.instantiate(scene, "goblin");

engine.onUpdate = [&](float dt, Engine&) {
    inst.update(dt, /*animIdx*/ 1 /* jog_fwd_loop */, /*speed*/ 1.0f);
};
```

`GltfSkinnedInstance`:

* tworzy encje dla prymitywów,
* trzyma bufor macierzy kości (`kBoneSlots = kFramesInFlight + 1` — GPU może
  jeszcze czytać klatki w locie, więc zapis idzie do następnego slotu),
* aktualizuje animację (`evaluateAnimation`) i wysyła macierze,
* podaje bufor kości instancji push descriptorem (set 1, binding 0); renderer
  dostaje `boneBuffer` / `boneOffset` / `boneRange` z encji,
* wspólny `skinVertexBuffer` (jointy + wagi) to `std::unique_ptr<VulkanBuffer>`
  w `GltfPrimitiveInstanceInfo`.

Shader `gbuffer_skinned` czyta `SkinVertex` (jointy + wagi) i macierze kości,
więc deformacja dzieje się **na GPU** — CPU tylko liczy macierze.

Szczegóły animacji:

* `GltfAnimation` — kanały (translacja/rotacja/skala) z czasami,
* `evaluateAnimation(model, animIdx, time, jointMatrices)` — interpolacja,
* `getAnimationDuration(model, animIdx)`.

---

## Ładowanie z mapy

`JsonMap::load` obsługuje sekcje:

```json
{
  "static_models_3ds": [
    { "model_path": "...", "texture": "...", "disableAlpha": false,
      "instances": [ { "position": {"x":0,"y":0,"z":0}, "rotation": {"x":0,"y":0,"z":0} } ],
      "scale": {"x":1,"y":1,"z":1}, "snap_to_terrain": true, "terrain_offset": 0.0 }
  ],
  "characters_md2": [ { "model_path": "...", "name": "...", "position": {"x":0,"y":0,"z":0},
                       "texture_path": "...", "normalmap_path": "...", "anim_speed": 10.0 } ],
  "gltf_models":    [ { "model_path": "...", "instances": [ { "position": {"x":0,"y":0,"z":0} } ] } ],
  "gltf_skinned_models": [ { "model_path": "...", "instances": [ { "position": {"x":0,"y":0,"z":0} } ] } ]
}
```

Dla modeli wieloczęściowych tworzona jest **encja-korzeń** + encje-dzieci.
`snap_to_terrain` dodaje `TerrainPlacementComponent`, więc model stoi na terenie
nawet na zboczu. 3DS dodatkowo obsługuje `random_instances` (`count`,
`min_height`).

Każdy wpis `gltf_skinned_models` tworzy **własny** `GltfSkinnedModel`, a każda
instancja z `instances` — własny `GltfSkinnedInstance` (osobny bufor kości i
przesunięty czas animacji). W jednej mapie może więc być wiele różnych modeli.

---

## Współrzędne i normalne

* 3DS: Z-up → konwersja do Y-up w loaderze.
* MD2: jednostki gry Quake II (postać ma kilkadziesiąt jednostek) — dopasuj skalę w `TransformComponent`.
* glTF: Y-up, jednostki metryczne.

Normalne:

* 3DS/MD2 — liczone lub z pliku,
* glTF — z pliku; jeśli brak stycznych, `perturbNormal` użyje przybliżenia.

Modele są dzielone na **prymitywy** (sub-meshe), każdy z własnym materiałem.
Jedna encja może mieć wiele `MeshComponent` (dzieci), albo jeden prymityw.

---

## Sprzątanie

* `MeshManager::removeMesh(name)` dla siatek wczytanych w runtime,
* `GltfSkinnedModel::cleanup()` i `GltfSkinnedInstance::cleanup()` dla kości,
* `Model3ds::unload()` dla danych CPU.

W `JsonMap::clear` modele animowane z poprzedniej mapy są zwalniane
przed wczytaniem nowej.

---

## Dlaczego tak

| Format | Dlaczego jest w silniku |
|---|---|
| **glTF** | otwarty standard „do wyświetlania”: PBR, kości i animacje w jednym pliku, a tablice danych idą prawie wprost do buforów karty. Dla nowych modeli wybieraj ten |
| **3DS** | prosty format z drzewem bloków - dobra lekcja czytania pliku binarnego, a w sieci jest wiele darmowych modeli |
| **MD2** | najprostsza możliwa animacja: każda klatka to pełny zestaw punktów |

FBX pominęliśmy: zamknięty format wymaga dużego SDK. Każdy taki model można zamienić na glTF w Blenderze.

Wszystkie loadery czytają plik przez `ByteReader` (`core/byte_reader.h`) albo sprawdzane akcesory glTF: uszkodzony plik kończy się wyjątkiem, a nie odczytem cudzej pamięci. Jak
silnik upraszcza duże modele, opisuje [Poziomy szczegółów: LOD, uproszczone siatki i impostory](../2_renderer/11_poziomy_szczegolow.md).

## Pułapki

* **Brak pliku tekstury w 3DS** — `texturePath` może być względny/inny; użyj
  fallbacku (jak w `03_flyaround`).
* **MD2 `updateMesh` z wątku roboczego** — Vulkan wymaga wątku głównego.
* **Tekstury w glTF** — PNG/JPG osadzone w pliku dekoduje SDL3_image
  (`decodeImageRgba`), więc format musi być obsługiwany. Osobno `Renderer`
  wczytuje DDS/BMP/TGA, a `.ktx2` (BC/ASTC) przez `TextureAssetLoader` i
  opcjonalne libktx.
* **Skala modelu** — glTF bywa w metrach, 3DS w calach; ustaw
  `transform().scale`.
* **Zbyt wiele unikalnych siatek** — wiele takich samych obiektów ma mieć tę samą nazwę siatki i ten sam
  materiał; renderer sam połączy je w jedną serię instancji.
* **Kości > 64** — shader ma `kMaxBones = 64`; większe szkielety nie zmieszczą
  się w buforze.

---

← [Teren krok po kroku: wyprowadzenie algorytmów](02_teren_wyprowadzenie.md) · [Spis treści](../README.md) · [Animacja: klatki, kości i mieszanie póz](04_animacja.md) →
