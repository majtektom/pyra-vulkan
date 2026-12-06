/**
 * stats_panel.cpp - widok statystyk (F2): zakładki i wykresy w czasie.
 *
 * StatsTracker zbiera próbki co 30 s gry. StatsPanelWidget rysuje aktywną zakładkę:
 * liczby bieżące oraz wykresy z historii. Wykresy są robione
 * prostokątami (GuiRenderer nie ma linii w oknach), więc nie wymagają nowego potoku graficznego.
 */
#include "app/stats_panel.h"

#include "feature/gui/gui_graph.h"

#include "world/settlers_world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace settlers {

using Color = std::array<float, 4>;


StatsPanelWidget::StatsPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h,
                                   const StatsTracker& stats)
    : GuiWidget(parent), stats_(stats), x_(x), y_(y), w_(w), h_(h) {}

// Panel statystyk partii: liczby gracza obok liczb wroga i wykresy ich zmian w czasie.
void StatsPanelWidget::draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    if (!world_) return;
    const World& w = *world_;
    const FactionState& fs = w.factions[kPlayer];
    const FactionState& ef = w.factions[kEnemy];
    const engine3d::GuiTheme& t = theme();
    const int bx = winX + x_, by = winY + y_;
    const int W = w_, H = h_;
    const Color accent = t.accent, textC = t.text, dim = t.textDim;
    const Color red{1.0f, 0.45f, 0.35f, 1.0f}, green{0.45f, 1.0f, 0.55f, 1.0f};
    const Color blue{0.45f, 0.75f, 1.0f, 1.0f}, orange{1.0f, 0.7f, 0.3f, 1.0f}, purple{0.8f, 0.6f, 1.0f, 1.0f};

    auto px = [&](int x, int y, int ww, int hh, Color c) { r.addRectPx(bx + x, by + y, ww, hh, c, sw, sh); };
    auto tx = [&](const std::string& s, int x, int y, float scale, Color c) {
        textFn(s, float(bx + x), float(by + y), scale, c);
    };
    auto isCarrier = [](UnitState st) {
        return st == UnitState::GoToRoad || st == UnitState::CarrierWait || st == UnitState::CarrierWalk;
    };
    auto section = [&](const char* title) {
        px(0, 0, W, H, {0.075f, 0.065f, 0.05f, 0.97f});
        px(0, 0, W, 2, t.controlBorder);
        tx(title, 14, 25, 0.68f, accent);
        px(14, 34, W - 28, 1, {0.32f, 0.26f, 0.16f, 1.0f});
    };

    // Bieżące liczby jednostek.
    int settlers = 0, swordsmen = 0, archers = 0, idleSettlers = 0, workers = 0, carriers = 0;
    int enemySettlers = 0, enemyArmyNow = 0;
    for (const auto& u : w.units) {
        if (!u.alive) continue;
        if (u.faction == kPlayer) {
            if (u.type == UnitType::Settler) {
                ++settlers;
                if (u.state == UnitState::Idle) ++idleSettlers;
                if (isCarrier(u.state)) ++carriers;
                else if (u.state == UnitState::GoToWork || u.state == UnitState::WorkWait ||
                         u.state == UnitState::GoGather || u.state == UnitState::Gathering ||
                         u.state == UnitState::ReturnHome || u.state == UnitState::GoBuild ||
                         u.state == UnitState::Building) ++workers;
            } else if (u.type == UnitType::Swordsman) ++swordsmen;
            else if (u.type == UnitType::Archer) ++archers;
        } else {
            if (u.type == UnitType::Settler) ++enemySettlers;
            else ++enemyArmyNow;
        }
    }
    const int armyNow = swordsmen + archers;

    // Bieżące budynki gracza i wroga.
    std::array<int, kBuildingTypeCount> built{}, inProgress{};
    int builtTotal = 0, progressTotal = 0, enemyBuilt = 0;
    for (const auto& b : w.buildings) {
        if (!b.alive) continue;
        if (b.faction == kEnemy) {
            if (b.constructed) ++enemyBuilt;
            continue;
        }
        if (b.faction != kPlayer) continue;
        if (b.constructed) {
            ++built[static_cast<size_t>(b.type)];
            ++builtTotal;
        } else {
            ++inProgress[static_cast<size_t>(b.type)];
            ++progressTotal;
        }
    }

    const std::deque<StatsSample>& hist = stats_.samples();
    auto valuesOf = [&](const std::function<float(const StatsSample&)>& get) {
        std::vector<float> out;
        out.reserve(hist.size());
        for (const auto& sample : hist) out.push_back(get(sample));
        return out;
    };
    auto graph = [&](int gx, int gy, int gw, int gh, const char* title, std::vector<engine3d::GuiGraph::Series> series) {
        engine3d::GuiGraph widget;
        widget.setTitle(title);
        if (!hist.empty()) {
            char left[32], right[32];
            std::snprintf(left, sizeof(left), "%.1f min", hist.front().time / 60.0f);
            std::snprintf(right, sizeof(right), "%.1f min", hist.back().time / 60.0f);
            widget.setXLabels(left, right);
        }
        widget.setSeries(std::move(series));
        widget.draw(r, textFn, bx + gx, by + gy, gw, gh, sw, sh);
    };

    char buf[160];
    switch (tab_) {
    case 0: {   // Ludność
        section("LUDNOŚĆ I PRACA");
        std::snprintf(buf, sizeof(buf), "Ludność: %d / %d", fs.population, fs.popCap);
        tx(buf, 16, 60, 0.6f, textC);
        std::snprintf(buf, sizeof(buf), "Osadnicy: %d", settlers);
        tx(buf, 16, 86, 0.52f, textC);
        std::snprintf(buf, sizeof(buf), "Wolni osadnicy: %d", idleSettlers);
        tx(buf, 16, 110, 0.52f, dim);
        std::snprintf(buf, sizeof(buf), "Pracownicy warsztatów: %d", workers);
        tx(buf, 16, 134, 0.52f, dim);
        std::snprintf(buf, sizeof(buf), "Tragarze: %d", carriers);
        tx(buf, 16, 158, 0.52f, dim);
        std::snprintf(buf, sizeof(buf), "Wojsko: %d (miecze %d, łuki %d)", armyNow, swordsmen, archers);
        tx(buf, 360, 60, 0.52f, textC);
        std::snprintf(buf, sizeof(buf), "Wróg: ludność %d, wojsko %d", ef.population, enemyArmyNow);
        tx(buf, 360, 86, 0.52f, dim);
        std::snprintf(buf, sizeof(buf), "Zabici wroga: %d   Straty: %d", fs.enemiesKilled, fs.unitsLost);
        tx(buf, 360, 110, 0.48f, dim);
        graph(14, 182, W - 28, H - 196, "Ludność i wojsko w czasie", {
            {"ludność", accent, valuesOf([](const StatsSample& s) { return float(s.population); })},
            {"limit", dim, valuesOf([](const StatsSample& s) { return float(s.popCap); })},
            {"osadnicy", green, valuesOf([](const StatsSample& s) { return float(s.settlers); })},
            {"wojsko", red, valuesOf([](const StatsSample& s) { return float(s.swordsmen + s.archers); })},
        });
        break;
    }
    case 1: {   // Budynki
        section("BUDYNKI");
        std::snprintf(buf, sizeof(buf), "Zbudowane: %d   W budowie: %d   Razem: %d   Wróg zbudowane: %d",
                      builtTotal, progressTotal, builtTotal + progressTotal, enemyBuilt);
        tx(buf, 16, 58, 0.5f, textC);
        const int colW = (W - 28) / 4;
        for (int i = 0; i < kBuildingTypeCount; ++i) {
            const int slot = i;   // stała kolejność typów: czytelne kolumny
            const int col = slot % 4, row = slot / 4;
            std::snprintf(buf, sizeof(buf), "%s: %d%s", buildingDef(static_cast<BuildingType>(i)).name, built[i],
                          inProgress[i] > 0 ? (" (+" + std::to_string(inProgress[i]) + ")").c_str() : "");
            tx(buf, 16 + col * colW, 88 + row * 22, 0.44f, built[i] > 0 ? textC : dim);
        }
        graph(14, 210, W - 28, H - 224, "Budynki w czasie", {
            {"zbudowane", accent, valuesOf([](const StatsSample& s) { return float(s.built); })},
            {"w budowie", orange, valuesOf([](const StatsSample& s) { return float(s.inProgress); })},
            {"wróg", red, valuesOf([](const StatsSample& s) { return float(s.enemyBuilt); })},
        });
        break;
    }
    case 2: {   // Gospodarka
        section("GOSPODARKA");
        std::snprintf(buf, sizeof(buf), "Towary: %d   Magazyny: łącznie %d", fs.res.total(), fs.res.total() + ef.res.total());
        tx(buf, 16, 58, 0.5f, textC);
        const int colW = (W - 28) / 2;
        int slot = 0;
        for (int g = 1; g <= kGoodTypeCount; ++g) {
            const CarryType type = static_cast<CarryType>(g);
            const int col = slot % 2, row = slot / 2;
            std::snprintf(buf, sizeof(buf), "%-9s %d", goodName(type), fs.res[type]);
            tx(buf, 16 + col * colW, 86 + row * 22, 0.46f, textC);
            ++slot;
        }
        graph(14, 250, W - 28, H - 264, "Surowce w czasie", {
            {"żywność", green, valuesOf([](const StatsSample& s) { return float(s.food); })},
            {"drewno", orange, valuesOf([](const StatsSample& s) { return float(s.wood); })},
            {"kamień", dim, valuesOf([](const StatsSample& s) { return float(s.stone); })},
            {"deski", blue, valuesOf([](const StatsSample& s) { return float(s.planks); })},
            {"broń", red, valuesOf([](const StatsSample& s) { return float(s.weapons); })},
        });
        break;
    }
    default: {   // Wojsko
        section("WOJSKO");
        std::snprintf(buf, sizeof(buf), "Miecznicy: %d   Łucznicy: %d   Razem: %d", swordsmen, archers, armyNow);
        tx(buf, 16, 60, 0.55f, textC);
        std::snprintf(buf, sizeof(buf), "Wróg: armia %d (osadnicy %d)", enemyArmyNow, enemySettlers);
        tx(buf, 16, 86, 0.52f, dim);
        std::snprintf(buf, sizeof(buf), "Zabici wroga: %d", fs.enemiesKilled);
        tx(buf, 360, 60, 0.5f, green);
        std::snprintf(buf, sizeof(buf), "Straty własne: %d", fs.unitsLost);
        tx(buf, 360, 84, 0.5f, red);
        std::snprintf(buf, sizeof(buf), "Zniszczone budynki wroga: %d", fs.buildingsDestroyed);
        tx(buf, 360, 108, 0.48f, dim);
        std::snprintf(buf, sizeof(buf), "Zdobyte wieże: %d", fs.towersCaptured);
        tx(buf, 360, 132, 0.48f, dim);
        graph(14, 182, W - 28, H - 196, "Armie w czasie", {
            {"nasza armia", accent, valuesOf([](const StatsSample& s) { return float(s.swordsmen + s.archers); })},
            {"armia wroga", red, valuesOf([](const StatsSample& s) { return float(s.enemyArmy); })},
            {"ludność wroga", purple, valuesOf([](const StatsSample& s) { return float(s.enemyPopulation); })},
        });
        break;
    }
    }
}


} // namespace settlers
