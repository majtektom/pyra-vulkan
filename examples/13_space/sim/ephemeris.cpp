// Ruch ciał w pełnej grawitacji (opis w ephemeris.h).
#include "sim/ephemeris.h"

#include <algorithm>
#include <cmath>

#include "sim/bodies.h"

namespace space {

namespace {
// Na jeden odcinek między próbkami najszybsze ciało krążące wokół tego samego rodzica przebiega najwyżej taki kąt swojej orbity
// [rad] - błąd wielomianu 5. stopnia rośnie jak ten kąt do szóstej potęgi: przy 0,25 to ok. 5e-9 promienia orbity.
// Dlaczego najszybsze z rodzeństwa, a nie samo ciało: gwiazdę ciągną wszystkie planety, więc względem niej nawet powolny
// Szron "drga" z okresem Iskry (5,7 h) i Modrej (35 h) - o setki metrów i dziesiątki km. Rzadkie próbki by tego nie złapały.
constexpr double kSampleAngle = 0.25;
std::atomic<unsigned long long> nextId{1};
}

// Przygotowanie efemerydy: warunki początkowe ciał (okręgi z orbitRadius/phase0; planeta z księżycami krąży jako
// całość - wokół gwiazdy porusza się ich środek masy), co ile kroków zapamiętywać próbki każdego ciała (stride)
// i stan startowy w układzie gwiazdy. Same tory liczy się później, kawałkami na żądanie (chunk).
Ephemeris::Ephemeris(const std::vector<CelestialBody>& bodies) : id_(nextId.fetch_add(1)) {
    const int n = static_cast<int>(bodies.size());
    parent_.resize(static_cast<size_t>(n));
    mu_.resize(static_cast<size_t>(n));
    stride_.assign(static_cast<size_t>(n), kChunkSteps);
    for (int i = 0; i < n; ++i) {
        parent_[static_cast<size_t>(i)] = bodies[static_cast<size_t>(i)].parent;
        mu_[static_cast<size_t>(i)] = bodies[static_cast<size_t>(i)].mu;
    }
    // Masa "podukładu" (ciało + jego księżyce) - planeta z księżycem krąży wokół gwiazdy jako całość.
    std::vector<double> group(mu_);
    for (int i = 0; i < n; ++i) {
        const int p = parent_[static_cast<size_t>(i)];
        if (p > 0) group[static_cast<size_t>(p)] += mu_[static_cast<size_t>(i)];
    }
    // Warunki początkowe. Najpierw stany względem rodzica (okrąg, ruch tak, żeby r x v = +Y - jak dawniej po szynach),
    // potem w układzie gwiazdy: planeta z księżycami - na okręgu ich środek masy.
    std::vector<DVec3> rel(static_cast<size_t>(n)), vel(static_cast<size_t>(n));
    std::vector<double> maxDt(static_cast<size_t>(n), 1e30);   // najdłuższy odcinek między próbkami dzieci danego ciała
    for (int i = 0; i < n; ++i) {
        const CelestialBody& b = bodies[static_cast<size_t>(i)];
        if (b.parent < 0) continue;
        const double ang = b.phase0, R = b.orbitRadius;
        const double v = std::sqrt((mu_[static_cast<size_t>(b.parent)] + group[static_cast<size_t>(i)]) / R);
        rel[static_cast<size_t>(i)] = {std::cos(ang) * R, 0.0, -std::sin(ang) * R};
        vel[static_cast<size_t>(i)] = {-std::sin(ang) * v, 0.0, -std::cos(ang) * v};
        maxDt[static_cast<size_t>(b.parent)] = std::min(maxDt[static_cast<size_t>(b.parent)], kSampleAngle * R / v);
    }
    // Próbki co tyle kroków (potęga 2 - dzieli kawałek), żeby najszybsze dziecko tego samego rodzica przebyło na odcinku
    // najwyżej kSampleAngle swojej orbity.
    for (int i = 0; i < n; ++i) {
        const int p = parent_[static_cast<size_t>(i)];
        if (p < 0) continue;
        int stride = 1;
        while (stride * 2 <= kChunkSteps && stride * 2 * kStep <= maxDt[static_cast<size_t>(p)]) stride *= 2;
        stride_[static_cast<size_t>(i)] = stride;
    }
    start_.r.assign(static_cast<size_t>(n), DVec3{});
    start_.v.assign(static_cast<size_t>(n), DVec3{});
    for (int i = 0; i < n; ++i) {
        const int p = parent_[static_cast<size_t>(i)];
        if (p != 0) continue;   // planety (księżyce niżej, względem swojej planety)
        start_.r[static_cast<size_t>(i)] = rel[static_cast<size_t>(i)];
        start_.v[static_cast<size_t>(i)] = vel[static_cast<size_t>(i)];
        for (int k = 0; k < n; ++k) {
            if (parent_[static_cast<size_t>(k)] != i) continue;
            // Środek masy planety i księżyca zostaje na okręgu: księżyc i planeta po przeciwnych stronach w proporcji mas.
            const double f = mu_[static_cast<size_t>(k)] / group[static_cast<size_t>(i)];
            start_.r[static_cast<size_t>(k)] = rel[static_cast<size_t>(i)] + rel[static_cast<size_t>(k)] * (1.0 - f);
            start_.v[static_cast<size_t>(k)] = vel[static_cast<size_t>(i)] + vel[static_cast<size_t>(k)] * (1.0 - f);
            start_.r[static_cast<size_t>(i)] -= rel[static_cast<size_t>(k)] * f;
            start_.v[static_cast<size_t>(i)] -= vel[static_cast<size_t>(k)] * f;
        }
    }
    // Środek masy całego układu w spoczynku w początku układu - gwiazda zaczyna lekko przesunięta.
    DVec3 cr{}, cv{};
    double total = 0.0;
    for (int i = 0; i < n; ++i) {
        cr += start_.r[static_cast<size_t>(i)] * mu_[static_cast<size_t>(i)];
        cv += start_.v[static_cast<size_t>(i)] * mu_[static_cast<size_t>(i)];
        total += mu_[static_cast<size_t>(i)];
    }
    for (int i = 0; i < n; ++i) {
        start_.r[static_cast<size_t>(i)] -= cr / total;
        start_.v[static_cast<size_t>(i)] -= cv / total;
    }
    forward_ = start_;
    backward_ = start_;
}

// Zatrzymuje wątek liczący naprzód (prefetch) przed zniszczeniem danych.
Ephemeris::~Ephemeris() {
    stop_ = true;
    if (worker_.joinable()) worker_.join();
}

// Przyspieszenia grawitacyjne wszystkich ciał naraz (problem n ciał): każdą parę liczymy raz i dodajemy do obu
// ciał z przeciwnym znakiem (3. zasada Newtona) - mu = G * masa, a = mu * d / |d|^3.
void Ephemeris::accelerations(const std::vector<DVec3>& r, std::vector<DVec3>& a) const {
    const size_t n = r.size();
    std::fill(a.begin(), a.end(), DVec3{});
    for (size_t i = 0; i < n; ++i) {
        for (size_t k = i + 1; k < n; ++k) {
            const DVec3 d = r[k] - r[i];
            const double d2 = lengthSq(d), inv = 1.0 / (d2 * std::sqrt(d2));
            a[i] += d * (mu_[k] * inv);
            a[k] -= d * (mu_[i] * inv);
        }
    }
}

void Ephemeris::computeChunk(long k, State& s) const {
    // Kawałek w przód zaczyna się w znanym stanie s (początek kawałka), wstecz - kończy (całkujemy ujemnym krokiem).
    const bool forward = k >= 0;
    const double h = forward ? kStep : -kStep;
    const size_t n = mu_.size();
    auto c = std::make_unique<Chunk>();
    c->body.resize(n);
    for (size_t i = 0; i < n; ++i) c->body[i].resize(static_cast<size_t>(kChunkSteps / stride_[i] + 1));
    std::vector<DVec3> a1(n), a2(n), a3(n), a4(n), r2(n), v2(n), r3(n), v3(n), r4(n), v4(n);
    auto record = [&](int step, const std::vector<DVec3>& a) {
        const int index = forward ? step : kChunkSteps - step;   // krok od początku kawałka (w czasie)
        for (size_t i = 0; i < n; ++i) {
            const int p = parent_[i];
            if (p < 0 || index % stride_[i] != 0) continue;
            const size_t pi = static_cast<size_t>(p);
            c->body[i][static_cast<size_t>(index / stride_[i])] = {s.r[i] - s.r[pi], s.v[i] - s.v[pi], a[i] - a[pi]};
        }
    };
    accelerations(s.r, a1);
    for (int step = 0; step < kChunkSteps; ++step) {
        record(step, a1);
        // Runge-Kutta 4 dla wszystkich ciał naraz.
        for (size_t i = 0; i < n; ++i) {
            r2[i] = s.r[i] + s.v[i] * (0.5 * h);
            v2[i] = s.v[i] + a1[i] * (0.5 * h);
        }
        accelerations(r2, a2);
        for (size_t i = 0; i < n; ++i) {
            r3[i] = s.r[i] + v2[i] * (0.5 * h);
            v3[i] = s.v[i] + a2[i] * (0.5 * h);
        }
        accelerations(r3, a3);
        for (size_t i = 0; i < n; ++i) {
            r4[i] = s.r[i] + v3[i] * h;
            v4[i] = s.v[i] + a3[i] * h;
        }
        accelerations(r4, a4);
        for (size_t i = 0; i < n; ++i) {
            s.r[i] += (s.v[i] + v2[i] * 2.0 + v3[i] * 2.0 + v4[i]) * (h / 6.0);
            s.v[i] += (a1[i] + a2[i] * 2.0 + a3[i] * 2.0 + a4[i]) * (h / 6.0);
        }
        accelerations(s.r, a1);
    }
    record(kChunkSteps, a1);
    size_t bytes = sizeof(Chunk);
    for (const auto& b : c->body) bytes += b.size() * sizeof(Sample);
    bytes_.fetch_add(bytes, std::memory_order_relaxed);
    chunks_[static_cast<size_t>(k + kMaxBackward)].store(c.get(), std::memory_order_release);
    owned_.push_back(std::move(c));
}

// Kawałek efemerydy o numerze k (ujemne - przed startem). Gotowy kawałek czytamy bez blokady (atomowy wskaźnik
// z acquire); brakujący liczymy pod muteksem, po kolei od ostatnio policzonego, bo każdy zaczyna się stanem
// końcowym poprzedniego.
const Ephemeris::Chunk& Ephemeris::chunk(long k) const {
    k = std::clamp<long>(k, -kMaxBackward, kMaxForward - 1);
    if (const Chunk* c = chunks_[static_cast<size_t>(k + kMaxBackward)].load(std::memory_order_acquire)) return *c;
    // Brak - liczymy wszystkie kawałki od już policzonych do k (każdy zaczyna się tam, gdzie skończył poprzedni). Blokada na
    // jeden kawałek naraz: wątek prefetch i wątek, który potrzebuje kawałka, liczą na zmianę, a gotowe kawałki czyta się bez niej.
    for (;;) {
        if (const Chunk* c = chunks_[static_cast<size_t>(k + kMaxBackward)].load(std::memory_order_acquire)) return *c;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (k >= 0 && forwardNext_ <= k) {
            computeChunk(forwardNext_, forward_);
            forwardReady_.store(++forwardNext_, std::memory_order_release);
        } else if (k < 0 && backwardNext_ >= k) {
            computeChunk(backwardNext_--, backward_);
        }
    }
}

double Ephemeris::computedUntil() const { return forwardReady_.load(std::memory_order_acquire) * kChunk; }

void Ephemeris::prefetch(double until) const {
    const long k = std::clamp<long>(static_cast<long>(until / kChunk), 0, kMaxForward - 1);
    if (forwardReady_.load(std::memory_order_acquire) > k || busy_.exchange(true)) return;
    if (worker_.joinable()) worker_.join();   // poprzedni już skończył (busy_ było false)
    worker_ = std::thread([this, k] {
        while (!stop_ && forwardReady_.load(std::memory_order_acquire) <= k) (void)chunk(forwardReady_.load(std::memory_order_acquire));
        busy_ = false;
    });
}

// Wielomian Hermite'a 5. stopnia na odcinku [t0, t0 + d]: s - ułamek odcinka, wynik przez use(położenie, prędkość, przysp.).
template <typename F>
auto Ephemeris::interpolate(int i, double t, F&& use) const {
    const double lo = -kMaxBackward * kChunk, hi = kMaxForward * kChunk;
    t = std::clamp(t, lo, std::nextafter(hi, lo));   // poza zakresem ciało "staje" na granicy (21 lat gry)
    const long k = static_cast<long>(std::floor(t / kChunk));
    const Chunk& c = chunk(k);
    const double d = stride_[static_cast<size_t>(i)] * kStep;
    const double x = (t - k * kChunk) / d;
    const std::vector<Sample>& samples = c.body[static_cast<size_t>(i)];
    const size_t j = std::min(static_cast<size_t>(x), samples.size() - 2);
    const double s = x - static_cast<double>(j);
    const Sample& p = samples[j];
    const Sample& q = samples[j + 1];
    return use(p, q, s, d);
}

OrbitState Ephemeris::relative(int i, double t) const {
    if (parent_[static_cast<size_t>(i)] < 0) return {};
    return interpolate(i, t, [](const Sample& p, const Sample& q, double s, double d) {
        const double s2 = s * s, s3 = s2 * s, s4 = s3 * s, s5 = s4 * s;
        // Funkcje bazowe: H0, H5 - położenia, H1, H4 - prędkości (razy d), H2, H3 - przyspieszenia (razy d^2).
        const double h0 = 1.0 - 10.0 * s3 + 15.0 * s4 - 6.0 * s5, h5 = 10.0 * s3 - 15.0 * s4 + 6.0 * s5;
        const double h1 = s - 6.0 * s3 + 8.0 * s4 - 3.0 * s5, h4 = -4.0 * s3 + 7.0 * s4 - 3.0 * s5;
        const double h2 = 0.5 * s2 - 1.5 * s3 + 1.5 * s4 - 0.5 * s5, h3 = 0.5 * s3 - s4 + 0.5 * s5;
        // Ich pochodne po s (prędkość = pochodna / d).
        const double g0 = -30.0 * s2 + 60.0 * s3 - 30.0 * s4, g5 = -g0;
        const double g1 = 1.0 - 18.0 * s2 + 32.0 * s3 - 15.0 * s4, g4 = -12.0 * s2 + 28.0 * s3 - 15.0 * s4;
        const double g2 = s - 4.5 * s2 + 6.0 * s3 - 2.5 * s4, g3 = 1.5 * s2 - 4.0 * s3 + 2.5 * s4;
        const double d2 = d * d;
        OrbitState out;
        out.r = p.r * h0 + q.r * h5 + (p.v * h1 + q.v * h4) * d + (p.a * h2 + q.a * h3) * d2;
        out.v = (p.r * g0 + q.r * g5) / d + p.v * g1 + q.v * g4 + (p.a * g2 + q.a * g3) * d;
        return out;
    });
}

DVec3 Ephemeris::relativeAcceleration(int i, double t) const {
    if (parent_[static_cast<size_t>(i)] < 0) return {};
    return interpolate(i, t, [](const Sample& p, const Sample& q, double s, double d) {
        // Druga pochodna wielomianu Hermite'a (przez d^2).
        const double s2 = s * s, s3 = s2 * s;
        const double e0 = -60.0 * s + 180.0 * s2 - 120.0 * s3, e5 = -e0;
        const double e1 = -36.0 * s + 96.0 * s2 - 60.0 * s3, e4 = -24.0 * s + 84.0 * s2 - 60.0 * s3;
        const double e2 = 1.0 - 9.0 * s + 18.0 * s2 - 10.0 * s3, e3 = 3.0 * s - 12.0 * s2 + 10.0 * s3;
        return (p.r * e0 + q.r * e5) / (d * d) + (p.v * e1 + q.v * e4) / d + p.a * e2 + q.a * e3;
    });
}

} // namespace space
