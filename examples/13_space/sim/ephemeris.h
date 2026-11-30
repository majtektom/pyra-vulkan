#pragma once
/**
 * ephemeris.h - ruch planet i księżyców w PEŁNEJ grawitacji: każde ciało przyciąga każde (także gwiazdę).
 *
 * DLACZEGO NIE OKRĘGI. Gdy planety jadą po stałych okręgach, a statek czuje wszystkie ciała, układ nie jest spójny: w strefie
 * Perły statek leci tak, jakby Perła czuła Modrą i Zorzę (wyraz pośredni w gravity.cpp), a ona sama jedzie po okręgu. Na granicy
 * strefy przyspieszenie skakało wtedy o 2-11% grawitacji ciała. Teraz ciała naprawdę poruszają się pod wpływem tych samych sił,
 * które liczy wyraz pośredni - skoku nie ma, a lot w strefie dowolnego ciała jest ruchem w jednym, wspólnym świecie.
 *
 * JAK. Tablica stanów ciał w czasie ("efemerydy", jak roczniki astronomiczne):
 *   1. warunki początkowe w chwili 0: każde ciało na orbicie kołowej wokół swojego ciała nadrzędnego (orbitRadius, phase0 z
 *      bodies.cpp; planeta z księżycem - na okręgu jest ich wspólny środek masy), całość przesunięta tak, żeby środek masy
 *      układu stał w miejscu - gwiazda też się chwieje (Grom ciągnie ją o ok. 1,5 tys. km);
 *   2. całkowanie wszystkich ciał naraz (Runge-Kutta 4, stały krok 20 s - tyle wymaga najszybszy, Popiół);
 *   3. co kilka kroków zapis stanu ciała względem jego ciała nadrzędnego: położenie, prędkość i przyspieszenie. Między próbkami
 *      wielomian Hermite'a 5. stopnia (zgadza się z położeniem, prędkością i przyspieszeniem na obu końcach) - błąd poniżej metra.
 * Liczymy na żądanie, kawałkami po ok. 23 h (pierwsze zapytanie o daleką chwilę liczy wszystkie kawałki po drodze - ok. 1 ms
 * na kawałek). Kawałki są wspólne dla kopii SolarSystem i bezpieczne dla wątków (planowanie w tle czyta je równolegle).
 * Gra liczy z wyprzedzeniem w tle (prefetch - 60 dni przed bieżącą chwilą), żeby daleka prognoza nie czekała na kawałki.
 * PAMIĘĆ: ok. 110 kB na kawałek, czyli ok. 40 MB na rok gry - trzymamy wszystko, co już policzone (odczyt bez blokady wymaga,
 * żeby kawałek nigdy nie znikał). Twardy limit: kMaxForward kawałków (ok. 21 lat gry, wtedy ok. 900 MB) - dalej ciała stają.
 *
 * Orbity planet nie są już okręgami: przyciąganie Modrej rozciąga orbity Żaru i Rdzy w elipsy (odległość od gwiazdy zmienia się
 * o kilka %), pływ gwiazdy wydłuża orbity księżyców. Pola orbitRadius / angularSpeed ciał to tylko orbita POCZĄTKOWA - przybliżenie
 * dla planisty (Hohmann, okna startowe), który i tak dopracowuje plan w pełnym modelu.
 */
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "sim/kepler.h"

namespace space {

struct CelestialBody;

class Ephemeris {
public:
    explicit Ephemeris(const std::vector<CelestialBody>& bodies);
    ~Ephemeris();
    Ephemeris(const Ephemeris&) = delete;
    Ephemeris& operator=(const Ephemeris&) = delete;

    // Stan ciała i względem jego ciała nadrzędnego w chwili t (gwiazda: zero).
    [[nodiscard]] OrbitState relative(int i, double t) const;
    // Przyspieszenie ciała i względem nadrzędnego (do testów: ruch ma się zgadzać z siłami).
    [[nodiscard]] DVec3 relativeAcceleration(int i, double t) const;
    // Policz w tle kawałki do chwili `until` (nie czeka; gdy wątek już liczy albo kawałki są - nic nie robi).
    void prefetch(double until) const;
    [[nodiscard]] double computedUntil() const;   // do tej chwili kawałki w przód są gotowe
    [[nodiscard]] size_t memoryBytes() const { return bytes_.load(std::memory_order_relaxed); }
    // Numer tej tablicy (różny dla każdej - klucz pamięci podręcznej odczytów w gravity.cpp).
    [[nodiscard]] unsigned long long id() const { return id_; }

    static constexpr double kStep = 20.0;              // krok całkowania [s]
    static constexpr int kChunkSteps = 4096;            // kroków na kawałek
    static constexpr double kChunk = kStep * kChunkSteps;
    static constexpr int kMaxForward = 8192;            // kawałków w przód (ok. 21 lat gry)
    static constexpr int kMaxBackward = 256;            // i wstecz (chwile przed startem - np. faza w planowaniu)

private:
    struct Sample { DVec3 r, v, a; };
    struct Chunk { std::vector<std::vector<Sample>> body; };   // [ciało][próbka]
    struct State { std::vector<DVec3> r, v; };                  // stan wszystkich ciał względem środka masy

    [[nodiscard]] const Chunk& chunk(long k) const;
    void computeChunk(long k, State& s) const;   // całkuje od początku kawałka k (stan s) do jego końca
    void accelerations(const std::vector<DVec3>& r, std::vector<DVec3>& a) const;
    template <typename F>
    auto interpolate(int i, double t, F&& use) const;

    std::vector<int> parent_;
    std::vector<double> mu_;
    std::vector<int> stride_;   // co ile kroków próbka danego ciała
    State start_;
    // Kawałek k (k >= 0 - w przód od chwili 0, k < 0 - wstecz) i stany na granicach już policzonych kawałków.
    mutable std::array<std::atomic<const Chunk*>, kMaxForward + kMaxBackward> chunks_{};
    mutable std::vector<std::unique_ptr<Chunk>> owned_;
    mutable std::mutex mutex_;
    mutable State forward_, backward_;
    mutable long forwardNext_ = 0, backwardNext_ = -1;
    mutable std::atomic<long> forwardReady_{0};       // kopia forwardNext_ do sprawdzania bez blokady
    mutable std::atomic<size_t> bytes_{0};
    mutable std::thread worker_;                       // wątek prefetch
    mutable std::atomic<bool> busy_{false}, stop_{false};
    unsigned long long id_ = 0;
};

} // namespace space
