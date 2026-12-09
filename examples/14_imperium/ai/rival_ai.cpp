// Komputerowy gracz: lista priorytetów budowy zależna od epoki i ludności, wybór miejsca pierścieniami
// wokół Ratusza, droga do najbliższej flagi, poletka farm, kolejność badań.
#include "ai/rival_ai.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace imperium {

namespace {

using B = BuildingType;

// Kolejność budowy: (typ, ile sztuk). Lista przechodzona od góry - pierwszy brakujący budynek wygrywa.
struct Want {
    B type;
    int count;
};
constexpr Want kEpoch1[] = {
    {B::Woodcutter, 2}, {B::Sawmill, 1}, {B::Quarry, 1}, {B::Forester, 1}, {B::Fisher, 1}, {B::Well, 1},
    {B::Market, 1}, {B::Hut, 3}, {B::ClayPit, 1}, {B::Scriptorium, 1}, {B::Library, 1}, {B::Hunter, 1},
    {B::Campfire, 1}, {B::Hut, 6}, {B::ClayPit, 2}, {B::Scriptorium, 2}, {B::Fisher, 2}, {B::Woodcutter, 3},
    {B::Tanner, 1},
    {B::Hut, 9}, {B::CharcoalKiln, 1}, {B::BronzeMine, 1}, {B::BronzeFoundry, 1}, {B::Bronzesmith, 1},
    {B::Watchtower, 1}, {B::Shrine, 1}, {B::Hut, 12}, {B::Fisher, 3}, {B::Hunter, 2}, {B::Well, 2},
    {B::StoneCircle, 1}, {B::Hut, 15}, {B::Woodcutter, 4}, {B::Forester, 2},
};
constexpr Want kEpoch2[] = {
    {B::Brickworks, 1}, {B::CharcoalKiln, 2}, {B::IronMine, 1}, {B::IronSmelter, 1}, {B::Toolsmith, 1},
    {B::WheatFarm, 1}, {B::Mill, 1}, {B::Bakery, 1}, {B::Temple, 1}, {B::Bathhouse, 1}, {B::BarleyFarm, 1},
    {B::HopFarm, 1}, {B::Brewery, 1}, {B::Tavern, 1}, {B::SheepFarm, 1}, {B::Spinnery, 1}, {B::Tailor, 1},
    {B::Market, 2}, {B::Hut, 20}, {B::Woodcutter, 5}, {B::Forester, 3}, {B::ClayPit, 2}, {B::AshKiln, 1},
    {B::SandPit, 1}, {B::Glassworks, 1}, {B::PaperMill, 1}, {B::BookScriptorium, 2}, {B::Armorer, 1},
    {B::WheatFarm, 2}, {B::Bakery, 2}, {B::Hut, 26}, {B::Fisher, 4}, {B::University, 1}, {B::Hut, 32},
};

// Kolejność badań (pierwsza dostępna).
constexpr Tech kResearch[] = {
    Tech::Woodworking, Tech::Tanning, Tech::Agriculture, Tech::BronzeWorking, Tech::Shrines, Tech::IronWorking,
    Tech::WheelAxle, Tech::CoastalBoats, Tech::Brickmaking, Tech::Milling, Tech::Religion, Tech::Hygiene,
    Tech::Brewing, Tech::Husbandry, Tech::Glassmaking, Tech::WaterMechanics, Tech::Papermaking, Tech::Armoring,
    Tech::PrecisionMechanics, Tech::LinenWeaving, Tech::SeaShipbuilding, Tech::OceanNavigation, Tech::BasicChemistry,
    Tech::Paving, Tech::StockLimits, Tech::CartsDepots, Tech::DonkeyBreeding, Tech::Windmills, Tech::CityLaw,
};

} // namespace

// Zapis decyzji (log i lista dla testów).
void RivalAi::note(const std::string& text) {
    decisions.push_back(text);
    if (decisions.size() > 40) decisions.erase(decisions.begin());
    if (log) std::printf("[ai %d] %s\n", faction_, text.c_str());
}

// Krok AI: co 3 s gry - badanie, poletka, jedna nowa budowa (najwyżej kilka placów naraz).
void RivalAi::update(World& w, float dt) {
    timer_ += dt;
    if (timer_ < 3.0f) return;
    timer_ = 0.0f;
    if (w.factions[faction_].victory) return;
    chooseResearch(w);
    addPlots(w);
    removeDepleted(w);
    int sites = 0;
    for (const Building& b : w.buildings) sites += b.alive && b.faction == faction_ && !b.constructed ? 1 : 0;
    if (sites < (w.factions[faction_].epoch >= 2 ? 4 : 3)) buildNext(w);
}

// Badanie: pierwsza dostępna technologia z listy kolejności.
void RivalAi::chooseResearch(World& w) {
    if (w.factions[faction_].activeTech >= 0) return;
    for (Tech t : kResearch) {
        if (w.canResearch(faction_, t)) {
            w.setResearch(faction_, t);
            note("bada " + std::string(techDef(t).name));
            return;
        }
    }
}

// Ile budynków danego typu chcemy teraz (najwyższy próg z list epok, do których dotarliśmy).
int RivalAi::wantedCount(const World& w, BuildingType type) const {
    int n = 0;
    for (const Want& x : kEpoch1) {
        if (x.type == type) n = std::max(n, x.count);
    }
    if (w.factions[faction_].epoch >= 2) {
        for (const Want& x : kEpoch2) {
            if (x.type == type) n = std::max(n, x.count);
        }
    }
    return n;
}

// Następna budowa: pierwszy brakujący budynek listy, dostępny technologicznie i z miejscem na mapie.
// Domy tylko wtedy, gdy brakuje miejsc dla rosnącej ludności.
bool RivalAi::buildNext(World& w) {
    // Wolne ręce: mieszkańcy bez pracy (z placami w budowie - każdy zabierze budowniczego).
    int sites = 0;
    for (const Building& b : w.buildings) sites += b.alive && b.faction == faction_ && !b.constructed ? 1 : 0;
    const int freeHands = w.population(faction_) - w.employed(faction_, 1) - w.employed(faction_, 2) - sites;
    const bool needHomes = w.housing(faction_) - w.population(faction_) <= 3;
    // Brak rąk do pracy: najpierw domy (więcej mieszkańców), nowe warsztaty poczekają.
    if (freeHands < 2 && needHomes && w.techAvailable(faction_, B::Hut) && tryPlace(w, B::Hut)) return true;
    // Żywność: zapotrzebowanie mieszkańców (porcje na minutę) z zapasem 30% kontra szacowana produkcja
    // rybaków (zimą połowa) i łowców. Za mało - najpierw kolejny producent żywności.
    const float demand = static_cast<float>(w.population(faction_)) * classDef(1).goods[0].perResidentPerMinute * 1.3f + 2.0f;
    const float fishPerMin = 60.0f / buildingDef(B::Fisher).recipe.cycle * 0.75f;   // zimą i w drodze - mniej
    const float meatPerMin = 60.0f / buildingDef(B::Hunter).recipe.cycle * 0.5f;     // łowca chodzi do lasu
    const float supply = static_cast<float>(w.countBuildings(faction_, B::Fisher, false)) * fishPerMin +
                         static_cast<float>(w.countBuildings(faction_, B::Hunter, false)) * meatPerMin +
                         static_cast<float>(w.countBuildings(faction_, B::Bakery, false)) * 10.0f;
    if (supply < demand && freeHands >= 2) {
        if (tryPlace(w, B::Fisher) || tryPlace(w, B::Hunter)) return true;
    }
    auto tryList = [&](const auto& list) {
        for (const Want& x : list) {
            if (w.countBuildings(faction_, x.type, false) >= x.count) continue;
            if (!w.techAvailable(faction_, x.type)) continue;
            if (x.type == B::Hut && !needHomes) continue;
            if (x.type != B::Hut && buildingDef(x.type).workers > 0 && freeHands < buildingDef(x.type).workers + 1) continue;
            if (tryPlace(w, x.type)) return true;
        }
        return false;
    };
    if (tryList(kEpoch1)) return true;
    return w.factions[faction_].epoch >= 2 && tryList(kEpoch2);
}

// Miejsce: pierścienie wokół Ratusza (najbliższe najpierw), z wolnym pasem wokół (miejsce na drogi).
// Po postawieniu - droga do sieci; bez drogi plac jest od razu rozbierany.
bool RivalAi::tryPlace(World& w, BuildingType type) {
    const Building& hall = w.buildings[w.factions[faction_].townHall];
    const Cell c0 = w.cellAt(hall.pos.x, hall.pos.z);
    const BuildingDef& d = buildingDef(type);
    const int size = d.size;
    // Zbieracze i leśniczy: spośród pierwszych dobrych miejsc wybieramy to z największą liczbą surowców
    // (las / skały) w zasięgu pracy, pozostałe budynki - najbliższe Ratusza.
    const bool resourceSite = d.kind == BuildingKind::Gatherer || d.kind == BuildingKind::Planter;
    const NodeKind kind = type == BuildingType::Quarry ? NodeKind::Rock : NodeKind::Tree;
    // Kotwica: budynek, z którym nowy współpracuje (dostawca / odbiorca) - stawiamy blisko niego, żeby trasy
    // tragarzy były krótkie. Domy przy targu, targ przy domach.
    BuildingType anchorType = BuildingType::Count;
    switch (type) {
    case B::Sawmill: anchorType = B::Woodcutter; break;
    case B::Scriptorium: anchorType = B::ClayPit; break;
    case B::Library: anchorType = B::Scriptorium; break;
    case B::Tanner: anchorType = B::Hunter; break;
    case B::Hut: case B::Well: case B::Campfire: case B::Shrine: anchorType = B::Market; break;
    case B::BronzeFoundry: anchorType = B::BronzeMine; break;
    case B::Bronzesmith: anchorType = B::BronzeFoundry; break;
    case B::CharcoalKiln: anchorType = B::BronzeFoundry; break;
    case B::Mill: anchorType = B::WheatFarm; break;
    case B::Bakery: anchorType = B::Mill; break;
    case B::Brewery: anchorType = B::BarleyFarm; break;
    case B::Spinnery: anchorType = B::SheepFarm; break;
    case B::Tailor: anchorType = B::Spinnery; break;
    case B::IronSmelter: anchorType = B::IronMine; break;
    case B::Toolsmith: anchorType = B::IronSmelter; break;
    case B::BookScriptorium: anchorType = B::PaperMill; break;
    case B::Glassworks: anchorType = B::SandPit; break;
    default: break;
    }
    Vec3 anchor = hall.pos;
    if (anchorType != BuildingType::Count) {
        for (const Building& b : w.buildings) {
            if (b.alive && b.faction == faction_ && b.type == anchorType) {
                anchor = b.pos;
                break;
            }
        }
    }
    std::vector<std::pair<float, Cell>> cands;
    for (int r = 4; r < 40 && cands.size() < (resourceSite ? 24u : 14u); ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                if (resourceSite && ((dx + dz) & 1)) continue;   // co druga komórka - szybciej
                const Cell c{c0.x + dx, c0.z + dz};
                if (w.canPlace(type, c, faction_) != PlaceResult::Ok) continue;
                // Wolny pas wokół (tylko AI): żaden budynek obok, żeby zostało miejsce na drogi.
                // Kopalnie stoją tam, gdzie jest złoże - bez wymogu wolnego pasa.
                const bool mine = d.site == SiteNeed::OnBronzeOre || d.site == SiteNeed::OnIronOre;
                bool roomy = true;
                for (int z = -1; z <= size && roomy && !mine; ++z) {
                    for (int x = -1; x <= size && roomy; ++x) roomy = w.buildingAt({c.x + x, c.z + z}) < 0;
                }
                if (!roomy) continue;
                float score = engine3d::distanceXZ(w.cellCenter(c), anchor) / kCellSize + static_cast<float>(r) * 0.3f;
                if (resourceSite) {
                    const Vec3 center = w.cellCenter({c.x + size / 2, c.z + size / 2});
                    int count = 0;
                    for (const ResourceNode& n : w.nodes) {
                        if (n.alive && n.kind == kind && engine3d::distanceXZ(n.pos, center) < d.range) ++count;
                    }
                    // Leśniczy chce miejsca na sadzonki (mało drzew), drwal - dużo drzew.
                    score = type == BuildingType::Forester ? static_cast<float>(count) + r * 0.5f : -static_cast<float>(count) * 3.0f + r;
                }
                cands.push_back({score, c});
            }
        }
    }
    std::sort(cands.begin(), cands.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    int tries = 0;
    for (const auto& [score, c] : cands) {
        if (++tries > 6) break;
        if (!w.canConnectCell({c.x + size / 2, c.z - 1}, faction_)) continue;   // bez drogi nie stawiamy
        const int id = w.placeBuilding(type, c, faction_);
        if (id < 0) continue;
        if (!connect(w, id)) {
            w.demolish(id);
            continue;
        }
        note("buduje " + std::string(d.name));
        return true;
    }
    return false;
}

// Droga od flagi nowego budynku do sieci (World::connectFlag - to samo polecenie ma gracz pod klawiszem).
bool RivalAi::connect(World& w, int building) {
    const int from = w.buildings[building].flag;
    if (from < 0) return false;
    if (w.flags[from].roads.empty() && w.connectFlag(from, faction_) < 0) return false;
    // Skrót do Ratusza, gdy trasa po drogach jest dużo dłuższa niż w linii prostej (drogi rosną "drzewem").
    const int hallFlag = w.buildings[w.factions[faction_].townHall].flag;
    w.step0Networks();
    const float straight = engine3d::distanceXZ(w.flags[from].pos, w.flags[hallFlag].pos);
    const float viaRoads = w.roadDistance(from, hallFlag);
    if (straight < 120.0f && viaRoads > straight * 1.8f + 20.0f) w.buildRoad(from, w.flags[hallFlag].cell, faction_);
    return true;
}

// Zbieracz bez surowca w zasięgu (wycięty las, wyczerpane skały) jest rozbierany - pracownik wraca, a lista
// budowy postawi go od nowa tam, gdzie surowiec jest. Drwal przy leśniczym czeka na sadzonki.
void RivalAi::removeDepleted(World& w) {
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (!b.alive || b.faction != faction_ || !b.constructed || b.stall != StallReason::NoResource) continue;
        if (b.type != BuildingType::Woodcutter && b.type != BuildingType::Quarry) continue;
        const NodeKind kind = b.type == BuildingType::Quarry ? NodeKind::Rock : NodeKind::Tree;
        int anyNodes = 0;   // także sadzonki - drwal przy rosnącym lesie poczeka
        for (const ResourceNode& n : w.nodes) {
            if (n.alive && n.kind == kind && engine3d::distanceXZ(n.pos, b.pos) < buildingDef(b.type).range) ++anyNodes;
        }
        if (anyNodes == 0) {
            w.demolish(static_cast<int>(i));
            note("rozbiera " + std::string(buildingDef(b.type).name) + " - brak surowca");
            return;
        }
    }
}

// Poletka: każda farma dostaje brakujące poletka na wolnych miejscach wokół siebie.
void RivalAi::addPlots(World& w) {
    for (size_t i = 0; i < w.buildings.size(); ++i) {
        const Building& b = w.buildings[i];
        if (!b.alive || b.faction != faction_ || buildingDef(b.type).kind != BuildingKind::Farm) continue;
        int alive = 0;
        for (int p : b.plots) alive += w.plots[p].alive ? 1 : 0;
        if (alive >= buildingDef(b.type).fieldPlots) continue;
        const Cell c0 = w.cellAt(b.pos.x, b.pos.z);
        bool placed = false;
        for (int r = 2; r < 8 && !placed; ++r) {
            for (int dz = -r; dz <= r && !placed; dz += 1) {
                for (int dx = -r; dx <= r && !placed; dx += 1) {
                    if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                    placed = w.placeFieldPlot(static_cast<int>(i), {c0.x + dx, c0.z + dz}) >= 0;
                }
            }
        }
    }
}

} // namespace imperium
