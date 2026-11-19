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

namespace rpg {

using namespace engine3d;

namespace {
void pushKey(SDL_Scancode sc, bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.scancode = sc;
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

void pushMouseMove(float x, float y) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.x = x;
    ev.motion.y = y;
    SDL_PushEvent(&ev);
}

void pushMouseButton(bool down) {
    SDL_Event ev{};
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.button = SDL_BUTTON_LEFT;
    ev.button.down = down;
    SDL_PushEvent(&ev);
}

void pushMouseDelta(float dx, float dy) {
    SDL_Event ev{};
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.xrel = dx;
    ev.motion.yrel = dy;
    SDL_PushEvent(&ev);
}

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
    d = len > 0.01f ? multiply(d, 1.0f / len) : Vec3{1.0f, 0.0f, 0.0f};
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

void advanceDialogue(World& w) {
    for (int i = 0; i < 20 && w.dialogue.active(); ++i) {
        HeroCommand cmd;
        cmd.interact = true;
        simulate(w, 0.1f, cmd);
    }
}
} // namespace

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
        const Vec3 moved = subtract(world_.hero.pos, startPos);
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
    } else if (f == 226) {
        LOG_INFO("[uitest] koniec, błędów: {}", uiErrors_);
        if (!std::getenv("RPG_UITEST_KEEP")) requestQuit();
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
        const int potions = w.hero.potions;
        simulate(w, 0.1f, talk);
        uiCheck("skrzynia daje amulet i mikstury", w.props[w.chest].open && w.hero.hasRelic && w.hero.potions == potions + 2);

        placeHeroAt(w, w.elder.pos, 6.0f);
        simulate(w, 0.1f, talk);
        advanceDialogue(w);
        uiCheck("powrót z amuletem kończy misję", w.quest == QuestStage::Done && !w.hero.hasRelic);

        simulate(w, kCorpseSeconds + 1.0f);
        int bodies = 0;
        for (const auto& e : w.enemies) bodies += e.inCamp && e.alive ? 1 : 0;
        uiCheck("ciała goblinów znikają po czasie", bodies == 0);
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
                            w.quest == QuestStage::TakeRelic;
    if (!fight && talkTarget && d < kInteractRange - 3.0f) {
        cmd.interact = true;
        return cmd;
    }
    if (w.quest == QuestStage::Done && d < 20.0f) return cmd;
    cmd.moveDir = normalize(Vec3{goal.x - w.hero.pos.x, 0.0f, goal.z - w.hero.pos.z});
    cmd.run = true;
    cmd.sprint = !fight && d > 80.0f;
    // Kamera powoli ustawia się za bohaterem (ładniejsze zrzuty ekranu z autoplay).
    camYaw_ = angleLerp(camYaw_, w.hero.yaw, 0.03f);
    return cmd;
}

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
        if (!std::getenv("RPG_AUTOPLAY_KEEP")) requestQuit();
    }
}

} // namespace rpg
