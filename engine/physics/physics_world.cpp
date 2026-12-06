// Świat fizyki: ciała, faza szeroka, solver impulsowy z tarciem, całkowanie, usypianie, zapytania.
#include "physics/physics_world.h"

#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/triangle_mesh.h"
#include "profiling/profiler.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace engine3d::physics {

namespace {
constexpr float kBounceThreshold = 1.0f;   // poniżej tej prędkości zderzenia nie ma odbicia (stabilny spoczynek)
constexpr float kAabbMargin = 0.05f;

Quaternion conjugateQ(const Quaternion& q) { return {-q.x, -q.y, -q.z, q.w}; }

// Zapas grubego AABB w drzewie: część rozmiaru ciała (ciało musi wyjść poza zapas, żeby trzeba było
// przebudować liść). Statyczne - bez zapasu (nie ruszają się).
float fatMargin(const RigidBody& b) { return 0.05f + 0.25f * shapeThickness(b.shape); }
// Czy ciało się rusza: dynamiczne - gdy nie śpi, kinematyczne - gdy ma niezerową prędkość (gra je przesuwa).
bool isMoving(const RigidBody& b) {
    if (b.isDynamic()) return !b.sleeping;
    return b.type == BodyType::Kinematic && (lengthSq(b.linearVelocity) > 1e-6f || lengthSq(b.angularVelocity) > 1e-6f);
}

// Klucz pary kontaktu: (a, b) jako jedna liczba - porządek list kontaktów (b = kTerrainBody daje największy klucz dla a).
template <class Contact>   // PhysicsWorld::SolverContact (typ prywatny - wywnioskowany z argumentu)
uint64_t contactKey(const Contact& c) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(c.a)) << 32) | static_cast<uint32_t>(c.b);
}

uint64_t pairKeyOf(BodyId a, BodyId b) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32) | static_cast<uint32_t>(b);
}

// Dwa wektory prostopadłe do n (kierunki tarcia).
void tangentBasis(const Vec3& n, Vec3& t1, Vec3& t2) {
    t1 = std::abs(n.x) > 0.57f ? Vec3{n.y, -n.x, 0.0f} : Vec3{0.0f, n.z, -n.y};
    t1 = normalize(t1);
    t2 = cross(n, t1);
}
} // namespace

// =====================================================================================
// Ciała
// =====================================================================================

// Masa i bezwładność z kształtu (jednorodna gęstość). Statyczne i kinematyczne - nieskończona masa (inv = 0).
void PhysicsWorld::computeMassProperties(RigidBody& b, float mass) const {
    b.invMass = 0.0f;
    b.invInertiaLocal = {};
    b.invInertiaWorld = {};
    if (b.type != BodyType::Dynamic || mass <= 0.0f) return;
    b.invMass = 1.0f / mass;
    if (b.lockRotation) return;   // postać: obrót tylko z kodu gry
    const Vec3 I = convexInertiaPerMass(b.shape) * mass;   // compound_shape.cpp - wzory dla każdego kształtu
    b.invInertiaLocal = {I.x > 0.0f ? 1.0f / I.x : 0.0f, I.y > 0.0f ? 1.0f / I.y : 0.0f, I.z > 0.0f ? 1.0f / I.z : 0.0f};
    refreshInertia(b);
}

BodyId PhysicsWorld::createBody(const BodyDesc& d) {
    RigidBody b;
    b.alive = true;
    // Siatka trójkątów nie ma wnętrza ani masy - może być tylko nieruchoma albo kinematyczna.
    b.type = d.shape.type == ShapeType::Mesh && d.type == BodyType::Dynamic ? BodyType::Static : d.type;
    b.shape = d.shape;
    b.position = d.position;
    b.orientation = normalize(d.orientation);
    b.linearVelocity = d.linearVelocity;
    b.friction = d.friction;
    b.restitution = d.restitution;
    b.linearDamping = d.linearDamping;
    b.angularDamping = d.angularDamping;
    b.gravityScale = d.gravityScale;
    b.lockRotation = d.lockRotation;
    b.canSleep = d.canSleep;
    b.layer = d.layer;
    b.collidesWith = d.collidesWith;
    b.userId = d.userId;
    b.collisionGroup = d.collisionGroup;
    b.isTrigger = d.isTrigger;
    computeMassProperties(b, d.mass);
    BodyId id;
    if (!freeSlots_.empty()) {
        id = freeSlots_.back();
        freeSlots_.pop_back();
        bodies_[id] = b;
    } else {
        id = static_cast<BodyId>(bodies_.size());
        bodies_.push_back(b);
    }
    Vec3 lo, hi;
    bodyAabb(bodies_[id], lo, hi);
    bodies_[id].proxy = tree_.insert(lo, hi, id, bodies_[id].type == BodyType::Static ? 0.0f : fatMargin(bodies_[id]));
    markProxyMoved(id);   // nowe pary fazy szerokiej (updateBroadPairs)
    return id;
}

// Usuwa ciało: najpierw jego przeguby, potem liść w drzewie AABB; slot trafia na listę wolnych (nowe ciało może
// dostać ten sam numer - gra musi zapomnieć stary).
void PhysicsWorld::destroyBody(BodyId id) {
    if (!valid(id)) return;
    for (size_t j = 0; j < joints_.size(); ++j) {
        if (joints_[j].alive && (joints_[j].a == id || joints_[j].b == id)) destroyJoint(static_cast<JointId>(j));
    }
    tree_.remove(bodies_[id].proxy);
    bodies_[id].proxy = -1;
    bodies_[id].alive = false;
    freeSlots_.push_back(id);
}

// Liczba żywych ciał (sloty usuniętych nie liczą się).
int PhysicsWorld::bodyCount() const {
    int n = 0;
    for (const auto& b : bodies_) n += b.alive ? 1 : 0;
    return n;
}

// Budzi uśpione ciało (zeruje licznik czasu bezruchu).
void PhysicsWorld::wake(BodyId id) {
    if (!valid(id)) return;
    bodies_[id].sleeping = false;
    bodies_[id].sleepTimer = 0.0f;
}

void PhysicsWorld::applyImpulse(BodyId id, const Vec3& impulse) {
    if (!valid(id) || !bodies_[id].isDynamic()) return;
    wake(id);
    bodies_[id].linearVelocity += impulse * bodies_[id].invMass;
}

void PhysicsWorld::applyImpulseAt(BodyId id, const Vec3& impulse, const Vec3& point) {
    if (!valid(id) || !bodies_[id].isDynamic()) return;
    RigidBody& b = bodies_[id];
    wake(id);
    b.linearVelocity += impulse * b.invMass;
    b.angularVelocity += applyInvInertia(b, cross(point - b.position, impulse));
}

void PhysicsWorld::applyForce(BodyId id, const Vec3& force) {
    if (!valid(id) || !bodies_[id].isDynamic()) return;
    wake(id);
    bodies_[id].force += force;
}

// Opór powietrza: siła przeciwna do prędkości względem powietrza, rośnie z kwadratem prędkości. Ograniczenie: przez
// jeden krok siła może najwyżej zatrzymać ciało względem powietrza (bez niego lekkie ciało odbijałoby się "do tyłu").
void PhysicsWorld::applyDragAt(BodyId id, float density, float dragArea, const Vec3& point, const Vec3& airVelocity) {
    if (!valid(id) || !bodies_[id].isDynamic() || density <= 0.0f || dragArea <= 0.0f) return;
    const RigidBody& b = bodies_[id];
    const Vec3 v = velocityAt(id, point - b.position) - airVelocity;
    const float speed = length(v);
    if (speed < 1e-4f) return;
    const float maxForce = speed / (b.invMass * kFixedStep);
    const float f = std::min(0.5f * density * speed * speed * dragArea, maxForce);
    applyForceAt(id, v * (-f / speed), point);
}

void PhysicsWorld::applyDrag(BodyId id, float density, float dragArea, const Vec3& airVelocity) {
    if (!valid(id)) return;
    const RigidBody& b = bodies_[id];
    if (!b.isDynamic() || density <= 0.0f || dragArea <= 0.0f) return;
    const Vec3 v = b.linearVelocity - airVelocity;
    const float speed = length(v);
    if (speed < 1e-4f) return;
    const float f = std::min(0.5f * density * speed * speed * dragArea, speed / (b.invMass * kFixedStep));
    applyForce(id, v * (-f / speed));
}

// Przesunięcie początku układu: te same względne położenia, mniejsze liczby. Śpiące ciała zostają uśpione (nie budzimy
// całego świata), drzewo AABB dostaje nowe pudełka, ciepły start nadal pasuje (punkty są w układach ciał; tylko punkty
// kontaktu z terenem są w świecie - też przesuwamy).
void PhysicsWorld::shiftOrigin(Vec3 offset, Vec3 velocityOffset) {
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive) continue;
        b.position -= offset;
        if (b.type != BodyType::Static) b.linearVelocity -= velocityOffset;
        updateProxy(static_cast<BodyId>(i));
    }
    for (Vec3& p : prevPositions_) p -= offset;
    for (SolverContact& c : previousContacts_) {
        if (c.b >= 0) continue;
        for (int k = 0; k < c.pointCount; ++k) c.points[k].localB -= offset;
    }
    for (WaterVolume& w : waters_) {
        w.level -= offset.y;
        w.min -= offset;
        w.max -= offset;
    }
}

void PhysicsWorld::applyForceAt(BodyId id, const Vec3& force, const Vec3& point) {
    if (!valid(id) || !bodies_[id].isDynamic()) return;
    RigidBody& b = bodies_[id];
    b.force += force;
    b.torque += cross(point - b.position, force);   // moment = ramię x siła
}

void PhysicsWorld::applyTorque(BodyId id, const Vec3& torque) {
    if (!valid(id) || !bodies_[id].isDynamic()) return;
    wake(id);
    bodies_[id].torque += torque;
}

// Ustawia prędkość liniową (niezerowa budzi ciało).
void PhysicsWorld::setVelocity(BodyId id, const Vec3& velocity) {
    if (!valid(id)) return;
    if (lengthSq(velocity) > 1e-6f) wake(id);
    bodies_[id].linearVelocity = velocity;
}

// Przestawia ciało (teleport): nowa pozycja i obrót, tensor bezwładności w świecie i liść drzewa AABB od nowa.
void PhysicsWorld::setTransform(BodyId id, const Vec3& position, const Quaternion& orientation) {
    if (!valid(id)) return;
    wake(id);
    bodies_[id].position = position;
    bodies_[id].orientation = normalize(orientation);
    refreshInertia(bodies_[id]);
    updateProxy(id);
}

void PhysicsWorld::setRotationLocked(BodyId id, bool locked) {
    if (!valid(id)) return;
    RigidBody& b = bodies_[id];
    if (b.lockRotation == locked) return;
    b.lockRotation = locked;
    computeMassProperties(b, b.invMass > 0.0f ? 1.0f / b.invMass : 0.0f);
    if (locked) b.angularVelocity = {};
    wake(id);
}

void PhysicsWorld::setBodyType(BodyId id, BodyType type, float mass) {
    if (!valid(id)) return;
    RigidBody& b = bodies_[id];
    b.type = type;
    markProxyMoved(id);   // ciało przestało być statyczne: potrzebuje par z innymi statycznymi
    computeMassProperties(b, mass);
    if (type == BodyType::Static) {
        b.linearVelocity = {};
        b.angularVelocity = {};
    }
    wake(id);
}

void PhysicsWorld::setCollisionFilter(BodyId id, uint32_t layer, uint32_t collidesWith) {
    if (!valid(id)) return;
    bodies_[id].layer = layer;
    bodies_[id].collidesWith = collidesWith;
    wake(id);
}

// Odwrotny tensor bezwładności w świecie razy v: obrót do układu ciała, przemnożenie przez główne momenty,
// obrót z powrotem (I_świat^-1 = R * I_lokalne^-1 * R^T).
// Tensor bezwładności w świecie: I^-1_świat = R * I^-1_lokalny * R^T. Liczony raz po zmianie orientacji - każde
// "I^-1 razy wektor" (w przygotowaniu kontaktów i w każdej iteracji solvera) to wtedy 9 mnożeń zamiast dwóch obrotów.
void PhysicsWorld::refreshInertia(RigidBody& b) {
    if (b.invMass == 0.0f || b.lockRotation) {
        b.invInertiaWorld = {};
        return;
    }
    b.invInertiaWorld = Matrix3::rotatedDiagonal(Matrix3::fromQuaternion(b.orientation), b.invInertiaLocal);
}

// Prędkość punktu ciała odległego o r od środka masy: v + omega x r (ruch postępowy + obrót).
Vec3 PhysicsWorld::velocityAt(BodyId id, const Vec3& r) const {
    if (id < 0) return {};
    const RigidBody& b = bodies_[id];
    return b.linearVelocity + cross(b.angularVelocity, r);
}

// Ciała połączone przegubem nie zderzają się ze sobą (drzwi i futryna, kabina windy i szyb, sąsiednie deski
// mostu) - inaczej kontakt i przegub walczyłyby ze sobą. Lista par posortowana: wyszukiwanie binarne.
static uint64_t pairKey(BodyId a, BodyId b) {
    const auto lo = static_cast<uint32_t>(std::min(a, b)), hi = static_cast<uint32_t>(std::max(a, b));
    return (static_cast<uint64_t>(lo) << 32) | hi;
}

bool PhysicsWorld::jointed(BodyId a, BodyId b) const {
    return !jointedPairs_.empty() && std::binary_search(jointedPairs_.begin(), jointedPairs_.end(), pairKey(a, b));
}

// Posortowana lista par ciał połączonych przegubem (szybkie wyszukiwanie binarne w canCollide).
void PhysicsWorld::rebuildJointedPairs() {
    jointedPairs_.clear();
    for (const Joint& j : joints_) {
        if (j.alive) jointedPairs_.push_back(pairKey(j.a, j.b));
    }
    std::sort(jointedPairs_.begin(), jointedPairs_.end());
}

// Filtr kolizji: ta sama niezerowa grupa - nie; inaczej warstwa każdego ciała musi być na liście "zderza się z" drugiego.
bool PhysicsWorld::canCollide(const RigidBody& a, const RigidBody& b) const {
    if (a.collisionGroup != 0 && a.collisionGroup == b.collisionGroup) return false;
    return (a.collidesWith & b.layer) != 0u && (b.collidesWith & a.layer) != 0u;
}

// Liść ciała w drzewie AABB po zmianie pozycji (przebudowa tylko, gdy ciało wyszło poza gruby AABB).
void PhysicsWorld::updateProxy(BodyId id) {
    RigidBody& b = bodies_[id];
    if (b.proxy < 0) return;
    Vec3 lo, hi;
    bodyAabb(b, lo, hi);
    if (tree_.move(b.proxy, lo, hi, b.type == BodyType::Static ? 0.0f : fatMargin(b), b.linearVelocity * kFixedStep)) {
        markProxyMoved(id);
    }
}

// Prostopadłościan otaczający w osiach świata (AABB) - do fazy szerokiej.
void PhysicsWorld::bodyAabb(const RigidBody& b, Vec3& lo, Vec3& hi) const {
    shapeAabb(instance(b), lo, hi);
    const Vec3 margin{kAabbMargin, kAabbMargin, kAabbMargin};
    lo -= margin;
    hi += margin;
}

// =====================================================================================
// Krok symulacji
// =====================================================================================

void PhysicsWorld::step(float dt) {
    PROFILE_SCOPE("fizyka.krok");
    events_.clear();
    triggerEvents_.clear();
    jointBreakEvents_.clear();
    accumulator_ += std::max(0.0f, dt);
    int steps = 0;
    while (accumulator_ >= kFixedStep && steps < 8) {
        const int parts = std::max(1, substeps);
        for (int k = 0; k < parts; ++k) substep(kFixedStep / static_cast<float>(parts));
        {
            PROFILE_SCOPE("fizyka.wyzwalacze");
            updateTriggerEvents();
        }
        {
            PROFILE_SCOPE("fizyka.sen");
            updateSleep(kFixedStep);
        }
        accumulator_ -= kFixedStep;
        ++steps;
    }
    if (steps == 8) accumulator_ = 0.0f;   // komputer nie nadąża - zwalniamy symulację zamiast "spirali śmierci"
    for (auto& b : bodies_) {
        b.force = {};
        b.torque = {};
    }
    {
        PROFILE_SCOPE("fizyka.proxy");
        // Drzewo po ruchu - zapytania gry między krokami (raycast, overlapSphere) widzą aktualne położenia.
        for (size_t i = 0; i < bodies_.size(); ++i) {
            if (bodies_[i].alive && bodies_[i].type != BodyType::Static) updateProxy(static_cast<BodyId>(i));
        }
    }
}

// Jeden podkrok symulacji (h = krok / substeps), w kolejności: prędkości z sił i grawitacji -> wypór wody -> wykrycie
// kontaktów -> przygotowanie kontaktów i przegubów (masy efektywne, ciepły start) -> iteracje solvera (przeguby, potem
// kontakty - impulsy zmieniają prędkości) -> split impulse (wypchnięcie z przenikania bez dodawania energii) ->
// zerwane przeguby -> CCD szybkich ciał -> pozycje z prędkości -> korekta położenia przegubów -> pamięć kontaktów.
void PhysicsWorld::substep(float h) {
    // Gra może zmienić orientację wprost (body(id).orientation) - tensor w świecie odświeżamy więc też na początku podkroku.
    for (auto& b : bodies_) {
        if (b.alive && b.isDynamic() && !b.sleeping) refreshInertia(b);
    }
    {
        PROFILE_SCOPE("fizyka.całkowanie.prędkości");
        integrateVelocities(h);
    }
    if (!waters_.empty()) {
        PROFILE_SCOPE("fizyka.wypor");
        applyBuoyancy(h);
    }
    {
        PROFILE_SCOPE("fizyka.detekcja");
        detectContacts();
    }
    {
        PROFILE_SCOPE("fizyka.wybudzanie");
        wakeTouchedIslands();
    }
    {
        PROFILE_SCOPE("fizyka.kontakty.przygotowanie");
        prepareContacts(h);
    }
    {
        PROFILE_SCOPE("fizyka.przeguby.przygotowanie");
        prepareJoints(h);
    }
    // Równoleglimy tylko solver kontaktów, gdy jest ich dość dużo. Przeguby i split impulse są tanie i przy
    // małych wyspach narzut zadań byłby większy niż zysk.
    const bool parallelContacts = taskSystem_ != nullptr && contacts_.size() >= 64 && bodies_.size() >= 64;
    // Solver SIMD (contact_solver_wide.cpp): kolorowanie + paczki po 4 kontakty, także na jednym wątku.
    const bool wide = simdSolver && contacts_.size() >= 64;
    bool colored = false;
    if (parallelContacts || wide) {
        PROFILE_SCOPE("fizyka.wyspy");
        if (parallelContacts) buildSolverIslands();
        colored = wide || useColoring();
        if (colored) buildContactColors();
        if (wide) buildWideBatches();
    }
    if (!colored) contactColors_.clear();
    for (int i = 0; i < solverIterations; ++i) {
        {
            PROFILE_SCOPE("fizyka.solver.przeguby");
            solveJoints();
        }
        {
            PROFILE_SCOPE("fizyka.solver.kontakty");
            if (wide) {
                solveWide(i);
            } else if (colored) {
                solveColored([&](SolverContact& c) { solveContact(c, i); });
            } else if (parallelContacts) {
                runParallel(static_cast<int>(islandList_.size()), 4, [&](int begin, int end) {
                    for (int k = begin; k < end; ++k) {
                        const int root = islandList_[k];
                        for (int idx : islandContacts_[root]) solveContact(contacts_[idx], i);
                    }
                });
            } else {
                solveVelocities(i);
            }
        }
    }
    if (wide) storeWideImpulses();   // split impulse i ciepły start następnego kroku czytają impulsy z contacts_
    {
        PROFILE_SCOPE("fizyka.split");
        // Split impulse zostaje na jednym wątku także przy kolorowaniu: jest tani (tylko normalne, bez tarcia) i narzut
        // zadań na każdy kolor był większy niż zysk (ściana 600 skrzyń: 0,16 ms jednowątkowo, 0,47 ms po kolorach).
        solvePseudoVelocities();
    }
    {
        PROFILE_SCOPE("fizyka.zerwane.przeguby");
        updateJointBreaks(h);
    }
    if (continuousCollision) {
        PROFILE_SCOPE("fizyka.ccd");
        prevPositions_.resize(bodies_.size());
        for (size_t i = 0; i < bodies_.size(); ++i) prevPositions_[i] = bodies_[i].position;
    }
    {
        PROFILE_SCOPE("fizyka.całkowanie.pozycje");
        integratePositions(h);
    }
    if (continuousCollision) {
        PROFILE_SCOPE("fizyka.ccd");
        continuousCollisionPass(h);
    }
    {
        PROFILE_SCOPE("fizyka.korekta.przeguby");
        correctJoints();
    }
    {
        PROFILE_SCOPE("fizyka.pamięć.kontaktów");
        rememberContacts();
    }
}

// Całkowanie prędkości (pół-jawny Euler): v += (g + F/m) * h, omega += I^-1 * moment * h, potem tłumienie.
// Pozycje liczymy dopiero po solverze - z poprawionych prędkości (dlatego symulacja jest stabilna).
void PhysicsWorld::integrateVelocities(float h) {
    for (auto& b : bodies_) {
        if (!b.alive || !b.isDynamic() || b.sleeping) continue;
        b.linearVelocity += (gravityAt(b.position) * b.gravityScale + b.force * b.invMass) * h;
        b.angularVelocity += applyInvInertia(b, b.torque) * h;
        // Tłumienie niezależne od długości kroku: v *= 1 / (1 + c * h).
        b.linearVelocity = b.linearVelocity * (1.0f / (1.0f + b.linearDamping * h));
        b.angularVelocity = b.lockRotation ? Vec3{} : b.angularVelocity * (1.0f / (1.0f + b.angularDamping * h));
        const float w2 = lengthSq(b.angularVelocity);
        if (w2 > maxAngularSpeed * maxAngularSpeed) b.angularVelocity = b.angularVelocity * (maxAngularSpeed / std::sqrt(w2));
    }
}

// Faza szeroka: trwała lista par (broadPairs_) - pary ciał, których GRUBE AABB w drzewie się przecinają.
// Gruby AABB zmienia się tylko, gdy ciało wyjdzie poza swój zapas (tree_.move zwraca true) - w stosie
// 1500 ciał to kilkanaście ciał na klatkę. Tylko one pytają drzewo o sąsiadów (nowe pary); pary ciał, które
// się nie przebudowały, nie mogą się pojawić ani zniknąć. Pary, które przestały się przecinać albo mają
// martwe ciało, wypadają przy przeglądzie listy. Zamiast tysięcy zapytań drzewa w każdym podkroku -
// kilkanaście zapytań i jedno przejście po posortowanej tablicy (to samo robi Box2D: "move buffer" + pary).
// Pary dwóch ciał statycznych pomijamy (nic się między nimi nie dzieje); setBodyType zgłasza ciało ponownie.
// Każde ciało najwyżej raz na liście (flaga) - świat używany tylko do zapytań (bez step, np. Crowd) i tak nie
// zbiera więcej niż liczba ciał.
void PhysicsWorld::markProxyMoved(BodyId id) {
    if (movedFlag_.size() <= static_cast<size_t>(id)) movedFlag_.resize(bodies_.size(), 0);
    if (movedFlag_[id]) return;
    movedFlag_[id] = 1;
    movedProxies_.push_back(id);
}

// Faza szeroka: tylko ciała, których liść w drzewie przebudowano (wyszły poza gruby AABB), pytają drzewo o nowe pary;
// pozostałe pary trwają z poprzednich kroków (lista broadPairs_ zostaje posortowana).
void PhysicsWorld::updateBroadPairs() {
    if (movedProxies_.empty()) return;
    for (BodyId m : movedProxies_) movedFlag_[m] = 0;
    // Szeroka kopia drzewa: przebudowa kosztuje ok. 20 ns na liść, a każde zapytanie oszczędza ok. 250 ns i więcej -
    // opłaca się, gdy pytających ciał jest co najmniej 1/16 wszystkich (świat po wstawieniu ciał, duży ruch). Przy
    // kilku przebudowanych ciałach zostaje drzewo binarne. Kopia przydaje się też promieniom gry między krokami.
    if (static_cast<int>(movedProxies_.size()) * 16 >= tree_.leafCount()) tree_.prepareQueries();
    // Zapytania drzewa (tylko odczyt) równolegle, po kMovedChunk ciał; każda paczka ma własną listę.
    const int movedCount = static_cast<int>(movedProxies_.size());
    const int chunks = (movedCount + kMovedChunk - 1) / kMovedChunk;
    if (static_cast<int>(movedPairBuckets_.size()) < chunks) movedPairBuckets_.resize(chunks);
    const auto queryMoved = [&](int chunkBegin, int chunkEnd) {
        for (int c = chunkBegin; c < chunkEnd; ++c) {
            std::vector<uint64_t>& out = movedPairBuckets_[c];
            out.clear();
            const int last = std::min(movedCount, (c + 1) * kMovedChunk);
            for (int k = c * kMovedChunk; k < last; ++k) {
                const BodyId m = movedProxies_[k];
                if (!valid(m) || bodies_[m].proxy < 0) continue;
                const bool mStatic = bodies_[m].type == BodyType::Static;
                const int proxy = bodies_[m].proxy;
                tree_.query(tree_.fatLo(proxy), tree_.fatHi(proxy), [&](int o) {
                    if (o != m && !(mStatic && bodies_[o].type == BodyType::Static)) out.push_back(pairKey(m, o));
                    return true;
                });
            }
        }
    };
    if (taskSystem_ != nullptr && chunks > 1) runParallel(chunks, 1, queryMoved);
    else queryMoved(0, chunks);
    movedProxies_.clear();
    newPairs_.clear();
    for (int c = 0; c < chunks; ++c) newPairs_.insert(newPairs_.end(), movedPairBuckets_[c].begin(), movedPairBuckets_[c].end());
    std::sort(newPairs_.begin(), newPairs_.end());
    // Para znaleziona przez oba ciała (oba się przebudowały) - jedna kopia; set_union wymaga list bez powtórzeń.
    newPairs_.erase(std::unique(newPairs_.begin(), newPairs_.end()), newPairs_.end());
    mergedPairs_.clear();
    std::set_union(broadPairs_.begin(), broadPairs_.end(), newPairs_.begin(), newPairs_.end(), std::back_inserter(mergedPairs_));
    broadPairs_.swap(mergedPairs_);
}

// Faza szeroka i wąska. Szeroka: updateBroadPairs + przegląd par - para idzie dalej, gdy choć jedno ciało jest
// "aktywne" (ruchome albo wyzwalacz) i przecinają się dokładne AABB. Para dwóch śpiących/statycznych nic nie
// zmienia. Wąska: collideMulti / collideTerrainMulti - równolegle, w paczkach po kPairChunk par; każda paczka
// zbiera wyniki do własnego worka, a scalamy je po kolei. Kolejność kontaktów (= wynik solvera) zależy więc
// tylko od listy par, nie od liczby wątków.
void PhysicsWorld::detectContacts() {
    contacts_.clear();
    const size_t n = bodies_.size();
    aabbLo_.resize(n);
    aabbHi_.resize(n);
    newTriggerPairs_.clear();
    for (size_t i = 0; i < n; ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive) continue;
        if (!b.sleeping) b.onGround = false;   // śpiące ciało leży tam, gdzie leżało - podłoże zostaje
        bodyAabb(b, aabbLo_[i], aabbHi_[i]);
        if (b.type != BodyType::Static && !b.sleeping &&
            tree_.move(b.proxy, aabbLo_[i], aabbHi_[i], fatMargin(b), b.linearVelocity * kFixedStep)) {
            markProxyMoved(static_cast<BodyId>(i));
        }
    }
    updateBroadPairs();
    const auto active = [&](const RigidBody& b) { return b.isTrigger || isMoving(b); };

    // Przegląd par (równolegle, po kReviewChunk par): usuwa nieaktualne, wybiera te do fazy wąskiej. Paczka
    // zapisuje zachowane pary i pracę do własnego worka; scalanie po kolei zachowuje porządek listy.
    const int broadCount = static_cast<int>(broadPairs_.size());
    const int reviewChunks = (broadCount + kReviewChunk - 1) / kReviewChunk;
    if (static_cast<int>(reviewBuckets_.size()) < reviewChunks) reviewBuckets_.resize(reviewChunks);
    const auto review = [&](int chunkBegin, int chunkEnd) {
        for (int c = chunkBegin; c < chunkEnd; ++c) {
            ReviewBucket& out = reviewBuckets_[c];
            out.kept.clear();
            out.work.clear();
            const int last = std::min(broadCount, (c + 1) * kReviewChunk);
            for (int k = c * kReviewChunk; k < last; ++k) {
                const uint64_t key = broadPairs_[k];
                const BodyId ia = static_cast<BodyId>(key >> 32), ib = static_cast<BodyId>(key & 0xffffffffu);
                const RigidBody& A = bodies_[ia];
                const RigidBody& B = bodies_[ib];
                if (!A.alive || !B.alive || A.proxy < 0 || B.proxy < 0) continue;
                if (!AabbTree::overlap(tree_.fatLo(A.proxy), tree_.fatHi(A.proxy), tree_.fatLo(B.proxy), tree_.fatHi(B.proxy))) continue;
                out.kept.push_back(key);
                if (!active(A) && !active(B)) continue;
                if (!AabbTree::overlap(aabbLo_[ia], aabbHi_[ia], aabbLo_[ib], aabbHi_[ib])) continue;
                out.work.push_back({ia, ib});
            }
        }
    };
    if (taskSystem_ != nullptr && reviewChunks > 1) runParallel(reviewChunks, 1, review);
    else review(0, reviewChunks);
    pairWork_.clear();
    size_t keep = 0;
    for (int c = 0; c < reviewChunks; ++c) {
        // Zachowane pary paczki c pochodzą z jej zakresu, który jest już przeczytany - można nadpisywać w miejscu.
        for (const uint64_t key : reviewBuckets_[c].kept) broadPairs_[keep++] = key;
        pairWork_.insert(pairWork_.end(), reviewBuckets_[c].work.begin(), reviewBuckets_[c].work.end());
    }
    broadPairs_.resize(keep);

    const int pairCount = static_cast<int>(pairWork_.size());
    const int chunks = (pairCount + kPairChunk - 1) / kPairChunk;
    if (static_cast<int>(pairBuckets_.size()) < chunks) pairBuckets_.resize(chunks);
    const size_t prevCount = previousContacts_.size();
    const auto narrowPhase = [&](int chunkBegin, int chunkEnd) {
        for (int c = chunkBegin; c < chunkEnd; ++c) {
            DetectBucket& bucket = pairBuckets_[c];
            bucket.manifolds.clear();
            bucket.caches.clear();
            bucket.wake.clear();
            bucket.triggers.clear();
            bucket.reused = 0;
            const int last = std::min(pairCount, (c + 1) * kPairChunk);
            // Kontakty par z poprzedniego podkroku (pamięć kolizji): pary paczki i previousContacts_ są posortowane
            // kluczem pary - początek wyszukiwaniem binarnym, dalej kursor idzie tylko naprzód.
            size_t prev = prevCount;
            if (contactCaching && c * kPairChunk < last) {
                const uint64_t firstKey = pairKeyOf(pairWork_[c * kPairChunk].first, pairWork_[c * kPairChunk].second);
                prev = static_cast<size_t>(std::lower_bound(previousContacts_.begin(), previousContacts_.end(), firstKey,
                                                            [](const SolverContact& pc, uint64_t key) { return contactKey(pc) < key; }) -
                                           previousContacts_.begin());
            }
            for (int k = c * kPairChunk; k < last; ++k) {
                const BodyId ia = pairWork_[k].first, ib = pairWork_[k].second;
                const RigidBody& A = bodies_[ia];
                const RigidBody& B = bodies_[ib];
                if (A.isTrigger || B.isTrigger) {
                    if (A.isTrigger && B.isTrigger) continue;
                    const BodyId trig = A.isTrigger ? ia : ib, other = A.isTrigger ? ib : ia;
                    Manifold m;
                    if (bodies_[other].type == BodyType::Static || !canCollide(A, B)) continue;
                    if (collideShapes(instance(bodies_[trig]), instance(bodies_[other]), m)) bucket.triggers.push_back({trig, other});
                    continue;
                }
                if (!A.isDynamic() && !B.isDynamic()) continue;
                if (!canCollide(A, B) || jointed(ia, ib)) continue;
                const float wakeSpeed2 = sleepLinearSpeed * sleepLinearSpeed * 4.0f;
                if (A.sleeping && (lengthSq(B.linearVelocity) > wakeSpeed2 || B.type == BodyType::Kinematic)) bucket.wake.push_back(ia);
                if (B.sleeping && (lengthSq(A.linearVelocity) > wakeSpeed2 || A.type == BodyType::Kinematic)) bucket.wake.push_back(ib);
                float margin = speculativeDistance;
                if (A.restitution > 0.8f && B.restitution > 0.8f) margin = 0.0f;
                const bool useCache = contactCaching && margin > 0.0f && cacheable(A, B);
                if (useCache) {
                    const uint64_t key = pairKeyOf(ia, ib);
                    while (prev < prevCount && contactKey(previousContacts_[prev]) < key) ++prev;
                    // Pamięć tylko dla pary, która w poprzednim podkroku miała jeden kontakt (jedną grupę punktów).
                    if (prev < prevCount && contactKey(previousContacts_[prev]) == key && previousContacts_[prev].cache.valid &&
                        (prev + 1 == prevCount || contactKey(previousContacts_[prev + 1]) != key)) {
                        Manifold m;
                        const CacheResult r = refreshFromCache(previousContacts_[prev].cache, A, B, margin, m);
                        if (r != CacheResult::Moved) {
                            ++bucket.reused;
                            if (r == CacheResult::Contact) {
                                m.a = ia;
                                m.b = ib;
                                bucket.manifolds.push_back(m);
                                bucket.caches.push_back(previousContacts_[prev].cache);   // pamięć zostaje z pełnego testu
                                ++bucket.caches.back().age;
                            }
                            continue;
                        }
                    }
                }
                Manifold groups[8];
                const int count = collideMulti(instance(A), instance(B), groups, 8, margin);
                for (int g = 0; g < count; ++g) {
                    groups[g].a = ia;
                    groups[g].b = ib;
                    bucket.manifolds.push_back(groups[g]);
                    ContactCache& cache = bucket.caches.emplace_back();
                    if (useCache && count == 1) fillCache(groups[g], cache);
                }
            }
        }
    };
    if (taskSystem_ != nullptr && chunks > 1) runParallel(chunks, 1, narrowPhase);
    else narrowPhase(0, chunks);
    for (int c = 0; c < chunks; ++c) {
        for (BodyId id : pairBuckets_[c].wake) wake(id);
        for (const auto& pair : pairBuckets_[c].triggers) newTriggerPairs_.push_back(pair);
    }

    // Teren: każde ruchome ciało dynamiczne osobno (worek na ciało). Kontakt z terenem ma klucz (ciało, kTerrainBody),
    // większy od każdej pary (ciało, inne ciało) - wplatamy go za ostatnią parą tego ciała, żeby cała lista kontaktów
    // była posortowana kluczem (ciepły start szuka kontaktów z poprzedniego kroku jednym przejściem obu list).
    if (terrain_ && terrainBuckets_.size() < n) terrainBuckets_.resize(n);
    const auto terrainPhase = [&](int begin, int end) {
        for (int i = begin; i < end; ++i) {
            std::vector<Manifold>& out = terrainBuckets_[i];
            out.clear();
            const RigidBody& b = bodies_[i];
            if (!b.alive || !b.isDynamic() || b.sleeping || b.isTrigger) continue;
            Manifold groups[8];
            const int count = collideTerrainMulti(instance(b), terrain_, groups, 8, speculativeDistance);
            for (int g = 0; g < count; ++g) {
                groups[g].a = static_cast<BodyId>(i);
                groups[g].b = kTerrainBody;
                out.push_back(groups[g]);
            }
        }
    };
    if (terrain_) {
        if (taskSystem_ != nullptr && n >= 64) runParallel(static_cast<int>(n), 8, terrainPhase);
        else terrainPhase(0, static_cast<int>(n));
    }
    size_t nextTerrain = 0;   // ciała o mniejszym indeksie mają już dopisane kontakty z terenem
    const auto addTerrainBefore = [&](size_t body) {
        if (!terrain_) return;
        for (; nextTerrain < body; ++nextTerrain) {
            for (const Manifold& m : terrainBuckets_[nextTerrain]) addContact(m);
        }
    };
    cachedPairs_ = 0;
    for (int c = 0; c < chunks; ++c) {
        const DetectBucket& bucket = pairBuckets_[c];
        cachedPairs_ += bucket.reused;
        for (size_t i = 0; i < bucket.manifolds.size(); ++i) {
            addTerrainBefore(static_cast<size_t>(bucket.manifolds[i].a));   // kontakty z terenem ciał przed a (i nie samego a)
            addContact(bucket.manifolds[i], &bucket.caches[i]);
        }
    }
    addTerrainBefore(n);
}

// Zamienia manifold z detekcji na kontakt solvera (punkty, normalna, tarcie, sprężystość pary); pamięć kolizji
// `cache` - gdy para była liczona z pamięci.
void PhysicsWorld::addContact(const Manifold& m, const ContactCache* cache) {
    if (m.count == 0) return;
    SolverContact c;
    if (cache) c.cache = *cache;
    c.a = m.a;
    c.b = m.b;
    c.normal = m.normal;
    const RigidBody& A = bodies_[m.a];
    const float fb = m.b >= 0 ? bodies_[m.b].friction : 0.8f;
    const float eb = m.b >= 0 ? bodies_[m.b].restitution : 0.05f;
    c.friction = std::sqrt(A.friction * fb);
    c.restitution = std::max(A.restitution, eb);
    c.pointCount = m.count;
    for (int i = 0; i < m.count; ++i) {
        c.points[i].position = m.points[i].position;
        c.points[i].depth = m.points[i].depth;
    }
    // Podłoże: normalna od A do B skierowana w dół = B pod A.
    if (m.normal.y < -0.5f) bodies_[m.a].onGround = true;
    if (m.b >= 0 && m.normal.y > 0.5f) bodies_[m.b].onGround = true;
    contacts_.push_back(c);
}

// =====================================================================================
// Pamięć kolizji par (persistent contact manifold)
// =====================================================================================
//
// Wynik testu kolizji zależy tylko od dwóch kształtów i położenia B względem A. Skrzynia leżąca w stosie co podkrok
// drga o ułamki milimetra, a pełny test pudło-pudło to ok. 350 ns - zamiast liczyć go od nowa, zapamiętujemy punkty
// kontaktu jako zaczepienia na obu ciałach (punkt na powierzchni A w układzie A, na powierzchni B w układzie B). Póki
// para przesunęła się względem siebie mniej niż o tolerancję, punkty jadą za ciałami, a głębokość liczymy na nowo:
// rzut odległości zaczepień na normalną (dodatnia - przenikanie, ujemna - odstęp). Porównujemy zawsze z położeniem
// z PEŁNEGO testu (pamięć przechodzi z podkroku na podkrok bez zmian), więc błąd nie narasta, a pełny test i tak
// wraca co cacheRefreshSubsteps podkroków.

// Pamięć dla par z pudłem (kula-kula, kula-kapsuła i kapsuła-kapsuła liczą się tak szybko jak samo przeniesienie).
bool PhysicsWorld::cacheable(const RigidBody& a, const RigidBody& b) const {
    const auto simple = [](ShapeType t) { return t == ShapeType::Box || t == ShapeType::Sphere || t == ShapeType::Capsule; };
    return simple(a.shape.type) && simple(b.shape.type) && (a.shape.type == ShapeType::Box || b.shape.type == ShapeType::Box);
}

// Zapamiętuje wynik pełnego testu pary pudeł: punkty kontaktu w układach obu ciał, położenie B względem A i podpisy
// kształtów. Następne podkroki mogą z tego odtworzyć kontakt bez kosztownego testu.
void PhysicsWorld::fillCache(const Manifold& m, ContactCache& cache) const {
    const RigidBody& A = bodies_[m.a];
    const RigidBody& B = bodies_[m.b];
    const Quaternion invA = conjugateQ(A.orientation), invB = conjugateQ(B.orientation);
    cache.valid = m.count > 0;
    cache.count = m.count;
    cache.shapeA = shapeSignature(A.shape);
    cache.shapeB = shapeSignature(B.shape);
    cache.relPos = rotateVector(invA, B.position - A.position);
    cache.relRot = multiply(invA, B.orientation);
    cache.normal = rotateVector(invA, m.normal);
    for (int k = 0; k < m.count; ++k) {
        // Punkt manifoldu leży w połowie przenikania: powierzchnia A jest o pół głębokości dalej wzdłuż normalnej, B - bliżej.
        const Vec3 half = m.normal * (m.points[k].depth * 0.5f);
        cache.anchorA[k] = rotateVector(invA, m.points[k].position + half - A.position);
        cache.anchorB[k] = rotateVector(invB, m.points[k].position - half - B.position);
    }
}

// Kontakt z pamięci: jeśli B prawie nie ruszyło się względem A, punkty z pamięci przeliczamy na nowe położenia
// (głębokość z ich odległości wzdłuż normalnej). Za duży ruch, zmiana kształtu albo stara pamięć - Moved (pełny test).
PhysicsWorld::CacheResult PhysicsWorld::refreshFromCache(const ContactCache& cache, const RigidBody& A, const RigidBody& B,
                                                         float margin, Manifold& out) const {
    // Co najmniej raz na cacheRefreshSubsteps podkroków pełny test, nawet gdy para stoi. Bez tego zamrożone punkty
    // leżących na sobie skrzyń powoli "pchały" ścianę w bok (ściana 600 skrzyń: 22 cm w 5 s; z odświeżaniem co 4
    // podkroki - czyli raz na krok, jak Box2D v3 - dryfu nie ma, co 8 - już jest).
    if (cache.age + 1 >= cacheRefreshSubsteps) return CacheResult::Moved;
    if (!(shapeSignature(A.shape) == cache.shapeA) || !(shapeSignature(B.shape) == cache.shapeB)) return CacheResult::Moved;
    const Quaternion invA = conjugateQ(A.orientation);
    const float linTol = std::min(cacheLinearTolerance, 0.05f * std::min(shapeThickness(A.shape), shapeThickness(B.shape)));
    if (lengthSq(rotateVector(invA, B.position - A.position) - cache.relPos) > linTol * linTol) return CacheResult::Moved;
    // Kąt obrotu między zapamiętanym a obecnym ustawieniem: kwaternion różnicy ma |xyz| = sin(kąt / 2) ~ kąt / 2.
    const Quaternion dq = multiply(conjugateQ(cache.relRot), multiply(invA, B.orientation));
    if (4.0f * (dq.x * dq.x + dq.y * dq.y + dq.z * dq.z) > cacheAngularTolerance * cacheAngularTolerance) return CacheResult::Moved;
    const Vec3 n = rotateVector(A.orientation, cache.normal);
    out.normal = n;
    out.count = 0;
    for (int k = 0; k < cache.count; ++k) {
        const Vec3 pa = A.position + rotateVector(A.orientation, cache.anchorA[k]);
        const Vec3 pb = B.position + rotateVector(B.orientation, cache.anchorB[k]);
        const float depth = dot(pa - pb, n);
        if (depth < -margin) continue;   // rozeszły się dalej niż zapas kontaktu spekulacyjnego
        out.points[out.count++] = {(pa + pb) * 0.5f, depth};
    }
    return out.count > 0 ? CacheResult::Contact : CacheResult::Separated;
}

// Przygotowanie punktów: ramiona rA/rB, "masy efektywne" wzdłuż normalnej i stycznych, prędkość odbicia.
// Masa efektywna = 1 / (odwrotność masy A + B + udział obrotu) - ile impulsu trzeba na zmianę prędkości o 1.
//
// Ciepły start (warm starting): solver zaczyna nie od zera, ale od impulsów, które ten sam kontakt (ta sama
// para ciał, punkt w tym samym miejscu ciała A) miał w poprzednim kroku. Ciało leżące na ziemi potrzebuje
// co krok mniej więcej tego samego impulsu - zamiast "odkrywać" go od nowa w 10 iteracjach, dostaje go od
// razu, a iteracje tylko poprawiają. Efekt: stabilne stosy i spokojne ciała przy mniejszej liczbie iteracji.
void PhysicsWorld::prepareContacts(float h) {
    // Część 1 (równolegle, gdy kontaktów dużo): każdy kontakt liczy się niezależnie i nie zmienia ciał. Wynik nie zależy
    // od liczby wątków ani kolejności - prędkości ciał są tu jeszcze sprzed ciepłego startu.
    const int n = static_cast<int>(contacts_.size());
    contactApproach_.resize(contacts_.size());
    contactWarm_.resize(contacts_.size());
    // Część 0 (jeden wątek, bardzo tania): kontakty tej samej pary z poprzedniego kroku. Obie listy są posortowane
    // kluczem pary (detectContacts), więc wystarczy jedno wspólne przejście - jak scalanie dwóch posortowanych list.
    contactPrevious_.assign(contacts_.size(), -1);
    if (warmStarting) {
        const size_t m = previousContacts_.size();
        size_t j = 0;
        for (size_t k = 0; k < contacts_.size(); ++k) {
            const uint64_t key = contactKey(contacts_[k]);
            if (k > 0 && contacts_[k - 1].a == contacts_[k].a && contacts_[k - 1].b == contacts_[k].b) {
                contactPrevious_[k] = contactPrevious_[k - 1];   // kolejny kontakt tej samej pary
                continue;
            }
            while (j < m && contactKey(previousContacts_[j]) < key) ++j;
            if (j < m && contactKey(previousContacts_[j]) == key) contactPrevious_[k] = static_cast<int>(j);
        }
    }
    auto prepareRange = [&](int begin, int end) {
        for (int k = begin; k < end; ++k) {
            contactWarm_[k] = prepareContact(contacts_[k], contactPrevious_[k], h, contactApproach_[k]);
        }
    };
    if (taskSystem_ != nullptr && n >= 64) runParallel(n, 32, prepareRange);
    else prepareRange(0, n);

    // Część 2 (jeden wątek, kolejno): impulsy startowe od razu zmieniają prędkości ciał (tak, jakby solver już je
    // zadał) - dwa kontakty jednego ciała pisałyby do niego naraz, więc tu bez wątków. Do tego zdarzenia zderzeń.
    warmStarted_ = 0;
    for (int k = 0; k < n; ++k) {
        SolverContact& c = contacts_[k];
        warmStarted_ += contactWarm_[k];
        for (int i = 0; i < c.pointCount; ++i) {
            const SolverPoint& p = c.points[i];
            if (p.normalImpulse == 0.0f && p.tangentImpulse[0] == 0.0f && p.tangentImpulse[1] == 0.0f) continue;
            applyImpulsePair(c, p, c.normal * p.normalImpulse + p.tangent[0] * p.tangentImpulse[0] +
                                       p.tangent[1] * p.tangentImpulse[1]);
        }
        // Zdarzenie zderzenia: wyraźne uderzenie (prędkość zbliżania powyżej progu), nie spoczynek.
        if (-contactApproach_[k] >= eventThreshold_) {
            events_.push_back({c.a, c.b, c.points[0].position, -contactApproach_[k]});
        }
    }
}

int PhysicsWorld::prepareContact(SolverContact& c, int previousFirst, float h, float& approach) const {
    int warm = 0;
    const RigidBody& A = bodies_[c.a];
    const RigidBody* B = c.b >= 0 ? &bodies_[c.b] : nullptr;
    // Kontakty tej pary z poprzedniego kroku o zgodnej normalnej (para może mieć ich kilka: siatka -
    // grupa na każdą normalną, kształt złożony - grupa na każdą część; 4 nogi stołu mają tę samą normalną).
    const SolverContact* olds[8];
    int oldCount = 0;
    // Kontakt z ciałem kinematycznym: bez ciepłego startu - kinematyczne przesuwa kod gry (teleport, zmiana
    // kierunku), więc zeszły impuls nic nie mówi o obecnym, a przy zgniataniu narastałby bez końca.
    const bool kinematicPair = A.type == BodyType::Kinematic || (B && B->type == BodyType::Kinematic);
    if (warmStarting && !kinematicPair && previousFirst >= 0) {
        // Kontakty jednej pary leżą w tablicy obok siebie.
        for (size_t k = static_cast<size_t>(previousFirst);
             k < previousContacts_.size() && previousContacts_[k].a == c.a && previousContacts_[k].b == c.b && oldCount < 8; ++k) {
            if (dot(previousContacts_[k].normal, c.normal) > 0.95f) olds[oldCount++] = &previousContacts_[k];
        }
    }
    // Punkt pasuje do kontaktu z zeszłego kroku tylko, gdy leży w tym samym miejscu OBU ciał. Toczące
    // się ciało (beczka) ma punkt styku w coraz innym miejscu swojej powierzchni - nie dopasowujemy go, bo
    // zeszły impuls trafiłby w złe miejsce i rozkręcałby ciało. Tolerancja z cieńszego z dwóch ciał.
    float matchDistance = 0.0f;
    if (oldCount > 0) {
        const float thinner = B ? std::min(shapeThickness(A.shape), shapeThickness(B->shape)) : shapeThickness(A.shape);
        matchDistance = std::clamp(0.3f * thinner, 0.02f, 0.3f);
    }
    const Quaternion invA = conjugateQ(A.orientation);
    const Quaternion invB = B ? conjugateQ(B->orientation) : Quaternion{0, 0, 0, 1};
    const float invMassSum = A.invMass + (B ? B->invMass : 0.0f);
    // Kierunki tarcia zależą tylko od normalnej - wspólne dla wszystkich punktów kontaktu.
    Vec3 tangent0, tangent1;
    tangentBasis(c.normal, tangent0, tangent1);
    approach = 0.0f;
    for (int i = 0; i < c.pointCount; ++i) {
        SolverPoint& p = c.points[i];
        p.rA = p.position - A.position;
        p.rB = B ? p.position - B->position : Vec3{};
        // Udział obrotu w masie efektywnej: d . ((I^-1 (r x d)) x r). Z tożsamości iloczynu mieszanego
        // a . (b x c) = b . (c x a) to samo co (r x d) . I^-1 (r x d) - o jeden iloczyn wektorowy mniej.
        auto effectiveMass = [&](const Vec3& dir) {
            const Vec3 ua = cross(p.rA, dir);
            float k = invMassSum + dot(ua, applyInvInertia(A, ua));
            if (B) {
                const Vec3 ub = cross(p.rB, dir);
                k += dot(ub, applyInvInertia(*B, ub));
            }
            return k > 1e-9f ? 1.0f / k : 0.0f;
        };
        p.normalMass = effectiveMass(c.normal);
        p.tangent[0] = tangent0;
        p.tangent[1] = tangent1;
        p.tangentMass[0] = effectiveMass(p.tangent[0]);
        p.tangentMass[1] = effectiveMass(p.tangent[1]);
        const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
        const float vn = dot(vrel, c.normal);   // < 0: ciała zbliżają się
        // Odbicie (restitution) tylko przy wyraźnym uderzeniu, które nastąpi w tym kroku. Punkt
        // spekulacyjny (głębokość < 0, czyli odstęp) bez uderzenia: wolno się zbliżyć o odstęp w jednym
        // kroku (prędkość zbliżania <= odstęp / h), dalej już nie - ciała dotkną się bez przenikania.
        const float gap = std::max(0.0f, -p.depth);
        const bool impact = vn < -kBounceThreshold && -vn * h >= gap;
        p.bias = impact ? -c.restitution * vn : -gap / h;
        // Split impulse: przenikanie ponad tolerancję usuwamy pseudo-prędkością (część na podkrok).
        p.positionBias = std::max(p.depth - penetrationSlop, 0.0f) * correctionFactor / h;
        p.pseudoImpulse = 0.0f;
        p.normalImpulse = 0.0f;
        p.tangentImpulse[0] = p.tangentImpulse[1] = 0.0f;
        p.localA = rotateVector(invA, p.rA);
        p.localB = B ? rotateVector(invB, p.rB) : p.position;   // teren: punkt w świecie
        bool matched = false;
        for (int o = 0; o < oldCount && !matched; ++o) {
            const SolverContact* old = olds[o];
            for (int k = 0; k < old->pointCount; ++k) {
                const SolverPoint& q = old->points[k];
                if (lengthSq(q.localA - p.localA) > matchDistance * matchDistance) continue;
                if (lengthSq(q.localB - p.localB) > matchDistance * matchDistance) continue;
                p.normalImpulse = std::min(q.normalImpulse * warmStartFactor, p.normalMass * warmStartMaxSpeed);
                // Tarcie jako wektor w świecie rzutowany na NOWE kierunki styczne: kierunki liczone z
                // normalnej potrafią przeskoczyć na zupełnie inne osie przy niewielkiej zmianie normalnej
                // (tangentBasis) - stary impuls wzdłuż starego kierunku rozkręcał wtedy ciało.
                const Vec3 friction = q.tangent[0] * q.tangentImpulse[0] + q.tangent[1] * q.tangentImpulse[1];
                const float maxF = c.friction * p.normalImpulse;
                p.tangentImpulse[0] = std::clamp(dot(friction, p.tangent[0]) * warmStartFactor, -maxF, maxF);
                p.tangentImpulse[1] = std::clamp(dot(friction, p.tangent[1]) * warmStartFactor, -maxF, maxF);
                ++warm;
                matched = true;
                break;
            }
        }
        if (-vn * h >= gap) approach = std::min(approach, vn);   // zderzenie dopiero w kolejnych krokach - nie teraz
    }
    return warm;
}

// Impuls w punkcie kontaktu: A dostaje -P, B dostaje +P (prędkość zmienia się o P/m, obrót o I^-1 (r x P)).
void PhysicsWorld::applyImpulsePair(SolverContact& c, const SolverPoint& p, const Vec3& impulse) {
    RigidBody& A = bodies_[c.a];
    if (A.isDynamic()) {
        A.linearVelocity -= impulse * A.invMass;
        A.angularVelocity -= applyInvInertia(A, cross(p.rA, impulse));
    }
    if (c.b >= 0) {
        RigidBody& B = bodies_[c.b];
        if (B.isDynamic()) {
            B.linearVelocity += impulse * B.invMass;
            B.angularVelocity += applyInvInertia(B, cross(p.rB, impulse));
        }
    }
}

// Jedna iteracja "Sequential Impulses": dla każdego kontaktu najpierw tarcie wszystkich punktów (impuls
// styczny ograniczony stożkiem Coulomba |t| <= mu * n, n z poprzedniej iteracji), potem impulsy normalne,
// które zatrzymują zbliżanie się ciał (i dają odbicie). Impulsy są sumowane w trakcie iteracji i obcinane
// jako SUMA - dzięki temu wynik zbiega do rozwiązania wszystkich kontaktów naraz.
// Kolejność ma znaczenie: tarcie liczone zaraz po normalnym impulsie jednego narożnika "goniło" obrót,
// który ten impuls nadał (pozostałe narożniki jeszcze nie pchały) - symetryczny stos skrzyń skręcał się
// i przechylał. Dlatego tarcie idzie przed normalnymi, a punkty są przeglądane na zmianę od przodu i od
// tyłu (iteration parzysta / nieparzysta), żeby żaden narożnik nie był zawsze pierwszy.
void PhysicsWorld::solveContact(SolverContact& c, int iteration) {
    const bool reverse = (iteration & 1) != 0;
    for (int k = 0; k < c.pointCount; ++k) {
        SolverPoint& p = c.points[reverse ? c.pointCount - 1 - k : k];
        const float maxFriction = c.friction * p.normalImpulse;
        for (int t = 0; t < 2; ++t) {
            const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
            const float vt = dot(vrel, p.tangent[t]);
            float lambda = -vt * p.tangentMass[t];
            const float old = p.tangentImpulse[t];
            p.tangentImpulse[t] = std::clamp(old + lambda, -maxFriction, maxFriction);
            lambda = p.tangentImpulse[t] - old;
            applyImpulsePair(c, p, p.tangent[t] * lambda);
        }
    }
    for (int k = 0; k < c.pointCount; ++k) {
        SolverPoint& p = c.points[reverse ? c.pointCount - 1 - k : k];
        const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
        const float vn = dot(vrel, c.normal);
        float lambda = (-vn + p.bias) * p.normalMass;
        const float old = p.normalImpulse;
        p.normalImpulse = std::max(old + lambda, 0.0f);   // kontakt tylko odpycha, nigdy nie przyciąga
        lambda = p.normalImpulse - old;
        applyImpulsePair(c, p, c.normal * lambda);
    }

}

void PhysicsWorld::solveVelocities(int iteration) {
    for (auto& c : contacts_) solveContact(c, iteration);
}
// Split impulse: osobne "pseudo-prędkości" rozwiązywane jak kontakty (te same masy efektywne, więc z obrotem),
// z celem positionBias zamiast 0. Dodajemy je tylko przy całkowaniu położenia, potem znikają. Dawniej
// rozsuwaliśmy ciała "teleportem" wzdłuż normalnej o najgłębszy punkt, bez obrotu - przechylona skrzynia
// podnoszona w całości kiwała się, a stos dostawał ruch, którego nie było.
void PhysicsWorld::applyPseudoImpulse(SolverContact& c, const SolverPoint& p, float impulse) {
    const Vec3 P = c.normal * impulse;
    RigidBody& A = bodies_[c.a];
    if (A.isDynamic()) {
        pseudoLinear_[c.a] -= P * A.invMass;
        pseudoAngular_[c.a] -= applyInvInertia(A, cross(p.rA, P));
    }
    if (c.b >= 0) {
        RigidBody& B = bodies_[c.b];
        if (B.isDynamic()) {
            pseudoLinear_[c.b] += P * B.invMass;
            pseudoAngular_[c.b] += applyInvInertia(B, cross(p.rB, P));
        }
    }
}

// Split impulse dla jednego kontaktu: osobne "pseudo-prędkości" rozsuwają przenikające się ciała. Liczymy je jak
// zwykłe impulsy, ale używamy tylko do zmiany pozycji - po kroku znikają, więc wypchnięcie nie dodaje energii
// (bez tego skrzynie wciśnięte w siebie wyskakiwały w górę). Kolejność punktów zmieniana co iterację.
void PhysicsWorld::solvePseudoContact(SolverContact& c, int iteration) {
    auto pseudoAt = [&](BodyId id, const Vec3& r) {
        if (id < 0) return Vec3{};
        return pseudoLinear_[id] + cross(pseudoAngular_[id], r);
    };
    for (int k = 0; k < c.pointCount; ++k) {
        SolverPoint& p = c.points[(iteration & 1) ? c.pointCount - 1 - k : k];
        if (p.positionBias <= 0.0f && p.pseudoImpulse <= 0.0f) continue;
        const float vn = dot(pseudoAt(c.b, p.rB) - pseudoAt(c.a, p.rA), c.normal);
        float lambda = (p.positionBias - vn) * p.normalMass;
        const float old = p.pseudoImpulse;
        p.pseudoImpulse = std::max(old + lambda, 0.0f);
        lambda = p.pseudoImpulse - old;
        applyPseudoImpulse(c, p, lambda);
    }
}
// Wszystkie iteracje split impulse (pseudo-prędkości od zera w każdym podkroku).
void PhysicsWorld::solvePseudoVelocities() {
    pseudoLinear_.assign(bodies_.size(), Vec3{});
    pseudoAngular_.assign(bodies_.size(), Vec3{});
    for (int it = 0; it < solverIterations; ++it) {
        for (auto& c : contacts_) solvePseudoContact(c, it);
    }
}
// Pozycja z prędkości (prawdziwej + pseudo z split impulse); obrót: dq = 0,5 * (w, 0) * q * h, normalizacja.
void PhysicsWorld::integratePositions(float h) {
    const bool pseudo = pseudoLinear_.size() == bodies_.size();
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || b.type == BodyType::Static || b.sleeping) continue;
        b.position += (b.linearVelocity + (pseudo ? pseudoLinear_[i] : Vec3{})) * h;
        if (b.lockRotation) continue;
        const Vec3 w = b.angularVelocity + (pseudo ? pseudoAngular_[i] : Vec3{});
        const Quaternion spin = multiply(Quaternion{w.x, w.y, w.z, 0.0f}, b.orientation);
        b.orientation = normalize(Quaternion{b.orientation.x + spin.x * 0.5f * h, b.orientation.y + spin.y * 0.5f * h,
                                             b.orientation.z + spin.z * 0.5f * h, b.orientation.w + spin.w * 0.5f * h});
        refreshInertia(b);
    }
}

// CCD (ciągłe wykrywanie kolizji). Krok trwa 1/60 s: skrzynia lecąca 60 j./s przesuwa się o 1 j. naraz -
// jeśli ściana jest cieńsza, w żadnym kroku ciała się nie przenikają i skrzynia "przelatuje" na drugą stronę.
// Dla ciał, które w tym kroku przesunęły się o więcej niż połowę swojej grubości, rzucamy ich kształt po
// drodze (shapeCast) między ciałami statycznymi i kinematycznymi; przy trafieniu ciało zostaje w miejscu
// styku, a prędkość w głąb przeszkody zamienia się w odbicie (jak w zwykłym kontakcie).
// Teren nie potrzebuje CCD: kontakt z polem wysokości wypycha ciało w górę przy dowolnie głębokim przenikaniu.
void PhysicsWorld::continuousCollisionPass(float h) {
    (void)h;
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.sleeping || b.isTrigger) continue;
        const Vec3 motion = b.position - prevPositions_[i];
        const float thin = shapeThickness(b.shape);
        if (lengthSq(motion) <= thin * thin * 0.25f) continue;
        // Tylko przeszkody nieruchome i kinematyczne: dwa szybkie ciała dynamiczne rozwiąże zwykły kontakt.
        ShapeCastHit best;
        const ShapeInstance start{&b.shape, prevPositions_[i], b.orientation};
        Vec3 lo, hi, lo2, hi2;
        shapeAabb(start, lo, hi);
        shapeAabb({&b.shape, b.position, b.orientation}, lo2, hi2);
        lo = {std::min(lo.x, lo2.x), std::min(lo.y, lo2.y), std::min(lo.z, lo2.z)};
        hi = {std::max(hi.x, hi2.x), std::max(hi.y, hi2.y), std::max(hi.z, hi2.z)};
        forEachCandidate(lo, hi, [&](size_t j) {
            const RigidBody& o = bodies_[j];
            if (j == i || !o.alive || o.isDynamic() || o.isTrigger || !canCollide(b, o)) return;
            Vec3 olo, ohi;
            bodyAabb(o, olo, ohi);
            if (olo.x > hi.x || ohi.x < lo.x || olo.y > hi.y || ohi.y < lo.y || olo.z > hi.z || ohi.z < lo.z) return;
            CastResult r;
            if (!castShape(start, motion, instance(o), r) || r.startOverlap) return;
            if (!best.hit || r.fraction < best.fraction) {
                best.hit = true;
                best.fraction = r.fraction;
                best.normal = r.normal;
                best.body = static_cast<BodyId>(j);
            }
        });
        if (!best.hit) continue;
        b.position = prevPositions_[i] + motion * best.fraction;
        const float vn = dot(b.linearVelocity, best.normal);
        if (vn < 0.0f) b.linearVelocity -= best.normal * (vn * (1.0f + b.restitution));
        ++ccdHits_;
    }
}

// Kontakty z tego kroku zapamiętane do ciepłego startu następnego (klucz = para ciał).
void PhysicsWorld::rememberContacts() {
    previousContacts_ = contacts_;   // posortowane kluczem pary - prepareContacts przegląda obie listy naraz
}

// =====================================================================================
// Wyspy i usypianie
// =====================================================================================
//
// Wyspa = grupa ciał dynamicznych połączonych kontaktami albo przegubami (stos skrzyń, ragdoll, skrzynia
// leżąca na beczce). Teren i ciała statyczne NIE łączą wysp - inaczej cały świat byłby jedną wyspą.
// Liczymy je algorytmem "union-find": każde ciało wskazuje rodzica, korzeń to numer wyspy; łączenie dwóch
// ciał = podpięcie korzenia jednej wyspy pod korzeń drugiej.

int PhysicsWorld::findIslandRoot(int i) {
    while (islandParent_[i] != i) {
        islandParent_[i] = islandParent_[islandParent_[i]];   // skracanie ścieżki: następnym razem szybciej
        i = islandParent_[i];
    }
    return i;
}

namespace {
// Woła fn(a, b) dla każdej pary ciał DYNAMICZNYCH połączonych kontaktem albo przegubem - krawędzie grafu wysp
// (ciało statyczne nie łączy wysp: dwa stosy na tej samej podłodze to osobne wyspy).
template <class Fn>
void forEachDynamicLink(const std::vector<RigidBody>& bodies, const auto& contacts, const auto& joints, Fn&& fn) {
    for (const auto& c : contacts) {
        if (c.b >= 0 && bodies[c.a].isDynamic() && bodies[c.b].isDynamic()) fn(c.a, c.b);
    }
    for (const auto& j : joints) {
        if (j.alive && bodies[j.a].isDynamic() && bodies[j.b].isDynamic()) fn(j.a, j.b);
    }
}
} // namespace

// Ruchome ciało dotknęło śpiącego z tej samej wyspy - budzimy śpiące (np. skrzynia kopnięta spod stosu:
// stojące na niej skrzynie nie zostają w powietrzu).
void PhysicsWorld::wakeTouchedIslands() {
    forEachDynamicLink(bodies_, contacts_, joints_, [&](BodyId a, BodyId b) {
        if (bodies_[a].sleeping != bodies_[b].sleeping) {
            wake(a);
            wake(b);
        }
    });
}

// Grupy do równoległego solvera: wyspy (union-find po kontaktach/przegubach) i indeksy kontaktów/przegubów
// należących do każdej z nich. Kolejność w obrębie wyspy jest zachowana jak w wersji jednowątkowej.
void PhysicsWorld::buildSolverIslands() {
    const int n = static_cast<int>(bodies_.size());
    islandParent_.resize(n);
    for (int i = 0; i < n; ++i) islandParent_[i] = i;
    // Łączymy tylko ciała, które mają wspólny kontakt. Przeguby nie muszą scalać wysp: solver przegubów
    // jest jednowątkowy i wykonywany przed kontaktami, a kontakt rozwiązuje wyłącznie ciała swojej pary.
    for (const SolverContact& c : contacts_) {
        if (c.b < 0 || !bodies_[c.a].isDynamic() || !bodies_[c.b].isDynamic()) continue;
        const int ra = findIslandRoot(c.a), rb = findIslandRoot(c.b);
        if (ra != rb) islandParent_[ra] = rb;
    }
    if (static_cast<int>(islandContacts_.size()) != n) islandContacts_.resize(n);
    for (auto& v : islandContacts_) v.clear();
    islandList_.clear();
    for (size_t i = 0; i < contacts_.size(); ++i) {
        const SolverContact& c = contacts_[i];
        BodyId dyn = c.a >= 0 && bodies_[c.a].isDynamic() ? c.a : (c.b >= 0 && bodies_[c.b].isDynamic() ? c.b : kInvalidBody);
        if (dyn == kInvalidBody) continue;
        const int root = findIslandRoot(dyn);
        if (islandContacts_[root].empty()) islandList_.push_back(root);
        islandContacts_[root].push_back(static_cast<int>(i));
    }
}

// Czy kolorowanie się opłaci: wyspy dzielą pracę dobrze, dopóki żadna nie zbiera większości kontaktów.
bool PhysicsWorld::useColoring() const {
    if (parallelSolver == ParallelSolver::Coloring) return true;
    if (parallelSolver == ParallelSolver::Islands) return false;
    size_t largest = 0;
    for (int root : islandList_) largest = std::max(largest, islandContacts_[static_cast<size_t>(root)].size());
    return largest * 2 > contacts_.size();
}

// Zachłanne kolorowanie grafu kontaktów: kontakt dostaje pierwszy kolor, w którym żadne z jego ciał dynamicznych
// nie ma jeszcze kontaktu. W tłumie albo stosie wychodzi zwykle kilka-kilkanaście kolorów. Ciała statyczne,
// kinematyczne i teren nie blokują koloru - solver ich nie zmienia, tylko czyta. Kolejność kontaktów (i wynik)
// nie zależy od liczby wątków.
// Kontakty trafiają do kolorów w kolejności contacts_ (posortowanej kluczem pary), więc w każdym kolorze leżą rosnąco
// wg ciała A - sąsiednie paczki solvera czytają sąsiednie wiersze ciał. Tego porządku nie psuć: przy ścianie 6000
// skrzyń losowa kolejność w kolorze spowalniała solver o ok. 20% (dane nie mieszczą się w pamięci podręcznej L2),
// a dodatkowe sortowanie (np. wg mniejszego z dwóch ciał) nic nie dawało.
void PhysicsWorld::buildContactColors() {
    constexpr int kMaxColors = 64;
    bodyColorMask_.assign(bodies_.size(), 0u);
    for (auto& c : contactColors_) c.clear();
    serialContacts_.clear();
    int used = 0;
    for (size_t i = 0; i < contacts_.size(); ++i) {
        const SolverContact& c = contacts_[i];
        const bool dynA = bodies_[c.a].isDynamic();
        const bool dynB = c.b >= 0 && bodies_[c.b].isDynamic();
        const uint64_t taken = (dynA ? bodyColorMask_[c.a] : 0u) | (dynB ? bodyColorMask_[c.b] : 0u);
        if (taken == ~uint64_t{0}) {
            serialContacts_.push_back(static_cast<int>(i));
            continue;
        }
        int color = 0;
        while ((taken >> color) & 1u) ++color;
        if (color >= kMaxColors) {
            serialContacts_.push_back(static_cast<int>(i));
            continue;
        }
        if (color >= static_cast<int>(contactColors_.size())) contactColors_.resize(static_cast<size_t>(color) + 1);
        contactColors_[static_cast<size_t>(color)].push_back(static_cast<int>(i));
        used = std::max(used, color + 1);
        if (dynA) bodyColorMask_[c.a] |= uint64_t{1} << color;
        if (dynB) bodyColorMask_[c.b] |= uint64_t{1} << color;
    }
    contactColors_.resize(static_cast<size_t>(used));
}

// Jedna iteracja po kolorach: wewnątrz koloru równolegle (kontakty nie dzielą ciał dynamicznych), kolory po kolei
// (następny kolor widzi już poprawione prędkości - jak w zwykłym Sequential Impulses), na końcu reszta bez koloru.
void PhysicsWorld::solveColored(const std::function<void(SolverContact&)>& fn) {
    for (const std::vector<int>& color : contactColors_) {
        runParallel(static_cast<int>(color.size()), 32, [&](int begin, int end) {
            for (int k = begin; k < end; ++k) fn(contacts_[static_cast<size_t>(color[static_cast<size_t>(k)])]);
        });
    }
    for (int idx : serialContacts_) fn(contacts_[static_cast<size_t>(idx)]);
}

// Usypianie wysp: ciało jest "gotowe do snu" po sleepDelay sekundach prawie bez ruchu, a wyspa zasypia
// dopiero, gdy gotowe są WSZYSTKIE jej ciała. Pojedyncza skrzynia ze stosu nie zaśnie więc pod drugą,
// która jeszcze się chwieje (zawisłaby w powietrzu, gdy tamta spadnie).
void PhysicsWorld::updateSleep(float h) {
    const float lin2 = sleepLinearSpeed * sleepLinearSpeed;
    const float ang2 = sleepAngularSpeed * sleepAngularSpeed;
    const int n = static_cast<int>(bodies_.size());
    islandParent_.resize(n);
    for (int i = 0; i < n; ++i) islandParent_[i] = i;
    forEachDynamicLink(bodies_, contacts_, joints_, [&](BodyId a, BodyId b) {
        const int ra = findIslandRoot(a), rb = findIslandRoot(b);
        if (ra != rb) islandParent_[ra] = rb;
    });

    sleepReady_.resize(n, 0);
    sleepIslandReady_.resize(n, 1);
    sleepCounted_.resize(n, 0);
    std::fill(sleepReady_.begin(), sleepReady_.end(), 0);
    std::fill(sleepIslandReady_.begin(), sleepIslandReady_.end(), 1);
    std::fill(sleepCounted_.begin(), sleepCounted_.end(), 0);
    for (int i = 0; i < n; ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.sleeping) continue;
        if (b.canSleep && lengthSq(b.linearVelocity) < lin2 && lengthSq(b.angularVelocity) < ang2) {
            b.sleepTimer += h;
            sleepReady_[i] = b.sleepTimer >= sleepDelay;
        } else {
            b.sleepTimer = 0.0f;
        }
    }
    islandCount_ = 0;
    for (int i = 0; i < n; ++i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.sleeping) continue;
        const int root = findIslandRoot(i);
        if (!sleepReady_[i]) sleepIslandReady_[root] = 0;
        if (!sleepCounted_[root]) {
            sleepCounted_[root] = 1;
            ++islandCount_;
        }
    }
    for (int i = 0; i < n; ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.sleeping || !sleepIslandReady_[findIslandRoot(i)]) continue;
        b.sleeping = true;
        b.linearVelocity = {};
        b.angularVelocity = {};
    }
}

// =====================================================================================
// Przeguby
// =====================================================================================

namespace {
// Odwrotność macierzy 3x3 podanej kolumnami (c0, c1, c2); wynik jako wiersze.
bool invert3(const Vec3& c0, const Vec3& c1, const Vec3& c2, Vec3 rows[3]) {
    // Wiersze odwrotności to iloczyny wektorowe kolumn podzielone przez wyznacznik.
    const Vec3 r0 = cross(c1, c2), r1 = cross(c2, c0), r2 = cross(c0, c1);
    const float det = dot(c0, r0);
    if (std::abs(det) < 1e-12f) return false;
    const float inv = 1.0f / det;
    rows[0] = r0 * inv;
    rows[1] = r1 * inv;
    rows[2] = r2 * inv;
    return true;
}
Vec3 mulRows(const Vec3 rows[3], const Vec3& v) { return {dot(rows[0], v), dot(rows[1], v), dot(rows[2], v)}; }
constexpr float kJointBeta = 0.2f;   // jaka część rozjechania przegubu jest korygowana w jednym kroku
} // namespace

JointId PhysicsWorld::createJoint(const JointDesc& d) {
    if (!valid(d.a) || !valid(d.b)) return kInvalidJoint;
    Joint j;
    j.alive = true;
    j.a = d.a;
    j.b = d.b;
    const RigidBody& A = bodies_[d.a];
    const RigidBody& B = bodies_[d.b];
    j.localA = rotateVector(conjugateQ(A.orientation), d.anchor - A.position);
    j.localB = rotateVector(conjugateQ(B.orientation), d.anchor - B.position);
    const Vec3 axis = normalize(d.axis);
    j.axisA = rotateVector(conjugateQ(A.orientation), axis);
    j.axisB = rotateVector(conjugateQ(B.orientation), axis);
    j.swingLimit = d.swingLimit;
    j.friction = d.friction;
    j.type = d.type;
    j.usesPoint = d.type == JointType::Ball || d.type == JointType::Hinge;
    j.enableLimit = d.enableLimit;
    j.lower = d.lower;
    j.upper = d.upper;
    j.enableMotor = d.enableMotor;
    j.motorSpeed = d.motorSpeed;
    j.maxMotorForce = d.maxMotorForce;
    j.rope = d.rope;
    j.frequencyHz = d.frequencyHz;
    j.dampingRatio = d.dampingRatio;
    j.breakForce = d.breakForce;
    j.breakTorque = d.breakTorque;
    // Wektor odniesienia kąta zawiasu: dowolny prostopadły do osi - ten sam w świecie dla A i B przy tworzeniu.
    Vec3 ref = std::abs(axis.x) < 0.9f ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
    ref = normalize(ref - axis * dot(ref, axis));
    j.refA = rotateVector(conjugateQ(A.orientation), ref);
    j.refB = rotateVector(conjugateQ(B.orientation), ref);
    j.relRest = multiply(B.orientation, conjugateQ(A.orientation));
    if (d.type == JointType::Distance) {
        j.localB = rotateVector(conjugateQ(B.orientation), d.anchorB - B.position);
        j.length = d.length >= 0.0f ? d.length : length(d.anchorB - d.anchor);
    }
    JointId id;
    if (!freeJoints_.empty()) {
        id = freeJoints_.back();
        freeJoints_.pop_back();
        joints_[id] = j;
    } else {
        id = static_cast<JointId>(joints_.size());
        joints_.push_back(j);
    }
    rebuildJointedPairs();
    return id;
}

// Usuwa przegub (slot do ponownego użycia); połączone nim ciała znów mogą się zderzać.
void PhysicsWorld::destroyJoint(JointId id) {
    if (!validJoint(id)) return;
    joints_[id].alive = false;
    freeJoints_.push_back(id);
    rebuildJointedPairs();
}

float PhysicsWorld::jointError(JointId id) const {
    if (!validJoint(id)) return 0.0f;
    const Joint& j = joints_[id];
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    return length((B.position + rotateVector(B.orientation, j.localB)) - (A.position + rotateVector(A.orientation, j.localA)));
}

float PhysicsWorld::jointForce(JointId id) const { return validJoint(id) ? joints_[id].reactionForce : 0.0f; }
float PhysicsWorld::jointTorque(JointId id) const { return validJoint(id) ? joints_[id].reactionTorque : 0.0f; }

void PhysicsWorld::setJointBreakLimits(JointId id, float breakForce, float breakTorque) {
    if (!validJoint(id)) return;
    joints_[id].breakForce = breakForce;
    joints_[id].breakTorque = breakTorque;
}

// Przygotowanie przegubów. Punkt: macierz masy efektywnej K (3x3) - jak impuls P w punkcie zmienia
// prędkość względną punktów: K = (1/mA + 1/mB) I - [rA]x IA^-1 [rA]x - [rB]x IB^-1 [rB]x. Liczymy ją
// kolumnami (K * e_i) i odwracamy. Stożek: gdy osie rozeszły się bardziej niż limit, ograniczenie kątowe
// wokół osi n = a x b, które pozwala tylko wracać do stożka.
void PhysicsWorld::prepareJoints(float h) {
    // Przegub łączy losy ciał: ruch jednego budzi drugie - i dalej po łańcuchu (noga -> miednica -> ręka).
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for (const Joint& j : joints_) {
            if (!j.alive || !bodies_[j.a].isDynamic() || !bodies_[j.b].isDynamic()) continue;
            if (bodies_[j.a].sleeping != bodies_[j.b].sleeping) {
                wake(j.a);
                wake(j.b);
                changed = true;
            }
        }
        if (!changed) break;
    }
    for (Joint& j : joints_) {
        if (!j.alive) continue;
        RigidBody& A = bodies_[j.a];
        RigidBody& B = bodies_[j.b];
        j.rA = rotateVector(A.orientation, j.localA);
        j.rB = rotateVector(B.orientation, j.localB);
        prepareJointRows(j, h);
        if (!j.usesPoint) continue;
        const float invMassSum = (A.isDynamic() ? A.invMass : 0.0f) + (B.isDynamic() ? B.invMass : 0.0f);
        Vec3 cols[3];
        const Vec3 basis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int i = 0; i < 3; ++i) {
            const Vec3& e = basis[i];
            cols[i] = e * invMassSum + cross(applyInvInertia(A, cross(j.rA, e)), j.rA) +
                      cross(applyInvInertia(B, cross(j.rB, e)), j.rB);
        }
        if (!invert3(cols[0], cols[1], cols[2], j.kInv)) j.kInv[0] = j.kInv[1] = j.kInv[2] = {};
        const Vec3 error = (B.position + j.rB) - (A.position + j.rA);
        j.bias = error * (kJointBeta / h);
        j.impulse = {};

        // Stożek wychylenia.
        j.swingActive = false;
        j.swingImpulse = 0.0f;
        if (j.swingLimit < 3.1f) {
            const Vec3 a = rotateVector(A.orientation, j.axisA);
            const Vec3 b = rotateVector(B.orientation, j.axisB);
            const float angle = std::acos(std::clamp(dot(a, b), -1.0f, 1.0f));
            const Vec3 n = cross(a, b);
            if (angle > j.swingLimit && lengthSq(n) > 1e-8f) {
                j.swingActive = true;
                j.swingAxis = normalize(n);
                const float k = dot(j.swingAxis, applyInvInertia(A, j.swingAxis)) + dot(j.swingAxis, applyInvInertia(B, j.swingAxis));
                j.swingMass = k > 1e-9f ? 1.0f / k : 0.0f;
                j.swingBias = (angle - j.swingLimit) * (kJointBeta / h);
            }
        }
        // Opór stawu: średnia masa efektywna obrotu, impuls ograniczony friction * h.
        float kf = 0.0f;
        for (const Vec3& e : basis) kf += dot(e, applyInvInertia(A, e)) + dot(e, applyInvInertia(B, e));
        j.frictionMass = kf > 1e-9f ? 3.0f / kf : 0.0f;
        j.maxFriction = j.friction * h;
        j.frictionImpulse = {};
    }
}

// Jedna iteracja przegubu: impulsy, które zbliżają prędkości obu ciał do spełnienia więzów (kolejność w środku).
void PhysicsWorld::solveJoint(Joint& j) {
    RigidBody& A = bodies_[j.a];
    RigidBody& B = bodies_[j.b];
    auto applyAngular = [&](const Vec3& p) {
        if (A.isDynamic()) A.angularVelocity -= applyInvInertia(A, p);
        if (B.isDynamic()) B.angularVelocity += applyInvInertia(B, p);
    };
    // 1. Opór stawu (tarcie obrotu względnego, suma impulsów ograniczona).
    if (j.maxFriction > 0.0f) {
        const Vec3 dw = B.angularVelocity - A.angularVelocity;
        const Vec3 old = j.frictionImpulse;
        Vec3 total = old - dw * j.frictionMass;
        const float len = length(total);
        if (len > j.maxFriction) total = total * (j.maxFriction / len);
        j.frictionImpulse = total;
        applyAngular(total - old);
    }
    // 2. Stożek: impuls kątowy tylko "do środka" (suma <= 0).
    if (j.swingActive) {
        const float cdot = dot(B.angularVelocity - A.angularVelocity, j.swingAxis);
        float lambda = -(cdot + j.swingBias) * j.swingMass;
        const float old = j.swingImpulse;
        j.swingImpulse = std::min(old + lambda, 0.0f);
        lambda = j.swingImpulse - old;
        applyAngular(j.swingAxis * lambda);
    }
    if (!j.usesPoint) {
        for (int r = 0; r < j.rowCount; ++r) solveRow(j, j.rows[r]);
        return;
    }
    // 3. Punkt: prędkości punktów przegubu w obu ciałach mają być równe (plus korekta rozjechania).
    const Vec3 cdot = (B.linearVelocity + cross(B.angularVelocity, j.rB)) - (A.linearVelocity + cross(A.angularVelocity, j.rA));
    const Vec3 p = mulRows(j.kInv, -(cdot + j.bias));
    j.impulse += p;
    if (A.isDynamic()) {
        A.linearVelocity -= p * A.invMass;
        A.angularVelocity -= applyInvInertia(A, cross(j.rA, p));
    }
    if (B.isDynamic()) {
        B.linearVelocity += p * B.invMass;
        B.angularVelocity += applyInvInertia(B, cross(j.rB, p));
    }
    // 4. Wiersze zawiasu (oś, limit, silnik) - po punkcie: silnik obraca ciało wokół środka masy, a punkt
    // zaraz "przesuwa" ten obrót na oś zawiasu; w tej kolejności obie części szybciej się zgadzają.
    for (int r = 0; r < j.rowCount; ++r) solveRow(j, j.rows[r]);

}

// Iteracja wszystkich żywych przegubów.
void PhysicsWorld::solveJoints() {
    for (Joint& j : joints_) {
        if (j.alive) solveJoint(j);
    }
}
// Zerwanie przeciążonych przegubów. Reakcja = suma impulsów solvera z tego podkroku / h (siła liniowa
// i moment). Impulsy dotyczą ciała B; dla A mają przeciwne znaki, więc długość wektora jest ta sama.
// Sprawdzamy po rozwiązaniu, a przegub usuwamy przed korektą pozycji - ciała lecą dalej swobodnie.
void PhysicsWorld::updateJointBreaks(float h) {
    if (h <= 0.0f) return;
    bool anyBreakable = false;
    for (const Joint& j : joints_) {
        if (j.alive && (j.breakForce > 0.0f || j.breakTorque > 0.0f)) { anyBreakable = true; break; }
    }
    if (!anyBreakable) return;   // bez zerwalnych przegubów nie liczymy reakcji w każdym podkroku
    brokenJoints_.clear();
    for (size_t k = 0; k < joints_.size(); ++k) {
        Joint& j = joints_[k];
        if (!j.alive || (j.breakForce <= 0.0f && j.breakTorque <= 0.0f)) continue;
        Vec3 linear{}, angular{};
        if (j.usesPoint) {
            linear += j.impulse;
            angular += cross(j.rB, j.impulse);
        }
        for (int r = 0; r < j.rowCount; ++r) {
            linear += j.rows[r].n * j.rows[r].impulse;
            angular += j.rows[r].angB * j.rows[r].impulse;
        }
        if (j.swingImpulse != 0.0f) angular += j.swingAxis * j.swingImpulse;
        angular += j.frictionImpulse;
        j.reactionForce = length(linear) * (1.0f / h);
        j.reactionTorque = length(angular) * (1.0f / h);
        const bool overloaded = (j.breakForce > 0.0f && j.reactionForce > j.breakForce) ||
                                (j.breakTorque > 0.0f && j.reactionTorque > j.breakTorque);
        if (!overloaded) continue;
        const RigidBody& A = bodies_[j.a];
        jointBreakEvents_.push_back({static_cast<JointId>(k), j.a, j.b,
                                     A.position + rotateVector(A.orientation, j.localA), j.reactionForce, j.reactionTorque});
        brokenJoints_.push_back(static_cast<JointId>(k));
    }
    for (JointId id : brokenJoints_) destroyJoint(id);
}

// Po całkowaniu przeguby mogą się trochę rozjechać - dosuwamy środki ciał (bez obrotu), w proporcji do mas.
void PhysicsWorld::correctJoints() {
    for (const Joint& j : joints_) {
        if (!j.alive) continue;
        if (j.type == JointType::Distance && j.frequencyHz <= 0.0f) {
            // Pręt / napięta lina: dosunięcie wzdłuż odcinka do właściwej długości (lina - tylko gdy za długa).
            RigidBody& A = bodies_[j.a];
            RigidBody& B = bodies_[j.b];
            const float wA = A.isDynamic() ? A.invMass : 0.0f, wB = B.isDynamic() ? B.invMass : 0.0f;
            if (wA + wB <= 0.0f) continue;
            const Vec3 d = (B.position + rotateVector(B.orientation, j.localB)) - (A.position + rotateVector(A.orientation, j.localA));
            const float len = length(d);
            if (len < 1e-6f) continue;
            float C = len - j.length;
            if (j.rope && C < 0.0f) continue;
            const Vec3 corr = d * (C / len * 0.8f);
            A.position += corr * (wA / (wA + wB));
            B.position -= corr * (wB / (wA + wB));
            continue;
        }
        if (!j.usesPoint) continue;
        RigidBody& A = bodies_[j.a];
        RigidBody& B = bodies_[j.b];
        const float wA = A.isDynamic() ? A.invMass : 0.0f;
        const float wB = B.isDynamic() ? B.invMass : 0.0f;
        if (wA + wB <= 0.0f) continue;
        const Vec3 error = (B.position + rotateVector(B.orientation, j.localB)) - (A.position + rotateVector(A.orientation, j.localA));
        A.position += error * (0.5f * wA / (wA + wB));
        B.position -= error * (0.5f * wB / (wA + wB));
    }
}

// --- Wiersze ograniczeń: zawias, suwak, dystans ---

PhysicsWorld::Row PhysicsWorld::makeRow(const Joint& j, const Vec3& n, const Vec3& rA, const Vec3& rB, const Vec3& u, float bias) const {
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    Row r;
    r.n = n;
    r.angA = cross(rA, n) + u;
    r.angB = cross(rB, n) + u;
    const float invMass = (A.isDynamic() ? A.invMass : 0.0f) + (B.isDynamic() ? B.invMass : 0.0f);
    const float k = invMass * lengthSq(n) + dot(r.angA, applyInvInertia(A, r.angA)) + dot(r.angB, applyInvInertia(B, r.angB));
    r.mass = k > 1e-9f ? 1.0f / k : 0.0f;
    r.bias = bias;
    return r;
}

// Kąt zawiasu: obrót wektora odniesienia B względem wektora odniesienia A wokół osi (atan2 - pełny zakres).
float PhysicsWorld::hingeAngle(const Joint& j) const {
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    const Vec3 axis = rotateVector(A.orientation, j.axisA);
    const Vec3 ra = rotateVector(A.orientation, j.refA), rb = rotateVector(B.orientation, j.refB);
    return std::atan2(dot(cross(ra, rb), axis), dot(ra, rb));
}

// Limit (kąt zawiasu albo przesunięcie suwaka) "na zapas". Dla każdej granicy liczymy odstęp g = odległość
// do granicy (g >= 0 w zakresie) i wiersz w kierunku, w którym odstęp ROŚNIE. Wiersz z impulsem >= 0
// pilnuje prędkości zmiany odstępu >= -bias:
//   g >= 0 - bias = g / h: w jednym kroku można dojść dokładnie do granicy, ani trochę dalej (bez tego szybkie
//            drzwi przeskakiwały limit i odbijały się),
//   g < 0  - granica przekroczona: bias = beta * g / h, łagodny powrót (Baumgarte).
// Wiersz włącza się już w odległości margin od granicy (wcześniej nie ma potrzeby go liczyć).
template <class AddFn>
void PhysicsWorld::addLimitRows(const Joint& j, float value, const Vec3& n, const Vec3& rA, const Vec3& rB, const Vec3& u,
                                float h, AddFn&& add) const {
    const float margin = 0.1f * (j.upper - j.lower) + 0.05f;
    auto bias = [&](float g) { return g >= 0.0f ? g / h : g * (kJointBeta / h); };
    const float gLower = value - j.lower;   // rośnie, gdy wartość rośnie
    if (gLower < margin) {
        Row r = makeRow(j, n, rA, rB, u, bias(gLower));
        r.lower = 0.0f;
        add(r);
    }
    const float gUpper = j.upper - value;   // rośnie, gdy wartość maleje - kierunek odwrócony
    if (gUpper < margin) {
        Row r = makeRow(j, -1.0f * n, rA, rB, -1.0f * u, bias(gUpper));
        r.lower = 0.0f;
        add(r);
    }
}

// Przygotowanie wierszy przegubu na podkrok. Wiersz = jedno ograniczenie jednego kierunku (kierunek liniowy n, ramiona
// kątowe, masa efektywna, bias Baumgarte'a - korekta rozjechania, granice impulsu). Zawias blokuje 2 osie obrotu,
// suwak 2 kierunki ruchu i obrót, limit i silnik to kolejne wiersze; więcej w opisach rodzajów niżej.
void PhysicsWorld::prepareJointRows(Joint& j, float h) {
    j.rowCount = 0;
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    const float beta = kJointBeta / h;
    auto add = [&](const Row& r) { if (j.rowCount < 8) j.rows[j.rowCount++] = r; };
    const Vec3 axis = rotateVector(A.orientation, j.axisA);
    Vec3 t1, t2;
    tangentBasis(axis, t1, t2);

    switch (j.type) {
    case JointType::Ball:
        break;
    case JointType::Hinge: {
        // Oś B ma się pokrywać z osią A: obrót względny tylko wokół osi - wokół t1 i t2 zablokowany.
        // Rozjechanie osi (mały wektor obrotu) = cross(osA, osB) - korekta jak w punkcie (Baumgarte).
        const Vec3 err = cross(axis, rotateVector(B.orientation, j.axisB));
        add(makeRow(j, {}, {}, {}, t1, dot(err, t1) * beta));
        add(makeRow(j, {}, {}, {}, t2, dot(err, t2) * beta));
        if (j.enableLimit) addLimitRows(j, hingeAngle(j), {}, {}, {}, axis, h, add);
        if (j.enableMotor) {
            Row r = makeRow(j, {}, {}, {}, axis, -j.motorSpeed);   // cel: prędkość kątowa względna = motorSpeed
            r.lower = -j.maxMotorForce * h;
            r.upper = j.maxMotorForce * h;
            add(r);
        }
        break;
    }
    case JointType::Slider: {
        // Obrót zablokowany (3 wiersze kątowe): błąd = obrót B względem A minus obrót z chwili tworzenia.
        Quaternion q = multiply(multiply(B.orientation, conjugateQ(A.orientation)), conjugateQ(j.relRest));
        if (q.w < 0.0f) q = {-q.x, -q.y, -q.z, -q.w};
        const Vec3 rotErr{2.0f * q.x, 2.0f * q.y, 2.0f * q.z};
        for (const Vec3& e : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) add(makeRow(j, {}, {}, {}, e, dot(rotErr, e) * beta));
        // Ruch tylko wzdłuż osi: punkt B nie może odjechać od osi (w kierunkach t1, t2). Ramię A sięga do
        // punktu na B (rA + d), bo to tam działa ograniczenie.
        const Vec3 d = (B.position + j.rB) - (A.position + j.rA);
        const Vec3 rA = j.rA + d;
        add(makeRow(j, t1, rA, j.rB, {}, dot(d, t1) * beta));
        add(makeRow(j, t2, rA, j.rB, {}, dot(d, t2) * beta));
        const float x = dot(d, axis);
        if (j.enableLimit) addLimitRows(j, x, axis, rA, j.rB, {}, h, add);
        if (j.enableMotor) {
            Row r = makeRow(j, axis, rA, j.rB, {}, -j.motorSpeed);
            r.lower = -j.maxMotorForce * h;
            r.upper = j.maxMotorForce * h;
            add(r);
        }
        break;
    }
    case JointType::Distance: {
        const Vec3 d = (B.position + j.rB) - (A.position + j.rA);
        const float len = length(d);
        const Vec3 n = len > 1e-6f ? d * (1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
        const float C = len - j.length;
        if (j.rope && C < 0.0f) break;   // luźna lina nie działa
        Row r = makeRow(j, n, j.rA, j.rB, {}, C * beta);
        if (j.rope) r.upper = 0.0f;      // lina tylko ciągnie (impuls ujemny = przyciąganie B do A)
        if (j.frequencyHz > 0.0f && r.mass > 0.0f) {
            // Sprężyna jako miękkie ograniczenie: sztywność k i tłumienie c z częstotliwości i współczynnika
            // tłumienia dla masy efektywnej; gamma "rozmiękcza" wiersz, bias ciągnie do długości spoczynkowej.
            // Stabilne także przy dużej sztywności (w przeciwieństwie do jawnej siły F = -k x).
            const float omega = 2.0f * 3.14159265f * j.frequencyHz;
            const float k = r.mass * omega * omega;
            const float c = 2.0f * r.mass * j.dampingRatio * omega;
            const float gamma = 1.0f / (h * (c + h * k));
            r.gamma = gamma;
            r.bias = C * h * k * gamma;
            r.mass = 1.0f / (1.0f / r.mass + gamma);
        }
        add(r);
        break;
    }
    }
}

// Rozwiązanie wiersza (impulsy sekwencyjne): prędkość względna wzdłuż wiersza cdot ma być równa -bias; impuls
// lambda = -(cdot + bias + gamma*suma) * masa, a suma impulsów zostaje w [lower, upper] (np. limit tylko pcha,
// lina tylko ciągnie). Ciała dostają lambda z przeciwnymi znakami.
void PhysicsWorld::solveRow(Joint& j, Row& r) {
    RigidBody& A = bodies_[j.a];
    RigidBody& B = bodies_[j.b];
    const float cdot = dot(r.n, B.linearVelocity - A.linearVelocity) + dot(r.angB, B.angularVelocity) - dot(r.angA, A.angularVelocity);
    float lambda = -(cdot + r.bias + r.gamma * r.impulse) * r.mass;
    const float old = r.impulse;
    r.impulse = std::clamp(old + lambda, r.lower, r.upper);
    lambda = r.impulse - old;
    if (A.isDynamic()) {
        A.linearVelocity -= r.n * (lambda * A.invMass);
        A.angularVelocity -= applyInvInertia(A, r.angA * lambda);
    }
    if (B.isDynamic()) {
        B.linearVelocity += r.n * (lambda * B.invMass);
        B.angularVelocity += applyInvInertia(B, r.angB * lambda);
    }
}

float PhysicsWorld::jointPosition(JointId id) const {
    if (!validJoint(id)) return 0.0f;
    const Joint& j = joints_[id];
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    const Vec3 d = (B.position + rotateVector(B.orientation, j.localB)) - (A.position + rotateVector(A.orientation, j.localA));
    switch (j.type) {
    case JointType::Hinge: return hingeAngle(j);
    case JointType::Slider: return dot(d, rotateVector(A.orientation, j.axisA));
    case JointType::Distance: return length(d);
    case JointType::Ball: return length(d);
    }
    return 0.0f;
}

void PhysicsWorld::setJointMotor(JointId id, bool enabled, float speed, float maxForce) {
    if (!validJoint(id)) return;
    Joint& j = joints_[id];
    j.enableMotor = enabled;
    j.motorSpeed = speed;
    j.maxMotorForce = maxForce;
    wake(j.a);
    wake(j.b);
}

// =====================================================================================
// Zapytania
// =====================================================================================


RaycastHit PhysicsWorld::raycast(const Vec3& origin, const Vec3& direction, float maxDistance, uint32_t mask,
                                 bool includeTerrain, BodyId ignore) const {
    RaycastHit best;
    const float len = length(direction);
    if (len < 1e-6f) return best;
    const Vec3 d = direction * (1.0f / len);
    best.distance = maxDistance;
    auto consider = [&](float t, BodyId id, const Vec3& normal) {
        if (t < 0.0f || t >= best.distance) return;
        best.hit = true;
        best.distance = t;
        best.body = id;
        best.point = origin + d * t;
        best.normal = normal;
    };
    tree_.raycast(origin, d, best.distance, [&](int bodyIndex, float) {
        const size_t i = static_cast<size_t>(bodyIndex);
        const RigidBody& b = bodies_[i];
        if (!b.alive || b.isTrigger || (b.layer & mask) == 0u || static_cast<BodyId>(i) == ignore) return best.distance;
        float t = 0.0f;
        Vec3 n;
        if (rayShape(instance(b), origin, d, best.distance, t, n)) consider(t, static_cast<BodyId>(i), n);
        return best.distance;
    });
    if (includeTerrain && terrain_) {
        // Teren: marsz co ~1 jednostkę (krótszy dla krótkich promieni), potem bisekcja przejścia pod powierzchnię.
        // Równe kroki z ostatnią próbką DOKŁADNIE na końcu promienia. Dawniej krok był stały (0,25) i reszta krótsza
        // niż pół kroku nie była sprawdzana: promień koła auta (0,78) kończył marsz na 0,75, a ziemia na 0,76 była
        // "niewidoczna" - koło co kilka klatek traciło kontakt.
        const float stepLen = std::clamp(best.distance / 256.0f, 0.25f, 1.0f);
        const int steps = std::max(1, static_cast<int>(std::ceil(best.distance / stepLen)));
        const float maxT = best.distance;
        float prev = 0.0f;
        for (int k = 1; k <= steps; ++k) {
            const float tt = maxT * static_cast<float>(k) / static_cast<float>(steps);
            const Vec3 p = origin + d * tt;
            if (p.y > terrain_(p.x, p.z)) {
                prev = tt;
                continue;
            }
            float lo = prev, hi = tt;
            for (int it = 0; it < 12; ++it) {
                const float mid = (lo + hi) * 0.5f;
                const Vec3 q = origin + d * mid;
                (q.y > terrain_(q.x, q.z) ? lo : hi) = mid;
            }
            const Vec3 hitPoint = origin + d * hi;
            consider(hi, kTerrainBody, terrainNormal(terrain_, hitPoint.x, hitPoint.z));
            break;
        }
    }
    if (!best.hit) best.distance = 0.0f;
    return best;
}

// Rzut kształtu po świecie: faza szeroka - AABB całej drogi (start + koniec) kontra AABB ciał, wąska -
// castShape dla każdego kandydata; zostaje najbliższe trafienie. Kandydaci za najbliższym trafieniem są
// sprawdzani na krótszej drodze (do tego trafienia), więc dalsze ciała kosztują mniej.
ShapeCastHit PhysicsWorld::shapeCast(const Shape& shape, const Vec3& position, const Quaternion& orientation,
                                     const Vec3& motion, uint32_t mask, BodyId ignore, bool includeTerrain) const {
    ShapeCastHit best;
    const ShapeInstance start{&shape, position, orientation};
    const float len = length(motion);
    Vec3 lo, hi, lo2, hi2;
    shapeAabb(start, lo, hi);
    shapeAabb({&shape, position + motion, orientation}, lo2, hi2);
    lo = {std::min(lo.x, lo2.x), std::min(lo.y, lo2.y), std::min(lo.z, lo2.z)};
    hi = {std::max(hi.x, hi2.x), std::max(hi.y, hi2.y), std::max(hi.z, hi2.z)};
    auto consider = [&](const CastResult& r, BodyId id, float scale) {
        // Start w przeszkodzie, ale ruch od niej oddala - nie blokuje (inaczej nie dałoby się z niej wyjść).
        if (r.startOverlap && dot(motion, r.normal) >= 0.0f) return;
        const float f = r.fraction * scale;
        if (best.hit && f >= best.fraction) return;
        best.hit = true;
        best.body = id;
        best.fraction = f;
        best.distance = f * len;
        best.point = r.point;
        best.normal = r.normal;
        best.startOverlap = r.startOverlap;
    };
    forEachCandidate(lo, hi, [&](size_t i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || b.isTrigger || static_cast<BodyId>(i) == ignore || (b.layer & mask) == 0u) return;
        Vec3 blo, bhi;
        bodyAabb(b, blo, bhi);
        if (blo.x > hi.x || bhi.x < lo.x || blo.y > hi.y || bhi.y < lo.y || blo.z > hi.z || bhi.z < lo.z) return;
        const float scale = best.hit ? best.fraction : 1.0f;
        CastResult r;
        if (castShape(start, motion * scale, instance(b), r)) consider(r, static_cast<BodyId>(i), scale);
    });
    if (includeTerrain && terrain_) {
        const float scale = best.hit ? best.fraction : 1.0f;
        CastResult r;
        if (castShapeTerrain(start, motion * scale, terrain_, r)) consider(r, kTerrainBody, scale);
    }
    return best;
}

// =====================================================================================
// Wyzwalacze
// =====================================================================================

// Porównanie par (wyzwalacz, ciało) z tego kroku z poprzednim: nowe = wejście, brakujące = wyjście.
// Obie listy posortowane - wystarczy jedno przejście jak przy scalaniu.
void PhysicsWorld::updateTriggerEvents() {
    std::sort(newTriggerPairs_.begin(), newTriggerPairs_.end());
    newTriggerPairs_.erase(std::unique(newTriggerPairs_.begin(), newTriggerPairs_.end()), newTriggerPairs_.end());
    size_t i = 0, j = 0;
    while (i < triggerPairs_.size() || j < newTriggerPairs_.size()) {
        if (j == newTriggerPairs_.size() || (i < triggerPairs_.size() && triggerPairs_[i] < newTriggerPairs_[j])) {
            if (valid(triggerPairs_[i].first)) triggerEvents_.push_back({triggerPairs_[i].first, triggerPairs_[i].second, false});
            ++i;
        } else if (i == triggerPairs_.size() || newTriggerPairs_[j] < triggerPairs_[i]) {
            triggerEvents_.push_back({newTriggerPairs_[j].first, newTriggerPairs_[j].second, true});
            ++j;
        } else {
            ++i;
            ++j;
        }
    }
    triggerPairs_ = newTriggerPairs_;
}

std::vector<BodyId> PhysicsWorld::triggerOverlaps(BodyId trigger) const {
    std::vector<BodyId> out;
    for (const auto& p : triggerPairs_) {
        if (p.first == trigger && valid(p.second)) out.push_back(p.second);
    }
    return out;
}

// =====================================================================================
// Woda: wypór i opór
// =====================================================================================

int PhysicsWorld::addWater(const WaterVolume& water) {
    waters_.push_back(water);
    return static_cast<int>(waters_.size()) - 1;
}

float PhysicsWorld::shapeVolume(const Shape& s) { return convexVolume(s); }

namespace {
// Punkty próbek wewnątrz kształtu (siatka 5x5x5 w prostopadłościanie otaczającym, tylko te w środku) -
// każdy reprezentuje tę samą część objętości. Część zanurzona = część próbek pod powierzchnią wody.
// Punkt p (układ kształtu) wewnątrz bryły.
bool insideShape(const Shape& s, const Vec3& p) {
    switch (s.type) {
    case ShapeType::Sphere: return lengthSq(p) <= s.radius * s.radius;
    case ShapeType::Capsule: {
        const float y = std::clamp(p.y, -s.halfHeight, s.halfHeight);
        return lengthSq(Vec3{p.x, p.y - y, p.z}) <= s.radius * s.radius;
    }
    case ShapeType::Box:
        return std::abs(p.x) <= s.halfExtents.x && std::abs(p.y) <= s.halfExtents.y && std::abs(p.z) <= s.halfExtents.z;
    case ShapeType::Convex: return s.hull && s.hull->contains(p);
    case ShapeType::Compound:
        if (!s.compound) return false;
        for (const auto& ch : s.compound->children()) {
            if (insideShape(ch.shape, rotateVector(conjugateQ(ch.orientation), p - ch.position))) return true;
        }
        return false;
    case ShapeType::Mesh: return false;
    }
    return false;
}

// Punkty próbne kształtu (siatka 5x5x5 w AABB, tylko wewnątrz kształtu) - wypór dla kształtów bez wzoru: część
// zanurzona = ułamek punktów pod wodą.
const std::vector<Vec3>& shapeSamples(const Shape& s) {
    thread_local std::vector<Vec3> samples;
    samples.clear();
    Vec3 lo, hi;
    shapeAabb({&s, {}, {0.0f, 0.0f, 0.0f, 1.0f}}, lo, hi);
    constexpr int kN = 5;
    for (int i = 0; i < kN; ++i) {
        for (int j = 0; j < kN; ++j) {
            for (int k = 0; k < kN; ++k) {
                const Vec3 p{lo.x + (hi.x - lo.x) * (i + 0.5f) / kN, lo.y + (hi.y - lo.y) * (j + 0.5f) / kN,
                             lo.z + (hi.z - lo.z) * (k + 0.5f) / kN};
                if (insideShape(s, p)) samples.push_back(p);
            }
        }
    }
    return samples;
}
} // namespace

// Analityczne zanurzenie dla kuli i pudła - dokładna objętość i środek części pod płaszczyzną wody
// (próbkowanie 5x5x5 dawało skokowe zanurzenie i zgrubny środek wyporu). Działa, gdy całe ciało mieści się
// w obszarze XZ wody i nie sięga poniżej jej dna; inaczej wołający używa próbek.
namespace {
constexpr float kPi = 3.14159265f;

// Część wypukłej bryły pod płaszczyzną y = level: objętość i środek masy z twierdzenia o dywergencji
// (suma zorientowanych czworościanów od początku układu). Wszystkie ściany muszą mieć normalne na zewnątrz.
struct Polyhedron {
    float volume6 = 0.0f;
    Vec3 centroidSum{};
    // Objętość i środek bryły z trójkątów ściany: każdy trójkąt z początkiem układu tworzy czworościan o objętości
    // dot(a, b x c) / 6 (ze znakiem), a jego środek to (a + b + c) / 4 - sumujemy oba.
    void addTriangle(const Vec3& a, const Vec3& b, const Vec3& c) {
        const float d = dot(a, cross(b, c));
        volume6 += d;
        centroidSum += (a + b + c) * d;
    }
    // Ściana (wielokąt wypukły) z normalną na zewnątrz - dzielona na wachlarz trójkątów.
    void addFace(const Vec3* p, int n, const Vec3& outward) {
        for (int i = 1; i + 1 < n; ++i) {
            const Vec3 nrm = cross(p[i] - p[0], p[i + 1] - p[0]);
            if (dot(nrm, outward) >= 0.0f) addTriangle(p[0], p[i], p[i + 1]);
            else addTriangle(p[0], p[i + 1], p[i]);
        }
    }
};

// Część wielokąta pod poziomem wody (obcinanie Sutherlanda-Hodgmana płaszczyzną y = level).
bool clipBelow(const Vec3* in, int n, float level, Vec3* out, int& outN) {
    outN = 0;
    for (int i = 0; i < n; ++i) {
        const Vec3& a = in[i];
        const Vec3& b = in[(i + 1) % n];
        const bool ina = a.y <= level, inb = b.y <= level;
        if (ina && outN < 16) out[outN++] = a;
        if (ina != inb && outN < 16) {
            const float t = (level - a.y) / (b.y - a.y);
            out[outN++] = a + (b - a) * t;
        }
    }
    return outN >= 3;
}

// Dokładna zanurzona część kuli (wzór na czaszę kulistą) i pudła (obcięte ściany + przekrój na poziomie wody -
// objętość i środek wyporu z czworościanów). Inne kształty - false (wtedy punkty próbne).
bool analyticSubmerged(const RigidBody& b, const WaterVolume& w, float& fraction, Vec3& center) {
    if (b.shape.type == ShapeType::Sphere) {
        const float r = b.shape.radius;
        if (r <= 1e-6f) return false;
        const float c = b.position.y - w.level;   // środek kuli nad wodą (ujemny = pod)
        if (c >= r) { fraction = 0.0f; center = {}; return true; }
        if (c <= -r) { fraction = 1.0f; center = b.position; return true; }
        const float h = r - c;   // wysokość zanurzonej czaszy
        const float volume = kPi * h * h * (3.0f * r - h) / 3.0f;
        const float total = 4.0f * kPi * r * r * r / 3.0f;
        // Moment czaszy względem środka kuli: całka t * pi(R^2 - t^2) dt od -R do -c.
        const float moment = kPi * (0.5f * r * r * c * c - 0.25f * c * c * c * c - 0.25f * r * r * r * r);
        fraction = volume / total;
        center = {b.position.x, b.position.y + moment / volume, b.position.z};
        return true;
    }
    if (b.shape.type != ShapeType::Box) return false;
    const Vec3 h = b.shape.halfExtents;
    if (h.x <= 1e-6f || h.y <= 1e-6f || h.z <= 1e-6f) return false;
    Vec3 corner[8];
    for (int i = 0; i < 8; ++i) {
        const Vec3 local{(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z};
        corner[i] = b.position + rotateVector(b.orientation, local);
    }
    // Indeksy jak bity: 0 = x, 1 = y, 2 = z. Kolejność ścian daje normalną na zewnątrz.
    static constexpr int kFaces[6][4] = {{0, 4, 6, 2}, {1, 3, 7, 5}, {0, 1, 5, 4},
                                          {2, 6, 7, 3}, {0, 2, 3, 1}, {4, 5, 7, 6}};
    static constexpr Vec3 kLocalNormals[6] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    Polyhedron poly;
    for (int f = 0; f < 6; ++f) {
        Vec3 in[4] = {corner[kFaces[f][0]], corner[kFaces[f][1]], corner[kFaces[f][2]], corner[kFaces[f][3]]};
        Vec3 out[16];
        int n = 0;
        if (clipBelow(in, 4, w.level, out, n)) poly.addFace(out, n, rotateVector(b.orientation, kLocalNormals[f]));
    }
    // Część płaszczyzny wody wewnątrz pudła: przecięcia 12 krawędzi, uporządkowane po kącie w XZ.
    Vec3 cap[12];
    int capN = 0;
    for (int i = 0; i < 8; ++i) {
        for (int bit = 1; bit < 8; bit <<= 1) {
            if (i & bit) continue;
            const Vec3& a = corner[i];
            const Vec3& c = corner[i | bit];
            if ((a.y - w.level) * (c.y - w.level) >= 0.0f) continue;
            const float t = (w.level - a.y) / (c.y - a.y);
            const Vec3 p = a + (c - a) * t;
            bool duplicate = false;
            for (int k = 0; k < capN; ++k) duplicate |= lengthSq(cap[k] - p) < 1e-8f;
            if (!duplicate && capN < 12) cap[capN++] = p;
        }
    }
    if (capN >= 3) {
        Vec3 mid{};
        for (int i = 0; i < capN; ++i) mid += cap[i];
        mid = mid * (1.0f / static_cast<float>(capN));
        std::sort(cap, cap + capN, [&](const Vec3& a, const Vec3& c) {
            return std::atan2(a.z - mid.z, a.x - mid.x) < std::atan2(c.z - mid.z, c.x - mid.x);
        });
        // Normalna +Y (woda jest pod płaszczyzną) - w razie potrzeby odwracamy kolejność.
        Vec3 n = cross(cap[1] - cap[0], cap[2] - cap[0]);
        if (n.y < 0.0f) std::reverse(cap, cap + capN);
        poly.addFace(cap, capN, {0.0f, 1.0f, 0.0f});
    }
    if (std::abs(poly.volume6) < 1e-9f) {
        fraction = 0.0f;
        center = {};
        return true;
    }
    const float volume = poly.volume6 / 6.0f;
    const float total = 8.0f * h.x * h.y * h.z;
    fraction = std::clamp(volume / total, 0.0f, 1.0f);
    center = poly.centroidSum * (1.0f / (4.0f * poly.volume6));
    return true;
}
} // namespace

// Ułamek objętości ciała pod wodą i środek wyporu (tam przykładamy siłę wyporu - dlatego łódź się prostuje).
void PhysicsWorld::submergedPart(const RigidBody& b, float& fraction, Vec3& center) const {
    fraction = 0.0f;
    center = {};
    // Analitycznie tylko dla jednej wody, gdy ciało w całości mieści się nad jej dnem i w obszarze XZ.
    if (waters_.size() == 1) {
        const WaterVolume& w = waters_[0];
        Vec3 lo, hi;
        shapeAabb(instance(b), lo, hi);
        if (lo.x > w.min.x && hi.x < w.max.x && lo.z > w.min.z && hi.z < w.max.z && lo.y > w.min.y &&
            analyticSubmerged(b, w, fraction, center)) {
            return;
        }
    }
    const auto& samples = shapeSamples(b.shape);
    if (samples.empty()) return;
    int under = 0;
    for (const Vec3& local : samples) {
        const Vec3 p = b.position + rotateVector(b.orientation, local);
        for (const WaterVolume& w : waters_) {
            if (p.y < w.level && p.y > w.min.y && p.x > w.min.x && p.x < w.max.x && p.z > w.min.z && p.z < w.max.z) {
                ++under;
                center += p;
                break;
            }
        }
    }
    if (under == 0) return;
    fraction = static_cast<float>(under) / static_cast<float>(samples.size());
    center = center * (1.0f / static_cast<float>(under));
}

float PhysicsWorld::submergedFraction(BodyId id) const {
    if (!valid(id)) return 0.0f;
    float f;
    Vec3 c;
    submergedPart(bodies_[id], f, c);
    return f;
}

// Prawo Archimedesa: siła wyporu = ciężar wypartej wody, w górę, przyłożona w środku zanurzonej części
// (nie w środku masy - dlatego przechylona skrzynia dostaje moment prostujący). Opór: prędkość względem
// nurtu maleje proporcjonalnie do zanurzenia. Ciało wpadające do wody się budzi.
void PhysicsWorld::applyBuoyancy(float h) {
    const float g = length(gravity_);
    const Vec3 up = g > 1e-6f ? gravity_ * (-1.0f / g) : Vec3{0.0f, 1.0f, 0.0f};
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.isTrigger) continue;
        // Szybkie odrzucenie: ciało daleko od każdej wody nie potrzebuje próbek/zanurzenia.
        Vec3 lo, hi;
        shapeAabb(instance(b), lo, hi);
        bool nearWater = false;
        for (const WaterVolume& w : waters_) {
            if (hi.x > w.min.x && lo.x < w.max.x && hi.z > w.min.z && lo.z < w.max.z &&
                lo.y < w.level && hi.y > w.min.y) {
                nearWater = true;
                break;
            }
        }
        if (!nearWater) continue;
        float fraction;
        Vec3 center;
        submergedPart(b, fraction, center);
        if (fraction <= 0.0f) continue;
        // Gęstość i nurt pierwszej wody, w której jest środek zanurzonej części.
        const WaterVolume* water = &waters_.front();
        for (const WaterVolume& w : waters_) {
            if (center.x > w.min.x && center.x < w.max.x && center.z > w.min.z && center.z < w.max.z) {
                water = &w;
                break;
            }
        }
        if (b.sleeping) {
            if (fraction > 0.999f || lengthSq(water->current) < 1e-6f) continue;   // spokojnie unosi się - niech śpi
            wake(static_cast<BodyId>(i));
        }
        const float buoyancy = water->density * g * shapeVolume(b.shape) * fraction;
        const Vec3 impulse = up * (buoyancy * h);
        b.linearVelocity += impulse * b.invMass;
        b.angularVelocity += applyInvInertia(b, cross(center - b.position, impulse));
        const float drag = std::min(1.0f, water->linearDrag * fraction * h);
        b.linearVelocity -= (b.linearVelocity - water->current) * drag;
        b.angularVelocity = b.angularVelocity * (1.0f - std::min(1.0f, water->angularDrag * fraction * h));
    }
}

std::vector<ContactInfo> PhysicsWorld::contactInfos() const {
    std::vector<ContactInfo> out;
    for (const SolverContact& c : previousContacts_) {
        for (int i = 0; i < c.pointCount; ++i) {
            const SolverPoint& p = c.points[i];
            out.push_back({c.a, c.b, p.position, c.normal, p.depth, p.normalImpulse});
        }
    }
    return out;
}

std::vector<JointInfo> PhysicsWorld::jointInfos() const {
    std::vector<JointInfo> out;
    for (const Joint& j : joints_) {
        if (!j.alive) continue;
        const RigidBody& A = bodies_[j.a];
        const RigidBody& B = bodies_[j.b];
        out.push_back({j.a, j.b, A.position + rotateVector(A.orientation, j.localA), B.position + rotateVector(B.orientation, j.localB),
                       j.type, rotateVector(A.orientation, j.axisA)});
    }
    return out;
}

// Wyspy liczone od nowa (union-find po kontaktach i przegubach ostatniego kroku) - dla debugera, bez
// zmiany stanu świata.
std::vector<int> PhysicsWorld::islandIds() const {
    const int n = static_cast<int>(bodies_.size());
    std::vector<int> parent(n);
    for (int i = 0; i < n; ++i) parent[i] = i;
    auto root = [&](int i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    auto link = [&](BodyId a, BodyId b) {
        if (a < 0 || b < 0 || !bodies_[a].isDynamic() || !bodies_[b].isDynamic()) return;
        const int ra = root(a), rb = root(b);
        if (ra != rb) parent[ra] = rb;
    };
    for (const SolverContact& c : previousContacts_) link(c.a, c.b);
    for (const Joint& j : joints_) {
        if (j.alive) link(j.a, j.b);
    }
    std::vector<int> out(n, -1);
    for (int i = 0; i < n; ++i) {
        if (bodies_[i].alive && bodies_[i].isDynamic()) out[i] = root(i);
    }
    return out;
}

// Rzut kuli wzdłuż `motion` - pierwsze trafienie (np. kamera za postacią nie wchodzi w ściany).
ShapeCastHit PhysicsWorld::sphereCast(const Vec3& from, float radius, const Vec3& motion, uint32_t mask,
                                      bool includeTerrain) const {
    const Shape sphere = Shape::sphere(radius);
    return shapeCast(sphere, from, {0.0f, 0.0f, 0.0f, 1.0f}, motion, mask, kInvalidBody, includeTerrain);
}

std::vector<Penetration> PhysicsWorld::penetrations(const Shape& shape, const Vec3& position, const Quaternion& orientation,
                                                    uint32_t mask, BodyId ignore, bool includeTerrain) const {
    std::vector<Penetration> out;
    const ShapeInstance probe{&shape, position, orientation};
    Vec3 lo, hi;
    shapeAabb(probe, lo, hi);
    Manifold m;
    auto deepest = [](const Manifold& mm) {
        float d = 0.0f;
        for (int i = 0; i < mm.count; ++i) d = std::max(d, mm.points[i].depth);
        return d;
    };
    forEachCandidate(lo, hi, [&](size_t i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || b.isTrigger || static_cast<BodyId>(i) == ignore || (b.layer & mask) == 0u) return;
        Vec3 blo, bhi;
        bodyAabb(b, blo, bhi);
        if (blo.x > hi.x || bhi.x < lo.x || blo.y > hi.y || bhi.y < lo.y || blo.z > hi.z || bhi.z < lo.z) return;
        if (collideShapes(probe, instance(b), m)) out.push_back({static_cast<BodyId>(i), -m.normal, deepest(m)});
    });
    if (includeTerrain && terrain_ && collideTerrain(probe, terrain_, m)) out.push_back({kTerrainBody, -m.normal, deepest(m)});
    return out;
}

std::vector<BodyId> PhysicsWorld::overlapSphere(const Vec3& center, float radius, uint32_t mask) const {
    std::vector<BodyId> out;
    const Shape probe = Shape::sphere(radius);
    const ShapeInstance probeInst{&probe, center, {0.0f, 0.0f, 0.0f, 1.0f}};
    Manifold m;
    const Vec3 lo = center - Vec3{radius, radius, radius}, hi = center + Vec3{radius, radius, radius};
    forEachCandidate(lo, hi, [&](size_t i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || b.isTrigger || (b.layer & mask) == 0u) return;
        if (collideShapes(probeInst, instance(b), m)) out.push_back(static_cast<BodyId>(i));
    });
    return out;
}

// Macierz obrotu z kwaternionu i kąty dla R = Rz(z) * Ry(y) * Rx(x) (kolejność TransformComponent):
// R[2][0] = -sin(y), R[2][1] / R[2][2] = tg(x), R[1][0] / R[0][0] = tg(z).
Vec3 quaternionToEuler(const Quaternion& qIn) {
    const Quaternion q = normalize(qIn);
    const float r00 = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
    const float r10 = 2.0f * (q.x * q.y + q.z * q.w);
    const float r20 = 2.0f * (q.x * q.z - q.y * q.w);
    const float r21 = 2.0f * (q.y * q.z + q.x * q.w);
    const float r22 = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    const float sy = std::clamp(-r20, -1.0f, 1.0f);
    const float y = std::asin(sy);
    if (std::abs(sy) > 0.9999f) {
        // Blokada przegubu (y = +-90 st.): x i z opisują ten sam obrót - przyjmujemy z = 0.
        const float r01 = 2.0f * (q.x * q.y - q.z * q.w);
        const float r11 = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);
        return {std::atan2(-r01, r11), y, 0.0f};
    }
    return {std::atan2(r21, r22), y, std::atan2(r10, r00)};
}

} // namespace engine3d::physics
