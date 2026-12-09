// Zapis i wczytanie stanu gry (JSON). Mapa wysokości powstaje od nowa z ziarna; zapisujemy obiekty,
// terytorium, złoża i stan generatora losowego. Nowe pole stanu = dopisać je w odpowiedniej funkcji to/from.
#include <sstream>

#include <nlohmann/json.hpp>

#include "world/imp_world.h"

namespace imperium {

using nlohmann::json;

namespace {

json vec3(const Vec3& v) { return json::array({v.x, v.y, v.z}); }
Vec3 vec3(const json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }
json cell(const Cell& c) { return json::array({c.x, c.z}); }
Cell cell(const json& j) { return {j[0].get<int>(), j[1].get<int>()}; }

// Zestaw towarów jako tablica liczb (indeks = Good).
json counts(const GoodCounts& c) { return c.v; }
// Tablica JSON -> zestaw towarów (krótsza tablica ze starego zapisu = zera na końcu).
GoodCounts counts(const json& j) {
    GoodCounts c;
    for (size_t i = 0; i < c.v.size() && i < j.size(); ++i) c.v[i] = j[i].get<int>();
    return c;
}

// Osoba -> JSON (wszystkie pola stanu, także trasa i zlecenie).
json personTo(const Person& p) {
    json path = json::array();
    for (const Vec3& v : p.path) path.push_back(vec3(v));
    return {{"alive", p.alive}, {"faction", p.faction}, {"role", static_cast<int>(p.role)}, {"state", static_cast<int>(p.state)},
            {"cls", p.cls}, {"pos", vec3(p.pos)}, {"yaw", p.yaw}, {"path", path}, {"pathIndex", p.pathIndex},
            {"onRoad", p.onRoad}, {"timer", p.timer}, {"atFlag", p.atFlag}, {"order", p.order}, {"pickupFlag", p.pickupFlag},
 {"pickupStore", p.pickupStore}, {"pickupLoad", p.pickupLoad}, {"carry", static_cast<int>(p.carry)}, {"carryCount", p.carryCount},
            {"building", p.building}, {"target", p.target}, {"workSpot", vec3(p.workSpot)}};
}
// JSON -> osoba.
Person personFrom(const json& j) {
    Person p;
    p.alive = j["alive"];
    p.faction = j["faction"];
    p.role = static_cast<Role>(j["role"].get<int>());
    p.state = static_cast<PersonState>(j["state"].get<int>());
    p.cls = j["cls"];
    p.pos = vec3(j["pos"]);
    p.yaw = j["yaw"];
    for (const auto& v : j["path"]) p.path.push_back(vec3(v));
    p.pathIndex = j["pathIndex"];
    p.onRoad = j["onRoad"];
    p.timer = j["timer"];
    p.atFlag = j["atFlag"];
    p.order = j["order"];
    p.pickupFlag = j["pickupFlag"];
    p.pickupStore = j["pickupStore"];
    p.pickupLoad = j["pickupLoad"];
    p.carry = static_cast<Good>(j["carry"].get<int>());
    p.carryCount = j["carryCount"];
    p.building = j["building"];
    p.target = j["target"];
    p.workSpot = vec3(j["workSpot"]);
    return p;
}

// Budynek -> JSON (budowa, zapasy, robotnicy, stan domu, poletka, magazyn).
json buildingTo(const Building& b) {
    return {{"alive", b.alive}, {"type", static_cast<int>(b.type)}, {"faction", b.faction}, {"cell", cell(b.cell)},
            {"pos", vec3(b.pos)}, {"flag", b.flag}, {"constructed", b.constructed}, {"progress", b.progress},
            {"delivered", counts(b.delivered)}, {"input", counts(b.input)}, {"incoming", b.incoming}, {"workers", b.workers},
            {"timer", b.timer}, {"stall", static_cast<int>(b.stall)}, {"enabled", b.enabled}, {"produced", b.produced},
            {"residents", b.residents}, {"cls", b.cls}, {"needSat", b.needSat}, {"needAcc", b.needAcc},
            {"declineTimer", b.declineTimer}, {"growTimer", b.growTimer}, {"upgrading", b.upgrading}, {"manned", b.manned},
            {"plots", b.plots}, {"stock", counts(b.stock)}, {"storeIncoming", b.storeIncoming}};
}
// JSON -> budynek.
Building buildingFrom(const json& j) {
    Building b;
    b.alive = j["alive"];
    b.type = static_cast<BuildingType>(j["type"].get<int>());
    b.faction = j["faction"];
    b.cell = cell(j["cell"]);
    b.pos = vec3(j["pos"]);
    b.flag = j["flag"];
    b.constructed = j["constructed"];
    b.progress = j["progress"];
    b.delivered = counts(j["delivered"]);
    b.input = counts(j["input"]);
    b.incoming = j["incoming"].get<std::array<int, kGoodCount>>();
    b.workers = j["workers"].get<std::vector<int>>();
    b.timer = j["timer"];
    b.stall = static_cast<StallReason>(j["stall"].get<int>());
    b.enabled = j["enabled"];
    b.produced = j["produced"];
    b.residents = j["residents"];
    b.cls = j["cls"];
    b.needSat = j["needSat"].get<std::vector<float>>();
    b.needAcc = j["needAcc"].get<std::vector<float>>();
    b.declineTimer = j["declineTimer"];
    b.growTimer = j["growTimer"];
    b.upgrading = j["upgrading"];
    b.manned = j["manned"];
    b.plots = j["plots"].get<std::vector<int>>();
    b.stock = counts(j["stock"]);
    b.storeIncoming = j["storeIncoming"];
    return b;
}

// Flaga -> JSON (leżące towary i rezerwacje).
json flagTo(const Flag& f) {
    json goods = json::array();
    for (Good g : f.goods) goods.push_back(static_cast<int>(g));
    return {{"alive", f.alive}, {"faction", f.faction}, {"cell", cell(f.cell)}, {"pos", vec3(f.pos)}, {"building", f.building},
            {"goods", goods}, {"reserved", f.reserved}, {"roads", f.roads}};
}
// JSON -> flaga.
Flag flagFrom(const json& j) {
    Flag f;
    f.alive = j["alive"];
    f.faction = j["faction"];
    f.cell = cell(j["cell"]);
    f.pos = vec3(j["pos"]);
    f.building = j["building"];
    for (const auto& g : j["goods"]) f.goods.push_back(static_cast<Good>(g.get<int>()));
    f.reserved = j["reserved"].get<std::array<int, kGoodCount>>();
    f.roads = j["roads"].get<std::vector<int>>();
    return f;
}

// Droga -> JSON (komórki trasy; punkty i długość liczy wczytanie).
json roadTo(const Road& r) {
    json cells = json::array();
    for (const Cell& c : r.cells) cells.push_back(cell(c));
    return {{"alive", r.alive}, {"faction", r.faction}, {"flagA", r.flagA}, {"flagB", r.flagB}, {"cells", cells}, {"paved", r.paved}};
}

// Zlecenie transportu -> JSON.
json orderTo(const Order& o) {
    return {{"alive", o.alive}, {"faction", o.faction}, {"good", static_cast<int>(o.good)}, {"amount", o.amount}, {"purpose", static_cast<int>(o.purpose)},
            {"dest", o.dest}, {"sourceStore", o.sourceStore}, {"sourceFlag", o.sourceFlag}, {"carrier", o.carrier},
            {"funded", o.funded}, {"picked", o.picked}, {"created", o.created}};
}
// JSON -> zlecenie transportu.
Order orderFrom(const json& j) {
    Order o;
    o.alive = j["alive"];
    o.faction = j["faction"];
    o.good = static_cast<Good>(j["good"].get<int>());
    o.amount = j["amount"];
    o.purpose = static_cast<OrderPurpose>(j["purpose"].get<int>());
    o.dest = j["dest"];
    o.sourceStore = j["sourceStore"];
    o.sourceFlag = j["sourceFlag"];
    o.carrier = j["carrier"];
    o.funded = j["funded"];
    o.picked = j["picked"];
    o.created = j["created"];
    return o;
}

// Surowiec na mapie (drzewo, skała) -> JSON.
json nodeTo(const ResourceNode& n) {
    return {{"alive", n.alive}, {"kind", static_cast<int>(n.kind)}, {"cell", cell(n.cell)}, {"amount", n.amount},
            {"growth", n.growth}, {"reserved", n.reserved}, {"variant", n.variant}};
}

// Poletko -> JSON.
json plotTo(const FieldPlot& p) {
    return {{"alive", p.alive}, {"farm", p.farm}, {"cell", cell(p.cell)}, {"pos", vec3(p.pos)}, {"growth", p.growth},
            {"sown", p.sown}, {"reserved", p.reserved}};
}

// Stan frakcji -> JSON (epoka, technologie, kultura, tragarze, statystyki).
json factionTo(const FactionState& f) {
    return {{"townHall", f.townHall}, {"epoch", f.epoch}, {"researched", f.researched}, {"activeTech", f.activeTech},
            {"techProgress", f.techProgress}, {"scienceBank", f.scienceBank}, {"culture", f.culture},
            {"cultureApplied", f.cultureApplied}, {"carrierTarget", f.carrierTarget}, {"carrierAuto", f.carrierAuto},
            {"shelter", f.shelter}, {"gold", f.gold}, {"thinkTimer", f.thinkTimer}, {"growthCooldown", f.growthCooldown}, {"victory", f.victory},
            {"producedTotal", f.producedTotal}, {"consumedTotal", f.consumedTotal}};
}
// JSON -> stan frakcji.
FactionState factionFrom(const json& j) {
    FactionState f;
    f.townHall = j["townHall"];
    f.epoch = j["epoch"];
    f.researched = j["researched"].get<std::array<bool, kTechCount>>();
    f.activeTech = j["activeTech"];
    f.techProgress = j["techProgress"].get<std::array<float, kTechCount>>();
    f.scienceBank = j["scienceBank"];
    f.culture = j["culture"];
    f.cultureApplied = j["cultureApplied"];
    f.carrierTarget = j["carrierTarget"];
    f.carrierAuto = j["carrierAuto"];
    f.shelter = j["shelter"];
    f.gold = j["gold"];
    f.thinkTimer = j["thinkTimer"];
    f.growthCooldown = j["growthCooldown"];
    f.victory = j["victory"];
    f.producedTotal = j["producedTotal"].get<std::array<int, kGoodCount>>();
    f.consumedTotal = j["consumedTotal"].get<std::array<int, kGoodCount>>();
    return f;
}

// Lista indeksów komórek z niezerową wartością (złoża, terytorium zapisane zwięźle).
template <class T>
json sparse(const std::vector<T>& v, T empty) {
    json out = json::array();
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] != empty) out.push_back(json::array({i, static_cast<int>(v[i])}));
    }
    return out;
}

} // namespace

// Cały stan gry jako tekst JSON (z wcięciami - czytelny przy szukaniu błędów).
std::string World::saveJson() const {
    json j;
    j["version"] = 1;
    j["seed"] = seed_;
    j["gameTime"] = gameTime;
    j["tickCount"] = tickCount;
    j["slowTimer"] = slowTimer_;
    j["winterFreeze"] = winterFreeze;
    std::ostringstream rng;
    rng << rng_;
    j["rng"] = rng.str();
    j["startCell"] = json::array({cell(startCell[0]), cell(startCell[1])});
    for (const Person& p : people) j["people"].push_back(personTo(p));
    for (const Building& b : buildings) j["buildings"].push_back(buildingTo(b));
    for (const Flag& f : flags) j["flags"].push_back(flagTo(f));
    for (const Road& r : roads) j["roads"].push_back(roadTo(r));
    for (const Order& o : orders) j["orders"].push_back(orderTo(o));
    for (const ResourceNode& n : nodes) j["nodes"].push_back(nodeTo(n));
    for (const FieldPlot& p : plots) j["plots"].push_back(plotTo(p));
    for (const FactionState& f : factions) j["factions"].push_back(factionTo(f));
    j["owner"] = sparse<int8_t>(owner_, -1);
    j["bronzeOre"] = sparse<uint8_t>(bronzeOre, 0);
    j["ironOre"] = sparse<uint8_t>(ironOre, 0);
    return j.dump(1);
}

// Wczytanie stanu: mapa wysokości z ziarna, obiekty z pliku, siatka zajętości i sieci dróg odbudowane.
bool World::loadJson(const std::string& text, std::string* error) {
    try {
        const json j = json::parse(text);
        World w;
        w.seed_ = j["seed"];
        w.generateMap(w.seed_);
        w.gameTime = j["gameTime"];
        w.tickCount = j["tickCount"];
        w.slowTimer_ = j["slowTimer"];
        w.winterFreeze = j["winterFreeze"];
        std::istringstream rng(j["rng"].get<std::string>());
        rng >> w.rng_;
        w.startCell[0] = cell(j["startCell"][0]);
        w.startCell[1] = cell(j["startCell"][1]);
        if (j.contains("people")) {
            for (const auto& x : j["people"]) w.people.push_back(personFrom(x));
        }
        for (const auto& x : j["buildings"]) w.buildings.push_back(buildingFrom(x));
        for (const auto& x : j["flags"]) w.flags.push_back(flagFrom(x));
        if (j.contains("roads")) {
            for (const auto& x : j["roads"]) {
                Road r;
                r.alive = x["alive"];
                r.faction = x["faction"];
                r.flagA = x["flagA"];
                r.flagB = x["flagB"];
                for (const auto& c : x["cells"]) r.cells.push_back(cell(c));
                r.paved = x["paved"];
                for (const Cell& c : r.cells) r.points.push_back(w.cellCenter(c));
                for (size_t i = 1; i < r.points.size(); ++i) r.length += engine3d::length(r.points[i] - r.points[i - 1]);
                w.roads.push_back(r);
            }
        }
        if (j.contains("orders")) {
            for (const auto& x : j["orders"]) w.orders.push_back(orderFrom(x));
        }
        for (const auto& x : j["nodes"]) {
            ResourceNode n;
            n.alive = x["alive"];
            n.kind = static_cast<NodeKind>(x["kind"].get<int>());
            n.cell = cell(x["cell"]);
            n.pos = w.cellCenter(n.cell);
            n.amount = x["amount"];
            n.growth = x["growth"];
            n.reserved = x["reserved"];
            n.variant = x["variant"];
            w.nodes.push_back(n);
        }
        if (j.contains("plots")) {
            for (const auto& x : j["plots"]) {
                FieldPlot p;
                p.alive = x["alive"];
                p.farm = x["farm"];
                p.cell = cell(x["cell"]);
                p.pos = vec3(x["pos"]);
                p.growth = x["growth"];
                p.sown = x["sown"];
                p.reserved = x["reserved"];
                w.plots.push_back(p);
            }
        }
        for (size_t f = 0; f < w.factions.size(); ++f) w.factions[f] = factionFrom(j["factions"][f]);
        for (const auto& x : j["owner"]) w.owner_[x[0].get<size_t>()] = static_cast<int8_t>(x[1].get<int>());
        for (const auto& x : j["bronzeOre"]) w.bronzeOre[x[0].get<size_t>()] = 1;
        for (const auto& x : j["ironOre"]) w.ironOre[x[0].get<size_t>()] = 1;
        // Siatka zajętości z obiektów (kolejność jak przy tworzeniu: surowce, budynki, drogi, flagi, poletka).
        for (size_t i = 0; i < w.nodes.size(); ++i) {
            if (w.nodes[i].alive) w.setOcc(w.nodes[i].cell, OccNode, static_cast<int>(i));
        }
        for (size_t i = 0; i < w.buildings.size(); ++i) {
            const Building& b = w.buildings[i];
            if (!b.alive) continue;
            const int s = buildingDef(b.type).size;
            for (int dz = 0; dz < s; ++dz) {
                for (int dx = 0; dx < s; ++dx) w.setOcc({b.cell.x + dx, b.cell.z + dz}, OccBuilding, static_cast<int>(i));
            }
        }
        for (size_t i = 0; i < w.roads.size(); ++i) {
            const Road& r = w.roads[i];
            if (!r.alive) continue;
            for (size_t k = 1; k + 1 < r.cells.size(); ++k) w.setOcc(r.cells[k], OccRoad, static_cast<int>(i));
        }
        for (size_t i = 0; i < w.flags.size(); ++i) {
            if (w.flags[i].alive) w.setOcc(w.flags[i].cell, OccFlag, static_cast<int>(i));
        }
        for (size_t i = 0; i < w.plots.size(); ++i) {
            const FieldPlot& p = w.plots[i];
            if (!p.alive) continue;
            for (int dz = 0; dz < kPlotSize; ++dz) {
                for (int dx = 0; dx < kPlotSize; ++dx) w.setOcc({p.cell.x + dx, p.cell.z + dz}, OccPlot, static_cast<int>(i));
            }
        }
        w.territoryDirty_ = false;
        w.networksDirty_ = true;
        w.rebuildNetworks();
        *this = std::move(w);
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

} // namespace imperium
