#pragma once
/**
 * dvec3.h - wektor 3D na liczbach double (DVec3 = engine3d::Vec3T<double> z core/math.h) i działania potrzebne orbitom.
 *
 * Dlaczego double: float ma ok. 7 cyfr znaczących. Przy odległości 40 000 km od gwiazdy (4e7 m) najmniejszy krok
 * floata to 4 METRY - statek skakałby po ekranie. Double ma 16 cyfr (dokładność 1e-8 m), więc WSZYSTKO, co dotyczy
 * orbit, liczymy w double. Silnik fizyki i renderer pracują na floatach, ale tylko blisko statku (kilkaset metrów),
 * względem ruchomego początku układu (patrz flight_sim.h).
 */
#include <cmath>

#include "core/math.h"

namespace space {

// Ten sam szablon wektora co w silniku (core/math.h): operatory, dot, cross, length, normalize, lerp są tam.
using engine3d::DVec3;
using engine3d::Vec3T;

// Składowa v prostopadła do jednostkowego n.
inline DVec3 rejectFrom(const DVec3& v, const DVec3& n) { return v - n * dot(v, n); }

// Obrót v wokół jednostkowej osi o kąt (wzór Rodriguesa).
inline DVec3 rotateAround(const DVec3& v, const DVec3& axis, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.0 - c));
}

// Skróty dla engine3d::vec3Cast - zamiana precyzji zawsze jawna (double -> float gubi cyfry).
inline engine3d::Vec3 toFloat(const DVec3& v) { return engine3d::vec3Cast<float>(v); }
inline DVec3 toDouble(const engine3d::Vec3& v) { return engine3d::vec3Cast<double>(v); }

constexpr double kPi = 3.14159265358979323846;
constexpr double kG0 = 9.80665;   // przyspieszenie ziemskie - definicja impulsu właściwego silnika (Isp)

} // namespace space
