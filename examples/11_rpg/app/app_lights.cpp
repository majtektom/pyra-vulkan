// Lampy wioski i obozu: latarnia przy drzwiach każdego domu (nocą świeci też okno), pochodnia przy wejściu
// do każdego namiotu goblinów. Renderer liczy je w klastrach (piksel bierze tylko lampy, które do niego sięgają),
// a mgła wolumetryczna świeci wokół nich (JsonMap::setVolumetricFogLightGlow). Cienie: atlas ma 4 miejsca -
// dostają je lampy najbliżej bohatera (Renderer::setShadowFocus w updateLamps), ognisko ma pierwszeństwo.
#include "app/json_map.h"
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/light_component.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "core/noise.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace rpg {

using namespace engine3d;

namespace {
// Miejsca w układzie modelu (oś +Z = strona drzwi / wejścia, jak w buildPropMeshes).
const Vec3 kLanternLocal{2.45f, 5.8f, 6.55f};   // na ścianie między drzwiami a prawym oknem
const Vec3 kLanternLightLocal{2.45f, 5.6f, 7.8f};
const Vec3 kTorchLocal{3.4f, 0.0f, 7.2f};       // obok wejścia do namiotu
constexpr float kTorchFlameHeight = 6.2f;       // wysokość płomienia nad ziemią
} // namespace

// Siatki lamp i dwa materiały świecące: ciepła szybka/okno i pomarańczowy płomień (emisja > 1 łapie bloom).
void RpgApp::buildLampMeshes() {
    MeshManager* mm = engine_.getMeshManager();
    const Vec3 iron{0.12f, 0.11f, 0.10f}, darkWood{0.30f, 0.19f, 0.11f};
    {   // Latarnia na ścianie: wspornik, daszek i ramka; szybka to osobna siatka (świeci tylko nocą).
        MeshBuilder b;
        b.box({0.0f, 0.9f, -0.35f}, {0.2f, 0.2f, 0.7f}, iron);       // wspornik od ściany
        b.box({0.0f, 0.65f, 0.0f}, {0.95f, 0.15f, 0.95f}, iron);     // daszek
        b.pyramid({0.0f, 0.72f, 0.0f}, 0.9f, 0.9f, 0.45f, iron);
        b.box({0.0f, -0.65f, 0.0f}, {0.85f, 0.15f, 0.85f}, iron);    // podstawa
        for (float x : {-0.38f, 0.38f})
            for (float z : {-0.38f, 0.38f}) b.box({x, 0.0f, z}, {0.1f, 1.2f, 0.1f}, iron);
        b.box({0.0f, 0.0f, 0.0f}, {0.62f, 1.1f, 0.62f}, {0.35f, 0.33f, 0.28f});   // szybka w dzień (zgaszona)
        mm->loadMesh("rpg_lantern", b.build());
        MeshBuilder g;
        g.box({0.0f, 0.0f, 0.0f}, {0.66f, 1.12f, 0.66f}, {1.0f, 0.85f, 0.55f});
        mm->loadMesh("rpg_lantern_glow", g.build());
    }
    {   // Okna domu nocą: dwie tafle tuż przed oknami z buildPropMeshes (x = +-4,5, y = 4,2, z = 6,05).
        MeshBuilder b;
        for (float x : {-4.5f, 4.5f}) b.box({x, 4.2f, 6.22f}, {2.0f, 1.8f, 0.06f}, {1.0f, 0.8f, 0.5f});
        mm->loadMesh("rpg_window_glow", b.build());
    }
    {   // Pochodnia: kij wbity w ziemię, owinięta głowica i płomień (osobna siatka z materiałem płomienia).
        MeshBuilder b;
        b.cylinder({0.0f, -1.0f, 0.0f}, 0.18f, kTorchFlameHeight, 6, darkWood);
        b.cylinder({0.0f, kTorchFlameHeight - 1.6f, 0.0f}, 0.3f, 0.9f, 6, {0.25f, 0.2f, 0.15f});
        mm->loadMesh("rpg_torch", b.build());
        MeshBuilder f;
        f.cone({0.0f, kTorchFlameHeight - 0.8f, 0.0f}, 0.45f, 1.5f, 6, {1.0f, 0.6f, 0.2f});
        f.cone({0.0f, kTorchFlameHeight - 0.8f, 0.0f}, 0.25f, 2.0f, 5, {1.0f, 0.85f, 0.4f});
        mm->loadMesh("rpg_torch_flame", f.build());
    }
    Material glow;
    glow.name = "rpg_lamp_glow";
    glow.roughnessFactor = 0.9f;
    glow.metallicFactor = 0.0f;
    glow.emissionColor = {1.0f, 0.72f, 0.38f, 1.0f};
    glow.emissionStrength = 2.5f;
    glowMaterial_ = engine_.getMaterialManager()->add(glow);
    Material flame = glow;
    flame.name = "rpg_torch_flame";
    flame.emissionColor = {1.0f, 0.5f, 0.15f, 1.0f};
    flame.emissionStrength = 4.0f;
    flameMaterial_ = engine_.getMaterialManager()->add(flame);
}

// Encje lamp dla bieżącego świata: latarnia + okna przy każdym domu, pochodnia przy każdym namiocie.
// Wszystkie trafiają do extraEntities_ (createPropEntities usuwa je przy nowej grze).
void RpgApp::createLamps(const std::string& tag) {
    int counter = 0;
    // Encja z siatką w miejscu `local` układu rekwizytu p (obrót o yaw jak model rekwizytu).
    auto part = [&](const Prop& p, const char* mesh, MaterialHandle material, const Vec3& local, bool shadows) {
        Entity* e = scene_->createEntity(tag + "lamp_" + std::to_string(++counter));
        auto* mc = e->addComponent<MeshComponent>(mesh);
        mc->materialHandle = material;
        mc->castShadows = shadows;
        e->transform().position = p.pos + rotateY(local, p.yaw);
        e->transform().rotation.y = p.yaw;
        extraEntities_.push_back(e);
        return e;
    };
    auto light = [&](const Vec3& pos, const Vec3& color, float range) {
        Entity* e = scene_->createPointLight(tag + "lamp_light_" + std::to_string(++counter), pos, color, 0.0f, range);
        extraEntities_.push_back(e);
        return e;
    };
    for (const Prop& p : world_.props) {
        if (p.kind == PropKind::House) {
            LampView lamp;
            part(p, "rpg_lantern", solidMaterial_, kLanternLocal, true);
            lamp.glow = part(p, "rpg_lantern_glow", glowMaterial_, kLanternLocal, false);
            lamp.windows = part(p, "rpg_window_glow", glowMaterial_, {0.0f, 0.0f, 0.0f}, false);
            lamp.pos = p.pos + rotateY(kLanternLightLocal, p.yaw);
            lamp.light = light(lamp.pos, {1.0f, 0.72f, 0.42f}, kLanternLightRange);
            lamps_.push_back(lamp);
        } else if (p.kind == PropKind::Tent) {
            LampView lamp;
            lamp.torch = true;
            Vec3 base = p.pos + rotateY(kTorchLocal, p.yaw);
            base.y = world_.heightAt(base.x, base.z);
            Prop torchProp = p;
            torchProp.pos = base;
            part(torchProp, "rpg_torch", solidMaterial_, {0.0f, 0.0f, 0.0f}, true);
            part(torchProp, "rpg_torch_flame", flameMaterial_, {0.0f, 0.0f, 0.0f}, false);
            lamp.pos = {base.x, base.y + kTorchFlameHeight + 0.6f, base.z};
            lamp.light = light(lamp.pos, {1.0f, 0.55f, 0.2f}, kTorchLightRange);
            lamp.seed = static_cast<float>(lamps_.size()) * 17.3f;
            lamps_.push_back(lamp);
        }
    }
    engine_.map().setVolumetricFogLightGlow(kFogLightGlow);
}

// Co klatkę: cienie lamp wokół bohatera; o zmroku latarnie i okna się zapalają (szybki świecą, światło włączone), w dzień gasną.
// Pochodnie płoną zawsze - w dzień słabo - i migoczą jak ognisko (wolna fala + szybkie drganie z szumu),
// a środek ich światła drga o kilka centymetrów, więc krąg światła na ziemi lekko faluje.
void RpgApp::updateLamps(float daylight) {
    // Cienie świateł lokalnych przy bohaterze, nie przy kamerze (kamera bywa daleko za postacią).
    engine_.getRenderer()->setShadowFocus(world_.hero.pos);
    static const ValueNoise noise{4242u};
    const float t = world_.time;
    const bool night = daylight < kLampsOnDaylight;
    for (LampView& lamp : lamps_) {
        auto* l = lamp.light ? lamp.light->getComponent<LightComponent>() : nullptr;
        if (!l) continue;
        if (!lamp.torch) {
            // Latarnia: płynne rozjaśnianie w przedziale jasności dnia 0..kLampsOnDaylight (bez skoku).
            const float on = 1.0f - smoothstep(kLampsOnDaylight * 0.6f, kLampsOnDaylight, daylight);
            l->intensity = kLanternNightIntensity * on;
            lamp.light->setActive(on > 0.0f);
            if (lamp.glow) lamp.glow->setActive(night);
            if (lamp.windows) lamp.windows->setActive(night);
            continue;
        }
        const float slow = noise.value(t * 1.7f, lamp.seed);
        const float fast = noise.value(t * 11.0f, lamp.seed + 5.5f);
        const float flicker = std::clamp(1.0f + 0.2f * slow + 0.12f * fast, 0.6f, 1.35f);
        l->intensity = (kTorchDayIntensity + (kTorchNightIntensity - kTorchDayIntensity) * (1.0f - daylight)) * flicker;
        lamp.light->transform().position = {lamp.pos.x + 0.12f * fast, lamp.pos.y + 0.2f * slow,
                                            lamp.pos.z + 0.12f * noise.value(t * 4.0f, lamp.seed + 9.0f)};
    }
}

} // namespace rpg
