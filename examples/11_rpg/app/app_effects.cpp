// Efekty cząsteczkowe (engine/feature/particle): ognisko, wybuchy, iskry lontu, pył i iskry trafień.
//
// Jeden ParticleSystem, kilka emiterów (każdy opisany strukturą EmitterSettings):
//   ciągłe (emitRate > 0)   - ognisko: płomienie, żar (iskry lecące łukiem), dym; źródło = setOrigin,
//   jednorazowe (emitRate 0, burst) - wybuch: ogień, iskry, dym; pył od uderzeń; iskry trafienia; iskry lontu
//                             (co klatkę kilka przy każdej palącej się beczce).
// Ogień i iskry są rysowane addytywnie (jasność się sumuje) - świecą same, także w nocy. Dym i pył mają
// additive = false: zwykła przezroczystość, więc ciemny dym naprawdę przyciemnia to, co za nim. Ogień wybuchu ma mało zieleni
// i błękitu - inaczej na jasnej trawie suma kolorów wychodzi biała zamiast pomarańczowej.
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/light_component.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace rpg {

using namespace engine3d;
using particles::ParticleEmitter;

using particles::ColorRange;
using particles::ValueRange;

namespace {
// Kolor, do którego cząsteczka gaśnie (ta sama wartość na obu końcach zakresu).
ColorRange fadeTo(const particles::ParticleColor& c) { return {c, c}; }
} // namespace

// Wszystkie emitery efektów. Pola EmitterSettings po nazwach (opis w engine/feature/particle/emitter.h):
// pominięte pole ma wartość domyślną (np. brak radialSpeed = bez rozprysku, brak endSize = stały rozmiar).
void RpgApp::setupEffects() {
    // --- Ognisko: emisja ciągła wokół źródła (placeCampfireEffects ustawia origin na ognisko) ---
    effects_.addEmitter({
        .name = "campfire_fire",
        .maxParticles = 160,
        .emitRate = 55,
        .lifeTime = {0.5f, 1.0f},
        .size = {1.6f, 2.6f},
        .endSize = ValueRange{0.3f, 0.5f},                            // języki ognia zwężają się ku górze
        .color = {{1.0f, 0.5f, 0.12f, 0.9f}, {1.0f, 0.75f, 0.3f, 1.0f}},
        .endColor = fadeTo({0.5f, 0.08f, 0.0f, 0.0f}),                // ciemnieją do czerwieni i gasną
        .spawnArea = {{-1.3f, 0.3f, -1.3f}, {1.3f, 0.9f, 1.3f}},      // na polanach ogniska
        .velocity = {{-0.8f, 4.0f, -0.8f}, {0.8f, 8.0f, 0.8f}},       // w górę
    });
    effects_.addEmitter({
        .name = "campfire_embers",
        .maxParticles = 60,
        .emitRate = 10,
        .lifeTime = {1.2f, 2.4f},
        .size = {0.25f, 0.4f},
        .endSize = ValueRange{0.1f, 0.2f},
        .color = {{1.0f, 0.8f, 0.3f, 1.0f}, {1.0f, 0.9f, 0.5f, 1.0f}},
        .endColor = fadeTo({1.0f, 0.2f, 0.0f, 0.0f}),
        .spawnArea = {{-1.0f, 0.5f, -1.0f}, {1.0f, 1.0f, 1.0f}},
        .velocity = {{-2.0f, 7.0f, -2.0f}, {2.0f, 12.0f, 2.0f}},
        .acceleration = {0.0f, -4.0f, 0.0f},                          // żar zwalnia i opada
    });
    effects_.addEmitter({
        .name = "campfire_smoke",
        .maxParticles = 60,
        .emitRate = 7,
        .lifeTime = {3.0f, 4.5f},
        .size = {1.5f, 2.5f},
        .endSize = ValueRange{6.5f, 9.5f},                            // dym rozchodzi się na boki
        .color = {{0.13f, 0.12f, 0.11f, 0.35f}, {0.16f, 0.15f, 0.13f, 0.4f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-0.8f, 3.0f, -0.8f}, {0.8f, 4.0f, 0.8f}},      // nad płomieniami
        .velocity = {{-0.6f, 3.0f, -0.6f}, {1.2f, 5.0f, 0.6f}},       // lekki wiatr w stronę +X
        .additive = false,                                            // dym / pył przesłania tło
    });

    // --- Wybuch beczki: tylko burst (spawnBlast) ---
    effects_.addEmitter({
        .name = "blast_fire",
        .maxParticles = 900,
        .lifeTime = {0.35f, 0.8f},
        .size = {3.0f, 6.0f},
        .endSize = ValueRange{1.2f, 1.8f},
        .color = {{0.9f, 0.32f, 0.04f, 0.9f}, {1.0f, 0.55f, 0.12f, 1.0f}},
        .endColor = fadeTo({0.35f, 0.03f, 0.0f, 0.0f}),
        .spawnArea = {{-2.0f, 0.0f, -2.0f}, {2.0f, 3.0f, 2.0f}},
        .velocity = {{0.0f, 5.0f, 0.0f}, {0.0f, 12.0f, 0.0f}},
        .radialSpeed = {12.0f, 38.0f},                                // kula ognia rozchodzi się we wszystkie strony
        .acceleration = {0.0f, -10.0f, 0.0f},
    });
    effects_.addEmitter({
        .name = "blast_sparks",
        .maxParticles = 700,
        .lifeTime = {0.8f, 1.8f},
        .size = {0.3f, 0.6f},
        .endSize = ValueRange{0.15f, 0.25f},
        .color = {{1.0f, 0.85f, 0.4f, 1.0f}, {1.0f, 1.0f, 0.7f, 1.0f}},
        .endColor = fadeTo({1.0f, 0.25f, 0.0f, 0.0f}),
        .velocity = {{0.0f, 10.0f, 0.0f}, {0.0f, 20.0f, 0.0f}},
        .radialSpeed = {20.0f, 55.0f},
        .acceleration = {0.0f, -kGravity, 0.0f},                      // ta sama grawitacja co w fizyce - łuki
    });
    effects_.addEmitter({
        .name = "blast_smoke",
        .maxParticles = 400,
        .lifeTime = {1.5f, 3.0f},
        .size = {4.0f, 7.0f},
        .endSize = ValueRange{13.0f, 19.0f},
        .color = {{0.22f, 0.17f, 0.12f, 0.5f}, {0.3f, 0.24f, 0.17f, 0.55f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-4.0f, 0.0f, -4.0f}, {4.0f, 4.0f, 4.0f}},
        .velocity = {{0.0f, 5.0f, 0.0f}, {0.0f, 10.0f, 0.0f}},
        .radialSpeed = {3.0f, 10.0f},
        .additive = false,                                            // dym / pył przesłania tło
    });

    // --- Drobne: pył uderzeń, iskry trafienia, iskry lontu (też burst) ---
    effects_.addEmitter({
        .name = "dust",
        .maxParticles = 300,
        .lifeTime = {0.5f, 1.1f},
        .size = {1.0f, 2.0f},
        .endSize = ValueRange{3.2f, 4.8f},
        .color = {{0.3f, 0.26f, 0.2f, 0.4f}, {0.36f, 0.3f, 0.24f, 0.45f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-1.0f, -0.5f, -1.0f}, {1.0f, 0.5f, 1.0f}},
        .velocity = {{0.0f, 1.0f, 0.0f}, {0.0f, 3.0f, 0.0f}},
        .radialSpeed = {3.0f, 8.0f},
        .additive = false,                                            // dym / pył przesłania tło
    });
    effects_.addEmitter({
        .name = "hit_sparks",
        .maxParticles = 200,
        .lifeTime = {0.2f, 0.45f},
        .size = {0.3f, 0.5f},
        .endSize = ValueRange{0.08f, 0.12f},
        .color = {{1.0f, 0.9f, 0.6f, 1.0f}, {1.0f, 1.0f, 0.8f, 1.0f}},
        .endColor = fadeTo({1.0f, 0.4f, 0.1f, 0.0f}),
        .radialSpeed = {8.0f, 18.0f},
        .acceleration = {0.0f, -kGravity * 0.5f, 0.0f},
    });
    effects_.addEmitter({
        .name = "fuse_sparks",
        .maxParticles = 300,
        .lifeTime = {0.25f, 0.55f},
        .size = {0.2f, 0.35f},
        .endSize = ValueRange{0.04f, 0.06f},
        .color = {{1.0f, 0.85f, 0.35f, 1.0f}, {1.0f, 1.0f, 0.6f, 1.0f}},
        .endColor = fadeTo({1.0f, 0.3f, 0.0f, 0.0f}),
        .velocity = {{0.0f, 2.0f, 0.0f}, {0.0f, 5.0f, 0.0f}},
        .radialSpeed = {2.0f, 6.0f},
        .acceleration = {0.0f, -20.0f, 0.0f},
    });

    effects_.initialize(*scene_, *engine_.getMeshManager(), *engine_.getMaterialManager(), *engine_.getMaterialSystem(),
                        *engine_.getRenderer(), *engine_.getAssetRegistry(), &engine_.getJobSystem());
}

// Ognisko nowej gry: emitery ciągłe przenosimy do niego.
void RpgApp::placeCampfireEffects(const Vec3& campfire) {
    for (const char* name : {"campfire_fire", "campfire_embers", "campfire_smoke"}) {
        if (ParticleEmitter* e = effects_.findEmitter(name)) e->setOrigin(campfire);
    }
}

// Wybuch: cząsteczki ognia, iskier i dymu + błysk światła punktowego (oświetla teren i postacie dookoła).
void RpgApp::spawnBlast(const Vec3& pos) {
    if (ParticleEmitter* e = effects_.findEmitter("blast_fire")) e->burst(260, pos);
    if (ParticleEmitter* e = effects_.findEmitter("blast_sparks")) e->burst(140, pos);
    if (ParticleEmitter* e = effects_.findEmitter("blast_smoke")) e->burst(70, pos);
    static int counter = 0;
    BlastView b;
    b.light = scene_->createPointLight("blast_light_" + std::to_string(++counter), {pos.x, pos.y + 4.0f, pos.z},
                                       {1.0f, 0.65f, 0.3f}, 40.0f, 140.0f);
    blasts_.push_back(b);
}

// Pył od uderzenia (skrzynia o ziemię, kopnięcie): liczba cząsteczek rośnie z siłą.
void RpgApp::dustEffect(const Vec3& pos, float strength) {
    if (strength < 12.0f) return;
    if (ParticleEmitter* e = effects_.findEmitter("dust")) e->burst(std::min(20, static_cast<int>(strength * 0.4f)), pos);
}

void RpgApp::hitSparks(const Vec3& pos) {
    if (ParticleEmitter* e = effects_.findEmitter("hit_sparks")) e->burst(12, pos);
}

// Co klatkę: iskry z lontów palących się beczek, gasnące błyski wybuchów, ruch cząsteczek.
void RpgApp::updateEffects(float dt) {
    if (ParticleEmitter* fuse = effects_.findEmitter("fuse_sparks"); fuse && dt > 0.0f) {
        for (size_t i = 0; i < world_.loose.size(); ++i) {
            const LooseObject& o = world_.loose[i];
            const physics::RigidBody* b = world_.looseBody(i);
            if (!b || o.kind != LooseKind::PowderBarrel || o.fuse < 0.0f) continue;
            // Koniec lontu: nad wierzchem beczki, wzdłuż jej osi (przewrócona beczka sypie iskry z boku).
            const Vec3 tip = add(b->position, rotateVector(b->orientation, {0.0f, kBarrelHalf + kBarrelRadius + 0.6f, 0.0f}));
            fuse->burst(std::max(1, static_cast<int>(dt * 60.0f)), tip);
        }
    }
    constexpr float kFlash = 0.45f;
    for (BlastView& b : blasts_) {
        b.age += dt;
        if (auto* light = b.light->getComponent<LightComponent>()) light->intensity = 40.0f * std::max(0.0f, 1.0f - b.age / kFlash);
    }
    for (auto it = blasts_.begin(); it != blasts_.end();) {
        if (it->age < kFlash) {
            ++it;
            continue;
        }
        scene_->removeEntity(it->light);
        it = blasts_.erase(it);
    }
    effects_.setCameraPosition(camPos_);
    effects_.update(dt);
}

} // namespace rpg
