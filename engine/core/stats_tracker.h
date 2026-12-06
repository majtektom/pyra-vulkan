#pragma once
/**
 * stats_tracker.h - historia próbek statystyk w czasie (generyczna, bez wiedzy o grze).
 *
 * Do czego służy:
 * gry i narzędzia chcą pokazywać wykresy "jak zmieniało się X w czasie". StatsTracker
 * przechowuje pełną historię próbek typu Sample (bez limitu długości), pilnuje odstępu
 * między próbkami i pozwala zapisać/odtworzyć historię.
 *
 * Próbkę tworzy gra: update(now, sampler) woła sampler() dopiero, gdy minął interwał.
 * Dzięki temu silnik nie zna pól statystyk ani świata gry.
 */
#include <deque>
#include <utility>

namespace engine3d {

template <class Sample>
class StatsTracker {
public:
    explicit StatsTracker(float intervalSeconds = 30.0f) : interval_(intervalSeconds) {}

    // Czyści historię i ustawia pierwszą próbkę (np. po rozpoczęciu nowej gry).
    void reset(Sample sample, float now) {
        samples_.clear();
        samples_.push_back(std::move(sample));
        lastTime_ = now;
    }

    // Dopisuje próbkę, jeśli od poprzedniej minął interval. Sampler jest wołany tylko wtedy.
    template <class Sampler>
    void update(float now, Sampler&& sampler) {
        if (!samples_.empty() && now - lastTime_ < interval_) return;
        samples_.push_back(sampler());
        lastTime_ = now;
    }

    // Wczytanie historii z zapisu; lastTime to czas ostatniej próbki (now - lastTime steruje kolejną).
    void replace(std::deque<Sample> samples, float lastTime = 0.0f) {
        samples_ = std::move(samples);
        lastTime_ = lastTime;
    }

    // Usuwa wszystkie próbki (np. nowa partia) - następna próbka zostanie dodana od razu.
    void clear() {
        samples_.clear();
        lastTime_ = 0.0f;
    }

    void setInterval(float seconds) { interval_ = seconds; }
    [[nodiscard]] float interval() const { return interval_; }
    [[nodiscard]] bool empty() const { return samples_.empty(); }
    [[nodiscard]] size_t size() const { return samples_.size(); }
    [[nodiscard]] const std::deque<Sample>& samples() const { return samples_; }
    [[nodiscard]] const Sample& back() const { return samples_.back(); }
    [[nodiscard]] float lastSampleTime() const { return lastTime_; }

private:
    float interval_ = 30.0f;
    float lastTime_ = 0.0f;
    std::deque<Sample> samples_;
};

} // namespace engine3d
