// Zapis lotu na dysk: FlightSim -> FlightRecord -> JSON i z powrotem (opis w flight_record.h).
#include "sim/flight_record.h"

#include <algorithm>
#include <nlohmann/json.hpp>

#include "sim/flight_sim.h"

namespace space {

using nlohmann::json;

namespace {
json vec(const DVec3& v) { return json::array({v.x, v.y, v.z}); }
json vec(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
json quat(const Quaternion& q) { return json::array({q.x, q.y, q.z, q.w}); }
json orbit(const OrbitState& s) { return json{{"r", vec(s.r)}, {"v", vec(s.v)}}; }

DVec3 dvec(const json& j) { return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()}; }
Vec3 fvec(const json& j) { return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()}; }
Quaternion quatFrom(const json& j) { return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>(), j.at(3).get<float>()}; }
OrbitState orbitFrom(const json& j) { return {dvec(j.at("r")), dvec(j.at("v"))}; }
} // namespace

std::string flightRecordToJson(const FlightRecord& r) {
    json nodes = json::array();
    for (const ManeuverNode& n : r.nodes) nodes.push_back({{"time", n.time}, {"dv", vec(n.dv)}});
    json j{
        {"version", FlightRecord::kVersion},
        {"time", r.time},
        {"pending", r.pending},
        {"refBody", r.refBody},
        {"targetBody", r.targetBody},
        {"launched", r.launched},
        {"landed", r.landed},
        {"surfaceMode", r.surfaceMode},
        {"ship", orbit(r.ship)},
        {"orientation", quat(r.orientation)},
        {"angularVelocity", vec(r.angularVelocity)},
        {"activeStage", r.activeStage},
        {"fuel", r.fuel},
        {"legs", r.legs},
        {"chute", r.chute},
        {"heatBottom", r.heatBottom},
        {"heatNose", r.heatNose},
        {"heatShield", r.heatShield},
        {"throttle", r.throttle},
        {"sas", r.sas},
        {"relative", r.relative},
        {"nodes", nodes},
    };
    if (r.parked) {
        j["parked"] = {{"body", r.parkedBody}, {"orbit", orbit(r.parkedOrbit)}, {"orientation", quat(r.parkedOrientation)}, {"armed", r.parkedArmed}};
    }
    return j.dump(2);
}

bool flightRecordFromJson(const std::string& text, FlightRecord& out) {
    // Błędy formatu (brak pola, zły typ) zgłasza nlohmann wyjątkiem - zapis jest wtedy po prostu niepoprawny.
    try {
        const json j = json::parse(text);
        if (j.value("version", 0) != FlightRecord::kVersion) return false;
        FlightRecord r;
        r.time = j.at("time").get<double>();
        r.pending = j.value("pending", 0.0);
        r.refBody = j.at("refBody").get<int>();
        r.targetBody = j.at("targetBody").get<int>();
        r.launched = j.at("launched").get<bool>();
        r.landed = j.at("landed").get<bool>();
        r.surfaceMode = j.at("surfaceMode").get<bool>();
        r.ship = orbitFrom(j.at("ship"));
        r.orientation = quatFrom(j.at("orientation"));
        r.angularVelocity = fvec(j.at("angularVelocity"));
        r.activeStage = j.at("activeStage").get<int>();
        r.fuel = j.at("fuel").get<std::vector<double>>();
        r.legs = j.at("legs").get<bool>();
        r.chute = j.at("chute").get<bool>();
        r.heatBottom = j.value("heatBottom", 250.0);
        r.heatNose = j.value("heatNose", 250.0);
        r.heatShield = j.value("heatShield", 1.0);
        r.throttle = j.at("throttle").get<double>();
        r.sas = j.at("sas").get<int>();
        r.relative = j.at("relative").get<bool>();
        for (const json& n : j.at("nodes")) r.nodes.push_back({n.at("time").get<double>(), dvec(n.at("dv"))});
        if (j.contains("parked")) {
            const json& p = j.at("parked");
            r.parked = true;
            r.parkedBody = p.at("body").get<int>();
            r.parkedOrbit = orbitFrom(p.at("orbit"));
            r.parkedOrientation = quatFrom(p.at("orientation"));
            r.parkedArmed = p.at("armed").get<bool>();
        }
        out = std::move(r);
        return true;
    } catch (const json::exception&) {
        return false;
    }
}

// Zrzut całego stanu lotu do FlightRecord (czas, ciało odniesienia, statek, stopnie, czekający stopień, węzły...) -
// zwykłe wartości, które da się zapisać do JSON i potem odtworzyć przez restore.
FlightRecord FlightSim::record() const {
    FlightRecord r;
    r.time = time_;
    r.pending = accumulator_;
    r.refBody = refBody_;
    r.targetBody = targetBody;
    r.launched = launched_;
    r.landed = landed_;
    r.surfaceMode = mode_ == MotionMode::Surface;
    r.ship = state();
    if (physics_.valid(ship_)) {
        r.orientation = physics_.body(ship_).orientation;
        r.angularVelocity = physics_.body(ship_).angularVelocity;
    }
    r.activeStage = vessel_.activeStage();
    for (int i = 0; i < kStageCount; ++i) r.fuel.push_back(vessel_.fuel(i));
    r.legs = vessel_.legsDeployed;
    r.chute = vessel_.chuteDeployed;
    r.heatBottom = heat_.bottom;
    r.heatNose = heat_.nose;
    r.heatShield = heat_.shield;
    r.throttle = controls.throttle;
    r.sas = static_cast<int>(controls.sas);
    r.relative = controls.relative;
    r.nodes = nodes;
    if (parked_.exists) {
        r.parked = true;
        r.parkedBody = parked_.body;
        r.parkedOrbit = parkedState();
        r.parkedOrientation = parkedOrientation();
        r.parkedArmed = parked_.armed;
    }
    return r;
}

// Odbudowa: rakieta na wyrzutni - zwykły reset (wyrzutnia, zaczepy); w locie - pusty świat fizyki i statek w zapisanym miejscu,
// w tym samym trybie bańki. Resztę (kafle terenu pod statkiem, bryła stopnia, gdy jest blisko) dobuduje pierwszy krok lotu.
bool FlightSim::restore(const FlightRecord& r) {
    const auto validBody = [&](int b) { return b >= 0 && b < system_.count(); };
    if (!validBody(r.refBody) || !validBody(r.targetBody) || (r.parked && !validBody(r.parkedBody)) || r.activeStage < 0 ||
        r.activeStage >= kStageCount || static_cast<int>(r.fuel.size()) != kStageCount || r.sas < 0 || r.sas > static_cast<int>(SasMode::Dock)) {
        return false;
    }
    if (!r.launched) {
        resetToPad();
    } else {
        createWorld();
        refBody_ = r.refBody;
        while (vessel_.activeStage() < r.activeStage) vessel_.dropStage();
        vessel_.legsDeployed = r.legs;
        vessel_.chuteDeployed = r.chute;
        launched_ = true;
        landed_ = r.landed;
        // Bańka zaczyna się w środku masy statku; createShip ustawia DÓŁ statku, więc cofamy się o przesunięcie środka masy.
        Vec3 offset;
        (void)stackShape(r.activeStage, r.legs, offset);
        const DVec3 base = r.ship.r - toDouble(engine3d::rotateVector(r.orientation, offset));
        origin_ = r.ship.r;
        if (r.surfaceMode) {
            mode_ = MotionMode::Surface;
            frameVel_ = {};
            physics_.setGravity(toFloat(normalize(r.ship.r) * (-ref().mu / lengthSq(r.ship.r))));
            createShip(base, r.orientation, toFloat(r.ship.v), r.angularVelocity);
            if (refBody_ == kHome && length(r.ship.r - terrain(kHome).launchDir() * ref().radius) < 20000.0) createPad();
            updateTerrainColliders();
        } else {
            mode_ = MotionMode::FreeFall;
            frameVel_ = r.ship.v;
            physics_.setGravity({});
            createShip(base, r.orientation, {}, r.angularVelocity);
        }
    }
    for (int i = 0; i < kStageCount; ++i) vessel_.setFuel(i, r.fuel[static_cast<size_t>(i)]);
    heat_.bottom = r.heatBottom;
    heat_.nose = r.heatNose;
    heat_.shield = std::clamp(r.heatShield, 0.0, 1.0);
    updateMass();
    time_ = r.time;
    accumulator_ = r.pending;
    if (r.landed) landTime_ = r.time;
    targetBody = r.targetBody;
    controls.throttle = r.throttle;
    controls.sas = static_cast<SasMode>(r.sas);
    controls.relative = r.relative;
    nodes = r.nodes;
    if (r.parked) {
        parked_ = {};
        parked_.exists = true;
        parked_.body = r.parkedBody;
        parked_.orbit = r.parkedOrbit;
        parked_.time = r.time;
        parked_.orientation = r.parkedOrientation;
        parked_.armed = r.parkedArmed;
        (void)stageShape(kOrbiterStage, parked_.centerOffset);
    }
    return true;
}

} // namespace space
