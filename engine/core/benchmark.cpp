#include "core/benchmark.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numeric>
#include <string_view>

namespace engine3d {

namespace {
// Liczba ze zmiennej środowiskowej albo wartość domyślna (brak / nie liczba).
double envSeconds(const char* name, double fallback) {
    const char* value = std::getenv(name);
    if (!value || !*value) return fallback;
    char* end = nullptr;
    const double parsed = std::strtod(value, &end);
    return end != value ? parsed : fallback;
}

// Liczba z kropką dziesiętną niezależnie od ustawień języka (CSV czytają arkusze i skrypty).
std::string number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.4f", value);
    return buffer;
}
} // namespace

// Zapamiętuje czasy rozgrzewki i pomiaru (ujemne traktujemy jak 0).
Benchmark::Benchmark(double warmupSeconds, double measureSeconds, std::string label)
    : warmup_(std::max(0.0, warmupSeconds)), duration_(std::max(0.0, measureSeconds)), label_(std::move(label)) {}

// ENGINE_BENCHMARK ustawione na liczbę > 0.
bool Benchmark::requested() { return envSeconds("ENGINE_BENCHMARK", 0.0) > 0.0; }

// Tworzy pomiar z ENGINE_BENCHMARK* (opis zmiennych w benchmark.h).
std::unique_ptr<Benchmark> Benchmark::fromEnvironment(const std::string& defaultLabel) {
    const double seconds = envSeconds("ENGINE_BENCHMARK", 0.0);
    if (seconds <= 0.0) return nullptr;
    const char* label = std::getenv("ENGINE_BENCHMARK_LABEL");
    auto bench = std::make_unique<Benchmark>(envSeconds("ENGINE_BENCHMARK_WARMUP", 3.0), seconds,
                                             label && *label ? std::string(label) : defaultLabel);
    if (const char* out = std::getenv("ENGINE_BENCHMARK_OUT"); out && *out) bench->outputPath = out;
    return bench;
}

// Klatka: w rozgrzewce tylko liczymy czas, potem zapamiętujemy czas klatki i każdą NOWĄ próbkę GPU (ta sama próbka
// może być widoczna przez kilka klatek CPU, a liczona ma być raz).
bool Benchmark::frame(double frameMs, const GpuProfileSnapshot& gpu) {
    if (finished_) return true;
    const bool wasMeasuring = measuring();
    elapsed_ += frameMs / 1000.0;
    if (!wasMeasuring) {
        lastGpuSample_ = gpu.completedSamples;   // próbki z rozgrzewki pomijamy
        return false;
    }
    frameMs_.push_back(frameMs);
    if (gpu.enabled && gpu.completedSamples != lastGpuSample_) {
        lastGpuSample_ = gpu.completedSamples;
        for (const GpuTiming& t : gpu.timings) {
            auto it = std::find_if(gpu_.begin(), gpu_.end(), [&](const GpuSum& s) { return s.name == t.name; });
            if (it == gpu_.end()) {
                gpu_.push_back({t.name, 0.0, 0});
                it = gpu_.end() - 1;
            }
            it->total += t.milliseconds;
            ++it->samples;
            if (t.hasStatistics) {
                it->fragmentsPerPixel += t.fragmentsPerPixel;
                it->primitives += static_cast<double>(t.primitives);
                ++it->statisticsSamples;
            }
        }
    }
    finished_ = elapsed_ >= warmup_ + duration_;
    return finished_;
}

// Percentyl metodą "najbliższej pozycji": element, poniżej którego leży `fraction` wszystkich wartości.
double Benchmark::percentile(std::vector<double> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const double position = std::clamp(fraction, 0.0, 1.0) * static_cast<double>(values.size() - 1);
    return values[static_cast<size_t>(position + 0.5)];
}

// Statystyka zebranych klatek i średnie przebiegów GPU.
BenchmarkResult Benchmark::result() const {
    BenchmarkResult r;
    r.label = label_;
    r.frames = frameMs_.size();
    if (frameMs_.empty()) return r;
    const double totalMs = std::accumulate(frameMs_.begin(), frameMs_.end(), 0.0);
    r.seconds = totalMs / 1000.0;
    r.frameAverageMs = totalMs / static_cast<double>(frameMs_.size());
    r.averageFps = r.frameAverageMs > 0.0 ? 1000.0 / r.frameAverageMs : 0.0;
    r.frameMedianMs = percentile(frameMs_, 0.5);
    r.frameP95Ms = percentile(frameMs_, 0.95);
    r.frameP99Ms = percentile(frameMs_, 0.99);
    r.frameMaxMs = *std::max_element(frameMs_.begin(), frameMs_.end());
    for (const GpuSum& s : gpu_) {
        if (s.samples == 0) continue;
        GpuTiming t{s.name, s.total / static_cast<double>(s.samples)};
        if (s.statisticsSamples > 0) {
            const double n = static_cast<double>(s.statisticsSamples);
            t.hasStatistics = true;
            t.fragmentsPerPixel = s.fragmentsPerPixel / n;
            t.primitives = static_cast<uint64_t>(s.primitives / n);
        }
        r.gpuAverages.push_back(t);
    }
    return r;
}

// Podsumowanie: klatka (średnia, mediana, percentyle) i przebiegi GPU od najdroższego.
std::string Benchmark::summary(const BenchmarkResult& r) {
    std::string out = "[benchmark] " + r.label + ": " + std::to_string(r.frames) + " klatek w " + number(r.seconds) +
                      " s, " + number(r.averageFps) + " FPS | klatka śr. " + number(r.frameAverageMs) + " ms, mediana " +
                      number(r.frameMedianMs) + ", 95% " + number(r.frameP95Ms) + ", 99% " + number(r.frameP99Ms) +
                      ", maks. " + number(r.frameMaxMs) + " ms";
    std::vector<GpuTiming> sorted = r.gpuAverages;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const GpuTiming& a, const GpuTiming& b) { return a.milliseconds > b.milliseconds; });
    if (!sorted.empty()) out += "\n[benchmark] GPU:";
    for (const GpuTiming& t : sorted) {
        if (t.milliseconds < 0.005) continue;   // puste sekcje (dodatki bez pracy) tylko w CSV
        out += " " + t.name + " " + number(t.milliseconds) + " |";
    }
    if (!sorted.empty() && out.back() == '|') out.pop_back();
    // Statystyki potoku: piksele w krotnościach ekranu (overdraw) i trójkąty przebiegów, które rysują.
    std::string stats;
    for (const GpuTiming& t : sorted) {
        if (!t.hasStatistics || (t.fragmentsPerPixel < 0.01 && t.primitives < 1000)) continue;
        stats += " " + t.name + " px x" + number(t.fragmentsPerPixel).substr(0, number(t.fragmentsPerPixel).size() - 2) +
                 " trójk. " + std::to_string(t.primitives / 1000) + " tys. |";
    }
    if (!stats.empty()) {
        stats.pop_back();
        out += "\n[benchmark] piksele i trójkąty:" + stats;
    }
    return out;
}

// Długi format: jedna miara w wierszu. Średnik jako separator - nazwy przebiegów mają przecinki ("kolor, głębokość").
std::string Benchmark::csvRows(const BenchmarkResult& r) {
    std::string out;
    auto row = [&](std::string_view metric, double value) {
        out += r.label + ";" + std::string(metric) + ";" + number(value) + "\n";
    };
    row("klatki", static_cast<double>(r.frames));
    row("fps", r.averageFps);
    row("klatka_srednia_ms", r.frameAverageMs);
    row("klatka_mediana_ms", r.frameMedianMs);
    row("klatka_p95_ms", r.frameP95Ms);
    row("klatka_p99_ms", r.frameP99Ms);
    row("klatka_maks_ms", r.frameMaxMs);
    for (const GpuTiming& t : r.gpuAverages) row("gpu:" + t.name, t.milliseconds);
    for (const GpuTiming& t : r.gpuAverages) {
        if (!t.hasStatistics) continue;
        row("px:" + t.name, t.fragmentsPerPixel);                       // wywołania shadera pikseli / piksele ekranu
        row("trojkaty:" + t.name, static_cast<double>(t.primitives));
    }
    return out;
}

// Dopisuje wiersze do pliku (tworzy katalog i nagłówek przy pierwszym zapisie).
bool Benchmark::appendCsv(const std::string& path, const BenchmarkResult& r) {
    std::error_code ec;
    const auto dir = std::filesystem::path(path).parent_path();
    if (!dir.empty()) std::filesystem::create_directories(dir, ec);
    const bool fresh = !std::filesystem::exists(path, ec);
    std::ofstream file(path, std::ios::app);
    if (!file) return false;
    if (fresh) file << "przebieg;miara;wartosc\n";
    file << csvRows(r);
    return static_cast<bool>(file);
}

} // namespace engine3d
