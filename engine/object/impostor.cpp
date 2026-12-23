// Impostory dalekich modeli (opis w impostor.h): prostokąty, wypiekanie atlasu, mipmapy.
#include "object/impostor.h"
#include "core/env.h"

#include <algorithm>
#include <cmath>
#include <chrono>

#include "app/engine.h"
#include "core/logger.h"
#include "core/noise.h"
#include "render/mesh_manager.h"
#include "object/static_model.h"
#include "platform/image_loader.h"
#include "render/impostor_bake.h"
#include "render/material_manager.h"
#include "render/renderer.h"

namespace engine3d {

namespace {

constexpr uint32_t kColumns = 4;   // atlas 4 x 4: 6 widoków z boku, 6 z ukosa, 1 z góry (3 klatki puste)
constexpr uint32_t kRows = 4;
// Kierunki wypiekania - te same odstępy zna shader wybierający prostokąt (shared/object/impostor_cards.slang).
constexpr uint32_t kViewsAround = 6;                      // co 60 stopni
constexpr float kTiltedElevation = 3.14159265f / 4.0f;    // widoki z ukosa: 45 stopni nad poziomem
constexpr float kFrameMargin = 1.04f;   // zapas wokół modelu w klatce - obrys nie dotyka brzegu klatki

// Liczba mipmap dla klatki frameSize: aż do 1 piksela (128 -> 8 poziomów). Mniejsze poziomy mieszałyby sąsiednie klatki.
uint32_t mipCountForFrame(uint32_t frameSize) {
    uint32_t n = 1;
    while ((frameSize >> (n - 1)) > 1) ++n;
    return n;
}

} // namespace

std::vector<ImpostorCard> impostorCards(const Vec3& boundsMin, const Vec3& boundsMax, float radius,
                                        const ImpostorSettings& settings) {
    const Vec3 axis{(boundsMin.x + boundsMax.x) * 0.5f, (boundsMin.y + boundsMax.y) * 0.5f,
                    (boundsMin.z + boundsMax.z) * 0.5f};
    const float halfHeight = (boundsMax.y - boundsMin.y) * 0.5f;
    const float halfRight = radius * kFrameMargin;
    std::vector<ImpostorCard> cards;
    // Dwa pierścienie kierunków: poziomy i z ukosa z góry. Każdy prostokąt stoi prostopadle do swojego kierunku
    // i mieści cień całego walca modelu rzucony wzdłuż tego kierunku (stąd część wysokości i część promienia).
    for (const float elevation : {0.0f, kTiltedElevation}) {
        const float ce = std::cos(elevation), se = std::sin(elevation);
        const float halfUp = (halfHeight * ce + radius * se) * kFrameMargin;
        for (uint32_t k = 0; k < kViewsAround; ++k) {
            const float a = static_cast<float>(k) * (2.0f * 3.14159265f / static_cast<float>(kViewsAround));
            const float s = std::sin(a), c = std::cos(a);
            cards.push_back({.center = axis,
                             .right = Vec3{c, 0.0f, -s} * halfRight,   // "w prawo" dla patrzącego z toViewer
                             .up = Vec3{-s * se, ce, -c * se} * halfUp,
                             .toViewer = {s * ce, se, c * ce},
                             .frame = static_cast<uint32_t>(cards.size())});
        }
    }
    // Z góry: "w prawo" = +X, "w górę" obrazu = -Z (tak, by prawo, góra i kierunek do patrzącego tworzyły
    // ten sam układ co w widokach z boku).
    cards.push_back({.center = {axis.x, boundsMin.y + settings.topHeight * 2.0f * halfHeight, axis.z},
                     .right = {halfRight, 0.0f, 0.0f},
                     .up = {0.0f, 0.0f, -halfRight},
                     .toViewer = {0.0f, 1.0f, 0.0f},
                     .frame = static_cast<uint32_t>(cards.size())});
    return cards;
}

MeshData buildImpostorMesh(const std::vector<ImpostorCard>& cards, uint32_t columns, uint32_t rows) {
    MeshData mesh;
    for (const ImpostorCard& c : cards) {
        const float u0 = static_cast<float>(c.frame % columns) / static_cast<float>(columns);
        const float u1 = u0 + 1.0f / static_cast<float>(columns);
        const float v0 = static_cast<float>(c.frame / columns) / static_cast<float>(rows);   // góra klatki
        const float v1 = v0 + 1.0f / static_cast<float>(rows);
        const auto base = static_cast<uint32_t>(mesh.vertices.size());
        // Kolejność jak MeshBuilder::makeQuad: przeciwnie do wskazówek zegara, patrząc od strony toViewer.
        const Vec3 corners[4] = {c.center - c.right - c.up, c.center + c.right - c.up, c.center + c.right + c.up,
                                 c.center - c.right + c.up};
        const float uv[4][2] = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
        for (int i = 0; i < 4; ++i) {
            Vertex v{};
            v.position = {corners[i].x, corners[i].y, corners[i].z};
            v.normal = {c.toViewer.x, c.toViewer.y, c.toViewer.z};
            v.color = {1.0f, 1.0f, 1.0f};
            v.texCoord = {uv[i][0], uv[i][1]};
            mesh.vertices.push_back(v);
        }
        for (uint32_t i : {0u, 1u, 2u, 2u, 3u, 0u}) mesh.indices.push_back(base + i);
    }
    return mesh;
}

std::vector<std::vector<uint8_t>> impostorMips(const std::vector<uint8_t>& level0, uint32_t width, uint32_t height,
                                               uint32_t frameSize) {
    std::vector<std::vector<uint8_t>> levels{level0};
    const uint32_t count = mipCountForFrame(frameSize);
    for (uint32_t level = 1; level < count; ++level) {
        const std::vector<uint8_t>& src = levels.back();
        const uint32_t srcWidth = width >> (level - 1), w = width >> level, h = height >> level;
        std::vector<uint8_t> dst(size_t{w} * h * 4);
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                // Jeden z czterech pikseli poprzedniego poziomu. Los zależy tylko od miejsca, więc atlas koloru i atlas
                // normalnych wybierają ten sam liść.
                const double r = noise::random01(static_cast<int>(x), static_cast<int>(y), static_cast<int>(level), 7);
                const uint32_t pick = std::min(3u, static_cast<uint32_t>(r * 4.0));
                const size_t from = (size_t{y * 2 + pick / 2} * srcWidth + x * 2 + pick % 2) * 4;
                std::copy_n(&src[from], 4, &dst[(size_t{y} * w + x) * 4]);
            }
        }
        levels.push_back(std::move(dst));
    }
    return levels;
}

// Granice w wysokościach drzewa: połowa liści od 5,5, impostor od 11 - drzewo ma wtedy na ekranie nie więcej pikseli
// niż klatka atlasu.
void addTreeLods(Engine& engine, StaticModel& model, float worldHeight) {
    const std::vector<StaticModelLodLevel> levels = {
        {.distance = 5.5f * worldHeight, .mesh = {.keepCards = 0.5f, .seed = 11}, .clusterCellOfHeight = 0.01f},
    };
    addStaticModelLods(engine, model, levels);
    addStaticModelImpostor(engine, model, {.distance = 11.0f * worldHeight});
}

bool addStaticModelImpostor(Engine& engine, StaticModel& model, const ImpostorSettings& settings) {
    if (!model.valid() || model.height() <= 0.0f) return false;
    const auto started = std::chrono::steady_clock::now();
    Renderer* renderer = engine.getRenderer();
    MaterialManager* materials = engine.getMaterialManager();

    // Promień poziomy: najdalszy wierzchołek od osi środka granic (walec obejmujący model).
    const Vec3 axis = (model.boundsMin + model.boundsMax) * 0.5f;
    float radius = 0.0f;
    ImpostorBakeRequest request;
    const Material* mainMaterial = nullptr;
    size_t mainTriangles = 0;
    for (const StaticModelPart& part : model.parts) {
        if (!part.cpuMesh) continue;
        for (const Vertex& v : part.cpuMesh->vertices) {
            const float dx = v.position[0] - axis.x, dz = v.position[2] - axis.z;
            radius = std::max(radius, std::sqrt(dx * dx + dz * dz));
        }
        const Material* m = materials->get(part.material);
        ImpostorBakeMesh mesh;
        mesh.mesh = part.cpuMesh.get();
        if (m) {
            mesh.texture = m->textureHandle;
            mesh.color = m->color;
            mesh.alphaCutoff = m->alphaCutoff;
            if (part.cpuMesh->indices.size() > mainTriangles) {
                mainTriangles = part.cpuMesh->indices.size();
                mainMaterial = m;
            }
        }
        request.meshes.push_back(mesh);
    }
    if (request.meshes.empty() || radius <= 0.0f) {
        LOG_WARN("Impostor: model bez siatek w pamięci CPU - pomijam");
        return false;
    }

    // Kierunki wypiekania = kierunki prostokątów; rzut obejmuje cały model (środek w osi, głębokość z zapasem).
    const std::vector<ImpostorCard> cards = impostorCards(model.boundsMin, model.boundsMax, radius, settings);
    request.frameSize = settings.frameSize;
    request.columns = kColumns;
    request.rows = kRows;
    for (const ImpostorCard& c : cards) {
        ImpostorBakeView view;
        view.origin = axis;
        view.halfRight = length(c.right);
        view.halfUp = length(c.up);
        view.right = c.right * (1.0f / view.halfRight);
        view.up = c.up * (1.0f / view.halfUp);
        view.toViewer = c.toViewer;
        // Zasięg walca modelu wzdłuż kierunku patrzenia.
        const float sinE = c.toViewer.y, cosE = std::sqrt(std::max(0.0f, 1.0f - sinE * sinE));
        view.halfDepth = (model.height() * 0.5f * sinE + radius * cosE) * 1.05f;
        request.views.push_back(view);
    }
    ImpostorBakeResult baked;
    if (!renderer->bakeImpostor(request, baked)) return false;

    const uint32_t w = baked.width, h = baked.height;
    const auto albedoMips = impostorMips(baked.albedo, w, h, settings.frameSize);
    const auto normalMips = impostorMips(baked.normal, w, h, settings.frameSize);

    const std::string name = model.parts[0].meshName + "_impostor";
    // ENGINE_IMPOSTOR_DUMP=<katalog>: atlasy do plików PNG (podgląd, co wypiekł renderer).
    if (const std::optional<std::string> dir = env::string("ENGINE_IMPOSTOR_DUMP")) {
        std::string file = name;
        std::replace_if(file.begin(), file.end(), [](char c) { return c == '/' || c == '.'; }, '_');
        saveImageRgbaPng(*dir + "/" + file + "_albedo.png", ImageRgba{w, h, albedoMips[0]});
        saveImageRgbaPng(*dir + "/" + file + "_normal.png", ImageRgba{w, h, normalMips[0]});
    }
    Material material;
    material.name = name;
    material.textureHandle = renderer->loadTextureFromRgba8Mips(name + "_albedo", albedoMips, w, h);
    material.normalMapHandle = renderer->loadTextureFromRgba8Mips(name + "_normal", normalMips, w, h);
    material.bumpIntensity = 1.0f;
    material.alphaCutoff = settings.alphaCutoff;
    material.impostorCards = true;   // widać tylko prostokąt zwrócony do patrzącego, zawsze od przodu
    if (mainMaterial) {
        material.metallicFactor = mainMaterial->metallicFactor;
        material.roughnessFactor = mainMaterial->roughnessFactor;
    }
    const MaterialHandle handle = materials->add(material);
    engine.getMeshManager()->loadMesh(name, buildImpostorMesh(cards, kColumns, kRows));

    // Ostatni poziom LOD: dalsze poziomy modelu znikają, część 0 rysuje impostor, pozostałe - nic.
    for (size_t i = 0; i < model.parts.size(); ++i) {
        auto& lods = model.parts[i].lods;
        std::erase_if(lods, [&](const MeshLod& l) { return l.fromDistance >= settings.distance; });
        lods.push_back(i == 0 ? MeshLod{name, settings.distance, handle, nullptr} : MeshLod{"", settings.distance});
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    LOG_INFO("Impostor {}: od {:.0f}, atlas {}x{} ({} prostokątów), wypiekanie {:.0f} ms", name, settings.distance, w, h,
             cards.size(), ms);
    return true;
}

} // namespace engine3d
