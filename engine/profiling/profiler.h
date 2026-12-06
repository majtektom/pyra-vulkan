#pragma once

#include <chrono>
#include <functional>
#include <utility>
#include <string>
#include <vector>

namespace engine3d {

/**
 * @brief Prosty profiler czasu klatki (CPU) - pokazuje, gdzie idzie czas: logika gry, przygotowanie sceny,
 * nagrywanie komend Vulkan, czekanie na GPU.
 *
 * Włączany zmienną środowiskową ENGINE_PROFILE=1. Co 3 s wypisuje do logu średni czas każdej sekcji na klatkę:
 *   [profil] klatka 16.4 ms (61 fps) | update 9.1 | gra 8.3 | render.cienie 2.0 | ...
 *
 * Dwa sposoby pomiaru (tylko w głównym wątku):
 *   - PROFILE_SCOPE("nazwa");          czas od tego miejsca do końca bloku { },
 *   - Profiler::get().lap("nazwa");    czas od poprzedniego lap() / początku klatki - wygodne w długich funkcjach,
 *                                      których nie chcemy dzielić na bloki.
 */
class Profiler {
public:
    static Profiler& get();

    // Gdzie wypisać raport (domyślnie std::printf). Silnik podstawia tu swój logger, żeby zachować format.
    using LogSink = std::function<void(const std::string&)>;
    void setLogSink(LogSink sink) { logSink_ = std::move(sink); }

    [[nodiscard]] bool enabled() const { return enabled_; }
    void beginFrame();
    void lap(const char* name);
    void add(const char* name, double ms);
    // Licznik (np. liczba rysowań) - w raporcie średnia na klatkę z dopiskiem "x".
    void count(const char* name, double n);
    void endFrame();

private:
    Profiler();
    struct Section {
        const char* name;
        double totalMs = 0.0;
        bool counter = false;
    };
    Section& section(const char* name);

    bool enabled_ = false;
    LogSink logSink_;
    std::vector<Section> sections_;   // kolejność pierwszego wystąpienia = kolejność w raporcie
    std::chrono::steady_clock::time_point frameStart_{}, lapStart_{}, windowStart_{};
    double frameTotalMs_ = 0.0;
    int frames_ = 0;
};

class ProfileScope {
public:
    // Pomiar bloku kodu (RAII): konstruktor zapamiętuje czas startu, destruktor dopisuje czas trwania do sekcji.
    // Używane przez makro PROFILE_SCOPE("nazwa").
    explicit ProfileScope(const char* name) : name_(name), active_(Profiler::get().enabled()) {
        if (active_) start_ = std::chrono::steady_clock::now();
    }
    // Koniec bloku: czas od konstruktora trafia do sekcji (Profiler::add).
    ~ProfileScope() {
        if (!active_) return;
        Profiler::get().add(name_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count());
    }
    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;

private:
    const char* name_;
    bool active_ = false;
    std::chrono::steady_clock::time_point start_{};
};

#define ENGINE3D_PROFILE_CONCAT2(a, b) a##b
#define ENGINE3D_PROFILE_CONCAT(a, b) ENGINE3D_PROFILE_CONCAT2(a, b)
#define PROFILE_SCOPE(name) ::engine3d::ProfileScope ENGINE3D_PROFILE_CONCAT(profileScope_, __LINE__)(name)

} // namespace engine3d
