// Fizyka w świecie RPG (silnik: engine/physics).
//
// Kto czym jest w świecie fizyki:
//   rekwizyty (domy, namioty, drzewa, głazy)  - ciała STATYCZNE: blokują skrzynie, beczki i ciała,
//   żywe postacie                             - kapsuły KINEMATYCZNE: ruch liczy gra (moveActor, AI),
//                                               fizyka dostaje ich prędkość, więc postać rozpycha przedmioty,
//   skrzynie, beczki, mikstury                - ciała DYNAMICZNE: grawitacja, zderzenia, tarcie, odbicia,
//   pokonana postać                           - RAGDOLL: 11 kapsuł (miednica, tułów, głowa, ręce, nogi)
//                                               połączonych przegubami, zbudowanych z kości modelu
//                                               (szablon z aplikacji - heroRagdoll / goblinRagdoll);
//                                               bez szablonu - jedna kapsuła bez blokady obrotu,
//   beczki z prochem (misja 2)                - uderzona zapala lont; wybuch daje impuls wszystkim
//                                               ciałom w promieniu, rani postacie i odpala sąsiednie beczki.
// Warstwy (bity) decydują, co z czym się zderza: postacie pchają przedmioty, ale nie ciała pokonanych
// (nie potykają się o nie) i nie mikstury (te podnosi się, podchodząc blisko).
#include "world/rpg_world.h"

#include <algorithm>
#include <cmath>

namespace rpg {

using namespace engine3d;
using namespace engine3d::physics;

namespace {
constexpr uint32_t kLayerStatic = layer::kStatic;   // krótsze nazwy w tym pliku (warstwy: rpg_world.h)
constexpr uint32_t kLayerActor = layer::kActor;
constexpr uint32_t kLayerLoose = layer::kLoose;
constexpr uint32_t kLayerPotion = layer::kPotion;
constexpr uint32_t kLayerCorpse = layer::kCorpse;

constexpr float kActorCenter = kActorCapsuleRadius + kActorCapsuleHalf;   // od stóp do środka kapsuły

Quaternion yawRotation(float yaw) { return quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, yaw); }

// Kształt kolizji rekwizytu i wysokość jego środka nad ziemią (0 = rekwizyt bez kolizji).
bool propCollider(PropKind kind, Shape& shape, float& lift) {
    switch (kind) {
    case PropKind::House: shape = Shape::box({7.6f, 7.0f, 6.2f}); lift = 4.0f; return true;
    case PropKind::Tent: shape = Shape::box({4.6f, 3.5f, 4.6f}); lift = 2.5f; return true;
    case PropKind::Campfire: shape = Shape::box({3.2f, 0.7f, 3.2f}); lift = 0.3f; return true;
    case PropKind::Chest: shape = Shape::box({2.3f, 1.7f, 1.5f}); lift = 1.2f; return true;
    case PropKind::Totem: shape = Shape::capsule(1.0f, 5.5f); lift = 6.0f; return true;
    case PropKind::Well: shape = Shape::capsule(2.9f, 0.8f); lift = 1.6f; return true;
    case PropKind::Tree:
    case PropKind::PineTree: shape = Shape::capsule(1.6f, 8.0f); lift = 9.0f; return true;
    case PropKind::Rock: shape = Shape::sphere(3.4f); lift = 0.6f; return true;
    }
    return false;
}

Vec3 ring(const Vec3& c, float yaw, float dist) { return {c.x + std::sin(yaw) * dist, 0.0f, c.z + std::cos(yaw) * dist}; }
} // namespace

// =====================================================================================
// Budowa świata fizyki (World::create, po rozmieszczeniu rekwizytów i postaci)
// =====================================================================================

void World::createPhysics() {
    physics = PhysicsWorld{};
    physics.setGravity({0.0f, -kGravity, 0.0f});
    physics.setTerrain(terrain_.height);   // kopia funkcji wysokości - świat fizyki nie wskazuje na World
    // Parametry solvera w jednostkach gry (1 m = 4,5 j.): tolerancja przenikania i progi usypiania.
    physics.penetrationSlop = 0.06f;
    physics.sleepLinearSpeed = 0.6f;
    physics.sleepAngularSpeed = 0.4f;
    physics.setContactEventThreshold(kThudSpeed);

    for (const Prop& p : props) {
        Shape shape;
        float lift = 0.0f;
        if (!propCollider(p.kind, shape, lift)) continue;
        BodyDesc d;
        d.type = BodyType::Static;
        d.shape = shape;
        d.position = {p.pos.x, p.pos.y + lift, p.pos.z};
        d.orientation = yawRotation(p.yaw);
        d.friction = 0.7f;
        d.layer = kLayerStatic;
        physics.createBody(d);
    }
    placeLooseObjects();
    addActorBody(hero);
    addActorBody(elder);
    for (auto& e : enemies) addActorBody(e);
}

// Skrzynie i beczki: sterta skrzyń przy placu wioski, beczki przy studni, zapasy goblinów między namiotami.
void World::placeLooseObjects() {
    const float campYaw = std::atan2(camp.x - village.x, camp.z - village.z);
    const float side = campYaw + 1.5707963f;
    // Wioska: trzy skrzynie (dwie obok siebie i trzecia na górze), trzy beczki przy studni.
    const float depotYaw = std::atan2(depot.x - village.x, depot.z - village.z);
    const float pileYaw = std::abs(std::remainder(campYaw - 0.55f - depotYaw, 6.2831853f)) < 0.7f ? campYaw + 0.55f : campYaw - 0.55f;
    const Vec3 pile = ring(village, pileYaw, 24.0f);
    addLoose(LooseKind::Crate, pile, campYaw);
    addLoose(LooseKind::Crate, ring(pile, side, 2.0f * kCrateHalf + 0.3f), campYaw + 0.1f);
    const int top = addLoose(LooseKind::Crate, ring(pile, side, kCrateHalf + 0.15f), campYaw - 0.2f);
    physics.body(loose[top].body).position.y += 2.0f * kCrateHalf + 0.02f;
    for (int i = 0; i < 3; ++i) {
        addLoose(LooseKind::Barrel, ring(village, plazaYaw_ + 0.95f + 0.17f * static_cast<float>(i), 21.0f), 0.0f);
    }
    // Obóz: skrzynie między namiotami, dwie beczki dalej.
    const Vec3 store = ring(camp, campYaw + 1.55f, 30.0f);
    addLoose(LooseKind::Crate, store, campYaw);
    const int stacked = addLoose(LooseKind::Crate, store, campYaw + 0.4f);
    physics.body(loose[stacked].body).position.y += 2.0f * kCrateHalf + 0.02f;
    addLoose(LooseKind::Barrel, ring(camp, campYaw + 3.1f, 28.0f), 0.0f);
    addLoose(LooseKind::Barrel, ring(camp, campYaw + 3.25f, 28.0f), 0.0f);
    // Skład prochu: beczki w kręgu na środku, obok sterta skrzyń (wybuch je rozrzuci).
    for (int i = 0; i < kPowderBarrels; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / static_cast<float>(kPowderBarrels);
        addLoose(LooseKind::PowderBarrel, ring(depot, a, 5.5f), a);
    }
    const Vec3 depotPile = ring(depot, campYaw, 14.0f);
    addLoose(LooseKind::Crate, depotPile, 0.3f);
    addLoose(LooseKind::Crate, ring(depotPile, side, 2.0f * kCrateHalf + 0.3f), 0.0f);
    const int depotTop = addLoose(LooseKind::Crate, ring(depotPile, side, kCrateHalf + 0.15f), 0.5f);
    physics.body(loose[depotTop].body).position.y += 2.0f * kCrateHalf + 0.02f;
}

// Nowy ruchomy przedmiot stojący na ziemi w punkcie XZ. Skrzynie i beczki zaczynają uśpione - stoją
// spokojnie (beczka na zaokrąglonym dnie nie chwieje się), budzi je dopiero dotyk albo cios.
int World::addLoose(LooseKind kind, const Vec3& ground, float yaw) {
    BodyDesc d;
    d.orientation = yawRotation(yaw);
    float bottom = 0.0f;   // od środka ciała do najniższego punktu
    switch (kind) {
    case LooseKind::Crate:
        d.shape = Shape::box({kCrateHalf, kCrateHalf, kCrateHalf});
        d.mass = kCrateMass;
        d.friction = 0.7f;
        d.restitution = 0.05f;
        bottom = kCrateHalf;
        break;
    case LooseKind::Barrel:
    case LooseKind::PowderBarrel:
        d.shape = Shape::capsule(kBarrelRadius, kBarrelHalf);
        d.mass = kBarrelMass;
        d.friction = 0.5f;
        d.restitution = 0.1f;
        d.angularDamping = 1.5f;   // przewrócona beczka toczy się, ale nie w nieskończoność
        bottom = kBarrelHalf + kBarrelRadius;
        break;
    case LooseKind::Potion:
        d.shape = Shape::sphere(kPotionRadius);
        d.mass = kPotionMass;
        d.restitution = 0.35f;
        d.angularDamping = 1.0f;
        d.linearDamping = 0.3f;
        bottom = kPotionRadius;
        break;
    }
    d.layer = kind == LooseKind::Potion ? kLayerPotion : kLayerLoose;
    d.collidesWith = kind == LooseKind::Potion ? (kLayerStatic | kLayerLoose | kLayerCorpse | kLayerPotion) : ~0u;
    // Wysokość startowa: skrzynia (płaski spód) - najwyższy punkt terenu pod jej narożnikami, beczka i mikstura
    // (zaokrąglony spód) - teren pod środkiem, bo tylko tam dotykają ziemi. Wcześniej beczkę sprawdzaliśmy
    // 2,7 j. od środka (jej połowa wysokości) - na zboczu wisiała w powietrzu, a uśpiona nie spadała.
    float h = heightAt(ground.x, ground.z);
    if (kind == LooseKind::Crate) {
        for (float dx : {-kCrateHalf, kCrateHalf}) {
            for (float dz : {-kCrateHalf, kCrateHalf}) h = std::max(h, heightAt(ground.x + dx, ground.z + dz));
        }
    }
    d.position = {ground.x, h + bottom + 0.02f, ground.z};
    const BodyId id = physics.createBody(d);
    // Skrzynie i beczki startują uśpione - stoją spokojnie (beczka na zaokrąglonym dnie by się kiwała),
    // budzi je dopiero dotyk albo cios. Stoją na ziemi dzięki wysokości startowej wyżej.
    if (kind != LooseKind::Potion) physics.body(id).sleeping = true;
    loose.push_back({kind, id, true, time});
    physics.body(id).userId = static_cast<int>(loose.size()) - 1;
    return static_cast<int>(loose.size()) - 1;
}

// Postać: pionowa kapsuła kinematyczna (stopy w Actor::pos), obrót blokuje gra.
void World::addActorBody(Actor& a) {
    BodyDesc d;
    d.type = BodyType::Kinematic;
    d.shape = Shape::capsule(kActorCapsuleRadius, kActorCapsuleHalf);
    d.position = {a.pos.x, a.pos.y + kActorCenter, a.pos.z};
    d.orientation = yawRotation(a.yaw);
    d.lockRotation = true;
    d.layer = kLayerActor;
    d.collidesWith = kLayerLoose;
    a.body = physics.createBody(d);
}

// =====================================================================================
// Krok fizyki (World::update, po ruchu postaci)
// =====================================================================================

// Żywa postać: kapsuła przestawiona tam, gdzie ustawiła ją gra, z prędkością ruchu - z tej prędkości
// solver liczy, jak mocno pchnąć skrzynię, w którą postać wchodzi.
void World::syncActorBody(const Actor& a) {
    if (!physics.valid(a.body) || physics.body(a.body).isDynamic()) return;
    physics.setTransform(a.body, {a.pos.x, a.pos.y + kActorCenter, a.pos.z}, yawRotation(a.yaw));
    const Vec3 v = a.state == ActorState::Dead ? Vec3{} : Vec3{std::sin(a.yaw) * a.speed, 0.0f, std::cos(a.yaw) * a.speed};
    physics.setVelocity(a.body, v);
}

// Krok fizyki: ciała postaci za postaciami (kinematyczne), krok świata, potem ragdolle i luźne obiekty z powrotem do gry.
void World::updatePhysics(float dt) {
    std::vector<Actor*> actors{&hero, &elder};
    for (auto& e : enemies) actors.push_back(&e);
    for (Actor* a : actors) syncActorBody(*a);

    physics.step(dt);

    for (Actor* a : actors) {
        if (a->ragdoll.active()) {
            // Ragdoll: pozycja postaci (paski, kamera, łupy) to miednica.
            const RigidBody& pelvis = physics.body(a->ragdoll.bodies[0]);
            a->pos = {pelvis.position.x, heightAt(pelvis.position.x, pelvis.position.z), pelvis.position.z};
            continue;
        }
        if (!physics.valid(a->body)) continue;
        const RigidBody& b = physics.body(a->body);
        if (b.isDynamic()) {
            // Pokonana postać leży tam, gdzie upadła - pozycja (paski, łupy, kamera) idzie za ciałem.
            a->pos = {b.position.x, heightAt(b.position.x, b.position.z), b.position.z};
        } else if (a->state != ActorState::Dead) {
            pushOutOfLoose(*a);
        }
    }
    // Ciało goblina znika razem z nim (kCorpseSeconds po śmierci).
    for (auto& e : enemies) {
        if (e.alive) continue;
        if (physics.valid(e.body)) physics.destroyBody(e.body);
        e.body = kInvalidBody;
        if (e.ragdoll.active()) destroyRagdoll(physics, e.ragdoll);
    }
    // Stuknięcia: zderzenia ruchomych przedmiotów i ciał (najwyżej 3 dźwięki na krok).
    int thuds = 0;
    for (const ContactEvent& ev : physics.contactEvents()) {
        if (thuds >= 3) break;
        const bool dynamicA = physics.valid(ev.a) && physics.body(ev.a).isDynamic();
        const bool dynamicB = physics.valid(ev.b) && physics.body(ev.b).isDynamic();
        if (!dynamicA && !dynamicB) continue;
        events.push_back({EventKind::Thud, ev.point, ev.impulse});
        ++thuds;
    }
    // Beczka z prochem, która mocno w coś uderzyła, wybucha prawie od razu.
    for (const ContactEvent& ev : physics.contactEvents()) {
        if (ev.impulse < kPowderImpactSpeed) continue;
        for (BodyId id : {ev.a, ev.b}) {
            if (!physics.valid(id)) continue;
            const int index = physics.body(id).userId;
            if (index >= 0 && index < static_cast<int>(loose.size()) && loose[index].body == id &&
                loose[index].kind == LooseKind::PowderBarrel) {
                lightFuse(loose[index], kPowderChainFuse);
            }
        }
    }
    updatePowder(dt);
    pickUpPotions();
}

// Skrzynia zablokowana (o dom, drzewo, inną skrzynię) nie ustępuje - wtedy to postać się zatrzymuje.
// Lekkie przenikanie zostawiamy fizyce: to ono pcha przedmiot przed postacią.
void World::pushOutOfLoose(Actor& a) {
    const Shape capsule = Shape::capsule(kActorCapsuleRadius, kActorCapsuleHalf);
    for (const LooseObject& o : loose) {
        if (!o.alive || o.kind == LooseKind::Potion || !physics.valid(o.body)) continue;
        const RigidBody& b = physics.body(o.body);
        if (distanceXZ(b.position, a.pos) > 12.0f) continue;
        const ShapeInstance actorShape{&capsule, {a.pos.x, a.pos.y + kActorCenter, a.pos.z}, yawRotation(a.yaw)};
        Manifold m;
        if (!collideShapes(actorShape, {&b.shape, b.position, b.orientation}, m)) continue;
        float depth = 0.0f;
        for (int i = 0; i < m.count; ++i) depth = std::max(depth, m.points[i].depth);
        const float horizontal = std::sqrt(m.normal.x * m.normal.x + m.normal.z * m.normal.z);
        constexpr float kAllowed = 0.35f;
        if (depth <= kAllowed || horizontal < 0.3f) continue;
        const float push = (depth - kAllowed) / horizontal;
        const float nx = a.pos.x - m.normal.x / horizontal * push, nz = a.pos.z - m.normal.z / horizontal * push;
        if (!standable(nx, nz)) continue;
        a.pos.x = nx;
        a.pos.z = nz;
        a.pos.y = heightAt(nx, nz);
    }
}

// Cios bohatera trafia też przedmioty i ciała w stożku ataku: impuls trochę w górę, przyłożony nad
// środkiem - skrzynia odlatuje i koziołkuje, beczka się przewraca.
void World::strikeObjects(const Actor& attacker, const AttackDef& atk) {
    const float speed = &atk == &kHeroHeavy ? kHeavyStrikeSpeed : kLightStrikeSpeed;
    std::vector<BodyId> targets;
    for (LooseObject& o : loose) {
        if (!o.alive || o.kind == LooseKind::Potion) continue;
        targets.push_back(o.body);
        // Uderzona beczka z prochem zapala się - trzeba ją szybko odkopnąć i uciekać.
        if (o.kind == LooseKind::PowderBarrel && o.fuse < 0.0f && physics.valid(o.body) &&
            inStrikeCone(attacker, atk, physics.body(o.body).position)) {
            lightFuse(o, kPowderFuse);
            pushMessage("Lont się pali! Kopnij beczkę w stronę wrogów i uciekaj!");
        }
    }
    for (const Enemy& e : enemies) {
        targets.push_back(e.body);   // leżące kapsuły (żywe gobliny są kinematyczne)
        // Ragdoll: kopnięcie popycha całe ciało (każda część dostaje tę samą prędkość).
        if (e.ragdoll.active() && inStrikeCone(attacker, atk, physics.body(e.ragdoll.bodies[0]).position)) {
            Vec3 dir{e.pos.x - attacker.pos.x, 0.0f, e.pos.z - attacker.pos.z};
            const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
            dir = len > 0.01f ? dir * (1.0f / len) : Vec3{std::sin(attacker.yaw), 0.0f, std::cos(attacker.yaw)};
            for (BodyId part : e.ragdoll.bodies) {
                const RigidBody& b = physics.body(part);
                physics.applyImpulse(part, (dir + Vec3{0.0f, 0.5f, 0.0f}) * (speed * 0.8f / b.invMass));
            }
            events.push_back({EventKind::Thud, e.pos, speed});
        }
    }
    for (BodyId id : targets) {
        if (!physics.valid(id) || !physics.body(id).isDynamic()) continue;
        const RigidBody& b = physics.body(id);
        if (!inStrikeCone(attacker, atk, b.position)) continue;
        Vec3 dir{b.position.x - attacker.pos.x, 0.0f, b.position.z - attacker.pos.z};
        const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        dir = len > 0.01f ? dir * (1.0f / len) : Vec3{std::sin(attacker.yaw), 0.0f, std::cos(attacker.yaw)};
        const float mass = b.invMass > 0.0f ? 1.0f / b.invMass : 0.0f;
        const Vec3 impulse = (dir + Vec3{0.0f, 0.45f, 0.0f}) * (speed * mass);
        physics.applyImpulseAt(id, impulse, b.position + Vec3{0.0f, 1.0f, 0.0f});
        events.push_back({EventKind::Thud, b.position, speed});
    }
}

// Śmierć: kapsuła postaci staje się bezwładnym ciałem i dostaje pchnięcie od strony ciosu na wysokości
// ramion - przewraca się w tę stronę, w którą została uderzona, i zsuwa po zboczu.
void World::toppleActor(Actor& a, const Vec3& from, float strength) {
    Vec3 hitDir{a.pos.x - from.x, 0.0f, a.pos.z - from.z};
    const float hitLen = std::sqrt(hitDir.x * hitDir.x + hitDir.z * hitDir.z);
    hitDir = hitLen > 0.01f ? hitDir * (1.0f / hitLen) : Vec3{-std::sin(a.yaw), 0.0f, -std::cos(a.yaw)};
    const bool isHero = &a == &hero;
    if (!(isHero ? heroRagdoll : goblinRagdoll).empty()) {
        spawnActorRagdoll(a, hitDir, strength);
        return;
    }
    if (!physics.valid(a.body)) return;
    physics.setRotationLocked(a.body, false);
    physics.setBodyType(a.body, BodyType::Dynamic, kCorpseMass);
    physics.setCollisionFilter(a.body, kLayerCorpse, kLayerStatic | kLayerLoose | kLayerCorpse);
    RigidBody& b = physics.body(a.body);
    b.friction = 0.9f;
    b.restitution = 0.0f;
    b.linearDamping = 0.5f;
    b.angularDamping = 2.0f;
    b.linearVelocity = {};
    b.angularVelocity = {};
    Vec3 dir{a.pos.x - from.x, 0.0f, a.pos.z - from.z};
    const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    dir = len > 0.01f ? dir * (1.0f / len) : Vec3{-std::sin(a.yaw), 0.0f, -std::cos(a.yaw)};
    const Vec3 shoulders = b.position + Vec3{0.0f, kActorCapsuleHalf, 0.0f};
    physics.applyImpulseAt(a.body, dir * (strength * kCorpseMass), shoulders);
}

// Ragdoll w miejscu kapsuły: części w pozie spoczynkowej szablonu, obrócone jak postać. Wszystkie dostają
// prędkość od ciosu, a górna część ciała dodatkowe pchnięcie - postać "odlatuje" barkami i pada na plecy.
// Mocny cios (wybuch) podrzuca ciało do góry.
void World::spawnActorRagdoll(Actor& a, const Vec3& dir, float strength) {
    const bool isHero = &a == &hero;
    const RagdollTemplate& tmpl = isHero ? heroRagdoll : goblinRagdoll;
    float scale = kHeroScale;
    if (!isHero) scale = kGoblinScale * static_cast<Enemy&>(a).def->scale;
    if (physics.valid(a.body)) physics.destroyBody(a.body);
    a.body = kInvalidBody;
    RagdollOptions o;
    o.totalMass = kCorpseMass;
    o.layer = kLayerCorpse;
    o.collidesWith = kLayerStatic | kLayerLoose | kLayerCorpse | kLayerPotion;
    o.collisionGroup = ++ragdollGroups_;
    o.velocity = dir * (strength * 0.35f) + Vec3{0.0f, strength * std::max(0.0f, strength - 20.0f) * 0.02f, 0.0f};
    a.ragdoll = spawnRagdoll(physics, tmpl, a.pos, a.yaw, scale, o);
    // Części: 0 miednica, 1 tułów, 2 głowa (kolejność z buildHumanoidRagdollRig).
    for (size_t i = 1; i < a.ragdoll.bodies.size() && i <= 2; ++i) {
        const RigidBody& b = physics.body(a.ragdoll.bodies[i]);
        physics.applyImpulse(a.ragdoll.bodies[i], dir * (strength * 0.6f / b.invMass));
    }
}

// Powrót do życia (bohater w wiosce): z powrotem pionowa kapsuła kinematyczna.
void World::standUpActor(Actor& a) {
    if (a.ragdoll.active()) destroyRagdoll(physics, a.ragdoll);
    if (!physics.valid(a.body)) addActorBody(a);
    physics.setBodyType(a.body, BodyType::Kinematic, 0.0f);
    physics.setRotationLocked(a.body, true);
    physics.setCollisionFilter(a.body, kLayerActor, kLayerLoose);
    RigidBody& b = physics.body(a.body);
    b.angularVelocity = {};
    b.linearVelocity = {};
    syncActorBody(a);
}

// Mikstura wylatuje z pokonanego goblina w bok i w górę, odbija się i toczy po ziemi.
void World::dropPotion(const Vec3& pos) {
    const int index = addLoose(LooseKind::Potion, pos, 0.0f);
    RigidBody& b = physics.body(loose[index].body);
    b.position.y += 5.0f;
    const float a = random01() * 6.2831853f;
    b.linearVelocity = {std::sin(a) * 7.0f, 16.0f, std::cos(a) * 7.0f};
    b.angularVelocity = {random01() * 4.0f, 0.0f, random01() * 4.0f};
}

// Bohater podnosi mikstury leżące blisko (nie od razu po wypadnięciu - 0,5 s).
void World::pickUpPotions() {
    if (hero.state == ActorState::Dead) return;
    for (LooseObject& o : loose) {
        if (!o.alive || o.kind != LooseKind::Potion || time - o.spawnTime < 0.5f || !physics.valid(o.body)) continue;
        const RigidBody& b = physics.body(o.body);
        if (distanceXZ(b.position, hero.pos) > kPotionPickupRange || std::abs(b.position.y - hero.pos.y) > 10.0f) continue;
        o.alive = false;
        physics.destroyBody(o.body);
        o.body = kInvalidBody;
        ++hero.potions;
        events.push_back({EventKind::PotionPicked, hero.pos, 1.0f});
        pushMessage("Podnosisz miksturę (Q - wypij)");
    }
}

// =====================================================================================
// Odczyt dla prezentacji
// =====================================================================================

void World::actorPose(const Actor& a, Vec3& feet, Quaternion& orientation) const {
    if (physics.valid(a.body) && physics.body(a.body).isDynamic()) {
        const RigidBody& b = physics.body(a.body);
        orientation = b.orientation;
        feet = b.position + rotateVector(b.orientation, {0.0f, -kActorCenter, 0.0f});
        return;
    }
    feet = a.pos;
    orientation = yawRotation(a.yaw);
}

// Ile beczek prochu zostało (misja 2).
int World::powderLeft() const {
    int n = 0;
    for (const LooseObject& o : loose) n += o.alive && o.kind == LooseKind::PowderBarrel ? 1 : 0;
    return n;
}

// =====================================================================================
// Proch: lont i wybuch
// =====================================================================================

// Lont: krótszy z obecnego i nowego (beczka w zasięgu wybuchu odpala się szybciej niż od ciosu).
void World::lightFuse(LooseObject& o, float seconds) {
    if (!o.alive || o.kind != LooseKind::PowderBarrel) return;
    if (o.fuse < 0.0f) events.push_back({EventKind::FuseLit, physics.body(o.body).position, seconds});
    o.fuse = o.fuse < 0.0f ? seconds : std::min(o.fuse, seconds);
}

// Beczki prochu: zamoknięte w wodzie są stracone, zapalony lont odlicza do wybuchu.
void World::updatePowder(float dt) {
    for (size_t i = 0; i < loose.size(); ++i) {
        LooseObject& o = loose[i];
        if (!o.alive || o.kind != LooseKind::PowderBarrel) continue;
        // Beczka w wodzie: proch zamókł - już nie wybuchnie, liczy się jako zniszczona.
        const RigidBody& b = physics.body(o.body);
        if (b.position.y < terrain_.waterLevel) {
            o.alive = false;
            physics.destroyBody(o.body);
            o.body = kInvalidBody;
            pushMessage("Beczka wpadła do wody - proch zamókł");
            continue;
        }
        if (o.fuse < 0.0f) continue;
        o.fuse -= dt;
        if (o.fuse <= 0.0f) explode(i);
    }
}

// Wybuch: siła maleje liniowo z odległością (1 w środku, 0 na brzegu promienia).
//   postacie - obrażenia (pokonane padają jako ragdolle odrzucone od środka wybuchu),
//   ciała    - impuls od środka i w górę (skrzynie, beczki, leżące ragdolle, mikstury),
//   beczki z prochem w zasięgu - lont prawie od razu (reakcja łańcuchowa).
void World::explode(size_t index) {
    LooseObject& barrel = loose[index];
    const Vec3 center = physics.body(barrel.body).position;
    barrel.alive = false;
    physics.destroyBody(barrel.body);
    barrel.body = kInvalidBody;
    events.push_back({EventKind::Explosion, center, kBlastRadius});

    auto falloff = [&](const Vec3& p) { return std::max(0.0f, 1.0f - length(p - center) / kBlastRadius); };
    for (size_t i = 0; i < enemies.size(); ++i) {
        Enemy& e = enemies[i];
        if (!e.alive || e.state == ActorState::Dead) continue;
        const float f = falloff({e.pos.x, e.pos.y + kActorCenter, e.pos.z});
        if (f > 0.0f) damageEnemy(static_cast<int>(i), kBlastDamage * f, center, 5.0f * f, kDeathPushSpeed + kBlastSpeed * f);
    }
    if (hero.state != ActorState::Dead) {
        const float f = falloff({hero.pos.x, hero.pos.y + kActorCenter, hero.pos.z});
        if (f > 0.0f) damageHero(kBlastDamage * kBlastHeroFactor * f, center, 4.0f * f, kDeathPushSpeed + kBlastSpeed * f);
    }
    for (BodyId id : physics.overlapSphere(center, kBlastRadius)) {
        const RigidBody& b = physics.body(id);
        if (!b.isDynamic()) continue;
        const float f = falloff(b.position);
        Vec3 dir = b.position - center;
        const float len = length(dir);
        dir = len > 0.01f ? dir * (1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
        dir = normalize(dir + Vec3{0.0f, 0.6f, 0.0f});
        physics.applyImpulseAt(id, dir * (kBlastSpeed * f / b.invMass), b.position + Vec3{0.0f, 0.5f, 0.0f});
    }
    for (LooseObject& o : loose) {
        if (o.alive && o.kind == LooseKind::PowderBarrel && falloff(physics.body(o.body).position) > 0.0f) {
            lightFuse(o, kPowderChainFuse + 0.15f * random01());
        }
    }
}

// Ciało fizyki luźnego obiektu (nullptr - obiekt zniknął).
const RigidBody* World::looseBody(size_t index) const {
    if (index >= loose.size() || !loose[index].alive || !physics.valid(loose[index].body)) return nullptr;
    return &physics.body(loose[index].body);
}

} // namespace rpg
