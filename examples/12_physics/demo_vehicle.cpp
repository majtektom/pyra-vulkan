// Pojazd na promieniach: auto stojące na scenie, wsiadanie (B), sterowanie, kamera za autem, modele kół.
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

#include "camera/camera_component.h"
#include "camera/fly_camera.h"
#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "physics_demo.h"
#include "scene/scene.h"

namespace physdemo {

namespace {
constexpr float kWheelRadius = 0.38f;
const Vec3 kCarColor{0.8f, 0.15f, 0.12f};
} // namespace

// Auto: nadwozie (kształt złożony - podwozie i kabina, środek masy nisko), 4 koła na promieniach, napęd na tył.
void PhysicsDemo::createVehicle() {
    if (!carShape_) {
        carShape_ = CompoundShape::create({{Shape::box({0.95f, 0.28f, 2.1f}), {0.0f, 0.0f, 0.0f}, {0, 0, 0, 1}},
                                           {Shape::box({0.8f, 0.3f, 1.0f}), {0.0f, 0.55f, -0.3f}, {0, 0, 0, 1}}});
    }
    BodyDesc d;
    d.shape = Shape::compoundOf(carShape_);
    d.position = Vec3{-22.0f, 1.1f, -34.0f} + carShape_->centerOffset();
    d.orientation = quaternionFromAxisAngle({0, 1, 0}, 1.5708f);   // przodem do +X
    d.mass = 1200.0f;
    d.angularDamping = 0.5f;
    const BodyId chassis = addBody(d, kCarColor);
    std::vector<WheelDesc> wheels;
    for (int i = 0; i < 4; ++i) {
        const bool front = i < 2;
        WheelDesc w;
        // Mocowanie w układzie nadwozia (środek masy jest nad podwoziem - odejmujemy przesunięcie).
        w.attach = Vec3{(i % 2) ? -0.85f : 0.85f, -0.05f, front ? 1.45f : -1.35f} - carShape_->centerOffset();
        w.restLength = 0.4f;
        w.radius = kWheelRadius;
        w.steer = front;
        w.drive = !front;
        w.handbrake = !front;
        wheels.push_back(w);
    }
    VehicleDesc vd;
    vd.engineForce = 7000.0f;
    car_ = Vehicle(chassis, vd, wheels);

    // Modele kół: walec z osią X (MeshBuilder buduje walec wzdłuż Y - obracamy wierzchołki).
    if (std::find(builtMeshes_.begin(), builtMeshes_.end(), "phys_wheel") == builtMeshes_.end()) {
        MeshBuilder b;
        b.cylinder({0, -0.13f, 0}, kWheelRadius, 0.26f, 16, {0.12f, 0.12f, 0.12f});
        b.box({0, 0, 0}, {0.28f, 0.08f, kWheelRadius * 1.2f}, {0.7f, 0.7f, 0.72f});   // szprycha - widać obrót
        MeshData m = b.build();
        const Quaternion toX = quaternionFromAxisAngle({0, 0, 1}, 1.5708f);
        for (Vertex& v : m.vertices) {
            const Vec3 p = rotateVector(toX, {v.position[0], v.position[1], v.position[2]});
            const Vec3 n = rotateVector(toX, {v.normal[0], v.normal[1], v.normal[2]});
            v.position = {p.x, p.y, p.z};
            v.normal = {n.x, n.y, n.z};
        }
        engine_.getMeshManager()->loadMesh("phys_wheel", m);
        builtMeshes_.push_back("phys_wheel");
    }
    wheelEntities_.clear();
    for (int i = 0; i < 4; ++i) {
        Entity* e = scene_->createEntity("wheel_" + std::to_string(i));
        e->addComponent<MeshComponent>("phys_wheel")->materialHandle = material_;
        wheelEntities_.push_back(e);
    }
}

// Usuwa koła pojazdu ze sceny i zeruje pojazd.
void PhysicsDemo::removeVehicle() {
    for (Entity* e : wheelEntities_) scene_->removeEntity(e);
    wheelEntities_.clear();
    vehicleMode_ = false;
    applyPadLayout();
    car_ = Vehicle{};
}

// Wsiada/wysiada z auta (wysiadając - ręczny); kamera jedzie za autem.
void PhysicsDemo::toggleVehicle() {
    if (!physics_.valid(car_.chassis())) return;
    vehicleMode_ = !vehicleMode_;
    applyPadLayout();
    if (characterMode_) toggleCharacter();
    if (!vehicleMode_) {
        car_.setInput(0.0f, 0.0f, 1.0f, true);   // wysiadając zaciągamy ręczny
        lookAt(aimOrigin(), aimOrigin() + aimDirection());
    }
}

// Sterowanie: W/S gaz i wsteczny, A/D skręt, Spacja hamulec, Shift ręczny. Kamera podąża za autem.
void PhysicsDemo::updateVehicle(float dt) {
    const InputSnapshot& in = engine_.input();
    float throttle = 0.0f, steer = 0.0f;
    if (test_) {
        throttle = testThrottle_;
        steer = testSteer_;
    } else {
        // Pad: RT gaz, LT hamulec i wsteczny, lewa gałka skręca (gałka w przód nie daje gazu - przeszkadzałaby w skręcaniu).
        throttle = in.gamepad.axis(PadAxis::RT) - in.gamepad.axis(PadAxis::LT);
        if (in.keys[SDL_SCANCODE_W]) throttle += 1.0f;
        if (in.keys[SDL_SCANCODE_S]) throttle -= 1.0f;
        throttle = std::clamp(throttle, -1.0f, 1.0f);
        steer = engine_.actionValue(FlyCamera::kMoveLeft) - engine_.actionValue(FlyCamera::kMoveRight);
    }
    // S przy jeździe do przodu hamuje, a dopiero po zatrzymaniu włącza wsteczny.
    const float speed = car_.forwardSpeed(physics_);
    float brake = in.keys[SDL_SCANCODE_SPACE] ? 1.0f : 0.0f;
    if (throttle < 0.0f && speed > 1.0f) {
        brake = 1.0f;
        throttle = 0.0f;
    }
    // Im szybciej, tym mniejszy skręt (przy 30 m/s połowa) - przy dużej prędkości łatwo o poślizg.
    steer *= 1.0f / (1.0f + std::abs(speed) / 30.0f);
    car_.setInput(throttle, steer, brake, in.keys[SDL_SCANCODE_LSHIFT]);

    // Kamera za autem (wygładzona), patrzy trochę przed maskę.
    const RigidBody& b = physics_.body(car_.chassis());
    Vec3 fwd = rotateVector(b.orientation, {0, 0, 1});
    fwd = normalize(Vec3{fwd.x, 0.0f, fwd.z});
    const Vec3 eye = b.position - fwd * 8.0f + Vec3{0.0f, 3.2f, 0.0f};
    const float k = 1.0f - std::exp(-dt * 5.0f);
    carCamEye_ = lengthSq(carCamEye_) < 1e-6f ? eye : carCamEye_ + (eye - carCamEye_) * k;
    lookAt(carCamEye_, b.position + fwd * 4.0f + Vec3{0.0f, 0.8f, 0.0f});
}

// Modele kół z położenia i obrotu każdego koła (zawieszenie, skręt, toczenie).
void PhysicsDemo::syncVehicle() {
    if (!physics_.valid(car_.chassis())) return;
    for (int i = 0; i < static_cast<int>(wheelEntities_.size()) && i < car_.wheelCount(); ++i) {
        Vec3 p;
        Quaternion q;
        car_.wheelTransform(physics_, i, p, q);
        wheelEntities_[i]->setActive(!hideModels_);
        wheelEntities_[i]->transform().position = p;
        wheelEntities_[i]->transform().rotation = quaternionToEuler(q);
    }
}

} // namespace physdemo
