#pragma once
/**
 * lagrange.h - punkt Lagrange'a L1 między planetą a jej księżycem (Modra - Perła).
 *
 * Patrząc z układu obracającego się razem z księżycem, na statek działają trzy siły: przyciąganie planety, przyciąganie księżyca
 * i siła odśrodkowa. Na linii planeta - księżyc jest miejsce, gdzie się równoważą: L1, między ciałami, bliżej księżyca. Statek,
 * który tam stoi i obiega planetę RAZEM z księżycem (z tym samym okresem), zostaje w tym samym miejscu względem obu ciał.
 *
 * Warunek równowagi w odległości x od planety (R - odległość księżyca, w - prędkość kątowa jego obiegu):
 *     mu_planety / x^2  -  mu_księżyca / (R - x)^2  +  mu_księżyca / R^2  =  w^2 x,   w^2 = (mu_planety + mu_księżyca) / R^3
 * (przyciąganie planety ku niej, przyciąganie księżyca od niej, a ich różnica daje dokładnie przyspieszenie dośrodkowe obiegu
 * z prędkością kątową księżyca; trzeci wyraz - liczymy względem planety, którą księżyc też ciągnie do siebie).
 * x / R zależy tylko od stosunku mas. Modra - Perła: L1 ok. 150 km od Perły.
 *
 * L1 jest NIESTABILNY (siodło): wzdłuż linii ciał każde odchylenie rośnie - statek po chwili "spada" w stronę planety albo
 * księżyca. Utrzymanie się tam wymaga małych korekt (w grze ok. 1 m/s na kilkanaście minut).
 * W pełnej grawitacji gry (gravity.h) punkt lekko przesuwa też pływ gwiazdy, a orbita Perły jest lekko eliptyczna - stąd powolny
 * dryf nawet z idealnego startu.
 */
#include "sim/bodies.h"

namespace space {

// Położenie i prędkość punktu L1 między księżycem `moon` a jego planetą, względem PLANETY, w chwili t.
[[nodiscard]] OrbitState lagrangeL1(const SolarSystem& system, int moon, double t);

// Stan statku (body - jego ciało odniesienia) względem L1: różnica położeń i prędkości w układzie planety.
[[nodiscard]] OrbitState relativeToL1(const SolarSystem& system, const OrbitState& ship, int body, int moon, double t);

} // namespace space
