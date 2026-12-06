// Bryły fizyki: statek (kształt złożony ze stopni), odrzucone stopnie, wyrzutnia, kolidery terenu, rozbicie.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/triangle_mesh.h"
#include "sim/flight_sim.h"
#include "sim/gravity.h"

#include "core/noise.h"

namespace space {

using namespace engine3d::physics;

namespace {
constexpr int kSides = 12;
constexpr float kPadHalfHeight = 2.0f;
constexpr float kCrashSpeedHull = 4.5f;    // m/s - kadłub nie lubi uderzeń
constexpr float kCrashSpeedLegs = 9.0f;    // nogi lądownika są amortyzowane

// Ścięty stożek (walec) jako otoczka wypukła: y0..y1, promienie r0, r1.
Shape coneHull(double y0, double y1, double r0, double r1, Vec3& center) {
    std::vector<Vec3> pts;
    for (int i = 0; i < kSides; ++i) {
        const float a = static_cast<float>(2.0 * kPi * i / kSides);
        pts.push_back({static_cast<float>(r0) * std::cos(a), static_cast<float>(y0), static_cast<float>(r0) * std::sin(a)});
        pts.push_back({static_cast<float>(r1) * std::cos(a), static_cast<float>(y1), static_cast<float>(r1) * std::sin(a)});
    }
    const auto hull = ConvexHull::create(pts);
    center = hull->centerOffset();
    return Shape::convex(hull);
}

// Części jednego stopnia; base - wysokość dołu stopnia w bryle.
void addStageParts(std::vector<CompoundShape::Child>& out, int stage, double base, bool legs) {
    const StageDef& d = stageDefs()[static_cast<size_t>(stage)];
    Vec3 c;
    if (stage == kLanderStage) {
        // Lądownik: zbiorniki (walec) i kapsuła (stożek) na górze.
        Shape tank = coneHull(base, base + 2.9, d.radius, d.radius, c);
        out.push_back({tank, c, {0, 0, 0, 1}});
        Shape pod = coneHull(base + 2.9, base + d.length, d.radius, 0.45, c);
        out.push_back({pod, c, {0, 0, 0, 1}});
        if (legs) {
            for (int i = 0; i < 4; ++i) {
                const float a = engine3d::PI * (0.25f + 0.5f * static_cast<float>(i));
                const Vec3 out2{std::cos(a), 0.0f, std::sin(a)};
                const Vec3 top = out2 * 1.3f + Vec3{0.0f, static_cast<float>(base) + 1.3f, 0.0f};
                const Vec3 foot = out2 * 2.7f + Vec3{0.0f, static_cast<float>(base) - 0.8f, 0.0f};
                const Vec3 dir = engine3d::normalize(foot - top);
                out.push_back({Shape::box({0.1f, length(foot - top) * 0.5f, 0.1f}), (top + foot) * 0.5f, rotationBetween({0, -1, 0}, dir)});
                out.push_back({Shape::box({0.38f, 0.08f, 0.38f}), foot, {0, 0, 0, 1}});
            }
        }
        return;
    }
    Shape body = coneHull(base, base + d.length, d.radius, d.radius, c);
    out.push_back({body, c, {0, 0, 0, 1}});
    if (stage == 0) {   // stateczniki
        for (int i = 0; i < 4; ++i) {
            const float a = engine3d::PI * 0.5f * static_cast<float>(i);
            const Vec3 o{std::cos(a), 0.0f, std::sin(a)};
            out.push_back({Shape::box({0.9f, 1.2f, 0.12f}), o * static_cast<float>(d.radius + 0.8) + Vec3{0.0f, static_cast<float>(base) + 1.6f, 0.0f},
                           engine3d::quaternionFromAxisAngle({0, 1, 0}, -a)});
        }
    }
}
} // namespace

// Kształt kolizji całego stosu od aktywnego stopnia w górę: części kolejnych stopni ustawione jeden na drugim
// w kształcie złożonym. offset = przesunięcie środka masy od podstawy (ciało fizyki stoi w środku masy).
Shape FlightSim::stackShape(int activeStage, bool legs, Vec3& offset) const {
    std::vector<CompoundShape::Child> parts;
    double base = 0.0;
    for (int i = activeStage; i < kStageCount; ++i) {
        addStageParts(parts, i, base, legs && i == kLanderStage && activeStage == kLanderStage);
        base += vessel_.def(i).length;
    }
    const auto c = CompoundShape::create(parts);
    offset = c->centerOffset();
    return Shape::compoundOf(c);
}

// Kształt jednego stopnia (odrzucony szczątek albo czekający stopień 2), z jego przesunięciem środka masy.
Shape FlightSim::stageShape(int stage, Vec3& offset) const {
    std::vector<CompoundShape::Child> parts;
    addStageParts(parts, stage, 0.0, false);
    const auto c = CompoundShape::create(parts);
    offset = c->centerOffset();
    return Shape::compoundOf(c);
}

// Bryła statku: kształt stosu, masa i bezwładność, bez usypiania i bez tłumienia ruchu (w kosmosie nic nie hamuje).
// Pozycja ciała = podstawa + obrócone przesunięcie środka masy, względem środka bańki (origin_).
void FlightSim::createShip(const DVec3& basePosition, const Quaternion& q, const Vec3& velocity, const Vec3& angular) {
    BodyDesc d;
    d.shape = stackShape(vessel_.activeStage(), vessel_.legsDeployed, shipOffset_);
    inertiaPerMass_ = d.shape.compound->inertiaPerMass();
    d.position = toFloat(basePosition - origin_) + engine3d::rotateVector(q, shipOffset_);
    d.orientation = q;
    d.linearVelocity = velocity;
    d.mass = static_cast<float>(vessel_.mass());
    d.friction = 0.9f;
    d.restitution = 0.0f;
    d.linearDamping = 0.0f;
    d.angularDamping = 0.02f;
    d.canSleep = false;
    d.userId = 1;
    ship_ = physics_.createBody(d);
    physics_.body(ship_).angularVelocity = angular;
    updateMass();
    holdValid_ = false;
}

// Podmiana bryły po zmianie kształtu (odrzucenie stopnia, nogi): zapamiętuje podstawę, orientację i prędkości,
// usuwa stare ciało i tworzy nowe w tym samym miejscu.
void FlightSim::rebuildShip() {
    const RigidBody old = physics_.body(ship_);
    const DVec3 base = origin_ + toDouble(old.position - engine3d::rotateVector(old.orientation, shipOffset_));
    physics_.destroyBody(ship_);
    createShip(base, old.orientation, old.linearVelocity, old.angularVelocity);
}

// --- Stopnie, nogi, spadochron ---

void FlightSim::stage() {
    if (destroyed_ || !physics_.valid(ship_)) return;
    if (!launched_) {
        // Pierwsze naciśnięcie na wyrzutni: zapłon.
        if (controls.throttle <= 0.0) controls.throttle = 1.0;
        event(FlightEventType::Info, "Zapłon!");
        return;
    }
    const int dropped = vessel_.activeStage();
    if (dropped >= kLanderStage) {
        event(FlightEventType::Warning, "Brak kolejnych stopni");
        return;
    }
    const RigidBody old = physics_.body(ship_);
    const Vec3 base = old.position - engine3d::rotateVector(old.orientation, shipOffset_);
    const Vec3 axis = engine3d::rotateVector(old.orientation, {0.0f, 1.0f, 0.0f});
    const double droppedMass = vessel_.def(dropped).dryMass + vessel_.fuel(dropped);
    physics_.destroyBody(ship_);
    vessel_.dropStage();
    controls.throttle = 0.0;

    // Prędkość punktu bryły: v + omega x r - odczepiony stopień i reszta statku lecą dalej tak, jak leciały ich środki.
    auto velocityAt = [&](const Vec3& p) { return old.linearVelocity + engine3d::cross(old.angularVelocity, p - old.position); };
    Debris deb;
    deb.stage = dropped;
    BodyDesc d;
    d.shape = stageShape(dropped, deb.centerOffset);
    d.position = base + engine3d::rotateVector(old.orientation, deb.centerOffset);
    d.orientation = old.orientation;
    d.linearVelocity = velocityAt(d.position);
    d.mass = static_cast<float>(droppedMass);
    d.linearDamping = 0.0f;
    d.angularDamping = 0.02f;
    d.friction = 0.8f;
    d.restitution = 0.1f;
    d.canSleep = false;
    deb.id = physics_.createBody(d);
    physics_.body(deb.id).angularVelocity = old.angularVelocity;

    const Vec3 newBase = base + axis * static_cast<float>(vessel_.def(dropped).length + 0.15);
    createShip(origin_ + toDouble(newBase), old.orientation, velocityAt(newBase), old.angularVelocity);
    // Ładunki rozdzielające: równe i przeciwne impulsy (pęd układu się nie zmienia).
    const float impulse = 3.0f * static_cast<float>(1.0 / (1.0 / droppedMass + 1.0 / vessel_.mass()));
    physics_.applyImpulse(ship_, axis * impulse);
    physics_.applyImpulse(deb.id, axis * -impulse);
    debris_.push_back(deb);
    event(FlightEventType::Stage, vessel_.def(dropped).name + " odrzucony", base, 1.0f);
}

// Wysuwa / chowa nogi lądownika (zmienia kształt kolizji - przebudowa bryły). Na ziemi nóg nie chowamy.
void FlightSim::toggleLegs() {
    if (destroyed_ || !physics_.valid(ship_)) return;
    if (vessel_.activeStage() != kLanderStage) {
        event(FlightEventType::Warning, "Nogi ma tylko lądownik");
        return;
    }
    if (landed_ && vessel_.legsDeployed) return;
    vessel_.legsDeployed = !vessel_.legsDeployed;
    rebuildShip();
    event(FlightEventType::LegsDeployed, vessel_.legsDeployed ? "Nogi wysunięte" : "Nogi schowane");
}

// Otwiera / odcina spadochron lądownika - tylko w dość gęstym powietrzu i przy niezbyt dużym ciśnieniu dynamicznym.
void FlightSim::deployChute() {
    if (destroyed_ || vessel_.activeStage() != kLanderStage) {
        event(FlightEventType::Warning, "Spadochron ma tylko lądownik");
        return;
    }
    if (ref().density(altitude()) < 0.002) {
        event(FlightEventType::Warning, "Za rzadkie powietrze na spadochron");
        return;
    }
    if (dynamicPressure_ > kChuteOpenPressure) {
        event(FlightEventType::Warning, "Za szybko na spadochron");
        return;
    }
    vessel_.chuteDeployed = !vessel_.chuteDeployed;
    event(FlightEventType::Chute, vessel_.chuteDeployed ? "Spadochron otwarty" : "Spadochron odcięty");
}

// --- Wyrzutnia ---

double FlightSim::padTopHeight() const { return terrain(kHome).launchHeight() + kPadHalfHeight * 2.0; }

// Platforma, wieża i ramię: kolidery statyczne, ramię na zawiasie z silnikiem, a rakietę trzymają 4 zrywalne pręty
// (przeguby Distance z breakForce) - puszczają, gdy ciąg przewyższy ciężar.
void FlightSim::createPad() {
    destroyPad();
    const DVec3 upD = terrain(kHome).launchDir();
    const DVec3 east = cross(DVec3{0.0, 1.0, 0.0}, upD), north = cross(upD, east);
    const Quaternion q = rotationTo(upD);
    const double r = system_.body(kHome).radius + terrain(kHome).launchHeight();
    auto place = [&](const Vec3& half, double e, double n, double height) {
        PadBody p;
        p.halfExtents = half;
        p.position = upD * (r + height) + east * e + north * n;
        BodyDesc d;
        d.type = BodyType::Static;
        d.shape = Shape::box(half);
        d.position = toFloat(p.position - origin_);
        d.orientation = q;
        d.friction = 0.9f;
        p.id = physics_.createBody(d);
        pad_.push_back(p);
        return p.id;
    };
    place({9.0f, kPadHalfHeight, 9.0f}, 0.0, 0.0, kPadHalfHeight);
    // Wieża po zachodniej stronie (start na wschód); osie pudła: lokalne osie po obrocie q, więc wieża to słup kwadratowy.
    const BodyId tower = place({1.5f, 16.0f, 1.5f}, -8.0, 0.0, 4.0 + 16.0);
    if (launched_) return;
    // Kotwica lin: osobne ciało, bo ciała połączone przegubem nie zderzają się ze sobą, a platforma musi nieść rakietę.
    anchor_ = place({0.5f, 0.5f, 0.5f}, 0.0, 0.0, 1.0);
    // Ramię obsługowe: dynamiczna belka na zawiasie przy wieży, celuje w drugi stopień.
    const double armHeight = 4.0 + 16.5;
    PadBody arm;
    arm.arm = true;
    arm.halfExtents = {1.9f, 0.3f, 0.45f};
    const DVec3 hinge = upD * (r + armHeight) + east * -6.4;
    arm.position = hinge + east * 2.0;
    BodyDesc d;
    d.shape = Shape::box(arm.halfExtents);
    d.position = toFloat(arm.position - origin_);
    // Belka wzdłuż wschodu: obrót q, a potem wokół pionu tak, żeby lokalne X patrzyło na wschód.
    const Vec3 xAxis = engine3d::rotateVector(q, {1.0f, 0.0f, 0.0f});
    d.orientation = engine3d::multiply(rotationBetween(xAxis, toFloat(east)), q);
    d.mass = 400.0f;
    d.gravityScale = 0.0f;
    d.canSleep = false;
    d.collidesWith = 0u;   // ramię niczego nie potrąca - to tylko ruchoma dekoracja na przegubie
    arm.id = physics_.createBody(d);
    pad_.push_back(arm);
    JointDesc j;
    j.type = JointType::Hinge;
    j.a = tower;
    j.b = arm.id;
    j.anchor = toFloat(hinge - origin_);
    j.axis = toFloat(upD);
    j.enableLimit = true;
    j.lower = -0.02f;
    j.upper = 1.9f;
    j.enableMotor = true;
    j.motorSpeed = 0.0f;
    j.maxMotorForce = 20000.0f;
    armHinge_ = physics_.createJoint(j);
}

// Usuwa wyrzutnię z fizyki: zaczepy, przegub ramienia wieży i bryły platformy.
void FlightSim::destroyPad() {
    for (const JointId j : clamps_) {
        if (physics_.validJoint(j)) physics_.destroyJoint(j);
    }
    clamps_.clear();
    if (armHinge_ >= 0 && physics_.validJoint(armHinge_)) physics_.destroyJoint(armHinge_);
    armHinge_ = -1;
    for (const PadBody& p : pad_) {
        if (physics_.valid(p.id)) physics_.destroyBody(p.id);
    }
    pad_.clear();
}

// Zaczepy: 4 liny (przeguby Distance) od platformy do kadłuba. Zrywają się same, gdy reakcja przekroczy breakForce - rakieta
// rusza dopiero, gdy ciąg wyraźnie przewyższy ciężar (silnik fizyki liczy reakcję przegubu w każdym podkroku).
void FlightSim::createClamps() {
    clamps_.clear();
    if (pad_.empty() || !physics_.valid(ship_)) return;
    const RigidBody& b = physics_.body(ship_);
    const Vec3 base = b.position - engine3d::rotateVector(b.orientation, shipOffset_);
    for (int i = 0; i < 4; ++i) {
        const float a = engine3d::PI * (0.25f + 0.5f * static_cast<float>(i));
        const Vec3 out{std::cos(a), 0.0f, std::sin(a)};
        JointDesc j;
        j.type = JointType::Distance;
        j.a = anchor_;
        j.b = ship_;
        j.anchor = base + engine3d::rotateVector(b.orientation, out * 4.2f);
        j.anchorB = base + engine3d::rotateVector(b.orientation, out * 1.7f + Vec3{0.0f, 2.6f, 0.0f});
        j.rope = true;   // lina: trzyma tylko przed odlotem w górę, ciężar rakiety niesie platforma
        j.length = length(j.anchorB - j.anchor) + 0.03f;   // 3 cm luzu - drobne osiadanie rakiety nie napina lin
        j.breakForce = 36000.0f;
        clamps_.push_back(physics_.createJoint(j));
    }
}

// Start: gdy ciąg zerwie choć jeden zaczep (przegub przekroczył breakForce), zwalniamy wszystkie - rakieta nie
// przechyli się na pozostałych; ramię wieży odjeżdża silnikiem przegubu.
void FlightSim::updateClamps() {
    if (launched_ || clamps_.empty()) return;
    bool broken = false;
    for (const JointId j : clamps_) broken |= !physics_.validJoint(j);
    if (!broken) return;
    // Puścił jeden - zwalniamy wszystkie (inaczej rakieta przewróciłaby się na pozostałych).
    for (const JointId j : clamps_) {
        if (physics_.validJoint(j)) physics_.destroyJoint(j);
    }
    clamps_.clear();
    launched_ = true;
    landed_ = false;
    if (armHinge_ >= 0) physics_.setJointMotor(armHinge_, true, 0.6f, 20000.0f);
    event(FlightEventType::ClampRelease, "Zaczepy zwolnione");
    event(FlightEventType::Liftoff, "Start!", 1.0f);
}

// --- Kolidery terenu ---

void FlightSim::clearTerrainColliders() {
    for (auto& [key, t] : tiles_) physics_.destroyBody(t.id);
    tiles_.clear();
}

// Kafle najdrobniejszego poziomu (te same trójkąty, które widać) pod statkiem: 3 x 3, gdy statek jest nisko.
void FlightSim::updateTerrainColliders() {
    const PlanetTerrain& terr = terrain(refBody_);
    if (ref().terrain == TerrainKind::None) return;
    const OrbitState s = state();
    const DVec3 dir = normalize(s.r);
    const double hag = length(s.r) - ref().radius - terr.height(dir);
    const double need = 120.0 + std::max(0.0, -dot(s.v, dir)) * 1.5;   // szybko opadamy - szykujemy wcześniej
    if (hag > need + 150.0) {
        if (!tiles_.empty()) clearTerrainColliders();
        return;
    }
    if (hag > need) return;
    const int level = terr.maxLevel();
    const double size = terr.tileSize(level);
    const DVec3 side = normalize(cross(std::abs(dir.y) < 0.9 ? DVec3{0, 1, 0} : DVec3{1, 0, 0}, dir)), fwd = cross(dir, side);
    // Tam, gdzie statek będzie za chwilę (duża prędkość pozioma).
    const DVec3 ahead = rejectFrom(s.v, dir) * 0.35;
    std::unordered_map<uint64_t, TileKey> wanted;
    for (int i = -1; i <= 1; ++i) {
        for (int j = -1; j <= 1; ++j) {
            for (const DVec3& lead : {DVec3{}, ahead}) {
                const TileKey k = terr.tileAt(normalize(s.r + lead + side * (i * size * 0.8) + fwd * (j * size * 0.8)), level);
                wanted[k.packed()] = k;
            }
        }
    }
    for (auto it = tiles_.begin(); it != tiles_.end();) {
        if (!wanted.count(it->first)) {
            physics_.destroyBody(it->second.id);
            it = tiles_.erase(it);
        } else {
            ++it;
        }
    }
    static const std::vector<uint32_t> indices = [] {
        std::vector<uint32_t> idx;
        const uint32_t n = PlanetTerrain::kQuads + 1;
        for (uint32_t y = 0; y + 1 < n; ++y) {
            for (uint32_t x = 0; x + 1 < n; ++x) {
                const uint32_t a = y * n + x, b = a + 1, c = a + n, e = c + 1;
                idx.insert(idx.end(), {a, b, c, b, e, c});
            }
        }
        return idx;
    }();
    for (const auto& [packed, key] : wanted) {
        if (tiles_.count(packed)) continue;
        TileGeometry g = terr.buildTile(key, false);
        BodyDesc d;
        d.type = BodyType::Static;
        d.shape = Shape::triangleMesh(TriangleMesh::create(std::move(g.positions), indices));
        d.position = toFloat(g.center - origin_);
        d.friction = 0.95f;
        d.restitution = 0.0f;
        d.userId = 2;
        tiles_[packed] = {physics_.createBody(d), g.center};
    }
}

// --- Odłamki ---

void FlightSim::clearDebris() {
    for (const Debris& d : debris_) {
        if (physics_.valid(d.id)) physics_.destroyBody(d.id);
    }
    debris_.clear();
}

// Szczątki: opór powietrza (w bańce wieje wiatr -frameVel_, bo powietrze stoi względem planety), usuwanie zbyt
// dalekich, zbyt starych (4 min) i tych, które wpadły pod teren.
void FlightSim::updateDebris(double dt) {
    for (size_t i = 0; i < debris_.size();) {
        Debris& d = debris_[i];
        d.age += dt;
        bool remove = !physics_.valid(d.id);
        if (!remove) {
            RigidBody& b = physics_.body(d.id);
            // Opór powietrza odłamków (zgrubny): hamuje i rozkręca jak w rzeczywistości spadające stopnie.
            const double rho = ref().density(length(origin_ + toDouble(b.position)) - ref().radius);
            // Powietrze stoi względem planety, a bańka leci z prędkością frameVel_ - w bańce wieje więc wiatr -frameVel_.
            // (Pływy w swobodnym spadku liczy pole grawitacji silnika - fixedStep.)
            physics_.applyDrag(d.id, static_cast<float>(rho), d.stage >= 0 ? 22.0f : 1.5f, toFloat(frameVel_ * -1.0));
            const float far = length(b.position - (physics_.valid(ship_) ? physics_.body(ship_).position : Vec3{}));
            remove = far > 2500.0f || d.age > 240.0;
            // Odłamek pod ziemią (poza obszarem kolidera) znika.
            if (!remove && mode_ == MotionMode::Surface) {
                const DVec3 r = origin_ + toDouble(b.position);
                remove = length(r) - ref().radius < terrain(refBody_).height(normalize(r)) - 8.0;
            }
        }
        if (remove) {
            if (physics_.valid(d.id)) physics_.destroyBody(d.id);
            debris_.erase(debris_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

// --- Kontakty: lądowanie i rozbicie ---

void FlightSim::processContacts() {
    if (!physics_.valid(ship_)) return;
    updateClamps();
    for (const ContactEvent& e : physics_.contactEvents()) {
        if (e.a != ship_ && e.b != ship_) continue;
        const BodyId other = e.a == ship_ ? e.b : e.a;
        // Świeżo odrzucony stopień ocierający się o resztę statku to nie katastrofa.
        bool isDebris = false;
        for (const Debris& d : debris_) isDebris |= d.id == other;
        if (isDebris) continue;
        const RigidBody& b = physics_.body(ship_);
        const Vec3 local = engine3d::rotateVector(engine3d::conjugate(b.orientation), e.point - b.position);
        const bool onLegs = vessel_.legsDeployed && local.y + shipOffset_.y < 0.3f;
        const float limit = onLegs ? kCrashSpeedLegs : kCrashSpeedHull;
        if (e.impulse > limit) {
            char text[128];
            std::snprintf(text, sizeof(text), "Rozbicie: uderzenie %.1f m/s", static_cast<double>(e.impulse));
            destroyShip(text);
            return;
        }
        if (other == parked_.id) continue;   // lekkie stuknięcie przy cumowaniu
        if (e.impulse > 1.5f && launched_ && !landed_) event(FlightEventType::Touchdown, "", e.point, e.impulse);
    }
    // Lądowanie: statek dotyka podłoża i od sekundy prawie stoi.
    if (mode_ != MotionMode::Surface || !launched_) return;
    const RigidBody& b = physics_.body(ship_);
    bool touching = false;
    for (const ContactInfo& c : physics_.contactInfos()) touching |= (c.a == ship_ || c.b == ship_) && c.depth > -0.015f;
    // Pierwsze dotknięcie gruntu: zapamiętaj prędkość (do oceny lądowania). Oderwanie się - kolejne dotknięcie liczy się od nowa.
    if (touching && !touching_ && !landed_) touchSpeed_ = length(b.linearVelocity);
    if (touching) touching_ = true;
    else if (heightAboveGround() > 3.0) touching_ = false;
    const bool still = touching && length(b.linearVelocity) < 0.25f && length(b.angularVelocity) < 0.08f && thrust_ <= 0.0;
    if (landed_) {
        if (thrust_ > 0.0 || length(b.linearVelocity) > 1.0f) landed_ = false;
        return;
    }
    restTimer_ = still ? restTimer_ + kFixed : 0.0;
    if (restTimer_ > 1.0) {
        landed_ = true;
        restTimer_ = 0.0;
        landTime_ = time_;
        vessel_.chuteDeployed = false;   // czasza opada i zostaje odcięta
        const double tilt = std::acos(std::clamp(dot(forward(), up()), -1.0, 1.0)) * 180.0 / kPi;
        // Woda: morze to płaska powierzchnia (bez wyporu), ale nazwijmy rzecz po imieniu.
        const bool water = terrain(refBody_).hasWater() && terrain(refBody_).solidHeight(up()) < 0.0;
        const std::string what = water ? "Wodowanie! " : "Lądowanie! ";
        event(FlightEventType::Touchdown, tilt < 30.0 ? what + ref().name : "Statek leży na boku (" + ref().name + ")", 1.0f);
    }
}

// Zderzenie poznajemy też po gwałtownej zmianie prędkości: bardzo szybki statek zatrzymuje CCD (ciągłe wykrywanie
// kolizji) jeszcze przed powstaniem zwykłego kontaktu, więc zdarzenia kontaktu mogłoby nie być.
void FlightSim::checkImpact(const OrbitState& before) {
    const OrbitState now = state();
    const double hag = length(now.r) - ref().radius - terrain(refBody_).height(normalize(now.r));
    if (hag < -40.0) {   // pod powierzchnią (albo w gwieździe)
        destroyShip("Statek wbił się w powierzchnię");
        return;
    }
    if (mode_ != MotionMode::Surface || !launched_ || hag > 40.0) return;
    const DVec3 grav = normalize(before.r) * (-ref().mu / lengthSq(before.r));
    const DVec3 expected = before.v + (grav + forward() * (thrust_ / vessel_.mass())) * kFixed;
    const double jolt = length(now.v - expected);
    const bool upright = vessel_.legsDeployed && dot(forward(), up()) > 0.75;
    if (jolt > (upright ? kCrashSpeedLegs : kCrashSpeedHull) + 2.0) {
        char text[128];
        std::snprintf(text, sizeof(text), "Rozbicie: uderzenie %.0f m/s", jolt);
        destroyShip(text);
    }
}

// Rozbicie: w miejscu statku kilkanaście sztywnych odłamków rozrzuconych impulsem.
void FlightSim::destroyShip(const std::string& reason) {
    const RigidBody old = physics_.body(ship_);
    physics_.destroyBody(ship_);
    ship_ = kInvalidBody;
    destroyed_ = true;
    thrust_ = 0.0;
    controls.throttle = 0.0;
    double len = 0.0;
    for (int i = vessel_.activeStage(); i < kStageCount; ++i) len += vessel_.def(i).length;
    const Vec3 axis = engine3d::rotateVector(old.orientation, {0.0f, 1.0f, 0.0f});
    const Vec3 upv = toFloat(normalize(origin_ + toDouble(old.position)));
    for (int i = 0; i < 18; ++i) {
        const auto rnd = [&](int k) { return engine3d::noise::random01(i, k, 0, 91) * 2.0 - 1.0; };   // -1..1, zawsze to samo
        Debris deb;
        deb.size = {0.35f + 0.5f * static_cast<float>(std::abs(rnd(1))), 0.2f + 0.8f * static_cast<float>(std::abs(rnd(2))),
                    0.3f + 0.4f * static_cast<float>(std::abs(rnd(3)))};
        BodyDesc d;
        d.shape = Shape::box(deb.size);
        const Vec3 out{static_cast<float>(rnd(4)), static_cast<float>(rnd(5)), static_cast<float>(rnd(6))};
        d.position = old.position + axis * static_cast<float>((i / 17.0 - 0.5) * len) + out + upv * 0.8f;
        d.linearVelocity = old.linearVelocity * 0.35f + out * 9.0f + upv * static_cast<float>(6.0 + 8.0 * std::abs(rnd(7)));
        d.mass = 60.0f;
        d.friction = 0.8f;
        d.restitution = 0.25f;
        deb.id = physics_.createBody(d);
        physics_.body(deb.id).angularVelocity = out * 6.0f;
        debris_.push_back(deb);
    }
    event(FlightEventType::Crash, reason, old.position, 1.0f);
}

} // namespace space
