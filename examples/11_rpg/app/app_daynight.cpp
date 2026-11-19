// Pora dnia: niebo (SkydomeRenderer), słońce / księżyc, światło otoczenia, mgła i ognisko - z zegara świata.
#include "app/rpg_app.h"

#include <algorithm>
#include <cmath>

#include "core/entity.h"
#include "core/light_component.h"
#include "object/ocean_renderer.h"
#include "object/skydome_renderer.h"

namespace rpg {

using namespace engine3d;

namespace {
Vec3 mix(const Vec3& a, const Vec3& b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
} // namespace

// Co klatkę:
//  1. skydome dostaje godzinę i wysokość słońca (barwa nieba, tarcza słońca, gwiazdy w nocy),
//  2. światło kierunkowe: w dzień słońce (kierunek, barwa i siła z modelu nieba), w nocy słaby, chłodny
//     księżyc z przeciwnej strony - bez niego noc byłaby czarna i nie dałoby się grać,
//  3. otoczenie i mgła przechodzą między kolorami dnia i nocy (daylight 0..1 z wysokości słońca),
//  4. ognisko w obozie świeci mocniej, gdy jest ciemno.
void RpgApp::updateDayNight() {
    auto sky = engine_.getSkydome();
    const float hour = world_.hourOfDay();
    float elevation = 0.0f;
    Vec3 sunDir{0.0f, 1.0f, 0.0f};
    Vec3 sunColor{1.0f, 0.96f, 0.88f};
    float sunIntensity = 2.2f;
    if (sky) {
        sky->setTimeOfDay(hour);        // pora dnia nieba (barwy, położenie słońca, gwiazdy) z zegara gry
        sky->setCloudTime(world_.time); // chmury płyną w sekundach gry, niezależnie od tempa doby
        SkydomeConfig cfg = sky->getConfig();
        sunDir = sky->getSunDirection();
        cfg.sunElevation = std::asin(std::clamp(sunDir.y, -1.0f, 1.0f)) * 57.29578f;   // siła słońca liczy się z wysokości
        sky->setConfig(cfg);
        elevation = cfg.sunElevation;
        sunColor = sky->getSunColor();
        sunIntensity = sky->getSunIntensity() * 0.55f;   // model nieba daje do 4,5 - w tej scenie wystarczy ok. 2,5
    }
    if (auto ocean = engine_.getOcean()) ocean->setTime(world_.time);

    // 0 = głęboka noc (słońce 12 stopni pod horyzontem), 1 = dzień (słońce 10 stopni nad horyzontem).
    const float daylight = smoothstep(-12.0f, 10.0f, elevation);

    if (sun_) {
        if (auto* light = sun_->getComponent<LightComponent>()) {
            const float moon = 0.36f * (1.0f - smoothstep(-4.0f, 2.0f, elevation));
            if (sunIntensity >= moon) {
                light->direction = sunDir;
                light->color = sunColor;
                light->intensity = sunIntensity;
            } else {
                // Księżyc naprzeciw słońca (nad horyzontem, gdy słońce jest pod nim).
                light->direction = normalize(Vec3{-sunDir.x, std::max(0.35f, -sunDir.y), -sunDir.z});
                light->color = {0.55f, 0.65f, 1.0f};
                light->intensity = moon;
            }
        }
    }

    const Vec3 skyAmb = mix({0.22f, 0.28f, 0.50f}, {0.70f, 0.78f, 0.95f}, daylight);
    const Vec3 groundAmb = mix({0.08f, 0.08f, 0.12f}, {0.50f, 0.46f, 0.36f}, daylight);
    engine_.setAmbientStrength(0.12f + 0.30f * daylight);
    engine_.setAmbientColor(skyAmb.x, skyAmb.y, skyAmb.z);
    engine_.setAmbientGroundColor(groundAmb.x, groundAmb.y, groundAmb.z);
    const Vec3 fog = mix({0.05f, 0.07f, 0.13f}, {0.62f, 0.72f, 0.88f}, daylight);
    engine_.setFogColor(fog.x, fog.y, fog.z);

    if (campfireLight_) {
        if (auto* light = campfireLight_->getComponent<LightComponent>()) light->intensity = 5.0f + 9.0f * (1.0f - daylight);
    }
}

} // namespace rpg
