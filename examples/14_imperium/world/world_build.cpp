// Polecenia gracza i AI: stawianie budynków i poletek, rozbiórka, ustawienia (tragarze, wyłączenie budynku).
#include <algorithm>
#include <cmath>

#include "world/imp_world.h"

namespace imperium {

// Tekst powodu odmowy postawienia budynku (komunikat pod kursorem).
std::string_view placeResultText(PlaceResult r) {
    switch (r) {
    case PlaceResult::Ok: return "";
    case PlaceResult::OutOfMap: return "Poza mapą";
    case PlaceResult::Water: return "Woda";
    case PlaceResult::Slope: return "Za stromo";
    case PlaceResult::Occupied: return "Miejsce zajęte";
    case PlaceResult::NotOwned: return "Poza twoim terytorium";
    case PlaceResult::Locked: return "Wymaga technologii";
    case PlaceResult::NeedsWater: return "Wymaga wody w pobliżu";
    case PlaceResult::NeedsTrees: return "Wymaga lasu w pobliżu";
    case PlaceResult::NeedsRocks: return "Wymaga skał w pobliżu";
    case PlaceResult::NeedsOre: return "Wymaga złoża rudy";
    case PlaceResult::NeedsShore: return "Wymaga brzegu morza";
    case PlaceResult::WrongEpoch: return "Dostępne w późniejszej epoce";
    case PlaceResult::TooFar: return "Za daleko od budynku";
    }
    return "";
}

// Nazwa powodu postoju budynku (karta budynku).
std::string_view stallReasonName(StallReason r) {
    switch (r) {
    case StallReason::None: return "pracuje";
    case StallReason::Constructing: return "w budowie";
    case StallReason::NoWorkers: return "brak robotników";
    case StallReason::NoInput: return "brak surowca";
    case StallReason::OutputFull: return "pełna flaga";
    case StallReason::NoResource: return "brak surowca w zasięgu";
    case StallReason::NoRoad: return "brak drogi";
    case StallReason::Winter: return "zima";
    case StallReason::NoFood: return "brak jedzenia dla górników";
    case StallReason::Disabled: return "wyłączony";
    case StallReason::WaitingSupply: return "czeka na dostawę";
    }
    return "";
}

// Czy budynek jest dostępny dla frakcji: jego epoka już trwa, a technologia (jeśli potrzebna) jest zbadana.
bool World::techAvailable(int faction, BuildingType type) const {
    const BuildingDef& d = buildingDef(type);
    if (d.epoch > factions[faction].epoch) return false;
    const Tech t = techForBuilding(type);
    return t == Tech::Count || factions[faction].researched[ti(t)];
}

// Punkt wejścia (flaga) budynku: pośrodku przedniej ściany, jedną komórkę przed nią.
Vec3 World::doorOf(const Building& b) const {
    if (b.flag >= 0) return flags[b.flag].pos;
    const int s = buildingDef(b.type).size;
    return cellCenter({b.cell.x + s / 2, b.cell.z - 1});
}

// Sprawdzenie miejsca: mapa, woda, nachylenie, zajętość, terytorium, epoka/technologia, wymagania otoczenia.
PlaceResult World::canPlace(BuildingType type, Cell cell, int faction) const {
    const BuildingDef& d = buildingDef(type);
    if (d.epoch > factions[faction].epoch) return PlaceResult::WrongEpoch;
    if (type == BuildingType::TownHall || !techAvailable(faction, type)) return PlaceResult::Locked;
    if (d.kind == BuildingKind::Monument && countBuildings(faction, type, false) > 0) return PlaceResult::Occupied;
    const int s = d.size;
    float hMin = 1e9f, hMax = -1e9f;
    bool anyBronze = false, anyIron = false;
    for (int dz = -1; dz <= s; ++dz) {
        for (int dx = 0; dx < s; ++dx) {
            const Cell c{cell.x + dx, cell.z + dz};
            if (!inMap(c)) return PlaceResult::OutOfMap;
            const bool flagCell = dz == -1 && dx == s / 2;
            if (dz == -1 && !flagCell) continue;     // przed budynkiem tylko komórka flagi
            if (dz == s) continue;
            if (isWater(c)) return PlaceResult::Water;
            if (ownerAt(c) != faction) return PlaceResult::NotOwned;
            if (flagCell) {
                // Flaga może stanąć na wolnym polu, istniejącej fladze albo drodze (podział) - nie w wysokich górach,
                // gdzie nie przejdzie droga.
                if (!roadTerrainOk(c)) return PlaceResult::Slope;
                const int fl = flagAt(c);
                const int rd = roadAt(c);
                if (occ_[idx(c)] != Free && !(fl >= 0 && flags[fl].building < 0 && flags[fl].faction == faction) &&
                    !(rd >= 0 && roads[rd].faction == faction)) return PlaceResult::Occupied;
                continue;
            }
            if (occ_[idx(c)] != Free) return PlaceResult::Occupied;
            if (slopeAt(c) > 0.6f) return PlaceResult::Slope;
            const float h = cellHeight(c);
            hMin = std::min(hMin, h);
            hMax = std::max(hMax, h);
            anyBronze |= bronzeOre[idx(c)] != 0;
            anyIron |= ironOre[idx(c)] != 0;
        }
    }
    if (hMax - hMin > 1.2f + 0.5f * static_cast<float>(s)) return PlaceResult::Slope;
    const Vec3 center = cellCenter({cell.x + s / 2, cell.z + s / 2});
    switch (d.site) {
    case SiteNeed::None: break;
    case SiteNeed::NearWater:
        if (!nearWater(center, d.range)) return PlaceResult::NeedsWater;
        break;
    case SiteNeed::NearShore:
        if (!nearWater(center, d.range)) return PlaceResult::NeedsShore;
        break;
    case SiteNeed::NearTrees:
        if (countNodesNear(NodeKind::Tree, center, d.range - 4.0f, false) < 4) return PlaceResult::NeedsTrees;
        break;
    case SiteNeed::NearRocks:
        if (countNodesNear(NodeKind::Rock, center, d.range - 4.0f, false) < 1) return PlaceResult::NeedsRocks;
        break;
    case SiteNeed::OnBronzeOre:
        if (!anyBronze) return PlaceResult::NeedsOre;
        break;
    case SiteNeed::OnIronOre:
        if (!anyIron) return PlaceResult::NeedsOre;
        break;
    }
    return PlaceResult::Ok;
}

// Stawia plac budowy (materiały dowiozą tragarze, budowniczy przyjdzie sam). Zwraca id budynku albo -1.
int World::placeBuilding(BuildingType type, Cell cell, int faction) {
    if (canPlace(type, cell, faction) != PlaceResult::Ok) return -1;
    const BuildingDef& d = buildingDef(type);
    Building b;
    b.alive = true;
    b.type = type;
    b.faction = faction;
    b.cell = cell;
    b.pos = cellCenter({cell.x + d.size / 2, cell.z + d.size / 2});
    if (d.size % 2 == 0) {
        b.pos = (cellCenter(cell) + cellCenter({cell.x + d.size - 1, cell.z + d.size - 1})) * 0.5f;
        b.pos.y = heightAt(b.pos.x, b.pos.z);
    }
    b.constructed = false;
    b.stall = StallReason::Constructing;
    b.cls = d.kind == BuildingKind::House && type == BuildingType::Townhouse ? 2 : 1;
    b.placedTick = tickCount;
    // Slot budynku rozebranego w tym samym kroku, w którym go postawiono (nikt się do niego nie odwołuje) -
    // AI próbujące kolejnych miejsc nie rozdmuchuje listy budynków.
    int id = -1;
    if (!freeBuildingSlots_.empty()) {
        id = freeBuildingSlots_.back();
        freeBuildingSlots_.pop_back();
        buildings[id] = b;
    } else {
        id = static_cast<int>(buildings.size());
        buildings.push_back(b);
    }
    for (int dz = 0; dz < d.size; ++dz) {
        for (int dx = 0; dx < d.size; ++dx) setOcc({cell.x + dx, cell.z + dz}, OccBuilding, id);
    }
    const Cell flagCell{cell.x + d.size / 2, cell.z - 1};
    int fl = flagAt(flagCell);
    if (fl < 0) fl = placeFlag(flagCell, faction);
    if (fl < 0) {
        // Flaga się nie udała - budynek się wycofuje (bez flagi nikt by do niego nie doniósł towaru).
        for (int dz = 0; dz < d.size; ++dz) {
            for (int dx = 0; dx < d.size; ++dx) setOcc({cell.x + dx, cell.z + dz}, Free, -1);
        }
        buildings[id].alive = false;
        freeBuildingSlots_.push_back(id);
        return -1;
    }
    buildings[id].flag = fl;
    if (fl >= 0) flags[fl].building = id;
    ++mapVersion_;
    return id;
}

// Rozbiórka: pracownicy wracają, zlecenia do budynku znikają (towar wraca), komórki i poletka się zwalniają.
// Flaga z drogami zostaje jako zwykła flaga; bez dróg znika.
void World::demolish(int id) {
    if (id < 0 || id >= static_cast<int>(buildings.size()) || !buildings[id].alive) return;
    Building& b = buildings[id];
    if (b.type == BuildingType::TownHall) return;
    dismissWorkers(b);
    for (size_t i = 0; i < orders.size(); ++i) {
        if (orders[i].alive && orders[i].dest == id) releaseOrder(static_cast<int>(i));
    }
    for (int p : b.plots) {
        if (p < 0 || !plots[p].alive) continue;
        plots[p].alive = false;
        for (int dz = 0; dz < kPlotSize; ++dz) {
            for (int dx = 0; dx < kPlotSize; ++dx) setOcc({plots[p].cell.x + dx, plots[p].cell.z + dz}, Free, -1);
        }
    }
    const int s = buildingDef(b.type).size;
    for (int dz = 0; dz < s; ++dz) {
        for (int dx = 0; dx < s; ++dx) setOcc({b.cell.x + dx, b.cell.z + dz}, Free, -1);
    }
    if (b.type == BuildingType::Townhouse || b.type == BuildingType::Hut) factions[b.faction].shelter += b.residents;
    b.residents = 0;
    b.alive = false;
    const bool unused = !b.constructed && b.placedTick == tickCount;
    if (b.flag >= 0 && flags[b.flag].alive) {
        flags[b.flag].building = -1;
        if (flags[b.flag].roads.empty()) removeFlag(b.flag);
    }
    if (unused) freeBuildingSlots_.push_back(id);
    territoryDirty_ = true;
    ++mapVersion_;
}

// Czy poletko 3x3 może stanąć w komórce: w zasięgu farmy, na wolnym, własnym, suchym i płaskim terenie.
bool World::canPlacePlot(int farm, Cell cell) const {
    if (farm < 0 || farm >= static_cast<int>(buildings.size()) || !buildings[farm].alive) return false;
    const Building& b = buildings[farm];
    const BuildingDef& d = buildingDef(b.type);
    if (d.kind != BuildingKind::Farm) return false;
    int alivePlots = 0;
    for (int p : b.plots) alivePlots += plots[p].alive ? 1 : 0;
    if (alivePlots >= d.fieldPlots) return false;
    const Vec3 center = (cellCenter(cell) + cellCenter({cell.x + kPlotSize - 1, cell.z + kPlotSize - 1})) * 0.5f;
    if (engine3d::distanceXZ(center, b.pos) > d.range + 3.0f) return false;
    for (int dz = 0; dz < kPlotSize; ++dz) {
        for (int dx = 0; dx < kPlotSize; ++dx) {
            const Cell c{cell.x + dx, cell.z + dz};
            if (!inMap(c) || isWater(c) || occ_[idx(c)] != Free || ownerAt(c) != b.faction || slopeAt(c) > 0.5f) return false;
        }
    }
    return true;
}

// Stawia poletko farmy (koszt: brak - pracuje na nim rolnik farmy). Zwraca id poletka albo -1.
int World::placeFieldPlot(int farm, Cell cell) {
    if (!canPlacePlot(farm, cell)) return -1;
    FieldPlot p;
    p.alive = true;
    p.farm = farm;
    p.cell = cell;
    p.pos = (cellCenter(cell) + cellCenter({cell.x + kPlotSize - 1, cell.z + kPlotSize - 1})) * 0.5f;
    p.pos.y = heightAt(p.pos.x, p.pos.z);
    const int id = static_cast<int>(plots.size());
    plots.push_back(p);
    for (int dz = 0; dz < kPlotSize; ++dz) {
        for (int dx = 0; dx < kPlotSize; ++dx) setOcc({cell.x + dx, cell.z + dz}, OccPlot, id);
    }
    buildings[farm].plots.push_back(id);
    ++mapVersion_;
    return id;
}

// Docelowa liczba tragarzy (okno Gospodarka): ręcznie albo automatycznie.
void World::setCarrierTarget(int faction, int count, bool automatic) {
    factions[faction].carrierTarget = std::clamp(count, 0, 400);
    factions[faction].carrierAuto = automatic;
}

// Wyłączenie budynku przez gracza: pracownicy wracają, produkcja i zamówienia stoją.
void World::setBuildingEnabled(int id, bool enabled) {
    if (id < 0 || id >= static_cast<int>(buildings.size()) || !buildings[id].alive) return;
    buildings[id].enabled = enabled;
    if (!enabled) dismissWorkers(buildings[id]);
}

} // namespace imperium
