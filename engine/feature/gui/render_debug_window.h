#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace engine3d {

class Engine;
class GuiMgr;
class GuiWindow;
class GuiCheckBox;
class GuiComboBox;
class GuiStaticText;

/**
 * @brief Panel debugowania renderera w grze: przełączniki efektów i żywy raport czasów GPU.
 *
 * Ptaszki włączają i wyłączają w trakcie gry: światła w klastrach (i mapę cieplną klastrów), GTAO, odbicia nieba
 * (IBL), światło otoczenia z nieba (SH), FXAA, bloom, zgrubne cieniowanie nieba (VRS), cienie i tryb siatki.
 * Listy "Oświetlenie" i "Cienie" przełączają między rasteryzacją a śledzeniem promieni (karta z ray query).
 * Lista "Podgląd" pokazuje zamiast obrazu dane renderera (RenderDebugView): albedo, normalne, głębię, chropowatość,
 * metaliczność, AO, emisję, lakier, samo światło, cień słońca, kaskady cieni, odbicia IBL, mapę jasności HDR.
 * Pod nimi FPS, czas klatki GPU i najdroższe przebiegi z overdrawem i liczbą trójkątów - jak "[profil GPU]"
 * w logu, ale na ekranie. Pierwsze otwarcie włącza pomiar GPU (Renderer::enableGpuProfiling), bez raportu w logu.
 *
 *   RenderDebugWindow debugUi(*gui, engine);
 *   if (e.keyPressed(SDL_SCANCODE_F6)) debugUi.toggle();
 *   debugUi.update(dt);                 // co klatkę - odświeża napisy, gdy okno jest widoczne
 *   FlyCamera::update(e, dt, 15.0f, !debugUi.visible());   // otwarty panel: mysz klika, nie obraca kamery
 *
 * Panel nie zapisuje ustawień - służy do porównań "z efektem / bez efektu" na żywo.
 */
class RenderDebugWindow {
public:
    RenderDebugWindow(GuiMgr& gui, Engine& engine);

    [[nodiscard]] GuiWindow* window() const { return window_; }
    // Pokazuje albo chowa okno (przy pokazaniu: ptaszki <- stan renderera, włączenie pomiaru GPU).
    void toggle();
    [[nodiscard]] bool visible() const;
    // Odświeża raport GPU (co 0,5 s, żeby liczby dało się przeczytać). dt w sekundach.
    void update(float dt);

private:
    void sync();
    void refreshReport();
    static std::string formatCount(uint64_t count);

    GuiMgr& gui_;
    Engine& engine_;
    GuiWindow* window_ = nullptr;
    GuiCheckBox* clusters_ = nullptr;
    GuiCheckBox* clusterHeat_ = nullptr;
    GuiCheckBox* ao_ = nullptr;
    GuiCheckBox* ibl_ = nullptr;
    GuiCheckBox* skyAmbient_ = nullptr;
    GuiCheckBox* fxaa_ = nullptr;
    GuiCheckBox* bloom_ = nullptr;
    GuiCheckBox* vrs_ = nullptr;
    GuiCheckBox* shadows_ = nullptr;
    GuiCheckBox* wireframe_ = nullptr;
    GuiCheckBox* vsync_ = nullptr;        // VSync (FIFO) albo bez czekania na monitor (Immediate)
    GuiCheckBox* fpsLimit_ = nullptr;     // limit FPS gry; wyłączenie zapamiętuje go w savedFpsLimit_
    int savedFpsLimit_ = 0;
    GuiComboBox* lighting_ = nullptr;     // oświetlenie: klasyczne / RT (Renderer::setRayTracedLighting)
    GuiComboBox* shadowMode_ = nullptr;   // cienie: mapy cieni / RT ostre / RT miękkie (setRayTracedShadows, setRayTracedSoftShadows)
    GuiComboBox* reflections_ = nullptr;  // odbicia: mapa nieba / RT (Renderer::setRayTracedReflections)
    GuiComboBox* view_ = nullptr;   // podgląd danych (Renderer::setDebugView)
    GuiComboBox* quality_ = nullptr;
    GuiComboBox* renderScale_ = nullptr;
    // Wiersze raportu GPU w trzech kolumnach (czas, nazwa przebiegu, overdraw i trójkąty) - czcionka jest
    // proporcjonalna, więc wyrównanie spacjami w jednym napisie by się rozjeżdżało.
    std::vector<std::array<GuiStaticText*, 3>> lines_;
    float refreshTimer_ = 0.0f;
    bool cursorBefore_ = true;            // stan kursora GUI przed otwarciem panelu
};

} // namespace engine3d
