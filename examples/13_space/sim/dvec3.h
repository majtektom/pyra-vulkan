#pragma once
/**
 * dvec3.h - wektor 3D na liczbach double.
 *
 * Dlaczego double: float ma ok. 7 cyfr znaczących. Przy odległości 40 000 km od gwiazdy (4e7 m) najmniejszy krok
 * floata to 4 METRY - statek skakałby po ekranie. Double ma 16 cyfr (dokładność 1e-8 m), więc WSZYSTKO, co dotyczy
 * orbit, liczymy w double. Silnik fizyki i renderer pracują na floatach, ale tylko blisko statku (kilkaset metrów),
 * względem ruchomego początku układu (patrz flight_sim.h).
 */
#include <cmath>

#include "core/math.h"

namespace space {

struct DVec3 {
    double x = 0.0, y = 0.0, z = 0.0;

    DVec3 operator+(const DVec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    DVec3 operator-(const DVec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    DVec3 operator-() const { return {-x, -y, -z}; }
    DVec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    DVec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    DVec3& operator+=(const DVec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    DVec3& operator-=(const DVec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    DVec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
};

inline DVec3 operator*(double s, const DVec3& v) { return v * s; }
inline double dot(const DVec3& a, const DVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline DVec3 cross(const DVec3& a, const DVec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double lengthSq(const DVec3& v) { return dot(v, v); }
inline double length(const DVec3& v) { return std::sqrt(dot(v, v)); }
inline DVec3 normalize(const DVec3& v) {
    const double l = length(v);
    return l > 0.0 ? v / l : DVec3{};
}
inline DVec3 lerp(const DVec3& a, const DVec3& b, double t) { return a + (b - a) * t; }

// Składowa v prostopadła do jednostkowego n.
inline DVec3 rejectFrom(const DVec3& v, const DVec3& n) { return v - n * dot(v, n); }

// Obrót v wokół jednostkowej osi o kąt (wzór Rodriguesa).
inline DVec3 rotateAround(const DVec3& v, const DVec3& axis, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.0 - c));
}

inline engine3d::Vec3 toFloat(const DVec3& v) {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}
inline DVec3 toDouble(const engine3d::Vec3& v) { return {v.x, v.y, v.z}; }

constexpr double kPi = 3.14159265358979323846;
constexpr double kG0 = 9.80665;   // przyspieszenie ziemskie - definicja impulsu właściwego silnika (Isp)

} // namespace space
