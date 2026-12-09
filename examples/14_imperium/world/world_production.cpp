// Budowa, robotnicy, warsztaty, zbieracze, leśniczy i farmy z poletkami.
#include <algorithm>
#include <cmath>

#include "world/imp_world.h"

namespace imperium {

namespace {
constexpr float kSaplingGrowSeconds = 240.0f;   // sadzonka -> drzewo do ścięcia
constexpr float kPlotGrowSeconds = 150.0f;      // zasiane poletko -> plon
constexpr int kPlotYield = 2;                   // towary z jednego zbioru poletka
} // namespace

// Nowa osoba (tragarz, pracownik, budowniczy) w punkcie; używa wolnego slotu po zmarłych.
int World::spawnPerson(int faction, Role role, int cls, Vec3 at) {
    Person p;
    p.alive = true;
    p.faction = faction;
    p.role = role;
    p.cls = cls;
    p.pos = at;
    for (size_t i = 0; i < people.size(); ++i) {
        if (!people[i].alive) {
            people[i] = p;
            return static_cast<int>(i);
        }
    }
    people.push_back(p);
    return static_cast<int>(people.size()) - 1;
}

// Pracownicy i budowniczy opuszczają budynek (wracają do Ratusza); zbieracze zwalniają rezerwacje surowców.
void World::dismissWorkers(Building& b) {
    for (int w : b.workers) {
        if (w < 0 || !people[w].alive) continue;
        Person& p = people[w];
        if (p.target >= 0) {
            if (buildingDef(b.type).kind == BuildingKind::Farm) {
                if (plots[p.target].reserved == w) plots[p.target].reserved = -1;
            } else if (nodes[p.target].reserved == w) {
                nodes[p.target].reserved = -1;
            }
        }
        p.target = -1;
        p.building = -1;
        p.state = PersonState::Leaving;
        setStraightPath(p, doorOf(buildings[factions[b.faction].townHall]));
    }
    b.workers.clear();
}

// Przydział ludzi do pracy: budowniczy na place budowy połączone drogą, robotnicy do gotowych budynków.
// Najwyżej kilka osób na sekundę - ludzie wychodzą z Ratusza po kolei.
void World::assignWorkers(int faction) {
    FactionState& fs = factions[faction];
    int spawnBudget = 3;
    const Vec3 home = doorOf(buildings[fs.townHall]);
    // Rezerwa na tragarzy: bez transportu stoi wszystko, więc warsztaty nie mogą zabrać ostatnich ludzi.
    const int minCarriers = std::max(3, population(faction) / 5);
    const int reserve = std::max(0, minCarriers - carrierCount(faction));
    auto freeOf = [&](int cls) {
        return populationOfClass(faction, cls) - employed(faction, cls) - (cls == 1 ? reserve : 0);
    };
    // Kolejność obsadzania: targi (bez nich domy głodują), żywność, budowa, surowce, reszta.
    auto priority = [&](const Building& b) {
        if (!b.constructed) return 2;
        switch (buildingDef(b.type).kind) {
        case BuildingKind::Market: return 0;
        default: break;
        }
        if (b.type == BuildingType::Fisher || b.type == BuildingType::Hunter || b.type == BuildingType::Bakery ||
            b.type == BuildingType::Mill || b.type == BuildingType::WheatFarm) return 1;
        if (b.type == BuildingType::Woodcutter || b.type == BuildingType::Sawmill || b.type == BuildingType::Quarry ||
            b.type == BuildingType::Forester) return 3;
        return 4;
    };
    std::vector<int> orderList;
    for (size_t i = 0; i < buildings.size(); ++i) {
        if (buildings[i].alive && buildings[i].faction == faction) orderList.push_back(static_cast<int>(i));
    }
    std::stable_sort(orderList.begin(), orderList.end(),
                     [&](int a, int b) { return priority(buildings[a]) < priority(buildings[b]); });
    for (size_t oi = 0; oi < orderList.size() && spawnBudget > 0; ++oi) {
        const size_t i = static_cast<size_t>(orderList[oi]);
        Building& b = buildings[i];
        if (!b.alive || b.faction != faction || !b.enabled) continue;
        b.workers.erase(std::remove_if(b.workers.begin(), b.workers.end(), [&](int w) { return w < 0 || !people[w].alive; }),
                        b.workers.end());
        const BuildingDef& d = buildingDef(b.type);
        int wanted = 0;
        int cls = d.workerClass;
        Role role = Role::Worker;
        if (!b.constructed) {
            // Budowniczy dopiero gdy plac ma drogę (materiały i tak nie dojdą bez niej).
            if (b.flag < 0 || flags[b.flag].roads.empty()) continue;
            wanted = 1;
            cls = 1;
            role = Role::Builder;
        } else {
            wanted = d.workers;
        }
        while (static_cast<int>(b.workers.size()) < wanted && spawnBudget > 0) {
            int useCls = cls;
            if (freeOf(useCls) <= 0) {
                // Brak ludzi klasy - Mieszczanin może wykonać pracę Osadnika (odwrotnie nie).
                if (useCls == 1 && freeOf(2) > 0) useCls = 2;
                else break;
            }
            const int id = spawnPerson(faction, role, useCls, home);
            Person& p = people[id];
            p.building = static_cast<int>(i);
            p.state = PersonState::GoToWork;
            setStraightPath(p, doorOf(b));
            b.workers.push_back(id);
            --spawnBudget;
        }
    }
}

// Budowa: budowniczy na miejscu posuwa postęp, ale nie dalej niż pozwalają dowiezione materiały.
void World::updateConstruction(Building& b, int id) {
    const BuildingDef& d = buildingDef(b.type);
    int need = 0, have = 0;
    for (int g = 1; g < kGoodCount; ++g) {
        need += d.cost.v[g];
        have += std::min(d.cost.v[g], b.delivered.v[g]);
    }
    const float fraction = need > 0 ? static_cast<float>(have) / static_cast<float>(need) : 1.0f;
    bool builderHere = false;
    for (int w : b.workers) builderHere |= people[w].alive && people[w].state == PersonState::AtWork;
    if (builderHere) b.progress = std::min(fraction, b.progress + kTick / d.buildTime);
    b.stall = b.flag < 0 || flags[b.flag].roads.empty() ? StallReason::NoRoad
            : have < need                                  ? StallReason::WaitingSupply
                                                           : StallReason::Constructing;
    if (have >= need && b.progress >= 1.0f) completeBuilding(b, id);
}

// Koniec budowy: budowniczy odchodzi, budynek zaczyna działać (dom przyjmuje pierwszych mieszkańców).
void World::completeBuilding(Building& b, int id) {
    (void)id;
    dismissWorkers(b);
    b.constructed = true;
    b.progress = 1.0f;
    for (int g = 1; g < kGoodCount; ++g) factions[b.faction].consumedTotal[g] += b.delivered.v[g];
    b.delivered = GoodCounts{};
    b.stall = StallReason::None;
    const BuildingDef& d = buildingDef(b.type);
    if (d.kind == BuildingKind::House) {
        b.cls = b.type == BuildingType::Townhouse ? 2 : 1;
        b.needSat.assign(classDef(b.cls).goods.size(), 0.5f);
        // Pierwszy mieszkaniec przenosi się z Ratusza (bez domu), jeśli ktoś tam mieszka.
        FactionState& fs = factions[b.faction];
        if (fs.shelter > 0) {
            --fs.shelter;
            b.residents = 1;
        }
    }
    if (d.kind == BuildingKind::Monument || d.culture > 0 || d.kind == BuildingKind::Store) territoryDirty_ = true;
    if (b.faction == kPlayer) {
        pushMessage(kPlayer, std::string("Ukończono: ") + std::string(d.name), MsgKind::Good);
        sounds.push_back({"built", b.pos, 0.8f});
    }
}

// Odkłada wyroby na flagę budynku; false = flaga pełna (warsztat czeka).
bool World::putOnFlag(Building& b, Good g, int count) {
    if (b.flag < 0 || !flags[b.flag].alive) return false;
    Flag& f = flags[b.flag];
    if (static_cast<int>(f.goods.size()) + count > kFlagCapacity) return false;
    for (int i = 0; i < count; ++i) f.goods.push_back(g);
    factions[b.faction].producedTotal[gi(g)] += count;
    return true;
}

// Najbliższy wolny, dorosły surowiec danego rodzaju w zasięgu budynku (-1 = brak).
int World::findNode(const Building& b, NodeKind kind) const {
    const float range = buildingDef(b.type).range;
    int best = -1;
    float bestD = range;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ResourceNode& n = nodes[i];
        if (!n.alive || n.kind != kind || n.growth < 1.0f || n.reserved >= 0) continue;
        const float d = engine3d::distanceXZ(n.pos, b.pos);
        if (d <= bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Mnożnik szybkości budynku: technologie (+50% tartak, +25% drwal, +50% rybak) i pora roku (rybak zimą x0,5).
static float speedFactor(const World& w, const Building& b) {
    const FactionState& fs = w.factions[b.faction];
    float k = 1.0f;
    if (b.type == BuildingType::Sawmill && fs.researched[ti(Tech::Woodworking)]) k *= 1.5f;
    if (b.type == BuildingType::Woodcutter && fs.researched[ti(Tech::Woodworking)]) k *= 1.25f;
    if (b.type == BuildingType::Fisher && fs.researched[ti(Tech::CoastalBoats)]) k *= 1.5f;
    if (b.type == BuildingType::Fisher && w.winterFreeze && w.season() == Season::Winter) k *= 0.5f;
    return k;
}

// Produkcja w budynku (warsztat, miejsce, usługa z recepturą, strażnica).
void World::updateProduction(Building& b, int id) {
    (void)id;
    const BuildingDef& d = buildingDef(b.type);
    if (!b.enabled) {
        b.stall = StallReason::Disabled;
        return;
    }
    int atWork = 0;
    for (int w : b.workers) atWork += people[w].alive && people[w].state != PersonState::GoToWork ? 1 : 0;
    if (d.workers > 0 && atWork < d.workers) {
        b.stall = StallReason::NoWorkers;
        return;
    }
    switch (d.kind) {
    case BuildingKind::Watchtower:
        if (!b.manned && b.input[Good::Spear] >= 1 && b.input[Good::Fish] + b.input[Good::Meat] >= 1) {
            b.input[Good::Spear] -= 1;
            const Good food = b.input[Good::Fish] > 0 ? Good::Fish : Good::Meat;
            b.input[food] -= 1;
            factions[b.faction].consumedTotal[gi(Good::Spear)] += 1;
            factions[b.faction].consumedTotal[gi(food)] += 1;
            b.manned = true;
            territoryDirty_ = true;
            if (b.faction == kPlayer) pushMessage(kPlayer, "Strażnica obsadzona - granica przesunięta", MsgKind::Good);
        }
        b.stall = b.manned ? StallReason::None : StallReason::WaitingSupply;
        return;
    case BuildingKind::Workshop:
    case BuildingKind::SiteProducer:
    case BuildingKind::Service: {
        const Recipe& r = d.recipe;
        if (r.outputs.empty() && r.inputs.empty()) {
            b.stall = StallReason::None;
            return;
        }
        // Wejścia: każde z głównego albo zastępczego towaru.
        std::vector<Good> use;
        for (size_t k = 0; k < r.inputs.size(); ++k) {
            Good g = r.inputs[k].first;
            if (b.input[g] < r.inputs[k].second && k < r.altInputs.size() && b.input[r.altInputs[k].first] >= r.altInputs[k].second) {
                g = r.altInputs[k].first;
            }
            if (b.input[g] < r.inputs[k].second) {
                b.stall = b.type == BuildingType::IronMine ? StallReason::NoFood : StallReason::NoInput;
                return;
            }
            use.push_back(g);
        }
        int outCount = 0;
        for (const auto& o : r.outputs) outCount += o.second;
        if (b.flag >= 0 && static_cast<int>(flags[b.flag].goods.size()) + outCount > kFlagCapacity) {
            b.stall = StallReason::OutputFull;
            return;
        }
        b.stall = StallReason::None;
        b.timer += kTick * speedFactor(*this, b);
        if (b.timer < r.cycle) return;
        b.timer = 0.0f;
        for (size_t k = 0; k < use.size(); ++k) {
            const int n = use[k] == r.inputs[k].first ? r.inputs[k].second : r.altInputs[k].second;
            b.input[use[k]] -= n;
            factions[b.faction].consumedTotal[gi(use[k])] += n;
        }
        for (const auto& o : r.outputs) putOnFlag(b, o.first, o.second);
        ++b.produced;
        return;
    }
    default:
        b.stall = StallReason::None;
        return;
    }
}

// Zbieracz (drwal, kamieniarz, łowca): szuka surowca w zasięgu, idzie, pracuje, wraca i odkłada plon na flagę.
void World::updateGatherer(Person& p, int id, Building& b) {
    const BuildingDef& d = buildingDef(b.type);
    const NodeKind kind = b.type == BuildingType::Quarry ? NodeKind::Rock : NodeKind::Tree;
    switch (p.state) {
    case PersonState::AtWork: {
        p.timer += kTick * speedFactor(*this, b);
        if (p.timer < d.recipe.cycle * 0.4f) return;   // odpoczynek w chacie
        int outCount = 0;
        for (const auto& o : d.recipe.outputs) outCount += o.second;
        if (b.flag >= 0 && static_cast<int>(flags[b.flag].goods.size()) + outCount > kFlagCapacity) {
            b.stall = StallReason::OutputFull;
            return;
        }
        if (b.type == BuildingType::Hunter) {
            // Łowca: zwierzyna żyje w lesie - wystarczy las w zasięgu; idzie do losowego drzewa.
            if (countNodesNear(NodeKind::Tree, b.pos, d.range, true) < 6) {
                b.stall = StallReason::NoResource;
                return;
            }
            const int n = findNode(b, NodeKind::Tree);
            if (n < 0) {
                b.stall = StallReason::NoResource;
                return;
            }
            p.target = -1;
            setStraightPath(p, nodes[n].pos);
        } else {
            const int n = findNode(b, kind);
            if (n < 0) {
                b.stall = StallReason::NoResource;
                return;
            }
            nodes[n].reserved = id;
            p.target = n;
            setStraightPath(p, nodes[n].pos);
        }
        b.stall = StallReason::None;
        p.timer = 0.0f;
        p.state = PersonState::GoGather;
        return;
    }
    case PersonState::GoGather:
        if (walk(p, kWorkerSpeed)) {
            p.state = PersonState::Gathering;
            p.timer = 0.0f;
        }
        return;
    case PersonState::Gathering:
        p.timer += kTick * speedFactor(*this, b);
        if (p.timer < d.recipe.cycle * 0.6f) return;
        if (p.target >= 0) {
            ResourceNode& n = nodes[p.target];
            n.reserved = -1;
            if (n.alive) {
                if (--n.amount <= 0) {
                    n.alive = false;
                    setOcc(n.cell, Free, -1);
                    ++mapVersion_;
                }
            }
            p.target = -1;
        }
        p.carry = d.recipe.outputs.front().first;
        p.carryCount = 1;
        p.state = PersonState::ReturnHome;
        setStraightPath(p, doorOf(b));
        return;
    case PersonState::ReturnHome:
        if (walk(p, kWorkerSpeed)) {
            if (!putOnFlag(b, d.recipe.outputs.front().first, d.recipe.outputs.front().second)) {
                b.stall = StallReason::OutputFull;
                return;   // czeka przy flagi aż się zwolni
            }
            for (size_t k = 1; k < d.recipe.outputs.size(); ++k) putOnFlag(b, d.recipe.outputs[k].first, d.recipe.outputs[k].second);
            ++b.produced;
            p.carry = Good::None;
            p.carryCount = 0;
            p.state = PersonState::AtWork;
            p.timer = 0.0f;
        }
        return;
    default: return;
    }
}

// Rolnik farmy: sieje puste poletka (poza zimą), zbiera dojrzałe i zanosi plon na flagę farmy.
void World::updateFarmer(Person& p, int id, Building& b) {
    const BuildingDef& d = buildingDef(b.type);
    switch (p.state) {
    case PersonState::AtWork: {
        p.timer += kTick;
        if (p.timer < 1.0f) return;
        p.timer = 0.0f;
        const bool winter = winterFreeze && season() == Season::Winter;
        int best = -1;
        for (int pl : b.plots) {
            const FieldPlot& f = plots[pl];
            if (!f.alive || f.reserved >= 0) continue;
            if (f.growth >= 1.0f) {
                best = pl;   // zbiór ma pierwszeństwo
                break;
            }
            if (!f.sown && !winter && best < 0) best = pl;
        }
        if (best < 0) {
            b.stall = b.plots.empty() ? StallReason::NoResource : (winter ? StallReason::Winter : StallReason::None);
            return;
        }
        if (plots[best].growth >= 1.0f && b.flag >= 0 && static_cast<int>(flags[b.flag].goods.size()) + kPlotYield > kFlagCapacity) {
            b.stall = StallReason::OutputFull;
            return;
        }
        b.stall = StallReason::None;
        plots[best].reserved = id;
        p.target = best;
        setStraightPath(p, plots[best].pos);
        p.state = PersonState::GoGather;
        return;
    }
    case PersonState::GoGather:
        if (walk(p, kWorkerSpeed)) {
            p.state = PersonState::Gathering;
            p.timer = 0.0f;
        }
        return;
    case PersonState::Gathering: {
        p.timer += kTick;
        if (p.timer < d.recipe.cycle) return;
        FieldPlot& f = plots[p.target];
        f.reserved = -1;
        if (f.alive && f.growth >= 1.0f) {
            f.growth = 0.0f;
            f.sown = false;
            p.carry = d.recipe.outputs.front().first;
            p.carryCount = kPlotYield;
            p.state = PersonState::ReturnHome;
            setStraightPath(p, doorOf(b));
        } else {
            if (f.alive) {
                f.sown = true;
                f.growth = 0.01f;
            }
            p.state = PersonState::ReturnHome;
            setStraightPath(p, doorOf(b));
        }
        p.target = -1;
        return;
    }
    case PersonState::ReturnHome:
        if (walk(p, kWorkerSpeed)) {
            if (p.carryCount > 0) {
                if (!putOnFlag(b, p.carry, p.carryCount)) return;
                ++b.produced;
            }
            p.carry = Good::None;
            p.carryCount = 0;
            p.state = PersonState::AtWork;
        }
        return;
    default: return;
    }
}

// Automat pracownika i budowniczego: dojście do budynku, praca zależna od rodzaju budynku, odejście.
void World::updateWorker(Person& p, int id) {
    if (p.state == PersonState::Leaving) {
        if (walk(p, kWorkerSpeed)) p.alive = false;
        return;
    }
    if (p.building < 0 || !buildings[p.building].alive) {
        p.state = PersonState::Leaving;
        setStraightPath(p, doorOf(buildings[factions[p.faction].townHall]));
        return;
    }
    Building& b = buildings[p.building];
    if (p.state == PersonState::GoToWork) {
        if (walk(p, kWorkerSpeed)) {
            p.state = PersonState::AtWork;
            p.timer = 0.0f;
        }
        return;
    }
    if (p.role == Role::Builder || !b.constructed) return;   // budowniczy stoi przy placu, postęp liczy budynek
    switch (buildingDef(b.type).kind) {
    case BuildingKind::Gatherer: updateGatherer(p, id, b); return;
    case BuildingKind::Farm: updateFarmer(p, id, b); return;
    case BuildingKind::Planter: {
        // Leśniczy: co cykl sadzi sadzonkę na wolnej komórce w zasięgu.
        if (p.state == PersonState::AtWork) {
            p.timer += kTick;
            if (p.timer < buildingDef(b.type).recipe.cycle) return;
            p.timer = 0.0f;
            if (countNodesNear(NodeKind::Tree, b.pos, buildingDef(b.type).range, false) > 45) return;   // las gęsty
            for (int attempt = 0; attempt < 12; ++attempt) {
                const float a = randf(0.0f, 6.2832f), r = randf(6.0f, buildingDef(b.type).range);
                const Cell c = cellAt(b.pos.x + std::cos(a) * r, b.pos.z + std::sin(a) * r);
                if (!inMap(c) || isWater(c) || occ_[idx(c)] != Free || slopeAt(c) > 0.6f) continue;
                p.workSpot = cellCenter(c);
                setStraightPath(p, p.workSpot);
                p.state = PersonState::GoGather;
                return;
            }
        } else if (p.state == PersonState::GoGather) {
            if (walk(p, kWorkerSpeed)) {
                p.state = PersonState::Gathering;
                p.timer = 0.0f;
            }
        } else if (p.state == PersonState::Gathering) {
            p.timer += kTick;
            if (p.timer < 3.0f) return;
            const Cell c = cellAt(p.workSpot.x, p.workSpot.z);
            if (inMap(c) && occ_[idx(c)] == Free && !isWater(c)) {
                ResourceNode n;
                n.alive = true;
                n.kind = NodeKind::Tree;
                n.cell = c;
                n.pos = cellCenter(c);
                n.amount = 1;
                n.growth = 0.05f;
                n.variant = static_cast<int>(rng_() % 4u);
                int slot = -1;
                for (size_t i = 0; i < nodes.size(); ++i) {
                    if (!nodes[i].alive && nodes[i].reserved < 0) {
                        slot = static_cast<int>(i);
                        break;
                    }
                }
                if (slot < 0) {
                    slot = static_cast<int>(nodes.size());
                    nodes.push_back(n);
                } else {
                    nodes[slot] = n;
                }
                setOcc(c, OccNode, slot);
                ++mapVersion_;
            }
            p.state = PersonState::ReturnHome;
            setStraightPath(p, doorOf(b));
        } else if (p.state == PersonState::ReturnHome) {
            if (walk(p, kWorkerSpeed)) p.state = PersonState::AtWork;
        }
        return;
    }
    default: return;   // warsztat: pracownik jest w środku, produkcję liczy updateProduction
    }
}

// Wzrost sadzonek (poza zimą) i poletek (latem szybciej, zimą wcale, jesienią dojrzewają).
void World::growNodes() {
    const Season s = season();
    const bool winter = winterFreeze && s == Season::Winter;
    if (winter) return;
    for (ResourceNode& n : nodes) {
        if (n.alive && n.growth < 1.0f) n.growth = std::min(1.0f, n.growth + kTick / kSaplingGrowSeconds);
    }
    const float k = s == Season::Summer ? 1.3f : 1.0f;
    for (FieldPlot& f : plots) {
        if (f.alive && f.sown && f.growth < 1.0f) f.growth = std::min(1.0f, f.growth + kTick * k / kPlotGrowSeconds);
    }
}

// Jeden budynek w kroku: budowa albo praca (dom ma własną aktualizację w world_population.cpp).
void World::updateBuilding(int id) {
    Building& b = buildings[id];
    if (!b.constructed) {
        updateConstruction(b, id);
        return;
    }
    const BuildingKind kind = buildingDef(b.type).kind;
    if (kind == BuildingKind::House) return;
    if (kind == BuildingKind::Gatherer || kind == BuildingKind::Farm || kind == BuildingKind::Planter) {
        int atWork = 0;
        for (int w : b.workers) atWork += people[w].alive && people[w].state != PersonState::GoToWork ? 1 : 0;
        if (!b.enabled) b.stall = StallReason::Disabled;
        else if (atWork < buildingDef(b.type).workers) b.stall = StallReason::NoWorkers;
        else if (b.stall == StallReason::NoWorkers || b.stall == StallReason::Disabled) b.stall = StallReason::None;
        // (pozostałe powody - brak surowca, pełna flaga, zima - ustawia automat pracownika)
        return;
    }
    updateProduction(b, id);
}

// Ile budynków danego typu ma frakcja (domyślnie tylko ukończone).
int World::countBuildings(int faction, BuildingType type, bool constructedOnly) const {
    int n = 0;
    for (const Building& b : buildings) n += b.alive && b.faction == faction && b.type == type && (b.constructed || !constructedOnly) ? 1 : 0;
    return n;
}

} // namespace imperium
