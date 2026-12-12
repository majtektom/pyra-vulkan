#pragma once

// Pomiar wydajności do porównań "przed/po" (ENGINE_BENCHMARK=<sekundy>).
//
// Ta sama scena i ten sam widok (kamerę ustawia gra swoimi zmiennymi, np. GAME08_CAM), rozgrzewka (ładowanie
// tekstur, budowa potoków, pierwsze klatki są nietypowe), potem zbieranie czasów każdej klatki i przebiegów GPU.
// Na końcu podsumowanie w logu ([benchmark]) i wiersze dopisane do pliku CSV - kolejne przebiegi (np. przed i po
// zmianie shadera) lądują w jednym pliku i porównuje się je jednym poleceniem (column, arkusz).
//
// Zmienne środowiskowe (czyta Engine):
//   ENGINE_BENCHMARK=<s>          czas pomiaru w sekundach (po rozgrzewce); włącza też pomiar GPU i wyłącza VSync,
//   ENGINE_BENCHMARK_WARMUP=<s>   rozgrzewka (domyślnie 3 s),
//   ENGINE_BENCHMARK_OUT=<plik>   plik CSV (domyślnie bench/benchmark.csv),
//   ENGINE_BENCHMARK_LABEL=<tekst> nazwa przebiegu w CSV (domyślnie nazwa okna gry + data).
//
// Klasa nie zależy od okna ani Vulkana - liczy tylko statystykę (testy bez GPU: tests/benchmark_tests.cpp).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "render/gpu_profile.h"

namespace engine3d {

// Wynik jednego pomiaru: statystyka czasów klatki i średnie czasy przebiegów GPU.
struct BenchmarkResult {
    std::string label;
    uint64_t frames = 0;
    double seconds = 0.0;
    double averageFps = 0.0;
    double frameAverageMs = 0.0;
    double frameMedianMs = 0.0;
    double frameP95Ms = 0.0;   // 95% klatek było krótszych - "przycięcia" widać tu, a nie w średniej
    double frameP99Ms = 0.0;
    double frameMaxMs = 0.0;
    std::vector<GpuTiming> gpuAverages;   // średni czas przebiegu GPU (kolejność pierwszego wystąpienia)
};

class Benchmark {
public:
    // Pomiar: warmupSeconds rozgrzewki, potem measureSeconds zbierania.
    Benchmark(double warmupSeconds, double measureSeconds, std::string label);

    // Benchmark z ENGINE_BENCHMARK* albo nullptr (zmienna nie ustawiona / 0). defaultLabel - gdy brak ENGINE_BENCHMARK_LABEL.
    static std::unique_ptr<Benchmark> fromEnvironment(const std::string& defaultLabel);
    // Czy ENGINE_BENCHMARK jest ustawione (renderer włącza wtedy pomiar GPU i wyłącza VSync).
    static bool requested();

    // Jedna klatka: czas od poprzedniej klatki [ms] i ostatnia próbka GPU. Zwraca true, gdy pomiar się skończył.
    bool frame(double frameMs, const GpuProfileSnapshot& gpu);
    [[nodiscard]] bool finished() const { return finished_; }
    [[nodiscard]] bool measuring() const { return elapsed_ >= warmup_; }

    // Statystyka zebranych klatek (można wołać w każdej chwili).
    [[nodiscard]] BenchmarkResult result() const;
    // Podsumowanie do logu (kilka linii).
    [[nodiscard]] static std::string summary(const BenchmarkResult& r);
    // Wiersze CSV "etykieta;miara;wartość" - długi format: łatwo dopisywać kolejne przebiegi i porównywać miary.
    [[nodiscard]] static std::string csvRows(const BenchmarkResult& r);
    // Dopisuje wynik do pliku CSV (nagłówek, gdy plik jest nowy). false - nie udało się zapisać.
    static bool appendCsv(const std::string& path, const BenchmarkResult& r);
    // Wartość percentyla (0..1) z niesortowanej listy - kopia jest sortowana.
    [[nodiscard]] static double percentile(std::vector<double> values, double fraction);

    std::string outputPath = "bench/benchmark.csv";

private:
    struct GpuSum {
        std::string name;
        double total = 0.0;
        uint64_t samples = 0;
        double fragmentsPerPixel = 0.0;   // sumy statystyk potoku (średnia = / statisticsSamples)
        double primitives = 0.0;
        uint64_t statisticsSamples = 0;
    };

    double warmup_;
    double duration_;
    std::string label_;
    double elapsed_ = 0.0;            // od startu (z rozgrzewką) [s]
    bool finished_ = false;
    std::vector<double> frameMs_;      // czasy klatek w czasie pomiaru
    uint64_t lastGpuSample_ = 0;       // numer próbki GPU już policzonej (próbki przychodzą z opóźnieniem klatek w locie)
    std::vector<GpuSum> gpu_;
};

} // namespace engine3d
