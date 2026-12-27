#pragma once

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace engine3d {

class Engine;
class GuiMgr;
class GuiWindow;
class GuiCheckBox;
class GuiComboBox;
class GuiStaticText;
class GuiTrackBar;
struct GameSettings;

/**
 * @brief Gotowe okno "Ustawienia" dla gier: dźwięk, ekran, synchronizacja pionowa, limit FPS, cienie, mgła,
 *        efekty cząsteczkowe.
 *
 * Każda zmiana działa od razu (na Engine i AudioSystem) i trafia do wspólnego GameSettings gry - gra tylko
 * zapisuje je do pliku przy zamknięciu okna. Wspólne dla 10_settlers i 11_rpg, żeby każda gra nie pisała
 * tych samych 150 linii od nowa.
 *
 *   GameSettingsWindow settingsUi(*gui, engine, settings);
 *   settingsUi.onBack = [&] { settings.save(path); pokazMenu(); };
 *   settingsUi.onClick = [&] { audio->play("click"); };      // opcjonalnie: dźwięk przycisków
 *   ...
 *   settingsUi.sync();                                       // przed pokazaniem okna
 *   settingsUi.window()->setVisible(true);
 *
 * Układ widgetów jest stały (testy UI klikają w znane miejsca): okno 520 x 600, sekcje DŹWIĘK i GRAFIKA.
 */
class GameSettingsWindow {
public:
    GameSettingsWindow(GuiMgr& gui, Engine& engine, GameSettings& settings);

    [[nodiscard]] GuiWindow* window() const { return window_; }
    // Widgety <- bieżące ustawienia (wołać przy otwarciu okna).
    void sync();
    // Stosuje całość: dźwięk, okno, VSync, FPS, cienie, mgłę liniową (start gry, przycisk "Domyślne").
    void applyAll(bool startup);
    // Zaznaczenie pola "Muzyka" bez wywoływania zmian (np. gdy gra przełącza muzykę klawiszem).
    void setMusicChecked(bool on);
    // Rozdzielczości na liście (kolejność jak w polu wyboru).
    [[nodiscard]] const std::vector<std::array<int, 2>>& resolutions() const { return resolutions_; }

    std::function<void()> onBack;                         // przycisk "Wróć"
    std::function<void()> onClick;                        // każdy przycisk okna (dźwięk kliknięcia)
    std::function<void()> onAudioChanged;                 // po zmianie dźwięku (domyślnie: settings.applyAudio)
    std::function<void(const std::string&)> onMessage;   // komunikat dla gracza (np. nowy tryb pełnoekranowy)
    // Przełączenie efektów cząsteczkowych (pole "Cząsteczki") - gra włącza/wyłącza swoje ParticleSystem.
    std::function<void(bool)> onParticlesChanged;

private:
    void applyAudio();
    GuiStaticText* label(int x, int y, const std::string& text, const std::array<float, 4>& color = {1, 1, 1, 1});

    GuiMgr& gui_;
    Engine& engine_;
    GameSettings& settings_;
    GuiWindow* window_ = nullptr;
    std::vector<std::array<int, 2>> resolutions_;
    GuiCheckBox* checkMusic_ = nullptr;
    GuiCheckBox* checkSfx_ = nullptr;
    GuiCheckBox* checkFullscreen_ = nullptr;
    GuiCheckBox* checkShadows_ = nullptr;
    GuiCheckBox* checkLinearFog_ = nullptr;
    GuiCheckBox* checkParticles_ = nullptr;
    GuiCheckBox* checkHdr_ = nullptr;
    GuiCheckBox* checkAntialiasing_ = nullptr;
    GuiTrackBar* barMusicVol_ = nullptr;
    GuiTrackBar* barSfxVol_ = nullptr;
    GuiTrackBar* barMasterVol_ = nullptr;
    GuiStaticText* lblMusicVol_ = nullptr;
    GuiStaticText* lblSfxVol_ = nullptr;
    GuiStaticText* lblMasterVol_ = nullptr;
    GuiComboBox* comboResolution_ = nullptr;
    GuiComboBox* comboPresent_ = nullptr;
    GuiComboBox* comboFps_ = nullptr;
    GuiComboBox* comboShadowQuality_ = nullptr;
    GuiComboBox* comboQuality_ = nullptr;
};

} // namespace engine3d
