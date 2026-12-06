// Dane układu planetarnego; ruch ciał liczy efemeryda (ephemeris.h).
#include "sim/bodies.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "sim/ephemeris.h"
#include "sim/planet_terrain.h"

namespace space {

// Fazy nowych planet względem Modrej w chwili 0 [rad] (dobrane pomiarem - okno z asystą wkrótce po starcie).
namespace {
constexpr double kSparkPhase = 0.0, kGiantPhase = 0.0, kIcePhase = 0.0, kOuterRewind = 116.0 * 3600.0;
}

// Gęstość powietrza na wysokości: atmosfera izotermiczna - maleje wykładniczo, e razy co scaleHeight;
// nad górną granicą atmosfery zero.
double CelestialBody::density(double altitude) const {
    if (atmosphere.height <= 0.0 || altitude >= atmosphere.height) return 0.0;
    return atmosphere.seaDensity * std::exp(-std::max(0.0, altitude) / atmosphere.scaleHeight);
}

double CelestialBody::pressure(double altitude) const {
    if (atmosphere.height <= 0.0 || altitude >= atmosphere.height) return 0.0;
    return atmosphere.seaPressure * std::exp(-std::max(0.0, altitude) / atmosphere.scaleHeight);
}

// Dane wszystkich ciał układu (gwiazda Zorza, planety, księżyce): masa jako mu = G*M, promień, orbita początkowa,
// atmosfera i rodzaj terenu. Fazy planet dobrane tak, żeby okna startowe otwierały się wkrótce po starcie gry;
// na końcu tworzy efemerydę (dalszy ruch ciał w pełnej grawitacji).
SolarSystem::SolarSystem() {
    CelestialBody star;
    star.name = "Zorza";
    star.genitive = "Zorzy";
    star.mu = 1.6e14;
    star.radius = 6.0e5;
    star.soi = 1e15;
    star.color = {1.0f, 0.9f, 0.55f};

    CelestialBody home;
    home.name = "Modra";
    home.genitive = "Modrej";
    home.parent = kStar;
    home.radius = 200000.0;
    home.mu = 9.81 * home.radius * home.radius;
    home.orbitRadius = 4.0e7;
    home.maxTerrain = 5000.0;
    home.atmosphere = {32000.0, 4000.0, 1.2, 1.0};
    home.terrain = TerrainKind::Home;
    home.color = {0.35f, 0.65f, 1.0f};

    CelestialBody moon;
    moon.name = "Perła";
    moon.genitive = "Perły";
    moon.parent = kHome;
    moon.radius = 50000.0;
    moon.mu = 1.4 * moon.radius * moon.radius;
    // 1100 km: ok. 0,3 sfery Hilla Modrej. Dalej (dawniej 1600 km, 0,43 sfery Hilla) pływ Zorzy w pełnej grawitacji wyrzucał
    // Perłę z orbity w ciągu doby - księżyce krążące w tę samą stronę co planeta są stabilne tylko blisko niej.
    moon.orbitRadius = 1.1e6;
    moon.phase0 = 2.0;
    moon.maxTerrain = 3500.0;
    moon.terrain = TerrainKind::Moon;
    moon.color = {0.8f, 0.8f, 0.78f};

    CelestialBody target;
    target.name = "Rdza";
    target.genitive = "Rdzy";
    target.parent = kStar;
    target.radius = 100000.0;
    target.mu = 3.5 * target.radius * target.radius;
    target.orbitRadius = 6.2e7;
    target.maxTerrain = 5500.0;
    // Rzadka atmosfera: barwi niebo, lekko hamuje, ale spadochron tu nie wystarczy - lądujemy na silniku.
    target.atmosphere = {22000.0, 3500.0, 0.018, 0.012};
    target.terrain = TerrainKind::Rust;
    target.color = {0.95f, 0.5f, 0.28f};

    // Planeta wewnętrzna: mała, bez powietrza, z zastygłą lawą. Lądujemy na silniku.
    CelestialBody inner;
    inner.name = "Żar";
    inner.genitive = "Żaru";
    inner.parent = kStar;
    inner.radius = 110000.0;
    inner.mu = 4.5 * inner.radius * inner.radius;
    inner.orbitRadius = 2.4e7;
    inner.maxTerrain = 3500.0;
    inner.terrain = TerrainKind::Lava;
    inner.color = {1.0f, 0.62f, 0.22f};

    // Maleńki księżyc: grawitacja 6 razy słabsza niż na Modrej, strefa wpływu tylko 3 promienie. Blisko Żaru (0,3 sfery Hilla) -
    // z 500 km (dawniej) pływ Zorzy wyrzucał go z orbity.
    CelestialBody ash;
    ash.name = "Popiół";
    ash.genitive = "Popiołu";
    ash.parent = kInner;
    ash.radius = 25000.0;
    ash.mu = 1.6 * ash.radius * ash.radius;
    ash.orbitRadius = 3.5e5;
    ash.phase0 = 0.7;
    ash.maxTerrain = 1000.0;
    ash.terrain = TerrainKind::Ash;
    ash.color = {0.62f, 0.56f, 0.52f};

    // Iskra: spieczona kulka blisko Zorzy. Lot prosto z Modrej jest drogi (trzeba wytracić prędkość Modrej wokół gwiazdy, a przy
    // Iskrze statek nadlatuje bardzo szybko); przelot obok Żaru robi część tej roboty za darmo.
    CelestialBody spark;
    spark.name = "Iskra";
    spark.genitive = "Iskry";
    spark.parent = kStar;
    spark.radius = 70000.0;
    spark.mu = 2.5 * spark.radius * spark.radius;
    spark.orbitRadius = 1.2e7;
    spark.maxTerrain = 3000.0;
    spark.terrain = TerrainKind::Cinder;
    spark.color = {1.0f, 0.86f, 0.62f};

    // Grom: olbrzym w gęstej atmosferze, grawitacja 12,5 m/s^2 - wylądować się nie da (za mało paliwa), ale przelot obok niego
    // obraca tor nawet o ponad 100 stopni. To "proca" do Szronu.
    CelestialBody giant;
    giant.name = "Grom";
    giant.genitive = "Gromu";
    giant.parent = kStar;
    giant.radius = 400000.0;
    giant.mu = 12.5 * giant.radius * giant.radius;
    // 160 mln m: bliżej (dawniej 110 mln) ciężki Grom (1,25% masy Zorzy) w pełnej grawitacji rozbujał orbitę Rdzy - po 50 dniach
    // jej odległość od gwiazdy zmieniała się o jedną trzecią.
    giant.orbitRadius = 1.6e8;
    giant.maxTerrain = 4000.0;
    giant.atmosphere = {70000.0, 9000.0, 2.5, 2.5};
    giant.terrain = TerrainKind::Storm;
    giant.color = {0.45f, 0.75f, 0.85f};

    // Szron: lodowa planeta daleko od Zorzy, ciemno i zimno. Lot trwa ok. dwóch tygodni gry.
    CelestialBody ice;
    ice.name = "Szron";
    ice.genitive = "Szronu";
    ice.parent = kStar;
    ice.radius = 95000.0;
    ice.mu = 1.0 * ice.radius * ice.radius;
    ice.orbitRadius = 4.5e8;
    ice.maxTerrain = 3000.0;
    ice.terrain = TerrainKind::Ice;
    ice.color = {0.80f, 0.90f, 1.0f};

    bodies_ = {star, home, moon, target, inner, ash, spark, giant, ice};
    for (auto& b : bodies_) {
        if (b.parent < 0) continue;
        const CelestialBody& p = bodies_[static_cast<size_t>(b.parent)];
        // Obieg z masą całego podukładu (ciało i jego księżyce przyciągają też ciało nadrzędne) - jak w efemerydzie.
        double group = b.mu;
        for (const auto& c : bodies_)
            if (c.parent >= 0 && &bodies_[static_cast<size_t>(c.parent)] == &b) group += c.mu;
        b.angularSpeed = std::sqrt((p.mu + group) / (b.orbitRadius * b.orbitRadius * b.orbitRadius));
        b.soi = b.orbitRadius * std::pow(b.mu / p.mu, 0.4);   // promień strefy wpływu (Laplace)
    }
    // Pora dnia: planety się nie obracają wokół osi (dla prostoty), więc dzień zależy od miejsca na orbicie. Ustawiamy
    // planetę domową tak, żeby nad wyrzutnią był ranek - słońce ok. 45 st. nad wschodnim horyzontem.
    const DVec3 site = PlanetTerrain(bodies_[kHome]).launchDir();
    bodies_[kHome].phase0 = std::atan2(-site.z, site.x) + 0.8 - kPi;
    // Faza celów: okno startowe (przelot po elipsie Hohmanna) wypada zadany czas po starcie gry - na Rdzę ok. 3 h, na Żar ok. 2 h.
    const auto openWindow = [&](int body, double waitSeconds) {
        const double a1 = bodies_[kHome].orbitRadius, a2 = bodies_[static_cast<size_t>(body)].orbitRadius;
        const double transferAngle = kPi * (1.0 - std::pow((a1 + a2) / (2.0 * a2), 1.5));   // wyprzedzenie celu w oknie (ujemne - cel z tyłu)
        const double relative = bodies_[kHome].angularSpeed - bodies_[static_cast<size_t>(body)].angularSpeed;
        bodies_[static_cast<size_t>(body)].phase0 = bodies_[kHome].phase0 + transferAngle + relative * waitSeconds;
    };
    openWindow(kTarget, 3.0 * 3600.0);
    openWindow(kInner, 2.0 * 3600.0);
    // Iskra, Grom, Szron: fazy dobrane tak, żeby wkrótce po starcie otwierało się okno na przelot z asystą (Żaru albo Gromu).
    // Grom i Szron "przewijamy" o 116 h względem ustawienia w jednej linii z Modrą: wtedy okno z asystą Gromu otwiera się ok. 8 h
    // po starcie, a tor nie zahacza o strefę Rdzy (dobrane pomiarem). Liczy się tylko wzajemne położenie planet.
    const auto rewind = [&](int body, double phase, double seconds) {
        CelestialBody& c = bodies_[static_cast<size_t>(body)];
        c.phase0 = bodies_[kHome].phase0 + phase + (c.angularSpeed - bodies_[kHome].angularSpeed) * seconds;
    };
    rewind(kSpark, kSparkPhase, 0.0);
    rewind(kGiant, kGiantPhase, kOuterRewind);
    rewind(kIce, kIcePhase, kOuterRewind);
    // absoluteStates liczy po kolei - rodzic musi mieć mniejszy numer niż dziecko.
    for (size_t i = 0; i < bodies_.size(); ++i) {
        if (bodies_[i].parent >= static_cast<int>(i)) throw std::logic_error("SolarSystem: rodzic ciała musi mieć mniejszy numer");
    }
    // Od orbit początkowych dalej - ruch w pełnej grawitacji.
    ephemeris_ = std::make_shared<const Ephemeris>(bodies_);
}

OrbitState SolarSystem::relativeState(int i, double t) const {
    return ephemeris_->relative(i, t);
}

DVec3 SolarSystem::relativeAcceleration(int i, double t) const {
    return ephemeris_->relativeAcceleration(i, t);
}

void SolarSystem::absoluteStates(double t, OrbitState* out) const {
    for (int i = 0; i < count(); ++i) {
        const int p = body(i).parent;
        if (p < 0) {
            out[i] = {};
            continue;
        }
        const OrbitState rel = ephemeris_->relative(i, t);
        out[i] = {out[p].r + rel.r, out[p].v + rel.v};
    }
}

void SolarSystem::prefetch(double until) const { ephemeris_->prefetch(until); }
double SolarSystem::ephemerisReadyUntil() const { return ephemeris_->computedUntil(); }
size_t SolarSystem::ephemerisBytes() const { return ephemeris_->memoryBytes(); }
unsigned long long SolarSystem::ephemerisId() const { return ephemeris_->id(); }

OrbitState SolarSystem::absoluteState(int i, double t) const {
    OrbitState s;
    for (int k = i; k >= 0 && body(k).parent >= 0; k = body(k).parent) {
        const OrbitState rel = relativeState(k, t);
        s.r += rel.r;
        s.v += rel.v;
    }
    return s;
}

OrbitState SolarSystem::convert(const OrbitState& s, int from, int to, double t) const {
    if (from == to) return s;
    const OrbitState a = absoluteState(from, t), b = absoluteState(to, t);
    return {s.r + a.r - b.r, s.v + a.v - b.v};
}

} // namespace space
