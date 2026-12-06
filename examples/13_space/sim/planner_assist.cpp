// Asysta grawitacyjna: przelot obok księżyca w drodze na inną planetę.
//
// W układzie księżyca przelot niczego nie zmienia: statek wlatuje i wylatuje z tą samą prędkością, tylko w innym kierunku.
// Ale księżyc sam leci wokół planety. Prędkość statku względem PLANETY = prędkość księżyca + prędkość względem księżyca, więc
// obrót tej drugiej zmienia sumę. Przelot ZA księżycem (od strony, z której on odlatuje) dodaje prędkości, przed nim - odejmuje.
// Zysk jest za darmo w paliwie, ale wymaga dokładnej chwili zapłonu: księżyc musi być we właściwym miejscu.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "sim/nelder_mead.h"
#include "sim/gravity.h"
#include "sim/planner.h"

namespace space {

// Przeloty obok ciał na prognozowanym torze (podpis "asysta" na mapie): wejście w strefę ciała z układu rodzica
// i wyjście z powrotem. Dla każdego - najniższy punkt, strona mijania (znak h.y) i zysk prędkości względem rodzica
// (prędkość po wyjściu minus przed wejściem). Cel podróży pomijamy - tam statek hamuje, nie przelatuje.
std::vector<FlybyInfo> findFlybys(const SolarSystem& system, const std::vector<TrajectorySegment>& path, int exclude) {
    std::vector<FlybyInfo> out;
    for (size_t i = 1; i < path.size(); ++i) {
        const TrajectorySegment& in = path[i - 1];
        const int body = path[i].body, parent = system.body(body).parent;
        // Wejście w strefę ciała (księżyca albo planety) z układu jego "rodzica". Cel podróży pomijamy - tam statek ma hamować.
        if (body == exclude || in.end != SegmentEnd::SoiEnter || in.body != parent || parent < 0) continue;
        // Szukamy wyjścia z tej strefy z powrotem do rodzica. Po drodze może być jeszcze przelot przez strefę księżyca tego ciała
        // (np. Popiół przy przelocie obok Żaru) - wtedy strefa składa się z kilku odcinków.
        FlybyInfo f;
        f.body = body;
        f.periapsis = 1e30;
        bool exits = false;
        size_t k = i;
        for (; k < path.size(); ++k) {
            const TrajectorySegment& seg = path[k];
            // Perycentrum przelotu z prawdziwego toru odcinka (lowestPoint), strona - z momentu pędu.
            double tp = 0.0, dp = 0.0;
            if (seg.body == body && lowestPoint(seg, tp, dp) && dp < f.periapsis) {
                f.periapsis = dp;
                f.time = tp;
                f.turn = seg.elements.h.y >= 0.0 ? 1 : -1;
            }
            if (seg.body == body && seg.end == SegmentEnd::SoiExit) {
                exits = true;
                break;
            }
            if (seg.end == SegmentEnd::Impact || seg.end == SegmentEnd::None) break;
        }
        if (!exits) continue;
        const TrajectorySegment& last = path[k];
        f.gain = length(system.convert(last.at(last.tEnd), body, parent, last.tEnd).v) - length(in.at(in.tEnd).v);
        out.push_back(f);
    }
    return out;
}

// Koszt dotarcia do celu ze stanu po zapłonie (do porównań przez optymalizator): Δv wejścia na orbitę celu
// z prędkości względnej przy zbliżeniu (prędkość z energii: v^2 = vRel^2 + 2 mu (1/r - 1/soi)) plus kary za
// minięcie celu i za przylot poza oknem czasu.
double Planner::costToTarget(const OrbitState& st, int body, double time, int target, double arrival, double window, Approach* out) const {
    const CelestialBody& tb = system_.body(target);
    const int center = tb.parent;
    const auto path = TrajectoryPredictor(system_).predict(st, body, time, {}, 8);
    double penalty = 0.0;
    // Odcinek w układzie celu, na którym liczymy zbliżenie: ten, który wchodzi w strefę celu, a bez tego - ten, który obejmuje
    // planowaną chwilę przylotu (ostatni przed nią). Każdy odcinek jest ważny tylko do swojego końca.
    const TrajectorySegment* last = nullptr;
    for (const TrajectorySegment& seg : path) {
        if (seg.end == SegmentEnd::Impact) return 1e12;
        if (seg.body == target) break;
        // Przelot za nisko: tor jest wtedy bardzo czuły na błąd zapłonu (i blisko gór) - wolimy wyżej.
        if (seg.body != body && seg.body != center) penalty += std::max(0.0, safePeriapsis(seg.body) - seg.elements.periapsis) * 0.01;
        if (seg.body == center && (!last || seg.tStart <= arrival)) last = &seg;
        if (seg.body == center && seg.end == SegmentEnd::SoiEnter && seg.nextBody == target) break;
    }
    if (!last) return 1e12;
    const TrajectorySegment& seg = *last;
    const double until = seg.end == SegmentEnd::None || (seg.end == SegmentEnd::SoiEnter && seg.nextBody == target) ? 1e300 : seg.tEnd;
    const Approach a = approach(seg.start, center, seg.tStart, target, arrival, window, until);
    if (out) *out = a;
    const double muC = system_.body(center).mu;
    const double vRel = length(propagate(seg.start, muC, a.time - seg.tStart).v - system_.relativeState(target, a.time).v);
    const double rCapture = safePeriapsis(target), vCapture = std::sqrt(tb.mu / rCapture);
    const double capture = std::sqrt(vRel * vRel + 2.0 * tb.mu * (1.0 / rCapture - 1.0 / tb.soi)) - vCapture;
    // Jak w interplanetary(): minięcie poprawi korekta w drodze (ok. 0,02 m/s na km), poza strefą celu kara jest ostrzejsza.
    return penalty + capture + std::max(0.0, a.distance - rCapture) * 2.0e-5 + std::max(0.0, a.distance - tb.soi * 0.6) * 2.0e-3;
}

// Przelot do celu z asystą wskazanego ciała (księżyc naszej planety albo planeta po drodze). Punkt wyjścia to
// zwykły przelot (okno startowe i koszt do porównania); potem optymalizator szuka chwili i wielkości zapłonu,
// po których przelot obok ciała skieruje statek do celu taniej. Opis wyniku (albo powód odmowy) trafia do text.
std::optional<TransferPlan> Planner::assisted(const OrbitState& s, int body, double t, int target, int flyby, std::string& text) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& m = system_.body(flyby);
    const bool moon = m.parent == body, planet = m.parent == b.parent && flyby != body && flyby != target;
    if ((!moon && !planet) || system_.body(target).parent != b.parent || target == body) {
        text = "Asysta: mijamy księżyc tej planety albo inną planetę w drodze do celu";
        return std::nullopt;
    }
    // Punkt wyjścia: zwykły przelot - daje okno startowe (kiedy i dokąd) i koszt, z którym się porównujemy.
    const auto direct = transfer(s, body, t, target, text);
    if (!direct) return std::nullopt;
    const OrbitElements park = computeElements(s, b.mu);
    if (moon && park.apoapsis > m.orbitRadius - 1.5 * m.soi) {
        text = "Asysta: orbita parkingowa musi leżeć pod orbitą " + m.genitive;
        return std::nullopt;
    }
    const double arrival = direct->arrival, window = (direct->arrival - direct->departure) * 0.3;
    auto cost = [&](double time, double dv) {
        if (time < t + kLead * 0.5) return 1e12;
        OrbitState st = propagate(s, b.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        return std::abs(dv) + costToTarget(st, body, time, target, arrival, window);
    };
    const double directCost = cost(direct->node.time, direct->node.dv.x);
    if (planet) return planetAssist(s, body, t, target, flyby, directCost, *direct, text);

    // 1. Kandydaci: zapłony wzdłuż lotu, po których statek przetnie orbitę księżyca w pobliżu księżyca. Siła zapłonu od Hohmanna
    //    do orbity księżyca (wolny przelot) do nieco ponad przelot bezpośredni, chwila - w ciągu obiegu księżyca wokół okna startowego.
    const double rPark = park.a;
    const double vPark = std::sqrt(b.mu / rPark);
    const double aHohmann = 0.5 * (rPark + m.orbitRadius);
    const double dvLow = std::sqrt(b.mu * (2.0 / rPark - 1.0 / aHohmann)) - vPark, dvHigh = std::abs(direct->node.dv.x) * 1.05;
    const double moonPeriod = 2.0 * kPi / m.angularSpeed;
    const double from = std::max(t + kLead, direct->node.time - moonPeriod * 0.6), to = direct->node.time + moonPeriod * 0.6;
    const double step = park.period / 160.0;
    struct Candidate {
        double time, dv, value;
    };
    std::vector<Candidate> candidates;
    constexpr int kEnergies = 14;
    for (int i = 0; i < kEnergies; ++i) {
        const double dv = dvLow + (dvHigh - dvLow) * i / (kEnergies - 1);
        double prevDist = 1e30;
        bool falling = false;
        for (double time = from; time <= to; time += step) {
            OrbitState st = propagate(s, b.mu, time - t);
            st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
            const double cross = timeToRadius(st, b.mu, m.orbitRadius, true);
            if (cross < 0.0) {
                prevDist = 1e30;
                continue;
            }
            const double d = length(propagate(st, b.mu, cross).r - system_.relativeState(flyby, time + cross).r);
            // Lokalne minimum odległości od księżyca w chwili przecięcia jego orbity = jeden kandydat na przelot.
            if (d > prevDist && falling && prevDist < m.soi) candidates.push_back({time - step, dv, prevDist});
            falling = d < prevDist;
            prevDist = d;
        }
    }
    if (candidates.empty()) {
        text = "Asysta: tor nie przecina strefy " + m.genitive + " w pobliżu okna startowego";
        return std::nullopt;
    }
    // Pełną prognozę liczymy tylko dla kandydatów, którzy mijają księżyc najbliżej (i tak dostrajamy ich niżej).
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& c) { return a.value < c.value; });
    if (candidates.size() > 40) candidates.resize(40);
    // 2. Każdy kandydat dostraja się sam (przesunięcie chwili zapłonu przesuwa punkt przelotu obok księżyca).
    for (Candidate& c : candidates) {
        double best = 1e30, bestTime = c.time;
        for (int k = -6; k <= 6; ++k) {
            const double time = c.time + step * k / 3.0, v = cost(time, c.dv);
            if (v < best) {
                best = v;
                bestTime = time;
            }
        }
        c.time = bestTime;
        c.value = best;
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& c) { return a.value < c.value; });
    // 3. Kilka najlepszych: Nelder-Mead po chwili i sile zapłonu.
    const double timeScale = step;
    TransferPlan plan;
    double bestCost = 1e30;
    for (size_t i = 0; i < std::min<size_t>(4, candidates.size()); ++i) {
        if (candidates[i].value > 1e11) break;
        const auto x = nelderMead<2>({candidates[i].time / timeScale, candidates[i].dv / 2.0}, {0.3, 0.5}, [&](const std::array<double, 2>& p) {
            return cost(p[0] * timeScale, p[1] * 2.0);
        }, 120);
        const double v = cost(x[0] * timeScale, x[1] * 2.0);
        if (v < bestCost) {
            bestCost = v;
            plan.node.time = x[0] * timeScale;
            plan.node.dv = {x[1] * 2.0, 0.0, 0.0};
        }
    }
    // Plan musi naprawdę przelatywać obok księżyca (optymalizacja mogła "zgubić" przelot i znaleźć zwykły przelot bezpośredni).
    OrbitState st = propagate(s, b.mu, plan.node.time - t);
    st.v += nodeDeltaV(plan.node, st);
    bool passes = false;
    for (const FlybyInfo& f : findFlybys(system_, TrajectoryPredictor(system_).predict(st, body, plan.node.time, {}, 8), target)) passes |= f.body == flyby;
    char buf[160];
    if (!passes || bestCost >= directCost - 2.0) {
        if (passes) std::snprintf(buf, sizeof(buf), "Asysta %s nic nie daje: z nią %.0f m/s, bez niej %.0f m/s", m.genitive.c_str(), bestCost, directCost);
        else std::snprintf(buf, sizeof(buf), "Asysta %s: brak dobrego przelotu w tym oknie startowym", m.genitive.c_str());
        text = buf;
        return std::nullopt;
    }
    Approach a;
    (void)costToTarget(st, body, plan.node.time, target, arrival, window, &a);
    plan.departure = plan.node.time;
    plan.arrival = a.time;
    plan.miss = a.distance;
    plan.flyby = flyby;
    plan.cost = bestCost;
    plan.directCost = directCost;
    std::snprintf(buf, sizeof(buf), "Asysta %s: %.0f m/s zamiast %.0f m/s (zapłon + hamowanie)", m.genitive.c_str(), bestCost, directCost);
    text = buf;
    return plan;
}

// Asysta planety (np. Żar w drodze na Iskrę, Grom w drodze na Szron). Projekt na samych odcinkach Lamberta wokół gwiazdy:
//   odcinek 1: planeta startu (t0) -> planeta przelotu (t1), odcinek 2: planeta przelotu (t1) -> cel (t2).
// Przelot bez silnika zachowuje wartość prędkości względem planety przelotu (|vin| = |vout|), a obrócić ją może najwyżej o kąt
// dmax = 2 asin(1/e), e = 1 + rp v^2 / mu (rp - najniższe bezpieczne perycentrum). Za złamanie tych warunków liczymy karę.
// Potem zapłon ucieczki (escapeBurn), wycelowanie w właściwą stronę planety przelotu i dostrojenie na pełnej prognozie.
std::optional<TransferPlan> Planner::planetAssist(const OrbitState& s, int body, double t, int target, int flyby, double directCost,
                                                  const TransferPlan& direct, std::string& text) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& F = system_.body(flyby);
    const CelestialBody& T = system_.body(target);
    const int center = b.parent;
    const double muC = system_.body(center).mu;
    const OrbitElements park = computeElements(s, b.mu);
    const double vPark = std::sqrt(b.mu / park.a);
    const DVec3 north{0.0, 1.0, 0.0};
    auto halfEllipse = [&](double a1, double a2) {
        const double at = 0.5 * (a1 + a2);
        return kPi * std::sqrt(at * at * at / muC);
    };
    const double H1 = halfEllipse(b.orbitRadius, F.orbitRadius), H2 = halfEllipse(F.orbitRadius, T.orbitRadius);
    const double synodic = 2.0 * kPi / std::abs(b.angularSpeed - F.angularSpeed);
    const double tFirst = t + park.period * 1.2;
    const double rpMin = safePeriapsis(flyby);
    const double rCapture = safePeriapsis(target), vCapture = std::sqrt(T.mu / rCapture);
    char buf[200];

    struct Design {
        double cost = 1e30, t0 = 0.0, tof1 = 0.0, tof2 = 0.0;
        DVec3 inf{};
        double turnSign = 1.0, aim = 0.0, vIn = 0.0;
    };
    // Odcinek Lamberta nie może zahaczać o strefę innej planety (np. Rdzy w drodze do Gromu): taki przypadkowy przelot zmienia tor,
    // a każdy błąd zapłonu przy nim rośnie - korekty potem nie nadążają. Sprawdzamy kilkadziesiąt punktów odcinka.
    auto crossesOthers = [&](const DVec3& r0, const DVec3& v0, double tStart, double tof) {
        double penalty = 0.0;
        for (int i = 0; i < system_.count(); ++i) {
            const CelestialBody& c = system_.body(i);
            if (c.parent != center || i == body || i == flyby || i == target) continue;
            for (int k = 1; k < 40; ++k) {
                const double dt = tof * k / 40.0;
                const double d = length(propagate({r0, v0}, muC, dt).r - system_.relativeState(i, tStart + dt).r);
                if (d < c.soi * 1.5) {
                    penalty += 300.0;
                    break;
                }
            }
        }
        return penalty;
    };
    bool checkOthers = false;
    auto design = [&](double t0, double tof1, double tof2, Design* out) {
        if (t0 < tFirst || tof1 < H1 * 0.2 || tof2 < H2 * 0.15) return 1e12;
        const OrbitState h = system_.relativeState(body, t0), f = system_.relativeState(flyby, t0 + tof1), g = system_.relativeState(target, t0 + tof1 + tof2);
        DVec3 v1, va, vb, vc;
        if (!solveLambert(h.r, f.r, tof1, muC, north, v1, va) || !solveLambert(f.r, g.r, tof2, muC, north, vb, vc)) return 1e12;
        const DVec3 vin = va - f.v, vout = vb - f.v;
        const double vi = length(vin), vo = length(vout), vm = 0.5 * (vi + vo);
        const double turn = std::acos(std::clamp(dot(vin, vout) / (vi * vo), -1.0, 1.0));
        const double dmax = 2.0 * std::asin(1.0 / (1.0 + rpMin * vm * vm / F.mu));
        const double i1 = length(v1 - h.v), vRel = length(vc - g.v);
        const double departure = std::sqrt(i1 * i1 + 2.0 * vPark * vPark) - vPark;
        const double capture = std::sqrt(vRel * vRel + 2.0 * T.mu * (1.0 / rCapture - 1.0 / T.soi)) - vCapture;
        // Różnicę |vin| i |vout| trzeba by dopłacić silnikiem; za duży obrót - kara rosnąca z brakującym kątem.
        // Bardzo mały obrót u ciężkiej planety wymagałby przelotu na skraju jej strefy - tam przybliżenie stref wpływu kłamie.
        const double rpNeed = (1.0 / std::max(1e-6, std::sin(std::min(turn, dmax) * 0.5)) - 1.0) * F.mu / (vm * vm);
        const double edge = std::max(0.0, rpNeed / F.soi - 0.25) * 400.0;
        // Kara za czas lotu (25 m/s na czas dwóch połówek elips Hohmanna): dłuższy wariant bywa na stożkowych o kilka m/s tańszy, ale
        // w pełnym modelu przelot jest wtedy dużo czulszy na błąd (Iskra przez Żar: wariant 21 h zamiast 13 h w ogóle nie dolatywał).
        const double flight = (tof1 + tof2) / (H1 + H2) * 25.0;
        double cost = departure + capture + std::abs(vi - vo) + std::max(0.0, turn - dmax) * vm * 2.0 + edge + (t0 - tFirst) / synodic * 25.0 + flight;
        if (checkOthers) cost += crossesOthers(h.r, v1, t0, tof1) + crossesOthers(f.r, vb, t0 + tof1, tof2);
        if (out && cost < out->cost) {
            out->cost = cost;
            out->t0 = t0;
            out->tof1 = tof1;
            out->tof2 = tof2;
            out->inf = v1 - h.v;
            out->turnSign = dot(cross(vin, vout), north) >= 0.0 ? 1.0 : -1.0;
            // Perycentrum dające potrzebny obrót, a z niego odległość, w jakiej tor minąłby planetę bez jej przyciągania.
            const double e = 1.0 / std::max(1e-6, std::sin(std::min(turn, dmax) * 0.5));
            const double rp = std::max(rpMin, (e - 1.0) * F.mu / (vm * vm));
            out->aim = rp * std::sqrt(1.0 + 2.0 * F.mu / (rp * vm * vm));
            out->vIn = vi;
        }
        return cost;
    };
    // 1. Siatka dat startu i czasów obu odcinków (bez sprawdzania innych planet - szybko), potem najlepsze projekty sprawdzamy
    //    dokładnie i najlepszy czysty dostrajamy Nelder-Meadem po trzech liczbach.
    struct Option {
        double cost, t0, tof1, tof2;
    };
    std::vector<Option> options;
    const double span = synodic * 2.0;
    // 300 x 16 x 16 projektów (każdy - dwa zagadnienia Lamberta) to ok. 2 s jednego wątku. Projekty są od siebie niezależne
    // (design tylko czyta), więc dzielimy daty startu na kilka wątków; wyniki łączymy w tej samej kolejności co w jednym wątku.
    constexpr int kDates = 300;
    const int workers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, 8);
    std::vector<std::vector<Option>> part(static_cast<size_t>(workers));
    auto scan = [&](int w) {
        for (int i = kDates * w / workers; i < kDates * (w + 1) / workers; ++i) {
            for (int j = 0; j < 16; ++j) {
                for (int k = 0; k < 16; ++k) {
                    const double t0 = tFirst + span * i / kDates, tof1 = H1 * (0.5 + 0.07 * j), tof2 = H2 * (0.4 + 0.08 * k);
                    const double c = design(t0, tof1, tof2, nullptr);
                    if (c < 1e11) part[static_cast<size_t>(w)].push_back({c, t0, tof1, tof2});
                }
            }
        }
    };
    std::vector<std::thread> threads;
    for (int w = 1; w < workers; ++w) threads.emplace_back(scan, w);
    scan(0);
    for (std::thread& th : threads) th.join();
    for (const auto& p : part) options.insert(options.end(), p.begin(), p.end());
    if (options.empty()) {
        text = "Asysta " + F.genitive + ": brak przelotu w najbliższych oknach";
        return std::nullopt;
    }
    std::sort(options.begin(), options.end(), [](const Option& a, const Option& c) { return a.cost < c.cost; });
    checkOthers = true;
    Design best;
    for (size_t i = 0; i < std::min<size_t>(80, options.size()); ++i) (void)design(options[i].t0, options[i].tof1, options[i].tof2, &best);
    const double s0 = span / 300.0, s1 = H1 * 0.07, s2 = H2 * 0.08;
    const auto x = nelderMead<3>({best.t0 / s0, best.tof1 / s1, best.tof2 / s2}, {0.5, 0.5, 0.5}, [&](const std::array<double, 3>& p) {
        return design(p[0] * s0, p[1] * s1, p[2] * s2, &best);
    }, 300);
    (void)x;
    if (best.cost > directCost - 5.0) {
        std::snprintf(buf, sizeof(buf), "Asysta %s nic nie daje: z nią ok. %.0f m/s, bez niej %.0f m/s", F.genitive.c_str(), best.cost, directCost);
        text = buf;
        return std::nullopt;
    }
    const double t1 = best.t0 + best.tof1, t2 = t1 + best.tof2;

    // 2. Zapłon ucieczki i wycelowanie: tor po wyjściu ze strefy ma minąć planetę przelotu po właściwej stronie w odległości aim.
    const ManeuverNode first = escapeBurn(s, body, t, best.inf, best.t0);
    auto afterBurn = [&](double time, double dv) {
        OrbitState st = propagate(s, b.mu, time - t);
        st.v += nodeDeltaV({time, {dv, 0.0, 0.0}}, st);
        return st;
    };
    auto aimError = [&](double time, double dv) {
        if (time < t + kLead * 0.5) return 1e12;
        const OrbitState st = afterBurn(time, dv);
        const double exit = timeToRadius(st, b.mu, b.soi, true);
        if (exit < 0.0) return 1e12;
        const OrbitState out = system_.convert(propagate(st, b.mu, exit), body, center, time + exit);
        const Approach a = approach(out, center, time + exit, flyby, t1, best.tof1 * 0.3);
        const OrbitState ship = propagate(out, muC, a.time - time - exit), fb = system_.relativeState(flyby, a.time);
        const DVec3 rel = ship.r - fb.r, vRel = ship.v - fb.v;
        // Ze znakiem: dodatnia odległość = strona, po której przyciąganie obraca tor tak jak w projekcie.
        const double side = dot(cross(vRel, rel), north) * -best.turnSign >= 0.0 ? 1.0 : -1.0;
        return std::abs(side * a.distance - best.aim) + std::abs(a.time - t1) * best.vIn * 0.2;
    };
    // Po drodze ze strefy może stać księżyc naszej planety: przesuwamy zapłon o pełne obiegi orbity parkingowej (kierunek wylotu
    // się nie zmienia, a księżyc zdąży odjechać), dopiero potem celujemy.
    ManeuverNode free = first;
    for (int k = 0; k <= 12; ++k) {
        ManeuverNode later = first;
        later.time += park.period * ((k + 1) / 2) * (k % 2 == 1 ? 1.0 : -1.0);
        if (later.time < t + kLead || !leavesFreely(s, body, t, later)) continue;
        free = later;
        break;
    }
    const double ts = park.period / 60.0;
    const auto aimed = nelderMead<2>({free.time / ts, free.dv.x / 5.0}, {0.6, 0.6}, [&](const std::array<double, 2>& p) {
        return aimError(p[0] * ts, p[1] * 5.0);
    }, 200);
    const std::array<double, 2> start{aimed[0] * ts, aimed[1] * 5.0};

    // 3. Dostrojenie na pełnej prognozie (przelot przez strefę planety, dalej do celu): koszt zapłonu + hamowania + minięcia.
    const double window = best.tof2 * 0.3;
    auto cost = [&](double time, double dv) {
        if (time < t + kLead * 0.5) return 1e12;
        return std::abs(dv) + costToTarget(afterBurn(time, dv), body, time, target, t2, window);
    };
    std::array<double, 2> p = start;
    double value = cost(p[0], p[1]);
    // Przelot jest bardzo czuły: najpierw duże kroki, potem coraz drobniejsze.
    for (const double step : {1.0, 0.2, 0.04}) {
        const auto q = nelderMead<2>({p[0] / (ts * step), p[1] / (5.0 * step)}, {0.5, 0.5}, [&](const std::array<double, 2>& v) {
            return cost(v[0] * ts * step, v[1] * 5.0 * step);
        }, 150);
        const double v = cost(q[0] * ts * step, q[1] * 5.0 * step);
        if (v < value) {
            value = v;
            p = {q[0] * ts * step, q[1] * 5.0 * step};
        }
    }
    TransferPlan plan;
    plan.node.time = p[0];
    plan.node.dv = {p[1], 0.0, 0.0};
    const OrbitState st = afterBurn(p[0], p[1]);
    bool passes = false;
    for (const FlybyInfo& f : findFlybys(system_, TrajectoryPredictor(system_).predict(st, body, p[0], {}, 8), target)) passes |= f.body == flyby;
    if (!passes || value >= directCost - 2.0) {
        if (passes) std::snprintf(buf, sizeof(buf), "Asysta %s nic nie daje: z nią %.0f m/s, bez niej %.0f m/s", F.genitive.c_str(), value, directCost);
        else std::snprintf(buf, sizeof(buf), "Asysta %s: nie udało się wycelować w przelot (projekt %.0f m/s)", F.genitive.c_str(), best.cost);
        text = buf;
        return std::nullopt;
    }
    Approach a;
    (void)costToTarget(st, body, p[0], target, t2, window, &a);
    plan.departure = p[0];
    plan.arrival = a.time;
    plan.miss = a.distance;
    plan.flyby = flyby;
    plan.cost = value;
    plan.directCost = directCost;
    plan.vInfDeparture = length(best.inf);
    (void)direct;
    std::snprintf(buf, sizeof(buf), "Asysta %s: %.0f m/s zamiast %.0f m/s (zapłon + hamowanie), lot %s h", F.genitive.c_str(), value, directCost,
                  std::to_string(static_cast<int>((a.time - p[0]) / 3600.0)).c_str());
    text = buf;
    return plan;
}

// Wybiera najtańszą asystę: kandydaci to księżyce naszej planety i planety o orbitach między startem a celem;
// każdego liczy assisted, najlepszy plan dopracowuje w pełnym modelu i porównuje z przelotem wprost (z zapasem na korekty).
std::optional<TransferPlan> Planner::bestAssist(const OrbitState& s, int body, double t, int target, std::string& text, bool retry) const {
    const CelestialBody& b = system_.body(body);
    const CelestialBody& T = system_.body(target);
    if (b.parent < 0 || T.parent != b.parent || target == body) {
        text = "Asysta: cel to inna planeta tej samej gwiazdy (z księżyca najpierw wróć na orbitę planety)";
        return std::nullopt;
    }
    // Kandydaci: księżyce naszej planety i planety, których orbity leżą między startem a celem.
    std::vector<int> candidates;
    const double lo = std::min(b.orbitRadius, T.orbitRadius), hi = std::max(b.orbitRadius, T.orbitRadius);
    for (int i = 0; i < system_.count(); ++i) {
        const CelestialBody& c = system_.body(i);
        if (c.parent == body) candidates.push_back(i);
        else if (c.parent == b.parent && i != body && i != target && c.orbitRadius > lo && c.orbitRadius < hi) candidates.push_back(i);
    }
    if (candidates.empty()) {
        text = "Asysta: po drodze do " + T.genitive + " nie ma kogo minąć";
        return std::nullopt;
    }
    std::optional<TransferPlan> best;
    std::string bestText, why;
    for (const int c : candidates) {
        std::string reason;
        auto plan = assisted(s, body, t, target, c, reason);
        if (plan && (!best || plan->cost < best->cost)) {
            best = plan;
            bestText = reason;
        } else if (!plan && why.empty()) {
            why = reason;
        }
    }
    if (!best) {
        text = why;
        return best;
    }
    // Decyzja w modelu, w którym statek naprawdę leci: oba plany dopracowane w pełnym modelu (refine) i policzone razem z korektą
    // za przelotem i hamowaniem (exactCost). Na stożkowych zysk z przelotu jest inny niż naprawdę - asysta mogła obiecywać
    // oszczędność, której nie ma.
    std::string directWhy;
    const auto direct = transfer(s, body, t, target, directWhy);
    if (direct) {
        // Każdy plan w dwóch wersjach - dopracowany refine i surowy ze stożkowych (w locie i tak poprawi go korekta) - liczy się
        // tańszy: refine przy czułym przelocie obok planety trafia czasem w złe rozwiązanie (asysta Żaru: 2600 zamiast 850 m/s).
        auto cheaper = [&](const ManeuverNode& conic, int aim, int flyby, bool flybyAim, double& cost) {
            const ManeuverNode refined = refine(s, body, t, conic, aim, nullptr, flybyAim);
            const double a = exactCost(s, body, t, refined, target, flyby), b = exactCost(s, body, t, conic, target, flyby);
            cost = std::min(a, b);
            return a <= b ? refined : conic;
        };
        double assistCost = 0.0, directCost = 0.0;
        best->node = cheaper(best->node, best->flyby, best->flyby, true, assistCost);
        (void)cheaper(direct->node, target, -1, false, directCost);
        // Zapas: przelot obok planety jest bardzo czuły - korekty przed nim kosztują więcej, niż liczy exactCost (jedna korekta za
        // przelotem). Przy Gromie przewidziane 79 m/s oszczędności zamieniało się w locie w 300 m/s straty.
        const double margin = std::max(150.0, 0.1 * directCost);
        char line[200];
        if (assistCost > directCost - margin && retry && best->directCost - best->cost > 2.0 * margin) {
            // Na stożkowych dużo taniej, a w pełnym modelu tor za przelotem nie trafia (np. przelot pół godziny później niż w planie
            // - cel jest wtedy gdzie indziej). Plan liczony pół obiegu orbity parkingowej później wychodzi zwykle inny i dobry.
            const OrbitElements park = computeElements(s, system_.body(body).mu);
            if (park.closed()) {
                const double later = t + 0.5 * park.period;
                std::string again;
                auto plan = bestAssist(propagatePerturbed(system_, body, s, t, later - t), body, later, target, again, false);
                if (plan) {
                    text = again;
                    return plan;
                }
            }
        }
        if (assistCost > directCost - margin) {
            std::snprintf(line, sizeof(line), "Asysta %s się nie opłaca: %.0f m/s zamiast %.0f m/s (pełna grawitacja, z korektą i hamowaniem; zapas na korekty %.0f m/s)",
                          system_.body(best->flyby).genitive.c_str(), assistCost, directCost, margin);
            text = line;
            return std::nullopt;
        }
        best->cost = assistCost;
        best->directCost = directCost;
        best->refined = true;
        std::snprintf(line, sizeof(line), "Asysta %s: %.0f m/s zamiast %.0f m/s (zapłon, korekta, hamowanie), lot %.0f h",
                      system_.body(best->flyby).genitive.c_str(), assistCost, directCost, (best->arrival - best->departure) / 3600.0);
        text = line;
        return best;
    }
    text = bestText;
    return best;
}

// Korekta w drodze, gdy tor wiedzie obok innego ciała (albo jeszcze w strefie planety): składowe zapłonu
// (prograde, normalna, radialna) dobiera optymalizator, oceniając całą prognozę toru do celu - zwykły Lambert wprost
// by tu nie wystarczył, bo przelot obok ciała zakrzywia tor.
std::optional<ManeuverNode> Planner::correctionVia(const OrbitState& s, int body, double t, int target, double burnTime, const DVec3& guess,
                                                   double arrival) const {
    const CelestialBody& tb = system_.body(target);
    if (target == body) return std::nullopt;
    const double mu = system_.body(body).mu;
    const OrbitState at = propagate(s, mu, burnTime - t);
    // Gdzie dziś tor mija cel: wokół tej chwili szukamy nowego zbliżenia.
    TrajectoryPredictor predictor(system_);
    const auto path = predictor.predict(at, body, burnTime, {}, 8);
    // W układzie celu i bez przelotu obok innego ciała wystarczy zwykła correction() (Lambert wprost do celu).
    if (tb.parent == body && findFlybys(system_, path, target).empty()) return std::nullopt;
    const ClosestApproach now = predictor.closestApproach(path, target);
    bool reaches = false;
    for (const auto& seg : path) reaches |= seg.body == tb.parent;
    if (!reaches || (!now.valid && arrival <= 0.0)) return std::nullopt;
    const double expected = arrival > burnTime ? arrival : now.time;
    const double window = (expected - burnTime) * 0.3;
    const OrbitFrame f = orbitFrame(at);
    auto cost = [&](const std::array<double, 3>& x) {
        const DVec3 dv = f.prograde * x[0] + f.normal * x[1] + f.radial * x[2];
        return length(dv) + costToTarget({at.r, at.v + dv}, body, burnTime, target, expected, window);
    };
    const double before = std::min(cost({0.0, 0.0, 0.0}), cost({guess.x, guess.y, guess.z}));
    if (before > 1e11) return std::nullopt;
    auto x = nelderMead<3>({guess.x, guess.y, guess.z}, {1.0, 1.0, 1.0}, cost, 150);
    x = nelderMead<3>(x, {0.2, 0.2, 0.2}, cost, 100);   // drugi raz drobniejszym krokiem
    // Korekta za setki m/s to już nie poprawka, tylko nowy plan (tor dawno zgubił przelot) - tego tu nie robimy.
    if (cost(x) > before - 0.05 || std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]) > 250.0) return std::nullopt;
    ManeuverNode n;
    n.time = burnTime;
    n.dv = {x[0], x[1], x[2]};
    return n;
}

} // namespace space
