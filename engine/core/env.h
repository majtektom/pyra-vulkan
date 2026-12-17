#pragma once

// env.h - odczyt zmiennych środowiskowych ENGINE_* i zmiennych gier (przełączniki efektów, liczby do strojenia
// i porównań, ścieżki).
//
// Silnik i gry mają ponad sto takich zmiennych. Zamiast powtarzać w każdym pliku
//
//   if (const char* v = std::getenv("ENGINE_AO")) aoEnabled_ = v[0] != '0';
//   if (const char* v = std::getenv("ENGINE_AO_RADIUS")) aoRadius_ = std::max(0.01f, (float)std::atof(v));
//
// piszemy jednolicie:
//
//   aoEnabled_ = env::flag("ENGINE_AO").value_or(aoEnabled_);
//   aoRadius_ = std::max(0.01f, env::number("ENGINE_AO_RADIUS").value_or(aoRadius_));
//   if (const auto path = env::string("ENGINE_SCREENSHOT")) screenshotPath_ = *path;
//
// JEDNA ZASADA dla wszystkich funkcji: zmienna pusta (ENGINE_X=) znaczy to samo co brak zmiennej. Wynik to
// std::optional - brak wartości, a value_or zostawia to, co ustawiła gra. Settery renderera pytają env::isSet,
// żeby zmienna z wiersza poleceń wygrywała z grą. std::getenv woła tylko env::get - także gry i testy (GAME08_*, SETTLERS_*...).

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

namespace engine3d::env {

// Surowa wartość zmiennej albo nullptr, gdy jej nie ma lub jest pusta. Dla funkcji, które same rozbierają tekst
// (np. ValidationConfig::resolve, GpuProfiler::requested).
inline const char* get(const char* name) {
    const char* v = std::getenv(name);
    return (v && *v) ? v : nullptr;
}

// Czy zmienna jest ustawiona (niepusta) - "wiersz poleceń wygrywa z ustawieniem gry".
inline bool isSet(const char* name) { return get(name) != nullptr; }

// Tekst: ścieżka, nazwa trybu (ENGINE_SCREENSHOT=plik.png, ENGINE_TONEMAP=aces).
inline std::optional<std::string> string(const char* name) {
    const char* v = get(name);
    if (!v) return std::nullopt;
    return std::string(v);
}

// Przełącznik: "0" = wyłączone, każda inna wartość = włączone.
inline std::optional<bool> flag(const char* name) {
    const char* v = get(name);
    if (!v) return std::nullopt;
    return v[0] != '0';
}

// Liczba zmiennoprzecinkowa; tekst, który nie zaczyna się od liczby = brak wartości.
inline std::optional<float> number(const char* name) {
    const char* v = get(name);
    if (!v) return std::nullopt;
    char* end = nullptr;
    const float parsed = std::strtof(v, &end);
    if (end == v) return std::nullopt;
    return parsed;
}

// Liczba całkowita (np. odstęp klatek); zasady jak w number().
inline std::optional<int> integer(const char* name) {
    const char* v = get(name);
    if (!v) return std::nullopt;
    char* end = nullptr;
    const long parsed = std::strtol(v, &end, 10);
    if (end == v) return std::nullopt;
    return static_cast<int>(parsed);
}

// Liczba bez znaku 32-bitowa (ziarno losowania mapy - może przekraczać zakres int); zasady jak w number().
inline std::optional<uint32_t> unsignedInteger(const char* name) {
    const char* v = get(name);
    if (!v) return std::nullopt;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(v, &end, 10);
    if (end == v) return std::nullopt;
    return static_cast<uint32_t>(parsed);
}

} // namespace engine3d::env
