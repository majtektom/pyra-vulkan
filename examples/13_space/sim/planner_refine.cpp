// Dopracowanie zapłonu w dokładnym modelu grawitacji (metoda strzałów) - opis w planner.h przy Planner::refine.
//
// Planista liczy na stożkowych: wzory są szybkie, a optymalizacja (Lambert, Nelder-Mead) woła prognozę tysiące razy.
// Prawdziwy tor (Encke, gravity.h) różni się jednak od stożkowej - np. za granicą strefy wpływu Modra dalej przyciąga statek
// i hamuje go o kilkadziesiąt m/s, więc "idealny" zapłon ze stożkowych mija Rdzę o tysiące kilometrów.
// Tak samo planuje się prawdziwe misje: projekt na stożkowych, potem poprawka w dokładnym modelu ("differential correction").
//
// CO DOPASOWUJEMY. Odpowiednik "płaszczyzny B" z nawigacji międzyplanetarnej: z której strony i jak daleko od celu przeleci
// statek - kierunek momentu pędu względem celu (płaszczyzna i strona przelotu) razy odległość największego zbliżenia.
// Chwila przylotu jest wolna (przyciąganie celu jeszcze przed granicą jego strefy przyspiesza dolot nawet o godzinę).
// Próbowane i odrzucone (dla kogoś, kto będzie to zmieniał):
//   - punkt toru w ustalonej chwili: chwila zapłonu i jego siła przesuwają go prawie w tym samym kierunku - zadanie źle
//     uwarunkowane, Newton skacze daleko od rozwiązania;
//   - pełny wektor perycentrum: przy innej prędkości przylotu jego kierunek i tak jest inny;
//   - klasyczny parametr zderzenia b = |h| / v_inf: przy wolnym, dalekim minięciu orbita względem celu jest związana i jej
//     "perycentrum" nie ma nic wspólnego z torem (fałszywe dopasowanie);
//   - dodatkowy warunek na chwilę przylotu albo v_inf: układ nadokreślony, poprawka uciekała w drogą składową normalną.
// Koszt: przelot z poprawką bywa o 15-60 m/s droższy niż plan na stożkowych - część to prawdziwa fizyka (pływy gwiazdy przy
// celu, przyciąganie planety za granicą strefy), część to brak ponownej optymalizacji okna startowego w pełnym modelu.
#include <algorithm>
#include <array>
#include <cmath>

#include "sim/gravity.h"
#include "sim/planner.h"

namespace space {

namespace {

struct Pass {
    OrbitState rel{};   // stan statku względem celu
    double time = 0.0;
    double low = 0.0;   // o ile metrów tor zszedł najniżej pod bezpieczną wysokość przy innym ciele niż cel (0 - nigdzie)
};

// Najniższy przelot, który statek przeżyje: nad atmosferą i górami z zapasem 2 km. Grawitacja liczona jest jak dla punktu,
// więc tor "przez środek planety" wyglądałby dla strzałów na poprawny - to ograniczenie go wyklucza.
double lowestPass(const CelestialBody& b) { return b.radius + std::max(b.atmosphere.height, b.maxTerrain) + 2000.0; }

// Punkt dopasowania: kierunek momentu pędu względem celu (płaszczyzna i strona przelotu) razy odległość największego
// zbliżenia. Przy bliskim przelocie to perycentrum - właśnie je planista ustawia (bezpieczna wysokość), przy dalekim chybieniu
// - jak daleko i z której strony. Wartość zmienia się w sposób ciągły nawet przy przelocie przez środek celu (zmiana strony).
DVec3 bPlane(const OrbitState& rel) { return normalize(cross(rel.r, rel.v)) * length(rel.r); }

// Zmiana strefy wpływu po kroku (tylko układ odniesienia - ruch jest ten sam).
void updateSoi(const SolarSystem& system, OrbitState& s, int& body, double t) {
    const CelestialBody& b = system.body(body);
    if (b.parent >= 0 && length(s.r) > b.soi) {
        s = system.convert(s, body, b.parent, t);
        body = b.parent;
        return;
    }
    for (int c = 0; c < system.count(); ++c) {
        if (system.body(c).parent != body || length(s.r - system.relativeState(c, t).r) >= system.body(c).soi * 0.9999) continue;
        s = system.convert(s, body, c, t);
        body = c;
        return;
    }
}

// Największe zbliżenie do ciała `aim` toru zaburzonego od stanu s (ciało `body`, chwila t) w przedziale [tMin, tMax].
// Krokami Encke'a śledzimy odległość; minimum (między dwoma ostatnimi krokami) doprecyzowujemy złotym podziałem.
// Minima przed tMin pomijamy (np. tuż po wyjściu ze strefy planety startu odległość do celu chwilę rośnie i maleje).
// Po drodze zapisujemy, czy tor nie zszedł za nisko przy innym ciele (przy ciele startu - poniżej wysokości startu).
Pass closestPerturbed(const SolarSystem& system, OrbitState s, int body, double t, double tMin, double tMax, int aim) {
    auto relTo = [&](const OrbitState& x, int b, double time) { return system.convert(x, b, aim, time); };
    const int startBody = body;
    const double startFloor = std::min(lowestPass(system.body(body)), length(s.r) - 1000.0);
    double low = 0.0;
    double dPrev = length(relTo(s, body, t).r), dBack = dPrev;
    OrbitState back = s;   // stan dwa kroki wstecz
    int backBody = body;
    double backTime = t;
    for (int guard = 0; t < tMax && guard < 200000; ++guard) {
        const double h = std::min(enckeStepSize(system, body, s, t), tMax - t);
        const OrbitState prevState = s;
        const int prevBody = body;
        const double prevTime = t;
        s = enckeStep(system, body, s, t, h);
        t += h;
        const double d = length(relTo(s, body, t).r);
        // Tor wchodzi głęboko pod powierzchnię celu: dalej liczyć nie ma po co (grawitacja punktowa przy samym środku daje
        // w kroku osobliwość - NaN popsułby szukanie). Największe zbliżenie "jest tutaj".
        if (d < 0.5 * system.body(aim).radius) return {relTo(s, body, t), t, low};
        if (body != aim && system.body(body).parent >= 0) {
            // Krok przy planecie to kilkanaście km lotu - najniższy punkt wypada zwykle między próbkami. Przy zbliżaniu się
            // bierzemy więc perycentrum orbity chwilowej (blisko ciała zaburzenia są małe, więc to prawie prawdziwe perycentrum).
            const double floor = body == startBody ? startFloor : lowestPass(system.body(body));
            double lowest = length(s.r);
            if (dot(s.r, s.v) < 0.0) lowest = std::min(lowest, computeElements(s, system.body(body).mu).periapsis);
            low = std::max(low, floor - lowest);
        }
        if (d > dPrev && dPrev <= dBack && t > tMin) {
            auto rel = [&](double time) {
                int b = backBody;
                const OrbitState x = flyPerturbed(system, back, b, backTime, time);
                return relTo(x, b, time);
            };
            double lo = backTime, hi = t;
            for (int k = 0; k < 40; ++k) {
                const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
                if (length(rel(m1).r) < length(rel(m2).r)) hi = m2;
                else lo = m1;
            }
            const double tc = 0.5 * (lo + hi);
            return {rel(tc), tc, low};
        }
        back = prevState;
        backBody = prevBody;
        backTime = prevTime;
        dBack = dPrev;
        dPrev = d;
        updateSoi(system, s, body, t);
    }
    return {relTo(s, body, t), t, low};   // do końca zakresu odległość malała
}

// Układ N x N (N <= 3) eliminacją Gaussa z wyborem elementu głównego; false - macierz osobliwa.
template <int N>
bool solve(std::array<std::array<double, N>, N> a, std::array<double, N> b, std::array<double, N>& x) {
    for (int c = 0; c < N; ++c) {
        int p = c;
        for (int r = c + 1; r < N; ++r) {
            if (std::abs(a[r][c]) > std::abs(a[p][c])) p = r;
        }
        if (std::abs(a[p][c]) < 1e-300) return false;
        std::swap(a[c], a[p]);
        std::swap(b[c], b[p]);
        for (int r = c + 1; r < N; ++r) {
            const double k = a[r][c] / a[c][c];
            for (int j = c; j < N; ++j) a[r][j] -= k * a[c][j];
            b[r] -= k * b[c];
        }
    }
    for (int c = N - 1; c >= 0; --c) {
        double v = b[c];
        for (int j = c + 1; j < N; ++j) v -= a[c][j] * x[j];
        x[c] = v / a[c][c];
    }
    return true;
}

// Wektor chybienia: różnica punktów płaszczyzny B i kara za zbyt niski przelot obok innego ciała (ciągła - rośnie z każdym
// metrem pod bezpieczną wysokością, więc Levenberg-Marquardt "czuje", w którą stronę uciekać).
using Miss = std::array<double, 4>;
double norm(const Miss& m) { return std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3]); }
constexpr double kLowPenalty = 1000.0;   // 1 m pod bezpieczną wysokością "waży" tyle co 1 km chybienia - bezpieczeństwo przed celnością

// Levenberg-Marquardt: minimalizuje |f(u)|^2 (f - wektor chybienia, u - N niewiadomych). Jakobian z różnic skończonych (probe -
// przyrost każdej niewiadomej), krok ograniczony maxStep. To coś pomiędzy metodą Newtona (lambda małe) a schodzeniem
// wzdłuż gradientu (lambda duże): po udanym kroku lambda maleje, po nieudanym rośnie.
template <int N, class F>
std::array<double, N> levenbergMarquardt(const F& f, std::array<double, N> u, const std::array<double, N>& probe,
                                         const std::array<double, N>& maxStep, double tol, double& residual) {
    Miss fu = f(u);
    double lambda = 1e-3;
    const auto dotM = [](const Miss& a, const Miss& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; };
    for (int it = 0; it < 20 && norm(fu) > tol; ++it) {
        std::array<Miss, N> J;
        for (int i = 0; i < N; ++i) {
            std::array<double, N> ue = u;
            ue[i] += probe[i];
            const Miss fe = f(ue);
            for (int k = 0; k < 4; ++k) J[i][k] = (fe[k] - fu[k]) / probe[i];
        }
        std::array<std::array<double, N>, N> JtJ{};
        std::array<double, N> Jtf{};
        for (int i = 0; i < N; ++i) {
            for (int j = 0; j < N; ++j) JtJ[i][j] = dotM(J[i], J[j]);
            Jtf[i] = -dotM(J[i], fu);
        }
        bool improved = false;
        for (int tries = 0; tries < 8 && !improved; ++tries) {
            std::array<std::array<double, N>, N> A = JtJ;
            for (int i = 0; i < N; ++i) A[i][i] *= 1.0 + lambda;
            std::array<double, N> d{};
            if (!solve<N>(A, Jtf, d)) break;
            double scale = 1.0;
            for (int i = 0; i < N; ++i) scale = std::min(scale, maxStep[i] / std::max(1e-12, std::abs(d[i])));
            std::array<double, N> un = u;
            for (int i = 0; i < N; ++i) un[i] += d[i] * scale;
            const Miss fn = f(un);
            if (norm(fn) < norm(fu)) {
                u = un;
                fu = fn;
                lambda = std::max(1e-6, lambda / 3.0);
                improved = true;
            } else {
                lambda *= 8.0;
            }
        }
        if (!improved) break;
    }
    residual = norm(fu);
    return u;
}

// Strzał w pełnym modelu: poprawia zapłon `node` tak, żeby punkt płaszczyzny B przy ciele `aim` (największe zbliżenie w
// przedziale [tMin, tMax]) był równy `goal`. Zapłon z orbity parkingowej - prograde i normalna (2 x 2), w locie - trzy składowe
// od lepszego z dwóch startów: podanego zapłonu i braku zapłonu. residual - pozostałe chybienie [m].
ManeuverNode shoot(const SolarSystem& system, const OrbitState& s, int body, double t, const ManeuverNode& node, int aim, const DVec3& goal,
                   double tMin, double tMax, double& residual, bool flybyAim = false) {
    // Orbita parkingowa: zamknięta, wokół planety albo księżyca, głęboko w jego strefie (nie orbita wokół gwiazdy w locie).
    const OrbitElements park = computeElements(s, system.body(body).mu);
    const bool fromOrbit = system.body(body).parent >= 0 && park.closed() && park.apoapsis < 0.5 * system.body(body).soi && length(node.dv) > 50.0;
    int bodyAtNode = body;
    const OrbitState atNode = flyPerturbed(system, s, bodyAtNode, t, node.time);   // lot do zapłonu - wspólny dla prób
    // Przelot (nie tor do celu podróży): tor nie może zejść pod bezpieczną wysokość także przy samym celowanym ciele.
    const bool guardAim = flybyAim && length(goal) > lowestPass(system.body(aim));
    // Lot z zapłonem dv w chwili `when` (gdy inna niż w węźle - odcinek do zapłonu liczony od nowa).
    auto flightAt = [&](double when, const DVec3& dv) {
        int b = bodyAtNode;
        OrbitState x = atNode;
        if (when != node.time) {
            b = body;
            x = flyPerturbed(system, s, b, t, when);
        }
        x.v += nodeDeltaV({when, dv}, x);
        Pass p = closestPerturbed(system, x, b, when, tMin, tMax, aim);
        // Przelot obok ciała asysty: celujemy nad nim, więc zejście pod bezpieczną wysokość przy nim to też błąd - z prawdziwego
        // największego zbliżenia (orbita chwilowa przy granicy strefy kłamie przez pływy).
        if (guardAim) p.low = std::max(p.low, lowestPass(system.body(aim)) - length(p.rel.r));
        const DVec3 d = bPlane(p.rel) - goal;
        return Miss{d.x, d.y, d.z, p.low * kLowPenalty};
    };
    auto flight = [&](const DVec3& dv) { return flightAt(node.time, dv); };
    const double tol = std::max(50.0, 2e-4 * system.body(aim).soi);
    ManeuverNode out = node;
    if (fromOrbit) {
        // Prograde ustawia energię i kierunek wylotu w płaszczyźnie orbity, normalna - płaszczyznę (dwie liczby jak płaszczyzna B;
        // zmiana chwili zapłonu robiła z tego zadanie źle uwarunkowane - patrz komentarz na górze pliku).
        // Najpierw zgrubnie: sama siła zapłonu co 1 m/s (daleko od celu gradient płaszczyzny B mało mówi - Levenberg-Marquardt
        // potrafił wtedy zejść do zapłonu, po którym statek w ogóle nie ucieka). Potem LM w pudełku wokół najlepszej próby.
        constexpr double kScanDown = 40.0, kScanUp = 15.0, kBox = 25.0;
        double bestX = node.dv.x, bestMiss = norm(flight(node.dv));
        for (double x = node.dv.x - kScanDown; x <= node.dv.x + kScanUp; x += 1.0) {
            const double m = norm(flight({x, node.dv.y, node.dv.z}));
            if (m < bestMiss) {
                bestMiss = m;
                bestX = x;
            }
        }
        const auto f = [&](const std::array<double, 2>& u) {
            if (std::abs(u[0] - bestX) > kBox || std::abs(u[1] - node.dv.y) > kBox) return Miss{1e15, 1e15, 1e15, 0.0};
            return flight({u[0], u[1], node.dv.z});
        };
        const auto u = levenbergMarquardt<2>(f, {bestX, node.dv.y}, {0.02, 0.02}, {10.0, 10.0}, tol, residual);
        out.dv.x = u[0];
        out.dv.y = u[1];
    } else {
        // W locie: tuż za granicą strefy planety startu stożkowa nie zna jej przyciągania i "poprawia" tor, który naprawdę już
        // trafia w cel - wtedy lepiej zacząć od zera. Levenberg-Marquardt wybiera najmniejszą zmianę, która wystarczy.
        const DVec3 start = norm(flight({})) < norm(flight(node.dv)) ? DVec3{} : node.dv;
        const auto f = [&](const std::array<double, 3>& u) { return flight({u[0], u[1], u[2]}); };
        const auto u = levenbergMarquardt<3>(f, {start.x, start.y, start.z}, {0.02, 0.02, 0.02}, {100.0, 100.0, 100.0}, tol, residual);
        out.dv = {u[0], u[1], u[2]};
    }
    // Gorzej niż podany zapłon - zostaje on.
    const double before = norm(flight(node.dv));
    if (residual >= before) {
        residual = before;
        return node;
    }
    return out;
}

} // namespace

// Dopracowuje zapłon zaplanowany na stożkowych w pełnym modelu grawitacji. Za cel bierze punkt z toru stożkowego
// (perycentrum przy celu albo największe zbliżenie) i metodą strzałów (shoot) poprawia Δv, aż prawdziwy tor tam trafi;
// gdy strzał z ustalonej chwili chybia, przegląda inne chwile i siły zapłonu i strzela jeszcze raz od najlepszej próby.
ManeuverNode Planner::refine(const OrbitState& s, int body, double t, const ManeuverNode& node, int aim, double* missOut, bool flyby) const {
    if (missOut) *missOut = 0.0;
    if (aim < 0 || aim == body || node.time < t) return node;
    const auto path = TrajectoryPredictor(system_).predict(s, body, t, {node}, 8);
    // Cel z toru stożkowego: perycentrum przy celu (gdy tor wchodzi w jego strefę), a bez tego - największe zbliżenie.
    const ClosestApproach ca = TrajectoryPredictor(system_).closestApproach(path, aim);
    if (!ca.valid || ca.time <= node.time) return node;
    DVec3 goal{};
    bool found = false;
    for (const TrajectorySegment& seg : path) {
        // Tor celujący w środek celu kończy się uderzeniem przed perycentrum - stożkową odcinka liczymy wtedy dalej.
        const bool beyondImpact = seg.body == aim && seg.end == SegmentEnd::Impact;
        if (ca.time < seg.tStart - 1e-6 || (ca.time > seg.tEnd + 1.0 && !beyondImpact)) continue;
        goal = bPlane(system_.convert(seg.at(ca.time), seg.body, aim, ca.time));
        found = true;
        break;
    }
    if (!found) return node;
    // Zbliżenia szukamy od połowy lotu do półtora czasu lotu - prawdziwy przylot bywa późniejszy (Modra hamuje statek za strefą).
    double residual = 0.0;
    // Przy przelocie asysty okno za planowaną chwilą jest węższe: inaczej strzał potrafił dopasować płaszczyznę B na innym,
    // późniejszym zbliżeniu (przelot obok Żaru 4 h później - tor dalej zupełnie inny, Iskra nieosiągalna).
    const double tMin = node.time + 0.5 * (ca.time - node.time), tMax = ca.time + (flyby ? 0.2 : 0.5) * (ca.time - node.time) + 600.0;
    ManeuverNode out = shoot(system_, s, body, t, node, aim, goal, tMin, tMax, residual, flyby);
    // Zapłon z orbity parkingowej, a strzał w ustalonej chwili chybił: przegląd CHWILI zapłonu (do 1/4 obiegu w obie strony) i
    // szerszego zakresu siły na pełnej prognozie, potem strzał od najlepszej próby. Zdarza się, gdy plan ze stożkowych ledwo
    // ucieka ze strefy (Modra ciągnie dalej za jej granicą) - np. z orbity wstecznej (i = 180°) dobry zapłon był 150-300 s później
    // i o 70-90 m/s mocniejszy, a strzał w chwili z planu kończył się powrotem i uderzeniem w Modrą.
    const OrbitElements park = computeElements(s, system_.body(body).mu);
    const double soi = system_.body(aim).soi;
    if (residual > 0.5 * soi && system_.body(body).parent >= 0 && park.closed() && park.apoapsis < 0.5 * system_.body(body).soi) {
        const TrajectoryPredictor full(system_, true);
        double bestDist = 1e30, bestDt = 0.0, bestX = node.dv.x, bestTime = 0.0;
        for (int k = -4; k <= 4; ++k) {
            const double dt = park.period * k / 16.0;
            if (node.time + dt < t + 60.0) continue;
            for (double x = node.dv.x - 20.0; x <= node.dv.x + 120.0; x += 4.0) {
                const ManeuverNode trial{node.time + dt, {x, node.dv.y, node.dv.z}};
                const ClosestApproach c = full.closestApproach(full.predict(s, body, t, {trial}, 7), aim);
                // Tylko przylot w oknie tego przelotu (nie spotkanie obieg później).
                if (c.valid && c.time > tMin + dt && c.time < tMax + dt && c.distance < bestDist) {
                    bestDist = c.distance;
                    bestDt = dt;
                    bestX = x;
                    bestTime = c.time;
                }
            }
        }
        double r = 0.0;
        const ManeuverNode start{node.time + bestDt, {bestX, node.dv.y, node.dv.z}};
        // Okno strzału wokół znalezionego zbliżenia: strzał bierze PIERWSZE minimum odległości w oknie, a przy innym zapłonie
        // wcześniej bywa inne, dalekie (Żar z orbity wstecznej: minimum 8400 km przed właściwym przylotem).
        const double span = 0.3 * (bestTime - start.time);
        const ManeuverNode cand = bestDist < 1e29 ? shoot(system_, s, body, t, start, aim, goal, bestTime - span, bestTime + span + 600.0, r, flyby) : out;
        if (bestDist >= 1e29) r = residual;
        if (r < residual) {
            residual = r;
            out = cand;
        }
    }
    if (missOut) *missOut = residual;
    return out;
}

// Korekta w drodze liczona od razu w pełnym modelu: składowe zapłonu tak, żeby tor minął cel w zadanej odległości
// perycentrum, po zadanej stronie i w płaszczyźnie orbity celu (Levenberg-Marquardt). Gdy tor mija cel daleko,
// start z najlepszej próby z siatki małych zapłonów.
std::optional<ManeuverNode> Planner::correctionExact(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis,
                                                     int turn, double* missOut) const {
    if (target == body || burnTime < t) return std::nullopt;
    // Obecny tor (bez zapłonu): kiedy i z której strony mija cel.
    const TrajectoryPredictor predictor(system_, true);
    auto approachWith = [&](const DVec3& dv) {
        const std::vector<ManeuverNode> nodes = {{burnTime, dv}};
        return predictor.closestApproach(predictor.predict(s, body, t, lengthSq(dv) > 0.0 ? nodes : std::vector<ManeuverNode>{}, 8), target);
    };
    std::vector<TrajectorySegment> path = predictor.predict(s, body, t, {}, 8);
    ClosestApproach ca = predictor.closestApproach(path, target);
    // Tor mija cel daleko (np. za przelotem obok księżyca, który dał inny zysk niż na stożkowych): przegląd siatki małych
    // zapłonów (wzdłuż lotu x radialnie, co 4 m/s do 20 m/s) na pełnej prognozie - przelot silnie wzmacnia mały zapłon, więc
    // z zera Levenberg-Marquardt bywa za daleko od rozwiązania. Najlepsza próba daje start i chwilę przylotu (okno szukania).
    DVec3 guess{};
    if (!ca.valid || ca.distance > 0.3 * system_.body(target).soi) {
        for (double px = -20.0; px <= 20.0; px += 4.0) {
            for (double rz = -20.0; rz <= 20.0; rz += 4.0) {
                const ClosestApproach c = approachWith({px, 0.0, rz});
                if (c.valid && c.time > burnTime && (!ca.valid || c.distance < ca.distance)) {
                    ca = c;
                    guess = {px, 0.0, rz};
                }
            }
        }
        if (lengthSq(guess) > 0.0) path = predictor.predict(s, body, t, {{burnTime, guess}}, 8);
    }
    if (!ca.valid || ca.time <= burnTime) return std::nullopt;
    // Strona przelotu: zadana albo obecna; płaszczyzna - orbity celu (planety krążą w jednej płaszczyźnie).
    const OrbitState tq = system_.relativeState(target, ca.time);
    const DVec3 n = lengthSq(tq.r) > 0.0 ? normalize(cross(tq.r, tq.v)) : DVec3{0.0, 1.0, 0.0};
    int side = turn;
    if (side == 0) {
        side = 1;
        for (const TrajectorySegment& seg : path) {
            if (ca.time < seg.tStart - 1e-6 || ca.time > seg.tEnd + 1.0) continue;
            side = dot(bPlane(system_.convert(seg.at(ca.time), seg.body, target, ca.time)), n) >= 0.0 ? 1 : -1;
            break;
        }
    }
    double residual = 0.0;
    // Spotkanie musi wypaść przed końcem prognozy (horyzont toru) - inaczej mapa i autopilot nie zobaczą celu i uznają, że tor
    // go omija (po przelocie obok Gromu korekta "trafiała" w Szron dzień za horyzontem).
    // (Prognoza kończy się też po 8 zdarzeniach - wtedy jej koniec to nie horyzont i okna nie przycinamy.)
    const double horizon = !path.empty() && path.back().end == SegmentEnd::None ? path.back().tEnd - 600.0 : 1e300;
    const double tMax = std::min(ca.time + 0.5 * (ca.time - t) + 600.0, horizon);
    const ManeuverNode out = shoot(system_, s, body, t, {burnTime, guess}, target, n * (side * periapsis), t + 0.5 * (ca.time - t), tMax, residual);
    if (missOut) *missOut = residual;
    // Sprawdzenie na prognozie (tej samej co mapa): tor po korekcie ma wejść do strefy celu.
    const ClosestApproach check = approachWith(out.dv);
    if (!check.valid || check.distance > system_.body(target).soi) return std::nullopt;
    // Nie zbiegło albo wyszła ogromna korekta (cel praktycznie poza zasięgiem) - niech wywołujący spróbuje planu ze stożkowych.
    constexpr double kMaxCorrection = 300.0;
    // Wystarczy, że tor wejdzie do strefy celu - kolejna korekta (bliżej celu, autopilot robi ją w 60% drogi) usunie resztę
    // tanio. Pierwsza korekta tuż za strefą planety startu rzadko trafia dokładniej (próg 30% strefy ją odrzucał, a zapasowa
    // korekta ze stożkowych w ogóle nie widziała celu).
    if (residual > system_.body(target).soi || length(out.dv) > kMaxCorrection) return std::nullopt;
    return out;
}

// Ten sam kierunek zapłonu, szukamy tylko jego wielkości k, przy której perycentrum (w pełnym modelu) = radius:
// metoda siecznych, a gdy nie zbiegnie - przegląd co 5 m/s.
ManeuverNode Planner::refinePeriapsis(const OrbitState& s, int body, double t, const ManeuverNode& node, double radius) const {
    if (node.time < t) return node;
    const double mu = system_.body(body).mu;
    // Kierunek zapłonu zostaje (taki, jaki wybrał tunePeriapsis), szukamy tylko jego siły k: perycentrum(k) = radius.
    const DVec3 dir = length(node.dv) > 1e-3 ? normalize(node.dv) : DVec3{0.0, 0.0, 1.0};
    int b0 = body;
    const OrbitState atNode = flyPerturbed(system_, s, b0, t, node.time);
    if (b0 != body) return node;
    // Do perycentrum stożkowej (z zapasem) - dalej statek i tak hamuje albo ląduje.
    OrbitState conic = atNode;
    conic.v += nodeDeltaV(node, conic);
    const OrbitElements el = computeElements(conic, mu);
    const double toPeri = el.timeToPeriapsis > 0.0 ? el.timeToPeriapsis : (el.closed() ? el.period : 0.0);
    if (toPeri <= 0.0) return node;
    const double tMax = node.time + 1.5 * toPeri + 300.0;
    auto peri = [&](double k) {
        OrbitState x = atNode;
        x.v += nodeDeltaV({node.time, dir * k}, x);
        return length(closestPerturbed(system_, x, body, node.time, node.time, tMax, body).rel.r) - radius;
    };
    // Metoda siecznych od siły z planu (i trochę większej).
    double k0 = length(node.dv), k1 = k0 + 0.5;
    double f0 = peri(k0), f1 = peri(k1);
    for (int it = 0; it < 12 && std::abs(f1) > 50.0; ++it) {
        if (std::abs(f1 - f0) < 1e-9) break;
        const double k2 = std::clamp(k1 - f1 * (k1 - k0) / (f1 - f0), k1 - 30.0, k1 + 30.0);
        k0 = k1;
        f0 = f1;
        k1 = k2;
        f1 = peri(k1);
    }
    // Sieczne nie zbiegły (np. przy dużej różnicy między stożkową a prawdziwym torem) - przegląd siły co 5 m/s.
    if (std::abs(f1) > 2000.0) {
        for (double k = 0.0; k <= 200.0; k += 5.0) {
            const double f = peri(k);
            if (std::abs(f) < std::abs(f1)) {
                f1 = f;
                k1 = k;
            }
        }
    }
    if (std::abs(f1) >= std::abs(peri(length(node.dv)))) return node;
    ManeuverNode out = node;
    out.dv = dir * k1;
    return out;
}

// Prawdziwy koszt planu (Δv) w pełnym modelu: zapłon + korekta w drodze (taka, jaką zrobi autopilot; tańsza z dwóch
// metod) + hamowanie przy celu na okrąg z energii względem celu: v_p = sqrt(2E + 2mu/rp), minus prędkość kołowa.
// Służy do uczciwego porównania przelotu wprost i z asystą.
double Planner::exactCost(const OrbitState& s, int body, double t, const ManeuverNode& node, int target, int flyby) const {
    const CelestialBody& T = system_.body(target);
    const int center = T.parent;
    const double rp = safePeriapsis(target);
    // Hamowanie w perycentrum na okrąg z energii orbity względem celu (energia prawie się nie zmienia w strefie celu).
    auto capture = [&](const OrbitState& rel) {
        const double energy = 0.5 * lengthSq(rel.v) - T.mu / length(rel.r);
        return std::sqrt(std::max(0.0, 2.0 * energy + 2.0 * T.mu / rp)) - std::sqrt(T.mu / rp);
    };
    const auto path = TrajectoryPredictor(system_, true).predict(s, body, t, {node}, 10);
    double cost = length(node.dv);
    // Odcinek wokół ciała centralnego, na którym autopilot robi korektę: pierwszy za planowanym przelotem (asysta), a przy locie
    // wprost - pierwszy po wyjściu ze strefy startu (przypadkowe przeloty dalej już omija ta korekta).
    const TrajectorySegment* cruise = nullptr;
    const TrajectorySegment* before = nullptr;   // pierwszy odcinek wokół ciała centralnego (przed przelotem asysty)
    bool flybyDone = flyby < 0;
    for (const TrajectorySegment& seg : path) {
        if (seg.body == center && !before) before = &seg;
        if (seg.body == target) {
            double tl = 0.0, dl = 0.0;
            if (!lowestPoint(seg, tl, dl)) tl = seg.tStart;
            return cost + capture(seg.at(tl));   // tor sam trafia w strefę celu
        }
        if (seg.end == SegmentEnd::Impact) return 1e9;
        if (seg.body == flyby && seg.end == SegmentEnd::SoiExit) flybyDone = true;
        if (seg.body == center && flybyDone && !cruise) cruise = &seg;
    }
    if (!cruise && !before) return 1e9;
    // Tor mija cel: korekta na początku tego odcinka (tak jak zrobi ją autopilot), potem hamowanie przy celu. Dwie próby, liczy się
    // tańsza - każda z osobna bywa zła: korekta ze stożkowych przy stycznym przelocie do orbity Iskry wyceniała lot na 1080 m/s
    // (w locie korekta w pełnym modelu kosztowała 150), a korekta w pełnym modelu dla lotu na Szron znajdowała drogie rozwiązanie
    // lokalne (1720 zamiast ok. 900 m/s). Autopilot w locie też próbuje najpierw pełnego modelu, potem stożkowych.
    double best = 1e9;
    // Asysta: korekta jeszcze PRZED przelotem, w pełnym modelu, od razu w cel podróży (tak poprawia tor autopilot - przelot jest
    // tak czuły, że kilka m/s przed nim zastępuje setki za nim). Przy dalekich oknach i długich przelotach plan bez niej wypadał
    // drożej niż lot wprost.
    if (flyby >= 0 && before) {
        const double tb = before->tStart + 600.0;
        const OrbitState sb = before->at(tb);
        if (const auto fix = correctionExact(sb, center, tb, target, tb + 60.0, rp)) {
            for (const TrajectorySegment& seg : TrajectoryPredictor(system_, true).predict(sb, center, tb, {*fix}, 6)) {
                if (seg.body != target) continue;
                double tl = 0.0, dl = 0.0;
                if (!lowestPoint(seg, tl, dl)) tl = seg.tStart;
                best = std::min(best, cost + length(fix->dv) + capture(seg.at(tl)));
                break;
            }
        }
    }
    if (!cruise) return best;
    const double tc = cruise->tStart + 600.0;
    const OrbitState st = cruise->at(tc);
    if (const auto fix = correction(st, center, tc, target, tc + 60.0, rp)) {
        OrbitState after = propagate(st, system_.body(center).mu, 60.0);
        after.v += nodeDeltaV(*fix, after);
        for (const TrajectorySegment& seg : TrajectoryPredictor(system_).predict(after, center, tc + 60.0, {}, 3)) {
            if (seg.body != target) continue;
            best = std::min(best, cost + length(fix->dv) + capture(seg.start));
            break;
        }
    }
    if (const auto fix = correctionExact(st, center, tc, target, tc + 60.0, rp)) {
        for (const TrajectorySegment& seg : TrajectoryPredictor(system_, true).predict(st, center, tc, {*fix}, 4)) {
            if (seg.body != target) continue;
            double tl = 0.0, dl = 0.0;
            if (!lowestPoint(seg, tl, dl)) tl = seg.tStart;
            best = std::min(best, cost + length(fix->dv) + capture(seg.at(tl)));
            break;
        }
    }
    return best;
}

} // namespace space
