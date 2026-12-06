#pragma once
/**
 * heating.h - nagrzewanie przy wejściu w atmosferę (bez grafiki i fizyki ciała sztywnego - same wzory).
 *
 * Statek wpadający w atmosferę z prędkością kilku km/s spręża powietrze przed sobą; sprężony gaz jest gorący i oddaje
 * ciepło poszyciu. Strumień ciepła w punkcie czołowym (wzór Suttona-Gravesa):
 *     q = k * sqrt(gęstość / promień_czoła) * v^3          [W/m^2],  k = 1,74e-4 (powietrze)
 *  - v^3: dwa razy szybciej = 8 razy goręcej - dlatego powrót prosto z Księżyca czy planet jest groźniejszy niż z orbity,
 *  - sqrt(1 / promień): tępe dno (duży promień) grzeje się słabiej niż ostry dziób - kapsuły wchodzą dnem do przodu.
 *
 * Dwie strony statku - dno i dziób z bokami - to osobne "bryłki" o pojemności cieplnej C [J/(m^2 K)]: każdą ogrzewa
 * jej część strumienia (zależnie od ustawienia statku względem lotu), chłodzi promieniowanie (prawo Stefana-Boltzmanna:
 * emisyjność * sigma * T^4). Bez innych strat temperatura dąży do równowagi T = (q / (emisyjność * sigma))^(1/4).
 * Mała pojemność (cienkie poszycie) sprawia, że temperatura szybko nadąża za strumieniem.
 *
 * Osłona ablacyjna (na dnie lądownika): gdy dno jest od strony przepływu i ma jeszcze materiał, temperatura nie
 * przekracza progu ablacji - nadmiar ciepła zużywa (odparowuje) osłonę. Osłona ma ograniczony zapas: strome i szybkie
 * wejście potrafi ją wyczerpać, a wtedy dno grzeje się jak zwykłe poszycie. Dziób (lot przodem) osłony nie ma.
 * Poszycie powyżej kHullLimit - statek się rozpada.
 *
 * Liczby dobrane do zmniejszonego układu (orbita Modrej ok. 1,25 km/s, powrót z planet 2-3 km/s): zwykłe zejście z
 * orbity jest bezpieczne nawet dziobem (ok. 1000 K), a bezpośredni powrót z dużą prędkością wymaga dna (2,8 km/s
 * dziobem - spłonięcie, dnem - 12% osłony) i łagodnego kąta wejścia. Pomiary: test heatingTests (tests/space_tests.cpp).
 */
#include <algorithm>
#include <cmath>

namespace space {

namespace heat {
constexpr double kSuttonGraves = 1.7415e-4;     // stała Suttona-Gravesa dla powietrza (SI)
constexpr double kStefanBoltzmann = 5.670e-8;    // W/(m^2 K^4)
constexpr double kEmissivity = 0.8;
constexpr double kAmbient = 250.0;               // temperatura otoczenia / startowa [K]
constexpr double kCapacity = 3.0e3;              // pojemność cieplna poszycia [J/(m^2 K)] (cienka blacha, ok. 3 kg/m^2)
constexpr double kAblationTemp = 1150.0;         // osłona ablacyjna trzyma tę temperaturę, dopóki ma materiał [K]
constexpr double kAblatorEnergy = 5.0e6;         // ile ciepła [J/m^2] pochłonie cała osłona
constexpr double kHullLimit = 1600.0;            // poszycie rozpada się powyżej [K]
constexpr double kWarnFraction = 0.8;            // ostrzeżenie przy 80% granicy
}

// Strumień ciepła w punkcie czołowym [W/m^2].
[[nodiscard]] inline double stagnationHeatFlux(double density, double speed, double noseRadius) {
    if (density <= 0.0 || speed <= 0.0) return 0.0;
    return heat::kSuttonGraves * std::sqrt(density / std::max(noseRadius, 0.05)) * speed * speed * speed;
}

// Temperatura równowagi (ogrzewanie = promieniowanie) dla strumienia q.
[[nodiscard]] inline double equilibriumTemperature(double q) {
    return std::pow(std::max(q, 0.0) / (heat::kEmissivity * heat::kStefanBoltzmann) + std::pow(heat::kAmbient, 4.0), 0.25);
}

// Promienie czoła [m] dla promienia kadłuba r: tępe dno lądownika (ok. 2 r) i zaokrąglony dziób (ok. 0,35 r).
[[nodiscard]] inline double bottomNoseRadius(double hullRadius) { return 2.0 * hullRadius; }
[[nodiscard]] inline double pointedNoseRadius(double hullRadius) { return 0.35 * hullRadius; }

// Stan poszycia (część stanu lotu - zapis, szybki zapis): dwie strony statku grzeją się osobno.
struct HeatState {
    double bottom = heat::kAmbient;   // dno (silniki + osłona ablacyjna) [K]
    double nose = heat::kAmbient;     // dziób i boki kadłuba [K]
    double shield = 1.0;              // zapas osłony ablacyjnej dna 0..1
    double flux = 0.0;                // ostatni największy strumień ciepła [W/m^2] (HUD)

    [[nodiscard]] double hottest() const { return std::max(bottom, nose); }
};

// Temperatura jednej strony po kroku h: ogrzewanie q, chłodzenie promieniowaniem; z osłoną (ablator != nullptr)
// temperatura stoi na progu ablacji, a nadmiar ciepła zużywa osłonę.
inline void heatSide(double& t, double q, double* ablator, double h) {
    using namespace heat;
    const double net = q - kEmissivity * kStefanBoltzmann * (std::pow(t, 4.0) - std::pow(kAmbient, 4.0));
    if (ablator && *ablator > 0.0 && t >= kAblationTemp && net > 0.0) {
        *ablator = std::max(0.0, *ablator - net * h / kAblatorEnergy);
        t = kAblationTemp;
        return;
    }
    t = std::max(kAmbient, t + net * h / kCapacity);
    if (ablator && *ablator > 0.0) t = std::min(t, kAblationTemp);
}

// Jeden krok dt. cosAngle = cos kąta między dziobem a kierunkiem lotu (1 - lot dziobem, -1 - dnem do przodu).
// Dno dostaje strumień przy locie tyłem, dziób przy locie przodem, boki połowę strumienia przy locie bokiem.
[[nodiscard]] inline HeatState stepHeat(HeatState s, double density, double speed, double hullRadius, double cosAngle, double dt) {
    const double sinAngle = std::sqrt(std::max(0.0, 1.0 - cosAngle * cosAngle));
    const double qBottom = stagnationHeatFlux(density, speed, bottomNoseRadius(hullRadius)) * std::max(0.0, -cosAngle);
    const double qNose = stagnationHeatFlux(density, speed, pointedNoseRadius(hullRadius)) *
                         (std::max(0.0, cosAngle) + 0.5 * sinAngle);
    s.flux = std::max(qBottom, qNose);
    // Promieniowanie T^4 przy dużym kroku potrafi "przestrzelić" - krok dzielony, gdy strumień jest duży.
    const int parts = std::clamp(static_cast<int>(std::ceil(dt * std::max(s.flux, 2.0e5) / (heat::kCapacity * 20.0))), 1, 64);
    const double h = dt / parts;
    for (int i = 0; i < parts; ++i) {
        heatSide(s.bottom, qBottom, &s.shield, h);
        heatSide(s.nose, qNose, nullptr, h);
    }
    return s;
}

// Ułamek granicy wytrzymałości poszycia (1 = rozpad) - dla gorętszej strony.
[[nodiscard]] inline double heatFraction(const HeatState& s) {
    return (s.hottest() - heat::kAmbient) / (heat::kHullLimit - heat::kAmbient);
}

} // namespace space
