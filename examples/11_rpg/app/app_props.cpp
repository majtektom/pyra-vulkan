// Proceduralne modele wioski i obozu (MeshBuilder, kolor w wierzchołkach) i encje rekwizytów świata.
#include "app/rpg_app.h"

#include <cmath>

#include "core/entity.h"
#include "core/light_component.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace rpg {

using namespace engine3d;

namespace {
// Nazwa siatki dla rodzaju rekwizytu (skrzynia ma dwie wersje: zamkniętą i otwartą).
const char* meshName(PropKind kind, bool open) {
    switch (kind) {
    case PropKind::House: return "rpg_house";
    case PropKind::Tent: return "rpg_tent";
    case PropKind::Campfire: return "rpg_campfire";
    case PropKind::Chest: return open ? "rpg_chest_open" : "rpg_chest";
    case PropKind::Totem: return "rpg_totem";
    case PropKind::Well: return "rpg_well";
    case PropKind::Tree:
    case PropKind::PineTree: return "rpg_rock";   // drzewa są modelami (spawnTree) - tu tylko dla kompletności
    case PropKind::Rock: return "rpg_rock";
    }
    return "rpg_rock";
}
} // namespace

// Wszystkie modele raz przy starcie. Wymiary w jednostkach świata (postać ma ok. 8 wzrostu).
// Fundamenty schodzą 2 jednostki pod ziemię - na pochyłym terenie nie widać szczeliny pod ścianą.
void RpgApp::buildPropMeshes() {
    MeshManager* mm = engine_.getMeshManager();
    const Vec3 wood{0.45f, 0.30f, 0.18f}, darkWood{0.30f, 0.19f, 0.11f}, stone{0.52f, 0.50f, 0.47f};

    {   // Dom: ściany z belek, dach dwuspadowy, drzwi i komin.
        MeshBuilder b;
        b.box({0.0f, 3.0f, 0.0f}, {15.0f, 10.0f, 12.0f}, {0.78f, 0.70f, 0.55f});
        b.box({0.0f, 0.2f, 0.0f}, {15.6f, 1.2f, 12.6f}, stone);
        b.gableRoof({0.0f, 8.0f, 0.0f}, 17.0f, 14.0f, 6.0f, {0.55f, 0.22f, 0.14f});
        b.box({0.0f, 2.6f, 6.05f}, {3.0f, 5.2f, 0.4f}, darkWood);   // drzwi (od strony +Z)
        b.box({-4.5f, 4.2f, 6.05f}, {2.2f, 2.0f, 0.3f}, {0.95f, 0.85f, 0.45f});   // okno
        b.box({4.5f, 4.2f, 6.05f}, {2.2f, 2.0f, 0.3f}, {0.95f, 0.85f, 0.45f});
        b.box({5.0f, 12.0f, -2.0f}, {1.6f, 5.0f, 1.6f}, stone);       // komin
        mm->loadMesh("rpg_house", b.build());
    }
    {   // Namiot goblinów: czworokątny ostrosłup ze skór na tyczkach.
        MeshBuilder b;
        b.pyramid({0.0f, -1.0f, 0.0f}, 11.0f, 11.0f, 10.0f, {0.48f, 0.36f, 0.22f});
        b.cylinder({0.0f, 8.0f, 0.0f}, 0.25f, 3.5f, 5, darkWood);
        b.box({0.0f, 1.8f, 5.3f}, {3.0f, 3.6f, 0.3f}, {0.18f, 0.12f, 0.08f});   // wejście
        mm->loadMesh("rpg_tent", b.build());
    }
    {   // Ognisko: krąg kamieni, polana i płomień.
        MeshBuilder b;
        for (int i = 0; i < 9; ++i) {
            const float a = static_cast<float>(i) * 6.2831853f / 9.0f;
            b.box({std::cos(a) * 2.6f, 0.3f, std::sin(a) * 2.6f}, {1.1f, 0.9f, 1.1f}, stone);
        }
        b.box({0.0f, 0.5f, 0.0f}, {4.0f, 0.6f, 0.7f}, darkWood);
        b.box({0.0f, 0.5f, 0.0f}, {0.7f, 0.6f, 4.0f}, darkWood);
        b.cone({0.0f, 0.6f, 0.0f}, 1.4f, 3.8f, 7, {1.0f, 0.55f, 0.1f});
        b.cone({0.0f, 0.6f, 0.0f}, 0.8f, 5.0f, 6, {1.0f, 0.85f, 0.3f});
        mm->loadMesh("rpg_campfire", b.build());
    }
    {   // Skrzynia herszta: zamknięta i otwarta (wieko odchylone do tyłu, w środku złoty blask amuletu).
        auto chest = [&](bool open) {
            MeshBuilder b;
            b.box({0.0f, 1.0f, 0.0f}, {4.4f, 2.4f, 2.8f}, wood);
            b.box({0.0f, 1.0f, 1.45f}, {4.6f, 0.4f, 0.2f}, {0.7f, 0.6f, 0.2f});   // okucie
            if (open) {
                b.box({0.0f, 3.4f, -1.6f}, {4.4f, 2.6f, 0.4f}, wood);
                b.box({0.0f, 2.3f, 0.0f}, {3.6f, 0.3f, 2.0f}, {1.0f, 0.85f, 0.3f});
            } else {
                b.box({0.0f, 2.5f, 0.0f}, {4.5f, 0.7f, 2.9f}, darkWood);
            }
            return b.build();
        };
        mm->loadMesh("rpg_chest", chest(false));
        mm->loadMesh("rpg_chest_open", chest(true));
    }
    {   // Totem: pal z czaszkami i rogami.
        MeshBuilder b;
        b.cylinder({0.0f, -1.0f, 0.0f}, 0.7f, 13.0f, 7, darkWood);
        b.box({0.0f, 10.5f, 0.0f}, {2.2f, 2.0f, 2.0f}, {0.9f, 0.88f, 0.8f});
        b.box({0.0f, 7.0f, 0.0f}, {1.8f, 1.6f, 1.6f}, {0.85f, 0.83f, 0.76f});
        b.cone({-1.4f, 11.2f, 0.0f}, 0.4f, 2.0f, 5, {0.7f, 0.65f, 0.55f});
        b.cone({1.4f, 11.2f, 0.0f}, 0.4f, 2.0f, 5, {0.7f, 0.65f, 0.55f});
        mm->loadMesh("rpg_totem", b.build());
    }
    {   // Studnia: kamienny krąg, dwa słupki i daszek.
        MeshBuilder b;
        b.cylinder({0.0f, -1.0f, 0.0f}, 2.8f, 3.4f, 10, stone);
        b.disk({0.0f, 2.45f, 0.0f}, 2.2f, 10, {0.15f, 0.25f, 0.35f});
        b.box({-2.4f, 4.0f, 0.0f}, {0.5f, 5.0f, 0.5f}, darkWood);
        b.box({2.4f, 4.0f, 0.0f}, {0.5f, 5.0f, 0.5f}, darkWood);
        b.gableRoof({0.0f, 6.4f, 0.0f}, 6.6f, 4.2f, 2.0f, {0.5f, 0.24f, 0.15f});
        mm->loadMesh("rpg_well", b.build());
    }
    {   // Skrzynia na zapasy (ruchoma, fizyka): sześcian 4 x 4 x 4 ze środkiem w (0,0,0) jak ciało w fizyce.
        MeshBuilder b;
        const float s = 2.0f * kCrateHalf;
        b.box({0.0f, 0.0f, 0.0f}, {s, s, s}, wood);
        for (float y : {-kCrateHalf + 0.35f, kCrateHalf - 0.35f}) {   // listwy wokół
            b.box({0.0f, y, 0.0f}, {s + 0.12f, 0.5f, s + 0.12f}, darkWood);
        }
        b.box({0.0f, 0.0f, 0.0f}, {s + 0.1f, s * 0.92f, 0.5f}, darkWood);
        mm->loadMesh("rpg_crate", b.build());
    }
    {   // Beczka: walec z wybrzuszeniem i obręczami, długość kapsuły fizyki (2 x (połowa + promień)).
        MeshBuilder b;
        const float h = 2.0f * (kBarrelHalf + kBarrelRadius) - 0.4f;
        b.cylinder({0.0f, -h * 0.5f, 0.0f}, kBarrelRadius * 0.9f, h, 12, wood);
        b.cylinder({0.0f, -h * 0.25f, 0.0f}, kBarrelRadius, h * 0.5f, 12, wood);
        for (float y : {-h * 0.42f, -h * 0.12f, h * 0.12f + 0.0f, h * 0.38f}) {
            b.cylinder({0.0f, y, 0.0f}, kBarrelRadius * 1.02f, 0.25f, 12, {0.25f, 0.24f, 0.24f});
        }
        mm->loadMesh("rpg_barrel", b.build());
    }
    {   // Beczka z prochem: ciemnoczerwona, czarne obręcze, na górze lont (zapalona - jasny płomyk).
        auto powder = [&](bool lit) {
            MeshBuilder b;
            const float h = 2.0f * (kBarrelHalf + kBarrelRadius) - 0.4f;
            b.cylinder({0.0f, -h * 0.5f, 0.0f}, kBarrelRadius * 0.9f, h, 12, {0.55f, 0.12f, 0.08f});
            b.cylinder({0.0f, -h * 0.25f, 0.0f}, kBarrelRadius, h * 0.5f, 12, {0.6f, 0.14f, 0.09f});
            for (float y : {-h * 0.42f, -h * 0.12f, h * 0.12f, h * 0.38f}) {
                b.cylinder({0.0f, y, 0.0f}, kBarrelRadius * 1.02f, 0.25f, 12, {0.08f, 0.08f, 0.08f});
            }
            b.cylinder({0.0f, h * 0.5f, 0.0f}, 0.12f, 0.9f, 5, {0.3f, 0.25f, 0.2f});   // lont
            if (lit) b.sphere({0.0f, h * 0.5f + 1.0f, 0.0f}, 0.35f, 3, 6, {1.0f, 0.9f, 0.3f});
            return b.build();
        };
        mm->loadMesh("rpg_powder", powder(false));
        mm->loadMesh("rpg_powder_lit", powder(true));
    }
    {   // Mikstura: czerwona kulka z szyjką i korkiem (świeci wyraźnie na trawie).
        MeshBuilder b;
        b.sphere({0.0f, 0.0f, 0.0f}, kPotionRadius, 5, 8, {0.85f, 0.1f, 0.15f});
        b.cylinder({0.0f, kPotionRadius * 0.7f, 0.0f}, 0.25f, 0.6f, 6, {0.75f, 0.85f, 0.9f});
        b.cylinder({0.0f, kPotionRadius * 0.7f + 0.6f, 0.0f}, 0.3f, 0.3f, 6, {0.5f, 0.35f, 0.2f});
        mm->loadMesh("rpg_potion", b.build());
    }
    {   // Głaz (drzewa, krzewy i trawa są modelami - app_vegetation.cpp).
        MeshBuilder b;
        b.sphere({0.0f, 0.6f, 0.0f}, 3.4f, 4, 6, {0.48f, 0.47f, 0.44f});
        b.sphere({1.8f, 0.2f, 1.0f}, 2.0f, 3, 5, {0.44f, 0.43f, 0.40f});
        mm->loadMesh("rpg_rock", b.build());
    }

    Material solid;
    solid.name = "rpg_solid";
    solid.roughnessFactor = 0.85f;
    solid.metallicFactor = 0.0f;
    solid.cullMode = CullMode::Back;
    solidMaterial_ = engine_.getMaterialManager()->add(solid);
    buildLampMeshes();
}

// Encje rekwizytów bieżącego świata (przy nowej grze stare są usuwane): budynki i obóz z MeshBuilder, drzewa z modeli
// (app_vegetation.cpp), a do tego dekoracja - krzewy, kwiaty i trawa bez kolizji. Ognisko dostaje światło punktowe.
void RpgApp::createPropEntities() {
    for (Entity* e : propEntities_) {
        if (e) scene_->removeEntity(e);
    }
    for (Entity* e : extraEntities_) scene_->removeEntity(e);
    for (Entity* e : looseEntities_) {
        if (e) scene_->removeEntity(e);
    }
    for (BlastView& b : blasts_) scene_->removeEntity(b.light);
    blasts_.clear();
    propEntities_.clear();
    extraEntities_.clear();
    looseEntities_.clear();
    campfireLight_ = nullptr;
    lamps_.clear();   // ich encje są w extraEntities_ (usunięte wyżej)
    static int generation = 0;
    ++generation;
    const std::string tag = "prop_" + std::to_string(generation) + "_";
    for (size_t i = 0; i < world_.props.size(); ++i) {
        const Prop& p = world_.props[i];
        if (p.kind == PropKind::Tree || p.kind == PropKind::PineTree) {
            propEntities_.push_back(spawnTree(p, static_cast<int>(i), tag + std::to_string(i)));
            continue;
        }
        Entity* e = scene_->createEntity(tag + std::to_string(i));
        auto* mc = e->addComponent<MeshComponent>(meshName(p.kind, p.open));
        mc->materialHandle = solidMaterial_;
        e->transform().position = p.pos;
        e->transform().rotation.y = p.yaw;
        propEntities_.push_back(e);
        if (p.kind == PropKind::Campfire) {
            campfireLightPos_ = {p.pos.x, p.pos.y + 4.0f, p.pos.z};
            campfireLight_ = scene_->createPointLight("campfire_light_" + std::to_string(generation), campfireLightPos_,
                                                      {1.0f, 0.6f, 0.25f}, 6.0f, kCampfireLightRange);
            // Ognisko ma pierwszeństwo do mapy cieni przed latarniami i pochodniami (app_lights.cpp).
            if (auto* l = campfireLight_->getComponent<LightComponent>()) l->shadowPriority = 1;
            extraEntities_.push_back(campfireLight_);
            placeCampfireEffects(p.pos);
        }
    }
    createLamps(tag);
    spawnDecoration(generation);
}

// Ruchome przedmioty: encja dla każdego nowego (mikstury pojawiają się w trakcie gry), pozycja i obrót
// prosto z ciała fizyki, a gdy przedmiot zniknie (podniesiona mikstura) - usuwamy encję.
void RpgApp::syncLooseObjects() {
    static int counter = 0;
    while (looseEntities_.size() < world_.loose.size()) {
        const LooseObject& o = world_.loose[looseEntities_.size()];
        const char* mesh = o.kind == LooseKind::Crate          ? "rpg_crate"
                           : o.kind == LooseKind::Barrel       ? "rpg_barrel"
                           : o.kind == LooseKind::PowderBarrel ? "rpg_powder"
                                                               : "rpg_potion";
        Entity* e = scene_->createEntity("loose_" + std::to_string(++counter));
        auto* mc = e->addComponent<MeshComponent>(mesh);
        mc->materialHandle = solidMaterial_;
        looseEntities_.push_back(e);
    }
    for (size_t i = 0; i < looseEntities_.size(); ++i) {
        Entity* e = looseEntities_[i];
        if (!e) continue;
        const physics::RigidBody* body = world_.looseBody(i);
        if (!body) {
            scene_->removeEntity(e);
            looseEntities_[i] = nullptr;
            continue;
        }
        e->transform().position = body->position;
        e->transform().rotation = physics::quaternionToEuler(body->orientation);
        // Zapalony lont miga coraz szybciej, im bliżej wybuchu.
        const LooseObject& o = world_.loose[i];
        if (o.kind == LooseKind::PowderBarrel) {
            const float rate = o.fuse < 0.0f ? 0.0f : 3.0f + (kPowderFuse - o.fuse) * 4.0f;
            const bool flash = o.fuse >= 0.0f && std::fmod(world_.time * rate, 1.0f) < 0.5f;
            if (auto* mc = e->getComponent<MeshComponent>()) mc->meshName = flash ? "rpg_powder_lit" : "rpg_powder";
        }
    }
}

// Rekwizyty zmieniające wygląd: otwarta skrzynia.
void RpgApp::syncProps() {
    for (size_t i = 0; i < world_.props.size() && i < propEntities_.size(); ++i) {
        const Prop& p = world_.props[i];
        if (p.kind != PropKind::Chest || !propEntities_[i]) continue;
        if (auto* mc = propEntities_[i]->getComponent<MeshComponent>()) mc->meshName = meshName(p.kind, p.open);
    }
}

} // namespace rpg
