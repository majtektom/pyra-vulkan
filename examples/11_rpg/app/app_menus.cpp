// Menu gry: menu główne, pauza, sterowanie i ustawienia (wspólne okno silnika GameSettingsWindow).
#include "app/rpg_app.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>

#include "feature/audio/audio_system.h"
#include "feature/gui/game_settings_window.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_static_text.h"
#include "render/renderer.h"

namespace rpg {

using namespace engine3d;

namespace {
constexpr const char* kSettingsPath = "save/rpg_settings.json";

// Zamknięcie gry jak krzyżykiem okna (zdarzenie SDL_EVENT_QUIT).
void pushQuitEvent() {
    SDL_Event ev{};
    ev.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&ev);
}
} // namespace

// Przycisk menu z dźwiękiem kliknięcia przed akcją.
GuiButton* RpgApp::makeButton(GuiWindow* w, const std::string& name, int x, int y, int bw, const std::string& text,
                              std::function<void()> fn) {
    auto* b = new GuiButton(w, name, x, y, bw, 36);
    b->setText(text);
    b->setOnClick([this, fn = std::move(fn)]() {
        if (AudioSystem* audio = engine_.getAudio()) audio->play("ui_click", 0.6f);
        fn();
    });
    return b;
}

// Okna tworzymy raz; tryby gry tylko je pokazują i chowają.
void RpgApp::setupMenus() {
    menuWindow_ = gui_->addWindow("Amulet doliny", 0, 0, 300, 330);
    btnContinue_ = makeButton(menuWindow_, "continue", 20, 20, 260, "Kontynuuj", [this]() { setMode(Mode::Playing); });
    makeButton(menuWindow_, "new_game", 20, 70, 260, "Nowa gra", [this]() { startNewGame(); });
    makeButton(menuWindow_, "settings", 20, 120, 260, "Ustawienia", [this]() { openSubWindow(settingsUi_->window(), menuWindow_); });
    makeButton(menuWindow_, "controls", 20, 170, 260, "Sterowanie", [this]() { openSubWindow(controlsWindow_, menuWindow_); });
    makeButton(menuWindow_, "exit", 20, 230, 260, "Wyjście", []() { pushQuitEvent(); });

    pauseWindow_ = gui_->addWindow("Pauza", 0, 0, 300, 330);
    makeButton(pauseWindow_, "resume", 20, 20, 260, "Wróć do gry", [this]() { setMode(Mode::Playing); });
    makeButton(pauseWindow_, "settings", 20, 70, 260, "Ustawienia", [this]() { openSubWindow(settingsUi_->window(), pauseWindow_); });
    makeButton(pauseWindow_, "controls", 20, 120, 260, "Sterowanie", [this]() { openSubWindow(controlsWindow_, pauseWindow_); });
    makeButton(pauseWindow_, "menu", 20, 170, 260, "Menu główne", [this]() { setMode(Mode::Menu); });
    makeButton(pauseWindow_, "quit", 20, 230, 260, "Wyjście z gry", []() { pushQuitEvent(); });

    // Sterowanie: ta sama lista co pomoc F1 (controlsList w app_hud.cpp).
    const auto& controls = controlsList();
    controlsWindow_ = gui_->addWindow("Sterowanie", 0, 0, 560, 70 + static_cast<int>(controls.size()) * 26 + 50);
    int y = 16;
    int n = 0;
    for (const auto& [key, desc] : controls) {
        auto* k = new GuiStaticText(controlsWindow_, "ctl_key" + std::to_string(n), 16, y);
        k->setText(key);
        k->color_ = {0.75f, 0.9f, 1.0f, 1.0f};
        auto* d = new GuiStaticText(controlsWindow_, "ctl_desc" + std::to_string(n), 190, y);
        d->setText(desc);
        y += 26;
        ++n;
    }
    makeButton(controlsWindow_, "back", 150, y + 14, 260, "Wróć (ESC)", [this]() { closeSubWindow(); });

    settingsUi_ = std::make_unique<GameSettingsWindow>(*gui_, engine_, settings_);
    settingsUi_->onClick = [this]() {
        if (AudioSystem* audio = engine_.getAudio()) audio->play("ui_click", 0.6f);
    };
    settingsUi_->onAudioChanged = [this]() { applyAudioSettings(); };
    settingsUi_->onBack = [this]() { closeSubWindow(); };
    settingsUi_->onParticlesChanged = [this](bool on) { effects_.setEnabled(on); };   // ognisko, wybuchy, iskry
    settingsUi_->onMessage = [this](const std::string& text) { world_.messages.push_back({text, world_.time}); };

    for (GuiWindow* w : {menuWindow_, pauseWindow_, controlsWindow_}) w->setVisible(false);
}

// Ustawienia gracza z pliku (w trybach testowych zawsze domyślne - testy nie zależą od wyboru gracza
// i niczego nie nadpisują).
void RpgApp::loadSettings() {
    if (uiTest_ || autoplaySeconds_ > 0.0f) return;
    settings_.load(kSettingsPath);
}

// Zapis ustawień gracza (nie w trybach testowych).
void RpgApp::saveSettings() {
    if (uiTest_ || autoplaySeconds_ > 0.0f) return;
    settings_.fullscreen = engine_.getPlatform()->isFullscreen();
    settings_.save(kSettingsPath);
}

// Dźwięk z ustawień: głośności i wyciszenia (GameSettings::applyAudio zatrzymuje muzykę, gdy wyłączona);
// po ponownym włączeniu muzyki gra wznawia utwór pasujący do sytuacji.
void RpgApp::applyAudioSettings() {
    settings_.applyAudio(engine_.getAudio());
    const bool wasOn = musicOn_;
    musicOn_ = settings_.musicOn;
    if (musicOn_ && !wasOn) {
        currentMusic_.clear();   // wymusza ponowne odtworzenie w updateMusic
    }
}

// Otwiera podokno (ustawienia, sterowanie) w miejscu okna, do którego wróci "Wstecz".
void RpgApp::openSubWindow(GuiWindow* window, GuiWindow* returnTo) {
    if (returnTo) returnTo->setVisible(false);
    subReturn_ = returnTo;
    subWindow_ = window;
    if (window == settingsUi_->window()) settingsUi_->sync();
    window->setVisible(true);
    gui_->setActive(window->name());
}

// Zamknięcie okna podrzędnego (Wróć / ESC); po ustawieniach zapis do pliku.
void RpgApp::closeSubWindow() {
    if (!subWindow_) return;
    if (subWindow_ == settingsUi_->window()) saveSettings();
    subWindow_->setVisible(false);
    subWindow_ = nullptr;
    if (subReturn_) {
        subReturn_->setVisible(true);
        gui_->setActive(subReturn_->name());
    }
    subReturn_ = nullptr;
}

// Tryby: menu (świat żyje w tle, kamera krąży nad wioską), gra, pauza. W menu i pauzie widać kursor,
// w grze mysz obraca kamerę.
void RpgApp::setMode(Mode mode) {
    if (subWindow_) closeSubWindow();
    mode_ = mode;
    menuWindow_->setVisible(mode == Mode::Menu);
    pauseWindow_->setVisible(mode == Mode::Paused);
    btnContinue_->setVisible(gameStarted_);
    gui_->enableCursor(mode != Mode::Playing);
    if (mode == Mode::Menu) gui_->setActive(menuWindow_->name());
    if (mode == Mode::Paused) gui_->setActive(pauseWindow_->name());
}

// Nowa gra z menu (pierwsza używa świata z uruchomienia, kolejne tworzą nowy).
void RpgApp::startNewGame() {
    if (gameStarted_) newGame();   // pierwsza partia startuje na świecie utworzonym przy starcie
    gameStarted_ = true;
    setMode(Mode::Playing);
}

// Okna na środku ekranu (co klatkę - zmiana rozdzielczości i pełny ekran nie wymagają osobnej obsługi).
void RpgApp::layoutMenus() {
    const int w = static_cast<int>(screenW_), h = static_cast<int>(screenH_);
    auto center = [&](GuiWindow* win, int yOffset) {
        win->setPosition(w / 2 - win->width() / 2, std::max(40, h / 2 - win->height() / 2 + yOffset));
    };
    center(menuWindow_, 40);
    center(pauseWindow_, 0);
    center(controlsWindow_, 0);
    center(settingsUi_->window(), 0);
}

// ESC: zamyka okno podrzędne, w grze otwiera pauzę, w pauzie wraca do gry.
void RpgApp::handleMenuKeys() {
    if (!engine_.actionPressed("ui.pause")) return;
    if (subWindow_) {
        closeSubWindow();
    } else if (mode_ == Mode::Playing) {
        setMode(Mode::Paused);
    } else if (mode_ == Mode::Paused) {
        setMode(Mode::Playing);
    } else if (mode_ == Mode::Menu && gameStarted_) {
        setMode(Mode::Playing);
    }
}

} // namespace rpg
