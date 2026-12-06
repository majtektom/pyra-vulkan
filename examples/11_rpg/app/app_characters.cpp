// Postacie na ekranie: modele glTF (bohater, starszy, gobliny), animacje dobrane do ruchu, ragdoll po śmierci.
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/logger.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace rpg {

using namespace engine3d;

namespace {

// Instancja modelu jako encja sceny (unikalna nazwa) z animatorem ustawionym na "idle".
bool makeView(Engine& engine, Scene* scene, GltfSkinnedModel& model, const GltfRagdollRig& rig, CharacterView& view,
              const std::string& name, float scale, float footOffset) {
    view.model = &model.getModel();
    view.rig = &rig;
    if (!view.instance.initialize(engine.getRenderer(), model)) return false;
    view.root = view.instance.instantiate(scene, name);
    view.scale = scale;
    view.footOffset = footOffset;
    view.anim.bind(&view.instance, &model.getModel());
    view.anim.play(clip::kIdle, 0.0f);
    return view.root != nullptr;
}
} // namespace

// Modele postaci glTF ze szkieletem (bohater, goblin) - wspólne dla wszystkich ich instancji.
bool RpgApp::loadCharacterModels() {
    for (auto [model, path] : {std::pair{&heroModel_, kHeroModel}, std::pair{&goblinModel_, kGoblinModel}}) {
        if (!model->load(engine_.getRenderer(), engine_.getMeshManager(), engine_.getMaterialManager(),
                         engine_.getAssetRegistry(), path)) {
            LOG_ERROR("Nie udało się wczytać modelu {}", path);
            return false;
        }
        LOG_INFO("Model {}: {} animacji", path, model->getModel().animations.size());
    }
    // Ragdoll z kości modelu: poza spoczynkowa = pierwsza klatka "idle". Szablony (sama fizyka, bez grafiki)
    // dostaje symulacja - użyje ich w chwili śmierci postaci.
    for (auto [model, rig] : {std::pair{&heroModel_, &heroRig_}, std::pair{&goblinModel_, &goblinRig_}}) {
        const GltfModel& m = model->getModel();
        GltfPose rest;
        sampleAnimationPose(m, findAnimation(m, clip::kIdle), 0.0f, rest);
        if (buildHumanoidRagdollRig(m, rest, *rig)) {
            LOG_INFO("Ragdoll: {} części ze szkieletu", rig->tmpl.parts.size());
        } else {
            LOG_WARN("Model bez szkieletu Mixamo - pokonana postać upadnie jako jedna kapsuła");
        }
    }
    world_.heroRagdoll = heroRig_.tmpl;
    world_.goblinRagdoll = goblinRig_.tmpl;
    return true;
}

// Encje postaci dla bieżącego świata. Przy nowej grze stare usuwamy (instancje zwalniają bufory kości).
void RpgApp::createCharacterViews() {
    auto drop = [this](std::unique_ptr<CharacterView>& v) {
        if (v && v->root) scene_->removeEntity(v->root);
        v.reset();
    };
    if (heroView_ || !enemyViews_.empty()) engine_.getRenderer()->waitIdle();   // GPU może jeszcze czytać bufory kości
    drop(heroView_);
    drop(elderView_);
    for (auto& v : enemyViews_) drop(v);
    enemyViews_.clear();

    static int generation = 0;
    ++generation;
    const std::string tag = "_" + std::to_string(generation);
    heroView_ = std::make_unique<CharacterView>();
    makeView(engine_, scene_, heroModel_, heroRig_, *heroView_, "hero" + tag, kHeroScale, 0.0f);
    // Starszy wioski: ten sam model co bohater, nieco mniejszy (zgarbiony staruszek).
    elderView_ = std::make_unique<CharacterView>();
    makeView(engine_, scene_, heroModel_, heroRig_, *elderView_, "elder" + tag, kHeroScale * 0.92f, 0.0f);
    for (size_t i = 0; i < world_.enemies.size(); ++i) {
        const float s = kGoblinScale * world_.enemies[i].def->scale;
        auto view = std::make_unique<CharacterView>();
        makeView(engine_, scene_, goblinModel_, goblinRig_, *view, "goblin" + tag + "_" + std::to_string(i), s,
                 kGoblinFootOffset * s);
        enemyViews_.push_back(std::move(view));
    }
}

// Klip i tempo z ruchu postaci:
//   atak  - klip ciosu, tempo dopasowane tak, by animacja trwała dokładnie AttackDef::duration (cios pada razem z symulacją),
//   ruch  - chód / trucht / sprint według prędkości, tempo = prędkość / naturalna prędkość klipu (bez ślizgania stóp),
//   stoi  - idle (goblin w walce: postawa z mieczem),
//   śmierć - ragdoll: kości idą za częściami ciała w fizyce (syncRagdoll); bez ragdolla model leży tak,
//            jak upadła kapsuła (World::actorPose).
void RpgApp::syncCharacter(CharacterView& view, const Actor& a, bool isHero, bool chasing, float dt) {
    if (!view.root) return;
    if (syncRagdoll(view, a)) return;
    auto& tr = view.root->transform();

    if (a.state == ActorState::Dead) {
        view.anim.setPaused(world_.time - a.deathTime > 0.4f);
    } else if (a.state == ActorState::Attack && a.attack) {
        view.anim.setPaused(false);
        if (a.attackSerial != view.lastAttackSerial) {
            view.lastAttackSerial = a.attackSerial;
            view.anim.play(a.attack->clip, 0.08f, false, 1.0f, true);
            view.anim.setSpeed(view.anim.duration() / a.attack->duration);
        }
    } else if (a.speed > 0.5f) {
        view.anim.setPaused(false);
        const float walkJog = (kHeroWalkSpeed + kHeroJogSpeed) * 0.5f;
        const float jogSprint = (kHeroJogSpeed + kHeroSprintSpeed) * 0.5f;
        const char* clipName = clip::kJog;
        float natural = kJogClipSpeed;
        if (a.speed < walkJog * (isHero ? 1.0f : 0.8f)) {
            clipName = clip::kWalk;
            natural = kWalkClipSpeed;
        } else if (isHero && a.speed > jogSprint) {
            clipName = clip::kSprint;
            natural = kSprintClipSpeed;
        }
        const float scaleFix = kHeroScale / view.scale;   // większy goblin stawia dłuższe kroki
        view.anim.play(clipName, 0.2f, true);
        view.anim.setSpeed(std::clamp(a.speed / natural * scaleFix, 0.4f, 1.8f));
    } else {
        view.anim.setPaused(false);
        const char* idle = (!isHero && chasing && view.anim.hasClip(clip::kSwordIdle)) ? clip::kSwordIdle : clip::kIdle;
        view.anim.play(idle, 0.25f, true);
        view.anim.setSpeed(1.0f);
    }

    view.anim.update(dt);
    // Stopy i obrót z fizyki: żywa postać stoi pionowo, pokonana leży tak, jak przewróciło ją ciało.
    Vec3 feet;
    Quaternion q;
    world_.actorPose(a, feet, q);
    const Vec3 up = rotateVector(q, {0.0f, 1.0f, 0.0f});
    // Kapsuła ma promień grubszy niż leżący model - leżąca postać opada o część promienia.
    const float sink = (1.0f - std::abs(up.y)) * kActorCapsuleRadius * 0.6f;
    tr.position = {feet.x + up.x * view.footOffset, feet.y + up.y * view.footOffset - sink, feet.z + up.z * view.footOffset};
    tr.rotation = physics::quaternionToEuler(q);
    view.lifePos = tr.position;   // układ, w którym była ostatnia klatka animacji (punkt startu ragdolla)
    view.lifeYaw = a.yaw;
    tr.scale = {view.scale, view.scale, view.scale};
}

// Ragdoll na ekranie. Pozę liczymy w układzie encji (obrót yaw z chwili śmierci, skala modelu):
//   1. części ciała z fizyki -> poza szkieletu (computeRagdollPose),
//   2. przez kRagdollBlendSeconds mieszamy ją z ostatnią klatką animacji - postać "przechodzi" w bezwładne
//      ciało zamiast przeskoczyć do pozy spoczynkowej ragdolla,
//   3. poza -> macierze kości -> GPU (jak w animacji).
// Po przejściu encja jedzie za miednicą (ciało odrzucone wybuchem nie wychodzi poza swoją encję).
bool RpgApp::syncRagdoll(CharacterView& view, const Actor& a) {
    if (!a.ragdoll.active() || !view.rig || !view.rig->valid() || !view.model) {
        view.ragdollOn = false;
        return false;
    }
    if (!view.ragdollOn) {
        view.ragdollOn = true;
        view.ragdollStart = world_.time;
        completePose(*view.model, view.anim.pose(), view.deathPose);
    }
    std::vector<RagdollPartPose> parts;
    parts.reserve(a.ragdoll.bodies.size());
    for (physics::BodyId id : a.ragdoll.bodies) {
        const physics::RigidBody& b = world_.physics.body(id);
        parts.push_back({b.position, b.orientation});
    }
    const float t = std::clamp((world_.time - view.ragdollStart) / kRagdollBlendSeconds, 0.0f, 1.0f);
    RagdollFrame frame;
    frame.rotation = quaternionFromAxisAngle({0.0f, 1.0f, 0.0f}, view.lifeYaw);
    frame.scale = view.scale;
    frame.position = t < 1.0f ? view.lifePos : parts[0].position;
    computeRagdollPose(*view.model, *view.rig, parts, frame, view.deathPose, view.ragdollPose);
    blendPoses(view.deathPose, view.ragdollPose, t, view.mixedPose);
    poseToJointMatrices(*view.model, view.mixedPose, view.joints);
    view.instance.setJointMatrices(view.joints);
    auto& tr = view.root->transform();
    tr.position = frame.position;
    tr.rotation = {0.0f, view.lifeYaw, 0.0f};
    tr.scale = {view.scale, view.scale, view.scale};
    return true;
}

// Co klatkę: modele postaci dostają pozycję i stan z symulacji (animacja wg stanu, ragdoll po śmierci).
void RpgApp::syncCharacters(float dt) {
    if (heroView_) syncCharacter(*heroView_, world_.hero, true, false, dt);
    if (elderView_) syncCharacter(*elderView_, world_.elder, true, false, dt);
    for (size_t i = 0; i < enemyViews_.size() && i < world_.enemies.size(); ++i) {
        const Enemy& e = world_.enemies[i];
        CharacterView& v = *enemyViews_[i];
        v.instance.setVisible(e.alive);
        if (e.alive) syncCharacter(v, e, false, e.mind == EnemyMind::Chase, dt);
    }
}

} // namespace rpg
