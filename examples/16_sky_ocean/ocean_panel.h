#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/types.h"
#include "render/graphics_quality.h"

namespace engine3d {
class GuiMgr;
class GuiWindow;
class GuiStaticText;
class GuiTrackBar;
class GuiCheckBox;
class GuiComboBox;
}

namespace ocean_demo {

// Skąd woda bierze odbicia. RayTraced też zaczyna od obrazu ekranu (tańszy i dokładniejszy), a promieniami w scenie
// uzupełnia to, czego na ekranie nie ma - dlatego to jedna lista, a nie dwa niezależne ptaszki.
enum class Reflections { SkyOnly, Screen, RayTraced };

// Wszystko, co ustawia panel: ocean oraz oświetlenie (od niego zależy wygląd odbić).
struct DemoSettings {
    engine3d::OceanConfig ocean;
    float hour = 16.0f;          // pora dnia 0..24
    float clouds = 0.35f;        // zachmurzenie 0..1
    float storm = 0.0f;          // burza 0..1: ciemne chmury, błyskawice, słabsze słońce
    float cirrus = 0.5f;         // chmury pierzaste (wysokie smugi)
    float cloudSize = 1200.0f;   // wielkość chmur [m]: mała - dużo drobnych, duża - kilka wielkich
    float cloudHeight = 1500.0f; // wysokość chmur [m]
    float cloudSpeed = 4.0f;     // prędkość chmur [m/s]
    Reflections reflections = Reflections::Screen;
    engine3d::GraphicsQuality quality = engine3d::GraphicsQuality::High;   // na starcie aplikacja wpisuje poziom dobrany do karty
    bool rtLighting = false;     // światło otoczenia śledzeniem promieni (teren)
    bool lamps = true;           // pochodnie i halogeny na brzegu zatoki
    // Wybrane pozycje list gotowych ustawień; kCustom - coś zmieniono suwakiem.
    int oceanPreset = kCustom;
    int skyPreset = kCustom;
    static constexpr int kCustom = -1;
};

// SkydomeConfig::cloudSpeed0 = 1 to tyle metrów na sekundę.
inline constexpr float kCloudUnitSpeed = 6.0f;

// Gotowe ustawienia (dwie listy panelu, niezależne od siebie - sztorm może być też pod czystym niebem); nazwy i liczby
// w tabelach w ocean_panel.cpp. Numer spoza tabeli - bez zmian.
inline constexpr int kOceanPresetCount = 10;
inline constexpr int kSkyPresetCount = 11;
void applyOceanPreset(DemoSettings& settings, int preset);
void applySkyPreset(DemoSettings& settings, int preset);
// Wysokość znacząca fal [m], jaką da ten wiatr.
float significantHeight(const engine3d::OceanConfig& ocean);

/**
 * Okno z suwakami ustawień nieba i oceanu. Zmiana suwaka od razu wpisuje liczbę do DemoSettings i woła onChange - aplikacja
 * przekazuje wtedy ustawienia silnikowi. Panel nie zna renderera.
 */
class OceanPanel {
public:
    // rayTracing - karta umie śledzić promienie (bez tego lista odbić nie ma pozycji RT, a ptaszek światła mówi, że go brak).
    OceanPanel(engine3d::GuiMgr& gui, DemoSettings& settings, bool rayTracing, std::function<void()> onChange);

    // Suwaki i podpisy <- bieżące ustawienia (po zmianie spoza panelu).
    void sync();
    // Okno przy prawej krawędzi ekranu (rozmiar okna gry może się zmienić).
    void layout(float screenWidth);
    // Dolny wiersz: wiatr, do którego doszło już morze (speed), dopóki różni się od zadanego.
    void showSeaWind(float speed);
    void setVisible(bool visible);
    [[nodiscard]] bool visible() const;

private:
    // Suwak jednej liczby. Uchwyt ma kroki 0..kSteps; skala logarytmiczna służy rozbiegowi (0,1 km - 2000 km).
    struct Row {
        engine3d::GuiStaticText* text = nullptr;
        engine3d::GuiTrackBar* bar = nullptr;
        std::string caption;
        const char* unit = "";
        int decimals = 0;
        float* value = nullptr;
        float min = 0.0f, max = 1.0f;
        bool logarithmic = false;
        int* preset = nullptr;   // lista, której wybór suwak unieważnia (DemoSettings::oceanPreset albo skyPreset)
    };
    void addRow(Row row, int& y);
    engine3d::GuiComboBox* addPresetList(const char* name, int x, int* selected, void (*apply)(DemoSettings&, int));
    engine3d::GuiCheckBox* addCheck(const char* name, const std::string& caption, int x, int y, bool* value, bool available = true);
    void showPresets();
    void refreshTexts();
    void changed();
    void logMapJson() const;

    DemoSettings& settings_;
    std::function<void()> onChange_;
    engine3d::GuiWindow* window_ = nullptr;
    std::vector<Row> rows_;
    engine3d::GuiComboBox* oceanList_ = nullptr;
    engine3d::GuiComboBox* skyList_ = nullptr;
    engine3d::GuiStaticText* seaState_ = nullptr;
    engine3d::GuiStaticText* seaWind_ = nullptr;
    engine3d::GuiComboBox* reflections_ = nullptr;
    engine3d::GuiComboBox* quality_ = nullptr;
    engine3d::GuiCheckBox* lamps_ = nullptr;
    engine3d::GuiCheckBox* rtLighting_ = nullptr;
};

}  // namespace ocean_demo
