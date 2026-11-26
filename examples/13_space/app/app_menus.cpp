// Menu główne, pauza, sterowanie i ustawienia (wspólne okno silnika).
#include <SDL3/SDL.h>

#include "app/space_app.h"
#include "feature/audio/audio_system.h"
#include "feature/gui/game_settings_window.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_static_text.h"

namespace space {

using namespace engine3d;

namespace {
constexpr const char* kSettingsPath = "save/space_settings.json";
}

void SpaceApp::setupMenus() {
    GuiTheme th;   // chłodny, "kosmiczny" motyw okien
    th.windowBorder = {0.22f, 0.42f, 0.58f, 0.95f};
    th.windowTitle = {0.06f, 0.14f, 0.22f, 0.97f};
    th.windowBg = {0.025f, 0.045f, 0.075f, 0.94f};
    th.titleText = {0.6f, 0.9f, 1.0f, 1.0f};
    th.controlBorder = {0.2f, 0.36f, 0.5f, 1.0f};
    th.controlBg = {0.06f, 0.10f, 0.16f, 0.95f};
    th.controlHover = {0.12f, 0.24f, 0.36f, 0.98f};
    th.controlActive = {0.12f, 0.42f, 0.58f, 1.0f};
    th.accent = {0.4f, 0.86f, 1.0f, 1.0f};
    th.checkMark = {0.4f, 0.86f, 1.0f, 1.0f};
    th.listSelection = {0.1f, 0.26f, 0.38f, 0.98f};
    th.listHover = {0.08f, 0.18f, 0.28f, 0.98f};
    th.scrollThumb = {0.3f, 0.6f, 0.8f, 1.0f};
    gui_->setTheme(th);

    auto addButton = [&](GuiWindow* w, const std::string& name, int y, const std::string& label, std::function<void()> fn, int x = 20) {
        auto* b = new GuiButton(w, name, x, y, 280, 34);
        b->setText(label);
        b->setOnClick([this, fn = std::move(fn)]() {
            engine_.getAudio()->play("click", 0.5f);
            fn();
        });
        return b;
    };
    auto start = [this](MissionKind mission) {
        newGame(mission);
        setMode(Mode::Flight);
    };
    // Dwie kolumny: misje (z wyborem drugiego stopnia) i ćwiczenia.
    menuWindow_ = gui_->addWindow("Szlak Orbitalny", 0, 0, 620, 480);
    const struct { const char* name; const char* label; MissionKind mission; } missions[] = {
        {"tutorial", "Samouczek: pierwsza orbita", MissionKind::Tutorial},
        {"new", "Misja: na Rdzę i z powrotem", MissionKind::Full},
        {"inner", "Misja: na Żar i z powrotem", MissionKind::FullInner},
        {"orbit", "Misja z orbity Modrej", MissionKind::FromOrbit},
        {"return", "Misja: powrót z Rdzy na Modrą", MissionKind::ReturnFromTarget},
    }, exercises[] = {
        {"landing", "Lądowanie na Rdzy", MissionKind::LandTarget},
        {"landinner", "Lądowanie na Żarze", MissionKind::LandInner},
        {"moon", "Lądowanie na Perle", MissionKind::LandMoon},
        {"ash", "Lądowanie na Popiele", MissionKind::LandInnerMoon},
        {"home", "Lądowanie na Modrej", MissionKind::LandHome},
        {"base", "Lądowanie przy bazie", MissionKind::LandBase},
        {"dock", "Cumowanie na orbicie", MissionKind::Docking},
        {"polar", "Start na orbitę biegunową", MissionKind::PolarOrbit},
        {"plane", "Zmiana nachylenia orbity", MissionKind::PlaneChange},
    };
    int row = 16;
    for (const auto& m : missions) {
        addButton(menuWindow_, m.name, row, m.label, [start, kind = m.mission]() { start(kind); });
        row += 40;
    }
    // Wybór dla misji: odrzucać drugi stopień (po staremu) czy zostawiać go na orbicie i do niego wracać.
    keepStageButton_ = addButton(menuWindow_, "keepstage", row + 8, "", [this]() {
        keepStage_ = !keepStage_;
        keepStageButton_->setText(keepStage_ ? "Stopień 2: zostaje, cumowanie" : "Stopień 2: odrzucany (łatwiej)");
    });
    keepStageButton_->setText("Stopień 2: odrzucany (łatwiej)");
    int exRow = 16;
    for (const auto& m : exercises) {
        addButton(menuWindow_, m.name, exRow, std::string("Ćwiczenie: ") + m.label, [start, kind = m.mission]() { start(kind); }, 320);
        exRow += 40;
    }
    addButton(menuWindow_, "settings", 344, "Ustawienia", [this]() {
        menuWindow_->setVisible(false);
        settingsFrom_ = menuWindow_;
        settingsUi_->sync();
        settingsUi_->window()->setVisible(true);
    });
    addButton(menuWindow_, "help", 384, "Sterowanie", [this]() { showHelp_ = !showHelp_; });
    addButton(menuWindow_, "quit", 432, "Wyjście", [this]() { engine_.requestQuit(); });

    pauseWindow_ = gui_->addWindow("Pauza", 0, 0, 320, 300);
    addButton(pauseWindow_, "resume", 16, "Wróć do lotu", [this]() { setMode(Mode::Flight); });
    addButton(pauseWindow_, "restart", 62, "Nowy lot z wyrzutni", [=, this]() { start(MissionKind::Full); });
    addButton(pauseWindow_, "settings2", 108, "Ustawienia", [this]() {
        pauseWindow_->setVisible(false);
        settingsFrom_ = pauseWindow_;
        settingsUi_->sync();
        settingsUi_->window()->setVisible(true);
    });
    addButton(pauseWindow_, "menu", 154, "Menu główne", [this]() { showMenu(); });
    addButton(pauseWindow_, "quit2", 214, "Wyjście", [this]() { engine_.requestQuit(); });

    settingsUi_ = std::make_unique<GameSettingsWindow>(*gui_, engine_, settings_);
    settingsUi_->onBack = [this]() {
        if (!test_) settings_.save(kSettingsPath);
        settingsUi_->window()->setVisible(false);
        if (settingsFrom_) settingsFrom_->setVisible(true);
    };
    settingsUi_->onClick = [this]() { engine_.getAudio()->play("click", 0.5f); };
    settingsUi_->window()->setVisible(false);
    pauseWindow_->setVisible(false);
}

void SpaceApp::layoutMenus() {
    const int w = static_cast<int>(screenW_), h = static_cast<int>(screenH_);
    for (GuiWindow* win : {menuWindow_, pauseWindow_}) win->setPosition((w - win->width()) / 2, (h - win->height()) / 2 + (win == menuWindow_ ? h / 12 : 0));
    GuiWindow* s = settingsUi_->window();
    s->setPosition((w - s->width()) / 2, (h - s->height()) / 2);
}

void SpaceApp::showMenu() {
    newGame();
    setMode(Mode::Menu);
}

void SpaceApp::setMode(Mode m) {
    mode_ = m;
    showHelp_ = false;
    map_ = false;
    menuWindow_->setVisible(m == Mode::Menu);
    pauseWindow_->setVisible(m == Mode::Paused);
    settingsUi_->window()->setVisible(false);
    if (m == Mode::Menu) {
        camYaw_ = 2.6f;
        camPitch_ = 0.10f;
        camDist_ = camDistTarget_ = 70.0f;
    }
}

} // namespace space
