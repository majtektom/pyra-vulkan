// HUD i okna: pasek budowy z kategoriami (GuiToolbar), górny pasek, karta budynku, technologie, gospodarka,
// komunikaty, pomoc, podgląd drogi, menu główne i pauza (okna GUI), Ustawienia (GameSettingsWindow).
#include "app/app_internal.h"

#include "feature/gui/gui_pixel_icon.h"

namespace imperium {

namespace {

using B = BuildingType;

// Kategorie paska budowy.
struct Category {
    const char* name;
    std::vector<B> types;
};
// Kategorie paska budowy i ich budynki (kolejność przycisków).
const std::vector<Category>& categories() {
    static const std::vector<Category> c = {
        {"Mieszkańcy", {B::Hut, B::Well, B::Market, B::Campfire, B::Shrine, B::Temple, B::Bathhouse, B::Tavern, B::Townhouse}},
        {"Surowce", {B::Woodcutter, B::Forester, B::Quarry, B::Fisher, B::Hunter, B::ClayPit, B::BronzeMine, B::IronMine, B::SandPit}},
        {"Rzemiosło", {B::Sawmill, B::Tanner, B::CharcoalKiln, B::BronzeFoundry, B::Bronzesmith, B::Brickworks, B::IronSmelter,
                       B::Toolsmith, B::Armorer, B::AshKiln, B::Glassworks}},
        {"Rolnictwo", {B::WheatFarm, B::BarleyFarm, B::HopFarm, B::FlaxFarm, B::SheepFarm, B::Mill, B::Bakery, B::Brewery,
                       B::Spinnery, B::Tailor, B::LinenWeaver}},
        {"Nauka i państwo", {B::Scriptorium, B::Library, B::PaperMill, B::BookScriptorium, B::Watchtower, B::Warehouse,
                             B::StoneCircle, B::University}},
    };
    return c;
}

constexpr int kCategoryIdBase = 1000;
constexpr int kRoadId = 2000;   // przycisk "Droga" (jak klawisz T)
constexpr int kFlagId = 2001;   // przycisk "Flaga" (stawia flagę na kliknięciu)
constexpr float kSideWindowWidth = 584.0f;   // miejsce okna po prawej (statystyki, gospodarka) z marginesami

// Ikona pixel-art budynku: kształt z rodzaju (dom, warsztat, farma, wieża, pomnik), kolor dachu z epoki.
PixelIcon iconFor(B t) {
    const BuildingDef& d = buildingDef(t);
    const char roof = d.epoch >= 2 ? 'R' : 'Y';
    auto rowsHouse = [&](char wall, char extra) {
        std::string r1 = "    ";
        r1 += roof;
        r1 += roof;
        r1 += "    ";
        return std::vector<std::string>{r1,
                                        std::string("   ") + roof + roof + roof + roof + "   ",
                                        std::string("  ") + roof + roof + roof + roof + roof + roof + "  ",
                                        std::string(" ") + roof + roof + roof + roof + roof + roof + roof + roof + " ",
                                        std::string("  ") + wall + wall + wall + wall + wall + wall + "  ",
                                        std::string("  ") + wall + "K" + wall + wall + "K" + wall + "  ",
                                        std::string("  ") + wall + wall + "DD" + wall + wall + "  ",
                                        std::string("  ") + wall + wall + "DD" + wall + wall + "  ",
                                        std::string("TTTTTTTTTT"),
                                        std::string(" ") + extra + extra + "       "};
    };
    switch (d.kind) {
    case BuildingKind::Farm: return {rowsHouse('B', 'Y')};
    case BuildingKind::Watchtower:
        return {{"   RRRR   ", "  RRRRRR  ", "   SSSS   ", "   SKKS   ", "   SSSS   ", "   SSSS   ", "   SSSS   ", "   SDDS   ",
                 "TTTTTTTTTT"}};
    case BuildingKind::Monument:
        return {{"          ", " S  S  S  ", " S  S  S  ", " S  S  S  ", " SSSSSSS  ", " S  S  S  ", "TTTTTTTTTT"}};
    case BuildingKind::Service:
        return {{"    FF    ", "   FFFF   ", "  SSSSSS  ", "  S FF S  ", "  SSSSSS  ", "TTTTTTTTTT"}};
    case BuildingKind::Gatherer:
    case BuildingKind::Planter:
    case BuildingKind::SiteProducer: return {rowsHouse('B', 'G')};
    case BuildingKind::Library: return {rowsHouse('S', 'W')};
    default: return {rowsHouse(d.epoch >= 2 ? 'W' : 'B', 'S')};
    }
}

// Opis kosztu "6 desek, 4 kamienia" (żetony karty).
std::vector<GuiCard::Chip> costChips(const World& w, B t) {
    std::vector<GuiCard::Chip> chips;
    const GoodCounts& c = buildingDef(t).cost;
    for (int g = 1; g < kGoodCount; ++g) {
        if (c.v[g] <= 0) continue;
        const auto& col = goodDef(static_cast<Good>(g)).color;
        chips.push_back({{col[0], col[1], col[2], 1.0f}, std::to_string(c.v[g]) + " " + std::string(goodDef(static_cast<Good>(g)).name),
                         w.storedGood(kPlayer, static_cast<Good>(g)) >= c.v[g]});
    }
    return chips;
}

// Opis receptury budynku do karty ("Kłody -> Deski").
std::string recipeText(B t) {
    const Recipe& r = buildingDef(t).recipe;
    std::string s;
    for (size_t i = 0; i < r.inputs.size(); ++i) s += (i ? " + " : "") + std::string(goodDef(r.inputs[i].first).name);
    if (!r.outputs.empty()) s += (s.empty() ? "" : " -> ");
    for (size_t i = 0; i < r.outputs.size(); ++i) s += (i ? " + " : "") + std::string(goodDef(r.outputs[i].first).name);
    return s;
}

} // namespace

// Okna GUI (menu, pauza, ustawienia) i pasek budowy. Okna istnieją cały czas - tryby tylko je pokazują.
void ImperiumApp::setupGui() {
    gui_ = std::make_shared<GuiMgr>();
    gui_->useEngineText(engine_);
    renderer_->addFeature(gui_);
    auto button = [](GuiWindow* w, const std::string& name, int y, const std::string& text, std::function<void()> fn) {
        auto* b = new GuiButton(w, name, 10, y, 260, 36);
        b->setText(text);
        b->setOnClick(std::move(fn));
    };
    menuWindow_ = gui_->addWindow("Imperium Przekładni", 560, 240, 300, 300);
    button(menuWindow_, "new", 20, "Nowa gra", [this]() {
        if (gameStarted_) newGame(static_cast<uint32_t>(SDL_GetTicks()));
        gameStarted_ = true;
        speed_ = 1;
        setMode(Mode::Game);
    });
    button(menuWindow_, "continue", 70, "Wczytaj grę (F8)", [this]() {
        if (loadGame("save/imperium_save.json")) {
            gameStarted_ = true;
            setMode(Mode::Game);
        }
    });
    button(menuWindow_, "settings", 120, "Ustawienia", [this]() {
        menuWindow_->setVisible(false);
        openSettings();
    });
    button(menuWindow_, "quit", 170, "Wyjście", [this]() { engine_.requestQuit(); });

    pauseWindow_ = gui_->addWindow("Pauza", 560, 240, 300, 260);
    button(pauseWindow_, "resume", 20, "Wróć do gry", [this]() { setMode(Mode::Game); });
    button(pauseWindow_, "save", 70, "Zapisz grę (F5)", [this]() { saveGame("save/imperium_save.json"); });
    button(pauseWindow_, "settings", 120, "Ustawienia", [this]() {
        pauseWindow_->setVisible(false);
        openSettings();
    });
    button(pauseWindow_, "menu", 170, "Menu główne", [this]() { setMode(Mode::Menu); });

    settingsWindow_ = std::make_unique<GameSettingsWindow>(*gui_, engine_, settings_);
    settingsWindow_->onBack = [this]() {
        saveSettings();
        settingsWindow_->window()->setVisible(false);
        setMode(mode_ == Mode::Pause ? Mode::Pause : (gameStarted_ ? Mode::Pause : Mode::Menu));
    };
    settingsWindow_->onMessage = [this](const std::string& text) { pushMessage(text); };
    setupBuildBar();
}

// Pokazuje okno ustawień z bieżącymi wartościami.
void ImperiumApp::openSettings() {
    settingsWindow_->sync();
    settingsWindow_->window()->setVisible(true);
    gui_->setActive(settingsWindow_->window()->name());
}

// Okna menu na środku ekranu (co klatkę - rozmiar okna gry może się zmienić).
void ImperiumApp::centerWindows() {
    const int w = static_cast<int>(renderer_->width()), h = static_cast<int>(renderer_->height());
    for (GuiWindow* win : {menuWindow_, pauseWindow_, settingsWindow_->window()}) {
        win->setPosition((w - win->width()) / 2, std::max(40, (h - win->height()) / 2));
    }
}

// Pasek budowy: grupa kategorii (przełącza zawartość) i budynki otwartej kategorii dostępne w tej epoce.
void ImperiumApp::setupBuildBar() {
    std::vector<GuiToolbar::Group> groups;
    GuiToolbar::Group cats{"Kategoria", {}};
    const char* catIcons[][7] = {
        {"   RR   ", "  RRRR  ", " RRRRRR ", "  WWWW  ", "  WDDW  ", "TTTTTTTT", ""},
        {"   GG   ", "  GGGG  ", " GGGGGG ", "   BB   ", "   BB   ", "TTTTTTTT", ""},
        {"  SSSS  ", "  S  S  ", " SSSSSS ", "   BB   ", "   BB   ", "TTTTTTTT", ""},
        {" Y Y Y  ", " Y Y Y  ", " Y Y Y  ", " G G G  ", "TTTTTTTT", "", ""},
        {"  WWWW  ", "  WKKW  ", "  WKKW  ", "  WWWW  ", "TTTTTTTT", "", ""},
    };
    const auto& cs = categories();
    for (size_t c = 0; c < cs.size(); ++c) {
        GuiToolbar::Item item;
        item.id = kCategoryIdBase + static_cast<int>(c);
        for (const char* r : catIcons[c]) {
            if (*r) item.icon.rows.push_back(r);
        }
        item.card.title = cs[c].name;
        item.card.lines = {{"Budynki tej kategorii pokażą się obok"}};
        item.active = static_cast<int>(c) == buildCategory_;
        cats.items.push_back(item);
    }
    groups.push_back(cats);
    // Drogi stawia gracz: przycisk Droga (T) - klik w flagę początkową, potem kolejne punkty; Flaga (F) - dzieli drogę.
    GuiToolbar::Group roads{"Drogi", {}};
    {
        GuiToolbar::Item road;
        road.id = kRoadId;
        road.hotkey = "T";
        road.icon.rows = {"      TT", "     TT ", "    TT  ", "   TT   ", "  TT    ", " TT     ", "TT      "};
        road.card.title = "Droga";
        road.card.lines = {{"Klik: flaga początkowa (albo zaznaczony budynek),"}, {"potem kolejne punkty drogi. PPM - koniec."},
                           {"Tragarze chodzą tylko po drogach."}};
        roads.items.push_back(road);
        GuiToolbar::Item flag;
        flag.id = kFlagId;
        flag.hotkey = "F";
        flag.icon.rows = {"  BFFF  ", "  BFFF  ", "  BFF   ", "  B     ", "  B     ", "  B     ", " TTT    "};
        flag.card.title = "Flaga";
        flag.card.lines = {{"Flaga na drodze dzieli ją na odcinki,"}, {"na wolnym polu - początek nowej drogi."}};
        roads.items.push_back(flag);
    }
    groups.push_back(roads);
    GuiToolbar::Group items{cs[static_cast<size_t>(buildCategory_)].name, {}};
    for (B t : cs[static_cast<size_t>(buildCategory_)].types) {
        const BuildingDef& d = buildingDef(t);   // budynki późniejszych epok też widać (wyszarzone) - wiadomo, co przyjdzie
        GuiToolbar::Item item;
        item.id = bi(t);
        item.icon = iconFor(t);
        item.card.title = std::string(d.name);
        const std::string recipe = recipeText(t);
        if (!recipe.empty()) item.card.lines.push_back({recipe});
        if (d.workers > 0) item.card.lines.push_back({"Robotnicy: " + std::to_string(d.workers) + (d.workerClass == 2 ? " (Mieszczanie)" : "")});
        if (d.kind == BuildingKind::House) item.card.lines.push_back({"Mieszka: " + std::to_string(d.capacity)});
        if (d.fieldPlots > 0) item.card.lines.push_back({"Poletka: do " + std::to_string(d.fieldPlots) + " (zaznacz farmę i P)"});
        item.card.chipsLabel = "Koszt:";
        items.items.push_back(item);
    }
    groups.push_back(items);
    buildBar_.setGroups(groups);
    GuiToolbar::Style st = buildBar_.style();
    st.slot = 50.0f;
    st.iconPixel = 4.0f;
    buildBar_.setStyle(st);
    shownEpoch_ = world_.factions[kPlayer].epoch;
}

// Stan przycisków paska: dostępność (technologia), koszt w kartach, aktywny przycisk.
void ImperiumApp::refreshBuildBar() {
    if (shownEpoch_ != world_.factions[kPlayer].epoch) setupBuildBar();
    if (GuiToolbar::Item* r = buildBar_.item(kRoadId)) r->active = roadMode_;
    if (GuiToolbar::Item* f = buildBar_.item(kFlagId)) f->active = flagMode_;
    for (const Category& c : categories()) {
        for (B t : c.types) {
            GuiToolbar::Item* item = buildBar_.item(bi(t));
            if (!item) continue;
            const bool available = world_.techAvailable(kPlayer, t) && t != B::Townhouse;
            item->enabled = available;
            item->active = placing_ && placeType_ == t;
            item->card.chips = costChips(world_, t);
            const Tech tech = techForBuilding(t);
            const int epoch = buildingDef(t).epoch;
            item->card.warning = t == B::Townhouse                              ? "Powstaje z awansu Chaty (Mieszczanie)"
                               : epoch > world_.factions[kPlayer].epoch       ? "Dostępne w Epoce " + std::string(epoch == 2 ? "II" : "III")
                               : available                                     ? ""
                                                                               : "Wymaga: " + std::string(tech != Tech::Count ? techDef(tech).name : "");
        }
    }
}

// Komunikat na górze ekranu (znika po kilku sekundach).
void ImperiumApp::pushMessage(const std::string& text, MsgKind kind) {
    if (text.empty()) return;
    hudMessages_.push_back({text, kind, realTime_});
    if (hudMessages_.size() > 6) hudMessages_.erase(hudMessages_.begin());
}

// Górny pasek: epoka, pora roku, ludność i miejsca, tragarze, najważniejsze zapasy, badanie, prędkość.
void ImperiumApp::drawTopBar() {
    const float w = static_cast<float>(renderer_->width());
    gui_->addOverlayRect(0, 0, w, 34, {0.1f, 0.075f, 0.05f, 0.88f}, 0.96f);
    const FactionState& fs = world_.factions[kPlayer];
    const int year = static_cast<int>(world_.gameTime / kYearSeconds) + 1;
    std::string s = "Epoka " + std::to_string(fs.epoch) + "  |  " + std::string(seasonName(world_.season())) + ", rok " +
                    std::to_string(year) + "  |  Ludność " + std::to_string(world_.population(kPlayer)) + "/" +
                    std::to_string(world_.housing(kPlayer));
    if (fs.epoch >= 2) s += " (Mieszczanie " + std::to_string(world_.populationOfClass(kPlayer, 2)) + ")";
    s += "  |  Tragarze " + std::to_string(world_.carrierCount(kPlayer));
    float x = 10.0f;
    gui_->addOverlayText(s, x, 23, 0.6f, {0.95f, 0.9f, 0.8f, 1.0f});
    x += engine_.measureText(s, 0.6f) + 24.0f;
    // Miejsce na towary kończy się przed napisem badania i przyciskami menu (zmierzone niżej - te same napisy).
    float menuW = 8.0f;
    for (const char* l : {"Technologie (R)", "Statystyki (G)", "Gospodarka (I)", "Pomoc (F1)", "Menu"}) menuW += engine_.measureText(l, 0.5f) + 24.0f;
    std::string rightText = speed_ == 0 ? "PAUZA" : "x" + std::to_string(speed_);
    if (fs.activeTech >= 0) {
        const Tech t = static_cast<Tech>(fs.activeTech);
        rightText = std::string(techDef(t).name) + " " + std::to_string(static_cast<int>(fs.techProgress[ti(t)])) + "/" +
                    std::to_string(techDef(t).cost) + "   " + rightText;
    } else {
        rightText = "Wybierz badanie (R)   " + rightText;
    }
    const float goodsLimit = w - menuW - engine_.measureText(rightText, 0.6f) - 30.0f;
    const Good shown[] = {Good::Planks, Good::Stone, Good::Logs, Good::Fish, Good::Meat, Good::Bronze, Good::Tablet, Good::Bread, Good::Tools};
    for (Good g : shown) {
        if (goodDef(g).epoch > fs.epoch) continue;
        if (x + 60.0f > goodsLimit) break;
        const auto& c = goodDef(g).color;
        gui_->addOverlayRect(x, 10, 12, 12, {c[0], c[1], c[2], 1.0f}, 0.95f);
        const std::string t = std::to_string(world_.storedGood(kPlayer, g));
        gui_->addOverlayText(t, x + 16, 23, 0.55f, {1, 1, 1, 1});
        x += 22.0f + engine_.measureText(t, 0.55f) + 10.0f;
    }
    std::string right = speed_ == 0 ? "PAUZA" : "x" + std::to_string(speed_);
    if (fs.activeTech >= 0) {
        const Tech t = static_cast<Tech>(fs.activeTech);
        right = std::string(techDef(t).name) + " " + std::to_string(static_cast<int>(fs.techProgress[ti(t)])) + "/" +
                std::to_string(techDef(t).cost) + "   " + right;
    } else {
        right = "Wybierz badanie (R)   " + right;
    }
    // Menu gry: przyciski po prawej (te same okna co klawisze), badanie i prędkość na lewo od nich.
    struct MenuButton {
        const char* label;
        bool* flag;
        int action;   // 0 - przełącz okno, 1 - menu pauzy
    };
    const MenuButton buttons[] = {{"Technologie (R)", &showTech_, 0}, {"Statystyki (G)", &showStats_, 0},
                                  {"Gospodarka (I)", &showEconomy_, 0}, {"Pomoc (F1)", &showHelp_, 0}, {"Menu", nullptr, 1}};
    float bx = w - 8.0f;
    const auto& in = engine_.input();
    for (int i = static_cast<int>(std::size(buttons)) - 1; i >= 0; --i) {
        const MenuButton& mb = buttons[i];
        const float bw = engine_.measureText(mb.label, 0.5f) + 18.0f;
        bx -= bw + 6.0f;
        const bool hover = in.mouseX >= bx && in.mouseX <= bx + bw && in.mouseY >= 4 && in.mouseY <= 30;
        const bool on = mb.flag && *mb.flag;
        gui_->addOverlayRect(bx, 4, bw, 26, on ? std::array<float, 4>{0.55f, 0.42f, 0.18f, 1.0f}
                                          : hover ? std::array<float, 4>{0.38f, 0.29f, 0.17f, 1.0f}
                                                  : std::array<float, 4>{0.24f, 0.18f, 0.11f, 1.0f}, 0.955f);
        gui_->addOverlayFrame(bx, 4, bw, 26, 1.0f, {0.62f, 0.5f, 0.27f, 0.9f}, 0.954f);
        gui_->addOverlayTextCentered(mb.label, bx + bw * 0.5f, 22, 0.5f, {1.0f, 0.95f, 0.85f, 1.0f}, 0.93f);
        if (hover && uiClick_) {
            if (mb.action == 1) setMode(Mode::Pause);
            else {
                const bool open = !*mb.flag;
                padHelp_ = false;
                showTech_ = showStats_ = showEconomy_ = showHelp_ = false;   // jedno duże okno naraz
                *mb.flag = open;
            }
        }
    }
    uiRects_.push_back({bx, 0, w - bx, 34});
    gui_->addOverlayText(right, bx - engine_.measureText(right, 0.6f) - 14.0f, 23, 0.6f, {1.0f, 0.88f, 0.55f, 1.0f});
}

// Karta zaznaczonego budynku (lewy dolny róg): stan, robotnicy, zapasy, potrzeby domu, przyciski.
void ImperiumApp::drawSelection() {
    if (selectedBuilding_ < 0) return;
    const Building& b = world_.buildings[selectedBuilding_];
    if (!b.alive) {
        selectedBuilding_ = -1;
        return;
    }
    const BuildingDef& d = buildingDef(b.type);
    const float x = 12.0f, w = 330.0f;
    std::vector<std::pair<std::string, std::array<float, 4>>> lines;
    const std::array<float, 4> white{0.92f, 0.9f, 0.85f, 1.0f}, warn{1.0f, 0.7f, 0.4f, 1.0f};
    lines.push_back({std::string(d.name), {1.0f, 0.88f, 0.55f, 1.0f}});
    if (!b.constructed) {
        lines.push_back({"Budowa: " + std::to_string(static_cast<int>(b.progress * 100.0f)) + "% (" + std::string(stallReasonName(b.stall)) + ")",
                         white});
        std::string need;
        for (int g = 1; g < kGoodCount; ++g) {
            if (d.cost.v[g] > 0) {
                need += std::string(goodDef(static_cast<Good>(g)).name) + " " + std::to_string(b.delivered.v[g]) + "/" +
                        std::to_string(d.cost.v[g]) + "  ";
            }
        }
        lines.push_back({need, white});
    } else {
        lines.push_back({"Stan: " + std::string(stallReasonName(b.stall)), b.stall == StallReason::None ? white : warn});
        if (d.workers > 0) lines.push_back({"Robotnicy: " + std::to_string(b.workers.size()) + "/" + std::to_string(d.workers), white});
        if (d.kind == BuildingKind::House) {
            lines.push_back({std::string(classDef(b.cls).name) + ": " + std::to_string(b.residents) + "/" + std::to_string(d.capacity), white});
            const ClassDef& cd = classDef(b.cls);
            for (size_t k = 0; k < cd.goods.size() && k < b.needSat.size(); ++k) {
                lines.push_back({std::string(cd.goods[k].name) + ": " + std::to_string(static_cast<int>(b.needSat[k] * 100.0f)) + "%",
                                 b.needSat[k] < 0.4f ? warn : white});
            }
            for (Service s : cd.basicServices) lines.push_back({b.services[static_cast<int>(s)] ? "Woda: jest" : "Woda: BRAK studni", b.services[static_cast<int>(s)] ? white : warn});
            for (Service s : cd.services) {
                static const char* names[] = {"", "Woda", "Wspólnota", "Świątynia", "Łaźnia", "Tawerna"};
                lines.push_back({std::string(names[static_cast<int>(s)]) + (b.services[static_cast<int>(s)] ? ": jest" : ": brak"),
                                 b.services[static_cast<int>(s)] ? white : warn});
            }
            if (b.upgrading) lines.push_back({"Awans w Kamienicę: czeka na materiały", {0.6f, 1.0f, 0.6f, 1.0f}});
        }
        std::string in;
        for (int g = 1; g < kGoodCount; ++g) {
            if (b.input.v[g] > 0) in += std::string(goodDef(static_cast<Good>(g)).name) + " " + std::to_string(b.input.v[g]) + "  ";
        }
        if (!in.empty()) lines.push_back({"Zapas: " + in, white});
        if (d.kind == BuildingKind::Store) {
            std::string st;
            int shown = 0;
            for (int g = 1; g < kGoodCount && shown < 8; ++g) {
                if (b.stock.v[g] > 0) {
                    st += std::string(goodDef(static_cast<Good>(g)).name) + " " + std::to_string(b.stock.v[g]) + "  ";
                    ++shown;
                }
            }
            lines.push_back({st, white});
        }
        if (b.produced > 0) lines.push_back({"Wyprodukowano: " + std::to_string(b.produced), white});
        if (d.kind == BuildingKind::Farm) lines.push_back({"P - stawiaj poletka (" + std::to_string(b.plots.size()) + "/" + std::to_string(d.fieldPlots) + ")", white});
    }
    lines.push_back({"Delete - rozbiórka, T - droga od budynku", {0.7f, 0.7f, 0.7f, 1.0f}});
    const float h = 14.0f + static_cast<float>(lines.size()) * 22.0f;
    const float y = static_cast<float>(renderer_->height()) - h - 100.0f;
    gui_->addOverlayRect(x, y, w, h, {0.1f, 0.075f, 0.05f, 0.9f}, 0.95f);
    gui_->addOverlayFrame(x, y, w, h, 2.0f, {0.62f, 0.5f, 0.27f, 0.95f}, 0.949f);
    for (size_t i = 0; i < lines.size(); ++i) {
        gui_->addOverlayText(lines[i].first, x + 10, y + 24 + static_cast<float>(i) * 22.0f, 0.55f, lines[i].second, 0.93f);
    }
    // Farma: przycisk stawiania poletek (to samo co klawisz P) - nad kartą.
    if (b.constructed || d.kind == BuildingKind::Farm) {
        if (d.kind == BuildingKind::Farm) {
            const auto& in = engine_.input();
            const float bx = x, by = y - 42.0f, bw = 200.0f, bh = 36.0f;
            const bool hover = in.mouseX >= bx && in.mouseX <= bx + bw && in.mouseY >= by && in.mouseY <= by + bh;
            gui_->addOverlayRect(bx, by, bw, bh, plotMode_ || hover ? std::array<float, 4>{0.5f, 0.4f, 0.2f, 0.95f}
                                                                     : std::array<float, 4>{0.3f, 0.23f, 0.14f, 0.95f}, 0.95f);
            gui_->addOverlayFrame(bx, by, bw, bh, 2.0f, {0.62f, 0.5f, 0.27f, 0.95f}, 0.949f);
            gui_->addOverlayTextCentered("Stawiaj poletka (P)", bx + bw * 0.5f, by + 24, 0.55f, {1, 1, 1, 1}, 0.93f);
            if (hover && uiClick_) {
                cancelModes();
                plotMode_ = true;
            }
            uiRects_.push_back({bx, by, bw, bh});
        }
    }
    uiRects_.push_back({x, y, w, h});
}

// Drzewko technologii (R / przycisk Technologie) jak w grach typu Civilization: kolumna = głębokość zależności
// (technologia stoi na prawo od wszystkich, których wymaga; Epoka II zaczyna się za kolumnami Epoki I), linie
// łączą wymagania z technologią. Kolory: zbadana (zielona), badana (złota, z paskiem postępu), dostępna (jasna),
// zablokowana (szara). Klik w dostępną - wybór badania.
void ImperiumApp::drawTechWindow() {
    if (!showTech_) return;
    const FactionState& fs = world_.factions[kPlayer];
    // Kolumny: najdłuższa ścieżka wymagań; epoka II nie wcześniej niż za ostatnią kolumną epoki I.
    std::array<int, kTechCount> col{};
    int epoch1Max = 0;
    for (int pass = 0; pass < kTechCount; ++pass) {
        for (int t = 0; t < kTechCount; ++t) {
            const TechDef& d = techDef(static_cast<Tech>(t));
            int c = 0;
            for (Tech r : d.requires_) c = std::max(c, col[ti(r)] + 1);
            if (d.epoch == 2) c = std::max(c, epoch1Max + 1);
            col[t] = c;
            if (d.epoch == 1) epoch1Max = std::max(epoch1Max, c);
        }
    }
    int maxCol = 0;
    for (int c : col) maxCol = std::max(maxCol, c);
    std::vector<int> rowsInCol(static_cast<size_t>(maxCol) + 1, 0);
    std::array<int, kTechCount> row{};
    for (int t = 0; t < kTechCount; ++t) row[t] = rowsInCol[static_cast<size_t>(col[t])]++;
    int maxRows = 0;
    for (int r : rowsInCol) maxRows = std::max(maxRows, r);

    const float sw = static_cast<float>(renderer_->width()), sh = static_cast<float>(renderer_->height());
    const float nodeW = 190.0f, nodeH = 44.0f, gapX = 42.0f, gapY = 8.0f;
    const float w = std::min(sw - 20.0f, 30.0f + (maxCol + 1) * (nodeW + gapX));
    const float h = std::min(sh - 130.0f, 76.0f + maxRows * (nodeH + gapY));
    const float x0 = (sw - w) * 0.5f, y0 = 44.0f;
    gui_->addOverlayRect(x0, y0, w, h, {0.07f, 0.055f, 0.04f, 0.96f}, 0.95f);
    gui_->addOverlayFrame(x0, y0, w, h, 2.0f, {0.62f, 0.5f, 0.27f, 0.95f}, 0.949f);
    gui_->addOverlayText("Drzewko technologii - klik: badaj (nauka z tabliczek i ksiąg dostarczonych do Biblioteki)", x0 + 14, y0 + 24,
                         0.55f, {1.0f, 0.88f, 0.55f, 1.0f});
    if (!hudMessages_.empty() && realTime_ - hudMessages_.back().time <= 8.0f) {
        const HudMessage& m = hudMessages_.back();
        gui_->addOverlayText(m.text, x0 + w - 14 - gui_->measureText(m.text, 0.5f), y0 + 24, 0.5f, msgColor(m.kind), 0.93f);
    }
    // Nagłówki epok nad kolumnami.
    auto nodeX = [&](int t) { return x0 + 16.0f + static_cast<float>(col[t]) * (nodeW + gapX); };
    auto nodeY = [&](int t) { return y0 + 60.0f + static_cast<float>(row[t]) * (nodeH + gapY); };
    gui_->addOverlayText("Epoka I", x0 + 16.0f, y0 + 50.0f, 0.5f, {0.8f, 0.75f, 0.6f, 1.0f});
    gui_->addOverlayText("Epoka II", x0 + 16.0f + static_cast<float>(epoch1Max + 1) * (nodeW + gapX), y0 + 50.0f, 0.5f,
                         {0.8f, 0.75f, 0.6f, 1.0f});
    const float sepX = x0 + 16.0f + static_cast<float>(epoch1Max + 1) * (nodeW + gapX) - gapX * 0.5f;
    gui_->addOverlayLine(sepX, y0 + 36.0f, sepX, y0 + h - 8.0f, 1.0f, {0.5f, 0.42f, 0.25f, 0.6f}, 0.948f);
    // Linie zależności (pod węzłami).
    for (int t = 0; t < kTechCount; ++t) {
        for (Tech r : techDef(static_cast<Tech>(t)).requires_) {
            const float ax = nodeX(ti(r)) + nodeW, ay = nodeY(ti(r)) + nodeH * 0.5f;
            const float bx = nodeX(t), by = nodeY(t) + nodeH * 0.5f;
            const bool done = fs.researched[ti(r)];
            const std::array<float, 4> lc = done ? std::array<float, 4>{0.5f, 0.8f, 0.5f, 0.9f} : std::array<float, 4>{0.5f, 0.45f, 0.35f, 0.8f};
            const float mx = (ax + bx) * 0.5f;
            gui_->addOverlayLine(ax, ay, mx, ay, 2.0f, lc, 0.947f);
            gui_->addOverlayLine(mx, ay, mx, by, 2.0f, lc, 0.947f);
            gui_->addOverlayLine(mx, by, bx, by, 2.0f, lc, 0.947f);
        }
    }
    const auto& in = engine_.input();
    int hovered = -1;
    for (int t = 0; t < kTechCount; ++t) {
        const Tech tech = static_cast<Tech>(t);
        const TechDef& d = techDef(tech);
        const float nx = nodeX(t), ny = nodeY(t);
        const bool done = fs.researched[t];
        const bool active = fs.activeTech == t;
        const bool can = world_.canResearch(kPlayer, tech);
        const bool hover = in.mouseX >= nx && in.mouseX <= nx + nodeW && in.mouseY >= ny && in.mouseY <= ny + nodeH;
        if (hover) hovered = t;
        std::array<float, 4> fill = done   ? std::array<float, 4>{0.16f, 0.32f, 0.16f, 1.0f}
                                  : active ? std::array<float, 4>{0.42f, 0.33f, 0.1f, 1.0f}
                                  : can    ? std::array<float, 4>{0.28f, 0.22f, 0.14f, 1.0f}
                                           : std::array<float, 4>{0.16f, 0.15f, 0.14f, 1.0f};
        if (hover && can) fill = {0.45f, 0.36f, 0.2f, 1.0f};
        gui_->addOverlayRect(nx, ny, nodeW, nodeH, fill, 0.945f);
        gui_->addOverlayFrame(nx, ny, nodeW, nodeH, active ? 2.5f : 1.5f,
                              active ? std::array<float, 4>{1.0f, 0.85f, 0.35f, 1.0f} : std::array<float, 4>{0.55f, 0.47f, 0.3f, 1.0f}, 0.944f);
        const std::array<float, 4> tc = done ? std::array<float, 4>{0.75f, 1.0f, 0.75f, 1.0f}
                                      : can || active ? std::array<float, 4>{1.0f, 0.95f, 0.85f, 1.0f}
                                                      : std::array<float, 4>{0.55f, 0.55f, 0.55f, 1.0f};
        gui_->addOverlayText(std::string(d.name), nx + 8, ny + 18, 0.5f, tc, 0.93f);
        const std::string cost = done ? "zbadano" : std::to_string(static_cast<int>(fs.techProgress[t])) + " / " + std::to_string(d.cost);
        gui_->addOverlayText(cost, nx + 8, ny + 37, 0.42f, {0.8f, 0.78f, 0.7f, 1.0f}, 0.93f);
        if (!done && fs.techProgress[t] > 0.0f) {
            gui_->addOverlayBar(nx + 4, ny + nodeH - 5, nodeW - 8, 3, fs.techProgress[t] / static_cast<float>(d.cost),
                                {0.95f, 0.8f, 0.3f, 1.0f}, 0.94f);
        }
        if (hover && can && uiClick_) world_.setResearch(kPlayer, tech);
    }
    // Opis technologii pod kursorem: co odblokowuje.
    if (hovered >= 0) {
        const TechDef& d = techDef(static_cast<Tech>(hovered));
        std::string unlocks;
        for (BuildingType u : d.unlocks) unlocks += std::string(buildingDef(u).name) + ", ";
        std::string text = std::string(d.name) + ": " + (unlocks.empty() ? std::string(d.effect) : "odblokowuje " + unlocks.substr(0, unlocks.size() - 2));
        if (!unlocks.empty() && !d.effect.empty()) text += " (" + std::string(d.effect) + ")";
        gui_->addOverlayText(text, x0 + 14, y0 + h - 12, 0.5f, {0.95f, 0.9f, 0.7f, 1.0f}, 0.93f);
    }
    uiRects_.push_back({x0, y0, w, h});
}

// Statystyki (przycisk Statystyki / klawisz G): ludność, budynki, a dla każdego towaru zapas, produkcja i zużycie na
// minutę (ostatnie 2 minuty gry) - widać, czego brakuje (zużycie większe niż produkcja na czerwono).
void ImperiumApp::drawStatsWindow() {
    // Próbki liczników co 10 s gry (także gdy okno zamknięte - po otwarciu od razu są dane).
    const FactionState& fs = world_.factions[kPlayer];
    if (statSamples_.empty() || world_.gameTime - statSamples_.back().time >= 10.0f) {
        statSamples_.push_back({world_.gameTime, fs.producedTotal, fs.consumedTotal});
        while (statSamples_.size() > 13) statSamples_.pop_front();
    }
    if (!showStats_) return;
    const float sw = static_cast<float>(renderer_->width());
    const float w = kSideWindowWidth - 24.0f, rowH = 21.0f;
    const auto& first = statSamples_.front();
    const float minutes = std::max(1.0f / 6.0f, (world_.gameTime - first.time) / 60.0f);
    struct Row {
        Good g;
        int stock;
        float prod, cons;
    };
    std::vector<Row> rows;
    for (int g = 1; g < kGoodCount; ++g) {
        if (goodDef(static_cast<Good>(g)).epoch > fs.epoch) continue;
        const float prod = static_cast<float>(fs.producedTotal[g] - first.produced[g]) / minutes;
        const float cons = static_cast<float>(fs.consumedTotal[g] - first.consumed[g]) / minutes;
        rows.push_back({static_cast<Good>(g), world_.storedGood(kPlayer, static_cast<Good>(g)), prod, cons});
    }
    const float h = 110.0f + static_cast<float>(rows.size()) * rowH;
    const float x = sw - w - 12.0f, y = 44.0f;
    gui_->addOverlayRect(x, y, w, h, {0.07f, 0.055f, 0.04f, 0.96f}, 0.95f);
    gui_->addOverlayFrame(x, y, w, h, 2.0f, {0.62f, 0.5f, 0.27f, 0.95f}, 0.949f);
    const std::array<float, 4> head{1.0f, 0.88f, 0.55f, 1.0f}, text{0.92f, 0.9f, 0.85f, 1.0f};
    gui_->addOverlayText("Statystyki", x + 12, y + 24, 0.62f, head);
    int buildingsCount = 0;
    for (const Building& b : world_.buildings) buildingsCount += b.alive && b.faction == kPlayer && b.constructed ? 1 : 0;
    gui_->addOverlayText("Osadnicy " + std::to_string(world_.populationOfClass(kPlayer, 1)) + ", Mieszczanie " +
                             std::to_string(world_.populationOfClass(kPlayer, 2)) + ", budynki " + std::to_string(buildingsCount) +
                             ", rywal: ludność " + std::to_string(world_.population(kRival)) + ", epoka " +
                             std::to_string(world_.factions[kRival].epoch),
                         x + 12, y + 48, 0.47f, text);
    const float cTow = x + 12, cStock = x + 250, cProd = x + 330, cCons = x + 420;
    gui_->addOverlayText("Towar", cTow, y + 78, 0.48f, head);
    gui_->addOverlayText("Zapas", cStock, y + 78, 0.48f, head);
    gui_->addOverlayText("+ / min", cProd, y + 78, 0.48f, head);
    gui_->addOverlayText("- / min", cCons, y + 78, 0.48f, head);
    char buf[32];
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        const float ry = y + 100.0f + static_cast<float>(i) * rowH;
        const auto& c = goodDef(r.g).color;
        gui_->addOverlayRect(cTow, ry - 11, 11, 11, {c[0], c[1], c[2], 1.0f}, 0.94f);
        gui_->addOverlayText(std::string(goodDef(r.g).name), cTow + 18, ry, 0.46f, text);
        gui_->addOverlayText(std::to_string(r.stock), cStock, ry, 0.46f, text);
        std::snprintf(buf, sizeof(buf), "%.1f", r.prod);
        gui_->addOverlayText(buf, cProd, ry, 0.46f, {0.6f, 1.0f, 0.6f, 1.0f});
        std::snprintf(buf, sizeof(buf), "%.1f", r.cons);
        gui_->addOverlayText(buf, cCons, ry, 0.46f,
                             r.cons > r.prod + 0.05f ? std::array<float, 4>{1.0f, 0.5f, 0.42f, 1.0f} : text);
    }
    uiRects_.push_back({x, y, w, h});
}

// Okno gospodarki (I): tragarze (- / + / auto), zlecenia, towary na flagach, warunek epoki.
void ImperiumApp::drawEconomyWindow() {
    if (!showEconomy_) return;
    const FactionState& fs = world_.factions[kPlayer];
    std::string missing;
    const bool ready = world_.epochConditionMet(kPlayer, &missing);
    const std::vector<std::string> lines = {
        "Gospodarka",
        "Tragarze: " + std::to_string(world_.carrierCount(kPlayer)) + " (cel " + std::to_string(fs.carrierTarget) +
            (fs.carrierAuto ? ", auto)" : ")"),
        "Zlecenia czekające na tragarza: " + std::to_string(world_.waitingOrders(kPlayer)),
        "Towary na flagach: " + std::to_string(world_.goodsOnFlags(kPlayer)),
        "Wolni mieszkańcy: " + std::to_string(world_.population(kPlayer) - world_.employed(kPlayer, 1) - world_.employed(kPlayer, 2)),
        "Kultura: " + std::to_string(static_cast<int>(fs.culture)),
        std::string("Następna epoka: ") + (ready ? "gotowe!" : "brakuje: " + missing),
    };
    // Okno na szerokość najdłuższego wiersza (lista braków bywa długa).
    float w = 460.0f;
    for (const std::string& line : lines) w = std::max(w, gui_->measureText(line, 0.52f) + 24.0f);
    const float h = 250.0f, x = static_cast<float>(renderer_->width()) - w - 12.0f, y = 46.0f;
    gui_->addOverlayRect(x, y, w, h, {0.08f, 0.06f, 0.04f, 0.94f}, 0.95f);
    gui_->addOverlayFrame(x, y, w, h, 2.0f, {0.62f, 0.5f, 0.27f, 0.95f}, 0.949f);
    for (size_t i = 0; i < lines.size(); ++i) {
        gui_->addOverlayText(lines[i], x + 12, y + 26 + static_cast<float>(i) * 24.0f, i == 0 ? 0.65f : 0.52f,
                             i == 0 ? std::array<float, 4>{1.0f, 0.88f, 0.55f, 1.0f} : std::array<float, 4>{0.92f, 0.9f, 0.85f, 1.0f}, 0.93f);
    }
    // Przyciski tragarzy.
    const auto& in = engine_.input();
    const char* labels[] = {"-", "+", "Auto"};
    for (int i = 0; i < 3; ++i) {
        const float bx = x + 12.0f + static_cast<float>(i) * 70.0f, by = y + h - 44.0f, bw = 60.0f, bh = 32.0f;
        const bool hover = in.mouseX >= bx && in.mouseX <= bx + bw && in.mouseY >= by && in.mouseY <= by + bh;
        gui_->addOverlayRect(bx, by, bw, bh, hover ? std::array<float, 4>{0.45f, 0.35f, 0.2f, 1.0f} : std::array<float, 4>{0.3f, 0.23f, 0.14f, 1.0f}, 0.94f);
        gui_->addOverlayTextCentered(labels[i], bx + bw * 0.5f, by + 22, 0.55f, {1, 1, 1, 1}, 0.93f);
        if (hover && uiClick_) {
            if (i == 2) world_.setCarrierTarget(kPlayer, fs.carrierTarget, !fs.carrierAuto);
            else world_.setCarrierTarget(kPlayer, fs.carrierTarget + (i == 0 ? -1 : 1), false);
        }
    }
    uiRects_.push_back({x, y, w, h});
}

// Komunikaty (ostatnie, przez 8 s) pod górnym paskiem. Przy oknie po prawej (statystyki, gospodarka) - na środku
// wolnego miejsca; drzewko technologii zajmuje cały ekran, więc pokazuje najnowszy komunikat we własnym nagłówku.
void ImperiumApp::drawMessages() {
    if (showTech_) return;
    float y = 60.0f;
    const float sideWindow = showStats_ || showEconomy_ ? kSideWindowWidth : 0.0f;
    const float cx = (static_cast<float>(renderer_->width()) - sideWindow) * 0.5f;
    for (const HudMessage& m : hudMessages_) {
        if (realTime_ - m.time > 8.0f) continue;
        gui_->addOverlayTextCentered(m.text, cx, y, 0.6f, msgColor(m.kind), 0.93f);
        y += 24.0f;
    }
}

// Pomoc (F1): sterowanie i cel gry.
void ImperiumApp::drawHelp() {
    if (!showHelp_) return;
    static constexpr GamepadHelpRow kPadControls[] = {
        {"lewa gałka", "kursor"},
        {"prawa gałka", "przesuwanie kamery"},
        {"A", "wybór, postawienie budynku, kliknięcie w menu"},
        {"X", "anuluj stawianie"},
        {"B", "anuluj, zamknij okno, pauza"},
        {"LB / RB", "obrót kamery"},
        {"RT / LT", "przybliżenie / oddalenie"},
        {"Y", "budowa drogi"},
        {"krzyżak w górę / w dół", "gospodarka / statystyki"},
        {"krzyżak lewo / prawo", "gra wolniej / szybciej"},
        {"wciśnięta lewa / prawa", "flaga pod kursorem / technologie"},
        {"View / Menu", "ta pomoc / pauza"},
    };
    if (padHelp_) {
        drawGamepadHelp(*gui_, kPadControls, static_cast<float>(renderer_->width()), static_cast<float>(renderer_->height()));
        return;
    }
    static const char* lines[] = {
        "Sterowanie",
        "WASD / strzałki / krawędź ekranu - przesuwanie, Q/E i środkowy przycisk - obrót, kółko - przybliżenie",
        "Pasek na dole - budynki (LPM: postaw, Shift - kilka), 1-9 - szybkie budynki Epoki I",
        "T / przycisk Droga - droga (klik: flaga startowa, potem kolejne punkty), F / Flaga - flaga",
        "Po postawieniu budynku od razu włącza się droga od jego flagi - poprowadź ją do sieci",
        "LPM na budynku - karta budynku, Delete - rozbiórka, P przy farmie - poletka",
        "Menu w prawym górnym rogu: Technologie (R, drzewko), Statystyki (G), Gospodarka (I), Pomoc (F1), Menu",
        "[ ] - prędkość, P - pauza, F5/F8 - zapis/wczytanie; pad: przycisk View pokazuje układ pada",
        "Cel Epoki I: Biblioteka, obsadzona Strażnica, 50 Osadników, Obróbka Żelaza i Kamienny Krąg",
        "Domy potrzebują Studni i Targu (żywność, zimą opał); tragarze noszą towary po drogach",
    };
    const float w = 860.0f, h = 30.0f + std::size(lines) * 24.0f;
    const float x = (static_cast<float>(renderer_->width()) - w) * 0.5f, y = 120.0f;
    gui_->addOverlayRect(x, y, w, h, {0.08f, 0.06f, 0.04f, 0.94f}, 0.95f);
    for (size_t i = 0; i < std::size(lines); ++i) {
        gui_->addOverlayText(lines[i], x + 12, y + 28 + static_cast<float>(i) * 24.0f, i == 0 ? 0.65f : 0.52f,
                             i == 0 ? std::array<float, 4>{1.0f, 0.88f, 0.55f, 1.0f} : std::array<float, 4>{0.92f, 0.9f, 0.85f, 1.0f}, 0.93f);
    }
    uiRects_.push_back({x, y, w, h});
}

// Cały HUD w klatce (tylko w grze i pauzie): pasek budowy, panele, podgląd drogi, podpowiedź pod kursorem.
void ImperiumApp::drawHud() {
    const auto& in = engine_.input();
    uiClick_ = engine_.mousePressed(0);
    uiRects_.clear();
    centerWindows();
    if (mode_ == Mode::Menu) {
        buildBar_.setVisible(false);
        return;
    }
    buildBar_.setVisible(true);
    refreshBuildBar();
    buildBar_.layout(static_cast<float>(renderer_->width()), static_cast<float>(renderer_->height()));
    const int clicked = buildBar_.update(in.mouseX, in.mouseY, mode_ == Mode::Game && uiClick_);
    if (clicked == kRoadId) {
        cancelModes();
        roadMode_ = true;
        if (selectedBuilding_ >= 0) roadStart_ = world_.buildings[selectedBuilding_].flag;
    } else if (clicked == kFlagId) {
        cancelModes();
        flagMode_ = true;
    } else if (clicked >= kCategoryIdBase) {
        buildCategory_ = clicked - kCategoryIdBase;
        setupBuildBar();
    } else if (clicked >= 0 && clicked < kBuildingTypeCount) {
        const B t = static_cast<B>(clicked);
        if (world_.techAvailable(kPlayer, t) && t != B::Townhouse) beginPlacement(t);
    }
    buildBar_.draw(*gui_);
    drawTopBar();
    drawSelection();
    drawTechWindow();
    drawStatsWindow();
    drawEconomyWindow();
    drawHelp();
    drawMessages();
    // Podgląd drogi: linia przez komórki trasy.
    const float sw = static_cast<float>(renderer_->width()), sh = static_cast<float>(renderer_->height());
    for (size_t i = 1; i < roadPreviewCells_.size(); ++i) {
        float x0, y0, x1, y1;
        const Vec3 a = world_.cellCenter(roadPreviewCells_[i - 1]) + Vec3{0, 0.3f, 0};
        const Vec3 b = world_.cellCenter(roadPreviewCells_[i]) + Vec3{0, 0.3f, 0};
        if (worldToScreen(*camera_, a, sw, sh, x0, y0) && worldToScreen(*camera_, b, sw, sh, x1, y1)) {
            gui_->addOverlayLine(x0, y0, x1, y1, 3.0f, {1.0f, 0.85f, 0.3f, 0.9f});
        }
    }
    if (roadMode_) {
        hint_ = roadStart_ < 0 ? "Droga: kliknij flagę początkową" : "Droga: kliknij koniec (PPM - koniec)";
    }
    if (plotMode_) hint_ = "Poletko: kliknij miejsce obok farmy (PPM - koniec)";
    if (flagMode_) hint_ = "Flaga: kliknij drogę albo wolne pole (PPM - koniec)";
    if (!hint_.empty()) gui_->addOverlayText(hint_, static_cast<float>(in.mouseX) + 18, static_cast<float>(in.mouseY) + 30, 0.55f,
                                             {1.0f, 0.9f, 0.6f, 1.0f}, 0.92f);
    if (world_.factions[kPlayer].victory) {
        gui_->addOverlayTextCentered("Zwycięstwo! Warunki Epoki III spełnione.", sw * 0.5f, sh * 0.4f, 1.0f, {0.6f, 1.0f, 0.6f, 1.0f});
    }
}

} // namespace imperium
