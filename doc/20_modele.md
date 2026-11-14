# Modele 3D: 3DS, MD2, glTF

Wyjaśnienie interpolacji klatek, macierzy inverse bind i ważonego skinningu:
[29_algorytmy_silnika.md](29_algorytmy_silnika.md).

Pliki: `engine/object/model_3ds.*`, `model_md2.*`, `gltf/model_gltf.*`,
`engine/core/engine_map.cpp` (ładowanie z map).

Silnik obsługuje trzy formaty o różnych zastosowaniach:

| Format | Typ | Animacja | Uwagi |
|---|---|---|---|
| **3DS** | statyczny, hierarchia obiektów | keyframe (opcjonalnie) | klasyka, własny parser |
| **MD2** | statyczny + klatki | morfing na CPU | Quake II, proste postacie |
| **glTF/GLB** | PBR, materiały | szkieletowa na GPU | nowoczesny standard |

Wszystkie trafiają do `MeshManager` jako `MeshData` + `Material`, więc dalszy
potok jest wspólny.

## 0. Najważniejsze struktury modeli

| Struktura | Co to jest | Rola |
|---|---|---|
| `Model3ds` | Loader 3DS | Chunki, obiekty, materiały, `MeshData` |
| `Model3ds::t3DObject` | Obiekt 3DS | Wierzchołki, twarze, UV, hierarchia |
| `Model3ds::tMaterialInfo` | Materiał 3DS | Kolory, tekstura, przezroczystość |
| `Md2ModelData` | Model MD2 | Klatki, trójkąty, UV, siatka |
| `Md2AnimationState` | Stan animacji MD2 | Zakres klatek, prędkość, interpolacja |
| `GltfModel` | Model glTF | Prymitywy, animacje, skiny, węzły |
| `GltfPrimitive` | Część modelu glTF | `MeshData`, materiał, tekstury, jointy |
| `GltfTextureRef` | Tekstura glTF | Ścieżka pliku albo zdekodowane RGBA (GLB), `load` |
| `GltfSkinnedModel` | Model szkieletowy | Ładowanie i prymitywy instancji |
| `GltfSkinnedInstance` | Instancja animowana | Encje, bufor kości, `update` |

Pełny słownik: [00_slownik_pojec.md](00_slownik_pojec.md).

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

## 1. 3DS

```cpp
#include "object/model_3ds.h"

Model3ds model;
if (!model.load("assets/models/3ds/ludz/chlop.3ds")) return;

// materiały z pliku:
std::vector<MaterialHandle> mats;
for (const auto& srcPtr : model.materialList) {
    const auto& src = *srcPtr;
    Material m = Convert3dsMaterialToEngineMaterial(src);
    m.name = src.name;
    m.textureHandle = renderer->loadTexture(m.name, src.texturePath);
    mats.push_back(materialManager->add(m));
}

// obiekty (każdy to osobna siatka):
for (size_t i = 0; i < model.objectList.size(); ++i) {
    const auto& obj = *model.objectList[i];
    const std::string meshName = "chlop_" + std::to_string(i);
    meshManager->loadMesh(meshName, obj.mesh);

    Entity* e = scene->createEntity(meshName);
    e->addComponent<MeshComponent>(meshName)->materialHandle =
        obj.materialIndex >= 0 ? mats[obj.materialIndex] : MaterialHandle{};
}
```

`Model3ds`:

* parsuje chunki 3DS (drzewo) przez `readChunkBytes` / `readChunkString`
  (`tempChunkOwner_` pilnuje właściciela bieżącego chunku),
* buduje `MeshData` (pozycje, normalne, UV),
* konwertuje materiały (`ambient`, `diffuse`, `specular`, `shininess`,
  przezroczystość, `twoSided`),
* rozwiązuje ścieżki tekstur względem pliku modelu,
* trzyma listy `materialList` i `objectList` jako
  `std::vector<std::unique_ptr<...>>`.

W `03_flyaround` jest gotowa funkcja `add3dsModel`, która dodatkowo podstawia
teksturę zapasową, gdy plik z teksturą nie istnieje.

> 3DS jest formatem Z-up; loader konwertuje do Y-up silnika.

---

## 2. MD2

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

`Engine` potrafi robić to równolegle dla wielu instancji MD2 i animowanych glTF
(patrz `md2Instances_`, `md2Results_`, `currentBrainInstances_`).

---

## 3. glTF / GLB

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

`GltfPrimitive` nie trzyma już ścieżek tekstur: każde pole to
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

## 4. Ładowanie z mapy

`Engine::loadMap` obsługuje sekcje:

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

## 5. Współrzędne i normalne

* 3DS: Z-up → konwersja do Y-up w loaderze.
* MD2: Y-up, skala zwykle 1 jednostka = 1 cal? — dopasuj `TransformComponent`.
* glTF: Y-up, jednostki metryczne.

Normalne:

* 3DS/MD2 — liczone lub z pliku,
* glTF — z pliku; jeśli brak stycznych, `perturbNormal` użyje przybliżenia.

Modele są dzielone na **prymitywy** (sub-meshe), każdy z własnym materiałem.
Jedna encja może mieć wiele `MeshComponent` (dzieci), albo jeden prymityw.

---

## 6. Sprzątanie

* `MeshManager::removeMesh(name)` dla siatek wczytanych w runtime,
* `GltfSkinnedModel::cleanup()` i `GltfSkinnedInstance::cleanup()` dla kości,
* `Model3ds::unload()` dla danych CPU.

W `Engine::clearMapFeatures` modele animowane z poprzedniej mapy są zwalniane
przed wczytaniem nowej.

---

## 7. Pułapki

* **Brak pliku tekstury w 3DS** — `texturePath` może być względny/inny; użyj
  fallbacku (jak w `03_flyaround`).
* **MD2 `updateMesh` z wątku roboczego** — Vulkan wymaga wątku głównego.
* **Tekstury w glTF** — PNG/JPG osadzone w pliku dekoduje SDL3_image
  (`decodeImageRgba`), więc format musi być obsługiwany. Osobno `Renderer`
  wczytuje DDS/BMP/TGA, a `.ktx2` (BC/ASTC) przez `TextureAssetLoader` i
  opcjonalne libktx.
* **Skala modelu** — glTF bywa w metrach, 3DS w calach; ustaw
  `transform().scale`.
* **Zbyt wiele unikalnych siatek** — każda instancja kopiuje dane; dla wielu
  takich samych obiektów lepiej użyć instancingu (cząsteczki/sprite) albo
  współdzielić `MeshHandle`.
* **Kości > 64** — shader ma `MAX_BONES = 64`; większe szkielety nie zmieszczą
  się w buforze.
