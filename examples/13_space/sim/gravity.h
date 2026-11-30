#pragma once
/**
 * gravity.h - grawitacja WSZYSTKICH ciał naraz, liczona metodą Encke'a (zaburzenia orbity Keplera).
 *
 * PROBLEM. Strefy wpływu (bodies.h) to przybliżenie: w strefie Modrej liczy się tylko Modra, choć Perła i Zorza też
 * przyciągają statek. Przy granicy strefy Perły przyciąganie Modrej jest prawie tak silne jak samej Perły (tak zresztą
 * definiuje się promień strefy), więc tor "na stożkowych" różni się tam od prawdziwego o kilometry.
 *
 * METODA ENCKE'A (1857, orbity komet). Ruch statku rozkładamy na dwie części:
 *   1. orbitę odniesienia - stożkową wokół jednego ciała (tego ze strefy wpływu). Liczymy ją WZOREM Keplera, dokładnie,
 *      niezależnie od długości kroku;
 *   2. małą odchyłkę od niej (dr, dv), którą powodują pozostałe ciała. Tylko ją całkujemy krok po kroku (Runge-Kutta 4).
 * Odchyłka jest tysiące razy mniejsza niż sam ruch, więc błąd całkowania też jest tysiące razy mniejszy niż przy
 * całkowaniu całej orbity, a kroki mogą być długie (sekundy przy planecie, kwadranse w drodze między planetami).
 * Po każdym kroku orbitę odniesienia zakładamy od nowa z bieżącego stanu ("rektyfikacja") - odchyłka zawsze startuje
 * od zera, a stan statku pozostaje zwykłym OrbitState (zapis gry, mapa, autopilot się nie zmieniają).
 *
 * UKŁAD ODNIESIENIA. Liczymy względem środka ciała `ref`, który sam przyspiesza. Dlatego zaburzenie to suma przyciągań
 * innych ciał MINUS ich przyciąganie w środku ciała odniesienia (wyraz "pośredni"). Zostają siły pływowe: gwiazda
 * przyciąga i statek, i Modrą prawie tak samo, liczy się tylko różnica.
 *
 * PEŁNA GRAWITACJA CIAŁ. Planety, księżyce i gwiazda też się przyciągają nawzajem (efemeryda, ephemeris.h) - dokładnie tymi
 * samymi siłami, które liczy wyraz pośredni. Dlatego ruch statku nie zależy od wyboru układu: na granicy strefy wpływu zmienia
 * się tylko ciało odniesienia, a przyspieszenie zostaje to samo (dawniej, z planetami na okręgach, skakało o 2-11%).
 * Inne metody i dlaczego ich tu nie używamy: doc/01_fizyka_orbitalna.md, rozdział 1.18.
 */
#include "sim/bodies.h"

namespace space {

// Przyspieszenie zaburzające statek w punkcie r (względem środka `ref`) w chwili t: przyciąganie pozostałych ciał minus
// przyspieszenie ciała `ref`. Bez głównego przyciągania -mu*r/|r|^3 (to liczy wzór Keplera).
[[nodiscard]] DVec3 perturbingAcceleration(const SolarSystem& system, int ref, const DVec3& r, double t);

// Całe przyspieszenie grawitacyjne w układzie `ref` (główne + zaburzenia, gdy włączone) - np. do grawitacji przy ziemi.
[[nodiscard]] DVec3 gravityAcceleration(const SolarSystem& system, int ref, const DVec3& r, double t);

// Najdłuższy krok, przy którym jeden krok Encke'a jest dokładny: ułamek czasu obiegu wokół `ref` i czasu, w jakim
// zmienia się przyciąganie bliskich ciał (zbliżanie się do planety skraca krok).
[[nodiscard]] double enckeStepSize(const SolarSystem& system, int ref, const OrbitState& s, double t);

// Jeden krok długości h (nie dłuższy niż enckeStepSize): stożkowa wzorem + odchyłka metodą Rungego-Kutty 4.
[[nodiscard]] OrbitState enckeStep(const SolarSystem& system, int ref, const OrbitState& s, double t, double h);

// Ruch przez czas dt >= 0, podzielony na kroki enckeStepSize. Bez zmiany strefy wpływu - to sprawdza wywołujący.
[[nodiscard]] OrbitState propagatePerturbed(const SolarSystem& system, int ref, const OrbitState& s, double t, double dt);

// Lot zaburzony od chwili t do tEnd przez strefy wpływu: body - na wejściu ciało stanu s, na wyjściu ciało wyniku
// (strefy jak w FlightSim::checkSoi). Bez sprawdzania zderzeń - do planowania (Planner::refine).
[[nodiscard]] OrbitState flyPerturbed(const SolarSystem& system, const OrbitState& s, int& body, double t, double tEnd);

} // namespace space
