#include "feature/particle/particle_event.h"
#include "feature/particle/particle.h"
#include "core/random.h"
#include <cmath>

namespace engine3d::particles {

// Zdarzenie zaczyna się w cząsteczce: zamiast skoku wartości liczymy krok na sekundę (cel - obecna) / czas trwania,
// a cząsteczka dodaje go co klatkę przez ten czas (płynne przejście rozmiaru, koloru, prędkości...). Czas bliski 0 - od razu wartość docelowa.
void ParticleEvent::RunEvent(Particle* p) {
    float d = randomFloat(min_duration, max_duration);
    if (d > 0.001f) {
        switch (type) {
        case EVENT_SIZE:
            p->size_step = (randomFloat(min_1, max_1) - p->size) / d;
            p->size_time = d;
            break;
        case EVENT_MASS:
            p->mass_step = (randomFloat(min_1, max_1) - p->mass) / d;
            p->mass_time = d;
            break;
        case EVENT_COLOR: {
            std::array<float, 4> target;
            target[0] = randomFloat(min_1, max_1);
            target[1] = randomFloat(min_2, max_2);
            target[2] = randomFloat(min_3, max_3);
            target[3] = randomFloat(min_4, max_4);
            p->color_step[0] = (target[0] - p->color[0]) / d;
            p->color_step[1] = (target[1] - p->color[1]) / d;
            p->color_step[2] = (target[2] - p->color[2]) / d;
            p->color_step[3] = (target[3] - p->color[3]) / d;
            p->color_time = d;
            break;
        }
        case EVENT_POSITION: {
            Vec3 target;
            target.x = randomFloat(min_1, max_1);
            target.y = randomFloat(min_2, max_2);
            target.z = randomFloat(min_3, max_3);
            p->pos_step.x = (target.x - p->pos.x) / d;
            p->pos_step.y = (target.y - p->pos.y) / d;
            p->pos_step.z = (target.z - p->pos.z) / d;
            p->pos_time = d;
            break;
        }
        case EVENT_VELOCITY: {
            Vec3 target;
            target.x = randomFloat(min_1, max_1);
            target.y = randomFloat(min_2, max_2);
            target.z = randomFloat(min_3, max_3);
            p->velocity_step.x = (target.x - p->velocity.x) / d;
            p->velocity_step.y = (target.y - p->velocity.y) / d;
            p->velocity_step.z = (target.z - p->velocity.z) / d;
            p->velocity_time = d;
            break;
        }
        default: break;
        }
    } else {
        switch (type) {
        case EVENT_SIZE:   p->size = randomFloat(min_1, max_1); break;
        case EVENT_MASS:   p->mass = randomFloat(min_1, max_1); break;
        case EVENT_LIFETIME: p->lifeTime = randomFloat(min_1, max_1); break;
        case EVENT_COLOR:
            p->color[0] = randomFloat(min_1, max_1);
            p->color[1] = randomFloat(min_2, max_2);
            p->color[2] = randomFloat(min_3, max_3);
            p->color[3] = randomFloat(min_4, max_4);
            break;
        case EVENT_POSITION:
            p->pos.x = randomFloat(min_1, max_1);
            p->pos.y = randomFloat(min_2, max_2);
            p->pos.z = randomFloat(min_3, max_3);
            break;
        case EVENT_VELOCITY:
            p->velocity.x = randomFloat(min_1, max_1);
            p->velocity.y = randomFloat(min_2, max_2);
            p->velocity.z = randomFloat(min_3, max_3);
            break;
        default: break;
        }
    }
}

} // namespace engine3d::particles
