// Roślinność z modeli: drzewa (glTF dąb, drzewka 3DS), krzewy i kwiaty (krzaczek 3DS, zestaw plants.gltf),
// kępy trawy (trawa 3DS). Każdy model skalujemy do zadanej wysokości z jego granic (pliki mają różne jednostki).
#include "app/rpg_app.h"

#include <cmath>

#include "camera/camera_picking.h"
#include "core/entity.h"
#include "core/logger.h"
#include "feature/gui/gui.h"
#include "object/impostor.h"
#include "scene/scene.h"

namespace rpg {

using namespace engine3d;

namespace {
// Model z docelową wysokością w świecie (postać ma ok. 8 jednostek).
PlantModel plant(Engine& engine, const std::string& path, float height, const std::string& label) {
    PlantModel p;
    p.model = loadStaticModel(engine, path);
    p.height = height;
    p.label = label;
    const Vec3& lo = p.model.boundsMin;
    const Vec3& hi = p.model.boundsMax;
    LOG_INFO("Roślina {}: {} części, granice ({:.2f},{:.2f},{:.2f})..({:.2f},{:.2f},{:.2f})", label, p.model.parts.size(),
             lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
    return p;
}
} // namespace

// Drzewa: dąb glTF i trzy drzewka 3DS (drzewko5 to rzadka "palma" na wysokim pniu - też pasuje na skraj lasu).
// Krzewy: krzaczek 3DS i rośliny z zestawu plants.gltf - ten plik nie ma tekstur (szary kolor 0,64), więc każdą
// roślinę barwimy (tintStaticModel): krzewy na ciemną zieleń, rośliny tropikalne jaśniej, kwiat na fiolet.
void RpgApp::loadVegetationModels() {
    treeModels_.push_back(plant(engine_, "assets/models/gLTF/oaktree.gltf", 24.0f, "oaktree.gltf"));
    treeModels_.push_back(plant(engine_, "assets/models/3ds/drzewko.3DS", 20.0f, "drzewko.3DS"));
    treeModels_.push_back(plant(engine_, "assets/models/3ds/drzewko1.3DS", 22.0f, "drzewko1.3DS"));
    treeModels_.push_back(plant(engine_, "assets/models/3ds/drzewko2.3DS", 17.0f, "drzewko2.3DS"));
    treeModels_.push_back(plant(engine_, "assets/models/3ds/drzewko5.3DS", 19.0f, "drzewko5.3DS"));
    for (PlantModel& tree : treeModels_) addTreeLods(engine_, tree.model, tree.height);
    bushModels_.push_back(plant(engine_, "assets/models/3ds/krzaczek.3DS", 6.0f, "krzaczek.3DS"));

    // Kolejność siatek w plants.gltf: 0 trop_shrub_05, 1 bush_01, 2 bush_02, 3 flower, 4 bush_04, 5 bush_05,
    // 6-9 trop_shrub_01..04, 10 thistle, 11 palm (palmę pomijamy - nie pasuje do lasu liściastego).
    const std::array<float, 4> bush{0.55f, 1.05f, 0.45f, 1.0f}, tropical{0.7f, 1.3f, 0.55f, 1.0f};
    const std::array<float, 4> flower{1.15f, 0.8f, 1.35f, 1.0f}, thistle{0.85f, 1.05f, 0.8f, 1.0f};
    std::vector<StaticModel> pieces = loadStaticModelGltfPieces(engine_, "assets/models/gLTF/plants.gltf");
    for (size_t i = 0; i < pieces.size() && i < 11; ++i) {
        const bool isBush = i == 1 || i == 2 || i == 4 || i == 5;
        const auto& tint = i == 3 ? flower : (i == 10 ? thistle : (isBush ? bush : tropical));
        PlantModel p;
        p.model = tintStaticModel(engine_, pieces[i], tint, "rpg");
        p.height = isBush ? 4.5f : (i == 3 ? 2.2f : 3.5f);
        p.label = "plants.gltf #" + std::to_string(i);
        bushModels_.push_back(std::move(p));
    }
    grassModels_.push_back(plant(engine_, "assets/models/3ds/trawa.3DS", 1.8f, "trawa.3DS"));
}

// Drzewo świata (rekwizyt Tree / PineTree): wariant i wielkość z indeksu (ten sam świat = te same drzewa).
// Drzewa liściaste to dąb i drzewka 1-2, "iglaste" miejsca dostają drzewko 2 i 5 (wyższe, smuklejsze).
Entity* RpgApp::spawnTree(const Prop& p, int index, const std::string& name) {
    if (treeModels_.empty()) return nullptr;
    const uint32_t h = static_cast<uint32_t>(index) * 2654435761u;
    static const int leafy[] = {0, 1, 2, 0, 1};
    static const int tall[] = {3, 4, 3};
    const int variant = p.kind == PropKind::Tree ? leafy[h % 5] : tall[(h >> 8) % 3];
    const float size = 0.8f + static_cast<float>((h >> 16) % 100) / 100.0f * 0.45f;
    return spawnPlant(treeModels_[std::min<size_t>(variant, treeModels_.size() - 1)], name, p.pos, p.yaw, size, true);
}

// Dekoracja bez kolizji (czysto wizualna): krzewy i kwiaty na skraju lasu i wokół wioski, kępy trawy wzdłuż drogi,
// przy domach i między drzewami. Rozmieszczenie z własnego generatora (stałe ziarno) - ten sam świat, ta sama łąka.
// Nie na drodze, placu wioski i w obozie; trawa nie rzuca cieni (setki małych kęp - drogie cienie, prawie niewidoczne).
void RpgApp::spawnDecoration(int generation) {
    uint32_t rng = 0x9E3779B9u;
    auto rnd = [&rng]() {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>(rng >> 8) / static_cast<float>(1u << 24);
    };
    const Vec3 village = world_.village, camp = world_.camp;
    const Vec3 along{camp.x - village.x, 0.0f, camp.z - village.z};
    const float len = std::max(1.0f, std::sqrt(along.x * along.x + along.z * along.z));
    const Vec3 dir = along * (1.0f / len);
    const Vec3 side{dir.z, 0.0f, -dir.x};

    // Wolne miejsce: ląd, poza drogą, placem i obozem, z dala od rekwizytów (domy, drzewa, namioty).
    auto freeSpot = [&](const Vec3& p, float t, float s, float clearance) {
        if (std::abs(s) < 13.0f && t > -0.05f && t < 1.05f) return false;   // droga
        if (distanceXZ(p, village) < 30.0f || distanceXZ(p, camp) < 48.0f) return false;
        if (!world_.walkable(p, p)) return false;
        for (const Prop& q : world_.props) {
            if (distanceXZ(q.pos, p) < q.radius + clearance) return false;
        }
        return true;
    };
    const std::string tag = "decor_" + std::to_string(generation) + "_";
    int bushes = 0, grass = 0;
    for (int attempt = 0; attempt < 2500 && bushes < 160; ++attempt) {
        const float t = -0.25f + rnd() * 1.5f, s = (rnd() * 2.0f - 1.0f) * 175.0f;
        Vec3 p{village.x + dir.x * len * t + side.x * s, 0.0f, village.z + dir.z * len * t + side.z * s};
        if (!freeSpot(p, t, s, 2.5f)) continue;
        p.y = world_.heightAt(p.x, p.z);
        const PlantModel& m = bushModels_[static_cast<size_t>(rnd() * static_cast<float>(bushModels_.size())) % bushModels_.size()];
        if (Entity* e = spawnPlant(m, tag + "b" + std::to_string(bushes), p, rnd() * 6.28f, 0.75f + rnd() * 0.6f, true)) {
            extraEntities_.push_back(e);
            ++bushes;
        }
    }
    for (int attempt = 0; attempt < 6000 && grass < 900 && !grassModels_.empty(); ++attempt) {
        // Gęściej przy drodze (pobocze 13-50 j.) i wokół wioski, rzadziej dalej.
        float t = -0.2f + rnd() * 1.4f, s;
        if (rnd() < 0.6f) s = (rnd() < 0.5f ? -1.0f : 1.0f) * (13.0f + rnd() * 40.0f);
        else s = (rnd() * 2.0f - 1.0f) * 170.0f;
        Vec3 p{village.x + dir.x * len * t + side.x * s, 0.0f, village.z + dir.z * len * t + side.z * s};
        if (rnd() < 0.25f) {   // kępy wokół wioski
            const float a = rnd() * 6.28f, r = 32.0f + rnd() * 70.0f;
            p = {village.x + std::sin(a) * r, 0.0f, village.z + std::cos(a) * r};
            t = -1.0f;
        }
        if (!freeSpot(p, t, s, 1.0f)) continue;
        p.y = world_.heightAt(p.x, p.z);
        if (Entity* e = spawnPlant(grassModels_[0], tag + "g" + std::to_string(grass), p, rnd() * 6.28f, 0.7f + rnd() * 0.7f, false)) {
            extraEntities_.push_back(e);
            ++grass;
        }
    }
    LOG_INFO("Dekoracja: {} krzewów i kwiatów, {} kęp trawy", bushes, grass);
}

// Instancja rośliny: skala z wysokości modelu, a środek podstawy modelu trafia dokładnie w punkt `ground`
// (początek układu pliku bywa w środku albo daleko obok obiektu - przesuwamy o obrócony i przeskalowany środek).
Entity* RpgApp::spawnPlant(const PlantModel& p, const std::string& name, const Vec3& ground, float yaw, float sizeJitter,
                           bool shadows) {
    if (!p.model.valid() || p.model.height() <= 0.0001f) return nullptr;
    const float s = p.height * sizeJitter / p.model.height();
    const Vec3 c = rotateY(p.model.baseCenter() * s, yaw);
    const Vec3 pos{ground.x - c.x, ground.y - c.y, ground.z - c.z};
    return spawnStaticModel(*scene_, p.model, name, pos, {0.0f, yaw, 0.0f}, {s, s, s}, shadows);
}

// RPG_SHOWCASE=1: wszystkie modele roślin w rzędzie przed bohaterem z podpisami (sprawdzanie skali i orientacji).
void RpgApp::spawnShowcase() {
    // Bohater wychodzi z wioski na otwarty teren (domy nie zasłaniają kamery).
    const Vec3 f{std::sin(world_.hero.yaw), 0.0f, std::cos(world_.hero.yaw)};
    const Vec3 r = cross(f, Vec3{0.0f, 1.0f, 0.0f});
    world_.hero.pos = {world_.hero.pos.x + f.x * 90.0f, 0.0f, world_.hero.pos.z + f.z * 90.0f};
    world_.hero.pos.y = world_.heightAt(world_.hero.pos.x, world_.hero.pos.z);
    // Rząd drzew dalej (co 24 j.), rząd krzewów i trawy bliżej (co 7 j.).
    auto row = [&](const std::vector<const PlantModel*>& list, float ahead, float spacing, const std::string& tag) {
        for (size_t i = 0; i < list.size(); ++i) {
            const float side = (static_cast<float>(i) - static_cast<float>(list.size() - 1) * 0.5f) * spacing;
            Vec3 p{world_.hero.pos.x + f.x * ahead + r.x * side, 0.0f, world_.hero.pos.z + f.z * ahead + r.z * side};
            p.y = world_.heightAt(p.x, p.z);
            spawnPlant(*list[i], "showcase_" + tag + std::to_string(i), p, 0.0f, 1.0f, true);
            showcaseLabels_.push_back({p, list[i]->label});
        }
    };
    std::vector<const PlantModel*> trees, small;
    for (const auto& p : treeModels_) trees.push_back(&p);
    for (const auto& p : bushModels_) small.push_back(&p);
    for (const auto& p : grassModels_) small.push_back(&p);
    row(trees, 75.0f, 24.0f, "t");
    row(small, 30.0f, 6.0f, "s");
}

// Podpisy roślin w trybie RPG_SHOWCASE (nazwa nad każdym modelem).
void RpgApp::drawShowcaseLabels() {
    for (const auto& [pos, label] : showcaseLabels_) {
        float sx, sy;
        if (worldToScreen(*camera_, {pos.x, pos.y - 1.0f, pos.z}, screenW_, screenH_, sx, sy)) {
            gui_->addOverlayTextCentered(label, sx, sy, 0.36f, {1.0f, 1.0f, 0.6f, 1.0f}, 0.93f);
        }
    }
}

} // namespace rpg
