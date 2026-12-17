// Cząsteczki w Osadnikach (engine/feature/particle): widać, które warsztaty pracują.
//
//   tartak         - wióry spod piły i obłoczki trocin,
//   drwal          - wióry spod siekiery przy drzewie, kamieniarz - odpryski i pył przy skale,
//   huta           - gęsty, ciemny dym z pieca i iskry z otworu z żarem,
//   kuźnia         - dym z komina i iskry spod młota przy kowadle,
//   piekarnia      - dym z komina pieca,
//   młyn           - jasny pył mąki przy drzwiach,
//   kopalnie       - pył z wejścia (w kopalni węgla czarny),
//   zawalony budynek - chmura kurzu.
//
// Efekt pojawia się tylko wtedy, gdy pracownik naprawdę pracuje (stan Gathering: w warsztacie albo przy
// drzewie/skale) i tylko tam, gdzie gracz widzi przez mgłę wojny. Punkty efektów (komin, piła, kowadło)
// są w układzie modelu budynku (settlers_assets.cpp) i obracają się razem z nim (rotY).
// Wszystkie emitery: setEmitRate 0 + burst - liczbę cząsteczek na klatkę liczy emitParticles.
// Tylko iskry świecą (mieszanie addytywne); dym, pył i wióry przesłaniają tło (additive = false).
// Opcja "Cząsteczki" w ustawieniach wyłącza cały system (ParticleSystem::setEnabled).
#include <cstring>

#include "app/settlers_app.h"
#include "core/random.h"
#include "core/env.h"

namespace settlers {

using namespace engine3d;
using particles::ColorRange;
using particles::ValueRange;

namespace {
ColorRange fadeTo(const particles::ParticleColor& c) { return {c, c}; }

// Punkt w układzie modelu budynku -> świat (budynki mają skalę 1 i obrót o rotY wokół osi Y).
Vec3 onBuilding(const Building& b, const Vec3& local) {
    const Vec3 r = rotateY(local, b.rotY);
    return {b.pos.x + r.x, b.pos.y + r.y, b.pos.z + r.z};
}

// Punkty efektów z modeli (settlers_assets.cpp).
const Vec3 kSawBlade{0.0f, 2.3f, -1.0f};          // piła tarczowa na stole tartaku
const Vec3 kSmelterTop{-1.5f, 14.8f, -1.0f};      // wylot pieca hutniczego
const Vec3 kSmelterGlow{-1.5f, 1.8f, 3.4f};       // otwór z żarem
const Vec3 kSmithyChimney{3.5f, 11.2f, -1.5f};
const Vec3 kSmithyAnvil{2.5f, 2.0f, 4.8f};
const Vec3 kBakeryChimney{4.6f, 7.2f, 0.0f};
const Vec3 kMillDoor{0.0f, 1.2f, 4.6f};
const Vec3 kMineEntrance{0.0f, 1.5f, 4.8f};
} // namespace

// Emitery efektów pracy warsztatów (wióry, dym z komina, iskry z kowadła, pył...) - opisane polami EmitterSettings.
void SettlersApp::setupParticles() {
    particles_ = std::make_unique<particles::ParticleSystem>();
    particles::ParticleSystem& ps = *particles_;
    ps.addEmitter({
        .name = "wood_chips",
        .maxParticles = 800,
        .lifeTime = {0.5f, 1.1f},
        .size = {0.18f, 0.32f},
        .endSize = ValueRange{0.1f, 0.15f},
        .color = {{0.8f, 0.62f, 0.38f, 1.0f}, {0.92f, 0.76f, 0.5f, 1.0f}},
        .endColor = fadeTo({0.45f, 0.33f, 0.18f, 0.0f}),
        .velocity = {{0.0f, 2.0f, 0.0f}, {0.0f, 5.0f, 0.0f}},
        .radialSpeed = {3.0f, 7.0f},                       // rozpryskują się na boki
        .acceleration = {0.0f, -30.0f, 0.0f},             // i spadają na ziemię
        .additive = false,                                 // drewno / kamień nie świeci
    });
    ps.addEmitter({
        .name = "sawdust",
        .maxParticles = 400,
        .lifeTime = {1.0f, 2.0f},
        .size = {0.5f, 1.0f},
        .endSize = ValueRange{2.0f, 3.0f},
        .color = {{0.42f, 0.36f, 0.25f, 0.3f}, {0.5f, 0.42f, 0.3f, 0.35f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .velocity = {{0.0f, 0.5f, 0.0f}, {0.0f, 1.5f, 0.0f}},
        .radialSpeed = {0.5f, 1.5f},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "stone_chips",
        .maxParticles = 600,
        .lifeTime = {0.4f, 0.9f},
        .size = {0.15f, 0.3f},
        .endSize = ValueRange{0.1f, 0.15f},
        .color = {{0.62f, 0.62f, 0.6f, 1.0f}, {0.78f, 0.77f, 0.74f, 1.0f}},
        .endColor = fadeTo({0.35f, 0.35f, 0.34f, 0.0f}),
        .velocity = {{0.0f, 2.0f, 0.0f}, {0.0f, 5.0f, 0.0f}},
        .radialSpeed = {3.0f, 8.0f},
        .acceleration = {0.0f, -30.0f, 0.0f},
        .additive = false,                                 // drewno / kamień nie świeci
    });
    ps.addEmitter({
        .name = "smoke",                                   // komin kuźni i piekarni
        .maxParticles = 900,
        .lifeTime = {3.0f, 5.0f},
        .size = {1.2f, 2.0f},
        .endSize = ValueRange{6.0f, 8.0f},
        .color = {{0.2f, 0.2f, 0.21f, 0.45f}, {0.26f, 0.26f, 0.27f, 0.5f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-0.3f, 0.0f, -0.3f}, {0.3f, 0.3f, 0.3f}},
        .velocity = {{-0.3f, 2.5f, -0.3f}, {0.9f, 4.0f, 0.3f}},   // w górę, lekki wiatr w stronę +X
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "dark_smoke",                              // huta: gęsty, ciemny dym z pieca
        .maxParticles = 900,
        .lifeTime = {3.5f, 6.0f},
        .size = {2.0f, 3.0f},
        .endSize = ValueRange{9.0f, 12.0f},
        .color = {{0.11f, 0.1f, 0.09f, 0.55f}, {0.15f, 0.14f, 0.12f, 0.6f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-0.6f, 0.0f, -0.6f}, {0.6f, 0.5f, 0.6f}},
        .velocity = {{-0.4f, 3.0f, -0.4f}, {1.2f, 5.0f, 0.4f}},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "forge_sparks",                            // huta i kuźnia: iskry z żaru i spod młota
        .maxParticles = 600,
        .lifeTime = {0.4f, 0.9f},
        .size = {0.15f, 0.3f},
        .endSize = ValueRange{0.04f, 0.06f},
        .color = {{1.0f, 0.75f, 0.3f, 1.0f}, {1.0f, 0.95f, 0.6f, 1.0f}},
        .endColor = fadeTo({1.0f, 0.25f, 0.0f, 0.0f}),
        .velocity = {{0.0f, 2.0f, 0.0f}, {0.0f, 6.0f, 0.0f}},
        .radialSpeed = {3.0f, 8.0f},
        .acceleration = {0.0f, -25.0f, 0.0f},
    });
    ps.addEmitter({
        .name = "flour",                                   // młyn
        .maxParticles = 400,
        .lifeTime = {1.5f, 2.5f},
        .size = {0.6f, 1.2f},
        .endSize = ValueRange{3.0f, 4.0f},
        .color = {{0.5f, 0.5f, 0.47f, 0.3f}, {0.6f, 0.6f, 0.57f, 0.35f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .velocity = {{0.0f, 0.3f, 0.0f}, {0.0f, 1.0f, 0.0f}},
        .radialSpeed = {0.5f, 2.0f},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "mine_dust",
        .maxParticles = 400,
        .lifeTime = {1.2f, 2.2f},
        .size = {0.8f, 1.5f},
        .endSize = ValueRange{3.0f, 4.0f},
        .color = {{0.36f, 0.33f, 0.28f, 0.4f}, {0.42f, 0.38f, 0.32f, 0.45f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-1.0f, 0.0f, -1.0f}, {1.0f, 1.0f, 1.0f}},
        .velocity = {{0.0f, 0.5f, 0.0f}, {0.0f, 1.5f, 0.0f}},
        .radialSpeed = {1.0f, 3.0f},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "coal_dust",
        .maxParticles = 400,
        .lifeTime = {1.2f, 2.2f},
        .size = {0.8f, 1.5f},
        .endSize = ValueRange{3.0f, 4.0f},
        .color = {{0.12f, 0.12f, 0.12f, 0.5f}, {0.17f, 0.16f, 0.16f, 0.55f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-1.0f, 0.0f, -1.0f}, {1.0f, 1.0f, 1.0f}},
        .velocity = {{0.0f, 0.5f, 0.0f}, {0.0f, 1.5f, 0.0f}},
        .radialSpeed = {1.0f, 3.0f},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.addEmitter({
        .name = "collapse_dust",                           // zawalony / zburzony budynek
        .maxParticles = 800,
        .lifeTime = {2.0f, 3.5f},
        .size = {3.0f, 5.0f},
        .endSize = ValueRange{10.0f, 14.0f},
        .color = {{0.4f, 0.36f, 0.3f, 0.5f}, {0.48f, 0.43f, 0.36f, 0.55f}},
        .endColor = fadeTo({0.0f, 0.0f, 0.0f, 0.0f}),
        .spawnArea = {{-6.0f, 0.0f, -6.0f}, {6.0f, 4.0f, 6.0f}},
        .velocity = {{0.0f, 2.0f, 0.0f}, {0.0f, 5.0f, 0.0f}},
        .radialSpeed = {4.0f, 10.0f},
        .additive = false,                                 // przesłania tło (ciemny dym, pył)
    });
    ps.initialize(*scene_, *engine_.getMeshManager(), *engine_.getMaterialManager(), *engine_.getMaterialSystem(),
                  *renderer_, *engine_.getAssetRegistry(), &engine_.getJobSystem());
    ps.setEnabled(settings_.particles);
}

// Efekt pracy warsztatu w jego punktach (komin, piła, kowadło, wejście kopalni).
void SettlersApp::workshopEffects(const Building& b, float dt) {
    switch (b.type) {
    case BuildingType::Sawmill:
        emitParticles("wood_chips", 22.0f, dt, onBuilding(b, kSawBlade));
        emitParticles("sawdust", 4.0f, dt, onBuilding(b, kSawBlade));
        break;
    case BuildingType::Smelter:
        emitParticles("dark_smoke", 7.0f, dt, onBuilding(b, kSmelterTop));
        emitParticles("forge_sparks", 8.0f, dt, onBuilding(b, kSmelterGlow));
        break;
    case BuildingType::Smithy:
        emitParticles("smoke", 5.0f, dt, onBuilding(b, kSmithyChimney));
        // Uderzenia młota: co jakiś czas snop iskier spod kowadła.
        if (randomFloat(0.0f, 1.0f) < dt * 1.6f) {
            if (auto* e = particles_->findEmitter("forge_sparks")) e->burst(14, onBuilding(b, kSmithyAnvil));
        }
        break;
    case BuildingType::Bakery:
        emitParticles("smoke", 4.0f, dt, onBuilding(b, kBakeryChimney));
        break;
    case BuildingType::Mill:
        emitParticles("flour", 6.0f, dt, onBuilding(b, kMillDoor));
        break;
    case BuildingType::CoalMine:
        emitParticles("coal_dust", 5.0f, dt, onBuilding(b, kMineEntrance));
        break;
    default:
        if (productionDef(b.type).kind == WorkKind::Mine) emitParticles("mine_dust", 5.0f, dt, onBuilding(b, kMineEntrance));
        break;
    }
}

// Ciągła emisja "perSecond" cząsteczek na sekundę: w klatce część całkowita + losowo jedna więcej z
// prawdopodobieństwem równym reszcie (średnio wychodzi dokładnie perSecond, bez pamiętania ułamków).
void SettlersApp::emitParticles(const char* emitter, float perSecond, float dt, const Vec3& pos) {
    particles::ParticleEmitter* e = particles_->findEmitter(emitter);
    if (!e) return;
    const int n = static_cast<int>(perSecond * dt + randomFloat(0.0f, 1.0f));
    if (n > 0) e->burst(n, pos);
}

// Efekty tylko przy pracujących warsztatach blisko kamery i poza mgłą wojny; punkty efektów z układu modelu do świata.
void SettlersApp::updateParticles(float dt) {
    if (!particles_ || !world_) return;
    if (camera_) particles_->setCameraPosition(camera_->getOwner()->transform().position);
    const World& w = *world_;
    // Efekty tylko w okolicy kamery i tam, gdzie gracz widzi (mgła wojny).
    const Vec3 focus = cam_.focus();
    const float reach = cam_.distance() * 2.5f + 250.0f;
    auto shown = [&](const Vec3& p) {
        return distanceXZ(p, focus) < reach && (!w.fogOfWar || w.visibleToPlayer(p));
    };

    if (particles_->enabled() && dt > 0.0f) {
        for (const Unit& u : w.units) {
            if (!u.alive || u.state != UnitState::Gathering || u.building < 0) continue;
            const Building& b = w.buildings[u.building];
            if (!b.alive || !b.constructed) continue;
            const WorkKind kind = productionDef(b.type).kind;

            // Drwal i kamieniarz: przy drzewie / skale, między pracownikiem a surowcem, na wysokości narzędzia.
            if (kind == WorkKind::Gather) {
                if (u.resourceNode < 0 || !w.nodes[u.resourceNode].alive) continue;
                const Vec3 node = w.nodes[u.resourceNode].pos;
                const Vec3 hit{u.pos.x + (node.x - u.pos.x) * 0.6f, u.pos.y + 2.2f, u.pos.z + (node.z - u.pos.z) * 0.6f};
                if (!shown(hit)) continue;
                if (b.type == BuildingType::Woodcutter) {
                    emitParticles("wood_chips", 10.0f, dt, hit);
                } else {
                    emitParticles("stone_chips", 9.0f, dt, hit);
                    emitParticles("mine_dust", 2.0f, dt, hit);
                }
                continue;
            }
            if (kind != WorkKind::Process && kind != WorkKind::Mine) continue;
            if (shown(b.pos)) workshopEffects(b, dt);
        }
        // SETTLERS_SHOWCASE: wszystkie budynki obok siebie - warsztaty "pracują" na pokaz (zrzuty efektów).
        static const bool showcase = env::flag("SETTLERS_SHOWCASE").value_or(false);
        if (showcase) {
            for (const Building& b : w.buildings) {
                if (b.alive && b.constructed && shown(b.pos)) workshopEffects(b, dt);
            }
        }
        // Zawalony budynek (zdarzenie dźwiękowe "collapse" z symulacji) - chmura kurzu.
        for (const SoundEvent& ev : w.soundEvents) {
            if (ev.name == "collapse" && shown(ev.pos)) {
                if (auto* e = particles_->findEmitter("collapse_dust")) e->burst(120, ev.pos);
            }
        }
    }
    particles_->update(dt);
}

} // namespace settlers
