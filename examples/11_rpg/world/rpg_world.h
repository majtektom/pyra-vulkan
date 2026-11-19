#pragma once
/**
 * rpg_world.h - symulacja gry RPG (klasa World): bohater, gobliny, walka, misja.
 *
 * World nie zna silnika ani grafiki - teren widzi przez TerrainQuery (funkcja wysokości + poziom wody),
 * a wejście gracza dostaje jako HeroCommand. Dlatego tę samą symulację steruje gracz, bot autoplay i testy.
 * Aplikacja (app/rpg_app.h) czyta stan (hero, enemies, quest...) i pokazuje go: modele glTF, animacje, HUD.
 *
 * PLIKI
 *   world_core.cpp   - tworzenie świata (rozmieszczenie wioski i obozu na terenie), krok symulacji, ruch, kolizje
 *   world_combat.cpp - ataki, obrażenia, śmierć, AI goblinów
 *   world_quest.cpp  - etapy misji, rozmowy, skrzynia, komunikaty
 *
 * Zdarzenia dla prezentacji (dźwięki, liczby obrażeń, komunikaty) świat wrzuca do kolejek `events`
 * i `messages` - aplikacja je zabiera co klatkę. Świat nie zależy od audio ani GUI.
 */
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "core/math.h"
#include "rules/rpg_defs.h"

namespace rpg {

using engine3d::Vec3;

// Teren widziany przez symulację (w grze: Terrain::getHeight, w testach może być płaski).
struct TerrainQuery {
    std::function<float(float, float)> height;
    float waterLevel = 0.0f;
    float minXZ = -1000.0f, maxXZ = 1000.0f;   // granice mapy (kwadrat)
};

enum class ActorState { Idle, Move, Attack, Dead };
enum class EnemyMind { Guard, Patrol, Chase, Return };   // co goblin "chce" (AI)

// Wspólne dla bohatera i goblinów: pozycja, życie, atak w toku.
struct Actor {
    bool alive = true;
    Vec3 pos{};
    float yaw = 0.0f;            // kierunek patrzenia (radiany, 0 = +Z)
    float speed = 0.0f;          // bieżąca prędkość pozioma (animacja dobiera do niej klip i tempo)
    bool sprinting = false;
    float hp = 1.0f, maxHp = 1.0f;
    ActorState state = ActorState::Idle;
    const AttackDef* attack = nullptr;   // atak w toku (state == Attack)
    float attackTime = 0.0f;
    bool attackHit = false;      // cios już zadany w tym ataku
    int attackSerial = 0;        // rośnie z każdym atakiem - animacja wie, że ma zacząć cios od nowa
    float lastDamageTime = -100.0f;
    float deathTime = 0.0f;
};

struct Hero : Actor {
    int potions = kHeroStartPotions;
    bool hasRelic = false;
    float respawnTimer = 0.0f;
    int deaths = 0;
};

struct Enemy : Actor {
    const EnemyDef* def = &kGoblin;
    EnemyMind mind = EnemyMind::Guard;
    Vec3 home{};                 // miejsce straży / początek patrolu
    Vec3 patrolTo{};             // drugi koniec patrolu
    bool patrols = false;        // patrol między home i patrolTo (inaczej straż przy home)
    bool patrolForward = true;
    float cooldown = 0.0f;       // do następnego ciosu
    float thinkTimer = 0.0f;
    Vec3 wanderTarget{};
    bool inCamp = false;         // liczy się do zadania "oczyść obóz"
};

// Rekwizyt świata: budynek, namiot, skrzynia... Prezentacja dobiera model po rodzaju, świat używa promienia do kolizji.
enum class PropKind { House, Tent, Campfire, Chest, Totem, Well, Tree, PineTree, Rock };
struct Prop {
    PropKind kind = PropKind::House;
    Vec3 pos{};
    float yaw = 0.0f;
    float radius = 0.0f;         // 0 = bez kolizji
    bool open = false;           // skrzynia otwarta
};

enum class QuestStage { TalkToElder, ReachCamp, ClearCamp, TakeRelic, ReturnToElder, Done };

// Rozmowa: kolejne kwestie pokazywane w okienku, E przechodzi dalej.
struct Dialogue {
    std::vector<std::string> lines;
    size_t index = 0;
    [[nodiscard]] bool active() const { return index < lines.size(); }
};

// Zdarzenie dla prezentacji (dźwięk, liczba nad głową, efekt).
enum class EventKind { Swing, Hit, HeroHurt, EnemyDied, HeroDied, Potion, QuestStep, QuestDone, ChestOpened };
struct GameEvent {
    EventKind kind;
    Vec3 pos{};
    float amount = 0.0f;
};

struct GameMessage {
    std::string text;
    float time = 0.0f;
};

// Polecenia bohatera na jeden krok (z klawiatury i myszy albo od bota).
struct HeroCommand {
    Vec3 moveDir{};              // kierunek w świecie (XZ), długość 0..1
    bool run = false;             // bieg (Shift); bez niego - chód
    bool sprint = false;          // sprint (Spacja) - ma pierwszeństwo przed biegiem
    bool lightAttack = false;
    bool heavyAttack = false;
    bool interact = false;
    bool drinkPotion = false;
};

class World {
public:
    // Rozmieszcza wioskę, obóz i przeciwników na terenie (deterministycznie - ten sam teren = ten sam układ).
    bool create(const TerrainQuery& terrain);
    // Jeden krok symulacji.
    void update(float dt, const HeroCommand& cmd);

    // --- Zapytania (prezentacja, testy, bot) ---
    [[nodiscard]] float heightAt(float x, float z) const { return terrain_.height ? terrain_.height(x, z) : 0.0f; }
    [[nodiscard]] bool walkable(const Vec3& from, const Vec3& to) const;
    [[nodiscard]] Vec3 objectivePos() const;          // dokąd prowadzi znacznik misji
    [[nodiscard]] std::string objectiveText() const;  // opis bieżącego etapu
    [[nodiscard]] int campGoblinsLeft() const;
    [[nodiscard]] int nearestEnemy(const Vec3& p, float range) const;
    [[nodiscard]] bool canInteract() const;           // bohater stoi przy kimś / czymś (podpowiedź "E")
    [[nodiscard]] std::string interactHint() const;

    // --- Stan (czytany przez aplikację) ---
    Hero hero;
    std::vector<Enemy> enemies;
    std::vector<Prop> props;
    Actor elder;                 // starszy wioski (stoi, nie walczy)
    Vec3 village{}, camp{};
    Vec3 heroSpawn{};
    int chest = -1;              // indeks skrzyni w props
    QuestStage quest = QuestStage::TalkToElder;
    Dialogue dialogue;
    float time = 0.0f;           // sekundy gry od początku partii
    float clockHours = kStartHour;   // godzina gry od północy pierwszego dnia (rośnie bez zawijania)
    float clockSpeed = 1.0f;         // tempo upływu doby (klawisz T: x1 / x10 / x60) - walka i ruch bez zmian
    [[nodiscard]] float hourOfDay() const;   // 0..24
    [[nodiscard]] int dayNumber() const { return static_cast<int>(clockHours / 24.0f) + 1; }
    [[nodiscard]] bool isNight() const { const float h = hourOfDay(); return h < 5.5f || h > 20.5f; }
    [[nodiscard]] std::string clockText() const;   // "Dzień 2, 21:40"
    std::vector<GameEvent> events;
    std::deque<GameMessage> messages;

    // Debug / testy: postać nie otrzymuje obrażeń.
    bool heroInvulnerable = false;

private:
    // world_core.cpp
    bool placeVillageAndCamp();
    void placeProps();
    void placeTrees();
    void spawnEnemies();
    void moveActor(Actor& a, float targetSpeed, float dt, float accel);
    void faceTowards(Actor& a, const Vec3& dir, float dt, float rate);
    void separateActors();
    void pushOutOfProps(Actor& a);
    [[nodiscard]] bool standable(float x, float z) const;
    [[nodiscard]] bool flatArea(const Vec3& c, float radius) const;
    void snapToGround(Actor& a) const;
    void updateHero(float dt, const HeroCommand& cmd);
    void pushMessage(const std::string& text);

    // world_combat.cpp
    void startAttack(Actor& a, const AttackDef& atk);
    void updateAttack(Actor& a, bool isHero, float dt);
    void damageEnemy(int index, float amount, const Vec3& from, float knockback);
    void damageHero(float amount, const Vec3& from, float knockback);
    void updateEnemies(float dt);
    void updateEnemy(Enemy& e, int index, float dt);
    void softAim(Actor& a);

    // world_quest.cpp
    void interact();
    void updateQuest();
    void setStage(QuestStage stage);
    void startDialogue(std::vector<std::string> lines);

    // Prosty, deterministyczny los (wędrówka goblinów) - ten sam przebieg przy tym samym terenie.
    float random01();
    uint32_t rng_ = 0x2545F491u;

    TerrainQuery terrain_;
};

} // namespace rpg
