#pragma once

#include <array>

#include "feature/particle/types.h"

namespace engine3d::particles {

struct Particle;

/**
 * @brief Zmiana parametru cząsteczki w podanej chwili jej życia (linie "at" i "fade" w pliku .particle).
 *
 * Wartość docelowa jest losowana osobno dla każdej cząsteczki z zakresu target[i] - liczba (rozmiar, masa, czas życia)
 * używa jednego zakresu, wektor trzech, kolor czterech.
 */
struct ParticleEvent {
    float time = 0.0f;                       // chwila życia cząsteczki [s]
    EventType type = EventType::Size;
    ValueRange duration;                     // czas płynnego przejścia; 0 - od razu wartość docelowa
    std::array<ValueRange, 4> target{};

    void apply(Particle& particle) const;
};

} // namespace engine3d::particles
