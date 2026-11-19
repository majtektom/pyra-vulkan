// Kamera z trzeciej osoby (mysz obraca, kółko przybliża) i zamiana klawiszy na polecenia bohatera.
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"

namespace rpg {

using namespace engine3d;

// Kierunek patrzenia kamery w poziomie (yaw 0 = +Z).
Vec3 RpgApp::cameraForward() const { return {std::sin(camYaw_), 0.0f, std::cos(camYaw_)}; }

// Ruch względem kamery: W - od kamery w głąb ekranu, D - w prawo na ekranie. Wektor "w prawo" to
// cross(przód, góra) - ten sam, którego używa widok kamery, więc D zawsze prowadzi w prawo ekranu.
HeroCommand RpgApp::readHeroCommand(const InputSnapshot& in) {
    (void)in;
    HeroCommand cmd;
    const Vec3 f = cameraForward();
    const Vec3 r = cross(f, Vec3{0.0f, 1.0f, 0.0f});
    float ax = 0.0f, az = 0.0f;
    if (engine_.actionDown("move.forward")) az += 1.0f;
    if (engine_.actionDown("move.back")) az -= 1.0f;
    if (engine_.actionDown("move.right")) ax += 1.0f;
    if (engine_.actionDown("move.left")) ax -= 1.0f;
    Vec3 dir{f.x * az + r.x * ax, 0.0f, f.z * az + r.z * ax};
    const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (len > 0.01f) dir = multiply(dir, 1.0f / len);
    cmd.moveDir = dir;
    cmd.run = engine_.actionDown("move.run");
    cmd.sprint = engine_.actionDown("move.sprint");
    cmd.lightAttack = engine_.mousePressed(0) || engine_.actionPressed("act.light");
    cmd.heavyAttack = engine_.mousePressed(1) || engine_.actionPressed("act.heavy");
    cmd.interact = engine_.actionPressed("act.interact");
    cmd.drinkPotion = engine_.actionPressed("act.potion");
    return cmd;
}

// Orbita wokół głowy bohatera: yaw i pitch z ruchu myszy, odległość z kółka. Kamera nie wchodzi pod teren
// (podnosimy ją nad ziemię w swoim miejscu) i podąża płynnie (wygładzanie wykładnicze, niezależne od FPS).
void RpgApp::updateCamera(const InputSnapshot& in, float dt) {
    if (camDistance_ <= 0.0f) camDistance_ = kCamDistance;
    if (mode_ == Mode::Playing) {
        camYaw_ -= static_cast<float>(in.mouseDeltaX) * kCamMouseSensitivity;
        camPitch_ = std::clamp(camPitch_ + static_cast<float>(in.mouseDeltaY) * kCamMouseSensitivity, kCamMinPitch, kCamMaxPitch);
        camDistance_ = std::clamp(camDistance_ * (1.0f - in.mouseWheelF * 0.1f), kCamMinDistance, kCamMaxDistance);
    }
    const Hero& h = world_.hero;
    const Vec3 target{h.pos.x, h.pos.y + kCamLookHeight, h.pos.z};
    const Vec3 f = cameraForward();
    Vec3 pos{target.x - f.x * std::cos(camPitch_) * camDistance_, target.y + std::sin(camPitch_) * camDistance_,
             target.z - f.z * std::cos(camPitch_) * camDistance_};
    // Kamera nie wchodzi w budynki ani namioty: przysuwamy ją do bohatera tuż przed pierwszą przeszkodą
    // na odcinku głowa -> kamera (rekwizyty to walce o promieniu kolizji i wysokości ok. 16 jednostek).
    float allowed = 1.0f;
    for (const Prop& p : world_.props) {
        if (p.radius < 3.0f || (p.kind != PropKind::House && p.kind != PropKind::Tent && p.kind != PropKind::Well)) continue;
        if (pos.y > p.pos.y + 17.0f && target.y > p.pos.y + 17.0f) continue;   // ponad dachem
        const float r = p.radius + 2.0f;
        for (float t = 0.1f; t <= 1.0f; t += 0.05f) {
            const float x = target.x + (pos.x - target.x) * t, z = target.z + (pos.z - target.z) * t;
            const float y = target.y + (pos.y - target.y) * t;
            if ((x - p.pos.x) * (x - p.pos.x) + (z - p.pos.z) * (z - p.pos.z) < r * r && y < p.pos.y + 17.0f) {
                allowed = std::min(allowed, std::max(0.15f, t - 0.08f));
                break;
            }
        }
    }
    pos = lerp(target, pos, allowed);
    const float ground = world_.heightAt(pos.x, pos.z) + 2.5f;
    if (pos.y < ground) pos.y = ground;

    const float k = camInitialized_ ? 1.0f - std::exp(-14.0f * dt) : 1.0f;
    camPos_ = lerp(camPos_, pos, k);
    camTarget_ = lerp(camTarget_, target, camInitialized_ ? 1.0f - std::exp(-20.0f * dt) : 1.0f);
    camInitialized_ = true;

    camera_->getOwner()->transform().position = camPos_;
    camera_->target = camTarget_;
    // Cienie tylko w okolicy kamery (ostre przy postaciach), zasięg rośnie z odległością kamery.
    engine_.configureDirectionalShadow(std::max(200.0f, camDistance_ * 7.0f));
}

// Kamera menu: powoli krąży wysoko nad wioską, patrząc w stronę obozu (świat żyje w tle menu).
void RpgApp::updateMenuCamera(float dt) {
    menuOrbit_ += dt * 0.05f;
    const Vec3 c = world_.village;
    const Vec3 look{c.x, c.y + 6.0f, c.z};
    const float r = 125.0f;
    Vec3 pos{c.x + std::sin(menuOrbit_) * r, 0.0f, c.z + std::cos(menuOrbit_) * r};
    pos.y = std::max(world_.heightAt(pos.x, pos.z) + 15.0f, c.y + 42.0f);   // nisko - widać domy, a za nimi las
    camPos_ = pos;
    camTarget_ = look;
    camInitialized_ = false;   // po wyjściu z menu kamera gry ustawi się od razu za bohaterem
    camera_->getOwner()->transform().position = pos;
    camera_->target = look;
    engine_.configureDirectionalShadow(400.0f);
}

} // namespace rpg
