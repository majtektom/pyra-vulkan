// Autopilot: spotkanie na orbicie z czekającym stopniem i cumowanie silniczkami manewrowymi.
#include "sim/autopilot.h"

#include <algorithm>
#include <cmath>

namespace space {

// Silniczki manewrowe (RCS) w stronę brakującej prędkości: różnicę obracamy do układu statku i skalujemy tak,
// że pełny ciąg idzie, gdy do wyrównania brakuje więcej niż pół sekundy; bardzo małe komendy zerujemy (bez drgań).
void Autopilot::translateTo(const DVec3& wantVelocity, const DVec3& velocity) {
    const DVec3 dv = wantVelocity - velocity;
    const double aMax = FlightSim::kRcsForce / sim_.vessel().mass();
    const Quaternion inv = engine3d::conjugate(sim_.physics().body(sim_.shipBody()).orientation);
    Vec3 cmd = engine3d::rotateVector(inv, toFloat(dv * (1.0 / (aMax * 0.5))));   // pełny ciąg, gdy brakuje więcej niż pół sekundy
    const float len = length(cmd);
    if (len > 1.0f) cmd = cmd * (1.0f / len);
    sim_.controls.translation = len < 0.04f ? Vec3{} : cmd;
}

// Z daleka: dwa zapłony (spotkanie i wyrównanie prędkości). Blisko: silniczkami, dołem do złącza - najpierw na oś złącza, potem wzdłuż niej.
void Autopilot::updateDocking(double dt) {
    if (!sim_.parkedHere()) {   // zniknął = zacumowaliśmy
        sim_.controls.translation = {};
        if (sim_.vessel().activeStage() != kOrbiterStage) {
            fail("stopień 2 jest niedostępny");
        } else if (task_ == AutoTask::Mission) {
            release();
            setStep(Step::PlanTransfer, "Planowanie przelotu");
        } else {
            finish("Zacumowano");
        }
        return;
    }
    const DockInfo d = sim_.dockInfo();
    if (!d.valid) {
        fail("do cumowania potrzebny jest sam lądownik");
        return;
    }
    if (step_ == Step::Rendezvous) {
        sim_.controls.translation = {};
        if (!sim_.nodes.empty()) {
            if (updateNode(dt)) {
                if (!sim_.nodes.empty()) {
                    // Po pierwszym zapłonie (nigdy idealnym) przeliczamy chwilę i wielkość wyrównania.
                    const OrbitState s = sim_.state(), q = sim_.parkedState();
                    const auto near = TrajectoryPredictor(sim_.system()).closestToOrbit(sim_.predict(false, 1), sim_.refBody(), q, sim_.time());
                    if (near.valid && near.time > sim_.time() + 20.0) sim_.nodes.assign(1, planner_.matchVelocity(s, q, sim_.refBody(), sim_.time(), near.time));
                }
                burning_ = false;
                timer_ = 0.0;
            }
            return;
        }
        if (d.distance < 4000.0 && length(d.velocity) < 15.0) {
            setStep(Step::Docking, "Podejście do cumowania");
            return;
        }
        if (++rendezvousTries_ > 7) {
            fail("nie mogę dolecieć do stopnia 2");
            return;
        }
        std::string text;
        const auto plan = planner_.rendezvous(sim_.state(), sim_.parkedState(), sim_.refBody(), sim_.time(), text);
        if (!plan) {
            fail(text);
            return;
        }
        sim_.nodes = {plan->first};
        if (plan->second.time > 0.0) sim_.nodes.push_back(plan->second);
        status_ = "Lot na spotkanie";
        return;
    }
    // --- Podejście ---
    throttleTo(0.0);
    sim_.warpTo(0.0);
    if (sim_.onRails()) sim_.setWarpIndex(0);
    if (sim_.vessel().legsDeployed) sim_.toggleLegs();
    if (d.distance > 8000.0) {
        setStep(Step::Rendezvous, "Ponowne spotkanie");
        return;
    }
    point(d.axis);
    const double aMax = FlightSim::kRcsForce / sim_.vessel().mass();
    const double side = length(d.lateral);
    const DVec3 sideDir = side > 0.05 ? d.lateral / side : normalize(cross(d.axis, std::abs(d.axis.x) < 0.8 ? DVec3{1, 0, 0} : DVec3{0, 1, 0}));
    DVec3 goal;   // dokąd ma dojść złącze statku (względem złącza stopnia)
    double limit = 20.0;
    if (d.gap < 12.0 && side > 1.2) {
        goal = d.axis * 25.0 + sideDir * (d.gap < 4.0 ? std::max(side, 25.0) : 0.0);   // z boku albo od dołu: łukiem nad złącze
        if (d.gap < 4.0 && side < 14.0) goal = d.axis * d.gap + sideDir * 25.0;         // za blisko kadłuba - najpierw w bok
        status_ = "Obchodzę stopień";
        limit = 3.0;
    } else if (side > 0.35 || d.angle > 4.0) {
        goal = d.axis * std::min(std::max(d.gap * 0.9, 8.0), 25.0);                     // na oś, w bezpiecznej odległości
        status_ = "Ustawianie na osi złącza";
        limit = d.distance > 100.0 ? 20.0 : 1.5;
    } else {
        goal = d.axis * 0.05;
        status_ = "Cumowanie";
        limit = d.gap > 8.0 ? 0.8 : 0.22;
    }
    const DVec3 to = goal - d.offset;
    const double dist = length(to);
    // Prędkość, z której silniczki zdążą wyhamować (połowa możliwości), a blisko - proporcjonalna do odległości.
    double speed = std::min({limit, std::sqrt(2.0 * 0.4 * aMax * dist), dist * 0.2 + 0.03});
    translateTo(dist > 0.01 ? to * (speed / dist) : DVec3{}, d.velocity);
    if (allowWarp) sim_.setWarpIndex(d.distance > 150.0 && sim_.warpIndex() <= 2 ? 2 : 0);
    timer_ += dt;
    if (timer_ > 3600.0) fail("cumowanie trwa za długo");
}

} // namespace space
