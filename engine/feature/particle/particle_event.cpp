#include "feature/particle/particle_event.h"

#include "core/random.h"
#include "feature/particle/particle.h"

namespace engine3d::particles {

namespace {

// Liczba losowa z zakresu.
float pick(const ValueRange& range) { return randomFloat(range.min, range.max); }

// Parametr będący jedną liczbą: przy d > 0 ustawia krok na sekundę (cel - obecna) / d na czas d, inaczej od razu cel.
// Cząsteczka dodaje krok co klatkę (ParticleEmitter::stepParticle).
void startChange(float& value, float& step, float& time, float target, float d) {
    if (d <= 0.0f) {
        value = target;
        time = 0.0f;   // skok przerywa trwającą jeszcze płynną zmianę
        return;
    }
    step = (target - value) / d;
    time = d;
}

// To samo dla wektora (położenie, prędkość).
void startChange(Vec3& value, Vec3& step, float& time, const Vec3& target, float d) {
    if (d <= 0.0f) {
        value = target;
        time = 0.0f;   // skok przerywa trwającą jeszcze płynną zmianę
        return;
    }
    step = (target - value) / d;
    time = d;
}

} // namespace

// Zdarzenie zaczyna się w cząsteczce: losujemy wartość docelową i czas dojścia do niej. Przejście krótsze niż 1 ms
// traktujemy jak skok - dzielenie przez prawie zero dałoby ogromny krok.
void ParticleEvent::apply(Particle& p) const {
    const float picked = pick(duration);
    const float d = picked > 0.001f ? picked : 0.0f;
    switch (type) {
    case EventType::Size: startChange(p.size, p.size_step, p.size_time, pick(target[0]), d); break;
    case EventType::Mass: startChange(p.mass, p.mass_step, p.mass_time, pick(target[0]), d); break;
    case EventType::LifeTime: p.lifeTime = pick(target[0]); break;   // czas życia nie ma stanów pośrednich - zawsze skok
    case EventType::Position:
        startChange(p.pos, p.pos_step, p.pos_time, {pick(target[0]), pick(target[1]), pick(target[2])}, d);
        break;
    case EventType::Velocity:
        startChange(p.velocity, p.velocity_step, p.velocity_time, {pick(target[0]), pick(target[1]), pick(target[2])}, d);
        break;
    case EventType::Color:
        // Wszystkie kanały dzielą jeden licznik czasu.
        for (int c = 0; c < 4; ++c) startChange(p.color[c], p.color_step[c], p.color_time, pick(target[c]), d);
        break;
    }
}

} // namespace engine3d::particles
