#pragma once
// nelder_mead.h - szukanie minimum funkcji kilku zmiennych bez pochodnych (planista manewrów: chwila i siła zapłonu).
#include <array>
#include <cstddef>

namespace space {

// Minimalizacja funkcji N zmiennych bez pochodnych (Nelder-Mead): sympleks "przeczołguje się" w dół.
template <size_t N, class F>
std::array<double, N> nelderMead(std::array<double, N> x0, std::array<double, N> step, F f, int iterations) {
    std::array<std::array<double, N>, N + 1> p;
    std::array<double, N + 1> v;
    for (size_t i = 0; i <= N; ++i) {
        p[i] = x0;
        if (i > 0) p[i][i - 1] += step[i - 1];
        v[i] = f(p[i]);
    }
    for (int it = 0; it < iterations; ++it) {
        size_t lo = 0, hi = 0;
        for (size_t i = 1; i <= N; ++i) {
            if (v[i] < v[lo]) lo = i;
            if (v[i] > v[hi]) hi = i;
        }
        std::array<double, N> c{};
        for (size_t i = 0; i <= N; ++i) {
            if (i == hi) continue;
            for (size_t k = 0; k < N; ++k) c[k] += p[i][k] / static_cast<double>(N);
        }
        auto along = [&](double k) {
            std::array<double, N> q;
            for (size_t j = 0; j < N; ++j) q[j] = c[j] + (p[hi][j] - c[j]) * k;
            return q;
        };
        const auto r = along(-1.0);
        const double vr = f(r);
        if (vr < v[lo]) {
            const auto e = along(-2.0);
            const double ve = f(e);
            p[hi] = ve < vr ? e : r;
            v[hi] = std::min(ve, vr);
            continue;
        }
        bool worseThanAll = true;
        for (size_t i = 0; i <= N; ++i) worseThanAll &= i == hi || vr >= v[i];
        if (!worseThanAll) {
            p[hi] = r;
            v[hi] = vr;
            continue;
        }
        const auto k = along(0.5);
        const double vk = f(k);
        if (vk < v[hi]) {
            p[hi] = k;
            v[hi] = vk;
            continue;
        }
        for (size_t i = 0; i <= N; ++i) {
            if (i == lo) continue;
            for (size_t j = 0; j < N; ++j) p[i][j] = 0.5 * (p[i][j] + p[lo][j]);
            v[i] = f(p[i]);
        }
    }
    size_t lo = 0;
    for (size_t i = 1; i <= N; ++i) {
        if (v[i] < v[lo]) lo = i;
    }
    return p[lo];
}

} // namespace space
