#include "feature/particle/emitter.h"
#include "feature/particle/particle_event.h"
#include "feature/particle/particle.h"
#include "core/job_system.h"
#include "core/random.h"
#include <algorithm>
#include <cmath>

namespace engine3d::particles {

void ParticleEmitter::configure(const EmitterSettings& s) {
    name_ = s.name;
    numParticles_ = s.maxParticles;
    emitRate_ = s.emitRate;
    setLifeTime(s.lifeTime.min, s.lifeTime.max);
    setSize(s.size.min, s.size.max);
    hasEndSize_ = s.endSize.has_value();
    if (s.endSize) setEndSize(s.endSize->min, s.endSize->max);
    setColor(s.color.min, s.color.max);
    hasEndColor_ = s.endColor.has_value();
    if (s.endColor) setEndColor(s.endColor->min, s.endColor->max);
    setPosition(s.spawnArea.min, s.spawnArea.max);
    setVelocity(s.velocity.min, s.velocity.max);
    setRadialSpeed(s.radialSpeed.min, s.radialSpeed.max);
    setAcceleration(s.acceleration);
    setOrigin(s.origin);
    setMass(s.mass.min, s.mass.max);
    setGravity(s.drift);
    additive_ = s.additive;
    createParticles();
}

// Tablica cząsteczek o stałym rozmiarze (RecyclingArray - martwe miejsca używane ponownie, bez alokacji w trakcie gry).
void ParticleEmitter::createParticles() {
    newPartsExcess_ = 0;
    particles_ = RecyclingArray<Particle>(static_cast<size_t>(std::max(0, numParticles_)));
}

// Zdarzenia leżą posortowane wg czasu - cząsteczka przechodzi je po kolei. Równe czasy zostają w kolejności dodania.
void ParticleEmitter::addEvent(const ParticleEvent& event) {
    const auto place = std::upper_bound(events_.begin(), events_.end(), event,
                                        [](const ParticleEvent& a, const ParticleEvent& b) { return a.time < b.time; });
    events_.insert(place, event);
}

namespace {

// Płynna zmiana parametru (krok na sekundę), dopóki trwa jej czas. Ostatni krok jest skrócony do tego, co zostało -
// wartość dochodzi dokładnie do celu, a nie trochę dalej.
template <class T> void advanceChange(T& value, const T& step, float& remaining, float dt) {
    if (remaining <= 0.0f) return;
    value = value + step * std::min(dt, remaining);
    remaining -= dt;
}

} // namespace

// Krok jednej cząsteczki (żywej, jeszcze nie za starej): ruch, grawitacja, płynne zmiany parametrów i zdarzenia.
// Wspólny dla wersji jednowątkowej i równoległej - każda cząsteczka zmienia tylko siebie.
void ParticleEmitter::stepParticle(Particle& p, float time) const {
    p.pos = p.pos + p.velocity * time;
    p.velocity = p.velocity + acceleration_ * (p.mass * time);
    p.pos = p.pos + gravity_ * (p.mass * time);

    advanceChange(p.mass, p.mass_step, p.mass_time, time);
    advanceChange(p.pos, p.pos_step, p.pos_time, time);
    advanceChange(p.size, p.size_step, p.size_time, time);
    advanceChange(p.velocity, p.velocity_step, p.velocity_time, time);
    if (p.color_time > 0.0f) {
        const float dt = std::min(time, p.color_time);
        for (int c = 0; c < 4; ++c) p.color[c] += p.color_step[c] * dt;
        p.color_time -= time;
    }

    // Każde zdarzenie zachodzi raz: nextEvent wskazuje pierwsze, które jeszcze nie zaszło.
    while (p.nextEvent < events_.size() && p.age > events_[p.nextEvent].time) events_[p.nextEvent++].apply(p);
}

// Krok cząsteczek o indeksach [begin, end). Za stare zostają oznaczone wiekiem (usuwa je removeExpired).
void ParticleEmitter::stepRange(size_t begin, size_t end, float time) {
    for (size_t i = begin; i < end; ++i) {
        if (!particles_.isAlive(i)) continue;
        Particle& p = particles_[i];
        p.age += time;
        if (p.age < p.lifeTime) stepParticle(p, time);
    }
}

// Usunięcie cząsteczek, które przeżyły swój czas (zmienia wspólną listę - zawsze na jednym wątku).
void ParticleEmitter::removeExpired() {
    for (size_t i = 0; i < particles_.capacity(); ++i) {
        if (particles_.isAlive(i) && particles_[i].age >= particles_[i].lifeTime) particles_.remove(i);
    }
}

// Jedna nowa cząsteczka wokół center: losowe parametry z zakresów emitera, a gdy podano stan końcowy
// (setEndColor / setEndSize) - krok zmiany na sekundę, tak by dojść do niego dokładnie na końcu życia.
bool ParticleEmitter::initParticle(const Vec3& center) {
    Particle* par = particles_.create();   // reszta pól ma wartości domyślne (brak trwających zmian)
    if (!par) return false;

    par->lifeTime = randomFloat(minLife_, maxLife_);

    par->pos.x = center.x + randomFloat(minPos_.x, maxPos_.x);
    par->pos.y = center.y + randomFloat(minPos_.y, maxPos_.y);
    par->pos.z = center.z + randomFloat(minPos_.z, maxPos_.z);

    par->velocity.x = randomFloat(minVel_.x, maxVel_.x);
    par->velocity.y = randomFloat(minVel_.y, maxVel_.y);
    par->velocity.z = randomFloat(minVel_.z, maxVel_.z);
    if (maxRadial_ > 0.0f) {
        // Kierunek równomiernie na kuli: z = cos(theta) losowe w [-1, 1], kąt wokół osi losowy.
        const float z = randomFloat(-1.0f, 1.0f);
        const float a = randomFloat(0.0f, 6.2831853f);
        const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
        const float speed = randomFloat(minRadial_, maxRadial_);
        par->velocity.x += r * std::cos(a) * speed;
        par->velocity.y += z * speed;
        par->velocity.z += r * std::sin(a) * speed;
    }

    par->mass = randomFloat(minMass_, maxMass_);

    par->size = randomFloat(minSize_, maxSize_);
    if (hasEndSize_ && par->lifeTime > 0.0f) {
        par->size_step = (randomFloat(minEndSize_, maxEndSize_) - par->size) / par->lifeTime;
        par->size_time = par->lifeTime;
    }

    for (int c = 0; c < 4; ++c) par->color[c] = randomFloat(minColor_[c], maxColor_[c]);
    if (hasEndColor_ && par->lifeTime > 0.0f) {
        for (int c = 0; c < 4; ++c) par->color_step[c] = (randomFloat(minEndColor_[c], maxEndColor_[c]) - par->color[c]) / par->lifeTime;
        par->color_time = par->lifeTime;
    }
    return true;
}

// Nowe cząsteczki wg tempa emisji (ułamki przechodzą na następne klatki).
void ParticleEmitter::spawn(float time) {
    int newparticles = static_cast<int>(emitRate_ * time);
    newPartsExcess_ += (emitRate_ * time) - newparticles;
    if (newPartsExcess_ > 1.0f) {
        newparticles += static_cast<int>(newPartsExcess_);
        newPartsExcess_ -= static_cast<int>(newPartsExcess_);
    }
    for (int j = 0; j < newparticles; ++j) {
        if (!initParticle(origin_)) break;
    }
}

int ParticleEmitter::burst(int count, const Vec3& center) {
    int made = 0;
    while (made < count && initParticle(center)) ++made;
    return made;
}

void ParticleEmitter::clear() {
    for (size_t i = 0; i < particles_.capacity(); ++i) particles_.remove(i);
    newPartsExcess_ = 0;
}

int ParticleEmitter::aliveCount() const { return static_cast<int>(particles_.aliveCount()); }

// Krok emitera na jednym wątku: ruch cząsteczek, usunięcie martwych, nowe wg tempa emisji.
void ParticleEmitter::update(float time) {
    stepRange(0, particles_.capacity(), time);
    removeExpired();
    spawn(time);
}

// Ruch cząsteczek na wątkach puli silnika (JobSystem). Każdy kawałek tablicy zmienia tylko swoje cząsteczki, więc
// wątki sobie nie przeszkadzają; usuwanie martwych i tworzenie nowych (zmiana wspólnej listy) - na wątku wołającym.
void ParticleEmitter::updateParallel(float time, JobSystem* jobs) {
    const size_t totalElements = particles_.capacity();
    if (!jobs || jobs->threadCount() < 2 || totalElements < 512) {
        update(time);
        return;
    }
    const size_t chunkSize = std::max<size_t>(256, (totalElements + jobs->threadCount() - 1) / jobs->threadCount());
    jobs->parallelFor(totalElements, [this, time](size_t b, size_t e) { stepRange(b, e, time); }, chunkSize);
    removeExpired();
    spawn(time);
}

// Dane jednej instancji (billboard cząsteczki) dla GPU.
static ParticleInstanceData instanceOf(const Particle& p) {
    return {p.pos.x, p.pos.y, p.pos.z, p.size, p.color[0], p.color[1], p.color[2], p.color[3]};
}

// Dane instancji (pozycja, rozmiar, kolor) żywych cząsteczek do bufora rysowania.
void ParticleEmitter::fillInstanceData(std::vector<ParticleInstanceData>& out) {
    out.clear();
    out.reserve(particles_.aliveCount());
    for (size_t i = 0; i < particles_.capacity(); ++i) {
        if (particles_.isAlive(i)) out.push_back(instanceOf(particles_[i]));
    }
}

// To samo na wątkach (od 1000 cząsteczek): najpierw (jeden wątek) lista indeksów żywych cząsteczek - pozycja na
// liście to miejsce w wyniku; potem wątki przeliczają kawałki tej listy i każdy pisze tylko do swoich miejsc.
void ParticleEmitter::fillInstanceDataParallel(std::vector<ParticleInstanceData>& out, JobSystem* jobs) {
    out.clear();
    const size_t alive = particles_.aliveCount();
    if (alive == 0) return;
    if (!jobs || jobs->threadCount() < 2 || alive < 1000) {
        fillInstanceData(out);
        return;
    }
    activeIdx_.clear();   // pamięć wektora zostaje między klatkami
    for (size_t i = 0; i < particles_.capacity(); ++i) {
        if (particles_.isAlive(i)) activeIdx_.push_back(i);
    }
    out.resize(alive);
    const size_t chunkSize = std::max<size_t>(512, (alive + jobs->threadCount() - 1) / jobs->threadCount());
    jobs->parallelFor(alive, [this, &out](size_t b, size_t e) {
        for (size_t j = b; j < e; ++j) out[j] = instanceOf(particles_[activeIdx_[j]]);
    }, chunkSize);
}

} // namespace engine3d::particles
