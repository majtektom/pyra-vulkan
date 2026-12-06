// Geografia AI: odkryte zasoby, lokalizacja budynków, ekspansja i połączenia dróg.
#include "ai/ai_planner.h"
#include "world/world_internal.h"
#include "rules/ai_economy_rules.h"

namespace settlers {

// Najlepsze skupisko drzew/skał na terytorium frakcji, którego nie obsługuje jeszcze żaden budynek typu "worker".
// Zwraca liczbę surowców w skupisku (promień 60) i jego środek.
int AiPlanner::resourceCluster(int f, NodeKind kind, BuildingType worker, Vec3& center) const {
    const float coveredR = buildingDef(worker).workRadius * kAiResourceCoverRatio;
    int best = 0;
    int sampled = 0;
    const auto& workers = eco_[f].own[static_cast<size_t>(worker)];
    for (size_t i = 0; i < w_.nodes.size() && sampled < 80; i += 3) {   // co trzeci węzeł - wystarczy do oceny
        const ResourceNode& nd = w_.nodes[i];
        if (!nd.alive || nd.kind != kind || w_.territoryOwnerAt(nd.pos) != f || !knows(f, nd.pos)) continue;
        bool covered = false;
        for (int bi : workers) covered |= distanceXZ(w_.buildings[bi].pos, nd.pos) < coveredR;
        if (covered) continue;
        ++sampled;
        const int c = w_.countNodesInRange(kind, nd.pos, 60.0f);
        if (c > best) {
            best = c;
            center = nd.pos;
        }
    }
    return best;
}

// Cel rozbudowy terytorium: najbliższy (od zamku) punkt poza naszym i wrogim terenem, w którym jest to, czego
// zabrakło: drzewa (drwal, leśniczy), skały (kamieniarz), góry (kopalnie). Inaczej - wolny teren najdalej od wroga.
bool AiPlanner::expansionTarget(int f, BuildingType wanted, Vec3& target, bool* blind) const {
    if (blind) *blind = false;
    const Vec3 home = homeOf(f);
    // Ziemia niczyja - AI ocenia tylko teren, który zna (mgła wojny AI).
    auto freeLand = [&](const Vec3& p) { return knows(f, p) && w_.territoryOwnerAt(p) < 0; };
    float best = 1e9f;
    bool found = false;
    // Tylko cele osiągalne lądem - las za morzem dawał rząd wież wzdłuż brzegu (każda "w stronę" celu).
    auto consider = [&](const Vec3& p) {
        const float d = distanceXZ(p, home);
        if (d < best && d < 700.0f && freeLand(p) && w_.landReachable(home, p)) {
            best = d;
            target = p;
            found = true;
        }
    };
    const bool trees = wanted == BuildingType::Woodcutter || wanted == BuildingType::Forester || wanted == BuildingType::Hunter;
    const bool rocks = wanted == BuildingType::Quarry;
    const bool mountains = wanted != BuildingType::Count && productionDef(wanted).kind == WorkKind::Mine;
    if (trees || rocks) {
        for (const auto& nd : w_.nodes) {
            if (nd.alive && nd.kind == (trees ? NodeKind::Tree : NodeKind::Rock)) consider(nd.pos);
        }
    } else if (mountains) {
        for (float r = 100.0f; r < 700.0f; r += 25.0f) {
            for (int k = 0; k < 36; ++k) {
                const float a = static_cast<float>(k) * 2.0f * PI / 36.0f;
                const Vec3 p{home.x + std::cos(a) * r, 0.0f, home.z + std::sin(a) * r};
                const float h = w_.heightAt(p.x, p.z);
                if (h >= kMountainLevel && h < kMountainLevel + 20.0f) consider(p);   // zbocze (szczyty są nieprzechodnie)
            }
        }
    }
    if (found) return true;
    if (blind) *blind = true;
    // Wolny teren: kierunek od ZNANYCH budynków wroga (rozbudowa "do tyłu" jest bezpieczniejsza); gdy wroga jeszcze
    // nie odkryto - w stronę środka mapy. Nieodkryty ląd też jest dobrym celem: wieża go odsłoni.
    Vec3 away = home * -1.0f;   // do środka mapy
    const auto& enemies = eco_[f].knownEnemyBuildings;
    if (!enemies.empty()) {
        Vec3 c{};
        for (int bi : enemies) c = c + w_.buildings[bi].pos;
        away = home - c * (1.0f / static_cast<float>(enemies.size()));
    }
    const float len = std::sqrt(away.x * away.x + away.z * away.z);
    const float base = len > 1.0f ? std::atan2(away.z, away.x) : 0.0f;
    auto landToClaim = [&](const Vec3& p) { return !knows(f, p) || w_.territoryOwnerAt(p) < 0; };
    for (int k = 0; k < 12 && !found; ++k) {
        const float a = base + static_cast<float>((k + 1) / 2) * ((k % 2) ? 0.5f : -0.5f);
        for (float r = 150.0f; r < 500.0f && !found; r += 25.0f) {
            const Vec3 p{home.x + std::cos(a) * r, 0.0f, home.z + std::sin(a) * r};
            if (w_.heightAt(p.x, p.z) > kWaterLevel + 2.0f && w_.heightAt(p.x, p.z) < kMountainLevel && landToClaim(p) &&
                w_.landReachable(home, p)) {
                target = p;
                found = true;
            }
        }
    }
    return found;
}

// Miejsce dla budynku: przy surowcach / dostawcach / zamku, zależnie od typu.
bool AiPlanner::findSpot(int f, BuildingType t, Vec3& spot) {
    const Vec3 home = homeOf(f);
    const float maxR = buildingDef(BuildingType::Castle).territoryRadius - 25.0f;
    const Economy& e = eco_[f];
    auto centroid = [&](std::initializer_list<BuildingType> types, Vec3& c) {
        Vec3 sum{};
        int n = 0;
        for (BuildingType ty : types) {
            for (int bi : e.own[static_cast<size_t>(ty)]) {
                sum = sum + w_.buildings[bi].pos;
                ++n;
            }
        }
        if (n > 0) c = sum * (1.0f / static_cast<float>(n));
        return n > 0;
    };
    Vec3 c;
    switch (t) {
    case BuildingType::Woodcutter:
        // Drwal tylko przy lesie (choćby małym) - bez drzew na terytorium AI poszerza teren wieżą w stronę lasu.
        return resourceCluster(f, NodeKind::Tree, t, c) >= kAiMinTreeCluster &&
               w_.findPlacementNear(t, f, c, 8.0f, 45.0f, spot);
    case BuildingType::Quarry:
        // Kamieniarz tylko przy skałach - gdzie indziej od razu zostałby bez pracy.
        return resourceCluster(f, NodeKind::Rock, t, c) >= kAiMinRockCluster &&
               w_.findPlacementNear(t, f, c, 8.0f, 40.0f, spot);
    case BuildingType::Hunter:
        // Myśliwy tylko przy lesie (minimum 5 drzew obok siebie) - poza lasem nie ma zwierzyny.
        return resourceCluster(f, NodeKind::Tree, t, c) >= kForestMinTrees && w_.isForestAt(c) &&
               w_.findPlacementNear(t, f, c, 8.0f, 50.0f, spot);
    case BuildingType::Forester: {
        // Przy drwalu, który nie ma leśniczego w pobliżu (leśniczy sadzi w promieniu 60).
        for (int wi : e.own[static_cast<size_t>(BuildingType::Woodcutter)]) {
            const Building& w = w_.buildings[wi];
            bool has = false;
            for (int fi : e.own[static_cast<size_t>(BuildingType::Forester)]) has |= distanceXZ(w_.buildings[fi].pos, w.pos) < 100.0f;
            if (!has && w_.findPlacementNear(t, f, w.pos, 12.0f, 50.0f, spot)) return true;
        }
        break;
    }
    case BuildingType::Sawmill:
        if (centroid({BuildingType::Woodcutter}, c) && w_.findPlacementNear(t, f, c, 10.0f, 60.0f, spot)) return true;
        break;
    case BuildingType::Mill:
    case BuildingType::Bakery:
        if (centroid({BuildingType::Farm, BuildingType::Mill}, c) && w_.findPlacementNear(t, f, c, 10.0f, 60.0f, spot)) return true;
        break;
    case BuildingType::Smelter:
    case BuildingType::Smithy:
        if (centroid({BuildingType::CoalMine, BuildingType::OreMine, BuildingType::Smelter}, c) &&
            w_.findPlacementNear(t, f, c, 15.0f, 70.0f, spot)) {
            return true;
        }
        break;
    case BuildingType::Warehouse: {
        // Magazyn blisko produkcji: w okolicy środka ciężkości warsztatów.
        Vec3 sum{};
        int n = 0;
        for (size_t t = 0; t < e.own.size(); ++t) {
            if (!producesGoods(static_cast<BuildingType>(t))) continue;
            for (int bi : e.own[t]) {
                sum = sum + w_.buildings[bi].pos;
                ++n;
            }
        }
        if (n > 0 && w_.findPlacementNear(t, f, sum * (1.0f / static_cast<float>(n)), 10.0f, 70.0f, spot)) return true;
        break;
    }
    case BuildingType::Tower: {
        if (defenseTower_) {
            // Wieża obronna: przy froncie, mogą stać gęsto (byle nie jedna na drugiej) - teren nie musi przybywać.
            Vec3 front;
            int level = 0;
            if (!defenseFront(f, front, level)) return false;
            const float towerR = buildingDef(BuildingType::Tower).territoryRadius;
            auto spaced = [&](const Vec3& p) {
                for (int bi : e.own[static_cast<size_t>(BuildingType::Tower)]) {
                    if (distanceXZ(w_.buildings[bi].pos, p) < towerR * 0.3f) return false;
                }
                return true;
            };
            return w_.findPlacementNear(t, f, front, 0.0f, 50.0f, spot, spaced);
        }
        // Wieża ma sens tylko, gdy poszerza teren o ląd: min. 35% jej zasięgu to nowa, osiągalna ziemia, i nie stoi
        // przy innej wieży / zamku (wcześniej przy morzu powstawał rząd wież, z których każda dodawała tylko wodę).
        const float towerR = buildingDef(BuildingType::Tower).territoryRadius;
        auto worthIt = [&](const Vec3& p) {
            for (BuildingType ty : {BuildingType::Tower, BuildingType::Castle}) {
                for (int bi : e.own[static_cast<size_t>(ty)]) {
                    if (distanceXZ(w_.buildings[bi].pos, p) < towerR * 0.8f) return false;
                }
            }
            const float g = towerGain(f, p);
            towerBestGain_ = std::max(towerBestGain_, g);
            return g >= 0.35f;
        };
        towerBestGain_ = 0.0f;
        // W stronę tego, czego brakuje: idziemy od celu w stronę zamku aż do pierwszego punktu na własnym terenie.
        Vec3 target;
        if (expansionTarget(f, w_.factions[f].aiExpandFor >= 0 ? static_cast<BuildingType>(w_.factions[f].aiExpandFor) : BuildingType::Count, target)) {
            Vec3 dir = home - target;
            dir.y = 0.0f;
            const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
            if (len > 1.0f) {
                dir = dir * (1.0f / len);
                for (float d = 0.0f; d < len; d += 15.0f) {
                    const Vec3 p = target + dir * d;
                    if (w_.territoryOwnerAt(p) != f) continue;
                    const Vec3 inside = p + dir * 20.0f;   // kawałek w głąb, żeby budynek zmieścił się na naszym
                    if (w_.findPlacementNear(t, f, inside, 0.0f, 35.0f, spot, worthIt)) return true;
                    break;
                }
            }
        }
        return w_.findPlacementNear(t, f, home, maxR * 0.7f, maxR + 60.0f, spot, worthIt);
    }
    case BuildingType::Barracks:
        if (w_.findPlacementNear(t, f, home, 30.0f, maxR, spot)) return true;
        return w_.findPlacementNear(t, f, home, maxR, maxR + 120.0f, spot);   // duży budynek - szukamy dalej
    default: break;
    }
    // Kopalnie (góry), rybak (woda) i reszta: gdziekolwiek na terytorium - canPlace sprawdza warunki.
    return w_.findPlacementNear(t, f, home, 30.0f, maxR + 60.0f, spot);
}

// Obrona: przy zagrożeniu (wróg blisko granicy albo niedawny atak) gęsto wieże na froncie - od strony, z której
// wróg przychodzi. Tylko przy działającej gospodarce (tartak, kilka budynków) i z limitem zależnym od wielkości
// osady i liczby żołnierzy (wieża bez załogi nie strzela).
void AiPlanner::chooseDefenseTower(int f, const Economy& e, Choice& choice) {
    Vec3 front;
    int level = 0;
    const bool hasStoneSource = e.count(BuildingType::Quarry) + e.count(BuildingType::Mine) > 0;
    if (!hasStoneSource || e.total[static_cast<size_t>(BuildingType::Sawmill)] == 0 || e.buildingCount < 8 ||
        !defenseFront(f, front, level)) return;

    // Wieże frontu = wszystkie w stożku +-35° w stronę zagrożenia (nie tylko przy bieżącym punkcie frontu - ten
    // przesuwa się z każdą wieżą i wieże pełzłyby w stronę wroga bez końca).
    constexpr float kCos35 = kAiFrontTowerCos;
    const Vec3 home = homeOf(f);
    Vec3 toFront = front - home;
    toFront.y = 0.0f;
    const float frontLen = std::max(1.0f, std::sqrt(toFront.x * toFront.x + toFront.z * toFront.z));
    int frontTowers = 0;
    for (int bi : e.own[static_cast<size_t>(BuildingType::Tower)]) {
        Vec3 v = w_.buildings[bi].pos - home;
        v.y = 0.0f;
        const float len = std::sqrt(v.x * v.x + v.z * v.z);
        if (len < 1.0f) continue;
        frontTowers += (v.x * toFront.x + v.z * toFront.z) / (len * frontLen) > kCos35 ? 1 : 0;
    }
    const int maxFront = std::min(kAiFrontTowerBase + e.buildingCount / kAiFrontTowerPerBuildings, kAiFrontTowerMax) +
                         (level >= kAiThreatRecentAttack ? 1 : 0);
    // Wieża obronna tylko, gdy stać na nią od razu - obrona nie może uruchamiać "budowy producenta materiału".
    const bool affordable = e.have.canAfford(buildingDef(BuildingType::Tower).cost);
    if (frontTowers < maxFront && frontTowers <= e.soldiers && affordable) {
        const float score = kAiScoreDefenseTower + static_cast<float>(level) * 5.0f;
        choice.consider(BuildingType::Tower, score,
                        std::string("obrona frontu (") + (level >= kAiThreatRecentAttack ? "niedawny atak" : "wróg blisko granicy") +
                            ", wież na froncie " + std::to_string(frontTowers) + "/" + std::to_string(maxFront) + ")",
                        true);
    }
}

// Szuka miejsca dla wybranego budynku (z zamiennikami: rybak -> myśliwy, kamieniarz -> kopalnia), stawia go
// i łączy drogą. Porażki zapamiętuje w FactionState - po dwóch AI stawia wieżę poszerzającą teren.
void AiPlanner::placeChosen(int f, Choice choice) {
    FactionState& fs = w_.factions[f];
    BuildingType next = choice.next;
    std::string& why = choice.why;
    Vec3 spot;
    bool found = findSpot(f, next, spot);
    if (!found && next == BuildingType::Fisher) {   // brak wody - myśliwy, ale tylko gdy jest las
        Vec3 hunterSpot;
        if (findSpot(f, BuildingType::Hunter, hunterSpot)) {
            next = BuildingType::Hunter;
            spot = hunterSpot;
            found = true;
        }
    }
    if (!found && next == BuildingType::Quarry) {   // brak skał - kopalnia kamienia w górach
        Vec3 mineSpot;
        if (findSpot(f, BuildingType::Mine, mineSpot)) {
            next = BuildingType::Mine;
            spot = mineSpot;
            found = true;
        }
    }
    if (!found && next == BuildingType::Tower && defenseTower_) {
        logDecision(f, "nie ma miejsca na wieżę obronną przy froncie (" + why + ")");
        return;
    }
    if (!found && next == BuildingType::Tower) {
        // Nie ma miejsca, w którym wieża dodałaby ląd - przez minutę bez wież poszerzających (bez prób co 3 s,
        // które blokowałyby inne budowy i zalewały log).
        fs.aiPlacementFailures = 0;
        fs.aiNoTowerUntil = w_.gameTime + 60.0f;
        logDecision(f, std::string("żadna wieża nie poszerzy już lądu (najlepsze miejsce: ") +
                             std::to_string(static_cast<int>(towerBestGain_ * 100.0f)) + "% nowego lądu; " + why +
                             ") - rezygnuje z wieży");
        return;
    }
    if (!found) {
        fs.aiPlacementFailures++;
        if (next != BuildingType::Tower) fs.aiExpandFor = static_cast<int>(next);
        logDecision(f, std::string("nie ma gdzie postawić: ") + buildingDef(next).name + " (" + why + ")");
        return;
    }
    if (next == BuildingType::Tower) {
        if (!defenseTower_) why += " (nowy ląd " + std::to_string(static_cast<int>(towerGain(f, spot) * 100.0f)) + "% zasięgu)";
        fs.aiPlacementFailures = 0;
        fs.aiExpandFor = -1;
    } else {
        fs.aiPlacementFailures = std::max(0, fs.aiPlacementFailures - 1);
    }
    const int id = w_.placeBuilding(next, spot, f, false, 0.0f);
    if (!w_.autoConnectFlag(w_.buildings[id].flag)) {   // bez drogi tragarze nie dowiozą materiałów
        w_.demolish(id);
        fs.aiPlacementFailures++;
        logDecision(f, std::string("nie da się poprowadzić drogi do: ") + buildingDef(next).name + " - rezygnuje");
        return;
    }
    if (choice.score >= 0.0f) why += " [utility " + std::to_string(static_cast<int>(choice.score)) + "]";
    logDecision(f, std::string("buduje ") + buildingDef(next).name + " - " + why);
}

// Budynki bez połączenia z siecią dróg: AI dobudowuje drogę (najwyżej 2 na raz,
// żeby jeden "myślący" krok nie trwał za długo).
void AiPlanner::connectRoads(int f) {
    int tries = 0;
    for (const auto& b : w_.buildings) {
        if (tries >= kAiRoadConnectionsPerStep) break;
        if (!b.alive || b.faction != f || b.flag < 0 || b.type == BuildingType::Castle) continue;
        if (!b.constructed && b.type == BuildingType::Warehouse && w_.flagConnected(b.flag)) continue;
        if (w_.buildingLinked(b)) continue;
        ++tries;
        w_.autoConnectFlag(b.flag);
    }
    // Flagi z łupem z przejętego terenu (bez budynku, niepołączone z magazynem) - podłącz, żeby tragarze
    // zabrali towar. Przejęta sieć dróg wroga wystarczy połączyć jedną drogą.
    for (size_t i = 0; i < w_.flags.size() && tries < kAiRoadConnectionsPerStep; ++i) {
        const Flag& fl = w_.flags[i];
        if (!fl.alive || fl.faction != f || fl.building >= 0 || fl.goods.empty() || fl.connected) continue;
        ++tries;
        w_.autoConnectFlag(static_cast<int>(i));
    }
}

// Próbki w kole zasięgu wieży (3 pierścienie x 16 kierunków): ląd nad wodą, nie nasz, osiągalny z zamku.
// Teren nieodkryty też się liczy - wieża go odsłoni (kształt terenu AI może znać, mgła ukrywa obiekty).
float AiPlanner::towerGain(int f, const Vec3& p) const {
    const float R = buildingDef(BuildingType::Tower).territoryRadius;
    const Vec3 home = homeOf(f);
    int total = 0, gain = 0;
    for (float k : {0.4f, 0.7f, 0.95f}) {
        for (int a = 0; a < 16; ++a) {
            const float ang = static_cast<float>(a) * 2.0f * PI / 16.0f;
            const Vec3 q{p.x + std::cos(ang) * R * k, 0.0f, p.z + std::sin(ang) * R * k};
            ++total;
            if (std::abs(q.x) > kWorldHalf || std::abs(q.z) > kWorldHalf) continue;
            if (w_.heightAt(q.x, q.z) < kWaterLevel + 1.0f || w_.territoryOwnerAt(q) == f) continue;
            if (w_.landReachable(home, q)) ++gain;
        }
    }
    return total > 0 ? static_cast<float>(gain) / static_cast<float>(total) : 0.0f;
}

// Gdzie AI ma bronić się wieżami: skąd przyszedł ostatni atak (ostatnie 3 min), inaczej najbliższy znany wróg;
// level - jak pilna jest obrona (0 - brak zagrożenia).
bool AiPlanner::defenseFront(int f, Vec3& front, int& level) const {
    const Vec3 home = homeOf(f);
    const FactionState& fs = w_.factions[f];
    Vec3 threat;
    level = 0;
    if (w_.gameTime - fs.lastAttackTime < 180.0f) {
        threat = fs.lastAttackPos;   // stąd przyszedł ostatni atak
        level = 2;
    } else {
        // Najbliższy znany budynek wroga - jeśli blisko, stamtąd najpewniej przyjdzie atak.
        float best = 650.0f;
        for (int bi : eco_[f].knownEnemyBuildings) {
            const float d = distanceXZ(w_.buildings[bi].pos, home);
            if (d < best) {
                best = d;
                threat = w_.buildings[bi].pos;
                level = 1;
            }
        }
    }
    if (level == 0) return false;
    // Od zagrożenia w stronę zamku do pierwszego punktu na naszym terenie, potem kawałek w głąb.
    Vec3 dir = home - threat;
    dir.y = 0.0f;
    const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    if (len < 1.0f) {
        front = home;
        return true;
    }
    dir = dir * (1.0f / len);
    for (float d = 0.0f; d < len; d += 10.0f) {
        const Vec3 p = threat + dir * d;
        if (w_.territoryOwnerAt(p) == f) {
            front = p + dir * 20.0f;
            return true;
        }
    }
    front = home;   // atak w środku naszego terenu - bronimy zamku
    return true;
}

} // namespace settlers
