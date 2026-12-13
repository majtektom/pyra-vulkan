// Pokaz świateł: lampy galerii, karuzela kul, pierścień zmieniający barwy, reflektory, parkiet i świetliki.
#include "light_show.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "core/engine.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/mesh_builder.h"
#include "core/mesh_component.h"
#include "core/noise.h"
#include "render/material_manager.h"
#include "scene/scene.h"

using namespace engine3d;

namespace {

constexpr int kPaletteSize = 24;          // barwy kulek: koło barw co 15 stopni
constexpr float kTwoPi = 6.2831853f;

// Liczby pokazu w jednym miejscu (zasięg = odległość połowy jasności, światło sięga 2,5 x dalej).
constexpr float kLampRange = 7.0f, kLampIntensity = 6.0f;
constexpr int kOrbiters = 6;
constexpr float kOrbitRadius = 27.0f, kOrbitSpeed = 0.22f, kOrbiterRange = 6.0f, kOrbiterIntensity = 6.0f;
constexpr int kCarRing = 8;
constexpr float kCarRingRadius = 11.0f, kCarRingRange = 4.0f, kCarRingIntensity = 7.0f, kHueSpeed = 0.08f;
constexpr int kSpots = 3;
constexpr float kSpotDistance = 17.0f, kSpotHeight = 13.0f, kSpotRange = 14.0f, kSpotIntensity = 30.0f;
constexpr int kDiscoSide = 8;
constexpr float kDiscoSpacing = 3.8f, kDiscoRange = 2.2f, kDiscoIntensity = 5.0f;
constexpr int kFireflies = 30;
constexpr float kFireflyRange = 1.8f, kFireflyIntensity = 3.0f;
constexpr float kDayFactor = 0.3f;        // w dzień pokaz świeci słabiej (lampy są zgaszone)

// Barwa nasycona z koła barw (hue 0..1): czerwony -> żółty -> zielony -> niebieski -> fioletowy -> czerwony.
Vec3 hueColor(float hue) {
    const float h = (hue - std::floor(hue)) * 6.0f;
    return {std::clamp(std::abs(h - 3.0f) - 1.0f, 0.0f, 1.0f), std::clamp(2.0f - std::abs(h - 2.0f), 0.0f, 1.0f),
            std::clamp(2.0f - std::abs(h - 4.0f), 0.0f, 1.0f)};
}

// Materiał świecący własnym światłem w danej barwie (emisja > 1 - poświata bloom).
MaterialHandle emissive(MaterialManager* materials, const std::string& name, const Vec3& color, float strength) {
    Material m;
    m.name = name;
    m.color = {color.x, color.y, color.z, 1.0f};
    m.emissionColor = {color.x, color.y, color.z, 1.0f};
    m.emissionStrength = strength;
    return materials->add(m);
}

} // namespace

// Światło punktowe + kulka; zwraca oba, żeby update mógł je przesuwać i barwić.
LightShow::Orb LightShow::makeOrb(const Vec3& pos, const Vec3& color, float range, float orbScale,
                                  MaterialHandle material, bool shadows) {
    Orb o;
    const std::string id = std::to_string(++counter_);
    o.base = pos;
    o.light = scene_->createPointLight("show_light_" + id, pos, color, 0.0f, range);
    o.lc = o.light->getComponent<LightComponent>();
    o.lc->castShadows = shadows;
    o.orb = scene_->createEntity("show_orb_" + id);
    auto* mc = o.orb->addComponent<MeshComponent>("show_orb");
    mc->materialHandle = material;
    mc->castShadows = false;
    o.orb->transform().position = pos;
    o.orb->transform().scale = {orbScale, orbScale, orbScale};
    ++lights_;
    return o;
}

// Najbliższy materiał palety dla barwy hue.
MaterialHandle LightShow::paletteAt(float hue) const {
    const float h = hue - std::floor(hue);
    return palette_[static_cast<size_t>(h * kPaletteSize + 0.5f) % palette_.size()];
}

// Podmiana materiału kulki - po zmianie uchwytu trzeba wyzerować materialInstance (inaczej zostaje stary).
void LightShow::setOrbMaterial(Orb& orb, MaterialHandle material) {
    auto* mc = orb.orb->getComponent<MeshComponent>();
    if (mc->materialHandle == material) return;
    mc->materialHandle = material;
    mc->materialInstance.reset();
}

// Wszystkie grupy świateł; pozycje z układu sceny (layout), liczby ze stałych na górze pliku.
void LightShow::build(Engine& engine, Scene* scene, const LightShowLayout& layout) {
    engine_ = &engine;
    scene_ = scene;
    layout_ = layout;
    MeshManager* meshes = engine.getMeshManager();
    MaterialManager* materials = engine.getMaterialManager();

    meshes->loadMesh("show_orb", MeshBuilder().uvSphere({}, 0.3f, 10, 20, {1, 1, 1}).build());
    meshes->loadMesh("show_pole", MeshBuilder().cylinder({}, 0.12f, 1.0f, 10, {0.15f, 0.15f, 0.17f}).build());
    meshes->loadMesh("show_spot_head", MeshBuilder().box({}, {0.9f, 0.9f, 0.9f}, {0.1f, 0.1f, 0.12f}).build());
    for (int i = 0; i < kPaletteSize; ++i) {
        palette_.push_back(emissive(materials, "show_palette_" + std::to_string(i),
                                    hueColor(static_cast<float>(i) / kPaletteSize), 5.0f));
    }
    warmBulb_ = emissive(materials, "show_warm_bulb", {1.0f, 0.8f, 0.5f}, 6.0f);
    firefly_ = emissive(materials, "show_firefly", {0.75f, 1.0f, 0.3f}, 8.0f);
    Material metal;
    metal.name = "show_pole";
    metal.metallicFactor = 1.0f;
    metal.roughnessFactor = 0.45f;
    const MaterialHandle poleMat = materials->add(metal);
    // Słup od ziemi do wysokości h (siatka ma wysokość 1 - skala Y).
    auto pole = [&](const Vec3& top, float radiusScale) {
        Entity* e = scene_->createEntity("show_pole_" + std::to_string(++counter_));
        e->addComponent<MeshComponent>("show_pole")->materialHandle = poleMat;
        e->transform().position = {top.x, 0.0f, top.z};
        e->transform().scale = {radiusScale, top.y, radiusScale};
    };

    // 1. Lampy galerii: po obu stronach, co drugi rząd (między kulami jest miejsce na napisy).
    for (int row = 0; row < layout.galleryRows; row += 2) {
        for (float side : {-1.0f, 1.0f}) {
            const Vec3 p = layout.galleryOrigin +
                           Vec3{side * (layout.galleryHalfWidth - 4.0f), 5.5f, -(row + 0.5f) * layout.galleryRowSpacing};
            lamps_.push_back(makeOrb(p, {1.0f, 0.78f, 0.5f}, kLampRange, 1.2f, warmBulb_, true));
            pole({p.x, p.y - 0.35f, p.z}, 1.0f);
        }
    }

    // 2. Karuzela nad galerią: stała barwa każdej kuli, równe odstępy na okręgu.
    for (int i = 0; i < kOrbiters; ++i) {
        const float hue = static_cast<float>(i) / kOrbiters;
        Orb o = makeOrb(layout.galleryOrigin, hueColor(hue), kOrbiterRange, 1.6f, paletteAt(hue), false);
        o.phase = static_cast<float>(i) / kOrbiters * kTwoPi;
        orbiters_.push_back(o);
    }

    // 3. Pierścień wokół samochodu: barwy przesuwają się po kole barw.
    for (int i = 0; i < kCarRing; ++i) {
        const float a = static_cast<float>(i) / kCarRing * kTwoPi;
        const Vec3 p = layout.car + Vec3{std::sin(a) * kCarRingRadius, 1.0f, std::cos(a) * kCarRingRadius};
        Orb o = makeOrb(p, hueColor(0.0f), kCarRingRange, 1.0f, palette_[0], false);
        o.phase = static_cast<float>(i) / kCarRing;
        carRing_.push_back(o);
    }

    // 4. Reflektory na masztach: stożek światła z cieniem, pierwszeństwo do map cieni (atlas ma 4 miejsca).
    const Vec3 spotColors[kSpots] = {{1.0f, 0.95f, 0.85f}, {0.3f, 0.8f, 1.0f}, {1.0f, 0.3f, 0.8f}};
    for (int i = 0; i < kSpots; ++i) {
        const float a = static_cast<float>(i) / kSpots * kTwoPi + 0.5f;
        const Vec3 p = layout.car + Vec3{std::sin(a) * kSpotDistance, kSpotHeight, std::cos(a) * kSpotDistance};
        Entity* e = scene_->createSpotLight("show_spot_" + std::to_string(i), p, normalize(layout.car - p),
                                            spotColors[i], 0.0f, kSpotRange, 10.0f, 16.0f);
        auto* lc = e->getComponent<LightComponent>();
        lc->shadowPriority = 1;
        spots_.push_back({lc, p, static_cast<float>(i) * 2.1f});
        ++lights_;
        pole({p.x, p.y - 0.6f, p.z}, 2.0f);
        Entity* head = scene_->createEntity("show_spot_head_" + std::to_string(i));
        head->addComponent<MeshComponent>("show_spot_head")->materialHandle = poleMat;
        head->getComponent<MeshComponent>()->castShadows = false;   // obudowa w środku światła zasłoniłaby stożek
        head->transform().position = p + Vec3{0.0f, 0.6f, 0.0f};
    }

    // 5. Parkiet: jasna lakierowana posadzka (kolorowe plamy światła + odblaski) i siatka świateł tuż nad nią.
    {
        const float size = kDiscoSide * kDiscoSpacing + 2.0f;
        meshes->loadMesh("show_disco_floor", MeshBuilder().box({}, {size, 0.2f, size}, {1, 1, 1}).build());
        Material floor;
        floor.name = "show_disco_floor";
        // Jasnoszara płyta: barwę plam światła daje światło rozproszone (czarna, prawie lustrzana posadzka
        // pokazywała tylko drobne odblaski i była ciemniejsza od piasku obok), a połysk - lakier nad nią.
        floor.color = {0.55f, 0.55f, 0.58f, 1.0f};
        floor.roughnessFactor = 0.5f;
        floor.metallicFactor = 0.0f;
        floor.clearcoat = 0.6f;
        floor.clearcoatRoughness = 0.08f;
        Entity* e = scene_->createEntity("show_disco_floor");
        e->addComponent<MeshComponent>("show_disco_floor")->materialHandle = materials->add(floor);
        e->transform().position = layout.plaza + Vec3{0.0f, 0.1f, 0.0f};
        for (int gz = 0; gz < kDiscoSide; ++gz) {
            for (int gx = 0; gx < kDiscoSide; ++gx) {
                const Vec3 p = layout.plaza + Vec3{(gx - (kDiscoSide - 1) * 0.5f) * kDiscoSpacing, 0.6f,
                                                   (gz - (kDiscoSide - 1) * 0.5f) * kDiscoSpacing};
                Orb o = makeOrb(p, hueColor(0.0f), kDiscoRange, 0.5f, palette_[0], false);
                o.phase = static_cast<float>(gx + gz);
                disco_.push_back(o);
            }
        }
    }

    // 6. Świetliki: rozsiane między galerią, samochodem i parkietem (powtarzalnie - noise::random01).
    const Vec3 lo{std::min(layout.plaza.x, layout.galleryOrigin.x) - 15.0f, 0.0f,
                  layout.galleryOrigin.z - layout.galleryRows * layout.galleryRowSpacing};
    const Vec3 hi{std::max(layout.car.x, layout.galleryOrigin.x) + 15.0f, 0.0f, layout.galleryOrigin.z + 15.0f};
    for (int i = 0; i < kFireflies; ++i) {
        const Vec3 p{lo.x + (hi.x - lo.x) * static_cast<float>(noise::random01(i, 1, 0, 15)), 1.5f,
                     lo.z + (hi.z - lo.z) * static_cast<float>(noise::random01(i, 2, 0, 15))};
        Orb o = makeOrb(p, {0.75f, 1.0f, 0.3f}, kFireflyRange, 0.3f, firefly_, false);
        o.phase = static_cast<float>(i) * 1.7f;
        fireflies_.push_back(o);
    }
}

// Ruch i barwy w chwili `time`. Wszystko liczone wprost z czasu (bez stanu) - pauza po prostu zatrzymuje czas.
void LightShow::update(float time, bool night) {
    static const ValueNoise noise{2024u};
    const float k = night ? 1.0f : kDayFactor;

    for (Orb& o : lamps_) {
        o.lc->intensity = night ? kLampIntensity : 0.0f;
        o.orb->setActive(night);
    }

    // Karuzela: okrąg wokół środka galerii, kule unoszą się i opadają (sinus z przesunięciem fazy).
    const Vec3 center = layout_.galleryOrigin + Vec3{0.0f, 0.0f, -layout_.galleryRows * layout_.galleryRowSpacing * 0.5f};
    for (Orb& o : orbiters_) {
        const float a = o.phase + time * kOrbitSpeed;
        const Vec3 p = center + Vec3{std::sin(a) * kOrbitRadius * 0.75f, 4.0f + 1.5f * std::sin(time * 0.9f + o.phase * 2.0f),
                                     std::cos(a) * kOrbitRadius * 1.25f};
        o.light->transform().position = p;
        o.orb->transform().position = p;
        o.lc->intensity = kOrbiterIntensity * k;
    }

    // Pierścień: barwa = położenie na okręgu + czas (tęcza obraca się wokół auta).
    for (Orb& o : carRing_) {
        const float hue = o.phase + time * kHueSpeed;
        o.lc->color = hueColor(hue);
        o.lc->intensity = kCarRingIntensity * k;
        setOrbMaterial(o, paletteAt(hue));
    }

    // Reflektory: celują w samochód, a punkt celu krąży po elipsie wokół niego (omiatanie sceny).
    for (Spot& s : spots_) {
        const float a = time * 0.6f + s.phase;
        const Vec3 target = layout_.car + Vec3{std::sin(a) * 6.0f, 0.0f, std::cos(a * 0.7f) * 4.0f};
        s.lc->direction = normalize(target - s.pos);
        s.lc->intensity = kSpotIntensity * k;
    }

    // Parkiet: fala barwy po przekątnej i pulsowanie jasności rozchodzące się od środka.
    for (size_t i = 0; i < disco_.size(); ++i) {
        Orb& o = disco_[i];
        const float hue = o.phase * 0.06f - time * 0.25f;
        const float r = length(Vec3{o.base.x - layout_.plaza.x, 0.0f, o.base.z - layout_.plaza.z});
        const float pulse = 0.5f + 0.5f * std::sin(time * 3.0f - r * 0.6f);
        o.lc->color = hueColor(hue);
        o.lc->intensity = kDiscoIntensity * pulse * k;
        setOrbMaterial(o, paletteAt(hue));
    }

    // Świetliki: błądzą (szum wartości w czasie) i migają - krótki błysk co kilka sekund.
    for (Orb& o : fireflies_) {
        const Vec3 p = o.base + Vec3{6.0f * noise.value(time * 0.15f, o.phase), 1.2f * noise.value(time * 0.3f, o.phase + 50.0f),
                                     6.0f * noise.value(time * 0.15f, o.phase + 100.0f)};
        const float blink = std::pow(0.5f + 0.5f * std::sin(time * 1.3f + o.phase * 3.0f), 6.0f);
        o.light->transform().position = p;
        o.orb->transform().position = p;
        o.lc->intensity = kFireflyIntensity * blink * (night ? 1.0f : 0.0f);
        o.orb->setActive(night && blink > 0.15f);
    }
}
