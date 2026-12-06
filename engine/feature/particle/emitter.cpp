#include "feature/particle/emitter.h"
#include "feature/particle/particle_event.h"
#include "feature/particle/particle.h"
#include "core/job_system.h"
#include "core/container_utils.h"
#include "core/random.h"
#include <algorithm>
#include <cmath>

namespace engine3d::particles {

struct EventCompare {
    bool operator()(const ParticleEvent* lhs, const ParticleEvent* rhs) const {
        return lhs->GetTime() < rhs->GetTime();
    }
};

// Emiter z ustawieniami domyślnymi (1 cząsteczka, 1 na sekundę, życie 3 s) - właściwe wartości z pliku albo EmitterSettings.
ParticleEmitter::ParticleEmitter() {
    numParticles_ = 1;
    emitRate_ = 1;
    minLife_ = maxLife_ = 3.0f;
    maxMass_ = minMass_ = 1.0f;
    minSize_ = maxSize_ = 1.0f;
    particles_ = nullptr;
}

ParticleEmitter::~ParticleEmitter() { destroy(); }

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
bool ParticleEmitter::createParticles() {
    newPartsExcess_ = 0;
    delete particles_;   // ponowne wywołanie (np. po zmianie limitu) nie gubi starej tablicy
    particles_ = new RecyclingArray<Particle>(numParticles_);
    sortEvents();
    return true;
}

// Zwalnia cząsteczki i zdarzenia emitera.
bool ParticleEmitter::destroy() {
    delete particles_;
    particles_ = nullptr;
    deleteAllPointers(events_);
    return true;
}

// Zdarzenia (zmiany koloru/rozmiaru w czasie życia) posortowane wg czasu - cząsteczka przechodzi je po kolei.
void ParticleEmitter::sortEvents() {
    std::sort(events_.begin(), events_.end(), EventCompare{});
    beginEvents_ = events_.begin();
    endEvents_ = events_.end();
}

// Krok jednej cząsteczki (żywej, jeszcze nie za starej): ruch, grawitacja, płynne zmiany parametrów i zdarzenia.
// Wspólny dla wersji jednowątkowej i równoległej - każda cząsteczka zmienia tylko siebie.
void ParticleEmitter::stepParticle(Particle* par, float time, const Vec3& grav) const {
    par->ageEvent += time;

    par->pos.x += par->velocity.x * time;
    par->pos.y += par->velocity.y * time;
    par->pos.z += par->velocity.z * time;
    par->velocity.x += acceleration_.x * par->mass * time;
    par->velocity.y += acceleration_.y * par->mass * time;
    par->velocity.z += acceleration_.z * par->mass * time;
    par->pos.x += grav.x * par->mass * time;
    par->pos.y += grav.y * par->mass * time;
    par->pos.z += grav.z * par->mass * time;

    if (par->color_time > 0.0f) {
        par->color_time -= time;
        par->color[0] += par->color_step[0] * time;
        par->color[1] += par->color_step[1] * time;
        par->color[2] += par->color_step[2] * time;
        par->color[3] += par->color_step[3] * time;
    }
    if (par->mass_time > 0.0f) {
        par->mass_time -= time;
        par->mass += par->mass_step * time;
    }
    if (par->pos_time > 0.0f) {
        par->pos_time -= time;
        par->pos.x += par->pos_step.x * time;
        par->pos.y += par->pos_step.y * time;
        par->pos.z += par->pos_step.z * time;
    }
    if (par->size_time > 0.0f) {
        par->size_time -= time;
        par->size += par->size_step * time;
    }
    if (par->velocity_time > 0.0f) {
        par->velocity_time -= time;
        par->velocity.x += par->velocity_step.x * time;
        par->velocity.y += par->velocity_step.y * time;
        par->velocity.z += par->velocity_step.z * time;
    }

    for (EventIter ilist = par->iter_event;
         ilist != endEvents_ && par->ageEvent > (*ilist)->GetTime(); ++ilist) {
        (*ilist)->RunEvent(par);
        par->iter_event = ilist;
    }
}

// Krok cząsteczek o indeksach [begin, end). Za stare zostają oznaczone wiekiem (usuwa je removeExpired).
void ParticleEmitter::stepRange(size_t begin, size_t end, float time) {
    for (size_t i = begin; i < end; ++i) {
        if (!particles_->IsAlive(static_cast<int>(i))) continue;
        Particle* par = &particles_->GetAt(static_cast<int>(i));
        par->age += time;
        if (par->age < par->lifeTime) stepParticle(par, time, gravity_);
    }
}

// Usunięcie cząsteczek, które przeżyły swój czas (zmienia wspólną listę - zawsze na jednym wątku).
void ParticleEmitter::removeExpired() {
    for (int i = 0; i < particles_->GetTotalElements(); ++i) {
        if (particles_->IsAlive(i) && particles_->GetAt(i).age >= particles_->GetAt(i).lifeTime) particles_->Delete(i);
    }
}

// Jedna nowa cząsteczka wokół center: losowe parametry z zakresów emitera, a gdy podano stan końcowy
// (setEndColor / setEndSize) - krok zmiany na sekundę, tak by dojść do niego dokładnie na końcu życia.
bool ParticleEmitter::initParticle(const Vec3& center) {
    Particle* par = particles_->New();
    if (!par) return false;

    par->age = par->ageEvent = 0.0f;
    par->iter_event = beginEvents_;
    par->lifeTime = randomFloat(minLife_, maxLife_);

    par->pos.x = center.x + randomFloat(minPos_.x, maxPos_.x);
    par->pos.y = center.y + randomFloat(minPos_.y, maxPos_.y);
    par->pos.z = center.z + randomFloat(minPos_.z, maxPos_.z);
    par->pos_step = {0, 0, 0};
    par->pos_time = 0.0f;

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
    par->velocity_step = {0, 0, 0};
    par->velocity_time = 0.0f;

    par->mass = randomFloat(minMass_, maxMass_);
    par->mass_step = 0.0f;
    par->mass_time = 0.0f;

    par->size = randomFloat(minSize_, maxSize_);
    par->size_step = 0.0f;
    par->size_time = 0.0f;
    if (hasEndSize_ && par->lifeTime > 0.0f) {
        par->size_step = (randomFloat(minEndSize_, maxEndSize_) - par->size) / par->lifeTime;
        par->size_time = par->lifeTime;
    }

    for (int c = 0; c < 4; ++c) par->color[c] = randomFloat(minColor_[c], maxColor_[c]);
    par->color_step = {0, 0, 0, 0};
    par->color_time = 0.0f;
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
    if (!particles_) return 0;
    int made = 0;
    while (made < count && initParticle(center)) ++made;
    return made;
}

void ParticleEmitter::clear() {
    if (!particles_) return;
    for (int i = 0; i < particles_->GetTotalElements(); ++i) {
        if (particles_->IsAlive(i)) particles_->Delete(i);
    }
    newPartsExcess_ = 0;
}

int ParticleEmitter::aliveCount() const { return particles_ ? particles_->GetNumUsedElements() : 0; }

// Krok emitera na jednym wątku: ruch cząsteczek, usunięcie martwych, nowe wg tempa emisji.
void ParticleEmitter::update(float time) {
    if (!particles_) return;
    stepRange(0, static_cast<size_t>(particles_->GetTotalElements()), time);
    removeExpired();
    spawn(time);
}

// Ruch cząsteczek na wątkach puli silnika (JobSystem). Każdy kawałek tablicy zmienia tylko swoje cząsteczki, więc
// wątki sobie nie przeszkadzają; usuwanie martwych i tworzenie nowych (zmiana wspólnej listy) - na wątku wołającym.
void ParticleEmitter::updateParallel(float time, JobSystem* jobs) {
    if (!particles_) return;
    const int totalElements = particles_->GetTotalElements();
    if (!jobs || jobs->threadCount() < 2 || totalElements < 512) {
        update(time);
        return;
    }
    const size_t chunkSize = std::max<size_t>(256, (static_cast<size_t>(totalElements) + jobs->threadCount() - 1) / jobs->threadCount());
    jobs->parallelFor(static_cast<size_t>(totalElements), [this, time](size_t b, size_t e) { stepRange(b, e, time); }, chunkSize);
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
    if (!particles_) return;
    out.reserve(static_cast<size_t>(particles_->GetNumUsedElements()));
    for (int i = 0; i < particles_->GetTotalElements(); ++i) {
        if (particles_->IsAlive(i)) out.push_back(instanceOf(particles_->GetAt(i)));
    }
}

// To samo na wątkach (od 1000 cząsteczek): najpierw (jeden wątek) lista indeksów żywych cząsteczek - pozycja na
// liście to miejsce w wyniku; potem wątki przeliczają kawałki tej listy i każdy pisze tylko do swoich miejsc.
void ParticleEmitter::fillInstanceDataParallel(std::vector<ParticleInstanceData>& out, JobSystem* jobs) {
    out.clear();
    if (!particles_) return;
    const int alive = particles_->GetNumUsedElements();
    if (alive == 0) return;
    if (!jobs || jobs->threadCount() < 2 || alive < 1000) {
        fillInstanceData(out);
        return;
    }
    activeIdx_.clear();   // pamięć wektora zostaje między klatkami
    for (int i = 0; i < particles_->GetTotalElements(); ++i) {
        if (particles_->IsAlive(i)) activeIdx_.push_back(i);
    }
    out.resize(static_cast<size_t>(alive));
    const size_t chunkSize = std::max<size_t>(512, (static_cast<size_t>(alive) + jobs->threadCount() - 1) / jobs->threadCount());
    jobs->parallelFor(static_cast<size_t>(alive), [this, &out](size_t b, size_t e) {
        for (size_t j = b; j < e; ++j) out[j] = instanceOf(particles_->GetAt(activeIdx_[j]));
    }, chunkSize);
}

} // namespace engine3d::particles
