// plan_check - diagnostyka planisty przelotów (bez okna): czy plan jak spod klawisza O (Planner::transfer + Planner::refine)
// naprawdę dociera do celu w pełnym modelu grawitacji.
//
// Dla każdej kombinacji: orbita parkingowa wokół Modrej (zwykła i = 0° albo wsteczna i = 180°), cel, chwila startu planowania
// - liczy plan, dopracowuje go, robi prognozę ze wszystkimi ciałami i sprawdza, czy tor wchodzi w strefę wpływu celu.
// Wypisuje przypadki nieudane i podsumowanie "dociera: N / M". Kod wyjścia 1, gdy coś nie dociera.
//
// Użycie (z katalogu głównego repo):
//   ./bin/space_plan_check                 wszystkie przypadki
//   ./bin/space_plan_check -v              także udane (koszt, chybienie, czas liczenia)
//   ./bin/space_plan_check 4 180 5000      jeden przypadek: cel (numer ciała, bodies.h), nachylenie [°], chwila startu [s]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "sim/flight_sim.h"
#include "sim/gravity.h"
#include "sim/planner.h"

using namespace space;

namespace {

struct Case {
    int target;
    double inclination;   // [°]
    double start;         // chwila planowania [s]
};

// Jeden przypadek; true - tor w pełnym modelu wchodzi w strefę celu.
bool check(const Case& c, bool verbose) {
    FlightSim sim;
    sim.placeInOrbit(kHome, 48000.0, 1, c.inclination * kPi / 180.0);
    // Statek leci po orbicie do chwili planowania (pełny model - jak w grze).
    const OrbitState s = c.start > 0.0 ? propagatePerturbed(sim.system(), kHome, sim.state(), 0.0, c.start) : sim.state();
    const Planner planner(sim.system());
    std::string why;
    const auto begin = std::chrono::steady_clock::now();
    const auto plan = planner.transfer(s, kHome, c.start, c.target, why);
    bool reaches = false;
    double miss = -1.0, dv = 0.0;
    if (plan) {
        const ManeuverNode node = planner.refine(s, kHome, c.start, plan->node, c.target, &miss);
        dv = length(node.dv);
        for (const TrajectorySegment& seg : TrajectoryPredictor(sim.system(), true).predict(s, kHome, c.start, {node}, 8)) reaches |= seg.body == c.target;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
    if (!reaches || verbose) {
        std::printf("%-4s i=%3.0f° cel %-6s start %6.0f s: zapłon %6.1f m/s, chybienie po refine %7.0f km, %5.0f ms%s%s\n", reaches ? "OK" : "BRAK",
                    c.inclination, sim.system().body(c.target).name.c_str(), c.start, dv, miss / 1000.0, ms, plan ? "" : " - brak planu: ",
                    plan ? "" : why.c_str());
    }
    return reaches;
}

} // namespace

// Sprawdzenie planisty bez okna: dla celów (Rdza, Żar, Iskra, Szron), orbity zwykłej i wstecznej i kilku chwil startu
// robi plan "O" i symuluje lot. Wypisuje "dociera: N / M"; kod wyjścia 0 tylko, gdy dotarły wszystkie
// (-v - szczegóły wszystkich, "cel nachylenie start" - jeden przypadek).
int main(int argc, char** argv) {
    bool verbose = false;
    std::vector<Case> cases;
    if (argc >= 4) {
        cases.push_back({std::atoi(argv[1]), std::atof(argv[2]), std::atof(argv[3])});
        verbose = true;
    } else {
        verbose = argc >= 2 && std::strcmp(argv[1], "-v") == 0;
        for (const double inc : {0.0, 180.0}) {
            for (const int target : {kTarget, kInner, kSpark, kIce}) {
                for (const double start : {0.0, 60.0, 1800.0, 5000.0}) cases.push_back({target, inc, start});
            }
        }
    }
    int ok = 0;
    for (const Case& c : cases) ok += check(c, verbose) ? 1 : 0;
    std::printf("dociera: %d / %zu\n", ok, cases.size());
    return ok == static_cast<int>(cases.size()) ? 0 : 1;
}
