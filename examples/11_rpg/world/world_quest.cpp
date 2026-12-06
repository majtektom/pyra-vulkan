// Misje: 1. "Amulet doliny" (obóz goblinów, skrzynia herszta), 2. "Skład prochu" (wysadzenie beczek
// z prochem - fizyka: lont, kopnięcie beczki, wybuch). Etapy, rozmowy ze starszym, znacznik celu.
#include "world/rpg_world.h"

#include <cmath>

namespace rpg {

using namespace engine3d;

namespace {
// Kierunek świata po polsku (do wskazówek w rozmowie). Kąt liczony od +Z, które na mapie traktujemy jako północ.
std::string directionName(const Vec3& from, const Vec3& to) {
    static const char* names[] = {"północ", "północny wschód", "wschód", "południowy wschód",
                                  "południe", "południowy zachód", "zachód", "północny zachód"};
    const float a = std::atan2(to.x - from.x, to.z - from.z);   // 0 = +Z
    int sector = static_cast<int>(std::lround(a / (3.14159265f / 4.0f)));
    sector = ((sector % 8) + 8) % 8;
    return names[sector];
}
} // namespace

// Zaczyna rozmowę od pierwszej linii.
void World::startDialogue(std::vector<std::string> lines) {
    dialogue.lines = std::move(lines);
    dialogue.index = 0;
}

// Nowy etap zadania: komunikat z celem i zdarzenie (dźwięk) - poza pierwszym etapem.
void World::setStage(QuestStage stage) {
    quest = stage;
    if (stage != QuestStage::TalkToElder) events.push_back({EventKind::QuestStep, hero.pos, 0.0f});
    switch (stage) {
    case QuestStage::ReachCamp: pushMessage("Nowe zadanie: odnajdź obóz goblinów"); break;
    case QuestStage::ClearCamp: pushMessage("Obóz goblinów! Pokonaj jego obrońców"); break;
    case QuestStage::TakeRelic: pushMessage("Obóz oczyszczony - zabierz amulet ze skrzyni herszta"); break;
    case QuestStage::ReturnToElder: pushMessage("Masz amulet. Wróć do starszego wioski"); break;
    case QuestStage::DestroyPowder: pushMessage("Nowe zadanie: wysadź skład prochu goblinów"); break;
    case QuestStage::ReportPowder: pushMessage("Skład prochu zniszczony! Wróć do starszego"); break;
    case QuestStage::Done: pushMessage("Misja ukończona!"); break;
    case QuestStage::TalkToElder: break;
    }
}

// Ilu obrońców obozu jeszcze żyje.
int World::campGoblinsLeft() const {
    int n = 0;
    for (const auto& e : enemies) n += e.inCamp && e.alive && e.state != ActorState::Dead ? 1 : 0;
    return n;
}

// Przejścia między etapami, które nie wymagają klawisza E: dotarcie do obozu i jego oczyszczenie.
void World::updateQuest() {
    if ((quest == QuestStage::ReachCamp || quest == QuestStage::TalkToElder) &&
        distanceXZ(hero.pos, camp) < kCampArriveRange && hero.state != ActorState::Dead) {
        if (quest == QuestStage::TalkToElder) pushMessage("Trafiłeś na obóz goblinów, zanim ktoś cię o to poprosił...");
        setStage(QuestStage::ClearCamp);
    }
    if (quest == QuestStage::ClearCamp && campGoblinsLeft() == 0) setStage(QuestStage::TakeRelic);
    if (quest == QuestStage::DestroyPowder && powderLeft() == 0) setStage(QuestStage::ReportPowder);
}

// Czy bohater stoi przy kimś/czymś do interakcji (starszy, zamknięta skrzynia).
bool World::canInteract() const {
    if (hero.state == ActorState::Dead) return false;
    if (distanceXZ(hero.pos, elder.pos) < kInteractRange) return true;
    return chest >= 0 && !props[chest].open && distanceXZ(hero.pos, props[chest].pos) < kInteractRange;
}

// Podpowiedź klawisza interakcji na ekranie.
std::string World::interactHint() const {
    if (dialogue.active()) return "[E] dalej";
    if (distanceXZ(hero.pos, elder.pos) < kInteractRange) return "[E] Porozmawiaj ze starszym";
    if (chest >= 0 && !props[chest].open && distanceXZ(hero.pos, props[chest].pos) < kInteractRange) {
        return "[E] Otwórz skrzynię";
    }
    return {};
}

// Klawisz E: dalej w rozmowie, rozmowa ze starszym (zależna od etapu misji) albo otwarcie skrzyni.
void World::interact() {
    if (dialogue.active()) {
        ++dialogue.index;
        return;
    }
    if (distanceXZ(hero.pos, elder.pos) < kInteractRange) {
        switch (quest) {
        case QuestStage::TalkToElder:
            startDialogue({"Starszy: Witaj, wędrowcze. Dobrze, że jesteś.",
                           "Starszy: Gobliny ukradły amulet, który chroni naszą dolinę.",
                           "Starszy: Ich obóz leży na " + directionName(village, camp) + " stąd, za wzgórzami.",
                           "Starszy: Pokonaj ich herszta i przynieś amulet. Uważaj na patrole po drodze!",
                           "Starszy: Weź te mikstury. (Q - wypij miksturę)"});
            hero.potions += 1;
            setStage(QuestStage::ReachCamp);
            break;
        case QuestStage::ReturnToElder:
            startDialogue({"Starszy: Amulet! Naprawdę go odzyskałeś!",
                           "Starszy: Ale to nie koniec kłopotów. Zwiadowcy widzieli gobliny, które znoszą beczki z prochem.",
                           "Starszy: Ich skład leży na " + directionName(village, depot) + " stąd. Z takim prochem zrównają wioskę z ziemią.",
                           "Starszy: Wysadź go! Uderz beczkę, a lont się zapali - masz chwilę, żeby ją odkopnąć.",
                           "Starszy: Kopnij ją w stronę strażników i uciekaj. Wybuch odpali też sąsiednie beczki."});
            hero.hasRelic = false;
            hero.potions += 1;
            setStage(QuestStage::DestroyPowder);
            break;
        case QuestStage::DestroyPowder:
            startDialogue({"Starszy: Skład prochu jest na " + directionName(village, depot) +
                           ". Uderz beczkę, kopnij ją w strażników i uciekaj, zanim wybuchnie!"});
            break;
        case QuestStage::ReportPowder:
            startDialogue({"Starszy: Słyszeliśmy huk aż tutaj! Skład goblinów przestał istnieć.",
                           "Starszy: Dolina znów jest bezpieczna. Cała wioska ma u ciebie dług.",
                           "Starszy: Zostań, ile chcesz - drzwi każdego domu stoją dla ciebie otworem."});
            setStage(QuestStage::Done);
            events.push_back({EventKind::QuestDone, hero.pos, 0.0f});
            break;
        case QuestStage::Done:
            startDialogue({"Starszy: Dziękujemy ci raz jeszcze, bohaterze."});
            break;
        default:
            startDialogue({"Starszy: Obóz goblinów jest na " + directionName(village, camp) + ". Amulet ma ich herszt."});
            break;
        }
        return;
    }
    if (chest >= 0 && !props[chest].open && distanceXZ(hero.pos, props[chest].pos) < kInteractRange) {
        if (quest != QuestStage::TakeRelic) {
            pushMessage("Skrzynia jest strzeżona - najpierw pokonaj gobliny w obozie");
            return;
        }
        props[chest].open = true;
        hero.hasRelic = true;
        hero.potions += 2;
        events.push_back({EventKind::ChestOpened, props[chest].pos, 0.0f});
        pushMessage("Znaleziono: Amulet doliny i 2 mikstury");
        setStage(QuestStage::ReturnToElder);
    }
}

// Znacznik celu na ekranie: starszy, obóz, najbliższy żywy obrońca obozu albo skrzynia.
Vec3 World::objectivePos() const {
    switch (quest) {
    case QuestStage::TalkToElder:
    case QuestStage::ReturnToElder:
    case QuestStage::ReportPowder:
    case QuestStage::Done: return elder.pos;
    case QuestStage::DestroyPowder: {
        // Najbliższa beczka z prochem (gdy wszystkie już lecą w powietrzu - skład).
        Vec3 best = depot;
        float bestD = 1e30f;
        for (size_t i = 0; i < loose.size(); ++i) {
            const auto* b = looseBody(i);
            if (!b || loose[i].kind != LooseKind::PowderBarrel) continue;
            const float d = distanceXZ(hero.pos, b->position);
            if (d < bestD) {
                bestD = d;
                best = {b->position.x, heightAt(b->position.x, b->position.z), b->position.z};
            }
        }
        return best;
    }
    case QuestStage::ReachCamp: return camp;
    case QuestStage::ClearCamp: {
        int best = -1;
        float bestD = 1e30f;
        for (size_t i = 0; i < enemies.size(); ++i) {
            const Enemy& e = enemies[i];
            if (!e.inCamp || !e.alive || e.state == ActorState::Dead) continue;
            const float d = distanceXZ(hero.pos, e.pos);
            if (d < bestD) {
                bestD = d;
                best = static_cast<int>(i);
            }
        }
        return best >= 0 ? enemies[best].pos : camp;
    }
    case QuestStage::TakeRelic: return props[chest].pos;
    }
    return camp;
}

// Opis bieżącego celu (z kierunkiem do celu albo liczbą wrogów).
std::string World::objectiveText() const {
    switch (quest) {
    case QuestStage::TalkToElder: return "Porozmawiaj ze starszym wioski";
    case QuestStage::ReachCamp: return "Odnajdź obóz goblinów (" + directionName(hero.pos, camp) + ")";
    case QuestStage::ClearCamp: return "Pokonaj gobliny w obozie (zostało: " + std::to_string(campGoblinsLeft()) + ")";
    case QuestStage::TakeRelic: return "Zabierz amulet ze skrzyni herszta";
    case QuestStage::ReturnToElder: return "Wróć z amuletem do starszego wioski";
    case QuestStage::DestroyPowder:
        return "Wysadź skład prochu (" + directionName(hero.pos, depot) + ", beczek: " + std::to_string(powderLeft()) + ")";
    case QuestStage::ReportPowder: return "Wróć do starszego wioski";
    case QuestStage::Done: return "Misja ukończona - dolina jest bezpieczna";
    }
    return {};
}

} // namespace rpg
