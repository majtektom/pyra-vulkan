// Modele statyczne 3DS i glTF: wczytanie raz (siatki + materiały), wiele instancji w scenie.
#include "object/static_model.h"

#include <algorithm>
#include <cctype>
#include <limits>

#include "app/engine.h"
#include "core/entity.h"
#include "core/logger.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "object/gltf/model_gltf.h"
#include "object/model_3ds.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace engine3d {

namespace {
// Granice wszystkich wierzchołków siatki dopisane do b.
void growBounds(StaticModel& m, const MeshData& mesh, bool& first) {
    for (const Vertex& v : mesh.vertices) {
        const Vec3 p{v.position[0], v.position[1], v.position[2]};
        if (first) {
            m.boundsMin = m.boundsMax = p;
            first = false;
            continue;
        }
        m.boundsMin = {std::min(m.boundsMin.x, p.x), std::min(m.boundsMin.y, p.y), std::min(m.boundsMin.z, p.z)};
        m.boundsMax = {std::max(m.boundsMax.x, p.x), std::max(m.boundsMax.y, p.y), std::max(m.boundsMax.z, p.z)};
    }
}
} // namespace

StaticModel loadStaticModel3ds(Engine& engine, const std::string& path, const std::string& fallbackTexture, bool disableAlpha) {
    StaticModel out;
    const std::optional<Model3ds> loaded = load3dsModel(path);
    if (!loaded) return out;   // przyczyna jest już w logu
    const Model3ds& model = *loaded;
    Renderer* renderer = engine.getRenderer();
    MaterialManager* materials = engine.getMaterialManager();
    auto makeOpaque = [](Material& m) {
        m.blendMode = BlendMode::Disabled;
        m.depthWrite = true;
        m.cullMode = CullMode::Back;
    };

    std::vector<MaterialHandle> handles;
    for (size_t i = 0; i < model.materials.size(); ++i) {
        const auto& src = model.materials[i];
        Material material = materialFrom3ds(src);
        material.name = "static_3ds_mat_" + std::to_string(i) + "_" + path;
        if (disableAlpha) makeOpaque(material);
        // Tekstura z alfą (liście, kępy trawy) przy nieprzezroczystym materiale: odcięcie alfy w G-Bufferze zamiast
        // mieszania - jak liście glTF. Liście dostają wtedy to samo oświetlenie deferred co reszta sceny (odwrócona
        // normalna tylnej strony, mgła wolumetryczna, cienie) i instancing; mieszane szły osobnym przebiegiem
        // przezroczystych i wychodziły jaśniejsze od otoczenia (i od impostorów, object/impostor.h).
        else if (material.blendMode == BlendMode::Alpha && src.transparency >= 0.99f) {
            material.blendMode = BlendMode::Disabled;
            material.depthWrite = true;
            material.cullMode = CullMode::Disabled;
        }
        const std::string texturePath = src.texturePath.empty() ? fallbackTexture : src.texturePath;
        if (!texturePath.empty()) material.textureHandle = renderer->loadTexture(material.name + "_tex", texturePath, false, disableAlpha);
        handles.push_back(materials->add(material));
    }
    if (handles.empty() && !fallbackTexture.empty()) {
        Material material;
        material.name = "static_3ds_mat_default_" + path;
        material.textureHandle = renderer->loadTexture(material.name + "_tex", fallbackTexture, false, disableAlpha);
        makeOpaque(material);
        handles.push_back(materials->add(material));
    }

    // Obiekty z tym samym materiałem scalamy w jedną siatkę: stare drzewka 3DS mają po 60-90 obiektów
    // (każda gałązka osobno) - bez scalania 100 drzew to ~9000 rysowań na klatkę, po scaleniu ~200.
    std::vector<MeshData> merged(std::max<size_t>(1, handles.size()));
    bool first = true;
    for (size_t i = 0; i < model.objects.size(); ++i) {
        const auto& object = model.objects[i];
        if (object.mesh.vertices.empty()) continue;
        const int index = object.materialIndex;
        const size_t slot = (index >= 0 && index < static_cast<int>(merged.size())) ? static_cast<size_t>(index) : 0;
        MeshData& dst = merged[slot];
        const auto base = static_cast<uint32_t>(dst.vertices.size());
        dst.vertices.insert(dst.vertices.end(), object.mesh.vertices.begin(), object.mesh.vertices.end());
        for (uint32_t idx : object.mesh.indices) dst.indices.push_back(base + idx);
        growBounds(out, object.mesh, first);
    }
    for (size_t m = 0; m < merged.size(); ++m) {
        if (merged[m].vertices.empty()) continue;
        const std::string meshName = "static_3ds_mesh_" + std::to_string(m) + "_" + path;
        engine.getMeshManager()->loadMesh(meshName, merged[m]);
        out.parts.push_back({meshName, handles.empty() ? MaterialHandle{} : handles[m],
                             std::make_shared<const MeshData>(std::move(merged[m])), {}});
    }
    return out;
}

namespace {
// Jedna siatka glTF jako część modelu: siatka na GPU i materiał PBR (kolor bazowy, tekstury z pliku albo osadzone).
// Przezroczystość tekstury działa przez odcięcie alfa w G-Bufferze (liście bez sortowania i z zapisem głębokości).
StaticModelPart loadGltfPart(Engine& engine, const GltfPrimitive& primitive, const std::string& path, size_t i) {
    Renderer* renderer = engine.getRenderer();
    const std::string meshName = "static_gltf_mesh_" + std::to_string(i) + "_" + path;
    const std::string materialName = "static_gltf_mat_" + std::to_string(i) + "_" + path;
    engine.getMeshManager()->loadDetailedMesh(meshName, primitive.mesh);

    Material material;
    material.name = materialName;
    material.cullMode = CullMode::Disabled;   // liście i cienkie płaty widać z obu stron
    material.roughnessFactor = 0.5f;
    material.color = primitive.baseColor;     // modele bez tekstur mają kolor tylko w materiale
    // Tekstura z pliku albo osadzona w glTF (pusta = brak tej tekstury w modelu).
    auto texture = [&](const GltfTextureRef& source, const char* suffix) -> TextureHandle {
        return source.empty() ? TextureHandle{} : source.load(*renderer, materialName + suffix);
    };
    if (!primitive.baseColorTexture.empty()) material.textureHandle = texture(primitive.baseColorTexture, "_tex");
    if (!primitive.normalTexture.empty()) {
        material.normalMapHandle = texture(primitive.normalTexture, "_n");
        material.bumpIntensity = 1.0f;
    }
    if (!primitive.ormTexture.empty()) material.metallicRoughnessTextureHandle = texture(primitive.ormTexture, "_orm");
    if (!primitive.occlusionTexture.empty()) material.occlusionTextureHandle = texture(primitive.occlusionTexture, "_occ");
    if (!primitive.emissiveTexture.empty()) material.emissiveTextureHandle = texture(primitive.emissiveTexture, "_em");
    return {meshName, engine.getMaterialManager()->add(material), std::make_shared<const MeshData>(primitive.mesh), {}};
}
} // namespace

StaticModel loadStaticModelGltf(Engine& engine, const std::string& path) {
    StaticModel out;
    const GltfModel model = loadGltfModel(path);
    if (model.primitives.empty()) {
        LOG_WARN("nie udało się wczytać glTF: {}", path);
        return out;
    }
    bool first = true;
    for (size_t i = 0; i < model.primitives.size(); ++i) {
        out.parts.push_back(loadGltfPart(engine, model.primitives[i], path, i));
        growBounds(out, model.primitives[i].mesh, first);
    }
    return out;
}

std::vector<StaticModel> loadStaticModelGltfPieces(Engine& engine, const std::string& path) {
    std::vector<StaticModel> out;
    const GltfModel model = loadGltfModel(path);
    if (model.primitives.empty()) LOG_WARN("nie udało się wczytać glTF: {}", path);
    for (size_t i = 0; i < model.primitives.size(); ++i) {
        StaticModel piece;
        piece.parts.push_back(loadGltfPart(engine, model.primitives[i], path, i));
        bool first = true;
        growBounds(piece, model.primitives[i].mesh, first);
        out.push_back(std::move(piece));
    }
    return out;
}

StaticModel loadStaticModel(Engine& engine, const std::string& path) {
    std::string ext = path.substr(path.find_last_of('.') + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == "3ds" ? loadStaticModel3ds(engine, path) : loadStaticModelGltf(engine, path);
}

StaticModel tintStaticModel(Engine& engine, const StaticModel& model, const std::array<float, 4>& color, const std::string& suffix) {
    StaticModel out = model;
    MaterialManager* materials = engine.getMaterialManager();
    for (auto& part : out.parts) {
        const Material* src = materials->get(part.material);
        if (!src) continue;
        Material m = *src;
        m.name = src->name + "_" + suffix;
        for (int i = 0; i < 4; ++i) m.color[i] = src->color[i] * color[i];
        part.material = materials->add(m);
    }
    return out;
}

void addStaticModelLods(Engine& engine, StaticModel& model, const std::vector<StaticModelLodLevel>& levels) {
    MeshManager* meshes = engine.getMeshManager();
    for (StaticModelPart& part : model.parts) {
        part.lods.clear();
        for (size_t i = 0; i < levels.size(); ++i) {
            const StaticModelLodLevel& level = levels[i];
            if (level.hide) {
                part.lods.push_back({"", level.distance});
                continue;
            }
            if (!part.cpuMesh) continue;   // brak danych CPU - ten poziom zostaje pełną siatką
            MeshLodSettings settings = level.mesh;
            if (level.clusterCellOfHeight > 0.0f) settings.clusterCell = level.clusterCellOfHeight * model.height();
            MeshLodStats stats;
            const MeshData lod = buildMeshLod(*part.cpuMesh, settings, &stats);
            const std::string name = part.meshName + "_lod" + std::to_string(i + 1);
            if (lod.indices.empty()) {
                part.lods.push_back({"", level.distance});   // część znikła cała (np. drobne gałązki)
            } else {
                meshes->loadMesh(name, lod);
                part.lods.push_back({name, level.distance});
            }
            LOG_INFO("LOD {} od {:.0f}: trójkąty {} -> {} (kartki {} -> {})", name, level.distance,
                     stats.trianglesBefore, stats.trianglesAfter, stats.cards, stats.cardsKept);
        }
    }
}

Entity* spawnStaticModel(Scene& scene, const StaticModel& model, const std::string& name, const Vec3& position,
                         const Vec3& rotation, const Vec3& scale, bool castShadows) {
    // Korzeń niesie transformację i od razu pierwszą część modelu; kolejne części to encje-dzieci. Model z jedną
    // częścią (krzew, trawa) to więc jedna encja, drzewo z pniem i liśćmi - dwie (dawniej korzeń bez siatki + po
    // encji na część): mniej pracy dla systemu transformacji i ekstrakcji w scenach z tysiącami roślin.
    Entity* root = scene.createEntity(name + "_root");
    root->transform().position = position;
    root->transform().rotation = rotation;
    root->transform().scale = scale;
    for (size_t i = 0; i < model.parts.size(); ++i) {
        Entity* part = root;
        if (i > 0) {
            part = scene.createEntity(name + "_part_" + std::to_string(i));
            scene.setParent(part, root);
        }
        auto* mc = part->addComponent<MeshComponent>(model.parts[i].meshName);
        mc->materialHandle = model.parts[i].material;
        mc->castShadows = castShadows;
        mc->lods = model.parts[i].lods;
        mc->stationary = true;
    }
    return root;
}

} // namespace engine3d
