#pragma once
/**
 * vehicle.h - pojazd na promieniach ("raycast vehicle"): samochód, łazik, wózek.
 *
 * Nadwozie to zwykłe ciało dynamiczne (np. pudło albo kształt złożony). Koła NIE są ciałami - każde koło to
 * promień puszczony z punktu mocowania zawieszenia w dół (wzdłuż osi "w górę" nadwozia, odwrotnie):
 *
 *   1. Zawieszenie: promień trafił ziemię w odległości d -> sprężyna jest ściśnięta o
 *      x = długość spoczynkowa - (d - promień koła). Siła F = k * x - c * v (sprężyna + tłumik, v - prędkość
 *      ściskania), przyłożona do nadwozia w punkcie styku. Bez styku koło wisi (siła 0).
 *   2. Opona: w punkcie styku liczymy prędkość nadwozia i rozkładamy ją na kierunek jazdy koła (obrócony
 *      o kąt skrętu) i kierunek boczny. Siła boczna gasi poślizg w bok (dlatego auto skręca, a nie sunie
 *      prosto), siła wzdłużna to napęd silnika albo hamulec. Obie razem nie mogą przekroczyć "koła tarcia"
 *      mu * F_zawieszenia - mocniej dociśnięte koło ma więcej przyczepności; za duży gaz albo skręt = poślizg.
 *   3. Przechył: siła boczna przyłożona nisko (w punkcie styku) przewraca auto w zakręcie. rollInfluence < 1
 *      podnosi punkt jej przyłożenia w stronę środka masy (sztuczka wszystkich gier wyścigowych).
 *
 * Użycie: Vehicle v(world, nadwozie, opis, koła); co klatkę v.setInput(...); v.update(world, dt) PRZED
 * world.step(dt). Siły trwają przez cały krok fizyki (wszystkie podkroki). Do rysowania kół:
 * wheelTransform(i) - położenie (z ugięciem zawieszenia) i obrót (skręt + toczenie).
 */
#include <vector>

#include "physics/physics_world.h"

namespace engine3d::physics {

struct WheelDesc {
    Vec3 attach{};              // punkt mocowania zawieszenia w układzie nadwozia (górny koniec sprężyny)
    float restLength = 0.4f;    // długość sprężyny bez obciążenia
    float radius = 0.4f;
    bool steer = false;         // koło skrętne (przednie)
    bool drive = false;         // napędzane
    bool handbrake = false;     // hamulec ręczny (zwykle tylne)
};

struct VehicleDesc {
    float suspensionStiffness = 40000.0f;   // k [N/m] na koło
    float suspensionDamping = 3500.0f;      // c [N*s/m]
    float maxSuspensionForce = 30000.0f;
    float grip = 1.2f;                      // współczynnik tarcia opony (koło tarcia mu * F)
    float engineForce = 6000.0f;            // siła napędu (dzielona między koła napędzane)
    float brakeForce = 9000.0f;             // siła hamowania (wszystkie koła)
    float handbrakeForce = 6000.0f;
    float rollingResistance = 0.015f;       // opór toczenia (część docisku)
    float maxSteerAngle = 0.6f;             // rad
    float rollInfluence = 0.3f;             // 1 = siła boczna w punkcie styku (łatwo się przewraca), 0 = na wysokości środka masy
    Vec3 forwardAxis{0.0f, 0.0f, 1.0f};     // przód nadwozia (układ nadwozia)
    Vec3 upAxis{0.0f, 1.0f, 0.0f};
    uint32_t groundMask = ~0u;              // warstwy, po których jeżdżą koła
};

struct WheelState {
    bool contact = false;
    float compression = 0.0f;   // ugięcie sprężyny (0 - rozciągnięta)
    float suspensionForce = 0.0f;
    Vec3 contactPoint{}, contactNormal{0.0f, 1.0f, 0.0f};
    BodyId groundBody = kInvalidBody;
    float steerAngle = 0.0f;
    float spinAngle = 0.0f;     // obrót koła wokół osi (rysowanie)
    float spinSpeed = 0.0f;     // rad/s
    bool skidding = false;      // siła opony obcięta kołem tarcia (poślizg - pisk opon, ślady)
};

class Vehicle {
public:
    Vehicle() = default;
    Vehicle(BodyId chassis, const VehicleDesc& desc, std::vector<WheelDesc> wheels);

    // throttle -1..1 (wstecz..przód), steer -1..1 (prawo..lewo), brake 0..1, handbrake.
    void setInput(float throttle, float steer, float brake, bool handbrake);
    // Promienie kół, siły zawieszenia i opon na nadwozie. Wołać przed world.step(dt).
    void update(PhysicsWorld& world, float dt);

    [[nodiscard]] BodyId chassis() const { return chassis_; }
    [[nodiscard]] int wheelCount() const { return static_cast<int>(wheels_.size()); }
    [[nodiscard]] const WheelDesc& wheelDesc(int i) const { return wheels_[i]; }
    [[nodiscard]] const WheelState& wheel(int i) const { return state_[i]; }
    // Środek koła w świecie i jego obrót (oś koła = oś X nadwozia; skręt wokół "w górę", toczenie wokół osi).
    void wheelTransform(const PhysicsWorld& world, int i, Vec3& position, Quaternion& orientation) const;
    // Prędkość wzdłuż przodu nadwozia (m/s, ujemna - wstecz).
    [[nodiscard]] float forwardSpeed(const PhysicsWorld& world) const;
    [[nodiscard]] int wheelsOnGround() const;

private:
    BodyId chassis_ = kInvalidBody;
    VehicleDesc desc_;
    std::vector<WheelDesc> wheels_;
    std::vector<WheelState> state_;
    float throttle_ = 0.0f, steer_ = 0.0f, brake_ = 0.0f;
    bool handbrake_ = false;
};

} // namespace engine3d::physics
