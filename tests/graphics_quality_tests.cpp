#include "render/graphics_quality.h"

#include <filesystem>
#include <fstream>
#include <iostream>

#include "app/game_settings.h"

using namespace engine3d;

namespace {

int failures = 0;

// Wypisuje i liczy niespełniony warunek.
void check(bool condition, const char* what) {
    if (condition) return;
    std::cerr << "BŁĄD: " << what << "\n";
    ++failures;
}

// Wysoka to pełny obraz, a każdy niższy poziom w niczym nie jest droższy od wyższego.
void presetTests() {
    const auto low = graphicsQualityPreset(GraphicsQuality::Low);
    const auto medium = graphicsQualityPreset(GraphicsQuality::Medium);
    const auto high = graphicsQualityPreset(GraphicsQuality::High);
    check(high.renderScale == 1.0f && high.cloudDetail == 2 && high.fogGridDivisor == 2 && high.lodScale == 1.0f &&
              high.terrainTessellation == 1.0f && high.ambientOcclusion && high.bloom && high.waterReflections,
          "wysoka = pełny obraz");
    for (const auto& [cheap, rich] : {std::pair{low, medium}, std::pair{medium, high}}) {
        check(cheap.renderScale < rich.renderScale && cheap.renderScale >= kMinRenderScale, "skala rozdzielczości");
        check(cheap.shadows < rich.shadows && cheap.shadows != ShadowQuality::Off, "cienie słabsze, ale są");
        check(cheap.cloudDetail < rich.cloudDetail && cheap.fogGridDivisor > rich.fogGridDivisor, "chmury i mgła");
        check(cheap.lodScale < rich.lodScale && cheap.meshDetailPixels > rich.meshDetailPixels, "gęstość siatek");
        check(cheap.terrainTessellation < rich.terrainTessellation, "teselacja terenu");
    }
}

// Dobór do karty i rozmiar obrazu sceny.
void recommendationTests() {
    constexpr uint64_t gigabyte = 1024ull * 1024 * 1024;
    check(recommendGraphicsQuality(false, 16 * gigabyte) == GraphicsQuality::Low, "układ zintegrowany - niska");
    check(recommendGraphicsQuality(true, 2 * gigabyte) == GraphicsQuality::Medium, "mała karta - średnia");
    check(recommendGraphicsQuality(true, 8 * gigabyte) == GraphicsQuality::High, "duża karta - wysoka");
    check(scaledExtent(1920, 1.0f) == 1920 && scaledExtent(1000, 0.67f) == 670, "rozmiar sceny");
    check(scaledExtent(1, 0.5f) >= 1 && scaledExtent(0, 0.5f) == 1, "rozmiar nigdy zerowy");
}

// Ustawienia gracza: starszy plik = dobór do karty, wybór gracza wraca po zapisie, zła liczba nie psuje programu.
// Porównanie zestawów: na nim opiera się pominięcie pracy, gdy gra podaje w kółko te same ustawienia.
void comparisonTests() {
    GraphicsQualityPreset preset = graphicsQualityPreset(GraphicsQuality::Medium);
    check(preset == graphicsQualityPreset(GraphicsQuality::Medium), "ten sam poziom - równe zestawy");
    preset.waterReflections = !preset.waterReflections;
    check(preset != graphicsQualityPreset(GraphicsQuality::Medium), "zmiana jednego pola - inny zestaw");
}

void settingsTests() {
    const auto path = (std::filesystem::temp_directory_path() / "pyra-graphics-quality-test.json").string();
    const auto loadText = [&](const char* text) {
        { std::ofstream(path) << text; }
        GameSettings settings;
        check(settings.load(path), "wczytanie ustawień");
        return settings;
    };
    check(loadText(R"({"shadowQuality":3})").graphicsQuality == GameSettings::kAutomaticQuality, "starszy plik - dobór do karty");
    check(loadText(R"({"graphicsQuality":9})").graphicsQuality == 2, "liczba spoza zakresu");
    GameSettings chosen;
    chosen.selectGraphicsQuality(1);
    check(chosen.shadowQuality == static_cast<int>(ShadowQuality::Medium), "poziom ustawia też cienie");
    chosen.shadowQuality = 3;   // gracz zmienił same cienie
    check(chosen.save(path), "zapis ustawień");
    GameSettings restored;
    check(restored.load(path) && restored.graphicsQuality == 1 && restored.shadowQuality == 3, "zapis i odczyt");
    std::filesystem::remove(path);
}

}  // namespace

// Test poziomów jakości grafiki. Kod wyjścia różny od zera = błąd (ctest).
int main() {
    presetTests();
    recommendationTests();
    comparisonTests();
    settingsTests();
    if (failures == 0) std::cout << "graphics_quality_tests: OK\n";
    return failures == 0 ? 0 : 1;
}
