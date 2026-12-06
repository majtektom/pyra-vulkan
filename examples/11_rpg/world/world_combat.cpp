// Walka: ataki z momentem trafienia, obrażenia i odrzut, śmierć; AI goblinów (straż, patrol, pościg, powrót).
#include "world/rpg_world.h"

#include <algorithm>
#include <cmath>

namespace rpg {

using namespace engine3d;

namespace {
constexpr float kDegToRad = 0.01745329f;
Vec3 forwardOf(float yaw) { return {std::sin(yaw), 0.0f, std::cos(yaw)}; }
} // namespace

// Czy cel jest w zasięgu ciosu: bliżej niż zasięg i w stożku przed atakującym (kąt z iloczynu skalarnego z kierunkiem patrzenia).
bool inStrikeCone(const Actor& attacker, const AttackDef& atk, const Vec3& target) {
    const float dx = target.x - attacker.pos.x, dz = target.z - attacker.pos.z;
    const float d = std::sqrt(dx * dx + dz * dz);
    if (d > atk.range + kRadius) return false;
    if (d < kRadius) return true;   // tuż obok - trafia niezależnie od kąta
    const Vec3 f = forwardOf(attacker.yaw);
    const float cosAngle = (f.x * dx + f.z * dz) / d;
    return cosAngle >= std::cos(atk.arcDegrees * kDegToRad);
}

// =====================================================================================
// Ataki
// =====================================================================================

void World::startAttack(Actor& a, const AttackDef& atk) {
    a.state = ActorState::Attack;
    a.attack = &atk;
    a.attackTime = 0.0f;
    a.attackHit = false;
    ++a.attackSerial;
    events.push_back({EventKind::Swing, a.pos, 0.0f});
}

// Cios pada w chwili impact x duration (wtedy animacja trafia ręką / mieczem), potem atak dobiega końca.
void World::updateAttack(Actor& a, bool isHero, float dt) {
    if (!a.attack) {
        a.state = ActorState::Idle;
        return;
    }
    const AttackDef& atk = *a.attack;
    a.attackTime += dt;
    if (!a.attackHit && a.attackTime >= atk.impact * atk.duration) {
        a.attackHit = true;
        if (isHero) {
            for (size_t i = 0; i < enemies.size(); ++i) {
                const Enemy& e = enemies[i];
                if (e.alive && e.state != ActorState::Dead && inStrikeCone(a, atk, e.pos)) {
                    damageEnemy(static_cast<int>(i), atk.damage, a.pos, atk.knockback);
                }
            }
            strikeObjects(a, atk);   // skrzynie, beczki i leżące ciała odlatują od ciosu
        } else if (hero.state != ActorState::Dead && inStrikeCone(a, atk, hero.pos)) {
            damageHero(atk.damage, a.pos, atk.knockback);
        }
    }
    if (a.attackTime >= atk.duration) {
        a.state = ActorState::Idle;
        a.attack = nullptr;
    }
}

// Przed ciosem bohater obraca się do najbliższego wroga przed sobą - walka bez celowania co do stopnia.
// Wyjątek: beczka z prochem w zasięgu ciosu przed bohaterem - gracz celuje w nią (kopnięcie beczki).
void World::softAim(Actor& a) {
    for (size_t i = 0; i < loose.size(); ++i) {
        const auto* b = looseBody(i);
        if (b && loose[i].kind == LooseKind::PowderBarrel && inStrikeCone(a, kHeroHeavy, b->position)) return;
    }
    const int target = nearestEnemy(a.pos, kSoftAimRange);
    if (target < 0) return;
    const Vec3& p = enemies[target].pos;
    a.yaw = std::atan2(p.x - a.pos.x, p.z - a.pos.z);
}

// Najbliższy żywy goblin w zasięgu (-1 - brak).
int World::nearestEnemy(const Vec3& p, float range) const {
    int best = -1;
    float bestD = range;
    for (size_t i = 0; i < enemies.size(); ++i) {
        const Enemy& e = enemies[i];
        if (!e.alive || e.state == ActorState::Dead) continue;
        const float d = distanceXZ(p, e.pos);
        if (d <= bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// Odrzut: trafiony odsuwa się od atakującego, o ile tam da się stanąć.
static void knockBack(Actor& a, const Vec3& from, float amount, const std::function<bool(float, float)>& standable) {
    Vec3 d{a.pos.x - from.x, 0.0f, a.pos.z - from.z};
    const float len = std::sqrt(d.x * d.x + d.z * d.z);
    if (len < 0.01f || amount <= 0.0f) return;
    const float nx = a.pos.x + d.x / len * amount, nz = a.pos.z + d.z / len * amount;
    if (standable(nx, nz)) {
        a.pos.x = nx;
        a.pos.z = nz;
    }
}

// Obrażenia goblina: zdarzenie trafienia (dźwięk, efekt), odrzut; śmierć - ragdoll z pchnięciem.
void World::damageEnemy(int index, float amount, const Vec3& from, float knockback, float deathPush) {
    Enemy& e = enemies[index];
    e.hp -= amount;
    e.lastDamageTime = time;
    events.push_back({EventKind::Hit, e.pos, amount});
    knockBack(e, from, knockback, [this](float x, float z) { return standable(x, z); });
    e.pos.y = heightAt(e.pos.x, e.pos.z);
    if (e.mind != EnemyMind::Chase) e.mind = EnemyMind::Chase;   // trafiony goblin zawsze kontratakuje
    if (e.hp > 0.0f) return;
    e.hp = 0.0f;
    e.state = ActorState::Dead;
    e.attack = nullptr;
    e.speed = 0.0f;
    e.deathTime = time;
    events.push_back({EventKind::EnemyDied, e.pos, 0.0f});
    toppleActor(e, from, deathPush >= 0.0f ? deathPush : kDeathPushSpeed + knockback);
    // Co kPotionDropEvery-ty pokonany goblin (i zawsze herszt) zostawia miksturę.
    if (e.def == &kChief || ++potionDrops_ % kPotionDropEvery == 0) dropPotion(e.pos);
    if (e.def == &kChief) pushMessage("Herszt goblinów pada! Skrzynia jest wolna.");
}

// Obrażenia bohatera (zero w trybie nieśmiertelności testu), odrzut, śmierć - ragdoll i odrodzenie później.
void World::damageHero(float amount, const Vec3& from, float knockback, float deathPush) {
    if (heroInvulnerable) amount = 0.0f;
    hero.hp -= amount;
    hero.lastDamageTime = time;
    events.push_back({EventKind::HeroHurt, hero.pos, amount});
    knockBack(hero, from, knockback, [this](float x, float z) { return standable(x, z); });
    hero.pos.y = heightAt(hero.pos.x, hero.pos.z);
    if (hero.hp > 0.0f) return;
    hero.hp = 0.0f;
    hero.state = ActorState::Dead;
    hero.attack = nullptr;
    hero.deathTime = time;
    hero.respawnTimer = kRespawnDelay;
    toppleActor(hero, from, deathPush >= 0.0f ? deathPush : kDeathPushSpeed + knockback);
    ++hero.deaths;
    dialogue = {};
    events.push_back({EventKind::HeroDied, hero.pos, 0.0f});
    pushMessage("Poległeś...");
    for (auto& e : enemies) {
        if (e.mind == EnemyMind::Chase) e.mind = EnemyMind::Return;   // gobliny wracają na swoje miejsca
    }
}

// =====================================================================================
// AI goblinów
// =====================================================================================

void World::updateEnemies(float dt) {
    for (size_t i = 0; i < enemies.size(); ++i) {
        if (enemies[i].alive) updateEnemy(enemies[i], static_cast<int>(i), dt);
    }
}

// Automat stanów goblina:
//   Guard / Patrol --(bohater bliżej niż aggroRange)--> Chase --(bohater uciekł za leashRange od domu)--> Return
//   Return --(w domu)--> Guard / Patrol.
// W pościgu: z dala biegnie, w zasięgu ciosu staje, obraca się i atakuje co attackCooldown.
void World::updateEnemy(Enemy& e, int index, float dt) {
    (void)index;
    const EnemyDef& def = *e.def;
    if (e.state == ActorState::Dead) {
        if (time - e.deathTime > kCorpseSeconds) e.alive = false;
        return;
    }
    e.cooldown -= dt;
    const bool heroUp = hero.state != ActorState::Dead;
    const float toHero = distanceXZ(e.pos, hero.pos);
    const Vec3 heroDir{hero.pos.x - e.pos.x, 0.0f, hero.pos.z - e.pos.z};

    if (e.state == ActorState::Attack) {
        faceTowards(e, heroDir, dt, 4.0f);
        updateAttack(e, false, dt);
        moveActor(e, 0.0f, dt, 40.0f);
        return;
    }

    // Zmiany "zamiaru".
    const bool sees = heroUp && toHero < def.aggroRange;
    if ((e.mind == EnemyMind::Guard || e.mind == EnemyMind::Patrol) && sees) {
        e.mind = EnemyMind::Chase;
        // Alarm: gobliny w pobliżu też ruszają (obóz broni się razem).
        for (auto& other : enemies) {
            if (&other != &e && other.alive && other.state != ActorState::Dead && other.mind != EnemyMind::Chase &&
                distanceXZ(other.pos, e.pos) < 50.0f) {
                other.mind = EnemyMind::Chase;
            }
        }
    } else if (e.mind == EnemyMind::Chase && (!heroUp || distanceXZ(e.pos, e.home) > def.leashRange)) {
        e.mind = EnemyMind::Return;
    } else if (e.mind == EnemyMind::Return && distanceXZ(e.pos, e.home) < 6.0f) {
        e.mind = e.patrols ? EnemyMind::Patrol : EnemyMind::Guard;
    }

    float targetSpeed = 0.0f;
    Vec3 goal = e.pos;
    switch (e.mind) {
    case EnemyMind::Chase: {
        const float reach = def.attack->range * 0.8f + kRadius;
        if (toHero <= reach) {
            faceTowards(e, heroDir, dt, 6.0f);
            const Vec3 f = forwardOf(e.yaw);
            const float facing = (f.x * heroDir.x + f.z * heroDir.z) / std::max(0.01f, toHero);
            moveActor(e, 0.0f, dt, 40.0f);
            if (e.cooldown <= 0.0f && facing > 0.8f) {
                startAttack(e, *def.attack);   // stan Attack - od następnego kroku prowadzi go updateAttack
                e.cooldown = def.attackCooldown + def.attack->duration;
            } else {
                e.state = ActorState::Idle;
            }
            return;
        }
        goal = hero.pos;
        targetSpeed = def.speed;
        break;
    }
    case EnemyMind::Return:
        goal = e.home;
        targetSpeed = def.speed * 0.8f;
        break;
    case EnemyMind::Patrol: {
        goal = e.patrolForward ? e.patrolTo : e.home;
        if (distanceXZ(e.pos, goal) < 4.0f) e.patrolForward = !e.patrolForward;
        targetSpeed = kEnemyPatrolSpeed;
        break;
    }
    case EnemyMind::Guard:
        // Wędrówka po okolicy domu: co kilka sekund nowy punkt w promieniu 10.
        e.thinkTimer -= dt;
        if (e.thinkTimer <= 0.0f) {
            e.thinkTimer = 4.0f + random01() * 4.0f;
            // Strażnik składu prochu chodzi bliżej posterunku (nie wchodzi między beczki).
            const float a = random01() * 6.2831853f, r = random01() * (e.inDepot ? 4.0f : 10.0f);
            e.wanderTarget = {e.home.x + std::sin(a) * r, 0.0f, e.home.z + std::cos(a) * r};
        }
        goal = e.wanderTarget;
        if (distanceXZ(e.pos, goal) > 2.0f) targetSpeed = kEnemyPatrolSpeed * 0.7f;
        break;
    }
    // Trasa A* (world_nav.cpp): wprost, gdy droga wolna, inaczej dookoła domów, namiotów i drzew.
    if (targetSpeed > 0.0f) faceTowards(e, steer(e.path, e.pos, goal, dt), dt, 6.0f);
    moveActor(e, targetSpeed, dt, 40.0f);
    e.state = e.speed > 0.5f ? ActorState::Move : ActorState::Idle;
}

} // namespace rpg
