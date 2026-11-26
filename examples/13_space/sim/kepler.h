#pragma once
/**
 * kepler.h - ruch dwóch ciał: orbity, propagacja w czasie, elementy orbity, zagadnienie Lamberta.
 *
 * Statek w polu jednej planety porusza się po krzywej stożkowej (okrąg, elipsa, parabola, hiperbola). Znając położenie
 * i prędkość w jednej chwili, położenie w dowolnej innej chwili liczymy WZOREM - bez całkowania krok po kroku.
 * Dzięki temu przyspieszenie czasu x100 000 nie psuje orbity, a tor na mapie jest dokładnie tym, którym statek poleci.
 *
 * Wszystkie wektory są względem środka ciała centralnego, w nieobracającym się układzie (oś Y - "północ").
 */
#include "sim/dvec3.h"

namespace space {

struct OrbitState {
    DVec3 r{};   // położenie [m]
    DVec3 v{};   // prędkość [m/s]
};

// Elementy orbity policzone ze stanu (do HUD, mapy i planowania).
struct OrbitElements {
    double mu = 0.0;
    double energy = 0.0;       // energia właściwa: < 0 elipsa, >= 0 ucieczka
    double a = 0.0;            // półoś wielka (hiperbola: ujemna)
    double e = 0.0;            // mimośród: 0 okrąg, < 1 elipsa, > 1 hiperbola
    double p = 0.0;            // parametr (półszerokość w ognisku)
    double periapsis = 0.0;    // najmniejsza odległość od środka
    double apoapsis = 0.0;     // największa odległość (hiperbola: nieskończoność)
    double period = 0.0;       // okres obiegu (elipsa)
    double inclination = 0.0;  // nachylenie do płaszczyzny XZ (równika) [rad]: 0 - z obiegiem planet, 90° - biegunowa, 180° - wsteczna
    DVec3 ascendingNode{};     // kierunek na węzeł wstępujący (tu statek przechodzi przez równik na północ); zero przy orbicie równikowej
    double trueAnomaly = 0.0;  // kąt od perycentrum, (-pi, pi]
    double meanMotion = 0.0;
    double timeToPeriapsis = 0.0;   // elipsa: następne przejście; hiperbola: < 0 po przejściu
    double timeToApoapsis = 0.0;
    DVec3 h{};                 // moment pędu (normalna płaszczyzny)
    DVec3 eDir{};              // kierunek na perycentrum
    DVec3 qDir{};              // prostopadły w płaszczyźnie, w stronę ruchu
    [[nodiscard]] bool closed() const { return e < 1.0; }
};

OrbitElements computeElements(const OrbitState& s, double mu);

// Stan po czasie dt (może być ujemny) - metoda zmiennych uniwersalnych, jeden kod na elipsę i hiperbolę.
OrbitState propagate(const OrbitState& s, double mu, double dt);

// Punkt orbity dla anomalii prawdziwej nu.
OrbitState stateAtTrueAnomaly(const OrbitElements& el, double nu);
// Czas od perycentrum do anomalii prawdziwej nu (elipsa: w zakresie (-T/2, T/2]).
double timeFromPeriapsis(const OrbitElements& el, double nu);
// Czas (od chwili stanu) do najbliższego przejścia przez promień r; outgoing - oddalając się. < 0 = nie przecina.
double timeToRadius(const OrbitState& s, double mu, double radius, bool outgoing);

// Zagadnienie Lamberta: jaką prędkością wystartować z r1, żeby po czasie tof być w r2 (ruch zgodny z normalną n).
// Zwraca false, gdy nie ma rozwiązania. v1 - prędkość na starcie, v2 - na mecie.
bool solveLambert(const DVec3& r1, const DVec3& r2, double tof, double mu, const DVec3& n, DVec3& v1, DVec3& v2);

// Ramka orbitalna w punkcie: prograde (kierunek lotu), normal (moment pędu), radial (od planety, prostopadle do ruchu).
struct OrbitFrame {
    DVec3 prograde, normal, radial;
};
OrbitFrame orbitFrame(const OrbitState& s);

} // namespace space
