#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

#include "core/types.h"

namespace engine3d {

// Zegar głównej pętli: czas od poprzedniej klatki, licznik klatek i średni FPS.
// steady_clock, a nie zegar systemowy - nie cofa się, gdy system poprawi godzinę.
class FrameClock {
public:
    using Clock = std::chrono::steady_clock;

    // Najdłuższy krok symulacji, jaki dostaje gra (4 FPS). Po zacięciu (wczytywanie, przesuwanie okna, debugger) jeden
    // ogromny krok przerzuciłby obiekty przez ściany - gra traci wtedy trochę czasu, zamiast nadrabiać go naraz.
    static constexpr TimeDelta kMaxStep{250.0};

    // Początek odliczania - tuż przed pierwszą klatką, żeby nie wliczyć do niej wczytywania gry.
    void start(Clock::time_point now = Clock::now()) { last_ = now; }

    // Nowa klatka: zapamiętuje czas od poprzedniej i co pół sekundy odświeża FPS (liczba klatek / ich czas - zwykłe
    // 1 / dt skakałoby co klatkę i nie dałoby się go odczytać).
    void tick(Clock::time_point now = Clock::now()) {
        delta_ = now - last_;
        last_ = now;
        ++frame_;
        fpsTime_ += delta_;
        ++fpsFrames_;
        if (fpsTime_ >= TimeDelta{500.0}) {
            fps_ = static_cast<float>(1000.0 * fpsFrames_ / fpsTime_.count());
            fpsTime_ = TimeDelta{0.0};
            fpsFrames_ = 0;
        }
    }

    // Prawdziwy czas klatki (do pomiarów wydajności).
    [[nodiscard]] TimeDelta delta() const { return delta_; }
    // Krok symulacji: czas klatki ograniczony do kMaxStep.
    [[nodiscard]] TimeDelta step() const { return std::min(delta_, kMaxStep); }
    // Numer klatki od startu (pierwsza = 1).
    [[nodiscard]] uint64_t frame() const { return frame_; }
    [[nodiscard]] float fps() const { return fps_; }

private:
    Clock::time_point last_{};
    TimeDelta delta_{0.0};
    TimeDelta fpsTime_{0.0};   // czas klatek zebranych od ostatniego odświeżenia FPS
    int fpsFrames_ = 0;
    uint64_t frame_ = 0;
    float fps_ = 0.0f;
};

} // namespace engine3d
