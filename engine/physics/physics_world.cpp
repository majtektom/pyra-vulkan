// Świat fizyki: ciała, faza szeroka, solver impulsowy z tarciem, całkowanie, usypianie, zapytania.
#include "physics/physics_world.h"

#include <algorithm>
#include <cmath>

namespace engine3d::physics {

namespace {
constexpr float kBounceThreshold = 1.0f;   // poniżej tej prędkości zderzenia nie ma odbicia (stabilny spoczynek)
constexpr float kAabbMargin = 0.05f;

Quaternion conjugateQ(const Quaternion& q) { return {-q.x, -q.y, -q.z, q.w}; }

bool isMoving(const RigidBody& b) {
    if (b.isDynamic()) return !b.sleeping;
    return b.type == BodyType::Kinematic && (lengthSq(b.linearVelocity) > 1e-6f || lengthSq(b.angularVelocity) > 1e-6f);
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
    if (b.type != BodyType::Dynamic || mass <= 0.0f) return;
    b.invMass = 1.0f / mass;
    if (b.lockRotation) return;   // postać: obrót tylko z kodu gry
    Vec3 I{};
    const Shape& s = b.shape;
    switch (s.type) {
    case ShapeType::Sphere: {
        const float i = 0.4f * mass * s.radius * s.radius;
        I = {i, i, i};
        break;
    }
    case ShapeType::Box: {
        const Vec3& h = s.halfExtents;
        I = {mass / 3.0f * (h.y * h.y + h.z * h.z), mass / 3.0f * (h.x * h.x + h.z * h.z), mass / 3.0f * (h.x * h.x + h.y * h.y)};
        break;
    }
    case ShapeType::Capsule: {
        // Przybliżenie walcem o pełnej wysokości kapsuły (oś Y).
        const float H = 2.0f * (s.halfHeight + s.radius);
        const float side = mass / 12.0f * (3.0f * s.radius * s.radius + H * H);
        I = {side, 0.5f * mass * s.radius * s.radius, side};
        break;
    }
    }
    b.invInertiaLocal = {I.x > 0.0f ? 1.0f / I.x : 0.0f, I.y > 0.0f ? 1.0f / I.y : 0.0f, I.z > 0.0f ? 1.0f / I.z : 0.0f};
}

BodyId PhysicsWorld::createBody(const BodyDesc& d) {
    RigidBody b;
    b.alive = true;
    b.type = d.type;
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
    return id;
}

void PhysicsWorld::destroyBody(BodyId id) {
    if (!valid(id)) return;
    for (size_t j = 0; j < joints_.size(); ++j) {
        if (joints_[j].alive && (joints_[j].a == id || joints_[j].b == id)) destroyJoint(static_cast<JointId>(j));
    }
    bodies_[id].alive = false;
    freeSlots_.push_back(id);
}

int PhysicsWorld::bodyCount() const {
    int n = 0;
    for (const auto& b : bodies_) n += b.alive ? 1 : 0;
    return n;
}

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

void PhysicsWorld::setVelocity(BodyId id, const Vec3& velocity) {
    if (!valid(id)) return;
    if (lengthSq(velocity) > 1e-6f) wake(id);
    bodies_[id].linearVelocity = velocity;
}

void PhysicsWorld::setTransform(BodyId id, const Vec3& position, const Quaternion& orientation) {
    if (!valid(id)) return;
    wake(id);
    bodies_[id].position = position;
    bodies_[id].orientation = normalize(orientation);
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
Vec3 PhysicsWorld::applyInvInertia(const RigidBody& b, const Vec3& v) const {
    if (b.invMass == 0.0f || b.lockRotation) return {};
    const Vec3 local = rotateVector(conjugateQ(b.orientation), v);
    return rotateVector(b.orientation, mulPerAxis(local, b.invInertiaLocal));
}

Vec3 PhysicsWorld::velocityAt(BodyId id, const Vec3& r) const {
    if (id < 0) return {};
    const RigidBody& b = bodies_[id];
    return b.linearVelocity + cross(b.angularVelocity, r);
}

bool PhysicsWorld::canCollide(const RigidBody& a, const RigidBody& b) const {
    if (a.collisionGroup != 0 && a.collisionGroup == b.collisionGroup) return false;
    return (a.collidesWith & b.layer) != 0u && (b.collidesWith & a.layer) != 0u;
}

// Prostopadłościan otaczający w osiach świata (AABB) - do fazy szerokiej.
void PhysicsWorld::bodyAabb(const RigidBody& b, Vec3& lo, Vec3& hi) const {
    Vec3 ext;
    switch (b.shape.type) {
    case ShapeType::Sphere:
        ext = {b.shape.radius, b.shape.radius, b.shape.radius};
        break;
    case ShapeType::Capsule: {
        const Vec3 up = rotateVector(b.orientation, {0.0f, b.shape.halfHeight, 0.0f});
        ext = {std::abs(up.x) + b.shape.radius, std::abs(up.y) + b.shape.radius, std::abs(up.z) + b.shape.radius};
        break;
    }
    case ShapeType::Box: {
        const Vec3 ax = rotateVector(b.orientation, {b.shape.halfExtents.x, 0.0f, 0.0f});
        const Vec3 ay = rotateVector(b.orientation, {0.0f, b.shape.halfExtents.y, 0.0f});
        const Vec3 az = rotateVector(b.orientation, {0.0f, 0.0f, b.shape.halfExtents.z});
        ext = {std::abs(ax.x) + std::abs(ay.x) + std::abs(az.x), std::abs(ax.y) + std::abs(ay.y) + std::abs(az.y),
               std::abs(ax.z) + std::abs(ay.z) + std::abs(az.z)};
        break;
    }
    }
    ext += Vec3{kAabbMargin, kAabbMargin, kAabbMargin};
    lo = b.position - ext;
    hi = b.position + ext;
}

// =====================================================================================
// Krok symulacji
// =====================================================================================

void PhysicsWorld::step(float dt) {
    events_.clear();
    accumulator_ += std::max(0.0f, dt);
    int steps = 0;
    while (accumulator_ >= kFixedStep && steps < 8) {
        substep(kFixedStep);
        accumulator_ -= kFixedStep;
        ++steps;
    }
    if (steps == 8) accumulator_ = 0.0f;   // komputer nie nadąża - zwalniamy symulację zamiast "spirali śmierci"
    for (auto& b : bodies_) b.force = {};
}

void PhysicsWorld::substep(float h) {
    integrateVelocities(h);
    detectContacts();
    prepareContacts(h);
    prepareJoints(h);
    for (int i = 0; i < solverIterations; ++i) {
        solveJoints();
        solveVelocities();
    }
    integratePositions(h);
    correctPositions();
    correctJoints();
    updateSleep(h);
}

void PhysicsWorld::integrateVelocities(float h) {
    for (auto& b : bodies_) {
        if (!b.alive || !b.isDynamic() || b.sleeping) continue;
        b.linearVelocity += (gravity_ * b.gravityScale + b.force * b.invMass) * h;
        // Tłumienie niezależne od długości kroku: v *= 1 / (1 + c * h).
        b.linearVelocity = b.linearVelocity * (1.0f / (1.0f + b.linearDamping * h));
        b.angularVelocity = b.lockRotation ? Vec3{} : b.angularVelocity * (1.0f / (1.0f + b.angularDamping * h));
    }
}

// Faza szeroka i wąska. Szeroka: AABB posortowane po minimum X - kolejne ciała sprawdzamy tylko, dopóki
// ich początek leży przed końcem bieżącego (sort and sweep). Wąska: collideShapes / collideTerrain.
void PhysicsWorld::detectContacts() {
    contacts_.clear();
    const size_t n = bodies_.size();
    aabbLo_.resize(n);
    aabbHi_.resize(n);
    sweep_.clear();
    for (size_t i = 0; i < n; ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive) continue;
        if (!b.sleeping) b.onGround = false;   // śpiące ciało leży tam, gdzie leżało - podłoże zostaje
        bodyAabb(b, aabbLo_[i], aabbHi_[i]);
        sweep_.push_back({aabbLo_[i].x, static_cast<BodyId>(i)});
    }
    std::sort(sweep_.begin(), sweep_.end(), [](const auto& l, const auto& r) { return l.first < r.first; });

    Manifold m;
    for (size_t i = 0; i < sweep_.size(); ++i) {
        const BodyId ia = sweep_[i].second;
        for (size_t j = i + 1; j < sweep_.size() && sweep_[j].first <= aabbHi_[ia].x; ++j) {
            const BodyId ib = sweep_[j].second;
            RigidBody& A = bodies_[ia];
            RigidBody& B = bodies_[ib];
            // Kontakt ma sens, gdy choć jedno ciało jest dynamiczne, a któreś z nich się rusza (dynamiczne
            // nieuśpione albo kinematyczne w ruchu - np. postać wchodząca w śpiącą skrzynię).
            if (!A.isDynamic() && !B.isDynamic()) continue;
            if (!isMoving(A) && !isMoving(B)) continue;
            if (!canCollide(A, B)) continue;
            if (aabbLo_[ia].y > aabbHi_[ib].y || aabbLo_[ib].y > aabbHi_[ia].y || aabbLo_[ia].z > aabbHi_[ib].z ||
                aabbLo_[ib].z > aabbHi_[ia].z) {
                continue;
            }
            // Ruchomy sąsiad budzi śpiące ciało już przy nałożeniu AABB (zanim się przenikną) - np. skrzynia
            // leżąca na tej, którą właśnie kopnięto, nie zostaje zawieszona w powietrzu.
            const float wakeSpeed2 = sleepLinearSpeed * sleepLinearSpeed * 4.0f;
            if (A.sleeping && (lengthSq(B.linearVelocity) > wakeSpeed2 || B.type == BodyType::Kinematic)) wake(ia);
            if (B.sleeping && (lengthSq(A.linearVelocity) > wakeSpeed2 || A.type == BodyType::Kinematic)) wake(ib);
            if (!collideShapes(instance(A), instance(B), m)) continue;
            m.a = ia;
            m.b = ib;
            addContact(m);
        }
    }
    if (terrain_) {
        for (size_t i = 0; i < n; ++i) {
            RigidBody& b = bodies_[i];
            if (!b.alive || !b.isDynamic() || b.sleeping) continue;
            if (!collideTerrain(instance(b), terrain_, m)) continue;
            m.a = static_cast<BodyId>(i);
            m.b = kTerrainBody;
            addContact(m);
        }
    }
}

void PhysicsWorld::addContact(const Manifold& m) {
    if (m.count == 0) return;
    SolverContact c;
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

// Przygotowanie punktów: ramiona rA/rB, "masy efektywne" wzdłuż normalnej i stycznych, prędkość odbicia.
// Masa efektywna = 1 / (odwrotność masy A + B + udział obrotu) - ile impulsu trzeba na zmianę prędkości o 1.
void PhysicsWorld::prepareContacts(float h) {
    (void)h;
    for (auto& c : contacts_) {
        const RigidBody& A = bodies_[c.a];
        const RigidBody* B = c.b >= 0 ? &bodies_[c.b] : nullptr;
        const float invMassSum = A.invMass + (B ? B->invMass : 0.0f);
        float approach = 0.0f;
        for (int i = 0; i < c.pointCount; ++i) {
            SolverPoint& p = c.points[i];
            p.rA = p.position - A.position;
            p.rB = B ? p.position - B->position : Vec3{};
            auto effectiveMass = [&](const Vec3& dir) {
                float k = invMassSum + dot(dir, cross(applyInvInertia(A, cross(p.rA, dir)), p.rA));
                if (B) k += dot(dir, cross(applyInvInertia(*B, cross(p.rB, dir)), p.rB));
                return k > 1e-9f ? 1.0f / k : 0.0f;
            };
            p.normalMass = effectiveMass(c.normal);
            tangentBasis(c.normal, p.tangent[0], p.tangent[1]);
            p.tangentMass[0] = effectiveMass(p.tangent[0]);
            p.tangentMass[1] = effectiveMass(p.tangent[1]);
            const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
            const float vn = dot(vrel, c.normal);   // < 0: ciała zbliżają się
            p.bias = vn < -kBounceThreshold ? -c.restitution * vn : 0.0f;
            p.normalImpulse = 0.0f;
            p.tangentImpulse[0] = p.tangentImpulse[1] = 0.0f;
            approach = std::min(approach, vn);
        }
        // Zdarzenie zderzenia: wyraźne uderzenie (prędkość zbliżania powyżej progu), nie spoczynek.
        if (-approach >= eventThreshold_) {
            events_.push_back({c.a, c.b, c.points[0].position, -approach});
        }
    }
}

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

// Jedna iteracja "Sequential Impulses": dla każdego punktu najpierw tarcie (impuls styczny ograniczony
// stożkiem Coulomba |t| <= mu * n), potem impuls normalny, który zatrzymuje zbliżanie się ciał (i daje
// odbicie). Impulsy są sumowane w trakcie iteracji i obcinane jako SUMA - dzięki temu wynik zbiega do
// rozwiązania wszystkich kontaktów naraz (stos skrzyń się nie "rozjeżdża").
void PhysicsWorld::solveVelocities() {
    for (auto& c : contacts_) {
        for (int i = 0; i < c.pointCount; ++i) {
            SolverPoint& p = c.points[i];
            for (int t = 0; t < 2; ++t) {
                const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
                const float vt = dot(vrel, p.tangent[t]);
                float lambda = -vt * p.tangentMass[t];
                const float maxFriction = c.friction * p.normalImpulse;
                const float old = p.tangentImpulse[t];
                p.tangentImpulse[t] = std::clamp(old + lambda, -maxFriction, maxFriction);
                lambda = p.tangentImpulse[t] - old;
                applyImpulsePair(c, p, p.tangent[t] * lambda);
            }
            const Vec3 vrel = velocityAt(c.b, p.rB) - velocityAt(c.a, p.rA);
            const float vn = dot(vrel, c.normal);
            float lambda = (-vn + p.bias) * p.normalMass;
            const float old = p.normalImpulse;
            p.normalImpulse = std::max(old + lambda, 0.0f);   // kontakt tylko odpycha, nigdy nie przyciąga
            lambda = p.normalImpulse - old;
            applyImpulsePair(c, p, c.normal * lambda);
        }
    }
}

// Pozycja z prędkości; obrót: dq = 0,5 * (w, 0) * q * h, potem normalizacja kwaternionu.
void PhysicsWorld::integratePositions(float h) {
    for (auto& b : bodies_) {
        if (!b.alive || b.type == BodyType::Static || b.sleeping) continue;
        b.position += b.linearVelocity * h;
        if (b.lockRotation) continue;
        const Vec3& w = b.angularVelocity;
        const Quaternion spin = multiply(Quaternion{w.x, w.y, w.z, 0.0f}, b.orientation);
        b.orientation = normalize(Quaternion{b.orientation.x + spin.x * 0.5f * h, b.orientation.y + spin.y * 0.5f * h,
                                             b.orientation.z + spin.z * 0.5f * h, b.orientation.w + spin.w * 0.5f * h});
    }
}

// Korekta położenia: impulsy zatrzymują zbliżanie, ale nie usuwają przenikania, które już powstało.
// Rozsuwamy więc ciała wzdłuż normalnej o część głębokości ponad tolerancję (slop), w proporcji do mas.
void PhysicsWorld::correctPositions() {
    for (const auto& c : contacts_) {
        RigidBody& A = bodies_[c.a];
        RigidBody* B = c.b >= 0 ? &bodies_[c.b] : nullptr;
        float depth = 0.0f;
        for (int i = 0; i < c.pointCount; ++i) depth = std::max(depth, c.points[i].depth);
        const float correction = std::max(depth - penetrationSlop, 0.0f) * correctionFactor;
        if (correction <= 0.0f) continue;
        const float wA = A.isDynamic() ? A.invMass : 0.0f;
        const float wB = (B && B->isDynamic()) ? B->invMass : 0.0f;
        const float sum = wA + wB;
        if (sum <= 0.0f) continue;
        A.position -= c.normal * (correction * wA / sum);
        if (B) B->position += c.normal * (correction * wB / sum);
    }
}

// Usypianie. Ciała połączone przegubem zasypiają razem: jeśli jedno jeszcze się rusza, drugie też czeka -
// inaczej uśpiona noga ragdolla zostałaby w powietrzu, a reszta ciała by się od niej "odrywała".
void PhysicsWorld::updateSleep(float h) {
    const float lin2 = sleepLinearSpeed * sleepLinearSpeed;
    const float ang2 = sleepAngularSpeed * sleepAngularSpeed;
    std::vector<char> ready(bodies_.size(), 0);
    for (size_t i = 0; i < bodies_.size(); ++i) {
        RigidBody& b = bodies_[i];
        if (!b.alive || !b.isDynamic() || b.sleeping || !b.canSleep) continue;
        if (lengthSq(b.linearVelocity) < lin2 && lengthSq(b.angularVelocity) < ang2) {
            b.sleepTimer += h;
            ready[i] = b.sleepTimer >= sleepDelay;
        } else {
            b.sleepTimer = 0.0f;
        }
    }
    // "Niegotowość" rozchodzi się po przegubach (kilka przejść wystarczy na łańcuch kończyny).
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for (const Joint& j : joints_) {
            if (!j.alive) continue;
            const bool ra = ready[j.a] || bodies_[j.a].sleeping || !bodies_[j.a].isDynamic();
            const bool rb = ready[j.b] || bodies_[j.b].sleeping || !bodies_[j.b].isDynamic();
            if (ra != rb) {
                changed |= ready[j.a] || ready[j.b];
                ready[j.a] = ready[j.b] = 0;
            }
        }
        if (!changed) break;
    }
    for (size_t i = 0; i < bodies_.size(); ++i) {
        if (!ready[i]) continue;
        RigidBody& b = bodies_[i];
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
    JointId id;
    if (!freeJoints_.empty()) {
        id = freeJoints_.back();
        freeJoints_.pop_back();
        joints_[id] = j;
    } else {
        id = static_cast<JointId>(joints_.size());
        joints_.push_back(j);
    }
    return id;
}

void PhysicsWorld::destroyJoint(JointId id) {
    if (!validJoint(id)) return;
    joints_[id].alive = false;
    freeJoints_.push_back(id);
}

float PhysicsWorld::jointError(JointId id) const {
    if (!validJoint(id)) return 0.0f;
    const Joint& j = joints_[id];
    const RigidBody& A = bodies_[j.a];
    const RigidBody& B = bodies_[j.b];
    return length((B.position + rotateVector(B.orientation, j.localB)) - (A.position + rotateVector(A.orientation, j.localA)));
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

void PhysicsWorld::solveJoints() {
    for (Joint& j : joints_) {
        if (!j.alive) continue;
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
    }
}

// Po całkowaniu przeguby mogą się trochę rozjechać - dosuwamy środki ciał (bez obrotu), w proporcji do mas.
void PhysicsWorld::correctJoints() {
    for (const Joint& j : joints_) {
        if (!j.alive) continue;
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

// =====================================================================================
// Zapytania
// =====================================================================================

namespace {
// Promień-kula: rozwiązanie równania |o + t d - c|^2 = r^2 (d znormalizowany). -1 = brak trafienia.
float raySphere(const Vec3& o, const Vec3& d, const Vec3& c, float r) {
    const Vec3 m = o - c;
    const float b = dot(m, d);
    const float cc = dot(m, m) - r * r;
    if (cc > 0.0f && b > 0.0f) return -1.0f;
    const float disc = b * b - cc;
    if (disc < 0.0f) return -1.0f;
    return std::max(0.0f, -b - std::sqrt(disc));
}
} // namespace

RaycastHit PhysicsWorld::raycast(const Vec3& origin, const Vec3& direction, float maxDistance, uint32_t mask,
                                 bool includeTerrain) const {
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
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || (b.layer & mask) == 0u) continue;
        const BodyId id = static_cast<BodyId>(i);
        switch (b.shape.type) {
        case ShapeType::Sphere: {
            const float t = raySphere(origin, d, b.position, b.shape.radius);
            if (t >= 0.0f) consider(t, id, normalize((origin + d * t) - b.position));
            break;
        }
        case ShapeType::Capsule: {
            // Kapsuła = walec + dwie kule: walec w układzie osi kapsuły, kule na końcach odcinka.
            const Vec3 axis = rotateVector(b.orientation, {0.0f, 1.0f, 0.0f});
            const Vec3 p0 = b.position - axis * b.shape.halfHeight;
            const Vec3 p1 = b.position + axis * b.shape.halfHeight;
            for (const Vec3& c : {p0, p1}) {
                const float t = raySphere(origin, d, c, b.shape.radius);
                if (t >= 0.0f) consider(t, id, normalize((origin + d * t) - c));
            }
            const Vec3 m = origin - p0;
            const float md = dot(m, axis), dd = dot(d, axis);
            const float a = 1.0f - dd * dd;
            const float k = dot(m, d) - md * dd;
            const float c = dot(m, m) - md * md - b.shape.radius * b.shape.radius;
            const float disc = k * k - a * c;
            if (a > 1e-6f && disc >= 0.0f) {
                const float t = (-k - std::sqrt(disc)) / a;
                const float s = md + t * dd;
                if (t >= 0.0f && s >= 0.0f && s <= 2.0f * b.shape.halfHeight) {
                    const Vec3 hit = origin + d * t;
                    consider(t, id, normalize(hit - (p0 + axis * s)));
                }
            }
            break;
        }
        case ShapeType::Box: {
            // Metoda płyt (slab) w układzie pudła.
            const Quaternion inv = conjugateQ(b.orientation);
            const Vec3 o = rotateVector(inv, origin - b.position);
            const Vec3 dl = rotateVector(inv, d);
            const float h[3] = {b.shape.halfExtents.x, b.shape.halfExtents.y, b.shape.halfExtents.z};
            const float oc[3] = {o.x, o.y, o.z}, dc[3] = {dl.x, dl.y, dl.z};
            float tmin = 0.0f, tmax = best.distance;
            int axisHit = -1;
            float sign = 1.0f;
            bool miss = false;
            for (int ax = 0; ax < 3 && !miss; ++ax) {
                if (std::abs(dc[ax]) < 1e-8f) {
                    if (oc[ax] < -h[ax] || oc[ax] > h[ax]) miss = true;
                    continue;
                }
                float t1 = (-h[ax] - oc[ax]) / dc[ax], t2 = (h[ax] - oc[ax]) / dc[ax];
                float s = -1.0f;
                if (t1 > t2) {
                    std::swap(t1, t2);
                    s = 1.0f;
                }
                if (t1 > tmin) {
                    tmin = t1;
                    axisHit = ax;
                    sign = s;
                }
                tmax = std::min(tmax, t2);
                if (tmin > tmax) miss = true;
            }
            if (!miss) {
                Vec3 nl{};
                if (axisHit == 0) nl.x = sign;
                if (axisHit == 1) nl.y = sign;
                if (axisHit == 2) nl.z = sign;
                consider(tmin, id, axisHit >= 0 ? rotateVector(b.orientation, nl) : -d);
            }
            break;
        }
        }
    }
    if (includeTerrain && terrain_) {
        // Teren: marsz co ~1 jednostkę (krótszy dla krótkich promieni), potem bisekcja przejścia pod powierzchnię.
        const float stepLen = std::clamp(best.distance / 256.0f, 0.25f, 1.0f);
        float prev = 0.0f;
        for (float t = stepLen; t <= best.distance + stepLen * 0.5f; t += stepLen) {
            const float tt = std::min(t, best.distance);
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

std::vector<BodyId> PhysicsWorld::overlapSphere(const Vec3& center, float radius, uint32_t mask) const {
    std::vector<BodyId> out;
    const Shape probe = Shape::sphere(radius);
    const ShapeInstance probeInst{&probe, center, {0.0f, 0.0f, 0.0f, 1.0f}};
    Manifold m;
    for (size_t i = 0; i < bodies_.size(); ++i) {
        const RigidBody& b = bodies_[i];
        if (!b.alive || (b.layer & mask) == 0u) continue;
        if (collideShapes(probeInst, instance(b), m)) out.push_back(static_cast<BodyId>(i));
    }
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
