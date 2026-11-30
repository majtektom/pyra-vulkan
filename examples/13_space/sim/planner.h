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
 * Wszystko to liczy się na stożkowych (strefy wpływu), a statek leci w polu wszystkich ciał (gravity.h) - dlatego plan
 * przelotu i korektę dopracowuje jeszcze refine() w dokładnym modelu (metoda strzałów).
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
    // Zapłon już dopracowany w pełnym modelu (bestAssist) - nie wołać refine drugi raz: refine bierze cel z toru stożkowego
    // podanego zapłonu, a dopracowany zapłon na stożkowych mija planowany przelot.
    bool refined = false;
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
    // Okrąg na wysokości, na której statek będzie w chwili `time` (zapłon w dowolnym miejscu orbity - z prędkością pionową).
    [[nodiscard]] ManeuverNode circularizeAt(const OrbitState& s, int body, double t, double time) const;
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
    // retry - gdy asysta na stożkowych obiecuje dużo, a w pełnym modelu odpada: jeszcze jedna próba z punktu orbity pół obiegu
    // dalej (inny projekt przelotu; wynik bywa bardzo czuły na drobne różnice startu).
    [[nodiscard]] std::optional<TransferPlan> bestAssist(const OrbitState& s, int body, double t, int target, std::string& text, bool retry = true) const;
    // Korekta z dowolnego miejsca toru (także przed przelotem obok księżyca): najtańszy zapłon w trzech kierunkach, który doprowadzi
    // do celu. Wolniejsza od correction(), ale nie wymaga, żeby statek był już w układzie celu, i zachowuje zaplanowany przelot obok
    // księżyca / planety. W układzie celu bez przelotu po drodze zwraca nullopt (wtedy correction()).
    // guess - punkt startowy (prograd, normalna, radialna), np. korekta celująca najpierw w samo mijane ciało. arrival > 0 - planowana
    // chwila przylotu (gdy obecny tor mija cel daleko, jego "największe zbliżenie" wypada w złym miejscu).
    [[nodiscard]] std::optional<ManeuverNode> correctionVia(const OrbitState& s, int body, double t, int target, double burnTime,
                                                            const DVec3& guess = {}, double arrival = 0.0) const;
    // W strefie celu: perycentrum na radius małym zapłonem w poprzek albo wzdłuż lotu.
    [[nodiscard]] ManeuverNode tunePeriapsis(const OrbitState& s, int body, double burnTime, double t, double radius) const;
    // Dopracowanie zapłonu w dokładnym modelu grawitacji (Encke - wszystkie ciała naraz, planner_refine.cpp). Wszystkie metody
    // powyżej liczą na stożkowych (szybko); refine poprawia zapłon metodą strzałów tak, żeby PRAWDZIWY tor minął w ten
    // sam punkt przy ciele `aim` (strona i odległość przelotu - "płaszczyzna B") co tor stożkowy. Przy asyście aim to ciało
    // przelotu (od niego zależy reszta toru). Przy modelu Conic albo gdy nie ma czego poprawiać - zwraca node bez zmian.
    // missOut - pozostałe chybienie [m].
    // flyby - aim to ciało asysty (przelot obok niego): tor nie może przy nim zejść pod bezpieczną wysokość.
    [[nodiscard]] ManeuverNode refine(const OrbitState& s, int body, double t, const ManeuverNode& node, int aim, double* missOut = nullptr,
                                      bool flyby = false) const;
    // Korekta w locie liczona od razu w pełnym modelu (bez planu ze stożkowych): zapłon w chwili burnTime, po którym statek minie cel
    // na wysokości periapsis (od środka), po stronie turn (0 - tej, po której mija go teraz). Cały tor - także przelot obok innego
    // ciała po drodze (asysta) - liczy się krokami Encke'a. nullopt - model Conic albo korekta nie zbiega (missOut - chybienie).
    [[nodiscard]] std::optional<ManeuverNode> correctionExact(const OrbitState& s, int body, double t, int target, double burnTime, double periapsis,
                                                              int turn = 0, double* missOut = nullptr) const;
    // Koszt przelotu w pełnym modelu [m/s]: zapłon node + korekta ze stożkowych za ostatnim przelotem po drodze (gdy tor mija cel)
    // + hamowanie na okrąg przy celu. Tym porównujemy asystę z lotem wprost - na stożkowych asysta Gromu obiecywała 150 m/s
    // oszczędności, a w pełnym modelu (zysk z przelotu jest inny) wychodziła droższa. 1e9 - cel nieosiągalny.
    // flyby - planowane ciało asysty (korekta liczona za nim), -1 - lot wprost (korekta zaraz za strefą startu).
    [[nodiscard]] double exactCost(const OrbitState& s, int body, double t, const ManeuverNode& node, int target, int flyby = -1) const;
    // Przelot do punktu Lagrange'a L1 księżyca `moon` (planner_lagrange.cpp, lagrange.h): Hohmann z niskiej orbity planety body z
    // apocentrum w L1 w chwili, gdy L1 tam jest; first - dopracowany w pełnym modelu, second - wyrównanie prędkości z L1 na miejscu.
    [[nodiscard]] std::optional<HohmannPlan> toLagrange(const OrbitState& s, int body, double t, int moon, std::string& text) const;
    // Utrzymanie się w L1: zapłon w chwili burnTime, po którym statek wróci do L1 za kwadrans (pełny model).
    [[nodiscard]] ManeuverNode holdL1(const OrbitState& s, int body, double t, int moon, double burnTime) const;
    // Zapłon w burnTime, po którym statek jest w L1 w chwili arriveTime (metoda Newtona w pełnym modelu, start od guess).
    // inPlane - tylko prograde i radialna (dla przelotu o pół obiegu). missOut - pozostała odległość od L1 [m].
    [[nodiscard]] ManeuverNode aimAtL1(const OrbitState& s, int body, double t, double burnTime, double arriveTime, int moon, const DVec3& guess,
                                       bool inPlane, double* missOut) const;
    // To samo w strefie celu: zapłon tunePeriapsis (kierunek zostaje, zmienia się siła) tak, żeby PRAWDZIWE perycentrum (z pływami
    // gwiazdy i planety) wypadło na radius - na stożkowej przy Żarze 18 km nad powierzchnią naprawdę kończyło się uderzeniem.
    [[nodiscard]] ManeuverNode refinePeriapsis(const OrbitState& s, int body, double t, const ManeuverNode& node, double radius) const;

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
