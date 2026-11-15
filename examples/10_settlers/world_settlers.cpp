/**
 * world_settlers.cpp - zachowanie osadników.
 *
 * Osadnik to AUTOMAT STANÓW (pole Unit::state). W każdej klatce wykonuje się funkcja
 * odpowiadająca bieżącemu stanowi; funkcja może zmienić stan na kolejny.
 *
 *   BUDOWA / NAPRAWA:
 *     Idle --(dispatchJobs)--> GoBuild --(dotarł)--> Building --(gotowe)--> Idle
 *
 *   PRACA W WARSZTACIE (drwal, kamieniarz, farma, kopalnia):
 *     Idle --(dispatchJobs)--> GoToWork --(dotarł do drzwi)--> WorkWait
 *     WorkWait --> GoGather --(dotarł do drzewa/skały/pola)--> Gathering --> ReturnHome --> WorkWait ...
 *     W ReturnHome pracownik odkłada towary na fladze przed warsztatem. Gdy flaga jest pełna,
 *     czeka w WorkWait z towarem w rękach - produkcja stoi, dopóki tragarz nie odbierze towarów.
 *
 *   TRAGARZ (world_roads.cpp):
 *     Idle --(manageCarriers)--> GoToRoad (do flagi zamku) --> CarrierWait
 *     CarrierWait --(zlecenie)--> GoToRoad (po towar) --> CarrierWalk (z towarem do celu) --> CarrierWait
 *
 *   UCIECZKA (osadnicy):
 *     dowolny stan --(wróg w pobliżu)--> Flee --(wróg odszedł)--> Idle
 *     Osadnik chowa się pod wieżą / w zamku; jeśli tam też jest atakowany - ucieka dalej od wroga.
 *
 * Przydział prac (kto buduje, kto pracuje) robi World::dispatchJobs w world_update.cpp.
 * Ten sam stan GoBuild/Building służy też do naprawy ukończonego, uszkodzonego budynku.
 *
 * Reguła wspólna dla wszystkich stanów: jeśli budynek, do którego osadnik jest przypisany,
 * przestał istnieć (albo osadnik nie jest już jego pracownikiem) - osadnik wraca do Idle.
 */
#include "world_internal.h"

namespace settlers {

// =====================================================================================
// Rozdzielnik stanów
// =====================================================================================

void World::updateSettler(Unit& u, int id, float dt) {
    // Osadnik nie walczy: wróg w pobliżu przerywa pracę i każe szukać schronienia.
    if (u.state != UnitState::Flee) {
        u.fleeCheck -= dt;
        if (u.fleeCheck <= 0.0f) {
            u.fleeCheck = 0.5f;
            Vec3 threatPos;
            if (findSettlerThreat(u, kSettlerCalmRadius, threatPos)) startFlee(u, threatPos);
        }
    }
    if (u.state == UnitState::Flee) {
        settlerFlee(u, id, dt);
    } else switch (u.state) {
    case UnitState::Idle:       settlerIdle(u, dt); break;
    case UnitState::GoBuild:    settlerGoBuild(u, dt); break;
    case UnitState::Building:   settlerBuild(u, dt); break;
    case UnitState::GoToWork:   settlerGoToWork(u, id, dt); break;
    case UnitState::GoToBarracks: settlerGoToBarracks(u, id, dt); break;
    case UnitState::Training:   settlerTraining(u, id, dt); break;
    case UnitState::WorkWait:   settlerWorkWait(u, id, dt); break;
    case UnitState::GoGather:   settlerGoGather(u, id, dt); break;
    case UnitState::Gathering:  settlerGather(u, id, dt); break;
    case UnitState::ReturnHome: settlerReturnHome(u, id, dt); break;
    case UnitState::GoToRoad:
    case UnitState::CarrierWait:
    case UnitState::CarrierWalk: transport_.updateCarrier(u, id, dt); break;
    default:                    u.state = UnitState::Idle; break;   // stany wojskowe nie dotyczą osadników
    }

    // Model postaci zależy od tego, co osadnik niesie (pusty / drewno / kamień / zboże).
    setUnitMesh(u, unitMeshName(u.type, u.faction, u.carry));
}

// =====================================================================================
// Funkcje pomocnicze
// =====================================================================================

Building* World::assignedBuilding(Unit& u) {
    if (u.building < 0 || u.building >= static_cast<int>(buildings.size())) return nullptr;
    Building& b = buildings[u.building];
    return b.alive ? &b : nullptr;
}

// Warsztat, w którym osadnik jest pracownikiem - albo nullptr, gdy przestał nim być.
Building* World::workplaceOf(Unit& u, int id) {
    Building* b = assignedBuilding(u);
    // Miejscem pracy jest tylko ukończony, nieuśpiony budynek, w którym ten osadnik jest pracownikiem.
    if (!b || !b->constructed || b->sleeping || b->worker != id) return nullptr;
    return b;
}

// Czy jednostka nie ma już punktów ścieżki do przejścia.
bool World::pathFinished(const Unit& u) {
    return u.path.empty() || u.pathIndex >= u.path.size();
}

// Płynny obrót jednostki w stronę celu.
void World::faceTowards(Unit& u, const Vec3& target, float dt) {
    const float wanted = std::atan2(target.x - u.pos.x, target.z - u.pos.z);
    u.yaw = angleLerp(u.yaw, wanted, std::min(1.0f, dt * 6.0f));
}

// Dźwięk pracy (siekiera, kilof, młotek) w losowych odstępach.
void World::playWorkSound(Unit& u, const char* sound, const Vec3& where, float minGap, float maxGap, float volume, float dt) {
    u.sfxTimer -= dt;
    if (u.sfxTimer <= 0.0f) {
        u.sfxTimer = randf(minGap, maxGap);
        emitSound(sound, where, volume);
    }
}

// Odłożenie niesionego surowca na fladze warsztatu (kGoodsPerTrip towarów); pracownik odpoczywa
// i rusza na kolejny kurs. Gdy flaga jest pełna, czeka z towarem przy wejściu (WorkWait ponawia próbę).
void World::deliverCarriedResource(Unit& u, Building& b) {
    if (!depositAtWorkshopFlag(u, b)) {
        u.state = UnitState::WorkWait;
        u.timer = 1.0f;
        u.path.clear();
        return;
    }
    b.produced++;
    u.carry = CarryType::None;
    u.state = UnitState::WorkWait;
    u.timer = 1.5f;   // krótki odpoczynek przed kolejnym kursem
    u.path.clear();
}

// =====================================================================================
// Stany
// =====================================================================================

// Bez zadania: osadnik spaceruje powoli w pobliżu bramy zamku i czeka na przydział.
void World::settlerIdle(Unit& u, float dt) {
    // Bezczynny osadnik czeka w swoim rejonie (guardPos = miejsce zakończenia pracy albo przydzielony
    // posterunek), żeby zadanie dostał najbliższy człowiek, a nie ktoś biegnący spod zamku.
    const int castle = factions[u.faction].castle;
    u.timer -= dt;
    if (u.timer <= 0.0f) {
        u.timer = randf(4.0f, 9.0f);
        if (castle >= 0 && buildings[castle].alive &&
            distanceXZ(u.guardPos, buildings[castle].door()) < 30.0f) {
            // Jednostka z posterunkiem pod zamkiem: rozsyłamy ją do flagi w innym rejonie.
            assignIdleRestPost(u);
        }
        const float angle = randf(0.0f, 2.0f * PI);
        const float radius = randf(4.0f, 22.0f);
        setPath(u, {u.guardPos.x + std::cos(angle) * radius, 0.0f, u.guardPos.z + std::sin(angle) * radius});
        if (u.path.empty()) setPath(u, u.guardPos);
    }
    // Do posterunku idziemy żwawiej; na miejscu zostaje wolny spacer.
    const float distPost = distanceXZ(u.pos, u.guardPos);
    followPath(u, dt * (distPost > 30.0f ? 0.8f : 0.45f), 0.5f);
}
// Punkt ucieczki w pole: przeciwnie do wroga, z próbami obrotu (żeby nie wpaść w wodę / skałę).
void World::runFromThreat(Unit& u, const Vec3& threatPos) {
    Vec3 dir = subtract(u.pos, threatPos);
    dir.y = 0.0f;
    if (dot(dir, dir) < 0.01f) dir = {1.0f, 0.0f, 0.0f};
    dir = normalize(dir);
    for (int k = 0; k < 5; ++k) {
        const float a = (k % 2 == 0 ? 1.0f : -1.0f) * static_cast<float>((k + 1) / 2) * 0.6f;
        setPath(u, add(u.pos, multiply(rotateY(dir, a), 90.0f)));
        if (!u.path.empty()) return;
    }
    u.path.clear();   // nie ma gdzie uciec - zostaje na miejscu
}

// Najbliższe schronienie frakcji. Zamek bierzemy zawsze, wieżę - tylko z zasięgu poszukiwań.
// fartherFromThreat: szukamy dopiero miejsca ODDALONEGO od wroga niż obecne (gdy schronienie nie wystarcza).
int World::chooseFleeBuilding(const Unit& u, const Vec3& threatPos, int avoid, bool fartherFromThreat) const {
    int best = -1;
    float bestScore = 1e9f;
    const float hereFromThreat = distanceXZ(u.pos, threatPos);
    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        if (!b.alive || !b.constructed || b.faction != u.faction) continue;
        if (b.type != BuildingType::Castle && b.type != BuildingType::Tower) continue;
        if (static_cast<int>(i) == avoid) continue;
        const float reach = distanceXZ(u.pos, b.pos);
        if (b.type == BuildingType::Tower && reach > kSettlerFleeSearchRadius) continue;
        const float fromThreat = distanceXZ(b.pos, threatPos);
        if (fartherFromThreat && fromThreat < hereFromThreat + 20.0f) continue;
        // Blisko i daleko od wroga; obsadzona wieża jest pewniejszym schronieniem (strzela).
        float score = reach - std::min(fromThreat, 150.0f) * 0.4f;
        if (b.type == BuildingType::Tower && garrisonOf(static_cast<int>(i)) > 0) score -= 25.0f;
        if (score < bestScore) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Czy osadnik jest w zasięgu ataku wroga: łucznicy strzelają z dystansu, miecznicy tylko z bliska.
// Żołnierze w wieżach (Garrison) nie liczą się jako jednostki - strzela sama wieża, ale tylko poza
// terytorium osadnika (na własnej ziemi cywile są chronieni przed ostrzałem).
bool World::findSettlerThreat(const Unit& u, float radius, Vec3& outPos) const {
    float bestD = 1e9f;
    for (const auto& other : units) {
        if (!other.alive || other.faction == u.faction || other.type == UnitType::Settler ||
            other.state == UnitState::Garrison) continue;
        const UnitDef& def = unitDef(other.type);
        const float reach = def.range + def.radius;
        if (reach <= 0.0f) continue;
        const float d = distanceXZ(u.pos, other.pos);
        if (d > radius || d > reach) continue;
        if (d < bestD) {
            bestD = d;
            outPos = other.pos;
        }
    }
    // Strzały z wieży/zamku liczą się tylko poza własnym terytorium osadnika (patrz ochrona cywilów).
    if (!isInTerritory(u.faction, u.pos)) {
        for (size_t i = 0; i < buildings.size(); ++i) {
            const Building& b = buildings[i];
            if (!b.alive || !b.constructed || b.faction == u.faction) continue;
            const BuildingDef& def = buildingDef(b.type);
            if (def.attackRange <= 0.0f) continue;
            const bool shoots = b.type == BuildingType::Castle || garrisonOf(static_cast<int>(i)) > 0;
            if (!shoots) continue;
            const float d = distanceXZ(u.pos, b.pos);
            if (d > radius || d > def.attackRange + 5.0f) continue;
            if (d < bestD) {
                bestD = d;
                outPos = b.pos;
            }
        }
    }
    return bestD < 1e8f;
}

// Osadnik porzuca pracę i zaczyna uciekać: najpierw pod najbliższą wieżę / zamek, a bez schronienia - w pole.
void World::startFlee(Unit& u, const Vec3& threatPos) {
    becomeIdleSettler(u);   // zwalnia pracę, zlecenie tragarza, rezerwacje (ładunek zostaje na fladze)
    u.state = UnitState::Flee;
    u.fleeCheck = 0.8f;
    u.timer = 2.0f;
    u.fleeTo = chooseFleeBuilding(u, threatPos, -1, false);
    u.path.clear();
    if (u.fleeTo >= 0) {
        setPath(u, buildings[u.fleeTo].door());
    } else {
        runFromThreat(u, threatPos);
    }
}

// Ucieczka: do schronienia, a gdy wróg nie odpuszcza - dalej (inne schronienie albo w pole).
void World::settlerFlee(Unit& u, int id, float dt) {
    (void)id;
    u.fleeCheck -= dt;
    Vec3 threatPos;
    const bool threatSeen = findSettlerThreat(u, kSettlerCalmRadius, threatPos);
    // Atak na samo schronienie (np. strzały z dystansu) też każe uciekać, nawet gdy strzelca nie widać.
    const bool shelterUnderFire = u.fleeTo >= 0 && buildings[u.fleeTo].alive &&
                                  gameTime - buildings[u.fleeTo].lastDamagedTime < 8.0f;
    const bool selfHit = gameTime - u.lastDamagedTime < 3.0f;   // trafiony, nawet jeśli strzelec już się schował
    if (!threatSeen && !shelterUnderFire && !selfHit) {
        // Wróg odszedł - po chwili wracamy do pracy (dokończ dojście do schronienia).
        u.timer -= dt;
        if (u.timer <= 0.0f) {
            becomeIdleSettler(u);
            return;
        }
        if (u.fleeTo >= 0 && buildings[u.fleeTo].alive && buildings[u.fleeTo].faction == u.faction &&
            !pathFinished(u)) {
            followPath(u, dt, 0.6f);
        }
        return;
    }
    if (!threatSeen) {
        // Kierunek ucieczki: ostatni znany atak frakcji, najbliższy wrogi żołnierz (nawet poza zasięgiem
        // jego strzału), atakowane schronienie albo własna pozycja.
        const FactionState& fs = factions[u.faction];
        if (gameTime - fs.lastAttackTime < 8.0f && distanceXZ(fs.lastAttackPos, u.pos) >= 1.0f) {
            threatPos = fs.lastAttackPos;
        } else {
            const int near = findEnemySoldierNear(u.faction, u.pos, kSettlerFleeSearchRadius);
            if (near >= 0) threatPos = units[near].pos;
            else if (shelterUnderFire) threatPos = buildings[u.fleeTo].pos;
            else threatPos = u.pos;
        }
        if (distanceXZ(threatPos, u.pos) < 1.0f) threatPos = u.pos;
    }
    u.timer = 2.0f;   // wróg w zasięgu - licznik spokoju od nowa

    const bool hasTarget = u.fleeTo >= 0 && buildings[u.fleeTo].alive && buildings[u.fleeTo].constructed &&
                           buildings[u.fleeTo].faction == u.faction;
    // Tłok pod wieżą potrafi odepchnąć osadnika od drzwi - bliskość ściany też oznacza "jestem przy schronieniu".
    const bool arrived = hasTarget && (distanceXZ(u.pos, buildings[u.fleeTo].door()) < kSettlerSafeRadius ||
                                       distanceToBuilding(u.pos, buildings[u.fleeTo]) < 6.0f);
    if (!hasTarget) {
        // Ucieczka w pole jest kontynuowana, dopóki trwa jej trasa; dopiero po jej końcu
        // szukamy schronienia (wcześniej brak fleeTo natychmiast zawracał pod zamek).
        if (u.fleeTo < 0 && !pathFinished(u)) {
            followPath(u, dt, 0.6f);
            return;
        }
        u.fleeTo = chooseFleeBuilding(u, threatPos, -1, false);
        if (u.fleeTo >= 0) setPath(u, buildings[u.fleeTo].door());
        else runFromThreat(u, threatPos);
        u.fleeCheck = 0.8f;
    } else if (arrived && u.fleeCheck <= 0.0f) {
        // Wróg jest w zasięgu wzroku także pod schronieniem: szukamy innej wieży albo zamku
        // dalej od wroga. Gdy takiego nie ma, uciekamy w pole gdzie się da.
        const int better = chooseFleeBuilding(u, threatPos, u.fleeTo.get(), true);
        if (better >= 0) {
            u.fleeTo = better;
            setPath(u, buildings[better].door());
        } else {
            u.fleeTo = -1;
            runFromThreat(u, threatPos);
        }
        u.fleeCheck = 0.8f;
    } else if (!arrived && u.fleeCheck <= 0.0f) {
        // W drodze do schronienia nie zawracaj do takiego, które jest bliżej wroga.
        const int better = chooseFleeBuilding(u, threatPos, u.fleeTo.get(), true);
        if (better >= 0 &&
            distanceXZ(u.pos, buildings[better].pos) + 30.0f < distanceXZ(u.pos, buildings[u.fleeTo].pos)) {
            u.fleeTo = better;
            setPath(u, buildings[better].door());
        }
        u.fleeCheck = 0.8f;
    }

    if (u.fleeTo < 0) {
        if (!pathFinished(u)) followPath(u, dt, 0.6f);
        else if (u.fleeCheck <= 0.0f) {
            runFromThreat(u, threatPos);
            u.fleeCheck = 0.8f;
        }
        return;
    }
    if (!pathFinished(u)) followPath(u, dt, 0.6f);
}

// Marsz na plac budowy (albo do budynku wymagającego naprawy).
void World::settlerGoBuild(Unit& u, float dt) {
    Building* b = assignedBuilding(u);
    // Rezygnacja: budynek zniknął, albo to naprawa, która nie jest już potrzebna / możliwa.
    if (b) normalizeBuildingRepairState(*b);
    if (!b || (b->constructed && (b->hp >= buildingDef(b->type).maxHp || b->repairBlocked))) {
        becomeIdleSettler(u);
        return;
    }

    // Czy dotarł? Budynek blokuje całe komórki nawigacji (do kNavCell poza obrysem), więc ścieżka
    // może się skończyć dalej niż 3.2 od ściany - koniec ścieżki w pobliżu budynku też się liczy.
    const float distance = distanceToBuilding(u.pos, *b);
    const bool pathDone = !u.path.empty() && u.pathIndex >= u.path.size();
    if (distance < 3.2f || (pathDone && distance < kNavCell * 2.0f + 1.5f)) {
        u.stuckTimer = 0.0f;
        b->accessFailures = 0;
        b->unreachable = false;
        u.state = UnitState::Building;
        u.path.clear();
        return;
    }

    if (pathFinished(u)) {
        // Ścieżka skończyła się daleko od budynku - po 4 s rezygnujemy i zgłaszamy brak dojścia.
        u.stuckTimer += dt;
        if (u.stuckTimer > 4.0f) {
            const int site = u.building;
            becomeIdleSettler(u);
            reportAccessFailure(site);
            return;
        }
        // Celem jest punkt przy ścianie budynku od strony osadnika.
        Vec3 dir = subtract(u.pos, b->pos);
        dir.y = 0.0f;
        dir = normalize(dir);
        if (dot(dir, dir) < 0.5f) dir = {0.0f, 0.0f, 1.0f};
        setPath(u, add(b->pos, multiply(dir, buildingDef(b->type).halfSize + 1.5f)));
    }
    followPath(u, dt, 0.3f);
}

// Praca na budowie: podnosi postęp budowy albo - dla ukończonego budynku - naprawia go.
void World::settlerBuild(Unit& u, float dt) {
    Building* b = assignedBuilding(u);
    if (!b || (b->constructed && b->hp >= buildingDef(b->type).maxHp)) {
        becomeIdleSettler(u);
        return;
    }
    if (b->constructed) {
        settlerRepair(u, *b, dt);
        return;
    }

    // Budowa: jeden osadnik buduje w czasie buildTime, dwóch - dwa razy szybciej.
    // Postęp nie może wyprzedzić dowiezionych materiałów (np. połowa materiałów = najwyżej 50%).
    const BuildingDef& def = buildingDef(b->type);
    const float materials = def.cost.total() > 0 ? static_cast<float>(b->delivered.total()) / def.cost.total() : 1.0f;
    if (b->progress >= materials) {
        faceTowards(u, b->pos, dt);   // czeka na tragarzy z materiałami
        return;
    }
    const float progressStep = std::min(dt / def.buildTime, materials - b->progress);
    b->progress = std::min(1.0f, b->progress + progressStep);
    b->hp = std::min(def.maxHp, b->hp + def.maxHp * 0.9f * progressStep);   // budynek "rośnie" razem z PŻ
    playWorkSound(u, "hammer", u.pos, 0.65f, 0.95f, 0.55f, dt);
    faceTowards(u, b->pos, dt);

    if (b->progress >= 1.0f) {
        completeBuilding(u.building);
        becomeIdleSettler(u);
    }
}

// Naprawa: 1 drewno przywraca 10% PŻ, tempo to połowa szybkości budowy.
void World::settlerRepair(Unit& u, Building& b, float dt) {
    const BuildingDef& def = buildingDef(b.type);
    normalizeBuildingRepairState(b);
    // Mógł nas uprzedzić inny naprawiacz/ukończenie budowy - nie płać drugi raz za pełny budynek.
    if (b.hp >= def.maxHp) {
        b.repairBlocked = false;
        becomeIdleSettler(u);
        return;
    }

    // Drewno jest pobierane "z góry" za kolejne 10% (repairCredit = PŻ już opłacone).
    if (b.repairCredit <= 0.0f) {
        if (!spendPlankForRepair(b.faction)) {
            b.repairBlocked = true;
            if (b.faction == kPlayer && gameTime - b.repairMsgTime > 30.0f) {
                b.repairMsgTime = gameTime;
                pushMessage(std::string("Naprawa wstrzymana (") + def.name + ") - brak desek", {1.0f, 0.75f, 0.4f, 1.0f});
            }
            becomeIdleSettler(u);
            return;
        }
        b.repairCredit += def.maxHp * 0.1f;
    }

    const float heal = std::min(b.repairCredit, def.maxHp / (def.buildTime * 2.0f) * dt);
    b.hp = std::min(def.maxHp, b.hp + heal);
    b.repairCredit -= heal;
    normalizeBuildingRepairState(b);   // zakończ także przy końcówce float, bez opłacania kolejnej deski
    playWorkSound(u, "hammer", u.pos, 0.75f, 1.05f, 0.5f, dt);
    faceTowards(u, b.pos, dt);

    if (b.hp >= def.maxHp) {
        if (b.faction == kPlayer) pushMessage(std::string("Naprawiono: ") + def.name, {0.6f, 1.0f, 0.6f, 1.0f});
        becomeIdleSettler(u);
    }
}

// Marsz do drzwi warsztatu, w którym osadnik będzie pracownikiem.
void World::settlerGoToWork(Unit& u, int id, float dt) {
    Building* b = workplaceOf(u, id);
    if (!b) {
        becomeIdleSettler(u);
        return;
    }
    const Vec3 door = b->door();
    if (distanceXZ(u.pos, door) < 2.5f) {
        u.stuckTimer = 0.0f;
        b->accessFailures = 0;
        b->unreachable = false;
        u.state = UnitState::WorkWait;
        u.timer = 1.0f;
        u.path.clear();
        return;
    }
    if (pathFinished(u)) {
        u.stuckTimer += dt;
        if (u.stuckTimer > 4.0f) {
            const int site = u.building;
            becomeIdleSettler(u);
            reportAccessFailure(site);
            return;
        }
        setPath(u, door);
    }
    followPath(u, dt, 0.3f);
}

// Marsz osadnika do koszar: po dotarciu zaczyna szkolenie (pobiera broń i racje żywnościowe).
void World::settlerGoToBarracks(Unit& u, int id, float dt) {
    Building* b = assignedBuilding(u);
    if (!b || b->type != BuildingType::Barracks || b->trainee != id) {
        becomeIdleSettler(u);
        return;
    }
    const Vec3 door = b->door();
    if (distanceXZ(u.pos, door) < 2.5f) {
        u.stuckTimer = 0.0f;
        b->accessFailures = 0;
        b->unreachable = false;
        u.state = UnitState::Training;
        u.path.clear();
        return;
    }
    if (pathFinished(u)) {
        u.stuckTimer += dt;
        if (u.stuckTimer > 4.0f) {
            const int site = u.building;
            becomeIdleSettler(u);
            reportAccessFailure(site);
            return;
        }
        setPath(u, door);
    }
    followPath(u, dt, 0.3f);
}

// Osadnik w koszarach: stoi przy budynku, a koszary odliczają czas szkolenia i zamieniają go w żołnierza.
void World::settlerTraining(Unit& u, int id, float dt) {
    Building* b = assignedBuilding(u);
    if (!b || b->type != BuildingType::Barracks || b->trainee != id) {
        becomeIdleSettler(u);
        return;
    }
    faceTowards(u, b->pos, dt);
    u.path.clear();
}

// Pracownik czeka przy warsztacie, a po odliczeniu wybiera kolejny cel pracy.
void World::settlerWorkWait(Unit& u, int id, float dt) {
    Building* b = workplaceOf(u, id);
    if (!b) {
        becomeIdleSettler(u);
        return;
    }
    u.timer -= dt;
    if (u.timer > 0.0f) return;

    // Towar w rękach: flaga była pełna - ponawiamy odłożenie (bez tego nie ma kolejnego kursu).
    if (u.carry != CarryType::None) {
        deliverCarriedResource(u, *b);
        return;
    }

    const BuildingDef& def = buildingDef(b->type);
    const ProductionDef& prod = productionDef(b->type);
    switch (prod.kind) {
    case WorkKind::Gather: {
        // Drwal / kamieniarz: najbliższe wolne drzewo / skała w zasięgu pracy.
        const NodeKind kind = prod.output == CarryType::Wood ? NodeKind::Tree : NodeKind::Rock;
        checkWorkResources(*b);   // aktualizuje ostrzeżenia "kończą się / brak surowca"
        const int node = findNearestNode(kind, b->pos, def.workRadius);
        if (node < 0) {
            u.timer = 6.0f;       // nic wolnego - spróbujemy później
            return;
        }
        nodes[node].reserved++;  // rezerwacja, żeby dwóch drwali nie szło do tego samego drzewa
        u.resourceNode = node;
        u.state = UnitState::GoGather;
        u.path.clear();
        return;
    }
    case WorkKind::Mine:
    case WorkKind::Process:
        // Górnik / przetwórnia: praca we wnętrzu budynku, o ile tragarze dowieźli towary wejściowe
        // (kopalnia - żywność, tartak - kłody, huta - ruda i węgiel...).
        if (!consumeInputs(*b)) {
            u.timer = 2.0f;   // czeka na dostawę
            return;
        }
        u.state = UnitState::Gathering;
        u.timer = prod.workTime;
        u.path.clear();
        return;
    case WorkKind::Forester:
    case WorkKind::Fisher:
    case WorkKind::Hunter: {
        // Leśniczy: miejsce na sadzonkę; rybak: brzeg wody; myśliwy: miejsce w okolicy.
        Vec3 spot;
        const bool found = prod.kind == WorkKind::Forester ? findPlantingSpot(*b, spot)
                         : prod.kind == WorkKind::Fisher   ? findFishingSpot(*b, spot)
                                                            : findHuntingSpot(*b, spot);
        if (!found) {
            u.timer = 8.0f;   // brak miejsca - spróbujemy później
            return;
        }
        u.workSpot = spot;
        u.state = UnitState::GoGather;
        u.resourceNode = -1;
        u.path.clear();
        setPath(u, spot);
        return;
    }
    case WorkKind::Farm:
        // Rolnik: losowe miejsce na polu (pole jest częścią modelu farmy, przed zagrodą).
        u.workSpot = add(b->pos, rotateY({randf(-9.0f, 9.0f), 0.0f, randf(-1.0f, 9.5f)}, b->rotY));
        u.state = UnitState::GoGather;
        u.resourceNode = -1;
        u.path.clear();
        setPath(u, u.workSpot);
        return;
    case WorkKind::None:
        u.timer = 5.0f;
        return;
    }
}

// Zużywa towary wejściowe na jeden cykl pracy (z dostaw przywiezionych przez tragarzy).
// false = czegoś brakuje (praca czeka).
bool World::consumeInputs(Building& b) {
    const ProductionDef& prod = productionDef(b.type);
    Resources need;
    for (CarryType in : prod.inputs) {
        if (in != CarryType::None) need[in] += inputPerCycle(in);
    }
    if (need.total() == 0) return true;
    if (!b.delivered.canAfford(need)) {
        b.inputStarved = true;
        return false;
    }
    b.delivered.subtract(need);
    b.inputStarved = false;
    return true;
}

// Marsz do drzewa / skały / miejsca na polu / miejsca pracy (sadzenie, łowienie, polowanie).
void World::settlerGoGather(Unit& u, int id, float dt) {
    Building* b = workplaceOf(u, id);
    if (!b) {
        becomeIdleSettler(u);
        return;
    }
    const ProductionDef& prod = productionDef(b->type);

    if (prod.kind == WorkKind::Forester || prod.kind == WorkKind::Fisher || prod.kind == WorkKind::Hunter) {
        // Marsz na miejsce pracy (zwykła nawigacja). Gdy nie da się dojść - wracamy po nowe miejsce.
        const float distance = distanceXZ(u.pos, u.workSpot);
        if (distance < 2.0f || (!u.path.empty() && u.pathIndex >= u.path.size() && distance < 6.0f)) {
            u.state = UnitState::Gathering;
            u.timer = prod.workTime;
            u.path.clear();
            return;
        }
        if (pathFinished(u)) {
            u.stuckTimer += dt;
            if (u.stuckTimer > 2.0f) {
                u.stuckTimer = 0.0f;
                u.state = UnitState::WorkWait;
                u.timer = 2.0f;
                return;
            }
            setPath(u, u.workSpot);
        }
        followPath(u, dt, 0.5f);
        return;
    }

    if (prod.kind == WorkKind::Farm) {
        // Pole leży wewnątrz obrysu farmy (komórki zablokowane), więc idziemy prosto, bez nawigacji.
        if (distanceXZ(u.pos, u.workSpot) < 0.8f) {
            u.state = UnitState::Gathering;
            u.timer = prod.workTime;
            return;
        }
        u.path = {u.workSpot};
        u.pathIndex = 0;
        followPath(u, dt, 0.5f);
        return;
    }

    // Surowiec zniknął (ścięty przez kogoś innego) - wracamy do wyboru celu.
    if (u.resourceNode < 0 || !nodes[u.resourceNode].alive || nodes[u.resourceNode].amount <= 0) {
        if (u.resourceNode >= 0) nodes[u.resourceNode].reserved = std::max(0, nodes[u.resourceNode].reserved - 1);
        u.resourceNode = -1;
        u.state = UnitState::WorkWait;
        u.timer = 0.5f;
        return;
    }

    const ResourceNode& n = nodes[u.resourceNode];
    const float distance = distanceXZ(u.pos, n.pos);
    const bool pathDone = !u.path.empty() && u.pathIndex >= u.path.size();
    // Skała blokuje siatkę nawigacji, więc ścieżka kończy się na najbliższej wolnej komórce,
    // która może leżeć dalej niż promień skały - koniec ścieżki w pobliżu też oznacza dotarcie.
    if (distance < n.radius + 3.0f || (pathDone && distance < n.radius + 3.0f + kNavCell * 2.0f)) {
        u.state = UnitState::Gathering;
        u.timer = prod.workTime;   // czas ścinania / kucia
        u.stuckTimer = 0.0f;
        u.path.clear();
        return;
    }

    if (pathDone) {
        // Koniec ścieżki daleko od surowca - surowiec nieosiągalny, po 2 s szukamy innego.
        u.stuckTimer += dt;
        if (u.stuckTimer > 2.0f) {
            markNodeUnreachable(u);
            u.stuckTimer = 0.0f;
            u.state = UnitState::WorkWait;
            u.timer = 3.0f;
            return;
        }
    }
    if (pathFinished(u)) {
        setPath(u, n.pos);
        if (u.path.empty()) {
            markNodeUnreachable(u);
            u.state = UnitState::WorkWait;
            u.timer = 3.0f;
            return;
        }
    }
    followPath(u, dt, n.radius + 2.0f);
}

// Praca: ścinanie / kucie / pole / sadzenie / łowienie / polowanie albo praca we wnętrzu (kopalnia,
// przetwórnia). Po skończeniu osadnik niesie towar wyjściowy do flagi warsztatu.
void World::settlerGather(Unit& u, int id, float dt) {
    Building* b = workplaceOf(u, id);
    if (!b) {
        becomeIdleSettler(u);
        return;
    }
    u.timer -= dt;
    const ProductionDef& prod = productionDef(b->type);
    auto finishWithOutput = [&]() {
        u.carry = prod.output;
        u.state = UnitState::ReturnHome;
        u.path.clear();
    };

    switch (prod.kind) {
    case WorkKind::Farm:
    case WorkKind::Hunter:
        if (u.timer <= 0.0f) finishWithOutput();
        return;
    case WorkKind::Fisher:
        faceTowards(u, u.workSpot, dt);
        if (u.timer <= 0.0f) finishWithOutput();
        return;
    case WorkKind::Mine:
    case WorkKind::Process:
        // Praca we wnętrzu (model ukryty w syncVisuals), słychać tylko narzędzia.
        playWorkSound(u, prod.kind == WorkKind::Mine ? "mine" : "hammer", b->pos, 1.0f, 1.4f, 0.45f, dt);
        if (u.timer <= 0.0f) finishWithOutput();   // wychodzi przed wejście i oddaje wyrób
        return;
    case WorkKind::Forester:
        faceTowards(u, u.workSpot, dt);
        if (u.timer <= 0.0f) {
            // Posadzona sadzonka to drzewo z growth ~0 - rośnie w updateNodes, drwal zetnie je po wyrośnięciu.
            const int tree = addNode(NodeKind::Tree, u.workSpot, static_cast<int>(randf(0.0f, 3.99f)), randf(0.85f, 1.2f));
            nodes[tree].growth = 0.02f;
            nodes[tree].entity->transform().scale = multiply(Vec3{1, 1, 1}, nodes[tree].baseScale * 0.15f);
            u.carry = CarryType::None;
            u.state = UnitState::ReturnHome;   // powrót do chaty (deliverCarriedResource liczy posadzone drzewa)
            u.path.clear();
        }
        return;
    case WorkKind::Gather:
    case WorkKind::None:
        break;
    }

    if (u.resourceNode < 0 || !nodes[u.resourceNode].alive) {
        u.state = UnitState::WorkWait;
        u.timer = 0.5f;
        u.resourceNode = -1;
        return;
    }

    ResourceNode& n = nodes[u.resourceNode];
    const bool tree = n.kind == NodeKind::Tree;
    faceTowards(u, n.pos, dt);
    n.shake = 0.4f;   // drzewo drży od uderzeń siekiery
    playWorkSound(u, tree ? "chop" : "mine", n.pos, tree ? 0.8f : 0.9f, tree ? 1.0f : 1.1f, 0.6f, dt);
    if (u.timer > 0.0f) return;

    // Gotowe: zabieramy jedną porcję surowca.
    n.amount--;
    n.reserved = std::max(0, n.reserved - 1);
    if (tree && n.amount <= 0) {
        n.fallTimer = 0.0f;   // ostatnia porcja - drzewo się przewraca (World::updateNodes)
        emitSound("hit_building", n.pos, 0.7f);
    }
    u.resourceNode = -1;
    finishWithOutput();
}

// Powrót z surowcem: do drzwi warsztatu (rolnik - do zagrody na tyłach pola).
void World::settlerReturnHome(Unit& u, int id, float dt) {
    Building* b = workplaceOf(u, id);
    if (!b) {
        becomeIdleSettler(u);
        return;
    }
    const bool farm = productionDef(b->type).kind == WorkKind::Farm;
    const Vec3 door = b->door();
    const Vec3 target = farm ? add(b->pos, rotateY({0.0f, 0.0f, -2.5f}, b->rotY)) : door;

    if (distanceXZ(u.pos, target) < 2.5f) {
        if (u.faction == kPlayer) emitSound("deliver", u.pos, 0.3f);
        deliverCarriedResource(u, *b);
        return;
    }

    if (farm) {
        // Zagroda jest wewnątrz obrysu farmy - idziemy prosto.
        u.path = {target};
        u.pathIndex = 0;
    } else if (pathFinished(u)) {
        setPath(u, door);
    }
    followPath(u, dt, 0.3f);
}

} // namespace settlers
