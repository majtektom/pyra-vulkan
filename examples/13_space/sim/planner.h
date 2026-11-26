#pragma once
/**
 * planner.h - komputer nawigacyjny: gotowe manewry (węzły) policzone z mechaniki orbitalnej.
 *
 * Lot na inną planetę planujemy jak prawdziwe misje:
 *   1. heliocentrycznie: przeglądamy daty startu i czasy przelotu; zagadnienie Lamberta daje prędkość, z jaką trzeba opuścić
 *      planetę, a wybieramy najtańszą parę (to "okno startowe"),
 *   2. ucieczka z orbity: jeden zapłon wzdłuż lotu w takim miejscu orbity parkingowej, żeby hiperbola wyszła w dobrą stronę,
 *   3. poprawka w połowie drogi (zawsze potrzebna - zapłon nie jest chwilowy, a strefy wpływu to przybliżenie),
 *   4. poprawka perycentrum przy celu i hamowanie w perycentrum (najtaniej - efekt Obertha).
 */
#include <optional>
#include <string>

#include "sim/trajectory.h"

namespace space {

struct TransferPlan {
    ManeuverNode node;
    double departure = 0.0, arrival = 0.0;
    double vInfDeparture = 0.0, vInfArrival = 0.0;
    double miss = 0.0;        // przewidywane minięcie celu [m]
};

// Manewr Hohmanna: pierwszy zapłon wydłuża orbitę do nowej wysokości, drugi (pół obiegu później) robi z niej okrąg.
struct HohmannPlan {
    ManeuverNode first, second;
    [[nodiscard]] double totalDv() const { return length(first.dv) + length(second.dv); }
};

class Planner {
public:
    static constexpr double kLead = 120.0;   // najwcześniejszy zapłon od teraz [s] - czas na obrót statku
    explicit Planner(const SolarSystem& system) : system_(system) {}

    // Okrąg w perycentrum / apocentrum (następnym).
    [[nodiscard]] ManeuverNode circularize(const OrbitState& s, int body, double t, bool atApoapsis) const;
    // Zmiana drugiej apsydy: zapłon w apocentrum ustawia perycentrum na radius (i odwrotnie). text - powód niepowodzenia.
    [[nodiscard]] std::optional<ManeuverNode> setOppositeApsis(const OrbitState& s, int body, double t, bool atApoapsis, double radius,
                                                               std::string& text) const;
    // Okrąg o promieniu radius dwoma zapłonami (z tańszej z dwóch apsyd). text - powód niepowodzenia.
    [[nodiscard]] std::optional<HohmannPlan> hohmann(const OrbitState& s, int body, double t, double radius, std::string& text) const;
    // Przelot do planety krążącej wokół tego samego ciała co nasza (startujemy z orbity wokół `body`).
    [[nodiscard]] std::optional<TransferPlan> interplanetary(const OrbitState& s, int body, double t, int target) const;
    // Przelot do księżyca planety, wokół której krążymy.
    [[nodiscard]] std::optional<TransferPlan> toChild(const OrbitState& s, int body, double t, int target) const;
    // Spotkanie z obiektem na orbicie tego samego ciała (stan q w tej samej chwili t): first - wejście na tor spotkania, second -
    // wyrównanie prędkości na miejscu. Bez bezpośredniego toru zwraca sam pierwszy zapłon (second.time = 0): zmianę okresu obiegu.
    [[nodiscard]] std::optional<HohmannPlan> rendezvous(const OrbitState& s, const OrbitState& q, int body, double t, std::string& text) const;
    // Wyrównanie prędkości w chwili `time` (największego zbliżenia).
    [[nodiscard]] ManeuverNode matchVelocity(const OrbitState& s, const OrbitState& q, int body, double t, double time) const;
    // Zmiana nachylenia orbity na `inclination` [rad]: obrót prędkości w węźle orbity (tam płaszczyzny się przecinają). Wybiera tańszy węzeł.
    [[nodiscard]] std::optional<ManeuverNode> changeInclination(const OrbitState& s, int body, double t, double inclination, std::string& text) const;
    // Powrót z księżyca do planety, wokół której krąży; perycentrum przy planecie = periapsis.
    [[nodiscard]] std::optional<TransferPlan> toParent(const OrbitState& s, int body, double t) const;
    // Bezpieczne perycentrum przy ciele: nad atmosferą i górami (przy małej strefie wpływu z mniejszym zapasem).
    [[nodiscard]] double safePeriapsis(int body) const;
    // Dowolny cel: wybiera właściwą metodę; text - powód niepowodzenia.
    [[nodiscard]] std::optional<TransferPlan> transfer(const OrbitState& s, int body, double t, int target, std::string& text) const;
    // Poprawka kursu w locie (ten sam układ co orbita celu): perycentrum przy celu = periapsis.
    [[nodiscard]] std::optional<ManeuverNode> correction(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis) const;
    // W strefie celu: perycentrum na radius małym zapłonem w poprzek albo wzdłuż lotu.
    [[nodiscard]] ManeuverNode tunePeriapsis(const OrbitState& s, int body, double burnTime, double t, double radius) const;

private:
    // Czy po zapłonie statek wyjdzie ze strefy, nie wpadając w strefę księżyca ani w powierzchnię?
    [[nodiscard]] bool leavesFreely(const OrbitState& s, int body, double t, const ManeuverNode& node) const;
    struct Approach {
        double distance = 1e30, time = 0.0;
    };
    // Najmniejsza odległość od celu toru heliocentrycznego s (od chwili t) w oknie wokół arrival.
    [[nodiscard]] Approach approach(const OrbitState& s, int center, double t, int target, double arrival, double window) const;
    const SolarSystem& system_;
};

} // namespace space
