#pragma once
// Zapis lotu na dysk: najważniejszy stan lotu (gdzie jest statek, jak leci, ile ma paliwa, plan manewrów, stopień na orbicie)
// jako zwykłe liczby, z których FlightSim::restore buduje świat fizyki od nowa.
//
// Szybki zapis F5 w pamięci kopiuje cały FlightSim (razem z fizyką). Na dysk tak się nie da - świat fizyki to wskaźniki i
// tysiące liczb - więc zapisujemy tylko to, z czego da się go odtworzyć: stan statku i stopni. Odłamki i odrzucone stopnie
// lecące obok nie są zapisywane (po wczytaniu ich nie ma), a stojąca na ziemi rakieta po wczytaniu chwilę "osiada" na nogach.
#include <string>
#include <vector>

#include "sim/dvec3.h"
#include "sim/kepler.h"
#include "sim/trajectory.h"

namespace space {

using engine3d::Quaternion;
using engine3d::Vec3;

struct FlightRecord {
    static constexpr int kVersion = 1;
    double time = 0.0;               // czas lotu [s] - chwila ostatniego kroku fizyki
    double pending = 0.0;            // czas czekający na następny krok fizyki (1/60 s) - bez niego tor przesuwa się o ułamek kroku
    int refBody = 0;                 // wokół czego leci statek
    int targetBody = 0;
    bool launched = false, landed = false;
    bool surfaceMode = false;        // bańka przy ziemi (grawitacja w fizyce), inaczej swobodny spadek
    OrbitState ship{};               // środek masy statku względem refBody
    Quaternion orientation{};
    Vec3 angularVelocity{};
    // Rakieta
    int activeStage = 0;
    std::vector<double> fuel;        // kg, dla każdego stopnia
    bool legs = false, chute = false;
    // Nagrzewanie (heating.h): temperatury dna i dziobu [K], zapas osłony 0..1 (starsze zapisy - wartości startowe).
    double heatBottom = 250.0, heatNose = 250.0, heatShield = 1.0;
    // Sterowanie
    double throttle = 0.0;
    int sas = 0;                     // SasMode
    bool relative = false;
    std::vector<ManeuverNode> nodes;
    // Drugi stopień czekający na orbicie
    bool parked = false;
    int parkedBody = 0;
    OrbitState parkedOrbit{};        // w chwili `time`
    Quaternion parkedOrientation{};
    bool parkedArmed = false;
};

// JSON (nlohmann) jako tekst - aplikacja dokłada do niego własne pola (misja, cele).
std::string flightRecordToJson(const FlightRecord& r);
// false, gdy tekst nie jest zapisem lotu albo pochodzi z innej wersji.
bool flightRecordFromJson(const std::string& text, FlightRecord& out);

} // namespace space
