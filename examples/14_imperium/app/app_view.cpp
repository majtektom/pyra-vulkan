// Świat -> encje 3D: teren z warstwami, budynki (części z teksturami, rusztowanie w budowie), ludzie z niesionym
// towarem (ruch interpolowany między krokami symulacji), flagi z towarami, drogi, drzewa i skały, poletka, granice.
// Encje powstają leniwie i są aktualizowane co klatkę; indeksy tablic = indeksy obiektów w World.
#include "app/app_internal.h"
#include "core/noise.h"
#include "object/impostor.h"

namespace imperium {

namespace {
constexpr float kTreeHeight = 11.0f;   // docelowa wysokość dorosłego drzewa (m)
constexpr int kPartCount = 6;          // części budynku (app_assets.cpp): ściany, dach, drewno, kamień, akcent, szczegóły

// Usuwa encję ze sceny (jeśli jest) i zeruje wskaźnik.
void drop(Scene* scene, Entity*& e) {
    if (e && scene) scene->removeEntity(e);
    e = nullptr;
}
} // namespace

// Teren 3D z mapy wysokości symulacji: warstwy trawa / druga trawa / piasek przy wodzie / skała na stokach.
// Poziomy szczegółów drzew i impostory przygotowujemy tu (raz, przy pierwszym terenie).
void ImperiumApp::createTerrain() {
    const int n = kMapCells;
    terrain_ = std::make_shared<Terrain>();
    terrain_->setHeightmap(world_.heights(), n);
    terrain_->setScale(kCellSize, 1.0f, 40.0f, 6);
    terrain_->buildMesh();
    terrain_->uploadTo(*engine_.getMeshManager());
    std::vector<float> maskVar(static_cast<size_t>(n) * n), maskSand(maskVar.size()), maskRock(maskVar.size());
    ValueNoise patches{world_.seed() * 31u + 3u};
    for (int iz = 0; iz < n; ++iz) {
        for (int ix = 0; ix < n; ++ix) {
            const size_t i = static_cast<size_t>(iz) * n + ix;
            const float x = (static_cast<float>(ix) - n * 0.5f) * kCellSize;
            const float z = (static_cast<float>(iz) - n * 0.5f) * kCellSize;
            const float h = world_.heights()[i];
            const float slope = 1.0f - terrain_->getNormal(x, z).y;
            maskVar[i] = 255.0f * smoothstep(0.05f, 0.45f, patches.fbm(x / 60.0f, z / 60.0f, 3));
            maskSand[i] = 255.0f * smoothstep(kWaterLevel + 2.5f, kWaterLevel + 0.6f, h);
            maskRock[i] = 255.0f * std::max(smoothstep(0.18f, 0.32f, slope), smoothstep(28.0f, 34.0f, h));
        }
    }
    struct Layer {
        const char* tex;
        const std::vector<float>* mask;
    };
    const Layer layers[] = {{"assets/textures/grass.dds", nullptr},
                            {"assets/textures/trawa.dds", &maskVar},
                            {"assets/textures/sand.bmp", &maskSand},
                            {"assets/teren/wyspa/3_rock_y.bmp", &maskRock}};
    // Ostatnia warstwa: drogi (tekstura ubitej ziemi, maska malowana z dróg świata w syncRoads). Droga jest częścią
    // terenu - zawsze leży dokładnie na ziemi, bez osobnej siatki nad nim albo pod nim.
    roadMask_.assign(static_cast<size_t>(n * 2) * (n * 2), 0.0f);
    Material tm;
    tm.name = "imp_terrain_" + std::to_string(world_.seed());
    tm.shaderProgram = "terrain";
    tm.textureHandle = renderer_->loadTexture("imp_layer_0", layers[0].tex);
    const MaterialHandle th = engine_.getMaterialManager()->add(tm);
    Entity* e = scene_->createEntity("imp_terrain_" + std::to_string(++entityGeneration_));
    e->transform().position = terrain_->worldOffset();
    auto* tc = e->addComponent<TerrainComponent>(terrain_);
    tc->materialHandle = th;
    tc->castShadows = true;
    tc->layerBlendEnabled = true;
    tc->layerCount = static_cast<uint32_t>(std::size(layers)) + 1;
    tc->layerWorldSize = terrain_->worldSizeXZ();
    const uint32_t roadLayer = tc->layerCount - 1;
    tc->layerTextureHandles[roadLayer] = roadTexture_;
    tc->layerMaskHandles[roadLayer] = renderer_->loadTextureFromMemory("imp_roadmask", roadMask_, n * 2, n * 2);
    terrainComp_ = tc;
    for (uint32_t i = 0; i < roadLayer; ++i) {
        tc->layerTextureHandles[i] = renderer_->loadTexture("imp_layer_" + std::to_string(i), layers[i].tex);
        if (layers[i].mask) {
            tc->layerMaskHandles[i] = renderer_->loadTextureFromMemory("imp_mask_" + std::to_string(i) + "_" + std::to_string(entityGeneration_),
                                                                       *layers[i].mask, n, n);
        }
    }
    tc->heightmapTextureHandle = renderer_->loadTextureFromMemory("imp_heightmap_" + std::to_string(entityGeneration_), world_.heights(), n, n);
    tc->heightmapEnabled = true;

    static bool lodsReady = false;
    if (!lodsReady) {
        lodsReady = true;
        for (StaticModel& m : treeModels_) {
            addStaticModelLods(engine_, m,
                               {{.distance = 60.0f, .mesh = {.keepCards = 0.5f, .seed = 11}, .clusterCellOfHeight = 0.01f},
                                {.distance = 140.0f, .mesh = {.keepCards = 0.25f, .maxCardScale = 1.8f, .seed = 11},
                                 .clusterCellOfHeight = 0.03f}});
            addStaticModelImpostor(engine_, m, {.distance = 220.0f});
        }
    }
}

// Usuwa wszystkie encje obiektów świata (nowa gra / wczytanie) - tablice widoku zaczynają od zera.
void ImperiumApp::clearView() {
    if (!scene_) return;
    for (auto& parts : buildingEntities_) {
        for (Entity*& e : parts) drop(scene_, e);
    }
    buildingEntities_.clear();
    buildingEntityType_.clear();
    buildingEntityBuilt_.clear();
    for (Entity*& e : personEntities_) drop(scene_, e);
    for (Entity*& e : carriedEntities_) drop(scene_, e);
    personEntities_.clear();
    personEntityRole_.clear();
    carriedEntities_.clear();
    carriedEntityGood_.clear();
    for (Entity*& e : flagEntities_) drop(scene_, e);
    for (auto& goods : flagGoodEntities_) {
        for (Entity*& e : goods) drop(scene_, e);
    }
    flagEntities_.clear();
    flagGoodEntities_.clear();
    flagGoodShown_.clear();
    for (Entity*& e : nodeEntities_) drop(scene_, e);
    nodeEntities_.clear();
    nodeShownGrowth_.clear();
    for (Entity*& e : plotEntities_) drop(scene_, e);
    for (Entity*& e : plotCropEntities_) drop(scene_, e);
    plotEntities_.clear();
    plotCropEntities_.clear();
    plotShownGrowth_.clear();
    drop(scene_, borderEntity_);
    roadsVersion_ = ~0ull;
    bordersVersion_ = ~0ull;
}

// Encja z jedną siatką i materiałem (unikalna nazwa z licznika).
static Entity* makeEntity(Scene* scene, int& gen, const std::string& mesh, MaterialHandle mat, bool shadows = true) {
    Entity* e = scene->createEntity("imp_e" + std::to_string(++gen));
    auto* mc = e->addComponent<MeshComponent>(mesh);
    mc->materialHandle = mat;
    mc->castShadows = shadows;
    return e;
}

// Budynki: przy zmianie typu (awans domu) albo ukończeniu budowy encje są tworzone od nowa. W budowie części rosną
// w pionie z postępem, obok stoi rusztowanie.
void ImperiumApp::syncBuildings() {
    const size_t n = world_.buildings.size();
    if (buildingEntities_.size() < n) {
        buildingEntities_.resize(n, std::vector<Entity*>(kPartCount + 1, nullptr));
        buildingEntityType_.resize(n, BuildingType::Count);
        buildingEntityBuilt_.resize(n, false);
    }
    for (size_t i = 0; i < n; ++i) {
        const Building& b = world_.buildings[i];
        auto& parts = buildingEntities_[i];
        const bool rebuild = b.alive && (buildingEntityType_[i] != b.type || buildingEntityBuilt_[i] != b.constructed || !parts[0]);
        if (!b.alive || rebuild) {
            for (Entity*& e : parts) drop(scene_, e);
            buildingEntityType_[i] = BuildingType::Count;
        }
        if (!b.alive) continue;
        if (rebuild) {
            // Ściany i dach z rodzaju budynku (żeby budynki różniły się z daleka, nie tylko rekwizytami):
            // wiejskie - deski i strzecha, rzemiosło ogniowe - cegła, domy miejskie - tynk i dachówka,
            // farmy i składy - deski i gont, władza i nauka - kamień i łupek.
            using B = BuildingType;
            MaterialHandle walls = mats_.planks, roof = mats_.thatch;
            switch (b.type) {
            case B::TownHall: case B::Library: case B::Temple: case B::University: case B::Scriptorium:
            case B::BookScriptorium: case B::Mill: case B::Bathhouse: case B::Shrine: case B::StoneCircle:
                walls = mats_.stone;
                roof = mats_.slate;
                break;
            case B::Brickworks: case B::Glassworks: case B::IronSmelter: case B::BronzeFoundry: case B::Bakery:
            case B::Toolsmith: case B::Armorer: case B::Bronzesmith: case B::AshKiln:
                walls = mats_.brick;
                roof = mats_.tiles;
                break;
            case B::Townhouse: case B::Tavern: case B::Tailor: case B::Spinnery: case B::LinenWeaver: case B::PaperMill:
                walls = mats_.plaster;
                roof = mats_.tiles;
                break;
            case B::WheatFarm: case B::BarleyFarm: case B::HopFarm: case B::FlaxFarm: case B::SheepFarm:
            case B::Warehouse: case B::Brewery: case B::Market:
                walls = mats_.planks;
                roof = mats_.shingle;
                break;
            default: break;   // chaty, drwal, leśniczy, łowca, rybak, garbarz, tartak, kamieniołom - deski i strzecha
            }
            const MaterialHandle mat[kPartCount] = {walls, roof, mats_.planks, mats_.stone, mats_.solid, mats_.solid};
            for (int p = 0; p < kPartCount; ++p) {
                parts[p] = makeEntity(scene_, entityGeneration_, buildingMesh(b.type, b.faction, p), mat[p]);
                parts[p]->transform().position = b.pos;
            }
            if (!b.constructed) {
                parts[kPartCount] = makeEntity(scene_, entityGeneration_, "imp_scaffold", mats_.planks);
                parts[kPartCount]->transform().position = b.pos;
            }
            buildingEntityType_[i] = b.type;
            buildingEntityBuilt_[i] = b.constructed;
        }
        if (!b.constructed) {
            const float k = std::max(0.04f, b.progress);
            for (int p = 0; p < kPartCount; ++p) parts[p]->transform().scale = {1.0f, k, 1.0f};
        }
    }
}

// Ludzie: siatka wg roli, pozycja interpolowana między krokami, pracownicy warsztatów są w środku (niewidoczni).
// Niesiony towar to skrzynka nad głową w kolorze towaru.
void ImperiumApp::syncPeople(float alpha) {
    const size_t n = world_.people.size();
    if (personEntities_.size() < n) {
        personEntities_.resize(n, nullptr);
        personEntityRole_.resize(n, Role::Carrier);
        carriedEntities_.resize(n, nullptr);
        carriedEntityGood_.resize(n, Good::None);
    }
    for (size_t i = 0; i < n; ++i) {
        const Person& p = world_.people[i];
        Entity*& e = personEntities_[i];
        bool visible = p.alive;
        if (p.alive && p.state == PersonState::AtWork && p.role == Role::Worker && p.building >= 0) {
            const BuildingKind k = buildingDef(world_.buildings[p.building].type).kind;
            visible = k == BuildingKind::Market;   // sprzedawca stoi przy ladzie, reszta pracuje w środku
        }
        if (p.alive && (!e || personEntityRole_[i] != p.role)) {
            drop(scene_, e);
            const char* mesh = p.role == Role::Carrier ? "imp_carrier" : (p.role == Role::Builder ? "imp_builder" : "imp_worker");
            e = makeEntity(scene_, entityGeneration_, mesh, mats_.solid);
            personEntityRole_[i] = p.role;
        }
        if (!e) continue;
        e->setActive(visible);
        Vec3 pos = p.pos;
        if (i < personPrevPos_.size() && engine3d::distanceXZ(personPrevPos_[i], p.pos) < 5.0f) {
            pos = engine3d::lerp(personPrevPos_[i], p.pos, alpha);
        }
        pos.y = world_.heightAt(pos.x, pos.z);
        e->transform().position = pos;
        e->transform().rotation = {0.0f, p.yaw, 0.0f};
        // Niesiony towar
        Entity*& c = carriedEntities_[i];
        const bool carrying = visible && p.carryCount > 0 && p.carry != Good::None;
        if (carrying && (!c || carriedEntityGood_[i] != p.carry)) {
            drop(scene_, c);
            c = makeEntity(scene_, entityGeneration_, "imp_good_" + std::to_string(gi(p.carry)), mats_.solid, false);
            carriedEntityGood_[i] = p.carry;
        }
        if (c) {
            c->setActive(carrying);
            c->transform().position = pos + Vec3{0.0f, 1.85f, 0.0f};
            c->transform().rotation = {0.0f, p.yaw, 0.0f};
        }
    }
}

// Flagi i leżące przy nich towary (do 8 skrzynek wokół drzewca).
void ImperiumApp::syncFlags() {
    const size_t n = world_.flags.size();
    if (flagEntities_.size() < n) {
        flagEntities_.resize(n, nullptr);
        flagGoodEntities_.resize(n);
        flagGoodShown_.resize(n);
    }
    for (size_t i = 0; i < n; ++i) {
        const Flag& f = world_.flags[i];
        Entity*& e = flagEntities_[i];
        if (!f.alive) {
            drop(scene_, e);
            for (Entity*& g : flagGoodEntities_[i]) drop(scene_, g);
            continue;
        }
        if (!e) {
            e = makeEntity(scene_, entityGeneration_, "imp_flag_" + std::to_string(f.faction), mats_.solid);
            e->transform().position = f.pos;
        }
        for (int k = 0; k < kFlagCapacity; ++k) {
            const Good g = k < static_cast<int>(f.goods.size()) ? f.goods[k] : Good::None;
            Entity*& ge = flagGoodEntities_[i][k];
            if (flagGoodShown_[i][k] != g) {
                drop(scene_, ge);
                flagGoodShown_[i][k] = g;
                if (g != Good::None) {
                    ge = makeEntity(scene_, entityGeneration_, "imp_good_" + std::to_string(gi(g)), mats_.solid, false);
                    const float a = static_cast<float>(k) * 0.785f;
                    Vec3 p = f.pos + Vec3{std::cos(a) * 0.9f, 0.0f, std::sin(a) * 0.9f};
                    p.y = world_.heightAt(p.x, p.z);
                    ge->transform().position = p;
                }
            }
        }
    }
}

// Drogi: maska warstwy terenu (2 piksele na komórkę) - każdy odcinek drogi maluje pas ok. 2,4 m z miękkim brzegiem.
// Przeliczana i wysyłana do GPU tylko po zmianie dróg (podmiana tekstury o tej samej nazwie jest bezpieczna).
void ImperiumApp::syncRoads() {
    uint64_t version = world_.roads.size();
    for (size_t i = 0; i < world_.roads.size(); ++i) version = version * 31 + (world_.roads[i].alive ? i + 1 : 0);
    if (version == roadsVersion_ || !terrainComp_) return;
    roadsVersion_ = version;
    const int res = kMapCells * 2;
    const float px = kCellSize * 0.5f;   // metry na piksel maski
    std::fill(roadMask_.begin(), roadMask_.end(), 0.0f);
    auto stamp = [&](float x, float z) {
        // Piksel maski i odpowiada punktowi x = (i + 0,5) * px - połowa mapy (maska rozciągnięta na cały teren).
        const float gx = (x + kMapHalf) / px, gz = (z + kMapHalf) / px;
        const int cx = static_cast<int>(gx), cz = static_cast<int>(gz);
        for (int dz = -2; dz <= 2; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                const int ix = cx + dx, iz = cz + dz;
                if (ix < 0 || iz < 0 || ix >= res || iz >= res) continue;
                const float d = std::hypot(static_cast<float>(ix) + 0.5f - gx, static_cast<float>(iz) + 0.5f - gz) * px;
                const float v = 255.0f * std::clamp((1.6f - d) / 0.8f, 0.0f, 1.0f);   // pełna do 0,8 m, zanika do 1,6 m
                float& m = roadMask_[static_cast<size_t>(iz) * res + ix];
                m = std::max(m, v);
            }
        }
    };
    for (const Road& r : world_.roads) {
        if (!r.alive) continue;
        for (size_t k = 0; k + 1 < r.points.size(); ++k) {
            const Vec3 a = r.points[k], b = r.points[k + 1];
            const int steps = std::max(1, static_cast<int>(engine3d::distanceXZ(a, b) / 0.5f));
            for (int s = 0; s <= steps; ++s) {
                const float t = static_cast<float>(s) / static_cast<float>(steps);
                stamp(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t);
            }
        }
    }
    terrainComp_->layerMaskHandles[terrainComp_->layerCount - 1] = renderer_->loadTextureFromMemory("imp_roadmask", roadMask_, res, res);
}

// Drzewa (modele z LOD i impostorem; sadzonki - mała siatka, rosną) i skały.
void ImperiumApp::syncNodes() {
    const size_t n = world_.nodes.size();
    if (nodeEntities_.size() < n) {
        nodeEntities_.resize(n, nullptr);
        nodeShownGrowth_.resize(n, -1.0f);
    }
    for (size_t i = 0; i < n; ++i) {
        const ResourceNode& node = world_.nodes[i];
        Entity*& e = nodeEntities_[i];
        if (!node.alive) {
            if (e) e->setActive(false);
            continue;
        }
        const bool grown = node.growth >= 1.0f;
        const float shown = nodeShownGrowth_[i];
        const bool kindChanged = shown < 0.0f || (shown >= 1.0f) != grown;
        if (kindChanged) {
            drop(scene_, e);
            const uint32_t h = static_cast<uint32_t>(i) * 2654435761u;
            if (node.kind == NodeKind::Rock) {
                e = makeEntity(scene_, entityGeneration_, "imp_rock", mats_.stone);
                e->transform().position = node.pos;
                e->transform().rotation = {0.0f, static_cast<float>(h % 628) / 100.0f, 0.0f};
            } else if (grown && !treeModels_.empty()) {
                const StaticModel& m = treeModels_[static_cast<size_t>(node.variant) % treeModels_.size()];
                const float s = kTreeHeight * (0.8f + static_cast<float>((h >> 8) % 40) / 100.0f) / std::max(0.01f, m.height());
                const Vec3 c = rotateY(m.baseCenter() * s, 0.0f);
                e = spawnStaticModel(*scene_, m, "imp_tree" + std::to_string(++entityGeneration_),
                                     {node.pos.x - c.x, node.pos.y - c.y, node.pos.z - c.z}, {0.0f, static_cast<float>(h % 628) / 100.0f, 0.0f},
                                     {s, s, s}, true);
            } else {
                e = makeEntity(scene_, entityGeneration_, "imp_sapling", mats_.solid);
                e->transform().position = node.pos;
            }
        }
        if (!e) continue;
        e->setActive(true);
        if (!grown && node.kind == NodeKind::Tree) {
            const float k = 0.4f + node.growth * 1.8f;
            e->transform().scale = {k, k, k};
        }
        nodeShownGrowth_[i] = node.growth;
    }
}

// Poletka: zaorana ziemia i uprawa rosnąca w pionie (owce na pastwisku od razu).
void ImperiumApp::syncPlots() {
    const size_t n = world_.plots.size();
    if (plotEntities_.size() < n) {
        plotEntities_.resize(n, nullptr);
        plotCropEntities_.resize(n, nullptr);
        plotShownGrowth_.resize(n, -1.0f);
    }
    for (size_t i = 0; i < n; ++i) {
        const FieldPlot& p = world_.plots[i];
        if (!p.alive) {
            drop(scene_, plotEntities_[i]);
            drop(scene_, plotCropEntities_[i]);
            continue;
        }
        const BuildingType farm = world_.buildings[p.farm].type;
        if (!plotEntities_[i]) {
            plotEntities_[i] = makeEntity(scene_, entityGeneration_, "imp_plot", farm == BuildingType::SheepFarm ? mats_.solid : mats_.soil, false);
            plotEntities_[i]->transform().position = p.pos;
            const char* crop = farm == BuildingType::SheepFarm ? "imp_crop_sheep"
                             : farm == BuildingType::HopFarm   ? "imp_crop_hops"
                             : farm == BuildingType::FlaxFarm  ? "imp_crop_flax"
                             : farm == BuildingType::BarleyFarm ? "imp_crop_barley"
                                                                : "imp_crop_wheat";
            plotCropEntities_[i] = makeEntity(scene_, entityGeneration_, crop, mats_.solid, false);
            plotCropEntities_[i]->transform().position = p.pos;
        }
        const float g = farm == BuildingType::SheepFarm ? 1.0f : (p.sown ? std::max(0.05f, p.growth) : 0.0f);
        plotCropEntities_[i]->setActive(g > 0.0f);
        plotCropEntities_[i]->transform().scale = {1.0f, std::max(0.05f, g), 1.0f};
    }
}

// Granice terytorium: słupki w kolorze frakcji na brzegu własnego terenu (co druga komórka), jedna siatka.
void ImperiumApp::syncBorders() {
    if (world_.territoryVersion() == bordersVersion_) return;
    bordersVersion_ = world_.territoryVersion();
    MeshBuilder b;
    const Vec3 colors[kFactionCount] = {{0.25f, 0.4f, 0.95f}, {0.95f, 0.25f, 0.2f}};
    for (int z = 1; z < kMapCells - 1; ++z) {
        for (int x = 1; x < kMapCells - 1; ++x) {
            const int o = world_.ownerAt({x, z});
            if (o < 0 || ((x + z) & 1)) continue;
            const bool edge = world_.ownerAt({x + 1, z}) != o || world_.ownerAt({x - 1, z}) != o || world_.ownerAt({x, z + 1}) != o ||
                              world_.ownerAt({x, z - 1}) != o;
            if (!edge || world_.isWater({x, z})) continue;
            const Vec3 p = world_.cellCenter({x, z});
            b.cylinder(p, 0.12f, 1.4f, 4, colors[o]);
        }
    }
    const std::string name = "imp_borders_" + std::to_string(++entityGeneration_);
    engine_.getMeshManager()->loadMesh(name, b.build());
    drop(scene_, borderEntity_);
    borderEntity_ = makeEntity(scene_, entityGeneration_, name, mats_.solid, false);
}

// Cały widok w klatce.
void ImperiumApp::syncView(float dt) {
    (void)dt;
    if (!scene_) return;
    syncNodes();
    syncBuildings();
    syncRoads();
    syncFlags();
    syncPlots();
    syncBorders();
    syncPeople(alpha_);
}

} // namespace imperium
