#pragma once

#include <array>
#include <string>
#include <vector>

namespace engine3d {

class Engine;
class AudioSystem;

/**
 * @brief Ustawienia gracza wspólne dla gier: dźwięk, okno, VSync, limit FPS, cienie.
 *
 * Zapis/odczyt w JSON (brakujące pola zostają domyślne, wartości są przycinane do zakresu),
 * stosowanie w silniku i w systemie dźwięku:
 *
 *   GameSettings settings;
 *   settings.load("save/moja_gra.json");
 *   settings.applyDisplay(engine, true);       // okno, pełny ekran, VSync, FPS, cienie
 *   settings.applyAudio(engine.getAudio());    // głośności
 *   ...
 *   settings.save("save/moja_gra.json");
 *
 * Wartości trybów: presentMode 0 FIFO (VSync) / 1 Immediate / 2 Mailbox,
 * fpsLimit 0 = bez limitu. Synchronizacja GPU zawsze używa timeline semaphores.
 */
struct GameSettings {
    // Dźwięk (głośności w procentach)
    bool musicOn = true;
    bool sfxOn = true;
    int musicVolume = 55;
    int sfxVolume = 90;
    int masterVolume = 100;
    // Ekran
    int windowW = 1440;
    int windowH = 900;
    bool fullscreen = false;
    int presentMode = 0;
    int fpsLimit = 0;
    // Jedno pole dla cieni: 0 wyłączone, 1 niskie, 2 średnie, 3 wysokie (ShadowQuality).
    // Starsze pliki z "shadows": false wczytują się jako 0.
    int shadowQuality = 3;
    bool linearFog = true; // mgła odległościowa, niezależna od mgły wojny
    bool particles = true; // efekty cząsteczkowe (dym, iskry, pył) - gra wyłącza swoje ParticleSystem
    bool antialiasing = true; // wygładzanie krawędzi FXAA (Renderer::setAntialiasing)
    bool hdr = false;      // wyjście HDR na ekran/telewizor HDR (Renderer::setHdrOutput); działa, gdy HDR jest włączony w systemie

    [[nodiscard]] bool shadowsEnabled() const { return shadowQuality > 0; }

    // false = brak pliku albo błąd (ustawienia pozostają bez zmian).
    bool load(const std::string& path);
    bool save(const std::string& path) const;

    // Głośności i wyciszenia (muzyka wyłączona = stopMusic).
    void applyAudio(AudioSystem* audio) const;
    // Okno i grafika. startup = true: tryby prezentacji/synchronizacji zmieniane tylko, gdy różnią się
    // od domyślnych (przebudowa swapchaina przy starcie jest zbędna).
    void applyDisplay(Engine& engine, bool startup) const;
    void applyPresentMode(Engine& engine) const;

    // Rozdzielczości do wyboru: typowe tryby mieszczące się w użytecznym obszarze ekranu
    // oraz wszystkie tryby pełnoekranowe zgłoszone przez SDL (także natywny, większy od obszaru bez paska zadań).
    static std::vector<std::array<int, 2>> resolutionList(const Engine& engine);
    // Etykieta listy rozdzielczości, np. "2560 x 1080 (21:9)".
    static std::string resolutionLabel(int width, int height);
    // Nazwy do list wyboru w oknie ustawień.
    static const std::vector<std::string>& presentModeNames();
    static const std::vector<std::string>& shadowQualityNames();
};

} // namespace engine3d
