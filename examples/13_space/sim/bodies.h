#pragma once
/**
 * bodies.h - układ planetarny: gwiazda, planety i księżyc. Same dane i ruch ciał po orbitach (bez grafiki).
 *
 * Układ jest zmniejszony (promień planety 200 km zamiast 6400), żeby wejście na orbitę trwało kilka minut, a nie
 * kilkanaście - ale wszystkie prawa są prawdziwe: prędkość orbitalna, okresy, okna startowe wynikają z mas i promieni.
 *
 * STREFY WPŁYWU ("patched conics"): naprawdę na statek działają wszystkie ciała naraz, ale tego nie da się policzyć
 * jednym wzorem. Dzielimy więc przestrzeń: w kuli o promieniu `soi` wokół planety liczy się TYLKO jej grawitacja,
 * poza nią - tylko ciała nadrzędnego (planety albo gwiazdy). W każdej strefie orbita jest zwykłą stożkową (kepler.h),
 * a na granicy przeliczamy położenie i prędkość do nowego ciała. Tak planowano pierwsze loty międzyplanetarne.
 */
#include <memory>
#include <string>
#include <vector>

#include "sim/kepler.h"

namespace space {

enum class TerrainKind { None, Home, Moon, Rust, Lava, Ash, Cinder, Storm, Ice };

struct Atmosphere {
    double height = 0.0;        // granica atmosfery nad poziomem 0 [m]; 0 = brak
    double scaleHeight = 1.0;   // co tyle metrów gęstość spada e razy
    double seaDensity = 0.0;    // kg/m^3 na poziomie 0
    double seaPressure = 0.0;   // względem 1 atm (ciąg silnika zależy od ciśnienia)
};

struct CelestialBody {
    std::string name;
    std::string genitive;       // dopełniacz ("asysta Perły") do komunikatów
    int parent = -1;            // ciało, wokół którego krąży (-1 - gwiazda)
    double mu = 0.0;            // G * masa
    double radius = 0.0;        // poziom 0 (morze)
    double soi = 0.0;           // promień strefy wpływu
    // Orbita POCZĄTKOWA (kołowa, w płaszczyźnie XZ) - potem ciało porusza się w pełnej grawitacji (ephemeris.h), po lekko
    // zmiennej elipsie. Do przybliżeń planisty (Hohmann, okna); prawdziwe położenie: SolarSystem::relativeState.
    double orbitRadius = 0.0;
    double phase0 = 0.0;        // kąt w chwili t = 0
    double angularSpeed = 0.0;  // rad/s na orbicie początkowej
    double maxTerrain = 0.0;    // najwyższe góry (do ostrzeżeń i ograniczeń przyspieszenia czasu)
    Atmosphere atmosphere;
    TerrainKind terrain = TerrainKind::None;
    engine3d::Vec3 color{1.0f, 1.0f, 1.0f};   // kolor na mapie

    [[nodiscard]] double surfaceGravity() const { return mu / (radius * radius); }
    [[nodiscard]] double density(double altitude) const;
    [[nodiscard]] double pressure(double altitude) const;   // w atmosferach
};

// Numery ciał w SolarSystem::bodies.
// Żar (kInner) krąży bliżej gwiazdy niż Modra, Popiół (kInnerMoon) to jego księżyc. Dalej trzy ciała, do których najtaniej leci się
// z asystą grawitacyjną: Iskra (kSpark, tuż przy Zorzy - przez Żar), olbrzym Grom (kGiant) i lodowy Szron (kIce, daleko - przez Grom).
enum BodyIndex { kStar = 0, kHome = 1, kMoon = 2, kTarget = 3, kInner = 4, kInnerMoon = 5, kSpark = 6, kGiant = 7, kIce = 8 };

class Ephemeris;

class SolarSystem {
public:
    SolarSystem();

    [[nodiscard]] const CelestialBody& body(int i) const { return bodies_[static_cast<size_t>(i)]; }
    [[nodiscard]] int count() const { return static_cast<int>(bodies_.size()); }
    [[nodiscard]] const std::vector<CelestialBody>& bodies() const { return bodies_; }

    // Stan ciała względem jego ciała nadrzędnego i względem gwiazdy w chwili t (z efemerydy - ruch w pełnej grawitacji).
    [[nodiscard]] OrbitState relativeState(int i, double t) const;
    [[nodiscard]] OrbitState absoluteState(int i, double t) const;
    // Przeliczenie stanu statku między układami dwóch ciał.
    [[nodiscard]] OrbitState convert(const OrbitState& s, int from, int to, double t) const;

    // Przyspieszenie ciała względem nadrzędnego (z efemerydy; do testów spójności ruchu z siłami).
    [[nodiscard]] DVec3 relativeAcceleration(int i, double t) const;
    // Stany WSZYSTKICH ciał względem gwiazdy naraz (out - count() elementów): każde ciało odczytane z efemerydy raz, a nie po
    // razie dla każdego dziecka (absoluteState sumuje łańcuch rodziców). Rodzic ma zawsze mniejszy numer niż dziecko.
    void absoluteStates(double t, OrbitState* out) const;
    // Efemeryda: liczenie w tle z wyprzedzeniem, pamięć, numer (klucz pamięci podręcznej w gravity.cpp).
    void prefetch(double until) const;
    [[nodiscard]] double ephemerisReadyUntil() const;
    [[nodiscard]] size_t ephemerisBytes() const;
    [[nodiscard]] unsigned long long ephemerisId() const;

private:
    std::vector<CelestialBody> bodies_;
    std::shared_ptr<const Ephemeris> ephemeris_;   // wspólna dla kopii (dane stałe, liczone na żądanie)
};

} // namespace space
