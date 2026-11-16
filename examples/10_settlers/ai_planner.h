#pragma once
/**
 * ai_planner.h - komputerowy przeciwnik (AiPlanner). Implementacja i opis zasad: ai_planner.cpp.
 *
 * AI gra na tych samych zasadach co gracz i korzysta z tych samych poleceń świata (placeBuilding, demolish,
 * rozkazy wojsku). Klasa nie ma własnej kopii stanu gry - czyta World przez referencję (jest jego "friend",
 * bo potrzebuje też wewnętrznych zapytań, np. szukania miejsca na budynek). Stan AI zapisywany w grze leży
 * w FactionState (aiThinkTimer, aiExpandFor...), tu jest tylko pamięć robocza jednego kroku myślenia.
 * Pliki: ai_planner.cpp (koordynacja), ai_economy.cpp (utility score kandydatów), ai_placement.cpp (mapa),
 * ai_military.cpp (wojsko). Czyste reguły: ProductionPlanner i ai_economy_rules.h.
 */
#include <array>
#include <string>
#include <vector>

#include "core/math.h"
#include "settlers_defs.h"
#include "economy_snapshot.h"

namespace settlers {

using engine3d::Vec3;
class World;
enum class NodeKind;

class AiPlanner {
public:
    explicit AiPlanner(World& world) : w_(world) { defenseOrderTime_.fill(-1000.0f); }

    // Jeden krok AI frakcji: co 3 s decyzje (budowa, drogi, szkolenie), co klatkę zwiad i fale ataku.
    void update(int faction, float dt);
    // Czy AI frakcji zna ten punkt mapy (mgła wojny AI): własne terytorium albo teren odkryty przez jej ludzi.
    [[nodiscard]] bool knows(int faction, const Vec3& p) const;
    // Dla testów balansu: ile żołnierzy wymaga następna fala (rośnie po porażce).
    [[nodiscard]] int requiredWaveArmyForTest(int faction) const { return requiredWaveArmy(faction); }

    // Stan gospodarki frakcji widziany przez AI (liczony raz na krok myślenia).
    using Economy = EconomySnapshot;
    [[nodiscard]] Economy economyOf(int faction) const;

    // Dla testów: jaki budynek AI postawiłoby po brakujący towar (pamięć ekonomii z bieżącego stanu).
    BuildingType planForTest(int faction, CarryType good) {
        eco_[faction] = economyOf(faction);
        return planFor(faction, eco_[faction], good);
    }
    // Dla testów: ręczne wywołanie reakcji obronnej bez czekania na pętlę AI.
    void defendForTest(int faction) { defendTerritory(faction); }

private:
    // Wybór budynku w planiście: każda reguła zgłasza kandydata z użytecznością (utility score),
    // a wygrywa najwyższy wynik. Dzięki temu krytyczny brak desek może wyprzedzić np. wojsko,
    // mimo że reguła wojska jest sprawdzana wcześniej.
    struct Choice {
        BuildingType next = BuildingType::Count;
        float score = -1.0f;
        bool defenseTower = false;   // kandydat to wieża obronna (findSpot inaczej szuka miejsca)
        std::string why;             // powód do logu [ai]
        [[nodiscard]] bool chosen() const { return next != BuildingType::Count; }
        void consider(BuildingType t, float utility, std::string reason, bool defense = false) {
            if (t == BuildingType::Count || utility <= score) return;
            next = t;
            score = utility;
            defenseTower = defense;
            why = std::move(reason);
        }
    };

    // --- Budowa (planista) ---
    void buildNext(int faction);
    bool demolishUseless(int faction, const Economy& e);
    void chooseUrgent(int faction, const Economy& e, Choice& choice);
    void chooseCoreEconomy(int faction, const Economy& e, Choice& choice);
    void chooseDefenseTower(int faction, const Economy& e, Choice& choice);
    void chooseByRatios(const Economy& e, Choice& choice) const;
    void chooseMilitary(const Economy& e, Choice& choice) const;
    void chooseByShortages(int faction, const Economy& e, Choice& choice);
    void chooseBaseAndGrowth(int faction, const Economy& e, Choice& choice);
    void applyMaterialReserve(int faction, const Economy& e, Choice& choice);
    bool redirectToMaterialProducer(int faction, const Economy& e, Choice& choice);
    void placeChosen(int faction, Choice choice);

    // --- Adapter produkcji i zapytania geograficzne ---
    // Dostarcza wiedzę o skałach do ProductionPlanner (Count = żaden / już powstaje).
    BuildingType planFor(int faction, const Economy& e, CarryType good);
    int resourceCluster(int faction, NodeKind kind, BuildingType worker, Vec3& center) const;
    bool findSpot(int faction, BuildingType type, Vec3& spot);
    // Punkt poza terytorium, w stronę którego warto postawić wieżę (las / skały / góry / wolny teren).
    // blind (opcjonalnie): cel "na ślepo" - AI nie zna miejsca z potrzebnym surowcem (mgła wojny AI).
    bool expansionTarget(int faction, BuildingType wanted, Vec3& target, bool* blind = nullptr) const;
    [[nodiscard]] bool needsWarehouse(int faction, const Economy& e) const;
    // Łączy drogami warsztaty i magazyny, które nie mają połączenia z magazynem.
    void connectRoads(int faction);
    // Jaka część zasięgu wieży w punkcie p to nowy ląd dla frakcji (nie jej teren, nie woda, osiągalny z zamku).
    [[nodiscard]] float towerGain(int faction, const Vec3& p) const;
    // Front obrony: punkt na naszej granicy od strony zagrożenia (ostatni atak albo najbliższy znany budynek wroga).
    // level: 0 = brak zagrożenia, 1 = wróg w pobliżu, 2 = niedawny atak.
    bool defenseFront(int faction, Vec3& front, int& level) const;
    [[nodiscard]] Vec3 homeOf(int faction) const;   // zamek frakcji (albo pozycja startowa)

    // --- Wojsko ---
    void trainArmy(int faction);
    // Po ataku na terytorium frakcji wysyła wolnych żołnierzy w rejon ataku (attackMove).
    void defendTerritory(int faction);
    void launchAttackWave(int faction, float dt);
    // Ocena gotowości bojowej: 0-50 za armię, +20/+10 za zwiad i słaby punkt, +20 za bezpieczną gospodarkę.
    [[nodiscard]] float calculateArmyUtility(int faction, int attackers, int required, int target, bool weak, bool safe) const;
    // Najbliższy znany budynek wroga, preferując słabe punkty (w budowie, niskie PŻ, pusta wieża).
    int pickAttackTarget(int faction, const Vec3& home, bool& weak) const;
    // Czy warto jeszcze wysyłać zwiadowcę (odkryta mapa, brak wroga, potrzeba celu ataku, zagrożenie).
    [[nodiscard]] float scoutUtility(int faction) const;
    // Wymagana liczba atakujących: baza wg poziomu + numer fali + kara za porażki, nie więcej niż waveArmyLimit.
    [[nodiscard]] int requiredWaveArmy(int faction) const;
    [[nodiscard]] int waveArmyBase(int faction) const;    // pierwsza fala wg poziomu trudności
    [[nodiscard]] int waveArmyLimit(int faction) const;   // górna granica z ludności (kArmyMaxPopulationShare)
    // Zwiad: jeden żołnierz idzie na najbliższy nieodkryty ląd, dopóki AI nie zna wroga i większej części mapy.
    void scout(int faction, float dt);
    bool unexploredTarget(int faction, const Vec3& from, Vec3& target) const;

    void logDecision(int faction, const std::string& text);

    World& w_;
    std::array<Economy, kFactionCount> eco_;                      // stan z ostatniego kroku myślenia
    std::array<std::vector<Vec3>, kFactionCount> scoutFailed_;     // cele zwiadu, do których nie dało się dojść
    std::array<Vec3, kFactionCount> scoutGoal_{};                  // ostatni cel zwiadowcy
    std::array<float, kFactionCount> defenseOrderTime_{};          // ostatni rozkaz obrony (cooldown)
    bool defenseTower_ = false;     // findSpot: wieża obronna (gęsto przy froncie) zamiast poszerzającej teren
    float towerBestGain_ = 0.0f;    // diagnostyka: najlepszy zysk lądu z ostatniego szukania miejsca na wieżę
};

} // namespace settlers
