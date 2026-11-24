#pragma once
/**
 * compound_shape.h - kształt złożony z kilku prostszych (ShapeType::Compound).
 *
 * Stół = blat (pudło) + 4 nogi (pudła), młotek = trzonek (kapsuła) + obuch (pudło), hantla = drążek +
 * dwie kule, litera L = dwa pudła. Każda część ma własny kształt, położenie i obrót w układzie bryły;
 * fizyka traktuje całość jak jedno ciało sztywne.
 *
 * Masa przy jednakowej gęstości: masa części proporcjonalna do jej objętości, środek masy całości to
 * średnia ważona środków części, a bezwładność - suma bezwładności części obróconych do układu bryły
 * plus "przesunięcie osi" (twierdzenie Steinera: m * d^2 dla części odsuniętej o d od środka masy).
 * Części przesuwamy tak, by środek masy był w (0, 0, 0) - jak w otoczce wypukłej (centerOffset).
 *
 * Kolizje: każda część osobno (ze swoim kształtem); kontakty części to osobne manifoldy jednej pary ciał
 * - stół stoi na 4 nogach, każda noga ma własne punkty podparcia. Części nie mogą być siatką trójkątów
 * ani kolejnym kształtem złożonym.
 */
#include <memory>
#include <vector>

#include "physics/physics_types.h"

namespace engine3d::physics {

class CompoundShape {
public:
    struct Child {
        Shape shape;
        Vec3 position{};                                   // w układzie bryły (po przesunięciu środka masy)
        Quaternion orientation{0.0f, 0.0f, 0.0f, 1.0f};
    };

    // nullptr, gdy brak części albo część jest siatką / kształtem złożonym. Pozycje części są przesunięte
    // o -centerOffset() (środek masy w zerze) - ciało stawiamy w "środek modelu + centerOffset()".
    static std::shared_ptr<const CompoundShape> create(std::vector<Child> children);

    [[nodiscard]] const std::vector<Child>& children() const { return children_; }
    [[nodiscard]] const Vec3& centerOffset() const { return centerOffset_; }
    [[nodiscard]] float volume() const { return volume_; }
    [[nodiscard]] const Vec3& inertiaPerMass() const { return inertiaPerMass_; }
    [[nodiscard]] float thinnest() const { return thinnest_; }   // najcieńsza część (CCD, rzuty)

private:
    std::vector<Child> children_;
    Vec3 centerOffset_{};
    float volume_ = 0.0f;
    Vec3 inertiaPerMass_{};
    float thinnest_ = 0.0f;
};

// Objętość i bezwładność na jednostkę masy (w osiach kształtu) kształtu wypukłego: kula, kapsuła, pudło,
// otoczka. Wspólne dla PhysicsWorld (masa ciała) i CompoundShape (masa części).
float convexVolume(const Shape& s);
Vec3 convexInertiaPerMass(const Shape& s);

} // namespace engine3d::physics
