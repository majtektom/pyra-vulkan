#pragma once

#include <cstdint>
#include <random>

namespace engine3d {

// Wspólny generator losowy (thread_local - każdy wątek ma własny stan, bez globalnego srand/rand).
inline std::mt19937& randomEngine() {
    static thread_local std::mt19937 engine{std::random_device{}()};
    return engine;
}

// Ziarno dla powtarzalnych testów/zrzutów (jak SETTLERS_SEED).
inline void seedRandom(std::uint32_t seed) { randomEngine().seed(seed); }

inline float randomFloat(float min, float max) {
    if (min >= max) return min;
    return std::uniform_real_distribution<float>(min, max)(randomEngine());
}

// Losowa liczba całkowita z przedziału [min, max] (oba końce włącznie); min >= max - zwraca min.
inline int randomInt(int min, int max) {
    if (min >= max) return min;
    return std::uniform_int_distribution<int>(min, max)(randomEngine());
}

}  // namespace engine3d
