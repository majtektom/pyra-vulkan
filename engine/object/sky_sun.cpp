// Światło słońca i otoczenia sceny liczone z modelu nieba (SkydomeRenderer).
#include "object/sky_sun.h"

#include "app/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "object/skydome_renderer.h"
#include "scene/scene.h"

namespace engine3d {

// Encja ze światłem kierunkowym; dalej zmienia je updateSkySun.
LightComponent* addSkySun(Scene& scene, const SkydomeRenderer& skydome, const std::string& name) {
    Entity* entity = scene.createDirectionalLight(name, skydome.getSunDirection(), skydome.getSunColor(), skydome.getSunIntensity());
    return entity->getComponent<LightComponent>();
}

// Pod horyzontem siła słońca schodzi do zera; zostaje słaba poświata nocy ze światła otoczenia.
void updateSkySun(Engine& engine, const SkydomeRenderer& skydome, LightComponent& sun) {
    sun.direction = skydome.getSunDirection();   // kierunek DO słońca
    sun.color = skydome.getSunColor();
    sun.intensity = skydome.getSunIntensity();
    const Vec3 ambient = skydome.getAmbientColor();
    engine.getRenderer()->setAmbientStrength(skydome.getAmbientStrength());
    engine.getRenderer()->setAmbientColor(ambient.x, ambient.y, ambient.z);
}

}  // namespace engine3d
