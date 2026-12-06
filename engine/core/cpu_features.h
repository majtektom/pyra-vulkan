#pragma once
/**
 * cpu_features.h - co potrafi procesor, na którym program DZIAŁA (nie ten, na którym go skompilowano).
 *
 * Program kompilujemy dla wspólnego minimum (x86-64 = SSE2), żeby uruchomił się na każdym komputerze. Nowsze
 * procesory mają szersze rejestry: AVX2 - 8 liczb float naraz zamiast 4 (SSE), FMA - mnożenie z dodawaniem w jednej
 * instrukcji, AVX-512 - 16 liczb. Kod, który z nich korzysta, kompilujemy osobno (np. `#pragma GCC target("avx2")`)
 * i wybieramy W CZASIE DZIAŁANIA na podstawie tego pliku - na starym procesorze instrukcja AVX2 zakończyłaby
 * program błędem "nieprawidłowa instrukcja".
 *
 * ENGINE_SIMD=sse wyłącza warianty AVX (porównania wydajności i wyników), ENGINE_SIMD=avx2 - zostawia AVX2,
 * ale bez AVX-512. Zmienna działa tylko w dół - nie włączy instrukcji, których procesor nie ma.
 *
 * Tylko nagłówek: korzysta z niego także biblioteka fizyki (engine3d_physics), która nie zależy od reszty silnika.
 */
#include <cstdlib>
#include <cstring>
#include <string>

namespace engine3d {

struct CpuFeatures {
    bool sse41 = false;
    bool avx = false;
    bool avx2 = false;
    bool fma = false;
    bool avx512f = false;

    // Lista do logu, np. "SSE4.1 AVX AVX2 FMA".
    [[nodiscard]] std::string describe() const {
        std::string s = "SSE2";
        if (sse41) s += " SSE4.1";
        if (avx) s += " AVX";
        if (avx2) s += " AVX2";
        if (fma) s += " FMA";
        if (avx512f) s += " AVX-512F";
        return s;
    }
};

namespace detail {
// Rozszerzenia procesora (SSE4.1, AVX, AVX2, FMA, AVX-512) sprawdzane w chwili działania programu - jedna binarka
// wybiera szybszy wariant kodu na nowym procesorze i bezpieczny na starszym.
inline CpuFeatures detectCpuFeatures() {
    CpuFeatures f;
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    // __builtin_cpu_supports sprawdza też, czy system operacyjny zapisuje szerokie rejestry przy przełączaniu
    // wątków (XGETBV) - sam bit CPUID nie wystarcza.
    __builtin_cpu_init();
    f.sse41 = __builtin_cpu_supports("sse4.1");
    f.avx = __builtin_cpu_supports("avx");
    f.avx2 = __builtin_cpu_supports("avx2");
    f.fma = __builtin_cpu_supports("fma");
    f.avx512f = __builtin_cpu_supports("avx512f");
#endif
    if (const char* force = std::getenv("ENGINE_SIMD")) {
        if (std::strcmp(force, "sse") == 0) f.avx = f.avx2 = f.fma = f.avx512f = false;
        else if (std::strcmp(force, "avx2") == 0) f.avx512f = false;
    }
    return f;
}
} // namespace detail

// Wykryte raz, przy pierwszym pytaniu (bezpieczne wątkowo - statyczna zmienna lokalna).
inline const CpuFeatures& cpuFeatures() {
    static const CpuFeatures features = detail::detectCpuFeatures();
    return features;
}

} // namespace engine3d
