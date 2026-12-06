/**
 * app_economy.cpp - okno Gospodarka (I) na zakładkach.
 *
 * Każda zakładka pokazuje wyłącznie rzeczy potrzebne do zarządzania ekonomią:
 *  - Towary: limity zapasu (przyciski -/+),
 *  - Magazyny: zapełnienie i zawartość,
 *  - Transport: liczba tragarzy, zajętość, kolejki zleceń,
 *  - Warsztaty: braki pracowników, dróg i przestoje produkcji.
 */
#include "app/settlers_app.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace settlers {

namespace {
using Color = std::array<float, 4>;

struct StockHit {
    int x = 0, y = 0;
    CarryType good = CarryType::None;
    int delta = 0;
};

constexpr int kStockX = 16;
constexpr int kStockRow0 = 84;
constexpr int kStockRowStep = 22;
constexpr int kStockColGap = 334;
constexpr int kStockMinusOff = 246;
constexpr int kStockPlusOff = 300;
constexpr int kStockButtonSize = 18;

// Pozycje przycisków limitów są wspólne dla rysowania i obsługi kliknięć.
void stockHits(int width, std::vector<StockHit>& out) {
    out.clear();
    const int rows = (kGoodTypeCount + 1) / 2;
    for (int t = 1; t <= kGoodTypeCount; ++t) {
        const int col = (t - 1) / rows, row = (t - 1) % rows;
        const int gx = kStockX + col * kStockColGap;
        const int ry = kStockRow0 + row * kStockRowStep;
        (void)width;
        out.push_back({gx + kStockMinusOff, ry - 14, static_cast<CarryType>(t), -1});
        out.push_back({gx + kStockPlusOff, ry - 14, static_cast<CarryType>(t), +1});
    }
}

struct CarrierHit { int x, y, w, h; int action; };   // action: -1/+1, 2 = auto
// Prostokąty kliknięć w karcie tragarzy panelu ekonomii (-1 / +1 do docelowej liczby, przełącznik "automatycznie").
void carrierHits(int height, std::vector<CarrierHit>& out) {
    out.clear();
    const int y = height - 56;
    out.push_back({16, y, 34, 30, -1});
    out.push_back({56, y, 34, 30, +1});
    out.push_back({104, y, 150, 30, 2});
}
} // namespace

EconomyPanelWidget::EconomyPanelWidget(engine3d::GuiWindow* parent, const std::string& name, int x, int y, int w, int h,
                                       SettlersApp& app)
    : GuiWidget(parent), app_(app), x_(x), y_(y), w_(w), h_(h) {}

// Kliknięcia w panelu ekonomii: karta zapasów - zmiana limitów towarów, karta tragarzy - liczba i tryb automatyczny.
void EconomyPanelWidget::update(int mx, int my, bool leftClicked, bool, int) {
    if (!app_.world_ || app_.spectator_) return;
    const int lx = mx - x_, ly = my - y_;
    if (app_.economyTab_ == 0) {
        std::vector<StockHit> hits;
        stockHits(w_, hits);
        if (leftClicked) {
            for (const auto& hit : hits) {
                if (lx >= hit.x && lx <= hit.x + kStockButtonSize && ly >= hit.y &&
                    ly <= hit.y + kStockButtonSize) {
                    app_.changeStockLimit(hit.good, hit.delta);
                    app_.sfx("ui_click", 0.5f);
                    return;
                }
            }
        }
    } else if (app_.economyTab_ == 2) {
        std::vector<CarrierHit> hits;
        carrierHits(h_, hits);
        if (leftClicked) {
            for (const auto& hit : hits) {
                if (lx >= hit.x && lx <= hit.x + hit.w && ly >= hit.y && ly <= hit.y + hit.h) {
                    if (hit.action == 2) app_.toggleCarrierAuto();
                    else app_.changeCarriers(hit.action);
                    app_.sfx("ui_click", 0.5f);
                    return;
                }
            }
        }
    }
}

// Rysuje bieżącą kartę panelu ekonomii: zapasy z limitami albo tragarzy i transport.
void EconomyPanelWidget::draw(engine3d::GuiRenderer& r, engine3d::TextDrawFn textFn, int winX, int winY, float sw,
                              float sh) const {
    if (!app_.world_) return;
    const World& w = *app_.world_;
    const FactionState& fs = w.factions[kPlayer];
    const GuiTheme& t = theme();
    const int bx = winX + x_, by = winY + y_;
    const int W = w_, H = h_;
    const Color accent = t.accent, body = t.text, dim = t.textDim;
    const Color warn{1.0f, 0.6f, 0.4f, 1.0f};
    const int mouseX = app_.gui_->mouseX(), mouseY = app_.gui_->mouseY();

    auto px = [&](int x, int y, int ww, int hh, Color c) { r.addRectPx(bx + x, by + y, ww, hh, c, sw, sh); };
    auto tx = [&](const std::string& s, int x, int y, float scale, Color c) {
        textFn(s, float(bx + x), float(by + y), scale, c);
    };
    auto section = [&](const char* title) {
        px(0, 0, W, H, {0.075f, 0.065f, 0.05f, 0.97f});
        px(0, 0, W, 2, t.controlBorder);
        tx(title, 16, 26, 0.68f, accent);
        px(16, 35, W - 32, 1, {0.32f, 0.26f, 0.16f, 1.0f});
    };
    auto button = [&](int x, int y, int ww, int hh, const std::string& label, bool active) {
        const bool hover = mouseX >= bx + x && mouseX <= bx + x + ww && mouseY >= by + y && mouseY <= by + y + hh;
        px(x, y, ww, hh, t.controlBorder);
        px(x + 1, y + 1, ww - 2, hh - 2, hover ? t.controlHover : (active ? t.controlActive : t.controlBg));
        const float labelW = app_.gui_->measureText(label, 0.5f);
        const int labelX = x + static_cast<int>((static_cast<float>(ww) - labelW) * 0.5f);
        const int baseline = y + hh / 2 + 4;
        tx(label, labelX, baseline, 0.5f, active ? accent : body);
    };

    char buf[180];
    switch (app_.economyTab_) {
    case 0: {   // Towary i limity
        section("TOWARY, FLAGI I LIMITY ZAPASU");
        Resources onFlags, carried;
        for (const auto& fl : w.flags) {
            if (!fl.alive || fl.faction != kPlayer) continue;
            for (CarryType g : fl.goods) resourceRef(onFlags, g) += 1;
        }
        for (const auto& u : w.units) {
            if (!u.alive || u.faction != kPlayer || u.carry == CarryType::None) continue;
            const bool carrier = u.state == UnitState::CarrierWalk;
            resourceRef(carried, u.carry) += carrier ? u.carryCount : kGoodsPerTrip;
        }
        const Resources& stored = fs.res;
        for (int col = 0; col < 2; ++col) {
            const int gx = kStockX + col * kStockColGap;
            tx("Towar", gx, 62, 0.44f, dim);
            tx("magazyn", gx + 92, 62, 0.44f, dim);
            tx("flagi", gx + 154, 62, 0.44f, dim);
            tx("w drodze", gx + 204, 62, 0.44f, dim);
            tx("limit", gx + 256, 62, 0.44f, dim);
        }
        std::vector<StockHit> hits;
        stockHits(W, hits);
        const int rows = (kGoodTypeCount + 1) / 2;
        for (int t = 1; t <= kGoodTypeCount; ++t) {
            const auto g = static_cast<CarryType>(t);
            const int col = (t - 1) / rows, row = (t - 1) % rows;
            const int gx = kStockX + col * kStockColGap;
            const int ry = kStockRow0 + row * kStockRowStep;
            px(gx, ry - 10, 9, 9, goodColor(g));
            tx(goodName(g), gx + 14, ry, 0.48f, body);
            tx(std::to_string(stored[g]), gx + 92, ry, 0.48f, {0.7f, 1.0f, 0.7f, 1.0f});
            tx(std::to_string(onFlags[g]), gx + 154, ry, 0.48f, body);
            tx(std::to_string(carried[g]), gx + 204, ry, 0.48f, body);
            const int lim = fs.stockLimit[t];
            const bool reached = lim < kNoStockLimit && stored[g] >= lim;
            const StockHit* minus = nullptr;
            const StockHit* plus = nullptr;
            for (const auto& hit : hits) {
                if (hit.good != g) continue;
                if (hit.delta < 0) minus = &hit;
                else plus = &hit;
            }
            if (minus) {
                button(minus->x, minus->y, kStockButtonSize, kStockButtonSize, "-", false);
                button(plus->x, plus->y, kStockButtonSize, kStockButtonSize, "+", false);
            }
            tx(lim >= kNoStockLimit ? "bez" : std::to_string(lim), gx + 282, ry, 0.46f,
               reached ? Color{1.0f, 0.85f, 0.4f, 1.0f} : body);
        }
        const int noteY = kStockRow0 + rows * kStockRowStep + 10;
        tx("Wydawać można tylko towary z magazynów i flag. Powyżej limitu tragarze nie wnoszą towaru do magazynu -",
           16, noteY, 0.42f, dim);
        tx("zostaje na fladze warsztatu i idzie prosto do odbiorców (magazyny nie zapychają się jednym towarem).",
           16, noteY + 18, 0.42f, dim);
        tx("I - zamknij okno", 16, H - 12, 0.42f, dim);
        break;
    }
    case 1: {   // Magazyny
        section("MAGAZYNY");
        std::snprintf(buf, sizeof(buf), "Zapełnienie: %d / %d", w.storageUsedOf(kPlayer), w.storageCapacityOf(kPlayer));
        tx(buf, 16, 60, 0.55f, body);
        int ly = 92, listed = 0;
        for (const auto& b : w.buildings) {
            if (!b.alive || b.faction != kPlayer || storageCapacity(b.type) <= 0) continue;
            if (ly > H - 40) { tx("...", 16, ly, 0.5f, dim); break; }
            const int cap = storageCapacity(b.type);
            tx(buildingDef(b.type).name, 24, ly, 0.5f, b.constructed ? body : dim);
            if (!b.constructed) {
                tx("w budowie", 200, ly, 0.46f, dim);
            } else {
                const float frac = std::clamp(static_cast<float>(b.stock.total()) / static_cast<float>(cap), 0.0f, 1.0f);
                px(210, ly - 11, 250, 11, {0.0f, 0.0f, 0.0f, 0.8f});
                px(211, ly - 10, static_cast<int>(248.0f * frac), 9,
                   frac >= 1.0f ? Color{1.0f, 0.4f, 0.3f, 1.0f} : Color{0.45f, 0.75f, 1.0f, 1.0f});
                tx(std::to_string(b.stock.total()) + "/" + std::to_string(cap), 470, ly, 0.46f, body);
                tx(app_.stockSummary(b.stock, 3), 24, ly + 17, 0.42f, dim);
                ly += 17;
            }
            ly += 24;
            if (++listed >= 20) break;
        }
        break;
    }
    case 2: {   // Transport
        section("TRANSPORT I TRAGARZE");
        const TransportStats ts = w.transportStats(kPlayer);
        int roadCount = 0;
        for (const auto& r : w.roads) roadCount += (r.alive && r.faction == kPlayer) ? 1 : 0;
        std::snprintf(buf, sizeof(buf), "Tragarze: %d (cel %d, %s)   zajęci: %d   wolni: %d",
                      ts.carriers, ts.target, fs.carrierAuto ? "auto" : "ręcznie", ts.busy, ts.carriers - ts.busy);
        tx(buf, 16, 60, 0.52f, body);
        std::snprintf(buf, sizeof(buf), "Odcinki dróg: %d   towary czekające: %d   dostawy w kolejce: %d   bez towaru: %d",
                      roadCount, ts.goodsWaiting, ts.ordersWaiting, ts.ordersUnfunded);
        tx(buf, 16, 84, 0.46f, dim);
        if (ts.carriers < ts.target) {
            tx("Brakuje wolnych osadników na tragarzy - zbuduj Dom", 16, 116, 0.46f, warn);
        } else if (ts.busy == ts.carriers && ts.goodsWaiting + ts.ordersWaiting > ts.carriers) {
            tx("Wszyscy tragarze zajęci, a towary czekają - dodaj tragarzy (+)", 16, 116, 0.46f, warn);
        }
        tx("Liczba tragarzy:", 16, H - 70, 0.48f, dim);
        std::vector<CarrierHit> hits;
        carrierHits(H, hits);
        button(hits[0].x, hits[0].y, hits[0].w, hits[0].h, "-", false);
        button(hits[1].x, hits[1].y, hits[1].w, hits[1].h, "+", false);
        button(hits[2].x, hits[2].y, hits[2].w, hits[2].h,
               fs.carrierAuto ? "Auto: tak" : "Auto: nie", fs.carrierAuto);
        tx("Auto dobiera liczbę tragarzy do potrzeb transportu.", 16, H - 16, 0.42f, dim);
        break;
    }
    default: {   // Warsztaty
        section("WARSZTATY");
        int producers = 0, blocked = 0, unconnected = 0, noWorker = 0;
        for (const auto& b : w.buildings) {
            if (!b.alive || b.faction != kPlayer || !b.constructed || !producesGoods(b.type)) continue;
            ++producers;
            if (!w.flagConnected(b.flag)) ++unconnected;
            else if (b.outputBlocked) ++blocked;
            if (buildingDef(b.type).needsWorker && b.worker < 0) ++noWorker;
        }
        std::snprintf(buf, sizeof(buf), "Warsztaty: %d   bez drogi: %d   wstrzymane: %d   bez pracownika: %d",
                      producers, unconnected, blocked, noWorker);
        tx(buf, 16, 60, 0.5f, (unconnected + blocked + noWorker) > 0 ? warn : body);
        int ly = 96, listed = 0;
        for (const auto& b : w.buildings) {
            if (!b.alive || b.faction != kPlayer || !b.constructed || !producesGoods(b.type)) continue;
            if (ly > H - 30) { tx("...", 16, ly, 0.5f, dim); break; }
            const bool connected = w.flagConnected(b.flag);
            const bool worker = !buildingDef(b.type).needsWorker || b.worker >= 0;
            Color c = body;
            std::string status = "pracuje";
            if (!connected) { status = "brak drogi"; c = warn; }
            else if (!worker) { status = "brak pracownika"; c = warn; }
            else if (b.outputBlocked) { status = "flaga pełna - czeka na tragarzy"; c = warn; }
            std::snprintf(buf, sizeof(buf), "%-14s  %s", buildingDef(b.type).name, status.c_str());
            tx(buf, 24, ly, 0.46f, c);
            ly += 22;
            if (++listed >= 16) break;
        }
        tx("Wstrzymane warsztaty produkują dopiero po odebraniu towarów z flagi.", 16, H - 16, 0.42f, dim);
        break;
    }
    }
}

} // namespace settlers
