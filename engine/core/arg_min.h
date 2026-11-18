#pragma once

#include <limits>

namespace engine3d {

/**
 * @brief Wybór najlepszego kandydata - tego z NAJNIŻSZĄ oceną (np. odległością).
 *
 * Zastępuje powtarzany w grach wzorzec:
 *
 *   int best = -1; float bestD = 1e9f;
 *   for (...) { float d = ...; if (d < bestD) { bestD = d; best = i; } }
 *
 * czytelniejszym:
 *
 *   ArgMin<int> nearest;
 *   for (...) nearest.offer(i, distanceXZ(p, q));
 *   if (nearest.found()) use(nearest.value);
 *
 * Remis: wygrywa kandydat zgłoszony wcześniej (porównanie ostre, jak w pętli powyżej).
 * T może być indeksem (int), pozycją (Vec3) albo dowolnym kopiowalnym typem.
 */
template <class T = int> struct ArgMin {
    T value{};
    float score = std::numeric_limits<float>::max();
    bool any = false;

    ArgMin() = default;
    // Wartość zwracana, gdy nie zgłoszono żadnego kandydata (np. -1 dla indeksu).
    explicit ArgMin(T fallback) : value(fallback) {}

    // Zgłasza kandydata; zostaje zapamiętany, jeśli ma niższą ocenę od dotychczasowego najlepszego.
    void offer(const T& candidate, float candidateScore) {
        if (candidateScore < score) {
            score = candidateScore;
            value = candidate;
            any = true;
        }
    }
    [[nodiscard]] bool found() const { return any; }
};

} // namespace engine3d
