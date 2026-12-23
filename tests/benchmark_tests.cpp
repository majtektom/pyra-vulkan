// Testy statystyki pomiaru wydajności (app/benchmark.h) - bez okna i GPU.
#include "app/benchmark.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace engine3d;

namespace {
int failures = 0;

// Sprawdzenie warunku z opisem - błąd liczy się, ale testy idą dalej.
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// Porównanie liczb z tolerancją.
bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

// Percentyl "najbliższej pozycji" na znanych danych.
void percentileTest() {
    check(near(Benchmark::percentile({}, 0.5), 0.0), "pusta lista -> 0");
    check(near(Benchmark::percentile({5, 1, 3}, 0.5), 3.0), "mediana z 3 wartości");
    std::vector<double> hundred;
    for (int i = 1; i <= 100; ++i) hundred.push_back(i);
    check(near(Benchmark::percentile(hundred, 0.95), 95.0), "95. percentyl ze 1..100");
    check(near(Benchmark::percentile(hundred, 1.0), 100.0), "percentyl 1.0 = maksimum");
}

// Rozgrzewka pomijana, próbka GPU liczona raz, koniec po czasie pomiaru.
void frameTest() {
    // 95 ms rozgrzewki (nie równo 100 - suma 10 x 0,01 s w double to 0,0999...), 200 ms pomiaru.
    Benchmark bench(0.095, 0.2, "test");
    GpuProfileSnapshot gpu;
    gpu.enabled = true;
    gpu.completedSamples = 1;
    gpu.timings = {{"G-Buffer", 9.0}};
    for (int i = 0; i < 10; ++i) check(!bench.frame(10.0, gpu), "rozgrzewka 10 x 10 ms - jeszcze nie koniec");
    check(bench.measuring(), "po 10 klatkach rozgrzewki pomiar trwa");
    // Pomiar: 20 klatek po 10 ms; próbka GPU zmienia się co drugą klatkę.
    bool done = false;
    for (int i = 0; i < 20 && !done; ++i) {
        if (i % 2 == 0) {
            ++gpu.completedSamples;
            gpu.timings = {{"G-Buffer", 2.0 + (i / 2) % 2}};   // 2, 3, 2, 3 ... ms
        }
        done = bench.frame(10.0, gpu);
    }
    check(done, "koniec po 200 ms pomiaru");
    const BenchmarkResult r = bench.result();
    check(r.frames == 20, "20 klatek w pomiarze (rozgrzewka pominięta)");
    check(near(r.frameAverageMs, 10.0) && near(r.averageFps, 100.0), "średnia klatka 10 ms = 100 FPS");
    check(r.gpuAverages.size() == 1 && near(r.gpuAverages[0].milliseconds, 2.5), "średnia GPU z nowych próbek = 2,5 ms");
    const std::string csv = Benchmark::csvRows(r);
    check(csv.find("test;fps;100.0000") != std::string::npos, "wiersz CSV z FPS (kropka dziesiętna)");
    check(csv.find("test;gpu:G-Buffer;2.5000") != std::string::npos, "wiersz CSV przebiegu GPU");
}
} // namespace

// Uruchamia testy pomiaru; kod wyjścia 1 = któryś nie przeszedł.
int main() {
    percentileTest();
    frameTest();
    std::printf("benchmark_tests: %s (błędów: %d)\n", failures == 0 ? "OK" : "BŁĘDY", failures);
    return failures == 0 ? 0 : 1;
}
