#include "core/game_settings.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

// Test ustawień gracza: stare pliki JSON (dawne wartości opcji) nadal się wczytują, a zapis -> odczyt zachowuje wartości.
// Kod wyjścia różny od zera = błąd (ctest).
int main() {
    const auto path = std::filesystem::temp_directory_path() / "pyra-timeline-settings-test.json";
    bool ok = true;
    // Starsze pliki nadal się wczytują; żaden stary wybór nie steruje już rendererem.
    for (const auto& legacy : {nlohmann::json(0), nlohmann::json(1), nlohmann::json(2), nlohmann::json("Off")}) {
        {
            std::ofstream file(path);
            file << nlohmann::json{{"syncMode", legacy}, {"fpsLimit", 144}, {"presentMode", 2}};
        }
        engine3d::GameSettings settings;
        ok = settings.load(path.string()) && settings.fpsLimit == 144 && settings.presentMode == 2 && ok;
        ok = settings.save(path.string()) && ok;
        nlohmann::json saved;
        std::ifstream(path) >> saved;
        ok = !saved.contains("syncMode") && saved.at("fpsLimit") == 144 && saved.at("presentMode") == 2 && ok;
    }
    // Starszy zapis zachowuje dawny wygląd; nowy wybór przeżywa zapis i ponowne wczytanie.
    { std::ofstream file(path); file << R"({"volumetricFog":true})"; }
    engine3d::GameSettings fogSettings;
    ok = fogSettings.load(path.string()) && fogSettings.linearFog && ok;
    for (bool enabled : {true, false}) {
        fogSettings.linearFog = enabled;
        ok = fogSettings.save(path.string()) && ok;
        nlohmann::json fogSaved;
        std::ifstream(path) >> fogSaved;
        ok = !fogSaved.contains("volumetricFog") && ok;
        engine3d::GameSettings restored;
        ok = restored.load(path.string()) && restored.linearFog == enabled && ok;
    }
    {
        engine3d::GameSettings quality;
        quality.shadowQuality = 1;
        ok = quality.save(path.string()) && ok;
        engine3d::GameSettings restored;
        ok = restored.load(path.string()) && restored.shadowQuality == 1 && restored.shadowsEnabled() && ok;
    }
    {
        // Stary plik: przełącznik "shadows" wyłączony, jakość zapisana osobno -> cienie wyłączone.
        { std::ofstream file(path); file << R"({"shadows":false,"shadowQuality":3})"; }
        engine3d::GameSettings legacy;
        ok = legacy.load(path.string()) && legacy.shadowQuality == 0 && !legacy.shadowsEnabled() && ok;
        ok = legacy.save(path.string()) && ok;
        nlohmann::json saved;
        std::ifstream(path) >> saved;
        ok = !saved.contains("shadows") && saved.at("shadowQuality") == 0 && ok;
    }
    ok = engine3d::GameSettings::resolutionLabel(2560, 1080) == "2560 x 1080 (21:9)" && ok;
    ok = engine3d::GameSettings::resolutionLabel(1920, 1080) == "1920 x 1080 (16:9)" && ok;
    std::filesystem::remove(path);
    if (!ok) std::cerr << "Legacy settings migration failed\n";
    return ok ? 0 : 1;
}
