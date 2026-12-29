// Start, pętla klatki i narzędzia gracza: strzał, chwytanie i rzut, wybuch, stawianie ciał, tryb postaci.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstdlib>

#include "camera/camera_component.h"
#include "camera/camera_controller.h"
#include "camera/fly_camera.h"
#include "core/entity.h"
#include "core/logger.h"
#include "physics_demo.h"
#include "render/renderer.h"
#include "scene/scene.h"
#include "core/env.h"

namespace physdemo {

namespace {
constexpr float kBallSpeed = 45.0f;     // m/s - zwykły strzał
// Pocisk (F): mała kula 200 m/s = 83 cm na podkrok fizyki (1/240 s) - dużo więcej niż pocisk (10 cm)
// i cienka ściana (10 cm) razem, więc bez CCD zwykle przelatuje przez ścianę na wylot (żadne położenie
// z kolejnych podkroków nie wypada w ścianie). Zwykła kula 45 m/s zatrzymuje się już dzięki podkrokom.
constexpr float kBulletSpeed = 200.0f;
constexpr float kBulletRadius = 0.05f;
constexpr float kThrowSpeed = 22.0f;
constexpr float kExplosionRadius = 7.0f;
constexpr float kExplosionSpeed = 14.0f;
constexpr float kWalkSpeed = 5.0f, kJumpSpeed = 5.5f;
} // namespace

// Start: silnik z fizyką na wspólnej puli wątków, czcionka, światło, kamera, materiały, scena.
bool PhysicsDemo::initialize() {
    if (!engine_.initialize("engine3d: fizyka - plac zabaw", 1440, 900)) return false;
    engine_.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 32);
    engine_.getRenderer()->setClearColor(0.55f, 0.68f, 0.88f, 1.0f);
    engine_.getRenderer()->setLightingEnabled(true);
    engine_.getRenderer()->setShadowsEnabled(true);
    engine_.getRenderer()->configureDirectionalShadow(80.0f);
    engine_.getRenderer()->setAmbientStrength(0.4f);
    engine_.getRenderer()->setAmbientGroundColor(0.5f, 0.46f, 0.36f);
    FlyCamera::bindDefaultKeys(engine_.inputActions());
    applyPadLayout();

    gui_ = std::make_shared<GuiMgr>();
    gui_->useEngineText(engine_);
    gui_->enableCursor(false);
    engine_.getRenderer()->addFeature(gui_);

    scene_ = engine_.getSceneManager()->activeScene();
    if (!scene_) return false;
    scene_->createDirectionalLight("sun", normalize(Vec3{-0.45f, -1.0f, -0.35f}), {1.0f, 0.96f, 0.88f}, 2.4f);
    camera_ = scene_->createEntity("camera")->addComponent<CameraComponent>();
    camera_->fieldOfViewDegrees = 60.0f;
    camera_->nearPlane = 0.1f;
    camera_->farPlane = 600.0f;
    scene_->setActiveCamera(camera_);
    lookAt({0.0f, 6.0f, -6.0f}, {0.0f, 2.0f, 10.0f});

    characterSettings_.radius = 0.35f;
    characterSettings_.halfHeight = 0.55f;
    characterSettings_.stepHeight = 0.3f;
    characterSettings_.maxSlopeDegrees = 40.0f;
    characterSettings_.groundSnap = 0.25f;

    createMaterials();
    createGroundMesh();
    buildScene();

    test_ = env::flag("PHYS_TEST").value_or(false);
    if (const auto d = env::integer("PHYS_DEBUG")) debugMode_ = std::clamp(*d, 0, 3);
    if (test_) showHelp_ = false;
    // PHYS_LOOK=ex,ey,ez,tx,ty,tz - kamera od startu (zrzuty ekranu wybranej części sceny).
    if (const char* look = env::get("PHYS_LOOK")) {
        float v[6];
        if (std::sscanf(look, "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            lookAt({v[0], v[1], v[2]}, {v[3], v[4], v[5]});
            showHelp_ = false;
        }
    }
    LOG_INFO("Plac zabaw fizyki: {} ciał, {} przegubów", physics_.bodyCount(), physics_.jointInfos().size());
    return true;
}

// Pętla gry: onUpdate woła update (wejście, fizyka, modele, HUD) - w teście ze stałym krokiem 1/60 s na klatkę.
void PhysicsDemo::run() {
    engine_.onUpdate = [this](float dt, Engine& e) {
        (void)e;
        // Test (PHYS_TEST): każda klatka to dokładnie jeden krok fizyki (1/60 s), niezależnie od FPS. Kroki testu
        // liczone są w klatkach - z prawdziwym czasem klatki (75 Hz, zacięcia) między sprawdzeniami upływało
        // różnie dużo czasu symulacji i testy (auto, domino) losowo nie przechodziły.
        if (test_) dt = PhysicsWorld::kFixedStep;
        update(dt);
    };
    engine_.run();
}

// Układ pada (lista: kPadControls w demo_hud.cpp). Spusty strzelają i chwytają, a w aucie są gazem i hamulcem - wtedy nie
// przypisujemy im przycisków myszy i updateVehicle czyta je wprost, z siłą wciśnięcia.
void PhysicsDemo::applyPadLayout() {
    GamepadLayout pad = GamepadLayout::game();
    pad.key(PadButton::A, SDL_SCANCODE_SPACE).key(PadButton::B, SDL_SCANCODE_B).key(PadButton::Y, SDL_SCANCODE_C);
    pad.key(PadButton::LB, SDL_SCANCODE_LSHIFT).key(PadButton::View, SDL_SCANCODE_H);
    if (!vehicleMode_) {
        pad.axisMouse(PadAxis::RT, 0).axisMouse(PadAxis::LT, 1);
        pad.key(PadButton::X, SDL_SCANCODE_E).key(PadButton::RB, SDL_SCANCODE_F).key(PadButton::LeftStick, SDL_SCANCODE_LCTRL);
        pad.key(PadButton::Up, SDL_SCANCODE_1).key(PadButton::Right, SDL_SCANCODE_2);
        pad.key(PadButton::Down, SDL_SCANCODE_3).key(PadButton::Left, SDL_SCANCODE_4);
    }
    engine_.gamepad().setGameLayout(pad);
}

// Ustawia kamerę (i jej kontroler) w punkcie, patrzącą na cel.
void PhysicsDemo::lookAt(const Vec3& eye, const Vec3& target) {
    camera_->getOwner()->transform().position = eye;
    camera_->target = target;
    engine_.getCameraController()->setPositionAndTarget(eye, target);
}

Vec3 PhysicsDemo::aimOrigin() const { return camera_->getOwner()->transform().position; }
Vec3 PhysicsDemo::aimDirection() const { return normalize(camera_->target - aimOrigin()); }

// Klatka: klawisze -> kamera albo postać -> narzędzia -> krok fizyki -> modele -> HUD i debuger.
void PhysicsDemo::update(float dt) {
    screenW_ = static_cast<float>(engine_.getRenderer()->width());
    screenH_ = static_cast<float>(engine_.getRenderer()->height());
    const InputSnapshot& in = engine_.input();
    gui_->update(in, *engine_.getPlatform(), screenW_, screenH_);
    if (engine_.keyPressed(SDL_SCANCODE_ESCAPE)) engine_.requestQuit();
    if (engine_.keyPressed(SDL_SCANCODE_F3)) debugMode_ = (debugMode_ + 1) % 4;
    if (engine_.keyPressed(SDL_SCANCODE_V)) hideModels_ = !hideModels_;
    if (engine_.keyPressed(SDL_SCANCODE_H)) toggleHelp(showHelp_, padHelp_, in);
    if (engine_.keyPressed(SDL_SCANCODE_P)) paused_ = !paused_;
    if (engine_.keyPressed(SDL_SCANCODE_N)) stepOnce_ = true;
    if (engine_.keyPressed(SDL_SCANCODE_T)) slowMotion_ = !slowMotion_;
    if (engine_.keyPressed(SDL_SCANCODE_X)) physics_.continuousCollision = !physics_.continuousCollision;
    if (engine_.keyPressed(SDL_SCANCODE_C)) {
        if (vehicleMode_) toggleVehicle();
        toggleCharacter();
    }
    if (engine_.keyPressed(SDL_SCANCODE_B)) toggleVehicle();
    if (engine_.keyPressed(SDL_SCANCODE_R)) {
        clearScene();
        buildScene();
    }

    updateMovingPlatform(dt);
    if (vehicleMode_) updateVehicle(dt);
    else if (characterMode_) updateCharacter(dt);
    else FlyCamera::update(engine_, dt, engine_.input().keys[SDL_SCANCODE_LSHIFT] ? 18.0f : 7.0f);

    // Narzędzia: PPM łapie / puszcza, LPM strzela albo rzuca trzymanym, kółko - odległość trzymania.
    if (!test_) {
        if (engine_.mousePressed(1)) tryGrab();
        if (!engine_.mouseDown(1) && held_ != kInvalidBody) held_ = kInvalidBody;   // puszczony PPM - ciało leci dalej
        if (!engine_.mouseDown(1) && heldCloth_ >= 0) releaseCloth();
        if (engine_.mousePressed(0)) {
            if (heldCloth_ >= 0) releaseCloth();
            else if (held_ != kInvalidBody) throwHeld();
            else shootBall(kBallSpeed);
        }
        if (engine_.keyPressed(SDL_SCANCODE_F)) shootBall(kBulletSpeed, kBulletRadius);
        if (engine_.keyPressed(SDL_SCANCODE_E)) explode();
        const int spawnKeys[5] = {SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4, SDL_SCANCODE_5};
        for (int k = 0; k < 5; ++k) {
            if (engine_.keyPressed(spawnKeys[k])) spawnInFront(k);
        }
        holdDistance_ = std::clamp(holdDistance_ + in.mouseWheelF * 0.5f, 2.0f, 20.0f);
    }
    if (test_) runTestStep();

    updateGrab(dt);
    updateSweeper(dt);
    updateExperiments(dt);
    stepPhysics(dt);
    updateZoneStats();
    removeFallen();
    syncEntities();
    drawDebug();
    drawHud();
    if (showHelp_) drawHelp();
    gui_->renderGui();
}

// Krok fizyki: pauza, pojedynczy krok (N), zwolnione tempo (T).
void PhysicsDemo::stepPhysics(float dt) {
    float simDt = std::min(dt, 0.1f) * (slowMotion_ ? 0.25f : 1.0f);
    if (paused_) simDt = stepOnce_ ? PhysicsWorld::kFixedStep : 0.0f;
    stepOnce_ = false;
    if (simDt <= 0.0f) return;
    car_.update(physics_, simDt);   // siły zawieszenia i opon na ten krok
    updateCloths(simDt);            // liny i tkaniny przed światem - ich impulsy zmieniają prędkości ciał
    physics_.step(simDt);
    processFractures();             // mocne uderzenia rozbijają bryły (zdarzenia z tego kroku)
}

// Kula wystrzelona z kamery (szybka - CCD pilnuje, żeby nie przeleciała przez cienką ścianę).
void PhysicsDemo::shootBall(float speed, float radius) {
    BodyDesc d;
    d.shape = Shape::sphere(radius);
    d.position = aimOrigin() + aimDirection() * 1.0f;
    d.linearVelocity = aimDirection() * speed;
    d.mass = 2.0f;
    d.restitution = 0.3f;
    addBody(d, {0.95f, 0.85f, 0.2f});
}

// Chwyt: promień z celownika; trafione ciało dynamiczne jest "niesione" przed kamerą (updateGrab).
// Tkaniny i liny też: promień w ich trójkąty / odcinki - wygrywa bliższe trafienie (bryła albo tkanina).
bool PhysicsDemo::tryGrab() {
    const RaycastHit hit = physics_.raycast(aimOrigin(), aimDirection(), 40.0f, ~0u, false);
    const float bodyDist = hit.hit ? hit.distance : 40.0f;
    int clothIndex = -1;
    ClothRayHit clothHit;
    for (size_t i = 0; i < cloths_.size(); ++i) {
        const ClothRayHit h = cloths_[i].cloth.raycast(aimOrigin(), aimDirection(), clothHit.hit ? clothHit.distance : bodyDist);
        if (h.hit) {
            clothHit = h;
            clothIndex = static_cast<int>(i);
        }
    }
    if (clothIndex >= 0) {
        heldCloth_ = clothIndex;
        holdDistance_ = std::clamp(clothHit.distance, 1.5f, 15.0f);
        cloths_[static_cast<size_t>(clothIndex)].cloth.grab(clothHit.particle, aimOrigin() + aimDirection() * holdDistance_);
        return true;
    }
    if (!hit.hit || hit.body < 0 || !physics_.body(hit.body).isDynamic() || hit.body == characterBody_) return false;
    held_ = hit.body;
    holdDistance_ = std::clamp(hit.distance, 2.5f, 15.0f);
    physics_.wake(held_);
    return true;
}

// Niesienie: prędkość ciała ustawiana tak, by w ~0,1 s doszło do punktu przed kamerą ("sprężyna" na
// prędkości). Ciało dalej zderza się z innymi - można nim przepychać i burzyć stosy. Obrót wygaszany.
void PhysicsDemo::updateGrab(float dt) {
    (void)dt;
    if (heldCloth_ >= 0 && heldCloth_ < static_cast<int>(cloths_.size())) {
        // Tkanina: punkt chwytu idzie za celownikiem, więz ciągnie do niego cząstkę (tkanina.step w stepPhysics).
        cloths_[static_cast<size_t>(heldCloth_)].cloth.moveGrab(aimOrigin() + aimDirection() * holdDistance_);
        return;
    }
    if (held_ == kInvalidBody || !physics_.valid(held_)) {
        held_ = kInvalidBody;
        return;
    }
    RigidBody& b = physics_.body(held_);
    const Vec3 target = aimOrigin() + aimDirection() * holdDistance_;
    const Vec3 toTarget = target - b.position;
    Vec3 v = toTarget * 10.0f;
    const float maxSpeed = 25.0f;
    const float len = length(v);
    if (len > maxSpeed) v = v * (maxSpeed / len);
    physics_.setVelocity(held_, v);
    b.angularVelocity = b.angularVelocity * 0.9f;
}

// Puszcza trzymaną tkaninę.
void PhysicsDemo::releaseCloth() {
    if (heldCloth_ >= 0 && heldCloth_ < static_cast<int>(cloths_.size())) cloths_[static_cast<size_t>(heldCloth_)].cloth.release();
    heldCloth_ = -1;
}

// Rzuca trzymane ciało w kierunku celownika.
void PhysicsDemo::throwHeld() {
    if (held_ == kInvalidBody) return;
    physics_.setVelocity(held_, aimDirection() * kThrowSpeed);
    held_ = kInvalidBody;
}

// Wybuch w miejscu celownika: ciała w promieniu dostają impuls od środka (słabnący z odległością)
// przyłożony nad środkiem masy - podskakują i koziołkują.
void PhysicsDemo::explode() {
    const RaycastHit hit = physics_.raycast(aimOrigin(), aimDirection(), 80.0f);
    if (!hit.hit) return;
    const Vec3 center = hit.point;
    breakInRadius(center, 0.35f * kExplosionRadius);   // najpierw rozpad (bliżej niż 2,5 m) - odłamki dostaną impuls jak inne ciała
    for (BodyId id : physics_.overlapSphere(center, kExplosionRadius)) {
        const RigidBody& b = physics_.body(id);
        if (!b.isDynamic() || id == characterBody_) continue;
        Vec3 dir = b.position - center;
        const float d = length(dir);
        const float f = std::max(0.0f, 1.0f - d / kExplosionRadius);
        dir = d > 0.01f ? dir * (1.0f / d) : Vec3{0.0f, 1.0f, 0.0f};
        dir = normalize(dir + Vec3{0.0f, 0.8f, 0.0f});
        physics_.applyImpulseAt(id, dir * (kExplosionSpeed * f / b.invMass), b.position + Vec3{0.0f, 0.2f, 0.0f});
    }
}

// 1 skrzynia, 2 kula, 3 kapsuła, 4 ragdoll, 5 wieża 5 skrzyń - przed kamerą.
void PhysicsDemo::spawnInFront(int kind) {
    const Vec3 f = aimDirection();
    Vec3 p = aimOrigin() + Vec3{f.x, 0.0f, f.z} * 5.0f;
    p.y = std::max(p.y, 1.5f);
    if (kind == 3) {
        createRagdoll({p.x, 0.0f, p.z}, std::atan2(-f.x, -f.z));
        return;
    }
    const int count = kind == 4 ? 5 : 1;
    for (int i = 0; i < count; ++i) {
        BodyDesc d;
        d.mass = 3.0f;
        Vec3 color{0.72f, 0.5f, 0.28f};
        if (kind == 1) {
            d.shape = Shape::sphere(0.45f);
            color = {0.85f, 0.25f, 0.2f};
        } else if (kind == 2) {
            d.shape = Shape::capsule(0.3f, 0.45f);
            color = {0.25f, 0.5f, 0.85f};
        } else {
            d.shape = Shape::box({0.45f, 0.45f, 0.45f});
        }
        d.position = kind == 4 ? Vec3{p.x, 0.46f + 0.92f * static_cast<float>(i), p.z} : p;
        addBody(d, color);
    }
}

// Tryb postaci (C): kapsuła z kontrolerem postaci (moveCharacter) - chodzenie WASD, skok spacją, schody
// do 0,3 m, zbocza do 40 st., ślizg po ścianach. Kamera z oczu. Kinematyczna kopia kapsuły pcha skrzynie.
void PhysicsDemo::toggleCharacter() {
    characterMode_ = !characterMode_;
    if (characterMode_) {
        const Vec3 eye = aimOrigin();
        const Vec3 f = aimDirection();
        characterYaw_ = std::atan2(f.x, f.z);
        characterPitch_ = 0.0f;
        characterPos_ = {eye.x, physics_.terrain()(eye.x, eye.z) + characterSettings_.radius + characterSettings_.halfHeight + 0.5f, eye.z};
        characterVy_ = 0.0f;
        characterGroundBody_ = kInvalidBody;
        BodyDesc d;
        d.type = BodyType::Kinematic;
        d.shape = Shape::capsule(characterSettings_.radius, characterSettings_.halfHeight);
        d.position = characterPos_;
        characterBody_ = physics_.createBody(d);
        characterSettings_.ignoreBody = characterBody_;
    } else {
        if (physics_.valid(characterBody_)) physics_.destroyBody(characterBody_);
        characterBody_ = kInvalidBody;
        characterGroundBody_ = kInvalidBody;
        lookAt(aimOrigin(), aimOrigin() + aimDirection());
    }
}

// Tryb postaci: mysz obraca, WASD - ruch kapsuły kontrolerem postaci (ślizg po ścianach, stopnie, skok), kamera za głową.
void PhysicsDemo::updateCharacter(float dt) {
    const InputSnapshot& in = engine_.input();
    characterYaw_ -= static_cast<float>(in.mouseDeltaX) * 0.003f;
    characterPitch_ = std::clamp(characterPitch_ - static_cast<float>(in.mouseDeltaY) * 0.003f, -1.4f, 1.4f);
    const Vec3 forward{std::sin(characterYaw_), 0.0f, std::cos(characterYaw_)};
    const Vec3 right{forward.z, 0.0f, -forward.x};
    Vec3 move{};
    move += forward * (engine_.actionValue(FlyCamera::kMoveForward) - engine_.actionValue(FlyCamera::kMoveBackward));
    move += right * (engine_.actionValue(FlyCamera::kMoveLeft) - engine_.actionValue(FlyCamera::kMoveRight));
    if (test_) move = testWalk_;
    // Pół gałki pada = pół prędkości, ale na ukos nie szybciej niż prosto.
    if (const float len = length(move); len > 0.01f) move = move * (1.0f / std::max(1.0f, len)) * (kWalkSpeed * (in.keys[SDL_SCANCODE_LSHIFT] ? 2.0f : 1.0f));
    if (characterGround_ && engine_.keyPressed(SDL_SCANCODE_SPACE)) characterVy_ = kJumpSpeed;
    characterVy_ -= 9.81f * dt;
    Vec3 displacement{move.x * dt, characterVy_ * dt, move.z * dt};
    // Ruchoma platforma pod stopami niesie postać (prędkość z poprzedniej klatki).
    if (characterGround_ && characterGroundBody_ >= 0 && physics_.valid(characterGroundBody_)) {
        const RigidBody& ground = physics_.body(characterGroundBody_);
        const Vec3 platformV = ground.linearVelocity + cross(ground.angularVelocity, characterPos_ - ground.position);
        displacement += platformV * dt;
    }
    const CharacterMove m = moveCharacter(physics_, characterSettings_, characterPos_, displacement);
    const Vec3 velocity = (m.position - characterPos_) * (1.0f / std::max(dt, 1e-4f));
    characterPos_ = m.position;
    characterGround_ = m.onGround;
    characterGroundBody_ = m.onGround ? m.groundBody : kInvalidBody;
    if (m.onGround && characterVy_ < 0.0f) characterVy_ = 0.0f;
    if (physics_.valid(characterBody_)) {
        physics_.setTransform(characterBody_, characterPos_, {0, 0, 0, 1});
        physics_.setVelocity(characterBody_, velocity);
    }
    const Vec3 eye{characterPos_.x, characterPos_.y + characterSettings_.halfHeight + 0.2f, characterPos_.z};
    const Vec3 look{std::sin(characterYaw_) * std::cos(characterPitch_), std::sin(characterPitch_),
                    std::cos(characterYaw_) * std::cos(characterPitch_)};
    camera_->getOwner()->transform().position = eye;
    camera_->target = eye + look;
}

// Ramię kinematyczne: obrót kodu gry; prędkość kątowa podana fizyce, żeby kontakty wiedziały, jak szybko pcha.
void PhysicsDemo::updateSweeper(float dt) {
    if (!physics_.valid(sweeper_) || paused_) return;
    const float speed = 0.8f * (slowMotion_ ? 0.25f : 1.0f);
    sweeperAngle_ += speed * dt;
    RigidBody& b = physics_.body(sweeper_);
    physics_.setTransform(sweeper_, b.position, quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, sweeperAngle_));
    b.angularVelocity = {0.0f, speed, 0.0f};
}

// Kinematyczna platforma: kod gry przesuwa ją po sinusie i podaje prędkość fizyce (kontakty wiedzą, że pcha).
void PhysicsDemo::updateMovingPlatform(float dt) {
    if (!physics_.valid(movingPlatform_)) return;
    if (paused_ && !stepOnce_) return;
    const float speed = slowMotion_ ? 0.25f : 1.0f;
    movingPlatformPhase_ += 0.8f * speed * dt;
    Vec3 pos = movingPlatformHome_;
    pos.z += 2.5f * std::sin(movingPlatformPhase_);
    const Vec3 velocity{0.0f, 0.0f, 2.5f * 0.8f * speed * std::cos(movingPlatformPhase_)};
    physics_.setTransform(movingPlatform_, pos, {0, 0, 0, 1});
    physics_.setVelocity(movingPlatform_, velocity);
}

// Ciała, które spadły poza świat (wystrzelone kule, zrzucone skrzynie) - usuwamy razem z modelem.
void PhysicsDemo::removeFallen() {
    for (auto it = views_.begin(); it != views_.end();) {
        if (physics_.valid(it->id) && (physics_.body(it->id).position.y < -30.0f || length(physics_.body(it->id).position) > 400.0f)) {
            physics_.destroyBody(it->id);
            forgetBreakable(it->id);
            if (!it->ownedMesh.empty()) {
                engine_.getMeshManager()->removeMesh(it->ownedMesh);
                --fragments_;
            }
            scene_->removeEntity(it->entity);
            it = views_.erase(it);
        } else {
            ++it;
        }
    }
}

} // namespace physdemo
