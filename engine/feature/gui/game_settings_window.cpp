// Okno "Ustawienia" wspólne dla gier: widgety połączone z GameSettings, zmiany stosowane od razu.
#include "feature/gui/game_settings_window.h"

#include <algorithm>
#include <cstdlib>

#include "app/engine.h"
#include "app/game_settings.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_check_box.h"
#include "feature/gui/gui_combo_box.h"
#include "feature/gui/gui_static_text.h"
#include "feature/gui/gui_track_bar.h"
#include "render/renderer.h"

namespace engine3d {

namespace {
constexpr int kFpsLimits[] = {0, 30, 60, 120, 144};
}

// Napis w oknie ustawień (unikalna nazwa z licznika - nazwy widgetów muszą być różne).
GuiStaticText* GameSettingsWindow::label(int x, int y, const std::string& text, const std::array<float, 4>& color) {
    static int counter = 0;
    auto* s = new GuiStaticText(window_, "settings_lbl" + std::to_string(++counter), x, y);
    s->setText(text);
    s->color_ = color;
    return s;
}

// Zmiana dźwięku: gra może obsłużyć ją sama (onAudioChanged), inaczej ustawienia trafiają wprost do AudioSystem.
void GameSettingsWindow::applyAudio() {
    if (onAudioChanged) onAudioChanged();
    else settings_.applyAudio(engine_.getAudio());
}

// Okno: dźwięk (pola wyboru i suwaki) oraz grafika (pełny ekran, cienie, listy rozwijane: rozdzielczość,
// synchronizacja pionowa, limit FPS, jakość cieni; mgła liniowa, cząsteczki). Każda zmiana działa od razu.
GameSettingsWindow::GameSettingsWindow(GuiMgr& gui, Engine& engine, GameSettings& settings)
    : gui_(gui), engine_(engine), settings_(settings) {
    window_ = gui_.addWindow("Ustawienia", 0, 0, 520, 600);
    GuiWindow* w = window_;
    const std::array<float, 4> header{1.0f, 0.9f, 0.6f, 1.0f};
    int y = 10;

    label(12, y, "DŹWIĘK", header);
    y += 26;
    checkMusic_ = new GuiCheckBox(w, "music_on", 12, y);
    checkMusic_->setText("Muzyka");
    checkMusic_->setOnToggle([this](bool on) {
        settings_.musicOn = on;
        applyAudio();
    });
    checkSfx_ = new GuiCheckBox(w, "sfx_on", 262, y);
    checkSfx_->setText("Efekty dźwiękowe");
    checkSfx_->setOnToggle([this](bool on) {
        settings_.sfxOn = on;
        applyAudio();
    });
    y += 34;
    auto slider = [&](const char* name, int& value, GuiStaticText*& lbl, GuiTrackBar*& bar, const char* caption) {
        lbl = label(12, y, "");
        bar = new GuiTrackBar(w, name, 250, y - 3, 250, 0, 100);
        bar->setOnChange([this, &value, lbl, caption](int v) {
            value = v;
            lbl->setText(std::string(caption) + ": " + std::to_string(v) + "%");
            applyAudio();
        });
        y += 34;
    };
    slider("vol_music", settings_.musicVolume, lblMusicVol_, barMusicVol_, "Głośność muzyki");
    slider("vol_sfx", settings_.sfxVolume, lblSfxVol_, barSfxVol_, "Głośność efektów");
    slider("vol_master", settings_.masterVolume, lblMasterVol_, barMasterVol_, "Głośność ogólna");

    y += 10;
    label(12, y, "GRAFIKA", header);
    y += 26;
    checkFullscreen_ = new GuiCheckBox(w, "fullscreen", 12, y);
    checkFullscreen_->setText("Pełny ekran");
    checkFullscreen_->setOnToggle([this](bool on) {
        settings_.fullscreen = on;
        engine_.getPlatform()->setFullscreen(on);
    });
    checkShadows_ = new GuiCheckBox(w, "shadows", 262, y);
    checkShadows_->setText("Cienie");
    checkShadows_->setOnToggle([this](bool on) {
        // Renderer pamięta ostatni preset - włączenie wraca do niego (np. "Średnie"), nie zawsze do "Wysokie".
        engine_.getRenderer()->setShadowsEnabled(on);
        settings_.shadowQuality = static_cast<int>(engine_.getRenderer()->shadowQuality());
        if (comboShadowQuality_) comboShadowQuality_->setSelected(settings_.shadowQuality);
    });
    y += 44;

    // Listy rozwijane od dołu do góry w kolejności tworzenia, żeby rozwinięta lista przykrywała niższe.
    const int comboY[3] = {y + 4, y + 60, y + 116};
    label(12, comboY[0] - 18, "Rozdzielczość okna");
    label(12, comboY[1] - 18, "Synchronizacja pionowa");
    label(12, comboY[2] - 18, "Limit klatek (FPS)");

    // HDR obok list (przed nimi - rozwinięta lista leży wtedy nad nim). Ekran musi mieć HDR włączony w systemie;
    // gdy swapchain HDR się nie uda, ptaszek wraca i gracz dostaje podpowiedź.
    checkHdr_ = new GuiCheckBox(w, "hdr", 340, comboY[1]);
    checkHdr_->setText("HDR");
    checkHdr_->setOnToggle([this](bool on) {
        Renderer* r = engine_.getRenderer();
        if (!r) return;
        r->setHdrOutput(on);
        const bool active = r->hdrOutputActive();
        settings_.hdr = active;
        checkHdr_->setChecked(active);
        if (on && !active && onMessage) onMessage("Ekran nie obsługuje HDR (włącz HDR w ustawieniach systemu)");
        else if (active && r->hdrHeadroom() <= 1.0f && onMessage)
            onMessage("HDR włączony, ale okno jest na ekranie bez HDR - przenieś je na ekran z HDR");
    });

    // Wygładzanie krawędzi (FXAA) obok limitu klatek - działa od razu, bez przebudowy.
    checkAntialiasing_ = new GuiCheckBox(w, "antialiasing", 340, comboY[2]);
    checkAntialiasing_->setText("Wygładzanie");
    checkAntialiasing_->setOnToggle([this](bool on) {
        settings_.antialiasing = on;
        if (Renderer* r = engine_.getRenderer()) r->setAntialiasing(on);
    });

    // Jakość grafiki (cały poziom: rozdzielczość sceny, cienie, chmury, mgła, siatki) po prawej od rozdzielczości.
    label(340, comboY[0] - 18, "Jakość grafiki");
    comboQuality_ = new GuiComboBox(w, "graphics_quality", 340, comboY[0], 160);
    for (const auto& name : GameSettings::graphicsQualityNames()) comboQuality_->addItem(name);
    comboQuality_->setOnSelect([this](const std::string&) {
        settings_.selectGraphicsQuality(comboQuality_->selectedIdx());
        engine_.getRenderer()->setGraphicsQuality(static_cast<GraphicsQuality>(settings_.graphicsQuality));
        engine_.getRenderer()->setShadowQuality(static_cast<ShadowQuality>(settings_.shadowQuality));
        checkShadows_->setChecked(settings_.shadowsEnabled());
        comboShadowQuality_->setSelected(settings_.shadowQuality);
    });

    comboFps_ = new GuiComboBox(w, "fps", 12, comboY[2], 300);
    for (const char* s : {"Bez limitu", "30 FPS", "60 FPS", "120 FPS", "144 FPS"}) comboFps_->addItem(s);
    comboFps_->setOnSelect([this](const std::string&) {
        settings_.fpsLimit = kFpsLimits[std::clamp(comboFps_->selectedIdx(), 0, 4)];
        engine_.setFrameRateLimit(settings_.fpsLimit);
    });
    comboPresent_ = new GuiComboBox(w, "present", 12, comboY[1], 300);
    for (const auto& s : GameSettings::presentModeNames()) comboPresent_->addItem(s);
    comboPresent_->setOnSelect([this](const std::string&) {
        settings_.presentMode = comboPresent_->selectedIdx();
        settings_.applyPresentMode(engine_);
    });
    resolutions_ = GameSettings::resolutionList(engine_);
    comboResolution_ = new GuiComboBox(w, "resolution", 12, comboY[0], 300);
    for (const auto& r : resolutions_) comboResolution_->addItem(GameSettings::resolutionLabel(r[0], r[1]));
    comboResolution_->setOnSelect([this](const std::string&) {
        const int i = std::clamp(comboResolution_->selectedIdx(), 0, static_cast<int>(resolutions_.size()) - 1);
        settings_.windowW = resolutions_[i][0];
        settings_.windowH = resolutions_[i][1];
        engine_.getPlatform()->setWindowSize(static_cast<uint32_t>(settings_.windowW), static_cast<uint32_t>(settings_.windowH));
        if (engine_.getPlatform()->isFullscreen() && onMessage) {
            onMessage("Tryb pełnoekranowy: " + std::to_string(settings_.windowW) + "x" + std::to_string(settings_.windowH));
        }
    });

    label(12, 480, "Jakość cieni");
    comboShadowQuality_ = new GuiComboBox(w, "shadow_quality", 12, 500, 300);
    for (const auto& name : GameSettings::shadowQualityNames()) comboShadowQuality_->addItem(name);
    comboShadowQuality_->setOnSelect([this](const std::string&) {
        const int index = std::clamp(comboShadowQuality_->selectedIdx(), 0, 3);
        settings_.shadowQuality = index;
        checkShadows_->setChecked(index > 0);
        engine_.getRenderer()->setShadowQuality(static_cast<ShadowQuality>(index));
    });

    checkLinearFog_ = new GuiCheckBox(w, "linear_fog", 12, 452);
    checkLinearFog_->setText("Mgła liniowa");
    checkLinearFog_->setOnToggle([this](bool on) {
        settings_.linearFog = on;
        engine_.getRenderer()->setFogEnabled(on);
    });

    // Efekty cząsteczkowe należą do gry (własne ParticleSystem) - okno tylko zmienia ustawienie i daje znać.
    checkParticles_ = new GuiCheckBox(w, "particles", 262, 452);
    checkParticles_->setText("Cząsteczki");
    checkParticles_->setOnToggle([this](bool on) {
        settings_.particles = on;
        if (onParticlesChanged) onParticlesChanged(on);
    });

    auto button = [this, w](const std::string& name, int x, const std::string& text, std::function<void()> fn) {
        auto* b = new GuiButton(w, name, x, 548, 200, 36);
        b->setText(text);
        b->setOnClick([this, fn = std::move(fn)]() {
            if (onClick) onClick();
            fn();
        });
    };
    button("defaults", 12, "Domyślne", [this]() {
        settings_ = GameSettings{};
        applyAll(false);
        sync();
    });
    button("back", 300, "Wróć (ESC)", [this]() {
        if (onBack) onBack();
    });
    w->setVisible(false);
}

void GameSettingsWindow::applyAll(bool startup) {
    applyAudio();
    settings_.applyDisplay(engine_, startup);
    engine_.getRenderer()->setFogEnabled(settings_.linearFog);
    if (onParticlesChanged) onParticlesChanged(settings_.particles);
}

void GameSettingsWindow::setMusicChecked(bool on) {
    if (checkMusic_) checkMusic_->setChecked(on);
}

void GameSettingsWindow::sync() {
    checkMusic_->setChecked(settings_.musicOn);
    checkSfx_->setChecked(settings_.sfxOn);
    barMusicVol_->setValue(settings_.musicVolume);
    barSfxVol_->setValue(settings_.sfxVolume);
    barMasterVol_->setValue(settings_.masterVolume);
    lblMusicVol_->setText("Głośność muzyki: " + std::to_string(settings_.musicVolume) + "%");
    lblSfxVol_->setText("Głośność efektów: " + std::to_string(settings_.sfxVolume) + "%");
    lblMasterVol_->setText("Głośność ogólna: " + std::to_string(settings_.masterVolume) + "%");
    checkFullscreen_->setChecked(engine_.getPlatform()->isFullscreen());
    checkShadows_->setChecked(settings_.shadowsEnabled());
    checkLinearFog_->setChecked(settings_.linearFog);
    checkParticles_->setChecked(settings_.particles);
    checkHdr_->setChecked(engine_.getRenderer() && engine_.getRenderer()->hdrOutputActive());
    checkAntialiasing_->setChecked(engine_.getRenderer() ? engine_.getRenderer()->antialiasing() : settings_.antialiasing);
    comboShadowQuality_->setSelected(std::clamp(settings_.shadowQuality, 0, 3));
    if (engine_.getRenderer()) comboQuality_->setSelected(static_cast<int>(engine_.getRenderer()->graphicsQuality()));
    comboPresent_->setSelected(settings_.presentMode);
    for (int i = 0; i < 5; ++i) {
        if (kFpsLimits[i] == settings_.fpsLimit) comboFps_->setSelected(i);
    }
    // Rozdzielczość: najbliższa z listy względem aktualnego okna.
    Renderer* r = engine_.getRenderer();
    if (!r) return;
    int best = 0;
    long bestDiff = -1;
    for (size_t i = 0; i < resolutions_.size(); ++i) {
        const long d = std::labs(resolutions_[i][0] - static_cast<long>(r->width())) +
                       std::labs(resolutions_[i][1] - static_cast<long>(r->height()));
        if (bestDiff < 0 || d < bestDiff) {
            bestDiff = d;
            best = static_cast<int>(i);
        }
    }
    comboResolution_->setSelected(best);
}

} // namespace engine3d
