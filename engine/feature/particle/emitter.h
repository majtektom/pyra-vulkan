#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>
#include "core/asset_registry.h"
#include "core/math.h"
#include "core/types.h"
#include "feature/particle/types.h"
#include "feature/particle/particle.h"
#include "feature/particle/recycling_array.h"

namespace engine3d {
class JobSystem;
}

namespace engine3d::particles {

class ParticleSystem;

// --- Ustawienia emitera jako jedna struktura (czytelna konfiguracja z kodu) ---
// Każdy parametr losowany jest z zakresu min..max osobno dla każdej cząsteczki.
struct ValueRange {
    float min = 0.0f;
    float max = 0.0f;
};
struct Vec3Range {
    Vec3 min{};
    Vec3 max{};
};
using ParticleColor = std::array<float, 4>;   // RGBA 0..1 (alfa ~ siła świecenia przy mieszaniu addytywnym)
struct ColorRange {
    ParticleColor min{1, 1, 1, 1};
    ParticleColor max{1, 1, 1, 1};
};

/**
 * Opis emitera. Pola wypełnia się po nazwach (C++20, w kolejności deklaracji; pominięte = domyślne):
 *
 *   particles.addEmitter({
 *       .name = "ognisko",
 *       .maxParticles = 160,
 *       .emitRate = 55,                                   // 0 = tylko burst()
 *       .lifeTime = {0.5f, 1.0f},
 *       .size = {1.6f, 2.6f},
 *       .endSize = ValueRange{0.3f, 0.5f},                // płomień maleje
 *       .color = {{1, 0.5f, 0.1f, 0.9f}, {1, 0.75f, 0.3f, 1}},
 *       .endColor = ColorRange{{0.5f, 0.1f, 0, 0}, {0.5f, 0.1f, 0, 0}},   // i gaśnie
 *       .spawnArea = {{-1, 0, -1}, {1, 1, 1}},
 *       .velocity = {{-1, 4, -1}, {1, 8, 1}},
 *   });
 */
struct EmitterSettings {
    std::string name;
    int maxParticles = 100;                 // ile cząsteczek może żyć naraz (rozmiar bufora)
    int emitRate = 0;                       // nowych cząsteczek na sekundę (emisja ciągła); 0 = tylko burst()
    ValueRange lifeTime{1.0f, 1.0f};        // czas życia [s]
    ValueRange size{1.0f, 1.0f};            // rozmiar na starcie (w jednostkach świata)
    std::optional<ValueRange> endSize;      // rozmiar na końcu życia (brak = stały)
    ColorRange color;                       // kolor na starcie
    std::optional<ColorRange> endColor;     // kolor na końcu życia (np. alfa 0 = gaśnie; brak = stały)
    Vec3Range spawnArea;                    // obszar narodzin względem źródła (origin albo punkt burst)
    Vec3Range velocity;                     // prędkość początkowa (pudełko)
    ValueRange radialSpeed;                 // + prędkość w losowym kierunku (kula) - wybuch, rozprysk
    Vec3 acceleration{};                    // przyspieszenie (np. grawitacja iskier), x masa
    Vec3 origin{};                          // źródło emisji ciągłej w świecie
    ValueRange mass{1.0f, 1.0f};            // mnożnik przyspieszenia i dryfu
    Vec3 drift{};                           // stały dryf położenia (dawne "gravity" z plików .particle)
    // Mieszanie z tłem: true - addytywne (jasność się dodaje: ogień, iskry, świecące efekty),
    // false - przezroczyste (kolor zastępuje tło wg alfy: dym i pył mogą być ciemniejsze od tła).
    bool additive = true;
};

class ParticleEmitter {
public:
    using EventList = std::vector<ParticleEvent*>;
    using EventIter = EventList::iterator;

    ParticleEmitter();
    ~ParticleEmitter();

    bool createParticles();
    // Wszystkie ustawienia naraz (EmitterSettings) i utworzenie bufora cząsteczek.
    void configure(const EmitterSettings& settings);
    bool destroy();
    void update(float time);
    void updateParallel(float time, JobSystem* jobs);   // jobs == nullptr: jednowątkowo
    void fillInstanceData(std::vector<ParticleInstanceData>& out);
    void fillInstanceDataParallel(std::vector<ParticleInstanceData>& out, JobSystem* jobs);
    void sortEvents();
    void addEvent(ParticleEvent* e) { events_.push_back(e); }

    void setName(const std::string& n) { name_ = n; }
    void setTextureHandle(TextureHandle handle) { textureHandle_ = handle; }
    void setNumParticles(int n) { numParticles_ = n; }
    void setEmitRate(int r) { emitRate_ = r; }
    void setGravity(const Vec3& g) { gravity_ = g; }
    void setPosition(const Vec3& min, const Vec3& max) { minPos_ = min; maxPos_ = max; }
    void setVelocity(const Vec3& min, const Vec3& max) { minVel_ = min; maxVel_ = max; }
    void setLifeTime(float min, float max) { minLife_ = min; maxLife_ = max; }
    void setSize(float min, float max) { minSize_ = min; maxSize_ = max; }
    void setMass(float min, float max) { minMass_ = min; maxMass_ = max; }
    void setColor(const std::array<float, 4>& min, const std::array<float, 4>& max) { minColor_ = min; maxColor_ = max; }
    void setAdditive(bool additive) { additive_ = additive; }   // przed ParticleSystem::initialize
    [[nodiscard]] bool additive() const { return additive_; }

    // --- Efekty z kodu (bez pliku .particle) ---
    // Punkt odniesienia: setPosition (obszar narodzin) jest względem niego - np. ognisko w świecie.
    void setOrigin(const Vec3& origin) { origin_ = origin; }
    [[nodiscard]] const Vec3& origin() const { return origin_; }
    // Prawdziwe przyspieszenie (zmienia prędkość, x masa) - iskry lecą łukiem. setGravity to stały dryf położenia.
    void setAcceleration(const Vec3& a) { acceleration_ = a; }
    // Prędkość w losowym kierunku (kula) o długości min..max - dodawana do setVelocity. Wybuch, rozprysk.
    void setRadialSpeed(float min, float max) { minRadial_ = min; maxRadial_ = max; }
    // Kolor i rozmiar na końcu życia: cząsteczka płynnie do nich dochodzi (np. płomień gaśnie, dym rośnie).
    void setEndColor(const std::array<float, 4>& min, const std::array<float, 4>& max) {
        minEndColor_ = min;
        maxEndColor_ = max;
        hasEndColor_ = true;
    }
    // Rozmiar cząsteczki pod koniec życia (losowany z min..max) - rośnie/maleje płynnie od rozmiaru początkowego.
    void setEndSize(float min, float max) {
        minEndSize_ = min;
        maxEndSize_ = max;
        hasEndSize_ = true;
    }
    // Jednorazowy wyrzut count cząsteczek wokół center (obszar setPosition względem center). Zwraca ile się
    // zmieściło (limit setNumParticles). Emiter tylko z wyrzutami: setEmitRate(0).
    int burst(int count, const Vec3& center);
    [[nodiscard]] int aliveCount() const;
    void clear();   // usuwa wszystkie żywe cząsteczki

    const std::string& name() const { return name_; }
    int numParticles() const { return numParticles_; }
    const std::string& texturePath() const { return texturePath_; }
    TextureHandle textureHandle() const { return textureHandle_; }

private:
    friend class ParticleSystem;

    EventList events_;
    EventIter beginEvents_, endEvents_;
    std::string name_;
    std::string texturePath_;
    TextureHandle textureHandle_{};
    int numParticles_ = 1;
    float newPartsExcess_ = 0;
    Vec3 gravity_{0, 0, 0};
    int emitRate_ = 1;
    float minLife_ = 3, maxLife_ = 3;
    float minSize_ = 1, maxSize_ = 1;
    Vec3 minPos_{0, 0, 0}, maxPos_{0, 0, 0};
    Vec3 minVel_{0, 0, 0}, maxVel_{0, 0, 0};
    std::array<float, 4> minColor_{1, 1, 1, 1}, maxColor_{1, 1, 1, 1};
    float minMass_ = 1, maxMass_ = 1;
    RecyclingArray<Particle>* particles_ = nullptr;
    int lastActiveCount_ = -1;
    std::vector<int> activeIdx_;   // indeksy żywych cząsteczek (fillInstanceDataParallel)
    void stepParticle(Particle* par, float time, const Vec3& grav) const;
    void stepRange(size_t begin, size_t end, float time);
    void removeExpired();
    void spawn(float time);
    bool initParticle(const Vec3& center);
    Vec3 origin_{0, 0, 0};
    Vec3 acceleration_{0, 0, 0};
    float minRadial_ = 0, maxRadial_ = 0;
    std::array<float, 4> minEndColor_{0, 0, 0, 0}, maxEndColor_{0, 0, 0, 0};
    float minEndSize_ = 1, maxEndSize_ = 1;
    bool hasEndColor_ = false, hasEndSize_ = false;
    bool additive_ = true;
};

} // namespace engine3d::particles
