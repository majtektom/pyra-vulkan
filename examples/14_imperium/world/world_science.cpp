// Nauka (fizyczne tabliczki i księgi), technologie, kultura, terytorium, przejście epok.
#include <algorithm>
#include <cmath>

#include "world/imp_world.h"

namespace imperium {

namespace {
constexpr float kHallRadius = 66.0f;        // promień terenu wokół Ratusza (m)
constexpr float kCultureRadiusMax = 72.0f;  // największe poszerzenie granic z kultury (m)
constexpr float kCultureToMeters = 0.35f;   // metry granicy na punkt kultury
} // namespace

// Czy technologię można teraz badać: niezbadana, z obecnej lub wcześniejszej epoki, wymagania spełnione.
bool World::canResearch(int faction, Tech t) const {
    const FactionState& fs = factions[faction];
    const TechDef& d = techDef(t);
    if (fs.researched[ti(t)] || d.epoch > fs.epoch) return false;
    for (Tech r : d.requires_) {
        if (!fs.researched[ti(r)]) return false;
    }
    return true;
}

// Wybór badanej technologii (punkty z "banku" od razu do niej trafiają).
bool World::setResearch(int faction, Tech t) {
    if (!canResearch(faction, t)) return false;
    FactionState& fs = factions[faction];
    fs.activeTech = ti(t);
    if (fs.scienceBank > 0.0f) {
        const float bank = fs.scienceBank;
        fs.scienceBank = 0.0f;
        addSciencePoints(faction, bank);
    }
    return true;
}

// Punkty nauki z dostarczonej tabliczki / księgi: do badanej technologii, bez niej - do banku.
void World::addSciencePoints(int faction, float points) {
    FactionState& fs = factions[faction];
    if (fs.activeTech < 0) {
        fs.scienceBank += points;
        return;
    }
    const Tech t = static_cast<Tech>(fs.activeTech);
    fs.techProgress[ti(t)] += points;
    const float cost = static_cast<float>(techDef(t).cost);
    if (fs.techProgress[ti(t)] >= cost) {
        const float over = fs.techProgress[ti(t)] - cost;
        fs.techProgress[ti(t)] = cost;
        fs.researched[ti(t)] = true;
        fs.activeTech = -1;
        fs.scienceBank += over;
        pushMessage(faction, std::string("Zbadano: ") + std::string(techDef(t).name), MsgKind::Good);
        if (faction == kPlayer) sounds.push_back({"research", {}, 0.8f});
    }
}

// Kultura (co sekundę): budynki z kulturą (gotowe; z robotnikami, jeśli ich wymagają). Granice rosną z kulturą.
void World::updateScience(int faction) {
    FactionState& fs = factions[faction];
    float perMinute = 0.0f;
    for (const Building& b : buildings) {
        if (!b.alive || !b.constructed || b.faction != faction) continue;
        const BuildingDef& d = buildingDef(b.type);
        if (d.culture <= 0) continue;
        if (d.workers > 0 && static_cast<int>(b.workers.size()) < d.workers) continue;
        if (d.kind == BuildingKind::Watchtower && !b.manned) continue;
        perMinute += static_cast<float>(d.culture);
    }
    fs.culture += perMinute / 60.0f;
    if (fs.culture - fs.cultureApplied >= 10.0f) territoryDirty_ = true;
}

// Terytorium: koła wokół Ratusza (rośnie z kulturą) i obsadzonych Strażnic. Teren zajęty przez jedną
// frakcję nie przechodzi do drugiej (w v1 nie ma przejmowania granic).
void World::recomputeTerritory() {
    std::vector<int8_t> next(owner_.size(), -1);
    for (int f = 0; f < kFactionCount; ++f) {
        FactionState& fs = factions[f];
        fs.cultureApplied = fs.culture;
        const float bonus = std::min(kCultureRadiusMax, fs.culture * kCultureToMeters);
        struct Src {
            Vec3 pos;
            float r;
        };
        std::vector<Src> sources;
        for (const Building& b : buildings) {
            if (!b.alive || b.faction != f || !b.constructed) continue;
            if (b.type == BuildingType::TownHall) sources.push_back({b.pos, kHallRadius + bonus});
            if (b.type == BuildingType::Watchtower && b.manned) sources.push_back({b.pos, buildingDef(b.type).range + bonus * 0.5f});
        }
        for (const Src& s : sources) {
            const Cell c = cellAt(s.pos.x, s.pos.z);
            const int r = static_cast<int>(s.r / kCellSize) + 1;
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    const Cell q{c.x + dx, c.z + dz};
                    if (!inMap(q)) continue;
                    if (engine3d::distanceXZ(cellCenter(q), s.pos) > s.r) continue;
                    int8_t& o = next[idx(q)];
                    // Dotychczasowy właściciel zostaje (granice się nie przejmują).
                    const int8_t prevOwner = owner_[idx(q)];
                    if (prevOwner >= 0 && prevOwner != f) continue;
                    if (o < 0) o = static_cast<int8_t>(f);
                }
            }
        }
    }
    // Raz zajęty teren zostaje (zniszczona strażnica nie oddaje ziemi w v1).
    for (size_t i = 0; i < next.size(); ++i) {
        if (next[i] < 0) next[i] = owner_[i];
    }
    owner_ = std::move(next);
    territoryDirty_ = false;
    ++territoryVersion_;
    ++mapVersion_;
}

// Warunek wejścia w kolejną epokę: wielki projekt ukończony, technologie, mieszkańcy danej klasy, budynki.
bool World::epochConditionMet(int faction, std::string* missing) const {
    const FactionState& fs = factions[faction];
    const EpochDef& e = epochDef(fs.epoch);
    std::string why;
    if (countBuildings(faction, e.monument) == 0) why += std::string(buildingDef(e.monument).name) + "; ";
    for (Tech t : e.requiredTechs) {
        if (!fs.researched[ti(t)]) why += std::string(techDef(t).name) + "; ";
    }
    const int pop = populationOfClass(faction, e.requiredClass);
    if (pop < e.requiredPopulation) {
        why += std::to_string(pop) + "/" + std::to_string(e.requiredPopulation) + " " + std::string(classDef(e.requiredClass).name) + "; ";
    }
    for (BuildingType bt : e.requiredBuildings) {
        bool ok = false;
        for (const Building& b : buildings) {
            ok |= b.alive && b.faction == faction && b.type == bt && b.constructed && (bt != BuildingType::Watchtower || b.manned);
        }
        if (!ok) why += std::string(buildingDef(bt).name) + "; ";
    }
    if (missing) *missing = why;
    return why.empty();
}

// Przejście epoki (co sekundę): Ep. I -> II, a spełnienie warunków Ep. II = zwycięstwo wersji v1.
void World::checkEpoch(int faction) {
    FactionState& fs = factions[faction];
    if (fs.victory || !epochConditionMet(faction)) return;
    if (fs.epoch < kEpochCount) {
        ++fs.epoch;
        pushMessage(faction, std::string("Nowa Epoka: ") + std::string(epochDef(fs.epoch).name), MsgKind::Good);
        if (faction == kPlayer) sounds.push_back({"epoch", {}, 1.0f});
    } else {
        fs.victory = true;
        pushMessage(faction, "Warunki Epoki III spełnione - zwycięstwo!", MsgKind::Good);
    }
}

} // namespace imperium
