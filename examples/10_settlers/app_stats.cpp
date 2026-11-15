/**
 * app_stats.cpp - statystyki partii (F2): zakładki i wykresy w czasie.
 *
 * Próbki zbieramy co kilka sekund gry (ludność, wojsko, budynki, surowce). StatsPanelWidget
 * rysuje aktywną zakładkę: liczby bieżące oraz wykresy z historii. Wykresy są robione
 * prostokątami (GuiRenderer nie ma linii w oknach), więc nie wymagają nowego potoku graficznego.
 */
#include "settlers_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace settlers {

namespace {
using Color = std::array<float, 4>;

struct GraphSeries {
    const char* label;
    Color color;
    std::function<float(const StatsSample&)> value;
};

// Formatowanie liczby z jednostką do wykresu (oś Y).
void formatValue(char* buf, size_t size, float v) {
    if (v >= 1000.0f) std::snprintf(buf, size, "%.1fk", v / 1000.0f);
    else std::snprintf(buf, size, "%.0f", v);
}
} // namespace

StatsPanelWidget::StatsPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h, SettlersApp& app)
    : GuiWidget(parent), app_(app), x_(x), y_(y), w_(w), h_(h) {}

void StatsPanelWidget::draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw, float sh) const {
    if (!app_.world_) return;
    const World& w = *app_.world_;
    const FactionState& fs = w.factions[kPlayer];
    const FactionState& ef = w.factions[kEnemy];
    const GuiTheme& t = theme();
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

    const std::deque<StatsSample>& hist = app_.statsHistory_;
    const Color grid{0.25f, 0.22f, 0.16f, 1.0f};

    // Wykres liniowy z historii (legend u dołu, wartości osi Y po lewej).
    auto graph = [&](int gx, int gy, int gw, int gh, const char* title, const std::vector<GraphSeries>& series,
                     float fixedMax) {
        px(gx, gy, gw, gh, {0.055f, 0.045f, 0.032f, 0.98f});
        px(gx, gy, gw, 1, t.controlBorder);
        px(gx, gy + gh - 1, gw, 1, t.controlBorder);
        px(gx, gy, 1, gh, t.controlBorder);
        px(gx + gw - 1, gy, 1, gh, t.controlBorder);
        tx(title, gx + 8, gy + 18, 0.5f, accent);

        if (hist.size() < 2) {
            tx("Zbieram dane do wykresu...", gx + 12, gy + 44, 0.48f, dim);
            return;
        }

        float maxV = fixedMax;
        for (const auto& s : hist) {
            for (const auto& ser : series) maxV = std::max(maxV, ser.value(s));
        }
        maxV = std::max(1.0f, maxV * 1.12f);

        const int plotX = gx + 44, plotY = gy + 28, plotW = gw - 58, plotH = gh - 62;
        for (int i = 0; i <= 4; ++i) {
            const int y = plotY + plotH * i / 4;
            px(plotX, y, plotW, 1, grid);
            char buf[32];
            formatValue(buf, sizeof(buf), maxV * (1.0f - static_cast<float>(i) / 4.0f));
            tx(buf, gx + 3, y + 4, 0.4f, dim);
        }

        const float t0 = hist.front().time, t1 = hist.back().time;
        const float span = std::max(0.001f, t1 - t0);
        auto line = [&](int x0, int y0, int x1, int y1, Color c) {
            const int dx = std::abs(x1 - x0), dy = std::abs(y1 - y0);
            const int steps = std::max(dx, dy);
            if (steps <= 0) { px(x0, y0, 2, 2, c); return; }
            for (int i = 0; i <= steps; i += 2) {
                px(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, 2, 2, c);
            }
        };

        for (const auto& ser : series) {
            bool first = true;
            int prevX = 0, prevY = 0;
            for (const auto& s : hist) {
                const int x = plotX + static_cast<int>((s.time - t0) / span * static_cast<float>(plotW));
                const int y = plotY + plotH - static_cast<int>(ser.value(s) / maxV * static_cast<float>(plotH));
                if (first) { first = false; px(x, y, 2, 2, ser.color); }
                else line(prevX, prevY, x, y, ser.color);
                prevX = x;
                prevY = y;
            }
        }

        char timeBuf[64];
        std::snprintf(timeBuf, sizeof(timeBuf), "%.1f min", t0 / 60.0f);
        tx(timeBuf, plotX, plotY + plotH + 15, 0.38f, dim);
        std::snprintf(timeBuf, sizeof(timeBuf), "%.1f min", t1 / 60.0f);
        tx(timeBuf, plotX + plotW - 44, plotY + plotH + 15, 0.38f, dim);

        int lx = gx + 8;
        for (const auto& ser : series) {
            px(lx, gy + gh - 16, 9, 9, ser.color);
            tx(ser.label, lx + 13, gy + gh - 8, 0.4f, textC);
            lx += 13 + static_cast<int>(std::string(ser.label).size()) * 7 + 16;
        }
    };

    char buf[160];
    switch (app_.statsTab_) {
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
            {"ludność", accent, [](const StatsSample& s) { return float(s.population); }},
            {"limit", dim, [](const StatsSample& s) { return float(s.popCap); }},
            {"osadnicy", green, [](const StatsSample& s) { return float(s.settlers); }},
            {"wojsko", red, [](const StatsSample& s) { return float(s.swordsmen + s.archers); }},
        }, 0.0f);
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
            {"zbudowane", accent, [](const StatsSample& s) { return float(s.built); }},
            {"w budowie", orange, [](const StatsSample& s) { return float(s.inProgress); }},
            {"wróg", red, [](const StatsSample& s) { return float(s.enemyBuilt); }},
        }, 0.0f);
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
            {"żywność", green, [](const StatsSample& s) { return float(s.food); }},
            {"drewno", orange, [](const StatsSample& s) { return float(s.wood); }},
            {"kamień", dim, [](const StatsSample& s) { return float(s.stone); }},
            {"deski", blue, [](const StatsSample& s) { return float(s.planks); }},
            {"broń", red, [](const StatsSample& s) { return float(s.weapons); }},
        }, 0.0f);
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
            {"nasza armia", accent, [](const StatsSample& s) { return float(s.swordsmen + s.archers); }},
            {"armia wroga", red, [](const StatsSample& s) { return float(s.enemyArmy); }},
            {"ludność wroga", purple, [](const StatsSample& s) { return float(s.enemyPopulation); }},
        }, 0.0f);
        break;
    }
    }
}

// =====================================================================================
// Historia próbek
// =====================================================================================

void SettlersApp::resetStatsHistory() {
    statsHistory_.clear();
    if (world_) updateStatsHistory();
}

void SettlersApp::updateStatsHistory() {
    if (!world_) return;
    constexpr float kSampleInterval = 30.0f;   // sekundy czasu gry - cała historia partii
    if (!statsHistory_.empty() && world_->gameTime - statsHistory_.back().time < kSampleInterval) return;

    StatsSample s;
    s.time = world_->gameTime;
    const FactionState& fs = world_->factions[kPlayer];
    const FactionState& ef = world_->factions[kEnemy];
    s.population = fs.population;
    s.popCap = fs.popCap;
    for (const auto& u : world_->units) {
        if (!u.alive) continue;
        if (u.faction == kPlayer) {
            if (u.type == UnitType::Settler) {
                ++s.settlers;
                if (u.state == UnitState::Idle) ++s.idleSettlers;
                else if (u.state == UnitState::GoToRoad || u.state == UnitState::CarrierWait ||
                         u.state == UnitState::CarrierWalk) ++s.carriers;
                else ++s.workers;
            } else if (u.type == UnitType::Swordsman) ++s.swordsmen;
            else if (u.type == UnitType::Archer) ++s.archers;
        } else {
            ++s.enemyPopulation;
            if (u.type != UnitType::Settler) ++s.enemyArmy;
        }
    }
    for (const auto& b : world_->buildings) {
        if (!b.alive) continue;
        if (b.faction == kPlayer) {
            ++s.buildings;
            if (b.constructed) ++s.built;
            else ++s.inProgress;
        } else if (b.faction == kEnemy && b.constructed) {
            ++s.enemyBuilt;
        }
    }
    s.food = fs.res.food();
    s.wood = fs.res[CarryType::Wood];
    s.stone = fs.res[CarryType::Stone];
    s.planks = fs.res[CarryType::Planks];
    s.weapons = fs.res[CarryType::Weapons];
    s.enemiesKilled = fs.enemiesKilled;
    s.unitsLost = fs.unitsLost;
    s.buildingsDestroyed = fs.buildingsDestroyed;
    s.towersCaptured = fs.towersCaptured;

    statsHistory_.push_back(s);   // bez limitu: zapisujemy całą historię gry
}

} // namespace settlers
