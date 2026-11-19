// Postacie na ekranie: modele glTF (bohater, starszy, gobliny), animacje dobrane do ruchu, upadek po śmierci.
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
constexpr float kHalfPi = 1.5707963f;

// Instancja modelu jako encja sceny (unikalna nazwa) z animatorem ustawionym na "idle".
bool makeView(Engine& engine, Scene* scene, GltfSkinnedModel& model, CharacterView& view, const std::string& name,
              float scale, float footOffset) {
    if (!view.instance.initialize(engine.getRenderer(), model)) return false;
    view.root = view.instance.instantiate(scene, name);
    view.scale = scale;
    view.footOffset = footOffset;
    view.anim.bind(&view.instance, &model.getModel());
    view.anim.play(clip::kIdle, 0.0f);
    return view.root != nullptr;
}
} // namespace

bool RpgApp::loadCharacterModels() {
    for (auto [model, path] : {std::pair{&heroModel_, kHeroModel}, std::pair{&goblinModel_, kGoblinModel}}) {
        if (!model->load(engine_.getRenderer(), engine_.getMeshManager(), engine_.getMaterialManager(),
                         engine_.getAssetRegistry(), path)) {
            LOG_ERROR("Nie udało się wczytać modelu {}", path);
            return false;
        }
        LOG_INFO("Model {}: {} animacji", path, model->getModel().animations.size());
    }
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
    makeView(engine_, scene_, heroModel_, *heroView_, "hero" + tag, kHeroScale, 0.0f);
    // Starszy wioski: ten sam model co bohater, nieco mniejszy (zgarbiony staruszek).
    elderView_ = std::make_unique<CharacterView>();
    makeView(engine_, scene_, heroModel_, *elderView_, "elder" + tag, kHeroScale * 0.92f, 0.0f);
    for (size_t i = 0; i < world_.enemies.size(); ++i) {
        const float s = kGoblinScale * world_.enemies[i].def->scale;
        auto view = std::make_unique<CharacterView>();
        makeView(engine_, scene_, goblinModel_, *view, "goblin" + tag + "_" + std::to_string(i), s, kGoblinFootOffset * s);
        enemyViews_.push_back(std::move(view));
    }
}

// Klip i tempo z ruchu postaci:
//   atak  - klip ciosu, tempo dopasowane tak, by animacja trwała dokładnie AttackDef::duration (cios pada razem z symulacją),
//   ruch  - chód / trucht / sprint według prędkości, tempo = prędkość / naturalna prędkość klipu (bez ślizgania stóp),
//   stoi  - idle (goblin w walce: postawa z mieczem),
//   śmierć - poza zastyga, a model przewraca się na plecy i lekko zapada.
void RpgApp::syncCharacter(CharacterView& view, const Actor& a, bool isHero, bool chasing, float dt) {
    if (!view.root) return;
    auto& tr = view.root->transform();
    float tilt = 0.0f, sink = 0.0f;

    if (a.state == ActorState::Dead) {
        const float t = std::clamp((world_.time - a.deathTime) / 0.7f, 0.0f, 1.0f);
        tilt = -kHalfPi * t * t;                      // upadek przyspiesza
        sink = view.footOffset * 0.75f * t;           // goblin ma środek w biodrach - kładziemy go na ziemi
        view.anim.setPaused(t >= 1.0f);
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
    tr.position = {a.pos.x, a.pos.y + view.footOffset - sink, a.pos.z};
    tr.rotation = {tilt, a.yaw, 0.0f};
    tr.scale = {view.scale, view.scale, view.scale};
}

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
