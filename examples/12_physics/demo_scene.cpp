// Scena placu zabaw: siatki (z kształtów fizyki), teren, części sceny (każda osobną funkcją), reset.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "camera/camera_component.h"
#include "core/entity.h"
#include "core/mesh_builder.h"
#include "core/mesh_component.h"
#include "core/mesh_manager.h"
#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/triangle_mesh.h"
#include "physics_demo.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace physdemo {

namespace {
// Teren: płasko, z pagórkiem (kule i kapsuły z niego zjeżdżają). Ta sama funkcja dla fizyki i siatki.
float groundHeight(float x, float z) {
    const float dx = x - 30.0f, dz = z + 12.0f;
    return 4.5f * std::exp(-(dx * dx + dz * dz) / 90.0f);
}

Quaternion yawQ(float yaw) { return quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, yaw); }

const Vec3 kCrateColor{0.72f, 0.5f, 0.28f};
const Vec3 kStoneColor{0.55f, 0.55f, 0.58f};
const Vec3 kWoodColor{0.5f, 0.33f, 0.18f};
const Vec3 kBallColor{0.85f, 0.25f, 0.2f};
const Vec3 kCapsuleColor{0.25f, 0.5f, 0.85f};
const Vec3 kSteelColor{0.75f, 0.78f, 0.82f};
const Vec3 kRagdollColor{0.9f, 0.75f, 0.55f};
const Vec3 kSweeperColor{0.95f, 0.75f, 0.1f};
} // namespace

// Materiały: wspólny dla brył (kolor w wierzchołkach), ziemia, półprzezroczysta woda i strefa wyzwalacza.
void PhysicsDemo::createMaterials() {
    Material solid;
    solid.name = "phys_solid";
    solid.roughnessFactor = 0.7f;
    material_ = engine_.getMaterialManager()->add(solid);
    Material ground = solid;
    ground.name = "phys_ground";
    ground.cullMode = CullMode::Disabled;   // siatka terenu budowana ręcznie - bez dbania o kolejność wierzchołków
    groundMaterial_ = engine_.getMaterialManager()->add(ground);
    // Woda i strefa wyzwalacza: przezroczyste, bez zapisu głębi - widać przez nie to, co pod spodem.
    Material water = solid;
    water.name = "phys_water";
    water.blendMode = BlendMode::Alpha;
    water.depthWrite = false;
    water.cullMode = CullMode::Disabled;
    // Alfa < 0,5: shader cieni odrzuca takie piksele (alphaCutoff), więc powierzchnia wody nie rzuca cienia
    // na siebie (dawało to prążki na falującej płaszczyźnie) - a nadal jest przezroczysta.
    water.color = {0.03f, 0.25f, 0.9f, 0.8f};
    water.roughnessFactor = 0.15f;
    waterMaterial_ = engine_.getMaterialManager()->add(water);
    Material trigger = water;
    trigger.name = "phys_trigger";
    trigger.color = {0.2f, 0.95f, 0.45f, 0.45f};
    triggerMaterial_ = engine_.getMaterialManager()->add(trigger);
}

// Siatka terenu z tej samej funkcji wysokości co fizyka: kratka 1 m, normalne z różnic wysokości,
// co 4 m ciemniejszy pasek (widać skalę i ruch na płaskim).
void PhysicsDemo::createGroundMesh() {
    constexpr int kN = 160;
    constexpr float kStep = 1.0f, kHalf = kN * kStep * 0.5f;
    MeshData m;
    for (int iz = 0; iz <= kN; ++iz) {
        for (int ix = 0; ix <= kN; ++ix) {
            const float x = -kHalf + ix * kStep, z = -kHalf + iz * kStep;
            const float y = groundHeight(x, z);
            const Vec3 n = terrainNormal(groundHeight, x, z, 0.5f);
            const bool line = (ix % 4 == 0) || (iz % 4 == 0);
            const float shade = line ? 0.82f : 1.0f;
            m.vertices.push_back({{x, y, z}, {n.x, n.y, n.z}, {0.42f * shade, 0.55f * shade, 0.32f * shade},
                                  {static_cast<float>(ix), static_cast<float>(iz)}});
        }
    }
    for (int iz = 0; iz < kN; ++iz) {
        for (int ix = 0; ix < kN; ++ix) {
            const uint32_t a = iz * (kN + 1) + ix, b = a + 1, c = a + (kN + 1), d = c + 1;
            m.indices.insert(m.indices.end(), {a, c, b, b, c, d});
        }
    }
    engine_.getMeshManager()->loadMesh("phys_ground", m);
    Entity* e = scene_->createEntity("ground");
    auto* mc = e->addComponent<MeshComponent>("phys_ground");
    mc->materialHandle = groundMaterial_;
}

// Model kształtu fizyki: pudło / kula / kapsuła (walec + dwie półkule) z MeshBuilder, otoczka - jej ściany
// (płaskie cieniowanie), kształt złożony - modele części przesunięte i obrócone jak w bryle.
static MeshData shapeMeshData(const Shape& s, const Vec3& color) {
    MeshBuilder b;
    switch (s.type) {
    case ShapeType::Box:
        b.box({0, 0, 0}, {2.0f * s.halfExtents.x, 2.0f * s.halfExtents.y, 2.0f * s.halfExtents.z}, color);
        break;
    case ShapeType::Sphere:
        b.sphere({0, 0, 0}, s.radius, 8, 12, color);
        break;
    case ShapeType::Capsule:
        b.cylinder({0, -s.halfHeight, 0}, s.radius, 2.0f * s.halfHeight, 12, color);
        b.sphere({0, s.halfHeight, 0}, s.radius, 6, 12, color);
        b.sphere({0, -s.halfHeight, 0}, s.radius, 6, 12, color);
        break;
    case ShapeType::Convex: {
        MeshData m;
        for (const auto& f : s.hull->faces()) {
            const auto base = static_cast<uint32_t>(m.vertices.size());
            for (int id : f.loop) {
                const Vec3& p = s.hull->vertices()[id];
                m.vertices.push_back({{p.x, p.y, p.z}, {f.normal.x, f.normal.y, f.normal.z}, {color.x, color.y, color.z}, {0.0f, 0.0f}});
            }
            for (uint32_t k = 1; k + 1 < f.loop.size(); ++k) m.indices.insert(m.indices.end(), {base, base + k, base + k + 1});
        }
        return m;
    }
    case ShapeType::Compound:
        for (const auto& ch : s.compound->children()) {
            MeshData part = shapeMeshData(ch.shape, color);
            for (Vertex& v : part.vertices) {
                const Vec3 p = ch.position + rotateVector(ch.orientation, {v.position[0], v.position[1], v.position[2]});
                const Vec3 n = rotateVector(ch.orientation, {v.normal[0], v.normal[1], v.normal[2]});
                v.position = {p.x, p.y, p.z};
                v.normal = {n.x, n.y, n.z};
            }
            b.append(part);
        }
        break;
    case ShapeType::Mesh: break;   // siatki trójkątów: addTriangleMesh (własny model z tych samych trójkątów)
    }
    return b.build();
}

// Siatki modeli są wspólne dla ciał o tym samym kształcie i kolorze (nazwa z wymiarów; otoczka i kształt
// złożony - z adresu danych kształtu, które demo tworzy raz i trzyma przez cały czas działania).
std::string PhysicsDemo::meshFor(const Shape& s, const Vec3& color) {
    char name[200];
    const void* data = s.hull ? static_cast<const void*>(s.hull.get()) : static_cast<const void*>(s.compound.get());
    std::snprintf(name, sizeof(name), "phys_%d_%.3f_%.3f_%.3f_%.3f_%.3f_%p_%.2f_%.2f_%.2f", static_cast<int>(s.type), s.radius,
                  s.halfHeight, s.halfExtents.x, s.halfExtents.y, s.halfExtents.z, data, color.x, color.y, color.z);
    if (std::find(builtMeshes_.begin(), builtMeshes_.end(), name) != builtMeshes_.end()) return name;
    engine_.getMeshManager()->loadMesh(name, shapeMeshData(s, color));
    builtMeshes_.push_back(name);
    return name;
}

// Ciało fizyki + encja z siatką jego kształtu (BodyView łączy je - syncEntities przepisuje pozycję co klatkę).
BodyId PhysicsDemo::addBody(const BodyDesc& desc, const Vec3& color) {
    const BodyId id = physics_.createBody(desc);
    static int counter = 0;
    Entity* e = scene_->createEntity("body_" + std::to_string(++counter));
    auto* mc = e->addComponent<MeshComponent>(meshFor(desc.shape, color));
    mc->materialHandle = material_;
    views_.push_back({id, e});
    return id;
}

// Nieruchome ciało (podłoga, słup, rampa) z modelem.
void PhysicsDemo::addStatic(const Shape& shape, const Vec3& pos, const Quaternion& q, const Vec3& color) {
    BodyDesc d;
    d.type = BodyType::Static;
    d.shape = shape;
    d.position = pos;
    d.orientation = q;
    d.friction = 0.8f;
    addBody(d, color);
}

// Cała scena od nowa (też po R): świat fizyki, ciała i ich modele.
void PhysicsDemo::buildScene() {
    physics_ = PhysicsWorld{};
    physics_.setTerrain(groundHeight);
    createObstacles();
    createStacks();
    createBridge();
    createSeesaw();
    createNewtonsCradle();
    createSecondNewtonsCradle();
    createExperiments();
    createSweeper();
    createRagdoll({4.0f, 0.0f, 2.0f}, 3.14159f);
    createMeshZone();
    createShapeZone();
    createDominoRun();
    createWaterZone();
    createVehicle();
    createClothZone();
    createFractureZone();
    if (const char* n = std::getenv("PHYS_STRESS")) createStressWall(std::max(1, std::atoi(n)));
    initialBodies_ = physics_.bodyCount();
    // Równoległość: jedna pula wątków silnika jest wstrzykiwana do fizyki.
    // PHYS_SINGLE_THREAD=1 wyłącza ją do porównań wydajności.
    if (!std::getenv("PHYS_SINGLE_THREAD")) engine_.attachPhysics(physics_);
    // Solver kontaktów na wątkach przez kolorowanie grafu kontaktów: stosy i ściany skrzyń to jedna wielka wyspa,
    // więc podział na wyspy nic by nie dał. PHYS_SOLVER=islands - stary podział na wyspy (porównania).
    const char* solver = std::getenv("PHYS_SOLVER");
    physics_.parallelSolver = solver && std::string(solver) == "islands" ? PhysicsWorld::ParallelSolver::Islands
                                                                          : PhysicsWorld::ParallelSolver::Coloring;
    // Solver kontaktów SIMD (8 kontaktów naraz z AVX2, inaczej 2 x 4 z SSE - wybór wg procesora); PHYS_SIMD=0 - zwykły,
    // PHYS_SIMD=4 - zawsze SSE, do porównań (ENGINE_PROFILE=1: fizyka.solver.kontakty; ENGINE_SIMD=sse działa w całym silniku).
    if (const char* simd = std::getenv("PHYS_SIMD")) {
        physics_.simdSolver = std::string(simd) != "0";
        if (std::string(simd) == "4") physics_.simdLanes = 4;
    }
    // Pamięć kolizji par (stojące skrzynie nie liczą kolizji od nowa w każdym podkroku); PHYS_CACHE=0 - pełny test zawsze.
    if (const char* cache = std::getenv("PHYS_CACHE")) physics_.contactCaching = std::string(cache) != "0";
    syncEntities();
}

// Usuwa całą scenę (ciała, przeguby, encje, tkaniny, pojazd) - przed budową od nowa (klawisz R).
void PhysicsDemo::clearScene() {
    removeVehicle();
    clearCloths();
    if (waterSurfaceEntity_) scene_->removeEntity(waterSurfaceEntity_);
    if (triggerZoneEntity_) scene_->removeEntity(triggerZoneEntity_);
    if (breakRopeEntity_) scene_->removeEntity(breakRopeEntity_);
    for (Entity* e : cradleRopeEntities_) scene_->removeEntity(e);
    cradleRopeEntities_.clear();
    for (Entity* e : cradle2RopeA_) scene_->removeEntity(e);
    for (Entity* e : cradle2RopeB_) scene_->removeEntity(e);
    cradle2RopeA_.clear();
    cradle2RopeB_.clear();
    for (Entity* e : labVisualEntities_) scene_->removeEntity(e);
    labVisualEntities_.clear();
    cradle2Snapshot_.clear();
    cradle2Last_ = kInvalidBody;
    cradle2Max_ = 0.0f;
    waterSurfaceEntity_ = nullptr;
    triggerZoneEntity_ = nullptr;
    breakRopeEntity_ = nullptr;
    for (const BodyView& v : views_) {
        scene_->removeEntity(v.entity);
        if (!v.ownedMesh.empty()) engine_.getMeshManager()->removeMesh(v.ownedMesh);
    }
    views_.clear();
    breakables_.clear();
    fragments_ = 0;
    held_ = kInvalidBody;
    characterBody_ = kInvalidBody;
    characterMode_ = false;
    ragdolls_ = 0;
}

// Przeszkody statyczne: schody i rampy (kontroler postaci), cienka ściana (CCD), kamienne bloki na pagórku.
void PhysicsDemo::createObstacles() {
    // Schody: 8 stopni po 0,25 m (stepHeight postaci 0,3 - wchodzi), obok rampa łagodna (20 st.) i stroma (50 st.).
    stairsStart_ = {-14.0f, 0.0f, -4.0f};
    for (int i = 0; i < 8; ++i) {
        const float h = 0.25f * static_cast<float>(i + 1);
        addStatic(Shape::box({0.35f, h * 0.5f, 1.5f}), {stairsStart_.x + 0.7f * static_cast<float>(i), h * 0.5f, stairsStart_.z},
                  {0, 0, 0, 1}, kStoneColor);
    }
    addStatic(Shape::box({0.6f, 1.0f, 1.5f}), {stairsStart_.x + 5.9f, 1.0f, stairsStart_.z}, {0, 0, 0, 1}, kStoneColor);   // podest
    const float gentle = 0.35f, steep = 0.87f;
    addStatic(Shape::box({4.0f, 0.2f, 1.5f}), {-11.0f, 1.2f, -8.0f}, quaternionFromAxisAngle({0, 0, 1}, gentle), kStoneColor);
    addStatic(Shape::box({3.0f, 0.2f, 1.5f}), {-11.0f, 2.0f, -12.0f}, quaternionFromAxisAngle({0, 0, 1}, steep), kStoneColor);
    // Cienka ściana (10 cm) - strzelnica: pocisk 200 m/s (F) pokonuje 83 cm na podkrok, bez CCD przeleciałby.
    BodyDesc wall;
    wall.type = BodyType::Static;
    wall.shape = Shape::box({0.05f, 2.0f, 3.0f});
    wall.position = {14.0f, 2.0f, 18.0f};
    wall.restitution = 0.2f;
    thinWall_ = addBody(wall, kSteelColor);
    // Zerwalna lina: skrzynia wisi tuż pod belką, po przekroczeniu breakForce spada (strzał / wybuch).
    breakLoad_ = kInvalidBody;
    breakJoint_ = kInvalidJoint;
    brokenJoints_ = 0;
    addStatic(Shape::box({0.15f, 2.1f, 0.15f}), {8.0f, 2.1f, 26.0f}, {0, 0, 0, 1}, kSteelColor);
    addStatic(Shape::box({1.6f, 0.15f, 0.15f}), {9.5f, 4.05f, 26.0f}, {0, 0, 0, 1}, kSteelColor);
    const BodyId gantry = views_.back().id;
    {
        BodyDesc d;
        d.shape = Shape::box({0.35f, 0.35f, 0.35f});
        d.position = {10.7f, 3.18f, 26.0f};
        d.mass = 3.0f;
        d.canSleep = false;   // reakcja przegubu liczy się tylko dla ciał trzymanych przez solver
        breakLoad_ = addBody(d, kCrateColor);
        JointDesc link;
        link.type = JointType::Distance;
        link.a = gantry;
        link.b = breakLoad_;
        link.anchor = {10.7f, 4.05f, 26.0f};
        link.anchorB = {10.7f, 3.53f, 26.0f};
        link.rope = true;
        link.breakForce = 45.0f;   // ciężar 3 * 9,81 = 29 N - poniżej progu
        breakJoint_ = physics_.createJoint(link);

        // Widoczna lina: cienki walec od belki do góry skrzyni (znika po zerwaniu).
        if (std::find(builtMeshes_.begin(), builtMeshes_.end(), "phys_rope") == builtMeshes_.end()) {
            MeshBuilder b;
            b.cylinder({0, 0, 0}, 0.02f, 0.52f, 6, {0.25f, 0.22f, 0.2f});
            engine_.getMeshManager()->loadMesh("phys_rope", b.build());
            builtMeshes_.push_back("phys_rope");
        }
        breakRopeEntity_ = scene_->createEntity("break_rope");
        breakRopeEntity_->transform().position = {10.7f, 3.53f, 26.0f};
        breakRopeEntity_->addComponent<MeshComponent>("phys_rope")->materialHandle = material_;
    }
    // Ruchoma platforma (kinematyczna): jedzie w tę i z powrotem; w trybie postaci (C) można na niej jechać.
    movingPlatformPhase_ = 0.0f;
    movingPlatformHome_ = {5.0f, 0.125f, 2.0f};
    {
        BodyDesc d;
        d.type = BodyType::Kinematic;
        d.shape = Shape::box({1.5f, 0.125f, 1.5f});
        d.position = movingPlatformHome_;
        d.friction = 0.9f;
        movingPlatform_ = addBody(d, kSteelColor);
    }
    // Kamienne bloki na pagórku.
    addStatic(Shape::box({1.0f, 0.6f, 1.0f}), {26.0f, groundHeight(26.0f, -8.0f) + 0.3f, -8.0f}, yawQ(0.6f), kStoneColor);
    addStatic(Shape::sphere(1.2f), {34.0f, groundHeight(34.0f, -15.0f), -15.0f}, {0, 0, 0, 1}, kStoneColor);
    // Ruchome na szczycie pagórka: kule i kapsuły zjadą, gdy się je trąci (albo same, z boku zbocza).
    for (int i = 0; i < 5; ++i) {
        BodyDesc d;
        const float a = static_cast<float>(i) * 1.25f;
        const float x = 30.0f + std::cos(a) * 3.0f, z = -12.0f + std::sin(a) * 3.0f;
        d.shape = i % 2 ? Shape::capsule(0.35f, 0.5f) : Shape::sphere(0.5f);
        d.position = {x, groundHeight(x, z) + 1.5f, z};
        d.mass = 3.0f;
        d.restitution = 0.3f;
        addBody(d, i % 2 ? kCapsuleColor : kBallColor);
    }
}

// Piramida (5-4-3-2-1) i wieża 8 skrzyń: stos stoi dzięki ciepłemu startowi solvera; po chwili całe
// grupy zasypiają (wyspy - w debugerze 3 widać kolory wysp).
void PhysicsDemo::createStacks() {
    const Vec3 pyramid{0.0f, 0.0f, 12.0f};
    for (int row = 0; row < 5; ++row) {
        for (int i = 0; i < 5 - row; ++i) {
            BodyDesc d;
            d.shape = Shape::box({0.5f, 0.5f, 0.5f});
            d.position = {pyramid.x + (static_cast<float>(i) - (4 - row) * 0.5f) * 1.02f, 0.5f + row * 1.0f, pyramid.z};
            d.mass = 4.0f;
            const BodyId id = addBody(d, kCrateColor);
            if (row == 4) {
                pyramidTop_ = d.position;
                pyramidTopBody_ = id;
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        d.position = {-7.0f, 0.4f + i * 0.8f, 12.0f};
        d.mass = 2.0f;
        addBody(d, i % 2 ? kCrateColor : kWoodColor);
        towerTop_ = d.position;
    }
}

// PHYS_STRESS=<n>: ściana z n skrzyń w cegiełkę (jedna wyspa) - pomiar solvera kontaktów na wątkach
// (ENGINE_PROFILE=1 pokazuje fizyka.solver.kontakty; porównanie: PHYS_SOLVER=islands, PHYS_SINGLE_THREAD=1).
void PhysicsDemo::createStressWall(int count) {
    const int perRow = 20;
    const Vec3 origin{-8.0f, 0.0f, 24.0f};
    for (int i = 0; i < count; ++i) {
        const int row = i / perRow, col = i % perRow;
        BodyDesc d;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        d.position = {origin.x + col * 0.81f + (row % 2) * 0.4f, origin.y + 0.4f + row * 0.8f, origin.z};
        d.mass = 2.0f;
        addBody(d, (row + col) % 2 ? kCrateColor : kWoodColor);
    }
}

// Most: 10 desek między dwoma słupami. Sąsiednie deski łączy prawdziwy zawias (Hinge) o osi Z - deska
// obraca się tylko wokół poprzecznej osi mostu, bez skręcania wokół własnej długości.
void PhysicsDemo::createBridge() {
    const float y = 3.0f, z = -16.0f, plank = 1.2f;
    const int count = 10;
    const float x0 = -0.5f * plank * count;
    addStatic(Shape::box({0.4f, y * 0.5f, 1.2f}), {x0 - 0.4f, y * 0.5f, z}, {0, 0, 0, 1}, kStoneColor);
    addStatic(Shape::box({0.4f, y * 0.5f, 1.2f}), {-x0 + 0.4f, y * 0.5f, z}, {0, 0, 0, 1}, kStoneColor);
    const BodyId postL = views_[views_.size() - 2].id, postR = views_.back().id;
    bridgeMid_ = kInvalidBody;
    BodyId prev = postL;
    for (int i = 0; i <= count; ++i) {
        const float edge = x0 + plank * static_cast<float>(i);   // krawędź między deską i-1 a i
        BodyId next = postR;
        if (i < count) {
            BodyDesc d;
            d.shape = Shape::box({plank * 0.5f - 0.02f, 0.08f, 1.0f});
            d.position = {edge + plank * 0.5f, y - 0.08f, z};
            d.mass = 3.0f;
            d.friction = 0.9f;
            next = addBody(d, kWoodColor);
            if (i == count / 2) bridgeMid_ = next;
        }
        JointDesc j;
        j.type = JointType::Hinge;
        j.a = prev;
        j.b = next;
        j.anchor = {edge, y - 0.08f, z};
        j.axis = {0.0f, 0.0f, 1.0f};   // oś poprzeczna mostu (deski kołyszą się wzdłuż przęsła)
        physics_.createJoint(j);
        prev = next;
    }
}

// Huśtawka: deska na zawiasie (Hinge, oś Z) nad kamiennym klockiem. Skrzynia na jednym końcu.
void PhysicsDemo::createSeesaw() {
    const Vec3 pivot{10.0f, 0.0f, -4.0f};
    addStatic(Shape::box({0.3f, 0.5f, 0.8f}), {pivot.x, 0.5f, pivot.z}, {0, 0, 0, 1}, kStoneColor);
    const BodyId base = views_.back().id;
    BodyDesc d;
    d.shape = Shape::box({3.0f, 0.1f, 0.6f});
    d.position = {pivot.x, 1.1f, pivot.z};
    d.mass = 6.0f;
    const BodyId plank = addBody(d, kWoodColor);
    JointDesc hinge;
    hinge.type = JointType::Hinge;
    hinge.a = base;
    hinge.b = plank;
    hinge.anchor = {pivot.x, 1.05f, pivot.z};
    hinge.axis = {0.0f, 0.0f, 1.0f};
    physics_.createJoint(hinge);
    BodyDesc box;
    box.shape = Shape::box({0.4f, 0.4f, 0.4f});
    box.position = {pivot.x + 2.5f, 1.8f, pivot.z};
    box.mass = 3.0f;
    addBody(box, kCrateColor);
}

// Kołyska Newtona: 5 kul na sztywnych "linkach" (przegub kulowy w punkcie zawieszenia), odbicie 1 i brak
// tarcia - uderzenie skrajnej kuli przechodzi przez rząd i odbija tylko ostatnią.
void PhysicsDemo::createNewtonsCradle() {
    const Vec3 c{-12.0f, 0.0f, 18.0f};
    const float barY = 4.0f, length = 2.5f, r = 0.5f;
    // Kule wiszą z minimalnym odstępem (5 mm). Pary o restitution 1 nie dostają kontaktu spekulacyjnego
    // (physics_world.cpp), więc uderzenie przechodzi przez rząd kolejno w podkrokach - bez tego solver
    // widział kilka kontaktów naraz i kilka kul odlatywało zamiast tylko ostatniej.
    constexpr float kGap = 0.005f;
    // Rama szersza niż zasięg wychylenia (odciągnięta kula jest 1,9 m za skrajną) - inaczej kula zaczynałaby
    // ruch za słupkiem i zawisała na nim.
    addStatic(Shape::box({7.0f, 0.1f, 0.1f}), {c.x, barY, c.z}, {0, 0, 0, 1}, kSteelColor);
    const BodyId bar = views_.back().id;
    for (float px : {-7.0f, 7.0f}) addStatic(Shape::box({0.1f, barY * 0.5f, 0.1f}), {c.x + px, barY * 0.5f, c.z}, {0, 0, 0, 1}, kSteelColor);
    cradleBalls_.clear();
    cradleAnchors_.clear();
    cradleRopeEntities_.clear();
    cradleSnapshot_.clear();
    if (std::find(builtMeshes_.begin(), builtMeshes_.end(), "phys_cradle_rope") == builtMeshes_.end()) {
        MeshBuilder b;
        b.cylinder({0.0f, 0.0f, 0.0f}, 0.03f, 1.0f, 6, {0.62f, 0.63f, 0.66f});
        engine_.getMeshManager()->loadMesh("phys_cradle_rope", b.build());
        builtMeshes_.push_back("phys_cradle_rope");
    }
    for (int i = 0; i < 5; ++i) {
        const float x = c.x + (static_cast<float>(i) - 2.0f) * (2.0f * r + kGap);
        BodyDesc d;
        d.shape = Shape::sphere(r);
        d.position = {x, barY - length, c.z};
        d.mass = 2.0f;
        d.restitution = 1.0f;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        // Skrajne kule stale się kołyszą; środkowe po uderzeniu powinny stać w miejscu i mogą zasnąć.
        // Sen zamraża drobny szum solvera, który z czasem przesuwał cały rząd i psuł kolejne odbicia.
        d.canSleep = i > 0 && i < 4;
        if (i == 0) {
            // Pierwsza kula odciągnięta o 50 stopni - puszczona uderzy w pozostałe.
            const float a = 0.87f;
            d.position = {x - std::sin(a) * length, barY - std::cos(a) * length, c.z};
        }
        const BodyId ball = addBody(d, kSteelColor);
        cradleBalls_.push_back(ball);
        cradleAnchors_.push_back({x, barY, c.z});
        JointDesc j;
        j.a = bar;
        j.b = ball;
        j.anchor = {x, barY, c.z};
        physics_.createJoint(j);
        Entity* rope = scene_->createEntity("cradle_rope_" + std::to_string(i));
        rope->addComponent<MeshComponent>("phys_cradle_rope")->materialHandle = material_;
        cradleRopeEntities_.push_back(rope);
    }
    cradleLast_ = cradleBalls_.back();
}

// Druga kołyska Newtona: kule wiszą na dwóch linach do dwóch równoległych belek. Dwie liny tworzą
// trójkąt w poprzek rzędu, więc ręczne pchnięcie w bok nie rozhuśta kul na boki - tak jak w prawdziwej
// kołysce. Fizycznie to dwa przeguby Distance (lina) na każdą kulę, oba do tego samego punktu na górze kuli.
void PhysicsDemo::createSecondNewtonsCradle() {
    const Vec3 c{-2.0f, 0.0f, 34.0f};
    const float barY = 4.0f, r = 0.5f, swingR = 2.0f, beamHalf = 1.4f;
    constexpr float kPi = 3.14159265f;
    const float ropeLength = std::sqrt(swingR * swingR + beamHalf * beamHalf);
    // Dwie belki równoległe do rzędu (wzdłuż X) i po dwa słupki na końcach.
    BodyId beams[2];
    for (int side = 0; side < 2; ++side) {
        const float z = c.z + (side == 0 ? -beamHalf : beamHalf);
        addStatic(Shape::box({7.0f, 0.1f, 0.08f}), {c.x, barY, z}, {0, 0, 0, 1}, kSteelColor);
        beams[side] = views_.back().id;
        for (float px : {-7.0f, 7.0f}) addStatic(Shape::box({0.08f, barY * 0.5f, 0.08f}), {c.x + px, barY * 0.5f, z}, {0, 0, 0, 1}, kSteelColor);
    }
    cradle2Balls_.clear();
    cradle2AnchorA_.clear();
    cradle2AnchorB_.clear();
    cradle2RopeA_.clear();
    cradle2RopeB_.clear();
    cradle2Snapshot_.clear();
    cradle2Last_ = kInvalidBody;
    cradle2Max_ = 0.0f;
    if (std::find(builtMeshes_.begin(), builtMeshes_.end(), "phys_cradle_rope") == builtMeshes_.end()) {
        MeshBuilder b;
        b.cylinder({0.0f, 0.0f, 0.0f}, 0.03f, 1.0f, 6, {0.62f, 0.63f, 0.66f});
        engine_.getMeshManager()->loadMesh("phys_cradle_rope", b.build());
        builtMeshes_.push_back("phys_cradle_rope");
    }
    constexpr float kGap = 0.005f;
    constexpr int kBallCount = 10;
    for (int i = 0; i < kBallCount; ++i) {
        const float x = c.x + (static_cast<float>(i) - 0.5f * static_cast<float>(kBallCount - 1)) * (2.0f * r + kGap);
        const float a = i == 0 ? 0.87f : 0.0f;   // pierwsza kula odciągnięta w płaszczyźnie X-Y
        const Vec3 center{x - std::sin(a) * swingR, barY - std::cos(a) * swingR - r, c.z};
        BodyDesc d;
        d.shape = Shape::sphere(r);
        d.position = center;
        d.mass = 2.0f;
        d.restitution = 1.0f;
        d.friction = 0.0f;
        d.linearDamping = 0.0f;
        d.angularDamping = 0.0f;
        d.lockRotation = true;   // kula nie obraca się - punkt zawieszenia zostaje na górze
        d.canSleep = i > 0 && i < kBallCount - 1;
        const BodyId ball = addBody(d, i == 0 ? kBallColor : kSteelColor);
        cradle2Balls_.push_back(ball);
        const Vec3 top = center + Vec3{0.0f, r, 0.0f};   // punkt na górze kuli (dla wychylonej też na łuku lin)
        const Vec3 anchorA{x, barY, c.z - beamHalf};
        const Vec3 anchorB{x, barY, c.z + beamHalf};
        cradle2AnchorA_.push_back(anchorA);
        cradle2AnchorB_.push_back(anchorB);
        for (int side = 0; side < 2; ++side) {
            JointDesc j;
            j.type = JointType::Distance;
            j.a = beams[side];
            j.b = ball;
            j.anchor = side == 0 ? anchorA : anchorB;
            j.anchorB = top;
            j.length = ropeLength;
            j.rope = true;
            physics_.createJoint(j);
        }
        Entity* ropeA = scene_->createEntity("cradle2_rope_a_" + std::to_string(i));
        ropeA->addComponent<MeshComponent>("phys_cradle_rope")->materialHandle = material_;
        cradle2RopeA_.push_back(ropeA);
        Entity* ropeB = scene_->createEntity("cradle2_rope_b_" + std::to_string(i));
        ropeB->addComponent<MeshComponent>("phys_cradle_rope")->materialHandle = material_;
        cradle2RopeB_.push_back(ropeB);
    }
    cradle2Last_ = cradle2Balls_.back();
}

// Obrotowe ramię: ciało KINEMATYCZNE (obraca je kod w updateSweeper), wokół leżą kule i kapsuły.
// Kinematyczne ma nieskończoną masę - pcha wszystko, a samo się nie zatrzymuje.
void PhysicsDemo::createSweeper() {
    const Vec3 center{20.0f, 0.0f, 6.0f};
    addStatic(Shape::capsule(0.4f, 0.3f), {center.x, 0.7f, center.z}, {0, 0, 0, 1}, kSteelColor);
    BodyDesc d;
    d.type = BodyType::Kinematic;
    d.shape = Shape::box({5.0f, 0.3f, 0.25f});
    d.position = {center.x, 0.5f, center.z};
    sweeper_ = addBody(d, kSweeperColor);
    // Niski płot wokół ramienia: odrzucone kule zostają w zagrodzie. Bez niego jedna z nich toczyła się ~12 j.
    // po gładkiej ziemi prosto w rząd domina i przewracała kostki przed testem. Promień 7: ramię (5) + kapsuła
    // ułożona wzdłuż niego (1,2) nie sięga płotu - przy 6,5 ramię dociskało ją do płotu i wyrzucało górą.
    constexpr int kFenceSegments = 30;
    constexpr float kFenceRadius = 7.0f, kFenceHalfH = 0.5f, kPi = 3.14159265f;
    const float halfLength = kPi * kFenceRadius / static_cast<float>(kFenceSegments) + 0.03f;   // lekka zakładka
    for (int k = 0; k < kFenceSegments; ++k) {
        const float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(kFenceSegments);
        const float x = center.x + std::cos(a) * kFenceRadius, z = center.z + std::sin(a) * kFenceRadius;
        // Oś X segmentu wzdłuż okręgu (styczna (-sin a, 0, cos a)) - obrót wokół Y o -(a + 90°).
        addStatic(Shape::box({halfLength, kFenceHalfH, 0.12f}), {x, groundHeight(x, z) + kFenceHalfH, z},
                  yawQ(-(a + kPi * 0.5f)), kStoneColor);
    }
    for (int i = 0; i < 10; ++i) {
        const float a = static_cast<float>(i) * 0.63f, rr = 2.0f + static_cast<float>(i % 3) * 1.1f;
        BodyDesc b;
        b.shape = i % 3 == 0 ? Shape::capsule(0.25f, 0.35f) : Shape::sphere(0.35f);
        b.position = {center.x + std::cos(a) * rr, 1.0f, center.z + std::sin(a) * rr};
        b.mass = 1.0f;
        addBody(b, i % 3 == 0 ? kCapsuleColor : kBallColor);
    }
}

// Ragdoll: prosty szablon człowieka (11 części, jak w tests/physics_tests.cpp) w skali ~1,75 m.
void PhysicsDemo::createRagdoll(const Vec3& feet, float yaw) {
    if (ragdollTemplate_.empty()) {
        auto add = [&](const char* name, int parent, Vec3 a, Vec3 b, float r, float mass, float swing) {
            ragdollTemplate_.parts.push_back({name, parent, a, b, r, mass, swing});
            return static_cast<int>(ragdollTemplate_.parts.size()) - 1;
        };
        const int pelvis = add("pelvis", -1, {0, 4.0f, 0}, {0, 4.8f, 0}, 0.7f, 0.15f, 1.0f);
        const int chest = add("chest", pelvis, {0, 4.8f, 0}, {0, 6.6f, 0}, 0.8f, 0.25f, 0.5f);
        add("head", chest, {0, 6.6f, 0}, {0, 7.6f, 0}, 0.6f, 0.08f, 0.6f);
        for (float side : {-1.0f, 1.0f}) {
            const int arm = add("arm", chest, {side * 1.0f, 6.4f, 0}, {side * 1.2f, 5.0f, 0}, 0.3f, 0.04f, 1.4f);
            add("forearm", arm, {side * 1.2f, 5.0f, 0}, {side * 1.3f, 3.7f, 0}, 0.25f, 0.03f, 1.3f);
            const int thigh = add("thigh", pelvis, {side * 0.5f, 4.0f, 0}, {side * 0.5f, 2.1f, 0}, 0.4f, 0.1f, 1.2f);
            add("shin", thigh, {side * 0.5f, 2.1f, 0}, {side * 0.5f, 0.3f, 0}, 0.3f, 0.07f, 1.3f);
        }
    }
    RagdollOptions o;
    o.totalMass = 70.0f;
    o.jointFriction = 400.0f;
    o.collisionGroup = ++ragdolls_;
    const Ragdoll r = spawnRagdoll(physics_, ragdollTemplate_, feet, yaw, 0.23f, o);
    // Modele części: kapsuły dopasowane do kształtów ciał ragdolla.
    for (BodyId id : r.bodies) {
        static int counter = 0;
        Entity* e = scene_->createEntity("ragdoll_" + std::to_string(++counter));
        auto* mc = e->addComponent<MeshComponent>(meshFor(physics_.body(id).shape, kRagdollColor));
        mc->materialHandle = material_;
        views_.push_back({id, e});
    }
}

// Modele za ciałami: pozycja i obrót (kwaternion -> kąty Eulera silnika). V ukrywa modele (sam debuger).
// Siatka trójkątów: ciało statyczne z kształtem Mesh i model z tych samych trójkątów (płaskie cieniowanie -
// każdy trójkąt ma własne wierzchołki z normalną ściany; co drugi pas ciemniejszy, żeby było widać krzywiznę).
// Model dostaje "grubość": boki w dół do poziomu terenu i dno, więc z zewnątrz wygląda jak lity kamień, a nie
// pojedyncza kartka, przez którą widać przedmioty po drugiej stronie.
void PhysicsDemo::addTriangleMesh(const std::string& name, const std::vector<Vec3>& vertices, const std::vector<uint32_t>& indices,
                                  const Vec3& pos, const Vec3& color, bool flatEndCaps) {
    auto mesh = TriangleMesh::create(vertices, indices);
    MeshData m;
    auto emit = [&](const Vec3& a, const Vec3& c, const Vec3& d, const Vec3& n, const Vec3& col) {
        Vec3 c2 = c, d2 = d;
        if (dot(cross(c2 - a, d2 - a), n) < 0.0f) std::swap(c2, d2);
        const auto base = static_cast<uint32_t>(m.vertices.size());
        for (const Vec3& p : {a, c2, d2}) {
            m.vertices.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, {col.x, col.y, col.z}, {0.0f, 0.0f}});
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2});
    };
    for (int t = 0; t < mesh->triangleCount(); ++t) {
        Vec3 a, b, c;
        mesh->triangle(t, a, b, c);
        Vec3 n = mesh->normal(t);
        if (n.y < 0.0f) n = -n;   // model dwustronny (bez odrzucania tylnych ścian) - światło z góry
        const float shade = ((t / 2) % 2) ? 0.85f : 1.0f;
        emit(a, b, c, n, {color.x * shade, color.y * shade, color.z * shade});
    }
    // Krawędzie brzegu siatki (użyte przez jeden trójkąt) - w dół powstają ściany boczne,
    // a pod całością dno. Dzięki temu bryła jest domknięta także od spodu i z boku.
    std::map<std::pair<uint32_t, uint32_t>, int> edges;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t t[3] = {indices[i], indices[i + 1], indices[i + 2]};
        for (int k = 0; k < 3; ++k) {
            const uint32_t a = t[k], b = t[(k + 1) % 3];
            ++edges[{std::min(a, b), std::max(a, b)}];
        }
    }
    const float bottomY = -pos.y - 0.2f;   // lokalnie: światowe y ~ -0,2 (pod terenem)
    const Vec3 sideColor{color.x * 0.78f, color.y * 0.78f, color.z * 0.78f};
    Vec3 lo = vertices[0], hi = vertices[0];
    for (const Vec3& p : vertices) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    for (const auto& [edge, count] : edges) {
        if (count != 1) continue;
        const Vec3& a = vertices[edge.first];
        const Vec3& b = vertices[edge.second];
        // Na końcach rynny zamiast skośnego fartucha jest płaska ściana (patrz niżej).
        if (flatEndCaps && std::abs(a.z - lo.z) < 1e-4f && std::abs(b.z - lo.z) < 1e-4f) continue;
        if (flatEndCaps && std::abs(a.z - hi.z) < 1e-4f && std::abs(b.z - hi.z) < 1e-4f) continue;
        const Vec3 ba{a.x, bottomY, a.z}, bb{b.x, bottomY, b.z};
        Vec3 out{0.5f * (a.x + b.x), 0.0f, 0.5f * (a.z + b.z)};
        const float len = std::hypot(out.x, out.z);
        out = len > 1e-5f ? Vec3{out.x / len, 0.0f, out.z / len} : Vec3{0.0f, 0.0f, 1.0f};
        emit(a, b, bb, out, sideColor);
        emit(a, bb, ba, out, sideColor);
    }
    // Rynna: płaskie ściany na obu końcach (bryła zamknięta z przodu i tyłu, nie tylko boki).
    if (flatEndCaps) {
        for (float z : {lo.z, hi.z}) {
            const Vec3 n{0.0f, 0.0f, z == lo.z ? -1.0f : 1.0f};
            const Vec3 a{lo.x, bottomY, z}, b{hi.x, bottomY, z};
            const Vec3 c{hi.x, hi.y, z}, d{lo.x, hi.y, z};
            emit(a, b, c, n, sideColor);
            emit(a, c, d, n, sideColor);
        }
    }
    const Vec3 down{0.0f, -1.0f, 0.0f};
    const Vec3 c00{lo.x, bottomY, lo.z}, c10{hi.x, bottomY, lo.z}, c11{hi.x, bottomY, hi.z}, c01{lo.x, bottomY, hi.z};
    emit(c00, c11, c10, down, sideColor);
    emit(c00, c01, c11, down, sideColor);
    engine_.getMeshManager()->loadMesh(name, m);   // stała nazwa - po resecie (R) siatka jest nadpisywana
    BodyDesc d;
    d.type = BodyType::Static;
    d.shape = Shape::triangleMesh(mesh);
    d.position = pos;
    d.friction = 0.7f;
    const BodyId id = physics_.createBody(d);
    Entity* e = scene_->createEntity(name);
    auto* mc = e->addComponent<MeshComponent>(name);
    mc->materialHandle = groundMaterial_;
    views_.push_back({id, e});
}

// Siatka trójkątów n x n na kwadracie o boku size (środek 0, 0), wysokość z funkcji h(x, z).
template <class H>
static void gridTriangles(int n, float size, H h, std::vector<Vec3>& v, std::vector<uint32_t>& idx) {
    for (int iz = 0; iz <= n; ++iz) {
        for (int ix = 0; ix <= n; ++ix) {
            const float x = -size * 0.5f + size * static_cast<float>(ix) / static_cast<float>(n);
            const float z = -size * 0.5f + size * static_cast<float>(iz) / static_cast<float>(n);
            v.push_back({x, h(x, z), z});
        }
    }
    for (int iz = 0; iz < n; ++iz) {
        for (int ix = 0; ix < n; ++ix) {
            const auto a = static_cast<uint32_t>(iz * (n + 1) + ix), b = a + 1, c = a + static_cast<uint32_t>(n + 1), d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
}

// Strefa siatek trójkątów: rynna (half-pipe, przekrój paraboli) i misa. Kule toczą się tam i z powrotem,
// skrzynie zsuwają się i zatrzymują na dnie. Kształt Mesh - dowolna powierzchnia nieruchoma.
void PhysicsDemo::createMeshZone() {
    halfpipeCenter_ = {-32.0f, 0.05f, 2.0f};
    std::vector<Vec3> v;
    std::vector<uint32_t> idx;
    gridTriangles(24, 12.0f, [](float x, float) { return 0.12f * x * x; }, v, idx);
    // Rynna jest dłuższa w osi Z niż kwadrat siatki: rozciągamy ją 1,5 razy.
    for (Vec3& p : v) p.z *= 1.5f;
    addTriangleMesh("phys_halfpipe", v, idx, halfpipeCenter_, kStoneColor, true);   // płaskie ściany na końcach
    // Fizyczne ściany na końcach rynny - model jest domknięty, więc kolizja musi być taka sama.
    for (float side : {-1.0f, 1.0f}) {
        addStatic(Shape::box({6.2f, 2.3f, 0.25f}),
                  {halfpipeCenter_.x, halfpipeCenter_.y + 2.3f, halfpipeCenter_.z + side * (9.0f + 0.25f)},
                  {0, 0, 0, 1}, kStoneColor);
    }
    meshZoneCrates_.clear();
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        const float side = (i % 2) ? 1.0f : -1.0f;
        const float x = side * 4.0f;
        d.position = halfpipeCenter_ + Vec3{x, 0.12f * x * x + 0.8f, -4.0f + 4.0f * static_cast<float>(i)};
        // Śliska skrzynia (tarcie pary ~0,26) zatrzymuje się tam, gdzie nachylenie rynny tan = 0,24 x
        // spada poniżej tarcia - ok. 1 m od dna. Przy zwykłym tarciu (0,6) stanęłaby na zboczu 2,5 m od dna.
        d.friction = 0.1f;
        meshZoneCrates_.push_back(addBody(d, kCrateColor));
    }
    for (int i = 0; i < 4; ++i) {
        BodyDesc d;
        d.shape = Shape::sphere(0.45f);
        const float x = (i % 2) ? 5.0f : -5.0f;
        d.position = halfpipeCenter_ + Vec3{x, 0.12f * x * x + 0.8f, -6.0f + 4.0f * static_cast<float>(i)};
        d.angularDamping = 0.3f;
        addBody(d, kBallColor);
    }
    // Misa: paraboloida obrotowa ucięta na wysokości brzegu.
    const Vec3 bowl{-32.0f, 0.05f, 18.0f};
    v.clear();
    idx.clear();
    gridTriangles(20, 12.0f, [](float x, float z) { return std::min(0.1f * (x * x + z * z), 3.0f); }, v, idx);
    addTriangleMesh("phys_bowl", v, idx, bowl, kSteelColor);
    for (int i = 0; i < 6; ++i) {
        BodyDesc d;
        d.shape = (i % 3 == 2) ? Shape::capsule(0.25f, 0.35f) : Shape::sphere(0.35f);
        const float a = static_cast<float>(i) * 1.047f;
        d.position = bowl + Vec3{4.0f * std::cos(a), 3.0f, 4.0f * std::sin(a)};
        addBody(d, (i % 3 == 2) ? kCapsuleColor : kBallColor);
    }
}

// Dane kształtów otoczek i brył złożonych - tworzone raz (modele mają nazwy z adresu tych danych, więc
// reset sceny R używa tych samych siatek zamiast tworzyć nowe).
void PhysicsDemo::createShapeData() {
    if (tableShape_) return;
    // Kamienie: punkty na elipsoidzie z losowym "wgnieceniem" (stałe ziarno - zawsze te same kamienie).
    unsigned seed = 12345;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / static_cast<float>(1u << 24);
    };
    for (auto& rock : rockHulls_) {
        std::vector<Vec3> pts;
        const Vec3 size{0.6f + 0.3f * rnd(), 0.4f + 0.2f * rnd(), 0.5f + 0.3f * rnd()};
        for (int i = 0; i < 16; ++i) {
            const float a = rnd() * 6.2832f, b = std::acos(2.0f * rnd() - 1.0f), r = 0.75f + 0.25f * rnd();
            pts.push_back({size.x * r * std::sin(b) * std::cos(a), size.y * r * std::cos(b), size.z * r * std::sin(b) * std::sin(a)});
        }
        rock = ConvexHull::create(pts);
    }
    // Kryształ: wydłużony ośmiościan (dwa ostrosłupy o wspólnej podstawie sześciokątnej).
    std::vector<Vec3> crystal{{0, 0.9f, 0}, {0, -0.6f, 0}};
    for (int i = 0; i < 6; ++i) crystal.push_back({0.3f * std::cos(i * 1.0472f), 0.0f, 0.3f * std::sin(i * 1.0472f)});
    crystalHull_ = ConvexHull::create(crystal);
    cubeHull_ = ConvexHull::create({{-0.4f, -0.4f, -0.4f}, {0.4f, -0.4f, -0.4f}, {-0.4f, 0.4f, -0.4f}, {0.4f, 0.4f, -0.4f},
                                    {-0.4f, -0.4f, 0.4f}, {0.4f, -0.4f, 0.4f}, {-0.4f, 0.4f, 0.4f}, {0.4f, 0.4f, 0.4f}});
    // Stół: blat i 4 nogi.
    std::vector<CompoundShape::Child> table{{Shape::box({1.2f, 0.06f, 0.7f}), {0.0f, 1.0f, 0.0f}, {0, 0, 0, 1}}};
    for (int i = 0; i < 4; ++i) {
        table.push_back({Shape::box({0.06f, 0.47f, 0.06f}), {(i & 1) ? 1.05f : -1.05f, 0.47f, (i & 2) ? 0.55f : -0.55f}, {0, 0, 0, 1}});
    }
    tableShape_ = CompoundShape::create(table);
    // Hantla: dwie kule na drążku (kapsuła obrócona do poziomu).
    dumbbellShape_ = CompoundShape::create({{Shape::sphere(0.22f), {-0.45f, 0, 0}, {0, 0, 0, 1}},
                                            {Shape::sphere(0.22f), {0.45f, 0, 0}, {0, 0, 0, 1}},
                                            {Shape::capsule(0.05f, 0.4f), {0, 0, 0}, quaternionFromAxisAngle({0, 0, 1}, 1.5708f)}});
    // Litera L z dwóch pudeł - środek masy poza środkiem pudeł, więc L przewraca się "po swojemu".
    lShape_ = CompoundShape::create({{Shape::box({0.2f, 0.8f, 0.3f}), {0.0f, 0.8f, 0.0f}, {0, 0, 0, 1}},
                                     {Shape::box({0.4f, 0.2f, 0.3f}), {0.6f, 0.2f, 0.0f}, {0, 0, 0, 1}}});
}

// Strefa brył: otoczki wypukłe (kamienie toczą się z pagórka, kryształy, stos sześcianów-otoczek) i kształty
// złożone (stół ze skrzyniami na blacie, hantle, litera L).
void PhysicsDemo::createShapeZone() {
    createShapeData();
    const Vec3 rockColor{0.5f, 0.47f, 0.44f}, crystalColor{0.45f, 0.75f, 0.95f};
    rockBodies_.clear();
    for (int i = 0; i < 3; ++i) {
        // Na zboczu pagórka (szczyt w (30, -12) jest prawie płaski), z pchnięciem w dół - toczą się i koziołkują.
        BodyDesc d;
        d.shape = Shape::convex(rockHulls_[i]);
        const float a = -2.4f + 0.5f * static_cast<float>(i);
        const Vec3 out{std::cos(a), 0.0f, std::sin(a)};
        const float x = 30.0f + 3.5f * out.x, z = -12.0f + 3.5f * out.z;
        d.position = {x, groundHeight(x, z) + 1.0f, z};
        d.linearVelocity = out * 3.0f;
        d.mass = 3.0f;
        rockBodies_.push_back(addBody(d, rockColor));
    }
    shapeZone_ = {16.0f, 0.0f, -27.0f};
    {
        BodyDesc d;
        d.shape = Shape::compoundOf(tableShape_);
        d.position = shapeZone_ + tableShape_->centerOffset() + Vec3{0.0f, 0.01f, 0.0f};
        d.mass = 15.0f;
        tableBody_ = addBody(d, kWoodColor);
        for (int i = 0; i < 2; ++i) {
            BodyDesc c;
            c.shape = Shape::box({0.25f, 0.25f, 0.25f});
            c.position = shapeZone_ + Vec3{-0.5f + 1.0f * static_cast<float>(i), 1.06f + 0.26f, 0.0f};
            addBody(c, kCrateColor);
        }
    }
    for (int i = 0; i < 2; ++i) {
        BodyDesc d;
        d.shape = Shape::compoundOf(dumbbellShape_);
        d.position = shapeZone_ + Vec3{-3.0f, 0.3f + 0.5f * static_cast<float>(i), 2.0f + 0.2f * static_cast<float>(i)};
        d.orientation = quaternionFromAxisAngle({0, 1, 0}, 0.7f * static_cast<float>(i));
        d.mass = 4.0f;
        addBody(d, kSteelColor);
    }
    {
        BodyDesc d;
        d.shape = Shape::compoundOf(lShape_);
        d.position = shapeZone_ + Vec3{3.0f, 0.02f, 2.0f} + lShape_->centerOffset();
        d.mass = 5.0f;
        addBody(d, kCapsuleColor);
    }
    for (int i = 0; i < 4; ++i) {
        BodyDesc d;
        d.shape = Shape::convex(crystalHull_);
        d.position = shapeZone_ + Vec3{-3.0f + 0.4f * static_cast<float>(i), 1.5f + 1.2f * static_cast<float>(i), -2.5f};
        d.orientation = quaternionFromAxisAngle(normalize(Vec3{1.0f, 0.3f, static_cast<float>(i)}), 1.2f);
        addBody(d, crystalColor);
    }
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::convex(cubeHull_);
        d.position = shapeZone_ + Vec3{3.0f, 0.4f + 0.8f * static_cast<float>(i), -2.5f};
        hullStackTop_ = addBody(d, kCrateColor);
    }
}

// Domino: rząd cienkich klocków z dwoma łukami (S). Popchnięcie pierwszego przewraca kolejne;
// nad prostymi odcinkami stoją kamienne łuki, żeby było widać, że klocki przechodzą pod nimi.
void PhysicsDemo::createDominoRun() {
    dominoBodies_.clear();
    dominoFirst_ = kInvalidBody;
    dominoFallen_ = 0;
    constexpr float kSpacing = 0.60f, kHalfH = 0.6f, kThick = 0.12f, kWidth = 0.4f;   // wysoki klocek, odstęp 0,60 j.
    constexpr float kPi = 3.14159265f;
    std::vector<Vec3> points;
    Vec3 p{32.0f, 0.0f, 10.0f};
    points.push_back(p);
    auto straight = [&](float dx, int count) {
        for (int i = 0; i < count; ++i) {
            p.x += dx * kSpacing;
            points.push_back(p);
        }
    };
    auto arc = [&](float radius, float a0, float a1, int steps) {
        const Vec3 c{p.x, 0.0f, p.z + radius};
        for (int k = 1; k <= steps; ++k) {
            const float a = a0 + (a1 - a0) * static_cast<float>(k) / static_cast<float>(steps);
            p = {c.x + radius * std::cos(a), 0.0f, c.z + radius * std::sin(a)};
            points.push_back(p);
        }
    };
    straight(1.0f, 5);                             // prosto +X, z = 10
    arc(2.5f, -kPi * 0.5f, kPi * 0.5f, 13);         // łuk w lewo (Z+), 13 kroków = odstęp jak na prostych
    straight(-1.0f, 5);                            // prosto -X, z = 15
    arc(2.5f, -kPi * 0.5f, -kPi * 1.5f, 13);        // łuk w prawo (Z+), kończy +X
    straight(1.0f, 5);                             // prosto +X, z = 20
    const Vec3 colors[3] = {kWoodColor, kCrateColor, kStoneColor};
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec3& a = points[i > 0 ? i - 1 : i];
        const Vec3& b = points[i + 1 < points.size() ? i + 1 : i];
        Vec3 tangent = b - a;
        tangent.y = 0.0f;
        tangent = lengthSq(tangent) > 1e-8f ? normalize(tangent) : Vec3{1.0f, 0.0f, 0.0f};
        BodyDesc d;
        d.shape = Shape::box({kThick, kHalfH, kWidth});
        // Lokalna oś X (cienka) wzdłuż kierunku marszu: klocek przewraca się na następny.
        const float yaw = std::atan2(-tangent.z, tangent.x);
        d.orientation = quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, yaw);
        d.position = {points[i].x, groundHeight(points[i].x, points[i].z) + kHalfH + 0.01f, points[i].z};
        d.mass = 0.55f;
        d.friction = 0.75f;
        d.restitution = 0.0f;
        d.linearDamping = 0.05f;
        d.angularDamping = 0.2f;
        // Kostki mogą zasypiać (domyślne canSleep): przewracająca się kostka budzi następną, gdy ich AABB się
        // stykają, a ona sama jest szybsza od 2x progu snu (detectContacts) - test sleepingDomino w physics_tests.
        const BodyId id = addBody(d, i == 0 ? kBallColor : colors[i % 3]);
        dominoBodies_.push_back(id);
        if (i == 0) dominoFirst_ = id;
    }
    // Kamienne łuki nad prostymi odcinkami (poprzecznie do biegu domina).
    auto arch = [&](const Vec3& center, float radius) {
        constexpr int kBlocks = 11;
        for (int k = 0; k < kBlocks; ++k) {
            const float theta = kPi * static_cast<float>(k) / static_cast<float>(kBlocks - 1);
            const Vec3 pos{center.x, center.y + radius * std::sin(theta), center.z + radius * std::cos(theta)};
            const Quaternion q = quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, kPi * 0.5f - theta);
            addStatic(Shape::box({0.36f, 0.22f, 0.34f}), pos, q, k == kBlocks / 2 ? kCrateColor : kStoneColor);
        }
    };
    arch({33.4f, 0.0f, 10.0f}, 1.9f);
    arch({33.2f, 0.0f, 20.0f}, 1.9f);
}

// Basen z wodą (wypór, opór, nurt) i wyzwalacz nad nim. Lekkie skrzynie i kłoda pływają, kamienna
// skrzynia tonie. Objętość wody to zwykły prostopadłościan (WaterVolume); powierzchnia to przezroczysty
// czworokąt, żeby było widać poziom, a wyzwalacz - półprzezroczysty prostopadłościan nad basenem.
void PhysicsDemo::createWaterZone() {
    // Głęboki basen 12 x 10 x 3 j. (dno na y = 0, woda do 2,7 - 0,3 od brzegu). Pływaki są daleko od dna.
    constexpr float kHalfX = 6.0f, kHalfZ = 5.0f, kDepth = 3.0f, kWall = 0.4f;
    constexpr float kWaterLevel = 2.8f;
    waterZone_ = {22.0f, 0.0f, 30.0f};
    waterLevel_ = waterZone_.y + kWaterLevel;
    waterTrigger_ = kInvalidBody;
    waterSinkBody_ = kInvalidBody;
    waterFloaterBody_ = kInvalidBody;
    waterSubmerged_ = 0;
    triggerInside_ = 0;
    triggerEntries_ = 0;
    const Vec3 c = waterZone_;
    // Niecka: dno (górna powierzchnia na y = 0) i cztery ściany wysokości 3 j.
    // Dno 0,1 nad terenem - inaczej jego górna ściana z-fightinguje z siatką terenu (zielone pasy).
    addStatic(Shape::box({kHalfX + 2.0f * kWall, 0.2f, kHalfZ + 2.0f * kWall}), {c.x, -0.1f, c.z}, {0, 0, 0, 1}, kStoneColor);
    addStatic(Shape::box({kWall, kDepth * 0.5f, kHalfZ + 2.0f * kWall}), {c.x - kHalfX - kWall, kDepth * 0.5f, c.z}, {0, 0, 0, 1}, kStoneColor);
    addStatic(Shape::box({kWall, kDepth * 0.5f, kHalfZ + 2.0f * kWall}), {c.x + kHalfX + kWall, kDepth * 0.5f, c.z}, {0, 0, 0, 1}, kStoneColor);
    addStatic(Shape::box({kHalfX + 2.0f * kWall, kDepth * 0.5f, kWall}), {c.x, kDepth * 0.5f, c.z - kHalfZ - kWall}, {0, 0, 0, 1}, kStoneColor);
    addStatic(Shape::box({kHalfX + 2.0f * kWall, kDepth * 0.5f, kWall}), {c.x, kDepth * 0.5f, c.z + kHalfZ + kWall}, {0, 0, 0, 1}, kStoneColor);

    WaterVolume water;
    water.level = waterLevel_;
    water.min = {c.x - kHalfX, c.y + 0.1f, c.z - kHalfZ};
    water.max = {c.x + kHalfX, waterLevel_, c.z + kHalfZ};
    water.density = 1.0f;
    water.linearDrag = 1.6f;
    water.angularDrag = 2.0f;
    physics_.addWater(water);

    // Powierzchnia wody: poziomy czworokąt (normalna w górę) w kolorze materiału z alfą.
    MeshData surface;
    const float x0 = c.x - kHalfX, x1 = c.x + kHalfX, z0 = c.z - kHalfZ, z1 = c.z + kHalfZ;
    surface.vertices = {
        {{{x0, waterLevel_, z0}}, {{0.0f, 1.0f, 0.0f}}, {{1, 1, 1}}, {{0, 0}}},
        {{{x1, waterLevel_, z0}}, {{0.0f, 1.0f, 0.0f}}, {{1, 1, 1}}, {{1, 0}}},
        {{{x1, waterLevel_, z1}}, {{0.0f, 1.0f, 0.0f}}, {{1, 1, 1}}, {{1, 1}}},
        {{{x0, waterLevel_, z1}}, {{0.0f, 1.0f, 0.0f}}, {{1, 1, 1}}, {{0, 1}}},
    };
    surface.indices = {0, 1, 2, 2, 3, 0};
    engine_.getMeshManager()->loadMesh("phys_water", surface);
    waterSurfaceEntity_ = scene_->createEntity("water");
    waterSurfaceEntity_->addComponent<MeshComponent>("phys_water")->materialHandle = waterMaterial_;

    // Lekkie ciała (gęstość < 1) pływają, kamienna skrzynia (gęstość ~3,9) tonie.
    waterBodies_.clear();
    for (int i = 0; i < 3; ++i) {
        BodyDesc d;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        d.position = {c.x - 2.0f + 2.0f * static_cast<float>(i), c.y + 4.4f, c.z};
        d.mass = 0.18f;   // objętość 0,512 -> gęstość 0,35
        d.friction = 0.5f;
        const BodyId id = addBody(d, i == 1 ? kWoodColor : kCrateColor);
        waterBodies_.push_back(id);
        if (i == 0) waterFloaterBody_ = id;
    }
    {
        BodyDesc d;
        d.shape = Shape::capsule(0.25f, 0.7f);
        d.position = {c.x, c.y + 4.2f, c.z + 2.0f};
        d.orientation = quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, 1.5708f);   // kłoda leży poziomo
        d.mass = 0.2f;
        waterBodies_.push_back(addBody(d, kWoodColor));
    }
    {
        BodyDesc d;
        d.shape = Shape::box({0.4f, 0.4f, 0.4f});
        d.position = {c.x, c.y + 4.0f, c.z - 2.0f};
        d.mass = 2.0f;    // gęstość ~3,9 - opada na dno
        waterSinkBody_ = addBody(d, kStoneColor);
        waterBodies_.push_back(waterSinkBody_);
    }

    // Wyzwalacz: strefa bez odpychania nad basenem. HUD liczy wejścia i ciała w środku.
    BodyDesc trigger;
    trigger.type = BodyType::Static;
    trigger.shape = Shape::box({2.5f, 2.0f, 2.5f});
    trigger.position = {c.x, c.y + 2.1f, c.z};
    trigger.isTrigger = true;
    waterTrigger_ = physics_.createBody(trigger);
    // Rama wyzwalacza z 12 cienkich belek - widać strefę, ale nie zabarwia całej wody na zielono.
    MeshBuilder frame;
    constexpr float ex = 2.5f, ey = 2.0f, ez = 2.5f, t = 0.05f;
    for (float sx : {-1.0f, 1.0f}) {
        for (float sz : {-1.0f, 1.0f}) frame.box({sx * ex, 0.0f, sz * ez}, {t, ey, t}, {1.0f, 1.0f, 1.0f});
    }
    for (float sy : {-1.0f, 1.0f}) {
        for (float sz : {-1.0f, 1.0f}) frame.box({0.0f, sy * ey, sz * ez}, {ex, t, t}, {1.0f, 1.0f, 1.0f});
        for (float sx : {-1.0f, 1.0f}) frame.box({sx * ex, sy * ey, 0.0f}, {t, t, ez}, {1.0f, 1.0f, 1.0f});
    }
    engine_.getMeshManager()->loadMesh("phys_trigger", frame.build());
    triggerZoneEntity_ = scene_->createEntity("trigger_zone");
    triggerZoneEntity_->transform().position = trigger.position;
    triggerZoneEntity_->addComponent<MeshComponent>("phys_trigger")->materialHandle = triggerMaterial_;
}

// Liczniki stref do HUD: ciała w wyzwalaczu, wejścia do niego, ciała w wodzie.
void PhysicsDemo::updateZoneStats() {
    if (physics_.valid(waterTrigger_)) {
        triggerInside_ = static_cast<int>(physics_.triggerOverlaps(waterTrigger_).size());
        for (const TriggerEvent& e : physics_.triggerEvents()) {
            if (e.trigger == waterTrigger_ && e.entered) ++triggerEntries_;
        }
    }
    waterSubmerged_ = 0;
    for (BodyId id : waterBodies_) {
        if (physics_.valid(id) && physics_.submergedFraction(id) > 0.02f) ++waterSubmerged_;
    }
    dominoFallen_ = 0;
    for (BodyId id : dominoBodies_) {
        if (!physics_.valid(id)) continue;
        const RigidBody& b = physics_.body(id);
        if (rotateVector(b.orientation, {0.0f, 1.0f, 0.0f}).y < 0.7f) ++dominoFallen_;
    }
    for (const JointBreakEvent& e : physics_.jointBreakEvents()) {
        if (breakJoint_ != kInvalidJoint && e.joint == breakJoint_) {
            ++brokenJoints_;
            breakJoint_ = kInvalidJoint;
            if (breakRopeEntity_) breakRopeEntity_->setActive(false);
        }
    }
}

// Modele za ciałami: pozycja i obrót każdej encji z jej ciała (usunięte ciało - model ukryty).
void PhysicsDemo::syncEntities() {
    syncCloths();
    for (const BodyView& v : views_) {
        if (!physics_.valid(v.id)) {
            v.entity->setActive(false);
            continue;
        }
        const RigidBody& b = physics_.body(v.id);
        v.entity->setActive(!hideModels_ && v.id != characterBody_);
        v.entity->transform().position = b.position;
        v.entity->transform().rotation = quaternionToEuler(b.orientation);
    }
    // Linki kołysek: cienki walec od zaczepu na belce do górnego punktu kuli.
    auto syncRope = [&](Entity* rope, const Vec3& anchor, BodyId ballId) {
        if (!physics_.valid(ballId)) {
            rope->setActive(false);
            return;
        }
        const RigidBody& ball = physics_.body(ballId);
        const Vec3 top = ball.position + rotateVector(ball.orientation, {0.0f, 0.5f, 0.0f});   // r = 0,5
        Vec3 dir = top - anchor;
        const float len = length(dir);
        if (len < 1e-4f) {
            rope->setActive(false);
            return;
        }
        dir = dir * (1.0f / len);
        const Vec3 up{0.0f, 1.0f, 0.0f};
        const float c = std::clamp(dot(up, dir), -1.0f, 1.0f);
        const Vec3 axis = cross(up, dir);
        const Quaternion q = lengthSq(axis) < 1e-10f
                                 ? (c > 0.0f ? Quaternion{0, 0, 0, 1} : quaternionFromAxisAngle({1.0f, 0.0f, 0.0f}, 3.14159265f))
                                 : quaternionFromAxisAngle(normalize(axis), std::acos(c));
        rope->setActive(!hideModels_);
        rope->transform().position = anchor;
        rope->transform().rotation = quaternionToEuler(q);
        rope->transform().scale = {1.0f, std::max(0.02f, len), 1.0f};
    };
    for (size_t i = 0; i < cradleRopeEntities_.size() && i < cradleBalls_.size(); ++i) {
        syncRope(cradleRopeEntities_[i], cradleAnchors_[i], cradleBalls_[i]);
    }
    for (size_t i = 0; i < cradle2RopeA_.size() && i < cradle2Balls_.size(); ++i) {
        syncRope(cradle2RopeA_[i], cradle2AnchorA_[i], cradle2Balls_[i]);
        syncRope(cradle2RopeB_[i], cradle2AnchorB_[i], cradle2Balls_[i]);
    }
    updateExperimentVisuals();
    syncVehicle();
}

} // namespace physdemo
