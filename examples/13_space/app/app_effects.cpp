// Cząsteczki: dym startu, pył spod dyszy, gazy rozdzielenia, wybuch, plazma przy wejściu w atmosferę.
#include <algorithm>
#include <cmath>

#include "app/space_app.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "render/renderer.h"

namespace space {

using namespace engine3d;
using particles::ColorRange;
using particles::ParticleEmitter;
using particles::ValueRange;

namespace {
ColorRange same(const particles::ParticleColor& c) { return {c, c}; }
} // namespace

// Tworzy emitery cząsteczek używane w grze (dym, para, ogień, iskry...) - raz, przed initialize systemu cząsteczek.
void SpaceApp::createEffects() {
    effects_.addEmitter({.name = "smoke", .maxParticles = 1400, .lifeTime = {2.2f, 4.5f}, .size = {1.2f, 2.2f}, .endSize = ValueRange{7.0f, 12.0f},
                         .color = {{0.82f, 0.80f, 0.78f, 0.34f}, {0.92f, 0.90f, 0.88f, 0.42f}}, .endColor = same({0.6f, 0.6f, 0.6f, 0.0f}),
                         .spawnArea = {{-0.8f, -0.8f, -0.8f}, {0.8f, 0.8f, 0.8f}}, .radialSpeed = {0.5f, 5.0f}, .additive = false});
    effects_.addEmitter({.name = "steam", .maxParticles = 700, .lifeTime = {1.8f, 3.6f}, .size = {2.0f, 4.0f}, .endSize = ValueRange{10.0f, 18.0f},
                         .color = {{0.86f, 0.85f, 0.84f, 0.30f}, {0.95f, 0.94f, 0.93f, 0.38f}}, .endColor = same({0.8f, 0.8f, 0.8f, 0.0f}),
                         .spawnArea = {{-2.0f, -0.5f, -2.0f}, {2.0f, 0.5f, 2.0f}}, .radialSpeed = {9.0f, 24.0f}, .additive = false});
    effects_.addEmitter({.name = "dust", .maxParticles = 700, .lifeTime = {0.8f, 2.0f}, .size = {0.6f, 1.2f}, .endSize = ValueRange{3.0f, 5.5f},
                         .color = {{0.42f, 0.34f, 0.27f, 0.30f}, {0.52f, 0.42f, 0.33f, 0.36f}}, .endColor = same({0.45f, 0.37f, 0.3f, 0.0f}),
                         .spawnArea = {{-1.0f, -0.2f, -1.0f}, {1.0f, 0.2f, 1.0f}}, .radialSpeed = {6.0f, 16.0f}, .additive = false});
    effects_.addEmitter({.name = "puff", .maxParticles = 200, .lifeTime = {0.4f, 1.1f}, .size = {0.3f, 0.7f}, .endSize = ValueRange{1.8f, 3.2f},
                         .color = {{0.9f, 0.9f, 0.95f, 0.5f}, {1.0f, 1.0f, 1.0f, 0.6f}}, .endColor = same({0.9f, 0.9f, 1.0f, 0.0f}),
                         .spawnArea = {{-0.8f, -0.2f, -0.8f}, {0.8f, 0.2f, 0.8f}}, .radialSpeed = {3.0f, 9.0f}, .additive = false});
    effects_.addEmitter({.name = "fire", .maxParticles = 600, .lifeTime = {0.5f, 1.3f}, .size = {1.5f, 3.2f}, .endSize = ValueRange{4.0f, 8.0f},
                         .color = {{1.0f, 0.75f, 0.3f, 0.9f}, {1.0f, 0.9f, 0.55f, 1.0f}}, .endColor = same({0.8f, 0.15f, 0.02f, 0.0f}),
                         .spawnArea = {{-2.0f, -2.0f, -2.0f}, {2.0f, 2.0f, 2.0f}}, .radialSpeed = {4.0f, 22.0f}});
    effects_.addEmitter({.name = "sparks", .maxParticles = 400, .lifeTime = {0.6f, 1.8f}, .size = {0.2f, 0.4f}, .endSize = ValueRange{0.05f, 0.1f},
                         .color = {{1.0f, 0.8f, 0.4f, 1.0f}, {1.0f, 1.0f, 0.7f, 1.0f}}, .endColor = same({1.0f, 0.3f, 0.05f, 0.0f}),
                         .radialSpeed = {15.0f, 55.0f}});
    effects_.addEmitter({.name = "plasma", .maxParticles = 500, .lifeTime = {0.2f, 0.5f}, .size = {0.8f, 1.6f}, .endSize = ValueRange{0.4f, 2.6f},
                         .color = {{1.0f, 0.45f, 0.15f, 0.35f}, {1.0f, 0.65f, 0.3f, 0.5f}}, .endColor = same({0.9f, 0.15f, 0.05f, 0.0f}),
                         .spawnArea = {{-1.2f, -1.2f, -1.2f}, {1.2f, 1.2f, 1.2f}}, .radialSpeed = {1.0f, 6.0f}});
    effects_.addEmitter({.name = "rcs", .maxParticles = 400, .lifeTime = {0.25f, 0.45f}, .size = {0.18f, 0.3f}, .endSize = ValueRange{0.7f, 1.2f},
                         .color = {{0.95f, 0.95f, 1.0f, 0.55f}, {1.0f, 1.0f, 1.0f, 0.7f}}, .endColor = same({0.9f, 0.9f, 1.0f, 0.0f}),
                         .radialSpeed = {1.5f, 4.0f}, .additive = false});
    effects_.initialize(*scene_, *engine_.getMeshManager(), *engine_.getMaterialManager(), *engine_.getMaterialSystem(),
                        *engine_.getRenderer(), *engine_.getAssetRegistry(), &engine_.getJobSystem());
}

// Wybuch: jednorazowe wyrzuty ognia, iskier i dymu w punkcie oraz wstrząs kamery.
void SpaceApp::explosion(const Vec3& pos) {
    if (ParticleEmitter* e = effects_.findEmitter("fire")) e->burst(320, pos);
    if (ParticleEmitter* e = effects_.findEmitter("sparks")) e->burst(220, pos);
    if (ParticleEmitter* e = effects_.findEmitter("smoke")) e->burst(160, pos);
    shake_ = 1.2f;
}

// Efekty co klatkę: pokazywany ciąg goni prawdziwy wykładniczo (1 - exp(-dt * k) - niezależne od FPS), nogi
// i spadochron ze stałą prędkością; światło silnika, dym w powietrzu, para/pył od ziemi, obłoczki RCS, plazma.
void SpaceApp::updateEffects(float dt) {
    const bool paused = mode_ == Mode::Paused;
    const float target = sim_.currentThrust() > 0.0 ? static_cast<float>(sim_.currentThrust() / std::max(1.0, sim_.vessel().maxThrust(sim_.pressure()))) : 0.0f;
    thrustShown_ += (target - thrustShown_) * (1.0f - std::exp(-dt * 12.0f));
    const float legsTarget = sim_.vessel().legsDeployed ? 1.0f : 0.0f;
    legsShown_ += std::clamp(legsTarget - legsShown_, -dt * 1.2f, dt * 1.2f);
    const float chuteTarget = sim_.vessel().chuteDeployed ? 1.0f : 0.0f;
    chuteShown_ += std::clamp(chuteTarget - chuteShown_, -dt * 3.0f, dt * 0.9f);

    auto* light = engineLight_->getComponent<LightComponent>();
    light->intensity = 0.0f;
    const PhysicsWorld& w = sim_.physics();
    if (!paused && w.valid(sim_.shipBody()) && !sim_.onRails()) {
        const auto& b = w.body(sim_.shipBody());
        const Vec3 pos = shipRenderPosition();
        const Vec3 axis = rotateVector(b.orientation, {0.0f, 1.0f, 0.0f});
        const Vec3 nozzle = pos - rotateVector(b.orientation, sim_.shipCenterOffset());
        const float stageSize = sim_.vessel().activeStage() == 0 ? 1.0f : sim_.vessel().activeStage() == 1 ? 0.5f : 0.3f;
        if (thrustShown_ > 0.02f) {
            engineLight_->transform().position = nozzle - axis * 3.0f;
            light->range = 30.0f * (0.4f + stageSize);
            light->intensity = 9.0f * thrustShown_ * (0.4f + stageSize);
            shake_ = std::max(shake_, 0.05f * thrustShown_ * stageSize * static_cast<float>(std::clamp(sim_.pressure() * 2.0, 0.15, 1.0)));
            const double hag = sim_.heightAboveGround();
            const double air = sim_.pressure();
            // Dym tylko w gęstym powietrzu; w próżni gazy od razu się rozpraszają.
            if (air > 0.04) {
                smokeCarry_ += dt * 110.0f * thrustShown_ * stageSize * static_cast<float>(std::min(1.0, air * 1.8)) * static_cast<float>(std::min(4.0, sim_.warp()));
                const int n = static_cast<int>(smokeCarry_);
                smokeCarry_ -= static_cast<float>(n);
                if (ParticleEmitter* e = effects_.findEmitter("smoke"); e && n > 0) e->burst(n, nozzle - axis * 14.0f);
            }
            // Odbicie strumienia od ziemi: para na wyrzutni albo pył na innych planetach.
            if (hag < 45.0 && dot(sim_.forward(), sim_.up()) > 0.6) {
                const Vec3 ground = nozzle - toFloat(sim_.up()) * static_cast<float>(std::max(0.5, hag - (sim_.landed() ? 0.0 : 0.5)));
                const bool pad = !sim_.pad().empty() && sim_.refBody() == kHome;
                const int n = static_cast<int>(dt * (pad ? 190.0f : 240.0f) * thrustShown_ * static_cast<float>(1.0 - hag / 45.0) + 0.5f);
                if (ParticleEmitter* e = effects_.findEmitter(pad ? "steam" : "dust"); e && n > 0) e->burst(n, ground);
            }
        }
        // Silniczki manewrowe: obłoczki po stronie przeciwnej do kierunku przesuwania.
        const Vec3 push = sim_.controls.translation;
        if (length(push) > 0.01f && sim_.mode() == MotionMode::FreeFall) {
            const Vec3 dir = rotateVector(b.orientation, push * (1.0f / length(push)));
            const float radius = static_cast<float>(sim_.vessel().def(sim_.vessel().activeStage()).radius);
            if (ParticleEmitter* e = effects_.findEmitter("rcs")) {
                for (const float k : {-0.35f, 0.35f}) e->burst(2, pos - dir * (radius + 0.3f) + axis * (k * 2.0f));
            }
        }
        // Plazma: gorący gaz przed statkiem przy szybkim locie w atmosferze.
        const double heat = sim_.dynamicPressure() * length(sim_.state().v);
        if (heat > 4.0e6 && length(sim_.state().v) > 650.0) {
            plasmaCarry_ += dt * static_cast<float>(std::min(260.0, heat / 4.0e4));
            const int n = static_cast<int>(plasmaCarry_);
            plasmaCarry_ -= static_cast<float>(n);
            const Vec3 vdir = toFloat(normalize(sim_.state().v));
            if (ParticleEmitter* e = effects_.findEmitter("plasma"); e && n > 0) e->burst(n, pos + vdir * (sim_.vessel().activeStage() == kLanderStage ? 2.4f : 8.0f));
        }
    }
    effects_.setCameraPosition(view_.eye);
    effects_.setEnabled(settings_.particles);
    if (!paused) effects_.update(dt);
}

} // namespace space
