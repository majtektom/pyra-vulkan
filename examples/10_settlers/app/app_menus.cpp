/**
 * app_menus.cpp - okna interfejsu.
 *
 * Budowa wszystkich okien GUI (menu główne, pauza, koniec gry, panel budowy, koszary),
 * okna "Ustawienia" i "Sterowanie", a także wczytywanie, stosowanie i zapis ustawień gracza.
 * GUI silnika działa na wywołaniach zwrotnych: przycisk dostaje lambdę wywoływaną po kliknięciu.
 */
#include "app/settlers_app.h"

#include "feature/gui/game_settings_window.h"
#include "core/env.h"

namespace settlers {

// Tworzy przycisk w oknie GUI. Kliknięcie odtwarza dźwięk i wywołuje przekazaną funkcję.
GuiButton* SettlersApp::makeButton(GuiWindow* w, const std::string& name, int x, int y, int bw, int bh, const std::string& text, std::function<void()> fn) {
    auto* b = new GuiButton(w, name, x, y, bw, bh);
    b->setText(text);
    b->setOnClick([this, fn = std::move(fn)]() {
        sfx("ui_click", 0.7f);
        fn();
    });
    return b;
}

// Tworzy wszystkie okna GUI. Okna istnieją przez cały czas działania programu,
// a tryby gry tylko je pokazują i ukrywają (setVisible).
void SettlersApp::setupGui() {
    gui_ = std::make_shared<GuiMgr>();
    gui_->useEngineText(engine_);
    renderer_->addFeature(gui_);
    setupBuildBar();

    // Menu główne
    menuWindow_ = gui_->addWindow("Osadnicy", 0, 0, 340, 470);
    auto* title = new GuiStaticText(menuWindow_, "title", 10, 12);
    title->setText("Nowa rozgrywka");
    auto* diffLabel = new GuiStaticText(menuWindow_, "diff_label", 10, 42);
    diffLabel->setText("Poziom trudności:");
    comboDifficulty_ = new GuiComboBox(menuWindow_, "difficulty", 10, 64, 220);
    comboDifficulty_->addItem("Łatwy");
    comboDifficulty_->addItem("Normalny");
    comboDifficulty_->addItem("Trudny");
    comboDifficulty_->setSelected(1);
    makeButton(menuWindow_, "start", 10, 110, 220, 36, "Rozpocznij grę", [this]() { startNewGame(); });
    makeButton(menuWindow_, "demo", 10, 160, 220, 36, "Pokaz: AI kontra AI", [this]() { startNewGame(true); });
    makeButton(menuWindow_, "load", 10, 260, 220, 36, "Wczytaj grę (F8)", [this]() { openLoadBrowser(); });
    makeButton(menuWindow_, "settings", 10, 310, 220, 36, "Ustawienia", [this]() { openSubWindow(settingsWindow_, menuWindow_); });
    makeButton(menuWindow_, "controls", 10, 360, 220, 36, "Sterowanie", [this]() { openSubWindow(controlsWindow_, menuWindow_); });
    makeButton(menuWindow_, "exit", 10, 410, 220, 36, "Wyjście", []() { pushQuitEvent(); });

    // Pauza
    pauseWindow_ = gui_->addWindow("Pauza", 0, 0, 300, 420);
    makeButton(pauseWindow_, "resume", 10, 20, 260, 36, "Wróć do gry", [this]() { enterGame(); });
    btnSpeedDown_ = makeButton(pauseWindow_, "slower", 10, 70, 56, 36, "-", [this]() { changeGameSpeed(-1); });
    btnSpeed_ = makeButton(pauseWindow_, "speed", 74, 70, 196, 36, "", [this]() { cycleGameSpeed(); });
    makeButton(pauseWindow_, "save", 10, 120, 260, 36, "Zapisz grę (F5)", [this]() {
        if (!spectator_) openSaveBrowser();
    });
    makeButton(pauseWindow_, "load", 10, 170, 260, 36, "Wczytaj grę (F8)", [this]() { openLoadBrowser(); });
    makeButton(pauseWindow_, "settings", 10, 220, 260, 36, "Ustawienia", [this]() { openSubWindow(settingsWindow_, pauseWindow_); });
    makeButton(pauseWindow_, "controls", 10, 270, 260, 36, "Sterowanie", [this]() { openSubWindow(controlsWindow_, pauseWindow_); });
    makeButton(pauseWindow_, "menu", 10, 320, 260, 36, "Menu główne", [this]() { showMenu(); });
    makeButton(pauseWindow_, "quit", 10, 370, 260, 36, "Wyjście z gry", []() { pushQuitEvent(); });
    updateSpeedButton();

    setupSettingsWindow();
    setupControlsWindow();
    setupSaveLoadWindows();
    setupStatsWindow();
    setupEconomyWindow();

    // Koniec gry
    gameOverWindow_ = gui_->addWindow("Koniec gry", 0, 0, 380, 200);
    gameOverText_ = new GuiStaticText(gameOverWindow_, "result", 14, 20);
    gameOverStats_ = new GuiStaticText(gameOverWindow_, "stats", 14, 54);
    btnGameOverContinue_ = makeButton(gameOverWindow_, "continue", 14, 100, 112, 36, "Graj dalej", [this]() { continueAfterGameOver(); });
    makeButton(gameOverWindow_, "again", 134, 100, 112, 36, "Nowa gra", [this]() { showMenu(); });
    makeButton(gameOverWindow_, "quit", 254, 100, 112, 36, "Wyjście", []() { pushQuitEvent(); });

    // Panel budowy
    // Panel budowy to dolny pasek rysowany jako HUD (app_buildbar.cpp) - bez okna GUI.

    // Koszary
    barracksWindow_ = gui_->addWindow("Koszary", 0, 0, 250, 176);
    makeButton(barracksWindow_, "sword", 8, 8, 234, 34,
               std::string("Miecznik (") + costText(unitDef(UnitType::Swordsman).cost) + ")",
               [this]() { trainSelected(UnitType::Swordsman); });
    makeButton(barracksWindow_, "archer", 8, 52, 234, 34,
               std::string("Łucznik (") + costText(unitDef(UnitType::Archer).cost) + ")",
               [this]() { trainSelected(UnitType::Archer); });
    // Rekrutacja automatyczna: przełącznik i proporcja (- / +: udział mieczników co 10%).
    btnAutoTrain_ = makeButton(barracksWindow_, "autotrain", 8, 96, 234, 34, "Auto-rekrutacja: wył.",
                               [this]() { toggleAutoTrainSelected(); });
    makeButton(barracksWindow_, "ratio_minus", 8, 138, 40, 32, "-", [this]() { changeSwordShareSelected(-10); });
    btnTrainRatio_ = makeButton(barracksWindow_, "ratio", 52, 138, 146, 32, "", []() {});
    makeButton(barracksWindow_, "ratio_plus", 202, 138, 40, 32, "+", [this]() { changeSwordShareSelected(+10); });

    // Tragarze: liczba ustawiana przez gracza (widoczne razem z oknem gospodarki - klawisz I)
    carriersWindow_ = gui_->addWindow("Tragarze", 0, 0, 236, 44);
    makeButton(carriersWindow_, "carr_minus", 6, 6, 50, 32, "-", [this]() { changeCarriers(-1); });
    makeButton(carriersWindow_, "carr_plus", 62, 6, 50, 32, "+", [this]() { changeCarriers(+1); });
    btnCarrierAuto_ = makeButton(carriersWindow_, "carr_auto", 118, 6, 112, 32, "Auto: tak", [this]() { toggleCarrierAuto(); });
    carriersWindow_->setVisible(false);

    // Akcje budynku
    actionsWindow_ = gui_->addWindow("Akcje", 0, 0, 250, 218);
    btnDemolish_ = makeButton(actionsWindow_, "demolish", 8, 8, 234, 34, "Zburz (Del, zwrot 50%)",
                              [this]() { demolishSelected(); });
    btnConnect_ = makeButton(actionsWindow_, "connect", 8, 50, 234, 34, "Połącz drogą z magazynem",
                             [this]() { connectSelected(); });
    btnRoadFrom_ = makeButton(actionsWindow_, "roadfrom", 8, 92, 234, 34, "Droga od budynku (T)", [this]() {
        if (selectedBuilding_ >= 0) beginRoad(world_->buildings[selectedBuilding_].flag);
    });
    btnRelease_ = makeButton(actionsWindow_, "release", 8, 134, 234, 34, "Wyprowadź załogę (wieża)",
                             [this]() { releaseGarrisonSelected(); });
    btnSleep_ = makeButton(actionsWindow_, "sleep", 8, 176, 234, 34, "Uśpij budynek", [this]() { toggleSleepSelected(); });

    layoutGui();
}

// Otwiera okno podrzędne (Ustawienia/Sterowanie) w miejsce menu, z którego je wywołano.
void SettlersApp::openSubWindow(GuiWindow* window, GuiWindow* returnTo) {
    if (returnTo) returnTo->setVisible(false);
    subReturn_ = returnTo;
    subWindow_ = window;
    window->setVisible(true);
    gui_->setActive(window->name());
    if (window == settingsWindow_) syncSettingsWidgets();
    if (window == saveWindow_ || window == loadWindow_) refreshSaveBrowser(window);
}

// Zamyka okno podrzędne (ESC lub 'Wróć'); ustawienia są wtedy zapisywane do pliku.
void SettlersApp::closeSubWindow() {
    if (!subWindow_) return;
    if (subWindow_ == settingsWindow_) saveSettings();
    subWindow_->setVisible(false);
    subWindow_ = nullptr;
    if (subReturn_) {
        subReturn_->setVisible(true);
        gui_->setActive(subReturn_->name());
    }
}

// Napis w oknie GUI (nazwy widgetów muszą być unikalne, stąd licznik).
GuiStaticText* SettlersApp::label(GuiWindow* w, int x, int y, const std::string& t, const Color& c) {
    static int counter = 0;
    auto* s = new GuiStaticText(w, "lbl" + std::to_string(++counter), x, y);
    s->setText(t);
    s->color_ = c;
    return s;
}

// Lista rozdzielczości mieszczących się na ekranie (GameSettings z silnika).
// Okno ustawień: wspólne okno silnika (feature/gui/game_settings_window.h) na naszym GameSettings.
// Gra dokłada tylko dźwięk kliknięcia, swoją obsługę muzyki, powrót do menu i komunikat o pełnym ekranie.
void SettlersApp::setupSettingsWindow() {
    settingsUi_ = std::make_unique<GameSettingsWindow>(*gui_, engine_, settings_);
    settingsUi_->onClick = [this]() { sfx("ui_click", 0.7f); };
    settingsUi_->onAudioChanged = [this]() { applyAudioSettings(); };
    settingsUi_->onBack = [this]() { closeSubWindow(); };
    settingsUi_->onParticlesChanged = [this](bool on) {
        if (particles_) particles_->setEnabled(on);
    };
    settingsUi_->onMessage = [this](const std::string& text) {
        if (world_) world_->pushMessage(text, MsgKind::Info);
    };
    settingsWindow_ = settingsUi_->window();
}

// Ustawia widgety okna ustawień zgodnie z bieżącymi wartościami (przy otwarciu okna).
void SettlersApp::syncSettingsWidgets() {
    if (settingsUi_) settingsUi_->sync();
}

// Okna zapisu i wczytania: lista slotów (GuiListBox) + akcje.
void SettlersApp::setupSaveLoadWindows() {
    saveWindow_ = gui_->addWindow("Zapis gry", 0, 0, 560, 430);
    GuiWindow* sw = saveWindow_;
    label(sw, 12, 16, "Wybierz zapis do nadpisania albo utwórz nowy.");
    saveHint_ = label(sw, 12, 40, "");
    saveHint_->color_ = {0.7f, 0.8f, 1.0f, 1.0f};
    saveList_ = new GuiListBox(sw, "save_list", 12, 68, 536, 286);
    makeButton(sw, "save_selected", 12, 366, 150, 34, "Zapisz", [this]() { saveToSelectedSlot(); });
    makeButton(sw, "save_new", 170, 366, 170, 34, "Nowy zapis", [this]() { saveToNewSlot(); });
    makeButton(sw, "save_cancel", 348, 366, 200, 34, "Anuluj (ESC)", [this]() { closeSubWindow(); });
    sw->setVisible(false);

    loadWindow_ = gui_->addWindow("Wczytaj grę", 0, 0, 560, 430);
    GuiWindow* lw = loadWindow_;
    label(lw, 12, 16, "Wybierz zapis do wczytania.");
    loadHint_ = label(lw, 12, 40, "");
    loadHint_->color_ = {0.7f, 0.8f, 1.0f, 1.0f};
    loadList_ = new GuiListBox(lw, "load_list", 12, 68, 536, 286);
    makeButton(lw, "load_selected", 12, 366, 150, 34, "Wczytaj", [this]() { loadSelectedSlot(); });
    makeButton(lw, "load_refresh", 170, 366, 120, 34, "Odśwież", [this]() { refreshSaveBrowser(loadWindow_); });
    makeButton(lw, "load_cancel", 298, 366, 250, 34, "Anuluj (ESC)", [this]() { closeSubWindow(); });
    lw->setVisible(false);
}

// Okno statystyk (F2): cztery zakładki, a treść rysuje StatsPanelWidget (dane z World + historia próbek).
void SettlersApp::setupStatsWindow() {
    statsWindow_ = gui_->addWindow("Statystyki (F2)", 0, 0, 780, 560);
    statsWindow_->setVisible(false);
    statsTabs_ = new GuiTabs(statsWindow_, "stats_tabs", 10, 8, 760, 30,
                             {"Ludność", "Budynki", "Gospodarka", "Wojsko"});
    statsTabs_->setSelected(0);
    statsTabs_->setOnChange([this](int index) { statsTab_ = index; });
    statsPanel_ = new StatsPanelWidget(statsWindow_, "stats_panel", 10, 44, 760, 500, statsTracker_);
}

// Okno gospodarki (I) na zakładkach. Statystyki ogólne są pod F2; tutaj są ustawienia i problemy ekonomii.
void SettlersApp::setupEconomyWindow() {
    economyWindow_ = gui_->addWindow("Gospodarka (I)", 0, 0, 720, 560);
    economyWindow_->setVisible(false);
    economyTabs_ = new GuiTabs(economyWindow_, "economy_tabs", 10, 8, 700, 30,
                               {"Towary", "Magazyny", "Transport", "Warsztaty"});
    economyTabs_->setSelected(0);
    economyTabs_->setOnChange([this](int index) { economyTab_ = index; });
    economyPanel_ = new EconomyPanelWidget(economyWindow_, "economy_panel", 10, 44, 700, 500, *this);
}

// Okno "Sterowanie": lista klawiszy z kControls w dwóch kolumnach (pusty klawisz = nagłówek sekcji).
void SettlersApp::setupControlsWindow() {
    controlsWindow_ = gui_->addWindow("Sterowanie", 0, 0, 1160, 510);
    GuiWindow* w = controlsWindow_;
    constexpr int kTop = 14, kColumnWidth = 575;
    constexpr float kTextScale = 0.52f;
    int x = 14, y = kTop;
    for (size_t i = 0; i < std::size(kControls); ++i) {
        const ControlLine& c = kControls[i];
        if (i == controlsSplit()) {   // druga kolumna
            x += kColumnWidth;
            y = kTop;
        }
        if (c.key[0] == '\0') {
            if (y > kTop) y += 8;
            label(w, x, y, c.desc, {1.0f, 0.9f, 0.6f, 1.0f});
        } else {
            label(w, x + 12, y, c.key, {0.75f, 0.9f, 1.0f, 1.0f})->scale_ = kTextScale;
            label(w, x + 185, y, c.desc)->scale_ = kTextScale;
        }
        y += 21;
    }
    makeButton(w, "back", 480, 462, 200, 36, "Wróć (ESC)", [this]() { closeSubWindow(); });
    w->setVisible(false);
}

// Ustawienia gracza to engine3d::GameSettings (app/game_settings.h): zapis/odczyt JSON i stosowanie
// w silniku są wspólne dla gier; tutaj tylko dopięcie do stanu aplikacji (muzyka, tryby testowe).

void SettlersApp::applyAudioSettings() {
    musicEnabled_ = settings_.musicOn;
    settings_.applyAudio(audio_);
}

void SettlersApp::applyPresentMode() {
    settings_.applyPresentMode(engine_);
}

// Stosuje wszystkie ustawienia (przy starcie gry i po przycisku 'Domyślne').
void SettlersApp::applySettings(bool startup) {
    applyAudioSettings();
    settings_.applyDisplay(engine_, startup);
    engine_.getRenderer()->setFogEnabled(settings_.linearFog);
}

// Testy automatyczne startują zawsze na ustawieniach domyślnych (niezależnie od pliku gracza).
void SettlersApp::loadSettings() {
    if (env::flag("SETTLERS_UITEST").value_or(false) || env::isSet("SETTLERS_AUTOPLAY")) return;
    settings_.load(kSettingsPath);
}

// Zapis do pliku JSON (nie w trybach testowych - testy nie nadpisują ustawień gracza).
void SettlersApp::saveSettings() {
    if (uiTest_ || autoplaySeconds_ > 0.0f) return;
    settings_.fullscreen = engine_.getPlatform()->isFullscreen();
    settings_.save(kSettingsPath);
}

// Rozmieszcza okna względem rozmiaru ekranu (menu na środku, panel budowy w lewym dolnym rogu...).
void SettlersApp::layoutGui() {
    const int w = static_cast<int>(renderer_->width());
    const int h = static_cast<int>(renderer_->height());
    lastW_ = w;
    lastH_ = h;
    menuWindow_->setPosition(w / 2 - 170, std::max(40, h / 2 - 210));
    pauseWindow_->setPosition(w / 2 - 150, std::max(40, h / 2 - 210));
    settingsWindow_->setPosition(w / 2 - settingsWindow_->width() / 2, std::max(40, h / 2 - settingsWindow_->height() / 2));
    controlsWindow_->setPosition(w / 2 - controlsWindow_->width() / 2, std::max(40, h / 2 - controlsWindow_->height() / 2));
    saveWindow_->setPosition(w / 2 - saveWindow_->width() / 2, std::max(40, h / 2 - saveWindow_->height() / 2));
    loadWindow_->setPosition(w / 2 - loadWindow_->width() / 2, std::max(40, h / 2 - loadWindow_->height() / 2));
    gameOverWindow_->setPosition(w / 2 - 190, h / 2 - 100);
    statsWindow_->setPosition(w / 2 - statsWindow_->width() / 2, std::max(30, h / 2 - statsWindow_->height() / 2));
    economyWindow_->setPosition(w / 2 - economyWindow_->width() / 2, std::max(30, h / 2 - economyWindow_->height() / 2));
    layoutSideWindows();
}

} // namespace settlers
