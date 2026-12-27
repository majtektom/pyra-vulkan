#include "app/game_settings.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numeric>
#include <fstream>

#include <nlohmann/json.hpp>

#include "app/engine.h"
#include "core/logger.h"
#include "feature/audio/audio_system.h"
#include "render/renderer.h"

namespace engine3d {

bool GameSettings::load(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    try {
        nlohmann::json j;
        f >> j;
        GameSettings s;
        s.musicOn = j.value("musicOn", s.musicOn);
        s.sfxOn = j.value("sfxOn", s.sfxOn);
        s.musicVolume = std::clamp(j.value("musicVolume", s.musicVolume), 0, 100);
        s.sfxVolume = std::clamp(j.value("sfxVolume", s.sfxVolume), 0, 100);
        s.masterVolume = std::clamp(j.value("masterVolume", s.masterVolume), 0, 100);
        s.windowW = std::clamp(j.value("windowW", s.windowW), 640, 7680);
        s.windowH = std::clamp(j.value("windowH", s.windowH), 480, 4320);
        s.fullscreen = j.value("fullscreen", s.fullscreen);
        s.presentMode = std::clamp(j.value("presentMode", s.presentMode), 0, 2);
        s.fpsLimit = std::clamp(j.value("fpsLimit", s.fpsLimit), 0, 1000);
        s.shadowQuality = std::clamp(j.value("shadowQuality", s.shadowQuality), 0, 3);
        s.graphicsQuality = std::clamp(j.value("graphicsQuality", s.graphicsQuality), kAutomaticQuality, 2);
        // Migracja: dawny przełącznik "shadows" = false oznaczał brak cieni niezależnie od jakości.
        if (!j.value("shadows", true)) s.shadowQuality = 0;
        s.linearFog = j.value("linearFog", s.linearFog);
        s.particles = j.value("particles", s.particles);
        s.hdr = j.value("hdr", s.hdr);
        s.antialiasing = j.value("antialiasing", s.antialiasing);
        *this = s;
        LOG_INFO("Wczytano ustawienia z {}", path);
        return true;
    } catch (const std::exception& ex) {
        LOG_WARN("Nie udało się wczytać ustawień {}: {}", path, ex.what());
        return false;
    }
}

// Zapis ustawień do JSON (czytelny, z wcięciami). Błąd zapisu to tylko ostrzeżenie - gra działa dalej.
bool GameSettings::save(const std::string& path) const {
    const nlohmann::json j = {
        {"musicOn", musicOn},         {"sfxOn", sfxOn},           {"musicVolume", musicVolume},
        {"sfxVolume", sfxVolume},     {"masterVolume", masterVolume}, {"windowW", windowW},
        {"windowH", windowH},         {"fullscreen", fullscreen}, {"presentMode", presentMode},
        {"fpsLimit", fpsLimit},     {"shadowQuality", shadowQuality}, {"graphicsQuality", graphicsQuality},
        {"linearFog", linearFog},     {"particles", particles},   {"hdr", hdr},
        {"antialiasing", antialiasing},
    };
    std::error_code ec;
    const auto dir = std::filesystem::path(path).parent_path();
    if (!dir.empty()) std::filesystem::create_directories(dir, ec);
    std::ofstream f(path);
    if (!f) {
        LOG_WARN("Nie można zapisać ustawień do {}", path);
        return false;
    }
    f << j.dump(2);
    return true;
}

void GameSettings::applyAudio(AudioSystem* audio) const {
    if (!audio) return;
    audio->setMasterVolume(static_cast<float>(masterVolume) / 100.0f);
    audio->setMusicVolume(static_cast<float>(musicVolume) / 100.0f);
    audio->setSfxVolume(sfxOn ? static_cast<float>(sfxVolume) / 100.0f : 0.0f);
    if (!musicOn) audio->stopMusic(0.6f);
}

// Tryb VSync z listy w oknie ustawień: 0 FIFO (VSync), 1 IMMEDIATE (bez czekania), 2 MAILBOX (bez rozrywania obrazu).
void GameSettings::applyPresentMode(Engine& engine) const {
    static const PresentMode modes[] = {PresentMode::Fifo, PresentMode::Immediate, PresentMode::Mailbox};
    engine.getRenderer()->setPresentMode(modes[std::clamp(presentMode, 0, 2)]);
}

void GameSettings::resolveAutomaticQuality(const Engine& engine) {
    if (graphicsQuality != kAutomaticQuality) return;
    const GraphicsQuality recommended = engine.getRenderer()->recommendedQuality();
    graphicsQuality = static_cast<int>(recommended);
    shadowQuality = std::min(shadowQuality, static_cast<int>(graphicsQualityPreset(recommended).shadows));
}

void GameSettings::selectGraphicsQuality(int quality) {
    graphicsQuality = std::clamp(quality, 0, 2);
    shadowQuality = static_cast<int>(graphicsQualityPreset(static_cast<GraphicsQuality>(graphicsQuality)).shadows);
}

void GameSettings::applyDisplay(Engine& engine, bool startup) {
    resolveAutomaticQuality(engine);
    engine.getRenderer()->setGraphicsQuality(static_cast<GraphicsQuality>(std::clamp(graphicsQuality, 0, 2)));
    engine.getRenderer()->setShadowQuality(static_cast<ShadowQuality>(std::clamp(shadowQuality, 0, 3)));
    engine.setFrameRateLimit(fpsLimit);
    if (!startup || presentMode != 0) applyPresentMode(engine);
    Renderer* r = engine.getRenderer();
    if (r) r->setHdrOutput(hdr);   // bez zmiany - nic nie robi; zmiana - nowy swapchain
    if (r) r->setAntialiasing(antialiasing);
    const bool sizeDiffers = r && (static_cast<int>(r->width()) != windowW || static_cast<int>(r->height()) != windowH);
    const bool wasFullscreen = engine.getPlatform()->isFullscreen();
    if (fullscreen) {
        // Najpierw ustawiamy rozmiar okna (preferowany tryb), potem wchodzimy w pełny ekran.
        if (!wasFullscreen && sizeDiffers) engine.getPlatform()->setWindowSize(static_cast<uint32_t>(windowW), static_cast<uint32_t>(windowH));
        if (!wasFullscreen) engine.getPlatform()->setFullscreen(true);
        else if (sizeDiffers) engine.getPlatform()->setWindowSize(static_cast<uint32_t>(windowW), static_cast<uint32_t>(windowH));
    } else {
        if (wasFullscreen) engine.getPlatform()->setFullscreen(false);
        if (sizeDiffers) engine.getPlatform()->setWindowSize(static_cast<uint32_t>(windowW), static_cast<uint32_t>(windowH));
    }
}

std::vector<std::array<int, 2>> GameSettings::resolutionList(const Engine& engine) {
    // Typowe tryby (w tym 21:9 i 32:9) + tryby zgłoszone przez SDL dla bieżącego ekranu.
    static const int fallback[][2] = {{1024, 768},   {1280, 720},   {1280, 800},   {1366, 768},  {1440, 900},
                                      {1600, 900},   {1680, 1050},  {1920, 1080},  {1920, 1200}, {2560, 1080},
                                      {2560, 1440},  {3440, 1440},  {3840, 1600},  {3840, 2160}, {5120, 1440},
                                      {5120, 2160}};
    uint32_t dw = 0, dh = 0;
    const bool known = engine.getPlatform()->usableDisplaySize(dw, dh);
    std::vector<std::array<int, 2>> out;
    auto add = [&](int w, int h, bool fitUsableArea) {
        if (w <= 0 || h <= 0) return;
        if (fitUsableArea && known && (static_cast<uint32_t>(w) > dw || static_cast<uint32_t>(h) > dh)) return;
        if (std::find(out.begin(), out.end(), std::array<int, 2>{w, h}) == out.end()) out.push_back({w, h});
    };
    // Lista zapasowa: tylko to, co zmieści się w oknie obok paska zadań.
    for (const auto& m : fallback) add(m[0], m[1], true);
    // Tryby SDL bez filtra: użyteczny obszar (np. 1920x1036 z panelem) jest mniejszy od ekranu,
    // a natywny tryb 1920x1080 musi zostać na liście dla pełnego ekranu.
    for (const auto& m : engine.getPlatform()->fullscreenDisplayModes()) add(m[0], m[1], false);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a[0] == b[0] ? a[1] < b[1] : a[0] < b[0];
    });
    if (out.empty()) out.push_back({1280, 720});
    return out;
}

const std::vector<std::string>& GameSettings::presentModeNames() {
    static const std::vector<std::string> names = {"FIFO - VSync włączony", "Immediate - VSync wyłączony",
                                                    "Mailbox - potrójne buforowanie"};
    return names;
}

std::string GameSettings::resolutionLabel(int width, int height) {
    if (width <= 0 || height <= 0) return std::to_string(width) + " x " + std::to_string(height);
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    struct KnownRatio {
        float value;
        const char* name;
    };
    static const KnownRatio ratios[] = {
        {16.0f / 9.0f, "16:9"},   {21.0f / 9.0f, "21:9"}, {32.0f / 9.0f, "32:9"},
        {16.0f / 10.0f, "16:10"}, {4.0f / 3.0f, "4:3"},   {5.0f / 4.0f, "5:4"},
        {3.0f / 2.0f, "3:2"},     {1.0f, "1:1"},
    };
    const char* ratio = nullptr;
    float best = 1e9f;
    for (const auto& known : ratios) {
        const float diff = std::abs(aspect - known.value);
        if (diff < best) {
            best = diff;
            ratio = known.name;
        }
    }
    // Tolerancja obejmuje 2560x1080 (64:27), które producenci nazywają 21:9.
    if (best > 0.08f) {
        const int divisor = std::gcd(width, height);
        // Dziwna proporcja - pokaż skróconą postać, np. 1280x1024 -> 5:4 albo 1600x1024 -> 25:16.
        return std::to_string(width) + " x " + std::to_string(height) + " (" +
               std::to_string(width / divisor) + ":" + std::to_string(height / divisor) + ")";
    }
    return std::to_string(width) + " x " + std::to_string(height) + " (" + ratio + ")";
}

// Nazwy poziomów jakości grafiki do listy wyboru (indeks = graphicsQuality).
const std::vector<std::string>& GameSettings::graphicsQualityNames() {
    static const std::vector<std::string> names = {graphicsQualityName(GraphicsQuality::Low), graphicsQualityName(GraphicsQuality::Medium),
                                                   graphicsQualityName(GraphicsQuality::High)};
    return names;
}

// Nazwy presetów cieni do listy wyboru (indeks = shadowQuality).
const std::vector<std::string>& GameSettings::shadowQualityNames() {
    static const std::vector<std::string> names = {"Wyłączone", "Niskie", "Średnie", "Wysokie"};
    return names;
}


} // namespace engine3d
