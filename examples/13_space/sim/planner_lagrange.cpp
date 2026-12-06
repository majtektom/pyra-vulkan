// Planista: przelot do punktu Lagrange'a L1 (Modra - Perła) i utrzymanie się w nim (opis punktu w lagrange.h).
//
// Przelot: z niskiej orbity planety elipsa Hohmanna z apocentrum na wysokości L1 - zapłon w takiej chwili, żeby w apocentrum
// statek trafił na L1 (który obiega planetę razem z księżycem). Na stożkowych wybieramy chwilę, potem dopracowanie w pełnym modelu
// (aimAtL1). W L1 drugi zapłon wyrównuje prędkość z punktem: w apocentrum statek jest wolniejszy (ok. 300 m/s) niż L1 (ok. 430 m/s).
//
// Utrzymanie: L1 jest niestabilny, więc co kilkanaście minut mały zapłon, po którym statek wróci do L1 za kwadrans (aimAtL1 na
// krótkim łuku - zadanie dobrze uwarunkowane, wystarczy kilka kroków metody Newtona).
#include <algorithm>
#include <cmath>

#include "sim/gravity.h"
#include "sim/lagrange.h"
#include "sim/planner.h"

namespace space {

namespace {

// Zmiana prędkości w świecie -> składowe węzła (prograde, normalna, radialna) w ramce orbity stanu s.
DVec3 toNodeFrame(const DVec3& dvWorld, const OrbitState& s) {
    const OrbitFrame f = orbitFrame(s);
    return {dot(dvWorld, f.prograde), dot(dvWorld, f.normal), dot(dvWorld, f.radial)};
}

// Układ 3x3 (kolumny c0, c1, c2) wzorami Cramera; false - osobliwy.
bool solve3(const DVec3& c0, const DVec3& c1, const DVec3& c2, const DVec3& b, DVec3& x) {
    const double det = dot(c0, cross(c1, c2));
    const double scale = length(c0) * length(c1) * length(c2);
    if (scale <= 0.0 || std::abs(det) < 1e-12 * scale) return false;
    x = {dot(b, cross(c1, c2)) / det, dot(c0, cross(b, c2)) / det, dot(c0, cross(c1, b)) / det};
    return true;
}

} // namespace

// Zapłon, po którym statek w chwili arriveTime znajdzie się w punkcie L1. Metoda Newtona: chybienie (wektor od L1)
// jako funkcja Δv, jakobian z różnic skończonych (próbne zmiany składowych o 0,05 m/s), rozwiązanie układu 3x3
// wzorami Cramera; do 8 iteracji, aż chybienie < 50 m.
ManeuverNode Planner::aimAtL1(const OrbitState& s, int body, double t, double burnTime, double arriveTime, int moon, const DVec3& guess,
                              bool inPlane, double* missOut) const {
    // Lot do zapłonu (bez strefy - zapłon jest blisko albo w tej samej strefie), potem zapłon dv i lot do chwili przylotu.
    const OrbitState atBurn = propagatePerturbed(system_, body, s, t, burnTime - t);
    auto miss = [&](const DVec3& dv) {
        int b = body;
        OrbitState x = atBurn;
        x.v += nodeDeltaV({burnTime, dv}, x);
        x = flyPerturbed(system_, x, b, burnTime, arriveTime);
        return relativeToL1(system_, x, b, moon, arriveTime).r;
    };
    // Metoda Newtona: jakobian (jak punkt przylotu przesuwa się po zmianie każdej składowej zapłonu) z różnic skończonych.
    // inPlane - tylko prograde i radialna (przelot o pół obiegu: składowa normalna zmienia wtedy płaszczyznę, nie punkt).
    DVec3 dv = guess;
    DVec3 f = miss(dv);
    for (int it = 0; it < 8 && length(f) > 50.0; ++it) {
        constexpr double kProbe = 0.05;
        DVec3 col[3];
        for (int i = 0; i < 3; ++i) {
            DVec3 e = dv;
            (i == 0 ? e.x : i == 1 ? e.y : e.z) += kProbe;
            col[i] = (miss(e) - f) / kProbe;
        }
        DVec3 step;
        if (inPlane) {
            // Dwie niewiadome (x, z): najmniejsze kwadraty 2 x 2.
            const double a = dot(col[0], col[0]), b = dot(col[0], col[2]), c = dot(col[2], col[2]);
            const double r0 = -dot(col[0], f), r2 = -dot(col[2], f), det = a * c - b * b;
            if (std::abs(det) < 1e-12) break;
            step = {(r0 * c - b * r2) / det, 0.0, (a * r2 - b * r0) / det};
        } else if (!solve3(col[0], col[1], col[2], -f, step)) {
            break;
        }
        if (length(step) > 50.0) step = step * (50.0 / length(step));
        // Krok, który nie zbliża do L1, skracamy.
        bool improved = false;
        for (double k = 1.0; k > 0.05; k *= 0.5) {
            const DVec3 fn = miss(dv + step * k);
            if (length(fn) < length(f)) {
                dv += step * k;
                f = fn;
                improved = true;
                break;
            }
        }
        if (!improved) break;
    }
    if (missOut) *missOut = length(f);
    return {burnTime, dv};
}

// Przelot z orbity planety do punktu L1 jej księżyca: elipsa Hohmanna z apocentrum na odległości L1. Chwila zapłonu
// = ta, w której apocentrum wypadnie dokładnie w L1 (zero kąta fazy), potem dopracowanie w pełnym modelu (aimAtL1)
// i drugi zapłon w L1 - wyrównanie prędkości z punktem.
std::optional<HohmannPlan> Planner::toLagrange(const OrbitState& s, int body, double t, int moon, std::string& text) const {
    if (system_.body(moon).parent != body) {
        text = "L1: najpierw orbita planety, wokół której krąży księżyc";
        return std::nullopt;
    }
    const double mu = system_.body(body).mu;
    const double rL1 = length(lagrangeL1(system_, moon, t).r);
    const OrbitElements el = computeElements(s, mu);
    if (!el.closed() || el.apoapsis > 0.6 * rL1) {
        text = "L1: najpierw niska orbita (przelot zaczyna się od Hohmanna)";
        return std::nullopt;
    }
    // Faza: kąt między apocentrum elipsy (naprzeciw punktu zapłonu) a L1 w chwili przylotu - szukamy, kiedy jest zerowy.
    auto phase = [&](double tb, double& ta) {
        const OrbitState at = propagate(s, mu, tb - t);
        const double r1 = length(at.r), a = 0.5 * (r1 + rL1);
        ta = tb + kPi * std::sqrt(a * a * a / mu);
        const DVec3 apo = normalize(at.r) * -1.0, l1 = normalize(lagrangeL1(system_, moon, ta).r);
        const DVec3 n = normalize(cross(at.r, at.v));
        return std::atan2(dot(cross(apo, l1), n), dot(apo, l1));
    };
    const double t0 = t + kLead, span = 3.0 * el.period, step = el.period / 120.0;
    double prevT = t0, ta = 0.0, prev = phase(t0, ta), tb = -1.0;
    for (double x = t0 + step; x <= t0 + span; x += step) {
        const double v = phase(x, ta);
        if (prev * v <= 0.0 && std::abs(v - prev) < 1.0) {   // przejście przez zero (nie skok o 2 pi)
            double lo = prevT, hi = x;
            const bool rising = v > prev;
            for (int k = 0; k < 60; ++k) {
                const double mid = 0.5 * (lo + hi);
                ((phase(mid, ta) < 0.0) == rising ? lo : hi) = mid;
            }
            tb = 0.5 * (lo + hi);
            break;
        }
        prev = v;
        prevT = x;
    }
    if (tb < 0.0) {
        text = "L1: nie znalazłem chwili zapłonu";
        return std::nullopt;
    }
    phase(tb, ta);
    const OrbitState at = propagate(s, mu, tb - t);
    const double r1 = length(at.r);
    HohmannPlan plan;
    plan.first = {tb, {std::sqrt(mu * (2.0 / r1 - 2.0 / (r1 + rL1))) - length(at.v), 0.0, 0.0}};
    // Pełny model: przyciąganie Perły pod koniec przelotu jest silne - zapłon dopracowany tak, żeby w chwili przylotu być w L1.
    double miss = 0.0;
    plan.first = aimAtL1(s, body, t, tb, ta, moon, plan.first.dv, true, &miss);
    // Drugi zapłon: w L1 wyrównać prędkość z punktem (liczone z prawdziwego toru po pierwszym zapłonie).
    int b = body;
    OrbitState x = propagatePerturbed(system_, body, s, t, tb - t);
    x.v += nodeDeltaV(plan.first, x);
    x = flyPerturbed(system_, x, b, tb, ta);
    const OrbitState rel = relativeToL1(system_, x, b, moon, ta);
    plan.second = {ta, toNodeFrame(rel.v * -1.0, x)};
    char line[160];
    std::snprintf(line, sizeof(line), "Przelot do L1: %.0f + %.0f m/s, lot %.0f min (minięcie L1 %.1f km)", length(plan.first.dv), length(plan.second.dv),
                  (ta - tb) / 60.0, miss / 1000.0);
    text = line;
    return plan;
}

// Utrzymanie przy L1: zapłon, po którym statek wróci do punktu za kwadrans. Zgadnięcie: prędkość, która w 900 s
// pokona obecną odległość od L1 (-r/900 - v), dopracowuje aimAtL1.
ManeuverNode Planner::holdL1(const OrbitState& s, int body, double t, int moon, double burnTime) const {
    // Powrót do L1 za kwadrans (krótki łuk) - od zapłonu na wprost do punktu, liczone w pełnym modelu.
    constexpr double kReturn = 900.0;
    const OrbitState atBurn = propagatePerturbed(system_, body, s, t, burnTime - t);
    const OrbitState rel = relativeToL1(system_, atBurn, body, moon, burnTime);
    const DVec3 guess = toNodeFrame(rel.r * (-1.0 / kReturn) - rel.v, atBurn);
    return aimAtL1(s, body, t, burnTime, burnTime + kReturn, moon, guess, false, nullptr);
}

} // namespace space
