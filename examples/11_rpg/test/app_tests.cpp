/**
 * app_tests.cpp - RPG_UITEST=1 (test automatyczny) i RPG_AUTOPLAY=<s> (bot przechodzi misję).
 *
 * RPG_UITEST: kilka kroków z prawdziwym wejściem (zdarzenia SDL: klawisz D, ruch myszy) sprawdza kamerę
 * i sterowanie, a testy symulacji działają na KOPII świata (World jest zwykłą wartością) - nie zostawiają
 * śladów w grze ani w kolejnych testach. Wynik: linie "[uitest] ...: OK/BŁĄD" i "koniec, błędów: N".
 * RPG_AUTOPLAY: bot idzie do starszego, do obozu, walczy, otwiera skrzynię i wraca; log co 10 s gry.
 */
#include <SDL3/SDL.h>

#include <cmath>
#include <cstdlib>
#include <functional>

#include "app/rpg_app.h"
#include "camera/camera_picking.h"
#include "core/entity.h"
#include "core/light_component.h"
#include "core/logger.h"
#include "feature/gui/gui.h"
#include "object/terrain/terrain_component.h"
#include "core/env.h"

namespace rpg {

using namespace engine3d;

// Wirtualny pad SDL: dla gry nie do odróżnienia od prawdziwego, wciśnięcia podaje test.
struct VirtualPad {
    SDL_JoystickID id = 0;
    SDL_Joystick* joystick = nullptr;

    // Podłącza pad; spusty ustawia w spoczynku (oś w SDL startuje w połowie zakresu spustu).
    void attach() {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Pad testowy";
        id = SDL_AttachVirtualJoystick(&desc);
        joystick = SDL_OpenJoystick(id);
        axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -1.0f);
        axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    }
    // Wychylenie osi -1..1 i przycisk; gra zobaczy je w następnej klatce.
    void axis(SDL_GamepadAxis a, float v) { SDL_SetJoystickVirtualAxis(joystick, a, static_cast<Sint16>(v * 32767.0f)); }
    void button(SDL_GamepadButton b, bool down) { SDL_SetJoystickVirtualButton(joystick, b, down); }
    // Odłącza pad, jak wyjęcie kabla.
    void detach() {
        SDL_CloseJoystick(joystick);
        SDL_DetachVirtualJoystick(id);
    }
};

// Ile padów widzi SDL (razem z wirtualnym).
int padCount() {
    int n = 0;
    SDL_free(SDL_GetGamepads(&n));
    return n;
}

namespace {
// Test UI: wstrzyknięcie naciśnięcia/puszczenia klawisza do kolejki zdarzeń SDL (gra widzi je jak prawdziwe).
void pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

// Test UI: ruch kursora do (x, y).
void pushMouseMove(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

// Test UI: lewy przycisk myszy w dół / w górę.
void pushMouseButton(bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = SDL_BUTTON_LEFT;
    ev.button.down = down;
    SDL_PushEvent(&ev);
}

// Test UI: względny ruch myszy (obrót kamery).
void pushMouseDelta(float dx, float dy) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.xrel = dx;
    ev.motion.yrel = dy;
    SDL_PushEvent(&ev);
}

// Koniec testu - zamknięcie gry.
void requestQuit() {
    SDL_Event ev{};
    ev.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&ev);
}

// Symulacja przez `seconds` z tym samym poleceniem (jednorazowe akcje tylko w pierwszym kroku).
void simulate(World& w, float seconds, HeroCommand cmd = {}) {
    const float dt = 1.0f / 30.0f;
    for (float t = 0.0f; t < seconds; t += dt) {
        w.update(dt, cmd);
        cmd.lightAttack = cmd.heavyAttack = cmd.interact = cmd.drinkPotion = false;
    }
}

// Stawia bohatera tuż przed celem, twarzą do niego.
void placeHeroAt(World& w, const Vec3& target, float distance) {
    const Vec3 from = w.hero.pos;
    Vec3 d{from.x - target.x, 0.0f, from.z - target.z};
    const float len = std::sqrt(d.x * d.x + d.z * d.z);
    d = len > 0.01f ? d * (1.0f / len) : Vec3{1.0f, 0.0f, 0.0f};
    w.hero.pos = {target.x + d.x * distance, 0.0f, target.z + d.z * distance};
    w.hero.pos.y = w.heightAt(w.hero.pos.x, w.hero.pos.z);
    w.hero.yaw = std::atan2(target.x - w.hero.pos.x, target.z - w.hero.pos.z);
    w.hero.state = ActorState::Idle;
}

// Bohater walczy z goblinem `i`, aż ten padnie (albo minie limit czasu). Zwraca, czy goblin zginął.
bool fightEnemy(World& w, int i, float maxSeconds) {
    for (float t = 0.0f; t < maxSeconds; t += 0.25f) {
        if (w.enemies[i].state == ActorState::Dead) return true;
        if (distanceXZ(w.hero.pos, w.enemies[i].pos) > 8.0f) placeHeroAt(w, w.enemies[i].pos, 6.0f);
        HeroCommand cmd;
        cmd.lightAttack = true;
        simulate(w, 0.25f, cmd);
        if (w.hero.hp < 40.0f) w.hero.hp = w.hero.maxHp;   // test walki, nie wytrzymałości
    }
    return w.enemies[i].state == ActorState::Dead;
}

// Pierwszy luźny obiekt danego rodzaju z ciałem fizyki (-1 - brak).
int firstLoose(const World& w, LooseKind kind) {
    for (size_t i = 0; i < w.loose.size(); ++i) {
        if (w.loose[i].kind == kind && w.looseBody(i)) return static_cast<int>(i);
    }
    return -1;
}

// Ragdoll leży: tułów (część 1) nisko nad ziemią w porównaniu ze stojącą postacią, przeguby złączone.
bool ragdollLying(const World& w, const Enemy& e, float& chestRatio, float& jointError) {
    chestRatio = 1.0f;
    jointError = 0.0f;
    if (!e.ragdoll.active() || w.goblinRagdoll.parts.size() < 2) return false;
    const auto& part = w.goblinRagdoll.parts[1];
    const float standing = (part.start.y + part.end.y) * 0.5f * kGoblinScale * e.def->scale;
    const auto& chest = w.physics.body(e.ragdoll.bodies[1]);
    chestRatio = (chest.position.y - w.heightAt(chest.position.x, chest.position.z)) / std::max(0.01f, standing);
    for (auto j : e.ragdoll.joints) jointError = std::max(jointError, w.physics.jointError(j));
    return chestRatio < 0.5f && jointError < 0.6f;
}

// Klika "dalej" w rozmowie, aż się skończy (najwyżej 20 razy).
void advanceDialogue(World& w) {
    for (int i = 0; i < 20 && w.dialogue.active(); ++i) {
        HeroCommand cmd;
        cmd.interact = true;
        simulate(w, 0.1f, cmd);
    }
}
} // namespace

// Fizyka w grze (world_physics.cpp): przedmioty stoją spokojnie, cios je odrzuca, postać je pcha,
// pokonany goblin przewraca się, a mikstura z niego wypada i daje się podnieść.
void RpgApp::runPhysicsTests() {
    using physics::RigidBody;
    // Świeży świat na tym samym terenie: w world_ bohater mógł już coś przewrócić (wcześniejsze kroki testu).
    auto fresh = [this] {
        World w;
        w.heroRagdoll = world_.heroRagdoll;   // szablony z modeli - create je zachowuje
        w.goblinRagdoll = world_.goblinRagdoll;
        w.create(world_.terrain());
        return w;
    };
    {   // Skrzynie i beczki stoją tam, gdzie je postawiono (nic nie wybucha, nie zapada się w teren).
        World w = fresh();
        w.enemies.clear();
        std::vector<Vec3> start;
        for (size_t i = 0; i < w.loose.size(); ++i) start.push_back(w.looseBody(i)->position);
        simulate(w, 3.0f);
        float maxMove = 0.0f;
        bool aboveGround = true;
        for (size_t i = 0; i < w.loose.size(); ++i) {
            const RigidBody* b = w.looseBody(i);
            maxMove = std::max(maxMove, distanceXZ(b->position, start[i]) + std::abs(b->position.y - start[i].y));
            aboveGround &= b->position.y > w.heightAt(b->position.x, b->position.z);
        }
        LOG_INFO("[uitest] fizyka: {} przedmiotów, {} ciał, największe przesunięcie w spoczynku {:.2f}", w.loose.size(),
                 w.physics.bodyCount(), maxMove);
        uiCheck("fizyka: skrzynie i beczki stoją spokojnie", w.loose.size() >= 8 && maxMove < 0.5f && aboveGround);
    }
    {   // Beczki stoją na ziemi (nie wiszą), a strażnicy spacerujący przy składzie przez 40 s nie zapalają żadnej
        // (gobliny trącały beczki, ciepły start rozkręcał je przy zgniataniu i beczki "same" wybuchały).
        World w = fresh();
        float gap = 0.0f;
        for (size_t i = 0; i < w.loose.size(); ++i) {
            const auto* b = w.looseBody(i);
            if (!b || (w.loose[i].kind != LooseKind::Barrel && w.loose[i].kind != LooseKind::PowderBarrel)) continue;
            const float bottom = b->position.y - (kBarrelHalf + kBarrelRadius);
            gap = std::max(gap, bottom - w.heightAt(b->position.x, b->position.z));
        }
        int lit = 0;
        for (int i = 0; i < 400; ++i) {
            simulate(w, 0.1f);
            for (const auto& o : w.loose) lit += o.kind == LooseKind::PowderBarrel && o.fuse >= 0.0f ? 1 : 0;
        }
        LOG_INFO("[uitest] beczki: największa szczelina pod spodem {:.2f} j., beczek z prochem {}, zapalonych klatek {}", gap,
                 w.powderLeft(), lit);
        uiCheck("beczki stoją na ziemi (nie wiszą w powietrzu)", gap < 0.1f);
        uiCheck("strażnicy nie zapalają beczek z prochem (40 s bez gracza)", lit == 0 && w.powderLeft() == kPowderBarrels);
    }
    {   // Kopnięcie (ciężki atak) odrzuca skrzynię, która potem spada na ziemię i zasypia; górna skrzynia ze
        // sterty spada, gdy kopniemy dolną.
        World w = fresh();
        w.enemies.clear();
        const int crate = firstLoose(w, LooseKind::Crate);
        const Vec3 before = w.looseBody(crate)->position;
        const float topBefore = w.looseBody(crate + 2)->position.y;
        placeHeroAt(w, before, 5.0f);
        HeroCommand kick;
        kick.heavyAttack = true;
        simulate(w, 0.6f, kick);
        const float flight = w.looseBody(crate)->position.y - before.y;
        simulate(w, 5.0f);
        const RigidBody* b = w.looseBody(crate);
        const float moved = distanceXZ(b->position, before);
        const float ground = w.heightAt(b->position.x, b->position.z);
        LOG_INFO("[uitest] kopnięcie: skrzynia {:.1f} j. dalej (w locie +{:.1f}), wys. nad ziemią {:.1f}, górna {:.1f} -> {:.1f}",
                 moved, flight, b->position.y - ground, topBefore, w.looseBody(crate + 2)->position.y);
        uiCheck("fizyka: kopnięcie odrzuca skrzynię", moved > 6.0f && flight > 0.5f);
        uiCheck("fizyka: skrzynia spada na ziemię i zasypia", b->position.y - ground < kCrateHalf * 1.9f && b->sleeping);
        uiCheck("fizyka: górna skrzynia ze sterty spada", w.looseBody(crate + 2)->position.y < topBefore - 0.5f);
    }
    {   // Postać wchodząca w beczkę pcha ją przed sobą.
        World w = fresh();
        w.enemies.clear();
        const int barrel = firstLoose(w, LooseKind::Barrel);
        const Vec3 before = w.looseBody(barrel)->position;
        placeHeroAt(w, before, 9.0f);
        HeroCommand walk;
        walk.moveDir = normalize(Vec3{before.x - w.hero.pos.x, 0.0f, before.z - w.hero.pos.z});
        walk.run = true;
        simulate(w, 1.5f, walk);
        const float pushed = distanceXZ(w.looseBody(barrel)->position, before);
        LOG_INFO("[uitest] pchanie: beczka przesunięta o {:.1f} j.", pushed);
        uiCheck("fizyka: bohater pcha beczkę", pushed > 2.0f);
    }
    {   // Pokonany goblin przewraca się (kapsuła leży), mikstura z herszta wypada i bohater ją podnosi.
        World w = fresh();
        w.heroInvulnerable = true;
        int chief = -1;
        for (size_t i = 0; i < w.enemies.size(); ++i) {
            if (w.enemies[i].def == &kChief) chief = static_cast<int>(i);
        }
        const int potionsBefore = w.hero.potions;
        const bool killed = fightEnemy(w, chief, 40.0f);
        int potionsOnGround = 0;
        for (size_t i = 0; i < w.loose.size(); ++i) potionsOnGround += w.loose[i].kind == LooseKind::Potion ? 1 : 0;
        simulate(w, 2.5f);
        float chestRatio = 1.0f, jointError = 0.0f;
        const bool lying = ragdollLying(w, w.enemies[chief], chestRatio, jointError);
        LOG_INFO("[uitest] upadek: ragdoll {} części, tułów na {:.0f}% wysokości stojącego, rozjechanie przegubów {:.2f}, mikstur {}",
                 w.enemies[chief].ragdoll.bodies.size(), chestRatio * 100.0f, jointError, potionsOnGround);
        uiCheck("ragdoll: pokonany herszt pada jako ciało z 11 części", killed && w.enemies[chief].ragdoll.bodies.size() == 11);
        uiCheck("ragdoll: herszt leży, części złączone przegubami", lying);
        // Mikstura mogła już wpaść pod nogi bohatera (podnosi się sama) - jeśli nie, podchodzimy do niej.
        // Herszt i co drugi goblin z jego obrońców (jeśli zginęli w walce) zostawiają mikstury - zbieramy wszystkie.
        for (int k = 0; k < 8; ++k) {
            const int potion = firstLoose(w, LooseKind::Potion);
            if (potion < 0) break;
            placeHeroAt(w, w.looseBody(potion)->position, 3.0f);
            simulate(w, 0.3f);
        }
        uiCheck("fizyka: herszt zostawia miksturę, bohater ją podnosi",
                potionsOnGround >= 1 && w.hero.potions == potionsBefore + potionsOnGround && firstLoose(w, LooseKind::Potion) < 0);
    }
}

// Wynik sprawdzenia w teście UI do logu; błąd zwiększa licznik (na końcu "koniec, błędów: N").
void RpgApp::uiCheck(const char* name, bool ok) {
    if (!ok) ++uiErrors_;
    LOG_INFO("[uitest] {}: {}", name, ok ? "OK" : "BŁĄD");
}

// Scenariusz testu - kroki według numeru klatki (kamera i wejście potrzebują kilku klatek renderowania).
void RpgApp::runUiTest(float dt) {
    (void)dt;
    ++uiFrame_;
    const int f = uiFrame_;
    static Vec3 startPos, screenRight;
    static float yawBefore = 0.0f;
    static VirtualPad pad;
    static int realPads = 0;
    static std::string gaitClip[3];
    static float gaitSpeed[3] = {};

    // Środek przycisku okna: y przycisku + pasek tytułu (18) + pół wysokości przycisku (18).
    auto buttonCenter = [](GuiWindow* w, int buttonY) {
        return std::pair<float, float>{static_cast<float>(w->x() + 150), static_cast<float>(w->y() + buttonY + 36)};
    };

    if (f == 10) {
        uiCheck("gra startuje w menu głównym", mode_ == Mode::Menu && menuWindow_->isVisible());
        const auto [x, y] = buttonCenter(menuWindow_, 70);   // "Nowa gra"
        pushMouseMove(x, y);
    } else if (f == 12) {
        pushMouseButton(true);
    } else if (f == 14) {
        pushMouseButton(false);
    } else if (f == 18) {
        uiCheck("przycisk 'Nowa gra' zaczyna grę", mode_ == Mode::Playing && !menuWindow_->isVisible());
        // Kliknięcie mogła zakłócić prawdziwa mysz - błąd jest już zgłoszony, ale reszta testu ma działać na grze.
        if (mode_ != Mode::Playing) startNewGame();
        uiCheck("kliknięcie w menu nie jest ciosem bohatera", world_.hero.state != ActorState::Attack);
    } else if (f == 40) {
        // Kamera: punkt na prawo od bohatera (wektor "w prawo" sterowania) musi być po prawej stronie ekranu.
        const Vec3 r = cross(cameraForward(), Vec3{0.0f, 1.0f, 0.0f});
        const Vec3 p{world_.hero.pos.x + r.x * 10.0f, world_.hero.pos.y + kCamLookHeight, world_.hero.pos.z + r.z * 10.0f};
        float sx = 0.0f, sy = 0.0f;
        const bool front = worldToScreen(*camera_, p, screenW_, screenH_, sx, sy);
        LOG_INFO("[uitest] punkt na prawo od bohatera: ekran x={:.0f} (środek {:.0f})", sx, screenW_ * 0.5f);
        uiCheck("kamera: kierunek 'w prawo' sterowania jest po prawej stronie ekranu", front && sx > screenW_ * 0.5f + 20.0f);
        startPos = world_.hero.pos;
        screenRight = r;
        pushKey(SDL_SCANCODE_D, true);
    } else if (f == 70) {
        pushKey(SDL_SCANCODE_D, false);
    } else if (f == 80) {
        const Vec3 moved = world_.hero.pos - startPos;
        const float along = moved.x * screenRight.x + moved.z * screenRight.z;
        // Bohater obraca się w prawo ekranu i rusza (dalej może go zatrzymać dom stojący obok - to nie błąd sterowania).
        const Vec3 facing{std::sin(world_.hero.yaw), 0.0f, std::cos(world_.hero.yaw)};
        const float turned = facing.x * screenRight.x + facing.z * screenRight.z;
        LOG_INFO("[uitest] klawisz D: przesunięcie w prawo {:.1f}, zwrot w prawo {:.2f}", along, turned);
        uiCheck("klawisz D obraca i przesuwa bohatera w prawo względem kamery", along > 0.5f && turned > 0.7f);
        yawBefore = camYaw_;
        pushMouseDelta(120.0f, 0.0f);
    } else if (f == 84) {
        // Ruch myszy w prawo obraca kamerę w prawo: przód kamery przesuwa się w stronę dawnego "w prawo".
        const Vec3 before{std::sin(yawBefore), 0.0f, std::cos(yawBefore)};
        const Vec3 rightBefore = cross(before, Vec3{0.0f, 1.0f, 0.0f});
        const Vec3 now = cameraForward();
        LOG_INFO("[uitest] mysz w prawo: yaw {:.2f} -> {:.2f}", yawBefore, camYaw_);
        uiCheck("ruch myszy w prawo obraca kamerę w prawo", now.x * rightBefore.x + now.z * rightBefore.z > 0.1f);
    } else if (f == 90) {
        runSimulationTests();
        uiCheck("każdy goblin ma model na scenie", enemyViews_.size() == world_.enemies.size());
        uiCheck("teren ma 8 warstw tekstur", terrainComponent_ && terrainComponent_->layerCount == 8);
    } else if (f == 100) {
        pushKey(SDL_SCANCODE_ESCAPE, true);
    } else if (f == 102) {
        pushKey(SDL_SCANCODE_ESCAPE, false);
    } else if (f == 106) {
        uiCheck("ESC w grze otwiera pauzę", mode_ == Mode::Paused && pauseWindow_->isVisible());
        const auto [x, y] = buttonCenter(pauseWindow_, 70);   // "Ustawienia"
        pushMouseMove(x, y);
    } else if (f == 108) {
        pushMouseButton(true);
    } else if (f == 110) {
        pushMouseButton(false);
    } else if (f == 114) {
        uiCheck("pauza -> 'Ustawienia' otwiera okno ustawień", subWindow_ == settingsUi_->window() && settingsUi_->window()->isVisible());
        pushKey(SDL_SCANCODE_ESCAPE, true);
    } else if (f == 116) {
        pushKey(SDL_SCANCODE_ESCAPE, false);
    } else if (f == 120) {
        uiCheck("ESC zamyka ustawienia i wraca do pauzy", subWindow_ == nullptr && pauseWindow_->isVisible());
        pushKey(SDL_SCANCODE_ESCAPE, true);
    } else if (f == 122) {
        pushKey(SDL_SCANCODE_ESCAPE, false);
    } else if (f == 126) {
        uiCheck("ESC w pauzie wraca do gry", mode_ == Mode::Playing && !pauseWindow_->isVisible());
        // Chód / bieg / sprint: bohater na drodze do obozu, kamera za nim, W przez cały test.
        world_.hero.pos = world_.heroSpawn;
        world_.hero.yaw = std::atan2(world_.camp.x - world_.hero.pos.x, world_.camp.z - world_.hero.pos.z);
        camYaw_ = world_.hero.yaw;
        pushKey(SDL_SCANCODE_W, true);
    } else if (f == 160) {
        gaitClip[0] = heroView_->anim.currentClip();
        gaitSpeed[0] = world_.hero.speed;
        pushKey(SDL_SCANCODE_LSHIFT, true);
    } else if (f == 190) {
        gaitClip[1] = heroView_->anim.currentClip();
        gaitSpeed[1] = world_.hero.speed;
        pushKey(SDL_SCANCODE_SPACE, true);
    } else if (f == 220) {
        gaitClip[2] = heroView_->anim.currentClip();
        gaitSpeed[2] = world_.hero.speed;
        pushKey(SDL_SCANCODE_SPACE, false);
        pushKey(SDL_SCANCODE_LSHIFT, false);
        pushKey(SDL_SCANCODE_W, false);
        LOG_INFO("[uitest] W: {} ({:.1f} j./s), W+Shift: {} ({:.1f}), W+Spacja: {} ({:.1f})", gaitClip[0], gaitSpeed[0],
                 gaitClip[1], gaitSpeed[1], gaitClip[2], gaitSpeed[2]);
        uiCheck("W - chód (walk_loop)", gaitClip[0] == clip::kWalk);
        uiCheck("W + Shift - bieg (jog_fwd_loop)", gaitClip[1] == clip::kJog);
        uiCheck("W + Spacja - sprint (sprint_loop)", gaitClip[2] == clip::kSprint);
        // Pad (wirtualny, tą samą drogą przez SDL co prawdziwy): gałki, przyciski, pauza i odłączenie w trakcie gry.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");   // okno testu nie musi być aktywne
        pad.attach();
    } else if (f == 226) {
        uiCheck("podłączony pad jest widoczny w grze", engine_.input().gamepad.connected);
        world_.hero.pos = world_.heroSpawn;
        world_.hero.yaw = std::atan2(world_.camp.x - world_.hero.pos.x, world_.camp.z - world_.hero.pos.z);
        camYaw_ = world_.hero.yaw;
        pad.axis(SDL_GAMEPAD_AXIS_LEFTY, -0.6f);   // SDL: do przodu to minus
    } else if (f == 256) {
        gaitSpeed[0] = world_.hero.speed;
        uiCheck("pad: lekko wychylona gałka - chód", world_.hero.speed > 1.0f && world_.hero.speed < kHeroJogSpeed * 0.7f);
        pad.axis(SDL_GAMEPAD_AXIS_LEFTY, -1.0f);
    } else if (f == 286) {
        LOG_INFO("[uitest] pad: chód {:.1f}, bieg {:.1f} j./s", gaitSpeed[0], world_.hero.speed);
        uiCheck("pad: pełny wychył - bieg", world_.hero.speed > gaitSpeed[0] * 1.3f);
        pad.axis(SDL_GAMEPAD_AXIS_LEFTY, 0.0f);
        yawBefore = camYaw_;
        pad.axis(SDL_GAMEPAD_AXIS_RIGHTX, 1.0f);
    } else if (f == 300) {
        pad.axis(SDL_GAMEPAD_AXIS_RIGHTX, 0.0f);
        const Vec3 rightBefore = cross(Vec3{std::sin(yawBefore), 0.0f, std::cos(yawBefore)}, Vec3{0.0f, 1.0f, 0.0f});
        uiCheck("pad: prawa gałka w prawo obraca kamerę w prawo", dot(cameraForward(), rightBefore) > 0.02f);
    } else if (f == 330) {
        pad.button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
    } else if (f == 334) {
        uiCheck("pad: RB zadaje cios", world_.hero.state == ActorState::Attack);
        pad.button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, false);
        pad.button(SDL_GAMEPAD_BUTTON_BACK, true);
    } else if (f == 338) {
        uiCheck("pad: View pokazuje układ pada", showHelp_ && padHelp_);
        pad.button(SDL_GAMEPAD_BUTTON_BACK, false);
        pad.button(SDL_GAMEPAD_BUTTON_START, true);
    } else if (f == 342) {
        uiCheck("pad: Menu otwiera pauzę", mode_ == Mode::Paused);
        pad.button(SDL_GAMEPAD_BUTTON_START, false);
        yawBefore = static_cast<float>(engine_.input().mouseX);
        pad.axis(SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
    } else if (f == 352) {
        uiCheck("pad: w pauzie gałka prowadzi kursor", engine_.input().padCursor && static_cast<float>(engine_.input().mouseX) > yawBefore);
        pad.axis(SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
        pad.button(SDL_GAMEPAD_BUTTON_EAST, true);
    } else if (f == 356) {
        uiCheck("pad: B wraca z pauzy do gry", mode_ == Mode::Playing);
        pad.button(SDL_GAMEPAD_BUTTON_EAST, false);
    } else if (f == 360) {
        uiCheck("pad: przytrzymane B nie włącza sprintu po powrocie", !world_.hero.sprinting);
        realPads = engine_.input().gamepad.connected ? padCount() - 1 : 0;
        pad.detach();
    } else if (f == 364) {
        // Prawdziwy pad podłączony do komputera przejmuje wtedy sterowanie i pauzy nie ma.
        uiCheck("odłączenie pada w grze włącza pauzę", realPads > 0 || mode_ == Mode::Paused);
        LOG_INFO("[uitest] koniec, błędów: {}", uiErrors_);
        if (!env::flag("RPG_UITEST_KEEP").value_or(false)) requestQuit();
    }
}

// Testy symulacji na kopii świata.
void RpgApp::runSimulationTests() {
    {   // Rozmieszczenie: wioska i obóz na lądzie, w zadanej odległości, da się dojść w linii prostej.
        const float d = distanceXZ(world_.village, world_.camp);
        LOG_INFO("[uitest] wioska-obóz: {:.0f} j., wysokości {:.0f} / {:.0f} (woda {:.0f})", d, world_.village.y, world_.camp.y,
                 waterLevel_);
        uiCheck("obóz w zadanej odległości od wioski", d >= kCampMinDistance - 1.0f && d <= kCampMaxDistance + 1.0f);
        uiCheck("wioska i obóz nad wodą", world_.village.y > waterLevel_ && world_.camp.y > waterLevel_);
        uiCheck("z wioski do obozu da się dojść", world_.walkable(world_.village, world_.camp));
    }
    {   // Ruch: trucht i sprint mają różne prędkości, bohater idzie w zadanym kierunku.
        World w = world_;
        w.enemies.clear();
        // Kierunek: z wioski do obozu - ta droga jest na pewno wolna (domy stoją wokół placu).
        w.hero.pos = w.heroSpawn;
        const Vec3 toCamp = normalize(Vec3{w.camp.x - w.hero.pos.x, 0.0f, w.camp.z - w.hero.pos.z});
        w.hero.yaw = std::atan2(toCamp.x, toCamp.z);
        const Vec3 start = w.hero.pos;
        HeroCommand cmd;
        cmd.moveDir = toCamp;
        simulate(w, 1.0f, cmd);
        const float walk = distanceXZ(start, w.hero.pos);
        Vec3 from = w.hero.pos;
        cmd.run = true;
        simulate(w, 1.0f, cmd);
        const float jog = distanceXZ(from, w.hero.pos);
        from = w.hero.pos;
        cmd.sprint = true;
        simulate(w, 1.0f, cmd);
        const float sprint = distanceXZ(from, w.hero.pos);
        LOG_INFO("[uitest] ruch: chód {:.1f}, bieg {:.1f}, sprint {:.1f} j./s", walk, jog, sprint);
        uiCheck("bohater idzie w zadanym kierunku", walk > kHeroWalkSpeed * 0.6f);
        uiCheck("bieg szybszy od chodu, sprint od biegu", jog > walk * 1.5f && sprint > jog * 1.3f);
    }
    {   // Misja krok po kroku: rozmowa, obóz, walka, skrzynia, powrót.
        World w = world_;
        w.heroInvulnerable = true;
        placeHeroAt(w, w.elder.pos, 6.0f);
        HeroCommand talk;
        talk.interact = true;
        simulate(w, 0.1f, talk);
        uiCheck("rozmowa ze starszym zaczyna misję", w.dialogue.active() && w.quest == QuestStage::ReachCamp);
        advanceDialogue(w);
        uiCheck("E przewija rozmowę do końca", !w.dialogue.active());

        placeHeroAt(w, w.camp, 40.0f);
        simulate(w, 0.2f);
        uiCheck("dotarcie do obozu: zadanie 'pokonaj gobliny'", w.quest == QuestStage::ClearCamp);

        placeHeroAt(w, w.props[w.chest].pos, 6.0f);
        simulate(w, 0.1f, talk);
        uiCheck("skrzynia zamknięta, dopóki obóz broni się", !w.props[w.chest].open);

        int killed = 0;
        for (size_t i = 0; i < w.enemies.size(); ++i) {
            if (w.enemies[i].inCamp && fightEnemy(w, static_cast<int>(i), 40.0f)) ++killed;
        }
        simulate(w, 0.2f);
        LOG_INFO("[uitest] walka: pokonano {} obrońców obozu, etap {}", killed, static_cast<int>(w.quest));
        uiCheck("ciosy bohatera zabijają gobliny (także herszta)", killed == kCampGoblins + 1);
        uiCheck("oczyszczony obóz: zadanie 'zabierz amulet'", w.quest == QuestStage::TakeRelic);

        placeHeroAt(w, w.props[w.chest].pos, 6.0f);
        simulate(w, 0.6f);   // mikstura z herszta leży obok skrzyni - podniesie się sama, zanim liczymy
        const int potions = w.hero.potions;
        simulate(w, 0.1f, talk);
        uiCheck("skrzynia daje amulet i mikstury", w.props[w.chest].open && w.hero.hasRelic && w.hero.potions == potions + 2);

        placeHeroAt(w, w.elder.pos, 6.0f);
        simulate(w, 0.1f, talk);
        advanceDialogue(w);
        uiCheck("amulet oddany: starszy daje misję 2 (skład prochu)", w.quest == QuestStage::DestroyPowder && !w.hero.hasRelic);

        // Misja 2: kopnięcie beczki z prochem od zewnątrz w stronę środka składu (tam stoją strażnicy).
        const int barrel = firstLoose(w, LooseKind::PowderBarrel);
        const Vec3 bp = w.looseBody(barrel)->position;
        const Vec3 out = normalize(Vec3{bp.x - w.depot.x, 0.0f, bp.z - w.depot.z});
        w.hero.pos = {bp.x + out.x * 5.5f, 0.0f, bp.z + out.z * 5.5f};
        w.hero.pos.y = w.heightAt(w.hero.pos.x, w.hero.pos.z);
        w.hero.yaw = std::atan2(-out.x, -out.z);
        w.hero.state = ActorState::Idle;
        HeroCommand kick;
        kick.heavyAttack = true;
        simulate(w, 0.6f, kick);
        uiCheck("misja 2: kopnięcie zapala lont beczki", w.loose[barrel].fuse >= 0.0f || !w.loose[barrel].alive);
        w.hero.pos = w.heroSpawn;   // bohater ucieka daleko od wybuchu
        w.hero.pos.y = w.heightAt(w.hero.pos.x, w.hero.pos.z);
        // Strażnicy ruszyli w pościg - w teście wracają na posterunki przy beczkach (sprawdzamy sam wybuch).
        for (auto& e : w.enemies) {
            if (!e.inDepot) continue;
            e.mind = EnemyMind::Guard;
            e.pos = e.home;
            e.state = ActorState::Idle;
        }
        for (int i = 0; i < 80 && w.powderLeft() > 0; ++i) simulate(w, 0.1f);
        int guardsAlive = 0;
        int ragdollGuard = -1;
        for (size_t i = 0; i < w.enemies.size(); ++i) {
            const Enemy& e = w.enemies[i];
            if (!e.inDepot) continue;
            if (e.state != ActorState::Dead) ++guardsAlive;
            else ragdollGuard = static_cast<int>(i);
        }
        LOG_INFO("[uitest] wybuch: beczek zostało {}, strażników żywych {}", w.powderLeft(), guardsAlive);
        uiCheck("misja 2: wybuch odpala wszystkie beczki (reakcja łańcuchowa)", w.powderLeft() == 0);
        uiCheck("misja 2: wybuch pokonuje strażników składu", guardsAlive == 0);
        uiCheck("misja 2: zniszczony skład - powrót do starszego", w.quest == QuestStage::ReportPowder);
        simulate(w, 4.0f);
        if (ragdollGuard >= 0) {
            float chestRatio = 1.0f, jointError = 0.0f;
            const bool lying = ragdollLying(w, w.enemies[ragdollGuard], chestRatio, jointError);
            LOG_INFO("[uitest] ragdoll po wybuchu: tułów {:.0f}% wysokości, przeguby {:.2f}, odrzut {:.0f} j.", chestRatio * 100.0f,
                     jointError, distanceXZ(w.enemies[ragdollGuard].pos, w.enemies[ragdollGuard].home));
            uiCheck("ragdoll: strażnik odrzucony wybuchem leży w jednym kawałku", lying);
        } else {
            uiCheck("ragdoll: strażnik odrzucony wybuchem leży w jednym kawałku", false);
        }
        placeHeroAt(w, w.elder.pos, 6.0f);
        simulate(w, 0.1f, talk);
        advanceDialogue(w);
        uiCheck("raport o wysadzonym składzie kończy grę", w.quest == QuestStage::Done);

        simulate(w, kCorpseSeconds + 1.0f);
        int bodies = 0, ragdolls = 0;
        for (const auto& e : w.enemies) {
            bodies += (e.inCamp || e.inDepot) && e.alive ? 1 : 0;
            ragdolls += e.ragdoll.active() ? 1 : 0;
        }
        uiCheck("ciała goblinów (ragdolle) znikają po czasie", bodies == 0 && ragdolls == 0);
    }
    {   // Goblin atakuje bohatera, który stoi obok; po śmierci bohater wraca do wioski z pełnym życiem.
        World w = world_;
        int g = -1;
        for (size_t i = 0; i < w.enemies.size(); ++i) {
            if (!w.enemies[i].inCamp) g = static_cast<int>(i);
        }
        placeHeroAt(w, w.enemies[g].pos, 7.0f);
        simulate(w, 4.0f);
        LOG_INFO("[uitest] goblin vs stojący bohater: życie {:.0f}", w.hero.hp);
        uiCheck("goblin zauważa i rani bohatera", w.hero.hp < w.hero.maxHp);
        w.hero.hp = 1.0f;
        w.hero.lastDamageTime = w.time;
        simulate(w, 4.0f);
        const bool died = w.hero.deaths > 0;
        simulate(w, kRespawnDelay + 0.5f);
        uiCheck("bohater ginie i wraca do wioski z pełnym życiem",
                died && w.hero.state != ActorState::Dead && w.hero.hp > w.hero.maxHp * 0.9f &&
                    distanceXZ(w.hero.pos, w.village) < 60.0f);
    }
    {   // Zegar gry: pół doby gry to 12 godzin, po północy rośnie numer dnia, noc między 20:30 a 5:30.
        World w = world_;
        w.enemies.clear();
        w.clockHours = 18.0f;
        simulate(w, kDayLengthSeconds * 0.25f);   // +6 h -> północ
        LOG_INFO("[uitest] zegar: {} (godzina {:.2f})", w.clockText(), w.hourOfDay());
        uiCheck("zegar gry: 6 h po 18:00 jest północ drugiego dnia",
                w.dayNumber() == 2 && (w.hourOfDay() < 0.05f || w.hourOfDay() > 23.95f) && w.isNight());
    }
    {   // Słońce wędruje po niebie: kierunek światła rano i po południu różny, w nocy świeci słaby księżyc.
        const float saved = world_.clockHours;
        auto lightAt = [&](float hour) {
            world_.clockHours = hour;
            updateDayNight();
            const auto* light = sun_->getComponent<LightComponent>();
            return std::pair<Vec3, float>{light->direction, light->intensity};
        };
        const auto [morning, morningI] = lightAt(8.0f);
        const auto [noon, noonI] = lightAt(12.0f);
        const auto [evening, eveningI] = lightAt(17.0f);
        const auto [night, nightI] = lightAt(1.0f);
        world_.clockHours = saved;
        updateDayNight();
        LOG_INFO("[uitest] słońce 8:00 ({:.2f},{:.2f},{:.2f}) 12:00 ({:.2f},{:.2f},{:.2f}) 17:00 ({:.2f},{:.2f},{:.2f}), "
                 "siła {:.2f}/{:.2f}/{:.2f}, noc {:.2f}",
                 morning.x, morning.y, morning.z, noon.x, noon.y, noon.z, evening.x, evening.y, evening.z, morningI, noonI,
                 eveningI, nightI);
        uiCheck("słońce wędruje: wyżej w południe niż rano i wieczorem, wschód po przeciwnej stronie niż zachód",
                noon.y > morning.y && noon.y > evening.y && morning.x * evening.x < 0.0f);
        uiCheck("w nocy świeci tylko słaby księżyc", nightI < 0.5f && nightI < noonI * 0.3f);
    }
    runPhysicsTests();
    {   // A*: trasa z wioski do składu omija domy (każdy odcinek trasy przechodzi tylko przez wolne komórki).
        std::vector<Vec3> path;
        const bool found = world_.nav().findPath(world_.heroSpawn, world_.depot, path, false);
        bool clear = found && !path.empty();
        Vec3 prev = world_.heroSpawn;
        for (const Vec3& p : path) {
            clear &= world_.nav().lineWalkable(prev, p);
            prev = p;
        }
        LOG_INFO("[uitest] A*: trasa wioska -> skład: {} punktów, siatka {}x{}", path.size(), world_.nav().width(), world_.nav().height());
        uiCheck("A*: trasa z wioski do składu prochu omija przeszkody", clear && distanceXZ(prev, world_.depot) < kNavCellSize * 2.0f);
    }
    {   // Kontroler postaci: bohater idący skosem (45 st.) w ścianę domu ślizga się wzdłuż niej - nie staje
        // w miejscu i nie wchodzi do środka (dom to pudło 7,6 x 6,2 w świecie fizyki).
        World w = world_;
        w.enemies.clear();
        int house = -1;
        for (size_t i = 0; i < w.props.size() && house < 0; ++i) {
            if (w.props[i].kind == PropKind::House) house = static_cast<int>(i);
        }
        const Prop& hp = w.props[house];
        const Vec3 n = rotateY({0.0f, 0.0f, 1.0f}, hp.yaw);   // ściana frontowa (od strony placu)
        const Vec3 t = rotateY({1.0f, 0.0f, 0.0f}, hp.yaw);   // wzdłuż ściany
        w.hero.pos = {hp.pos.x + n.x * 11.0f, 0.0f, hp.pos.z + n.z * 11.0f};
        w.hero.pos.y = w.heightAt(w.hero.pos.x, w.hero.pos.z);
        w.hero.yaw = std::atan2(t.x - n.x, t.z - n.z);
        HeroCommand walk;
        walk.moveDir = normalize(Vec3{t.x - n.x, 0.0f, t.z - n.z});
        simulate(w, 1.2f, walk);
        const Vec3 rel{w.hero.pos.x - hp.pos.x, 0.0f, w.hero.pos.z - hp.pos.z};
        const float along = dot(rel, t), out = dot(rel, n);
        LOG_INFO("[uitest] kontroler: wzdłuż ściany {:.1f} j., od środka domu {:.1f} j.", along, out);
        uiCheck("kontroler postaci: ślizg wzdłuż ściany domu (bez wejścia do środka)", along > 3.0f && out > 6.2f + kActorCapsuleRadius - 0.3f);
    }
    {   // Kamera za domem: rzut kuli zatrzymuje ją przed ścianą (wcześniej okręgi wokół rekwizytów).
        int house = -1;
        for (size_t i = 0; i < world_.props.size() && house < 0; ++i) {
            if (world_.props[i].kind == PropKind::House) house = static_cast<int>(i);
        }
        const Prop& hp = world_.props[house];
        const Vec3 n = rotateY({0.0f, 0.0f, 1.0f}, hp.yaw);
        const Vec3 savedPos = world_.hero.pos;
        const float savedYaw = camYaw_, savedPitch = camPitch_, savedDist = camDistance_;
        world_.hero.pos = {hp.pos.x + n.x * 12.0f, 0.0f, hp.pos.z + n.z * 12.0f};
        world_.hero.pos.y = world_.heightAt(world_.hero.pos.x, world_.hero.pos.z);
        camYaw_ = std::atan2(n.x, n.z);   // kamera za bohaterem = w stronę domu
        camPitch_ = 0.15f;
        camDistance_ = 40.0f;
        camInitialized_ = false;
        updateCamera(InputSnapshot{}, 1.0f / 60.0f);
        const Vec3 cam = camPos_;
        const Vec3 rel{cam.x - hp.pos.x, 0.0f, cam.z - hp.pos.z};
        const bool inside = std::abs(dot(rel, n)) < 6.2f && std::abs(dot(rel, rotateY({1.0f, 0.0f, 0.0f}, hp.yaw))) < 7.6f &&
                            cam.y < hp.pos.y + 11.0f;
        LOG_INFO("[uitest] kamera przy domu: {:.1f} j. od bohatera (chciała 40), w domu: {}", distanceXZ(cam, world_.hero.pos), inside);
        uiCheck("kamera nie wchodzi w dom (rzut kuli w świecie fizyki)", !inside && distanceXZ(cam, world_.hero.pos) < 12.0f);
        world_.hero.pos = savedPos;
        camYaw_ = savedYaw;
        camPitch_ = savedPitch;
        camDistance_ = savedDist;
        camInitialized_ = false;
    }
    {   // A*: goblin za domem obchodzi go i dochodzi do bohatera (wprost wpierałby się w ścianę).
        World w = world_;
        w.heroInvulnerable = true;
        int house = -1;
        for (size_t i = 0; i < w.props.size() && house < 0; ++i) {
            if (w.props[i].kind == PropKind::House) house = static_cast<int>(i);
        }
        const Vec3 hp = w.props[house].pos;
        const Vec3 out = normalize(Vec3{hp.x - w.village.x, 0.0f, hp.z - w.village.z});   // od placu na zewnątrz
        Enemy& g = w.enemies[0];
        g.pos = {hp.x + out.x * 22.0f, 0.0f, hp.z + out.z * 22.0f};
        g.pos.y = w.heightAt(g.pos.x, g.pos.z);
        g.home = g.pos;
        g.mind = EnemyMind::Chase;
        placeHeroAt(w, {hp.x - out.x * 22.0f, 0.0f, hp.z - out.z * 22.0f}, 0.0f);
        float closest = 1e9f;
        for (int i = 0; i < 80; ++i) {
            simulate(w, 0.1f);
            closest = std::min(closest, distanceXZ(w.enemies[0].pos, w.hero.pos));
        }
        LOG_INFO("[uitest] A*: goblin za domem - najbliżej bohatera {:.1f} j.", closest);
        uiCheck("A*: goblin obchodzi dom i dochodzi do bohatera", closest < 14.0f);
    }
    {   // Światło ogniska migocze (jasność zmienia się w czasie, bez skoków do zera) i ma krótki zasięg.
        auto* light = campfireLight_ ? campfireLight_->getComponent<LightComponent>() : nullptr;
        const float savedTime = world_.time;
        float lo = 1e9f, hi = 0.0f, maxJump = 0.0f, prev = -1.0f;
        for (int i = 0; i < 300 && light; ++i) {
            world_.time = savedTime + static_cast<float>(i) / 60.0f;   // 5 s co klatkę 60 Hz
            updateCampfireLight(0.0f);                                  // noc
            lo = std::min(lo, light->intensity);
            hi = std::max(hi, light->intensity);
            if (prev >= 0.0f) maxJump = std::max(maxJump, std::abs(light->intensity - prev));
            prev = light->intensity;
        }
        world_.time = savedTime;
        LOG_INFO("[uitest] ognisko: jasność {:.1f}..{:.1f}, największa zmiana na klatkę {:.2f}, zasięg {:.0f}", lo, hi, maxJump,
                 light ? light->range : 0.0f);
        uiCheck("światło ogniska migocze płynnie i ma krótki zasięg",
                light && hi - lo > kCampfireNightIntensity * 0.3f && lo > 0.0f && maxJump < kCampfireNightIntensity * 0.15f &&
                    light->range <= kCampfireLightRange);
    }
    {   // Cząsteczki: ognisko pali się cały czas, wybuch wyrzuca ogień, iskry i dym.
        auto alive = [this](const char* name) {
            auto* e = effects_.findEmitter(name);
            return e ? e->aliveCount() : -1;
        };
        const int before = alive("blast_fire");
        spawnBlast({world_.depot.x, world_.depot.y + 2.0f, world_.depot.z});
        LOG_INFO("[uitest] cząsteczki: ognisko {}, wybuch +{} ognia, {} iskier", alive("campfire_fire"), alive("blast_fire") - before,
                 alive("blast_sparks"));
        uiCheck("cząsteczki: ognisko płonie", alive("campfire_fire") > 10);
        uiCheck("cząsteczki: wybuch wyrzuca ogień, iskry i dym",
                alive("blast_fire") - before >= 200 && alive("blast_sparks") > 0 && alive("blast_smoke") > 0);
    }
    {   // Mikstura leczy i ubywa jej.
        World w = world_;
        w.enemies.clear();
        w.hero.hp = 40.0f;
        const int potions = w.hero.potions;
        HeroCommand cmd;
        cmd.drinkPotion = true;
        simulate(w, 0.05f, cmd);
        uiCheck("mikstura leczy", w.hero.hp >= 89.0f && w.hero.potions == potions - 1);
    }
    {   // Animator: klip jednorazowy kończy się, pętla nie; nieznany klip jest odrzucany.
        GltfSkinnedInstance inst;
        inst.initialize(engine_.getRenderer(), heroModel_);
        GltfAnimator a;
        a.bind(&inst, &heroModel_.getModel());
        a.play(clip::kIdle, 0.0f);
        a.play(clip::kPunch, 0.1f, false);
        for (int i = 0; i < 60; ++i) a.update(1.0f / 30.0f);
        const bool oneShotDone = a.finished();
        a.play(clip::kJog, 0.2f, true);
        for (int i = 0; i < 90; ++i) a.update(1.0f / 30.0f);
        uiCheck("animator: cios kończy się, bieg trwa w pętli", oneShotDone && !a.finished() && a.currentClip() == clip::kJog);
        uiCheck("animator: nieznany klip odrzucony", !a.play("nie_ma_takiego", 0.1f));
    }
}

// =====================================================================================
// Autoplay: bot przechodzi misję
// =====================================================================================

// Cel bota: rozmówca / obóz / najbliższy wróg / skrzynia. W walce: podejdź i bij (co trzeci cios kopnięcie),
// przy niskim życiu mikstura. Ruch prosto do celu - teren wybrany tak, by z wioski do obozu była prosta droga.
HeroCommand RpgApp::autoplayCommand() {
    HeroCommand cmd;
    World& w = world_;
    if (w.hero.state == ActorState::Dead) return cmd;
    if (w.dialogue.active()) {
        static int wait = 0;
        cmd.interact = ++wait % 20 == 0;   // "czyta" kwestię przez 20 klatek
        return cmd;
    }
    if (w.hero.hp < 35.0f && w.hero.potions > 0) cmd.drinkPotion = true;

    // Misja 2: podejść do beczki z prochem od zewnątrz składu, kopnąć ją do środka (lont) i uciekać w stronę
    // wioski, zanim wybuchnie (wybuch odpali też pozostałe beczki).
    static float fleeUntil = -1.0f;
    if (w.time < fleeUntil) {
        if (w.hero.state != ActorState::Attack) {
            cmd.moveDir = w.steer(botPath_, w.hero.pos, w.village, 1.0f / 30.0f);
            cmd.sprint = true;
        }
        return cmd;
    }
    if (w.quest == QuestStage::DestroyPowder) {
        int barrel = -1;
        float best = 1e30f;
        bool burning = false;
        for (size_t i = 0; i < w.loose.size(); ++i) {
            const auto* b = w.looseBody(i);
            if (!b || w.loose[i].kind != LooseKind::PowderBarrel) continue;
            const float d = distanceXZ(b->position, w.hero.pos);
            if (w.loose[i].fuse >= 0.0f && d < kBlastRadius + 10.0f) burning = true;
            if (d < best) {
                best = d;
                barrel = static_cast<int>(i);
            }
        }
        if (burning) {
            fleeUntil = w.time + 2.0f;   // pali się coś obok - uciekamy
            return cmd;
        }
        if (barrel >= 0) {
            const Vec3 bp = w.looseBody(barrel)->position;
            Vec3 out{bp.x - w.depot.x, 0.0f, bp.z - w.depot.z};
            if (out.x * out.x + out.z * out.z < 1.0f) out = Vec3{w.hero.pos.x - bp.x, 0.0f, w.hero.pos.z - bp.z};
            out = normalize(out);
            const Vec3 spot{bp.x + out.x * 5.5f, 0.0f, bp.z + out.z * 5.5f};
            const Vec3 toBarrel = normalize(Vec3{bp.x - w.hero.pos.x, 0.0f, bp.z - w.hero.pos.z});
            const float facing = std::sin(w.hero.yaw) * toBarrel.x + std::cos(w.hero.yaw) * toBarrel.z;
            if (distanceXZ(w.hero.pos, spot) < 2.5f) {
                if (facing > 0.95f && w.hero.state != ActorState::Attack) {
                    cmd.heavyAttack = true;
                    fleeUntil = w.time + 5.0f;
                } else {
                    cmd.moveDir = toBarrel * 0.2f;   // tylko obrót w stronę beczki (wolny krok)
                }
                return cmd;
            }
            if (distanceXZ(w.hero.pos, bp) < 60.0f) {
                cmd.moveDir = w.steer(botPath_, w.hero.pos, spot, 1.0f / 30.0f);
                cmd.run = distanceXZ(w.hero.pos, spot) > 8.0f;
                return cmd;
            }
        }
    }

    Vec3 goal = w.objectivePos();
    bool fight = false;
    const int enemy = w.nearestEnemy(w.hero.pos, 45.0f);
    if (enemy >= 0 && (w.enemies[enemy].mind == EnemyMind::Chase || w.quest == QuestStage::ClearCamp)) {
        goal = w.enemies[enemy].pos;
        fight = true;
    }
    const float d = distanceXZ(w.hero.pos, goal);
    static int swings = 0;
    if (fight && d < kHeroLight.range) {
        if (w.hero.state != ActorState::Attack) {
            (++swings % 3 == 0 ? cmd.heavyAttack : cmd.lightAttack) = true;
        }
        return cmd;
    }
    const bool talkTarget = w.quest == QuestStage::TalkToElder || w.quest == QuestStage::ReturnToElder ||
                            w.quest == QuestStage::TakeRelic || w.quest == QuestStage::ReportPowder;
    if (!fight && talkTarget && d < kInteractRange - 3.0f) {
        cmd.interact = true;
        return cmd;
    }
    if (w.quest == QuestStage::Done && d < 20.0f) return cmd;
    // Trasa A* do celu (dookoła domów, drzew i urwisk).
    cmd.moveDir = w.steer(botPath_, w.hero.pos, goal, 1.0f / 30.0f);
    // Utknięcie (rzadkie przy A* - np. skrzynia albo inna postać na trasie): bohater "biegnie", ale od 1,5 s
    // stoi w miejscu - przez chwilę obchodzi przeszkodę bokiem, w lewo albo w prawo na zmianę.
    static Vec3 lastPos{};
    static float lastCheck = 0.0f, sidestepUntil = -1.0f;
    static int sidestepSide = 1;
    if (w.time - lastCheck > 1.5f) {
        // Stoi mimo polecenia ruchu (Idle: przed nim urwisko albo woda; Move: wpiera się w przeszkodę).
        if (distanceXZ(lastPos, w.hero.pos) < 2.0f && w.hero.state != ActorState::Attack) {
            sidestepUntil = w.time + 1.2f;
            sidestepSide = -sidestepSide;
        }
        lastPos = w.hero.pos;
        lastCheck = w.time;
    }
    if (w.time < sidestepUntil) {
        cmd.moveDir = Vec3{cmd.moveDir.z * sidestepSide, 0.0f, -cmd.moveDir.x * sidestepSide};
    }
    cmd.run = true;
    cmd.sprint = !fight && d > 80.0f;
    // Kamera powoli ustawia się za bohaterem (ładniejsze zrzuty ekranu z autoplay).
    camYaw_ = angleLerp(camYaw_, w.hero.yaw, 0.03f);
    return cmd;
}

// Bot przechodzi misję (RPG_AUTOPLAY): co 10 s log stanu, sterowanie bohaterem jak gracz (HeroCommand).
void RpgApp::updateAutoplay(float dt) {
    autoplayLog_ += dt;
    if (autoplayLog_ >= 10.0f) {
        autoplayLog_ = 0.0f;
        LOG_INFO("[autoplay] t={:.0f}s etap: {} | życie {:.0f} mikstury {} zgony {} | obrońców obozu {} | odl. do celu {:.0f}",
                 world_.time, world_.objectiveText(), world_.hero.hp, world_.hero.potions, world_.hero.deaths,
                 world_.campGoblinsLeft(), distanceXZ(world_.hero.pos, world_.objectivePos()));
    }
    static float doneAt = -1.0f;
    if (world_.quest == QuestStage::Done && doneAt < 0.0f) {
        doneAt = world_.time;
        LOG_INFO("[autoplay] MISJA UKOŃCZONA w {:.0f} s gry, zgony: {}", world_.time, world_.hero.deaths);
    }
    if (world_.time >= autoplaySeconds_ || (doneAt >= 0.0f && world_.time - doneAt > 5.0f)) {
        LOG_INFO("[autoplay] koniec: t={:.0f}s, etap: {}, zgony {}", world_.time, world_.objectiveText(), world_.hero.deaths);
        autoplaySeconds_ = 0.0f;
        if (!env::flag("RPG_AUTOPLAY_KEEP").value_or(false)) requestQuit();
    }
}

} // namespace rpg
