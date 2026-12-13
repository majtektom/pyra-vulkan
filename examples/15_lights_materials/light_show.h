#pragma once

/**
 * light_show - pokaz świateł w przykładzie 15_lights_materials (ok. 120 świateł naraz).
 *
 * Renderer liczy światła w klastrach (renderer_lights.cpp): piksel bierze tylko te, które do niego sięgają,
 * więc setki małych świateł kosztują niewiele. Grupy:
 *  - lampy na słupach między rzędami galerii (ciepłe, z cieniem) - jak materiały wyglądają w słabym świetle,
 *  - "karuzela": kolorowe kule krążące nad galerią (światło porusza się - cienie i odblaski wędrują),
 *  - pierścień wokół samochodu: światła zmieniające barwę (koło barw przesuwane w czasie),
 *  - reflektory na masztach omiatające samochód (światło stożkowe z cieniem, pierwszeństwo do map cieni),
 *  - "parkiet": siatka 8 x 8 świateł nad jasną lakierowaną posadzką, barwa i jasność płyną falą,
 *  - świetliki: małe migające światła błądzące nad sceną (ruch z szumu).
 * Świecące kulki zmieniają kolor przez podmianę materiału z palety 24 barw - materiał w silniku jest
 * niezmienny (MaterialManager::add), a encja może w każdej klatce wskazać inny.
 */
#include <vector>

#include "core/math.h"
#include "core/asset_registry.h"

namespace engine3d {
class Engine;
class Entity;
class Scene;
struct LightComponent;
}

// Gdzie stoją części sceny (main.cpp): środek galerii, samochód (obraca się w miejscu), plac z parkietem.
struct LightShowLayout {
    engine3d::Vec3 galleryOrigin;   // początek galerii (pierwszy rząd), rzędy idą w stronę -Z
    float galleryRowSpacing = 7.5f;
    int galleryRows = 9;
    float galleryHalfWidth = 21.0f;
    engine3d::Vec3 car;             // środek samochodu (na ziemi)
    engine3d::Vec3 plaza;           // środek parkietu
};

class LightShow {
public:
    // Tworzy światła, kulki, słupy, maszty i posadzkę parkietu.
    void build(engine3d::Engine& engine, engine3d::Scene* scene, const LightShowLayout& layout);
    // Co klatkę: ruch, barwy i jasność. time - czas pokazu w sekundach (pauza go zatrzymuje), night - w dzień
    // lampy są zgaszone, a reszta świeci słabiej (słońce i tak ją zagłusza).
    void update(float time, bool night);
    [[nodiscard]] size_t lightCount() const { return lights_; }

private:
    // Światło punktowe ze świecącą kulką (kulka bez cienia - siedzi w środku światła i zasłoniłaby je).
    struct Orb {
        engine3d::Entity* light = nullptr;
        engine3d::LightComponent* lc = nullptr;
        engine3d::Entity* orb = nullptr;
        engine3d::Vec3 base;   // pozycja wyjściowa (ruch liczony od niej)
        float phase = 0.0f;    // przesunięcie w czasie / na kole barw
    };
    struct Spot {
        engine3d::LightComponent* lc = nullptr;
        engine3d::Vec3 pos;
        float phase = 0.0f;
    };

    Orb makeOrb(const engine3d::Vec3& pos, const engine3d::Vec3& color, float range, float orbRadiusScale,
                engine3d::MaterialHandle material, bool shadows);
    // Materiał palety najbliższy barwie hue (0..1, koło barw).
    [[nodiscard]] engine3d::MaterialHandle paletteAt(float hue) const;
    void setOrbMaterial(Orb& orb, engine3d::MaterialHandle material);

    engine3d::Engine* engine_ = nullptr;
    engine3d::Scene* scene_ = nullptr;
    LightShowLayout layout_;
    std::vector<engine3d::MaterialHandle> palette_;
    engine3d::MaterialHandle warmBulb_{}, firefly_{};
    std::vector<Orb> lamps_, orbiters_, carRing_, disco_, fireflies_;
    std::vector<Spot> spots_;
    size_t lights_ = 0;
    int counter_ = 0;
};
