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
#include <vector>

#include "sim/trajectory.h"

namespace space {

struct TransferPlan {
    ManeuverNode node;
    double departure = 0.0, arrival = 0.0;
    double vInfDeparture = 0.0, vInfArrival = 0.0;
    double miss = 0.0;        // przewidywane minięcie celu [m]
    // Asysta grawitacyjna (assisted): przez które ciało lecimy i ile kosztuje cały lot (zapłon + hamowanie przy celu) w porównaniu
    // z przelotem bezpośrednim.
    int flyby = -1;
    double cost = 0.0, directCost = 0.0;
};

// Przelot przez strefę księżyca (albo planety) znaleziony na torze: ciało "obraca" prędkość statku i zmienia jej wartość względem
// planety (gwiazdy).
struct FlybyInfo {
    int body = -1;
    double time = 0.0;        // chwila perycentrum przy księżycu
    double periapsis = 0.0;   // odległość od środka księżyca [m]
    double gain = 0.0;        // zmiana prędkości względem planety: wyjście ze strefy - wejście [m/s]
    int turn = 1;             // strona przelotu: +1 - statek okrąża ciało zgodnie z ruchem planet (moment pędu w +Y), -1 - przeciwnie
};
// Wszystkie przeloty (wejście i wyjście ze strefy księżyca albo planety) na torze; exclude - cel podróży (tam się hamuje).
[[nodiscard]] std::vector<FlybyInfo> findFlybys(const SolarSystem& system, const std::vector<TrajectorySegment>& path, int exclude = -1);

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
    // turn != 0: tylko przelot z tej strony celu (FlybyInfo::turn) - przy asyście strona decyduje, czy statek zyska, czy straci prędkość.
    [[nodiscard]] std::optional<ManeuverNode> correction(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis,
                                                         int turn = 0) const;
    // Przelot do planety `target` z asystą grawitacyjną księżyca `flyby` (planner_assist.cpp). Zwraca plan tylko, gdy jest tańszy
    // od przelotu bezpośredniego; text - porównanie albo powód odmowy.
    [[nodiscard]] std::optional<TransferPlan> assisted(const OrbitState& s, int body, double t, int target, int flyby, std::string& text) const;
    // Najlepsza asysta do celu: próbuje księżyców naszej planety i planet leżących po drodze. text - wynik albo powód odmowy.
    [[nodiscard]] std::optional<TransferPlan> bestAssist(const OrbitState& s, int body, double t, int target, std::string& text) const;
    // Korekta z dowolnego miejsca toru (także przed przelotem obok księżyca): najtańszy zapłon w trzech kierunkach, który doprowadzi
    // do celu. Wolniejsza od correction(), ale nie wymaga, żeby statek był już w układzie celu, i zachowuje zaplanowany przelot obok
    // księżyca / planety. W układzie celu bez przelotu po drodze zwraca nullopt (wtedy correction()).
    // guess - punkt startowy (prograd, normalna, radialna), np. korekta celująca najpierw w samo mijane ciało. arrival > 0 - planowana
    // chwila przylotu (gdy obecny tor mija cel daleko, jego "największe zbliżenie" wypada w złym miejscu).
    [[nodiscard]] std::optional<ManeuverNode> correctionVia(const OrbitState& s, int body, double t, int target, double burnTime,
                                                            const DVec3& guess = {}, double arrival = 0.0) const;
    // W strefie celu: perycentrum na radius małym zapłonem w poprzek albo wzdłuż lotu.
    [[nodiscard]] ManeuverNode tunePeriapsis(const OrbitState& s, int body, double burnTime, double t, double radius) const;

private:
    // Czy po zapłonie statek wyjdzie ze strefy, nie wpadając w strefę księżyca ani w powierzchnię?
    [[nodiscard]] bool leavesFreely(const OrbitState& s, int body, double t, const ManeuverNode& node) const;
    struct Approach {
        double distance = 1e30, time = 0.0;
    };
    // Najmniejsza odległość od celu toru heliocentrycznego s (od chwili t) w oknie wokół arrival.
    // until - koniec ważności toru s (np. wejście w inną strefę); dalej nie szukamy.
    [[nodiscard]] Approach approach(const OrbitState& s, int center, double t, int target, double arrival, double window, double until = 1e300) const;
    // Zapłon ucieczki z orbity parkingowej: po wyjściu ze strefy `body` prędkość `inf` (względem planety) około chwili departure.
    [[nodiscard]] ManeuverNode escapeBurn(const OrbitState& s, int body, double t, const DVec3& inf, double departure) const;
    // Asysta planety krążącej wokół tej samej gwiazdy (planner_assist.cpp): dwa odcinki Lamberta, potem dostrojenie na pełnej prognozie.
    [[nodiscard]] std::optional<TransferPlan> planetAssist(const OrbitState& s, int body, double t, int target, int flyby, double directCost,
                                                           const TransferPlan& direct, std::string& text) const;
    // Koszt dotarcia do celu toru zaczynającego się stanem st (po zapłonie): hamowanie przy celu + kara za minięcie (poprawi je korekta).
    // Uwzględnia przeloty przez strefy księżyców po drodze. 1e12 - tor nie wychodzi do układu celu albo uderza w powierzchnię.
    [[nodiscard]] double costToTarget(const OrbitState& st, int body, double time, int target, double arrival, double window,
                                      Approach* out = nullptr) const;
    const SolarSystem& system_;
};

} // namespace space
