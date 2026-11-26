#pragma once
/**
 * vessel.h - rakieta: stopnie, paliwo, silniki, wymiary. Dane i rachunki bez fizyki ciała sztywnego (tę ma flight_sim).
 *
 * Rakieta to stos stopni (od dołu). Pracuje silnik najniższego; gdy skończy się paliwo, stopień odpada. Każdy stopień
 * mniej = mniej masy do rozpędzania. Ile prędkości da się uzyskać, mówi wzór Ciołkowskiego:
 *     dv = Isp * g0 * ln(masa z paliwem / masa bez paliwa).
 *
 * Układ rakiety: oś Y wzdłuż kadłuba (dziób w +Y), y = 0 na dole najniższego stopnia pełnej rakiety.
 */
#include <string>
#include <vector>

#include "sim/dvec3.h"

namespace space {

struct StageDef {
    std::string name;
    double dryMass;        // kg, bez paliwa
    double fuelMass;       // kg
    double thrustVac;      // N w próżni
    double ispVac, ispSea; // s - "sprawność" silnika (w gęstym powietrzu gorsza)
    double gimbalTorque;   // N*m - moment z wychylenia dyszy przy pełnym ciągu
    double rcsTorque;      // N*m - silniczki obrotowe / koła reakcyjne (działają bez ciągu)
    double length;         // m, wysokość stopnia
    double radius;         // m
};

const std::vector<StageDef>& stageDefs();   // 0 - pierwszy (dolny), 1 - drugi, 2 - lądownik

constexpr int kStageCount = 3;
constexpr int kLanderStage = 2;
constexpr int kOrbiterStage = 1;   // drugi stopień - może czekać na orbicie, a lądownik do niego wraca

class Vessel {
public:
    Vessel();

    [[nodiscard]] int activeStage() const { return active_; }
    [[nodiscard]] const StageDef& def(int i) const { return stageDefs()[static_cast<size_t>(i)]; }
    [[nodiscard]] double fuel(int i) const { return fuel_[static_cast<size_t>(i)]; }
    [[nodiscard]] double fuelFraction(int i) const { return fuel(i) / def(i).fuelMass; }
    void setFuel(int i, double kg) { fuel_[static_cast<size_t>(i)] = kg; }
    [[nodiscard]] double mass() const;                       // od aktywnego stopnia w górę
    [[nodiscard]] double stageDeltaV(int i, double pressure) const;   // dv stopnia i (z masą wszystkiego nad nim)
    [[nodiscard]] double totalDeltaV() const;                // próżnia, wszystkie pozostałe stopnie
    [[nodiscard]] double isp(double pressure) const;
    [[nodiscard]] double maxThrust(double pressure) const;
    [[nodiscard]] double availableThrust(double pressure) const { return fuel_[static_cast<size_t>(active_)] > 0.0 ? maxThrust(pressure) : 0.0; }
    // Zużywa paliwo za dt sekund ciągu `thrust` [N]; zwraca ciąg faktyczny (mniejszy, gdy paliwo się skończyło).
    double burn(double thrust, double pressure, double dt);
    [[nodiscard]] double burnTime(double dv, double pressure = 0.0) const;   // czas zapłonu pełnym ciągiem (z odrzucaniem stopni)
    bool dropStage();                                       // false = już tylko lądownik
    // Rozłączenie / zacumowanie drugiego stopnia: paliwo w nim zostaje.
    void undock() { active_ = kLanderStage; }
    void dock() { active_ = kOrbiterStage; }
    // Paliwo silniczków manewrowych (z aktywnego stopnia); false = brak.
    bool useFuel(double kg);

    [[nodiscard]] double stageBase(int i) const;             // wysokość dołu stopnia w układzie pełnej rakiety
    [[nodiscard]] double totalLength() const;

    bool legsDeployed = false;
    bool chuteDeployed = false;
    double throttle = 0.0;

private:
    int active_ = 0;
    std::vector<double> fuel_;
};

} // namespace space
