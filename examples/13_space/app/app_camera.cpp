// Kamera: krąży wokół statku (przeciąganie myszą albo strzałki, kółko - odległość). "Góra" to kierunek od planety.
#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "camera/camera_component.h"
#include "core/entity.h"

namespace space {

using namespace engine3d;

// Położenie statku wygładzone o ułamek kroku fizyki (bez drgań przy 75 / 144 Hz).
Vec3 SpaceApp::shipRenderPosition() const {
    const PhysicsWorld& w = sim_.physics();
    if (w.valid(sim_.shipBody())) {
        const auto& b = w.body(sim_.shipBody());
        return b.position + b.linearVelocity * static_cast<float>(sim_.renderLead());
    }
    if (!sim_.debris().empty() && w.valid(sim_.debris().front().id)) return w.body(sim_.debris().front().id).position;
    return {};
}

// Kamera co klatkę: krąży wokół statku (przeciąganie myszą / strzałki, kółko - odległość, w menu powoli się obraca).
// "Góra" kamery to kierunek od środka planety, kąty liczone w lokalnym układzie wschód-północ-góra; tryb przypięty
// patrzy zza dyszy. Dochodzi wstrząs (shake_) i pilnowanie, żeby kamera nie weszła pod teren.
void SpaceApp::updateCamera(float dt) {
    const InputSnapshot& in = engine_.input();
    auto key = [&](const char* a) { return engine_.actionDown(a) ? 1.0f : 0.0f; };
    if (mode_ == Mode::Flight && !map_) {
        if (dragging_) {
            camYaw_ -= mouseDX_ * 0.0055f;
            camPitch_ += mouseDY_ * 0.0045f;
        }
        // To samo klawiaturą: strzałki i PageUp / PageDown.
        camYaw_ += (key(kCamLeft) - key(kCamRight)) * dt * 1.6f;
        camPitch_ += (key(kCamUp) - key(kCamDown)) * dt * 1.2f;
        camDistTarget_ *= std::pow(2.2f, (key(kCamOut) - key(kCamIn)) * dt);
        if (in.mouseWheelF != 0.0f) camDistTarget_ *= std::pow(0.88f, in.mouseWheelF);
    }
    if (mode_ == Mode::Menu) camYaw_ += dt * 0.05f;
    camPitch_ = std::clamp(camPitch_, -1.45f, 1.5f);
    camDistTarget_ = std::clamp(camDistTarget_, 9.0f, 900.0f);
    camDist_ += (camDistTarget_ - camDist_) * (1.0f - std::exp(-dt * 8.0f));

    const Vec3 ship = shipRenderPosition();
    const DVec3 shipBody = sim_.renderOrigin() + toDouble(ship);
    const Vec3 wantUp = toFloat(normalize(shipBody));
    // Zmiana "góry" płynna (np. po przejściu do innej strefy wpływu).
    const float k = mode_ == Mode::Menu ? 1.0f : 1.0f - std::exp(-dt * 3.0f);
    camUp_ = engine3d::dot(camUp_, wantUp) < -0.95f ? wantUp : engine3d::normalize(engine3d::lerp(camUp_, wantUp, k));
    // Układ odniesienia kamery: wschód i północ w miejscu statku (przy biegunie - dowolny).
    Vec3 east = engine3d::cross({0.0f, 1.0f, 0.0f}, camUp_);
    east = length(east) > 1e-3f ? engine3d::normalize(east) : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 north = engine3d::cross(camUp_, east);
    const float cp = std::cos(camPitch_), sp = std::sin(camPitch_);
    Vec3 dir = east * (std::cos(camYaw_) * cp) + north * (std::sin(camYaw_) * cp) + camUp_ * sp;
    Vec3 upv = camUp_;
    if (camLocked_ && sim_.physics().valid(sim_.shipBody())) {
        // Kamera przypięta do statku (za dyszą): widać, co wskazuje dziób.
        const Quaternion q = sim_.physics().body(sim_.shipBody()).orientation;
        dir = rotateVector(q, engine3d::normalize(Vec3{std::sin(camYaw_) * 0.5f, -1.0f, 0.35f + sp}));
        upv = rotateVector(q, {0.0f, 0.0f, 1.0f});
    }
    shake_ *= std::exp(-dt * 4.0f);
    const Vec3 wobble{std::sin(clock_ * 41.0f) * shake_, std::sin(clock_ * 37.0f + 1.0f) * shake_, std::sin(clock_ * 43.0f + 2.0f) * shake_};
    Vec3 eye = ship + dir * camDist_ + wobble;

    // Nie pod powierzchnią: kamera zostaje co najmniej 2 m nad terenem.
    if (sim_.ref().terrain != TerrainKind::None) {
        const DVec3 eb = sim_.renderOrigin() + toDouble(eye);
        const DVec3 d = normalize(eb);
        const double minR = sim_.ref().radius + sim_.terrain(sim_.refBody()).height(d) + 2.0;
        if (length(eb) < minR) eye = toFloat(d * minR - sim_.renderOrigin());
    }
    camera_->getOwner()->transform().position = eye;
    camera_->target = ship;
    camera_->up = upv;
    camera_->nearPlane = std::clamp(camDist_ * 0.06f, 0.35f, 4.0f);
    camera_->farPlane = 600000.0f;
    engine_.getCameraController()->setPositionAndTarget(eye, ship);

    view_.eye = eye;
    view_.forward = engine3d::normalize(ship - eye);
    view_.right = engine3d::normalize(engine3d::cross(view_.forward, upv));
    view_.up = engine3d::cross(view_.right, view_.forward);
    view_.fovY = radians(camera_->fieldOfViewDegrees);
    view_.aspect = screenW_ / std::max(1.0f, screenH_);
    view_.refBody = sim_.refBody();
    view_.eyeBody = sim_.renderOrigin() + toDouble(eye);
    view_.time = sim_.time();
    // Cienie słońca tylko wokół statku - ostre; dalej teren jest bez cieni.
    engine_.getRenderer()->configureDirectionalShadow(std::clamp(camDist_ * 3.0f, 60.0f, 500.0f), std::max(0.1f, camDist_ * 0.2f), 0.5f);
}

} // namespace space
