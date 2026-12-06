// Prognoza toru ze wszystkimi ciałami (metoda Encke'a, gravity.h). Wynik ma tę samą postać co prognoza stożkowa - lista odcinków
// z chwilami i zdarzeniami - więc mapa, HUD i autopilot nie muszą wiedzieć, jak go policzono.
//
// Odcinek toru zaburzonego to nie jedna stożkowa, tylko GĘSTE PRÓBKI: stan (t, r, v) po każdym kroku Encke'a. Między próbkami
// TrajectorySegment::at() interpoluje wielomianem Hermite'a (zna położenie i prędkość na obu końcach) - przy kroku ok. 1/125 obiegu
// błąd to milimetry. Wcześniej tor dzielony był na setki krótkich stożkowych (odcinki "Continue" z poprawką końca): lot Grom -
// Szron miał ich ponad 300, a szukanie zbliżenia po nich - setki tysięcy rozwiązań równania Keplera.
#include <algorithm>
#include <cmath>

#include "sim/gravity.h"
#include "sim/trajectory.h"

namespace space {

namespace {

constexpr int kMaxSteps = 60000;   // bezpiecznik: tyle kroków Encke'a na jedną prognozę

// Nowy odcinek toru wokół ciała: stan i chwila początku, orbita chwilowa (do podpisów) i pierwsza próbka.
TrajectorySegment beginSegment(const SolarSystem& system, const OrbitState& s, int body, double t) {
    TrajectorySegment seg;
    seg.body = body;
    seg.tStart = seg.tEnd = t;
    seg.start = s;
    seg.elements = computeElements(s, system.body(body).mu);   // orbita chwilowa na początku (podpisy, rysowanie orbity w kółko)
    seg.samples.push_back({t, s.r, s.v});
    return seg;
}

// Zamyka odcinek: chwila końca i powód (zapłon, zmiana strefy, uderzenie...).
void closeSegment(TrajectorySegment& seg, double t, SegmentEnd end) {
    seg.tEnd = t;
    seg.end = end;
}

// Do kiedy liczyć tor wokół ciała bez zdarzeń: orbita zamknięta - półtora obiegu (dzieci się przesuwają, spotkanie może
// wypaść dalej niż za jeden), otwarta - do horyzontu (wokół gwiazdy loty trwają dłużej - Szron po nieidealnym przelocie
// obok Gromu - ponad 2e6 s).
double legEnd(const SolarSystem& system, const TrajectorySegment& seg) {
    const double horizon = system.body(seg.body).parent < 0 ? 4.0e6 : 4.0e5;
    return seg.tStart + (seg.elements.closed() ? std::min(horizon, seg.elements.period * 1.5) : horizon);
}

} // namespace

// Prognoza toru w pełnej grawitacji: krokami metody Encke'a (stożkowa + odchyłka) od zdarzenia do zdarzenia - zapłon,
// wyjście ze strefy, wejście w strefę dziecka, uderzenie. Chwilę zdarzenia w kroku zawęża bisekcja; każdy odcinek
// trzyma próbki z każdego kroku (do rysowania i at(t)).
std::vector<TrajectorySegment> TrajectoryPredictor::predictPerturbed(const OrbitState& s0, int body0, double t0,
                                                                     const std::vector<ManeuverNode>& nodes, int maxSegments) const {
    std::vector<TrajectorySegment> out;
    OrbitState s = s0;
    int body = body0;
    double t = t0;
    size_t node = 0;
    while (node < nodes.size() && nodes[node].time < t) ++node;

    // Zdarzenie w stanie x: zderzenie, wyjście ze strefy, wejście w strefę dziecka (z tym samym zapasem co FlightSim::checkSoi).
    auto eventAt = [&](const OrbitState& x, double tx, int& next) {
        const CelestialBody& b = system_.body(body);
        const double r = length(x.r);
        if (r < b.radius) return SegmentEnd::Impact;
        if (b.parent >= 0 && r > b.soi) {
            next = b.parent;
            return SegmentEnd::SoiExit;
        }
        for (int c = 0; c < system_.count(); ++c) {
            if (system_.body(c).parent != body) continue;
            if (length(x.r - system_.relativeState(c, tx).r) < system_.body(c).soi * 0.9999) {
                next = c;
                return SegmentEnd::SoiEnter;
            }
        }
        return SegmentEnd::None;
    };
    // Stan startowy już poza strefą (statek przeliczy ją w następnym kroku) - zaczynamy od właściwego ciała.
    for (int i = 0, next = -1; i < 3; ++i) {
        const SegmentEnd e = eventAt(s, t, next);
        if (e != SegmentEnd::SoiExit && e != SegmentEnd::SoiEnter) break;
        s = system_.convert(s, body, next, t);
        body = next;
    }

    TrajectorySegment seg = beginSegment(system_, s, body, t);
    double until = legEnd(system_, seg);
    int events = 0;
    bool closed = false;
    for (int step = 0; step < kMaxSteps; ++step) {
        // Czekający węzeł manewru: lecimy do niego bez względu na horyzont (jak prognoza stożkowa).
        const double tNode = node < nodes.size() ? nodes[node].time : 1e300;
        const double tStop = node < nodes.size() ? tNode : until;
        double h = std::min({enckeStepSize(system_, body, s, t), tNode - t, tStop - t});
        h = std::max(h, 1e-6);
        OrbitState s1 = enckeStep(system_, body, s, t, h);
        int next = -1;
        SegmentEnd ev = eventAt(s1, t + h, next);
        if (ev != SegmentEnd::None) {
            // Chwila zdarzenia w tym kroku - bisekcją (krok Encke'a może mieć dowolną krótszą długość).
            double lo = 0.0, hi = h;
            for (int k = 0; k < 48; ++k) {
                const double mid = 0.5 * (lo + hi);
                int n = -1;
                (eventAt(enckeStep(system_, body, s, t, mid), t + mid, n) != SegmentEnd::None ? hi : lo) = mid;
            }
            h = hi;
            s1 = enckeStep(system_, body, s, t, h);
            ev = eventAt(s1, t + h, next);
        }
        s = s1;
        t += h;
        seg.samples.push_back({t, s.r, s.v});
        if (ev == SegmentEnd::Impact) {
            closeSegment(seg, t, ev);
            out.push_back(std::move(seg));
            closed = true;
            break;
        }
        if (ev == SegmentEnd::SoiExit || ev == SegmentEnd::SoiEnter) {
            closeSegment(seg, t, ev);
            seg.nextBody = next;
            out.push_back(std::move(seg));
            if (++events >= maxSegments) {
                closed = true;
                break;
            }
            s = system_.convert(s, body, next, t);
            body = next;
            seg = beginSegment(system_, s, body, t);
            until = legEnd(system_, seg);
            continue;
        }
        if (t >= tNode) {
            // Zapłon: odcinek kończy się w węźle (zerowy odcinek tylko na samym początku - jak w prognozie stożkowej).
            if (t - seg.tStart > 1e-6 || out.empty()) {
                closeSegment(seg, t, SegmentEnd::Maneuver);
                out.push_back(std::move(seg));
                if (++events >= maxSegments) {
                    closed = true;
                    break;
                }
            }
            s.v += nodeDeltaV(nodes[node], s);
            ++node;
            seg = beginSegment(system_, s, body, t);
            until = legEnd(system_, seg);
            continue;
        }
        if (t >= tStop) {
            closeSegment(seg, t, SegmentEnd::None);
            out.push_back(std::move(seg));
            closed = true;
            break;
        }
    }
    // Bezpiecznik zadziałał w środku odcinka - kończymy tor tam, dokąd go policzyliśmy.
    if (!closed) {
        closeSegment(seg, t, SegmentEnd::None);
        out.push_back(std::move(seg));
    }
    return out;
}

} // namespace space
