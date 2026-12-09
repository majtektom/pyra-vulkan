#pragma once
/**
 * rival_ai.h - komputerowy gracz (rywal i bot autoplay za gracza).
 *
 * Planista potrzeb jak w 10_settlers, ale bez dostępu do wnętrza świata: decyzje wykonuje tymi samymi
 * poleceniami co gracz (World::placeBuilding, buildRoad, placeFieldPlot, setResearch). Nie dostaje
 * towarów znikąd i nie ma dochodu biernego - trudność wynika tylko z decyzji (doc/plan.md §17).
 */
#include <string>
#include <vector>

#include "world/imp_world.h"

namespace imperium {

class RivalAi {
public:
    explicit RivalAi(int faction) : faction_(faction) {}

    // Co kilka sekund gry: badanie, budowa kolejnego budynku z listy priorytetów, poletka, drogi.
    void update(World& w, float dt);

    bool log = false;            // decyzje do logu ([ai])
    std::vector<std::string> decisions;   // ostatnie decyzje (testy, panel debug)

private:
    void chooseResearch(World& w);
    bool buildNext(World& w);
    bool tryPlace(World& w, BuildingType type);
    bool connect(World& w, int building);
    void addPlots(World& w);
    void removeDepleted(World& w);
    [[nodiscard]] int wantedCount(const World& w, BuildingType type) const;
    void note(const std::string& text);

    int faction_;
    float timer_ = 0.0f;
};

} // namespace imperium
