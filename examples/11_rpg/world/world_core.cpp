// Tworzenie świata (wioska i obóz dopasowane do terenu), krok symulacji, ruch postaci i kolizje.
#include "world/rpg_world.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rpg {

using namespace engine3d;

namespace {
constexpr float kTwoPi = 6.2831853f;

// Kierunek "do przodu" dla kąta yaw (0 = +Z, rośnie w stronę +X).
Vec3 forwardOf(float yaw) { return {std::sin(yaw), 0.0f, std::cos(yaw)}; }
} // namespace

// Liczba pseudolosowa 0..1 z generatora liniowego (x = a*x + c) - powtarzalna dla danego ziarna.
float World::random01() {
    rng_ = rng_ * 1664525u + 1013904223u;   // generator liniowy - wystarczy do wędrówki goblinów
    return static_cast<float>(rng_ >> 8) / static_cast<float>(1u << 24);
}

// Komunikat na ekranie (najwyżej 5 ostatnich).
void World::pushMessage(const std::string& text) {
    messages.push_back({text, time});
    while (messages.size() > 5) messages.pop_front();
}

// =====================================================================================
// Teren: gdzie da się stanąć i przejść
// =====================================================================================

// Ląd nad wodą, w granicach mapy, niezbyt stromy (różnica wysokości na 4 jednostkach).
bool World::standable(float x, float z) const {
    if (x < terrain_.minXZ + 40.0f || x > terrain_.maxXZ - 40.0f || z < terrain_.minXZ + 40.0f || z > terrain_.maxXZ - 40.0f) {
        return false;
    }
    const float h = heightAt(x, z);
    if (h < terrain_.waterLevel + kShoreMargin) return false;
    constexpr float e = 4.0f;
    const float dx = std::max(std::abs(heightAt(x + e, z) - h), std::abs(heightAt(x - e, z) - h));
    const float dz = std::max(std::abs(heightAt(x, z + e) - h), std::abs(heightAt(x, z - e) - h));
    return std::max(dx, dz) / e <= kMaxWalkSlope;
}

// Czy da się przejść w linii prostej (próbki co 6 jednostek) - do wyboru miejsca obozu i do testów.
bool World::walkable(const Vec3& from, const Vec3& to) const {
    const float len = distanceXZ(from, to);
    const int steps = std::max(1, static_cast<int>(len / 6.0f));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        if (!standable(from.x + (to.x - from.x) * t, from.z + (to.z - from.z) * t)) return false;
    }
    return true;
}

// Płaski teren w promieniu: środek i dwa pierścienie próbek da się postawić, a wysokości różnią się mało.
bool World::flatArea(const Vec3& c, float radius) const {
    if (!standable(c.x, c.z)) return false;
    float lo = heightAt(c.x, c.z), hi = lo;
    for (float r : {radius * 0.5f, radius}) {
        for (int k = 0; k < 12; ++k) {
            const float a = static_cast<float>(k) * kTwoPi / 12.0f;
            const float x = c.x + std::cos(a) * r, z = c.z + std::sin(a) * r;
            if (!standable(x, z)) return false;
            const float h = heightAt(x, z);
            lo = std::min(lo, h);
            hi = std::max(hi, h);
        }
    }
    return hi - lo < radius * 0.35f;
}

void World::snapToGround(Actor& a) const { a.pos.y = heightAt(a.pos.x, a.pos.z); }

// =====================================================================================
// Tworzenie świata
// =====================================================================================

bool World::create(const TerrainQuery& terrain) {
    // Czysty stan (nowa gra) - z wyjątkiem szablonów ragdolli, które pochodzą z modeli aplikacji.
    auto heroTemplate = std::move(heroRagdoll);
    auto goblinTemplate = std::move(goblinRagdoll);
    *this = World{};
    heroRagdoll = std::move(heroTemplate);
    goblinRagdoll = std::move(goblinTemplate);
    terrain_ = terrain;
    const bool ok = placeVillageAndCamp();
    placeProps();
    spawnEnemies();
    hero.hp = hero.maxHp = kHeroMaxHp;
    hero.pos = heroSpawn;
    hero.yaw = std::atan2(camp.x - village.x, camp.z - village.z);
    snapToGround(hero);
    elder.hp = elder.maxHp = 1.0f;
    snapToGround(elder);
    buildNavGrid();
    createPhysics();
    setStage(QuestStage::TalkToElder);
    pushMessage("Wioska prosi o pomoc - porozmawiaj ze starszym (E)");
    return ok;
}

// Wioska: płaski teren najbliżej środka mapy. Obóz: płaskie miejsce 420-620 jednostek dalej, do którego
// da się dojść w linii prostej (bez wody i urwisk). Wszystko z siatki próbek, bez losowania.
bool World::placeVillageAndCamp() {
    const float span = terrain_.maxXZ - terrain_.minXZ;
    const float step = std::max(60.0f, span / 110.0f);
    float best = 1e30f;
    bool found = false;
    for (float x = terrain_.minXZ + span * 0.1f; x < terrain_.maxXZ - span * 0.1f; x += step) {
        for (float z = terrain_.minXZ + span * 0.1f; z < terrain_.maxXZ - span * 0.1f; z += step) {
            const Vec3 p{x, 0.0f, z};
            const float d = x * x + z * z;
            if (d >= best || !flatArea(p, 75.0f)) continue;
            // Wioska potrzebuje też miejsca na obóz w zasięgu.
            bool campFits = false;
            for (float r = kCampMinDistance; r <= kCampMaxDistance && !campFits; r += 50.0f) {
                for (int k = 0; k < 24 && !campFits; ++k) {
                    const float a = static_cast<float>(k) * kTwoPi / 24.0f;
                    const Vec3 c{x + std::sin(a) * r, 0.0f, z + std::cos(a) * r};
                    if (flatArea(c, 60.0f) && walkable(p, c)) {
                        camp = c;
                        campFits = true;
                    }
                }
            }
            if (!campFits) continue;
            best = d;
            village = p;
            found = true;
        }
    }
    if (!found) {
        // Teren bez dobrego miejsca (np. w testach płaski) - stały układ.
        village = {0.0f, 0.0f, 0.0f};
        camp = {0.0f, 0.0f, 500.0f};
        return false;
    }
    // Obóz dla wybranej wioski (pętla wyżej mogła zostawić obóz innego kandydata).
    for (float r = kCampMinDistance; r <= kCampMaxDistance; r += 50.0f) {
        for (int k = 0; k < 24; ++k) {
            const float a = static_cast<float>(k) * kTwoPi / 24.0f;
            const Vec3 c{village.x + std::sin(a) * r, 0.0f, village.z + std::cos(a) * r};
            if (flatArea(c, 60.0f) && walkable(village, c)) {
                camp = c;
                return true;
            }
        }
    }
    return true;
}

// Domy wokół placu wioski, studnia i starszy; w obozie ognisko, namioty, totem i skrzynia za obozem.
void World::placeProps() {
    village.y = heightAt(village.x, village.z);
    camp.y = heightAt(camp.x, camp.z);
    const Vec3 toCamp = normalize(Vec3{camp.x - village.x, 0.0f, camp.z - village.z});
    const float campYaw = std::atan2(toCamp.x, toCamp.z);
    auto at = [&](const Vec3& c, float yaw, float dist) {
        const Vec3 p{c.x + std::sin(yaw) * dist, 0.0f, c.z + std::cos(yaw) * dist};
        return Vec3{p.x, heightAt(p.x, p.z), p.z};
    };

    // Skład prochu wcześniej niż domy - wioska zostawia przesmyk także w jego stronę.
    placeDepot();
    const float depotYaw = std::atan2(depot.x - village.x, depot.z - village.z);

    // Wioska: 5 domów na okręgu (drzwiami do placu), wolne przesmyki w stronę obozu i składu prochu.
    for (int i = 0; i < 5; ++i) {
        float a = campYaw + 0.9f + static_cast<float>(i) * 1.12f;
        const float off = std::remainder(a - depotYaw, kTwoPi);   // kąt od kierunku składu (-pi..pi)
        if (std::abs(off) < 0.5f) a = depotYaw + (off < 0.0f ? -0.5f : 0.5f);
        const Vec3 p = at(village, a, 46.0f);
        props.push_back({PropKind::House, p, a + 3.14159f, 11.0f, false});
    }
    // Studnia, starszy i beczki stoją po tej stronie placu, przez którą nie biegnie żadna droga (do obozu ani
    // do składu): kierunek najdalszy od obu. Wcześniej studnia i starszy stali w poprzek drogi do składu,
    // każde odpychało bohatera w inną stronę i postać klinowała się między nimi.
    plazaYaw_ = campYaw;
    float bestGap = -1.0f;
    for (int k = 0; k < 32; ++k) {
        const float a = static_cast<float>(k) * kTwoPi / 32.0f;
        const float gap = std::min(std::abs(std::remainder(a - campYaw, kTwoPi)), std::abs(std::remainder(a - depotYaw, kTwoPi)));
        if (gap > bestGap) {
            bestGap = gap;
            plazaYaw_ = a;
        }
    }
    props.push_back({PropKind::Well, at(village, plazaYaw_ + 0.45f, 16.0f), 0.0f, 3.5f, false});
    elder.pos = at(village, plazaYaw_ - 0.75f, 13.0f);
    elder.yaw = std::atan2(village.x - elder.pos.x, village.z - elder.pos.z);
    heroSpawn = at(village, campYaw, 14.0f);

    // Obóz: ognisko w środku, 4 namioty dookoła, totem przy wejściu, skrzynia herszta z tyłu.
    props.push_back({PropKind::Campfire, camp, 0.0f, 3.0f, false});
    for (int i = 0; i < 4; ++i) {
        const float a = campYaw + 0.8f + static_cast<float>(i) * 1.55f;
        props.push_back({PropKind::Tent, at(camp, a, 30.0f), a, 7.0f, false});
    }
    props.push_back({PropKind::Totem, at(camp, campYaw + 3.14159f, 34.0f), campYaw, 2.0f, false});
    chest = static_cast<int>(props.size());
    props.push_back({PropKind::Chest, at(camp, campYaw, 26.0f), campYaw + 3.14159f, 3.0f, false});
    placeTrees();
}

// Skład prochu (misja 2): płaskie miejsce w innym kierunku niż obóz, do którego da się dojść z wioski.
// Dwa namioty z boku - środek zostaje wolny na beczki (world_physics.cpp).
void World::placeDepot() {
    const float campYaw = std::atan2(camp.x - village.x, camp.z - village.z);
    bool found = false;
    for (float r = kDepotMinDistance; r <= kDepotMaxDistance && !found; r += 40.0f) {
        for (int k = 0; k < 32 && !found; ++k) {
            // Zaczynamy od kierunku przeciwnego do obozu i oddalamy się od niego na zmianę w obie strony.
            const float offset = static_cast<float>((k + 1) / 2) * (k % 2 ? 1.0f : -1.0f) * kTwoPi / 32.0f;
            const float a = campYaw + 3.14159f + offset;
            const Vec3 c{village.x + std::sin(a) * r, 0.0f, village.z + std::cos(a) * r};
            if (distanceXZ(c, camp) > 300.0f && flatArea(c, 45.0f) && walkable(village, c)) {
                depot = c;
                found = true;
            }
        }
    }
    if (!found) depot = {village.x - (camp.x - village.x) * 0.8f, 0.0f, village.z - (camp.z - village.z) * 0.8f};
    depot.y = heightAt(depot.x, depot.z);
    const float toVillage = std::atan2(village.x - depot.x, village.z - depot.z);
    for (float side : {-1.0f, 1.0f}) {
        const float a = toVillage + 3.14159f + side * 1.1f;
        const Vec3 p{depot.x + std::sin(a) * 24.0f, 0.0f, depot.z + std::cos(a) * 24.0f};
        props.push_back({PropKind::Tent, {p.x, heightAt(p.x, p.z), p.z}, a, 7.0f, false});
    }
}

// Las wokół drogi z wioski do obozu: drzewa liściaste, świerki i głazy w pasie +-160 jednostek od drogi,
// ale nie na placu wioski, w obozie ani na samej drodze (wolna ścieżka szeroka na 28 jednostek).
void World::placeTrees() {
    const Vec3 along{camp.x - village.x, 0.0f, camp.z - village.z};
    const float len = std::sqrt(along.x * along.x + along.z * along.z);
    const Vec3 dir = along * (1.0f / std::max(1.0f, len));
    const Vec3 side{dir.z, 0.0f, -dir.x};
    int placed = 0;
    for (int attempt = 0; attempt < 900 && placed < 170; ++attempt) {
        const float t = -0.25f + random01() * 1.5f;       // także trochę przed wioską i za obozem
        const float s = (random01() * 2.0f - 1.0f) * 170.0f;
        const Vec3 p{village.x + dir.x * len * t + side.x * s, 0.0f, village.z + dir.z * len * t + side.z * s};
        if (std::abs(s) < 14.0f && t > 0.0f && t < 1.0f) continue;                // droga
        if (distanceXZ(p, village) < 70.0f || distanceXZ(p, camp) < 55.0f || distanceXZ(p, depot) < 50.0f) continue;
        if (!standable(p.x, p.z)) continue;
        bool crowded = false;
        for (const auto& q : props) crowded |= distanceXZ(q.pos, p) < q.radius + 6.0f;
        if (crowded) continue;
        const float roll = random01();
        const PropKind kind = roll < 0.45f ? PropKind::Tree : (roll < 0.85f ? PropKind::PineTree : PropKind::Rock);
        props.push_back({kind, {p.x, heightAt(p.x, p.z), p.z}, random01() * 6.2831853f, kind == PropKind::Rock ? 3.5f : 1.6f, false});
        ++placed;
    }
}

// 5 goblinów przy ognisku, herszt przy skrzyni, 2 na patrolu na drodze z wioski do obozu.
void World::spawnEnemies() {
    auto add = [&](const EnemyDef& def, const Vec3& p, bool inCamp) {
        Enemy e;
        e.def = &def;
        e.hp = e.maxHp = def.maxHp;
        e.pos = p;
        e.home = p;
        e.wanderTarget = p;
        e.inCamp = inCamp;
        e.thinkTimer = random01() * 3.0f;
        e.yaw = random01() * kTwoPi;
        snapToGround(e);
        enemies.push_back(e);
        return static_cast<int>(enemies.size()) - 1;
    };
    for (int i = 0; i < kCampGoblins; ++i) {
        const float a = static_cast<float>(i) * kTwoPi / static_cast<float>(kCampGoblins) + 0.3f;
        add(kGoblin, {camp.x + std::sin(a) * 16.0f, 0.0f, camp.z + std::cos(a) * 16.0f}, true);
    }
    const Vec3 chestPos = props[chest].pos;
    add(kChief, {chestPos.x + (camp.x - chestPos.x) * 0.3f, 0.0f, chestPos.z + (camp.z - chestPos.z) * 0.3f}, true);
    // Straż składu prochu: stoją wokół beczek (wybuch rozrzuci ich ciała).
    for (int i = 0; i < kDepotGoblins; ++i) {
        const float a = static_cast<float>(i) * kTwoPi / static_cast<float>(kDepotGoblins) + 0.6f;
        // Posterunki poza kręgiem beczek (5,5 j. od środka) - strażnik spacerujący po okolicy ich nie trąca.
        const int id = add(kGoblin, {depot.x + std::sin(a) * 17.0f, 0.0f, depot.z + std::cos(a) * 17.0f}, false);
        enemies[id].inDepot = true;
    }
    for (int i = 0; i < kPatrolGoblins; ++i) {
        const float t0 = 0.40f + 0.12f * static_cast<float>(i);
        const Vec3 a{village.x + (camp.x - village.x) * t0, 0.0f, village.z + (camp.z - village.z) * t0};
        const Vec3 b{village.x + (camp.x - village.x) * (t0 + 0.2f), 0.0f, village.z + (camp.z - village.z) * (t0 + 0.2f)};
        const int id = add(kGoblin, a, false);
        enemies[id].mind = EnemyMind::Patrol;
        enemies[id].patrolTo = b;
        enemies[id].patrols = true;
    }
}

// =====================================================================================
// Krok symulacji
// =====================================================================================

float World::hourOfDay() const { return std::fmod(clockHours, 24.0f); }

// Zegar gry jako "Dzień N, gg:mm".
std::string World::clockText() const {
    const int minutes = static_cast<int>(hourOfDay() * 60.0f);
    char buf[48];
    std::snprintf(buf, sizeof(buf), "Dzień %d, %02d:%02d", dayNumber(), minutes / 60, minutes % 60);
    return buf;
}

// Krok symulacji: zegar, bohater, gobliny, rozsuwanie postaci, fizyka, zadanie, wygaszanie starych komunikatów.
void World::update(float dt, const HeroCommand& cmd) {
    time += dt;
    clockHours += dt * 24.0f / kDayLengthSeconds * clockSpeed;
    updateHero(dt, cmd);
    updateEnemies(dt);
    separateActors();
    updatePhysics(dt);
    updateQuest();
    while (!messages.empty() && time - messages.front().time > 8.0f) messages.pop_front();
    if (events.size() > 256) events.erase(events.begin(), events.begin() + 128);   // nikt nie odbiera (testy)
}

// Bohater: śmierć i powrót do wioski, rozmowa, mikstura, atak albo ruch, regeneracja.
void World::updateHero(float dt, const HeroCommand& cmd) {
    Hero& h = hero;
    if (h.state == ActorState::Dead) {
        h.respawnTimer -= dt;
        h.speed = 0.0f;
        if (h.respawnTimer <= 0.0f) {
            h.state = ActorState::Idle;
            h.hp = h.maxHp;
            h.pos = heroSpawn;
            snapToGround(h);
            standUpActor(h);
            pushMessage("Budzisz się w wiosce. Spróbuj jeszcze raz!");
        }
        return;
    }
    if (dialogue.active()) {
        if (cmd.interact) interact();
        moveActor(h, 0.0f, dt, kHeroAcceleration);
        h.state = ActorState::Idle;
        return;
    }
    if (cmd.drinkPotion) {
        if (h.potions > 0 && h.hp < h.maxHp) {
            --h.potions;
            h.hp = std::min(h.maxHp, h.hp + kPotionHeal);
            events.push_back({EventKind::Potion, h.pos, kPotionHeal});
        } else if (h.potions == 0) {
            pushMessage("Nie masz już mikstur");
        }
    }

    if (h.state == ActorState::Attack) {
        updateAttack(h, true, dt);
        moveActor(h, 0.0f, dt, kHeroAcceleration * 1.5f);   // w trakcie ciosu bohater wyhamowuje
    } else if (cmd.lightAttack || cmd.heavyAttack) {
        softAim(h);
        startAttack(h, cmd.heavyAttack ? kHeroHeavy : kHeroLight);
    } else if (cmd.interact) {
        interact();
    } else {
        Vec3 dir{cmd.moveDir.x, 0.0f, cmd.moveDir.z};
        const float len = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        float target = 0.0f;
        h.sprinting = false;
        if (len > 0.1f) {
            dir = dir * (1.0f / len);
            target = cmd.sprint ? kHeroSprintSpeed : (cmd.run ? kHeroJogSpeed : kHeroWalkSpeed);
            target *= std::min(1.0f, len);
            h.sprinting = cmd.sprint;
            faceTowards(h, dir, dt, kHeroTurnRate);
        }
        moveActor(h, target, dt, kHeroAcceleration);
        h.state = h.speed > 0.5f ? ActorState::Move : ActorState::Idle;
    }

    if (time - h.lastDamageTime > kHeroRegenDelay) h.hp = std::min(h.maxHp, h.hp + kHeroRegenPerSecond * dt);
}

// Obrót w stronę kierunku: kąt zbliża się wykładniczo (rate na sekundę), zawsze krótszą drogą.
void World::faceTowards(Actor& a, const Vec3& dir, float dt, float rate) {
    if (dir.x * dir.x + dir.z * dir.z < 1e-6f) return;
    const float want = std::atan2(dir.x, dir.z);
    a.yaw = angleLerp(a.yaw, want, std::min(1.0f, rate * dt));
}

// Ruch do przodu (wzdłuż yaw) z rozpędzaniem do targetSpeed. Postać idzie tam, gdzie patrzy - animacja
// biegu zawsze pasuje do kierunku ruchu.
// Przeszkody (domy, namioty, drzewa, głazy) rozwiązuje kontroler postaci z silnika fizyki (moveCharacter):
// kapsuła ślizga się wzdłuż ich prawdziwych kształtów zamiast zatrzymywać się albo odbijać od okręgów.
// Tryb "tylko ściany": wysokość postaci to zawsze wysokość terenu (snapToGround), fizyka pilnuje tylko XZ.
// Woda, urwiska i brzeg mapy to reguła gry (standable) - gdy ruch tam prowadzi, próbujemy ślizgu wzdłuż osi.
void World::moveActor(Actor& a, float targetSpeed, float dt, float accel) {
    if (a.speed < targetSpeed) a.speed = std::min(targetSpeed, a.speed + accel * dt);
    else a.speed = std::max(targetSpeed, a.speed - accel * dt);
    static const engine3d::physics::CharacterSettings controller = [] {
        engine3d::physics::CharacterSettings s;
        s.radius = kActorCapsuleRadius;
        s.halfHeight = kActorCapsuleHalf;
        s.skinWidth = 0.05f;
        s.collidesWith = layer::kStatic;   // skrzynie i beczki postać pcha (world_physics.cpp), nie omija
        s.includeTerrain = false;
        s.wallsOnly = true;
        return s;
    }();
    const float lift = kActorCapsuleRadius + kActorCapsuleHalf;   // stopy -> środek kapsuły
    auto tryMove = [&](const Vec3& d) {
        const auto m = engine3d::physics::moveCharacter(physics, controller, {a.pos.x, a.pos.y + lift, a.pos.z}, d);
        if (!standable(m.position.x, m.position.z)) return false;
        a.pos.x = m.position.x;
        a.pos.z = m.position.z;
        return true;
    };
    if (a.speed <= 0.01f) {
        a.speed = 0.0f;
        tryMove({});   // stoi - ale mogła tu trafić odrzutem: kontroler wypycha ją z przeszkody
        snapToGround(a);
        return;
    }
    const Vec3 f = forwardOf(a.yaw);
    const float step = a.speed * dt;
    const Vec3 d{f.x * step, 0.0f, f.z * step};
    if (!tryMove(d) && !tryMove({d.x, 0.0f, 0.0f}) && !tryMove({0.0f, 0.0f, d.z})) a.speed = 0.0f;
    snapToGround(a);
}

// Postacie nie wchodzą w siebie: para bliżej niż 2 promienie rozsuwa się po połowie (martwe nie blokują).
void World::separateActors() {
    std::vector<Actor*> all;
    all.reserve(enemies.size() + 2);
    if (hero.state != ActorState::Dead) all.push_back(&hero);
    all.push_back(&elder);
    for (auto& e : enemies) {
        if (e.alive && e.state != ActorState::Dead) all.push_back(&e);
    }
    for (size_t i = 0; i < all.size(); ++i) {
        for (size_t j = i + 1; j < all.size(); ++j) {
            Actor& a = *all[i];
            Actor& b = *all[j];
            const float dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z;
            const float d2 = dx * dx + dz * dz;
            const float minD = 2.0f * kRadius;
            if (d2 >= minD * minD || d2 < 1e-6f) continue;
            const float d = std::sqrt(d2);
            const float push = (minD - d) * 0.5f;
            const float nx = dx / d, nz = dz / d;
            // Starszy wioski stoi w miejscu - rozsuwa się tylko ten drugi.
            const float wa = &a == &elder ? 0.0f : (&b == &elder ? 2.0f : 1.0f);
            const float wb = &b == &elder ? 0.0f : (&a == &elder ? 2.0f : 1.0f);
            a.pos.x -= nx * push * wa;
            a.pos.z -= nz * push * wa;
            b.pos.x += nx * push * wb;
            b.pos.z += nz * push * wb;
        }
    }
}

} // namespace rpg
