// Panel z suwakami: budowa okna, przeliczanie pozycji uchwytu na wartość i gotowe ustawienia.
#include "ocean_panel.h"

#include <array>
#include <cmath>
#include <cstdio>

#include "core/logger.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_check_box.h"
#include "feature/gui/gui_combo_box.h"
#include "feature/gui/gui_static_text.h"
#include "feature/gui/gui_track_bar.h"
#include "object/ocean_spectrum.h"

using namespace engine3d;

namespace ocean_demo {

namespace {

constexpr int kSteps = 1000;   // dokładność suwaka (GuiTrackBar liczy na liczbach całkowitych)
constexpr int kWindowWidth = 530;
constexpr int kWindowHeight = 820;

struct OceanPreset {
    const char* name;
    float windSpeed, fetchKm;
    float heightScale, gamma, foam;
};
constexpr std::array<OceanPreset, kOceanPresetCount> kOceanPresets{{
    {"Gładka tafla", 0.0f, 5.0f, 1.0f, 3.3f, 0.0f},
    {"Jezioro", 4.0f, 5.0f, 1.0f, 3.3f, 0.3f},
    {"Zatoka", 6.0f, 20.0f, 1.0f, 3.3f, 0.4f},
    {"Bryza", 8.0f, 60.0f, 1.0f, 3.3f, 0.5f},
    {"Otwarte morze", 13.0f, 150.0f, 1.0f, 3.3f, 0.6f},
    {"Długa martwa fala", 12.0f, 900.0f, 1.0f, 12.0f, 0.0f},      // regularne, łagodne wały po dalekim sztormie
    {"Krótka stroma fala", 16.0f, 12.0f, 1.8f, 3.3f, 0.8f},       // silny wiatr na małym akwenie
    {"Sztorm", 26.0f, 120.0f, 1.8f, 3.3f, 0.8f},
    {"Huragan", 45.0f, 120.0f, 2.0f, 3.3f, 1.0f},
    {"Fale olbrzymy", 32.0f, 500.0f, 2.2f, 5.0f, 1.0f},
}};
// Fale wbiegają z otwartego morza (+Z) w głąb zatoki.
constexpr float kPresetWindDirection = 250.0f;

struct SkyPreset {
    const char* name;
    float hour;
    float clouds, storm, cirrus;
    float cloudSize, cloudHeight;   // [m]
    float cloudSpeed;               // [m/s]
};
constexpr std::array<SkyPreset, kSkyPresetCount> kSkyPresets{{
    {"Bezchmurnie", 14.0f, 0.0f, 0.0f, 0.0f, 1200.0f, 1500.0f, 4.0f},
    {"Drobne chmury", 16.0f, 0.35f, 0.0f, 0.5f, 1200.0f, 1500.0f, 5.0f},
    {"Kilka dużych chmur", 15.0f, 0.3f, 0.0f, 0.3f, 4000.0f, 1800.0f, 6.0f},
    {"Chmury pierzaste", 13.0f, 0.0f, 0.0f, 2.0f, 1200.0f, 2500.0f, 8.0f},
    {"Pochmurno", 13.0f, 1.0f, 0.1f, 0.0f, 2500.0f, 1200.0f, 10.0f},
    {"Wschód słońca", 6.6f, 0.3f, 0.0f, 1.0f, 2500.0f, 1800.0f, 4.0f},
    {"Zachód słońca", 17.4f, 0.35f, 0.0f, 1.2f, 3000.0f, 1800.0f, 4.0f},
    {"Burza", 15.0f, 0.9f, 0.9f, 0.2f, 2000.0f, 1400.0f, 25.0f},
    {"Huraganowe niebo", 15.0f, 1.0f, 1.0f, 0.0f, 3000.0f, 1000.0f, 60.0f},
    {"Gwiaździsta noc", 0.0f, 0.0f, 0.0f, 0.2f, 1200.0f, 1500.0f, 4.0f},
    {"Burzowa noc", 23.0f, 0.9f, 1.0f, 0.0f, 2000.0f, 1400.0f, 25.0f},
}};

// Nazwa pozycji listy gotowych ustawień.
const char* presetName(const OceanPreset& p) { return p.name; }
const char* presetName(const SkyPreset& p) { return p.name; }
// Dopisuje do listy wszystkie pozycje tabeli; pierwsza pozycja to ustawienia dobrane suwakami.
template <typename Table>
void fillList(GuiComboBox& list, const Table& table) {
    list.addItem("Własne");
    for (const auto& preset : table) list.addItem(presetName(preset));
}

// Pozycja uchwytu (0..kSteps) dla wartości.
int toStep(float value, float min, float max, bool logarithmic) {
    const float t = logarithmic ? std::log(value / min) / std::log(max / min) : (value - min) / (max - min);
    return static_cast<int>(std::lround(t * kSteps));
}
// Wartość dla pozycji uchwytu (odwrotność toStep).
float fromStep(int step, float min, float max, bool logarithmic) {
    const float t = static_cast<float>(step) / kSteps;
    return logarithmic ? min * std::pow(max / min, t) : min + (max - min) * t;
}

}  // namespace

// Wysokość znacząca fal (średnia z najwyższej 1/3) = 4 x odchylenie wysokości tafli.
float significantHeight(const OceanConfig& ocean) {
    return 4.0f * seaStateFor(clampedWind(ocean.wind)).heightDeviation * ocean.waveHeightScale;
}

// Wiatr, fale i piana z gotowego ustawienia (prędkość fal jak w prawdziwym morzu). Poziom wody zostaje.
void applyOceanPreset(DemoSettings& settings, int preset) {
    if (preset < 0 || preset >= kOceanPresetCount) return;
    const OceanPreset& p = kOceanPresets[static_cast<size_t>(preset)];
    OceanConfig& ocean = settings.ocean;
    ocean.wind = {.speed = p.windSpeed, .directionDegrees = kPresetWindDirection, .fetchKm = p.fetchKm};
    ocean.waveHeightScale = p.heightScale;
    ocean.peakEnhancement = p.gamma;
    ocean.breakingFoam = p.foam;
    ocean.waveSpeed = 1.0f;
    settings.oceanPreset = preset;
}

// Pora dnia, chmury i burza z gotowego ustawienia.
void applySkyPreset(DemoSettings& settings, int preset) {
    if (preset < 0 || preset >= kSkyPresetCount) return;
    const SkyPreset& p = kSkyPresets[static_cast<size_t>(preset)];
    settings.hour = p.hour;
    settings.clouds = p.clouds;
    settings.storm = p.storm;
    settings.cirrus = p.cirrus;
    settings.cloudSize = p.cloudSize;
    settings.cloudHeight = p.cloudHeight;
    settings.cloudSpeed = p.cloudSpeed;
    settings.skyPreset = preset;
}

// Lista rozwijana gotowych ustawień z podpisem nad nią. selected - pole DemoSettings z wybraną pozycją.
GuiComboBox* OceanPanel::addPresetList(const char* name, int x, int* selected, void (*apply)(DemoSettings&, int)) {
    auto* label = new GuiStaticText(window_, std::string(name) + "_label", x, 50);
    label->setText(name);
    auto* list = new GuiComboBox(window_, name, x, 62, 245);
    list->setOnSelect([this, list, selected, apply](const std::string&) {
        *selected = list->selectedIdx() - 1;   // 0 - "Własne" (nic nie zmienia)
        apply(settings_, *selected);
        sync();
        changed();
    });
    return list;
}

// Listy pokazują wybrane ustawienie albo "Własne".
void OceanPanel::showPresets() {
    oceanList_->setSelected(settings_.oceanPreset + 1);
    skyList_->setSelected(settings_.skyPreset + 1);
}

// Okno: listy gotowych ustawień, suwaki, odbicia, opis stanu morza i wypis do mapy JSON.
OceanPanel::OceanPanel(GuiMgr& gui, DemoSettings& settings, bool rayTracing, std::function<void()> onChange)
    : settings_(settings), onChange_(std::move(onChange)) {
    window_ = gui.addWindow("Niebo i ocean", 20, 20, kWindowWidth, kWindowHeight);
    oceanList_ = addPresetList("Ocean", 12, &settings_.oceanPreset, applyOceanPreset);
    fillList(*oceanList_, kOceanPresets);
    skyList_ = addPresetList("Niebo", 272, &settings_.skyPreset, applySkyPreset);
    fillList(*skyList_, kSkyPresets);

    OceanConfig& ocean = settings_.ocean;
    int* const oceanPreset = &settings_.oceanPreset;
    int* const skyPreset = &settings_.skyPreset;
    int y = 124;
    // Zakresy sięgają dalej niż prawdziwe morze (10 x wyższe albo szybsze fale), żeby było widać, co robi każda liczba.
    // Wiatr, rozbieg i gamma mają granice takie jak silnik (clampedWind, buildOceanSpectrum) - dalej suwak nic by nie zmieniał.
    addRow({.caption = "Prędkość wiatru", .unit = " m/s", .decimals = 1, .value = &ocean.wind.speed, .min = 0.0f, .max = 60.0f, .preset = oceanPreset}, y);
    addRow({.caption = "Kierunek wiatru", .unit = " st.", .value = &ocean.wind.directionDegrees, .min = 0.0f, .max = 360.0f, .preset = oceanPreset}, y);
    addRow({.caption = "Rozbieg", .unit = " km", .decimals = 1, .value = &ocean.wind.fetchKm, .min = 0.1f, .max = 2000.0f, .logarithmic = true, .preset = oceanPreset}, y);
    addRow({.caption = "Wysokość fal", .unit = " x", .decimals = 2, .value = &ocean.waveHeightScale, .min = 0.0f, .max = 10.0f, .preset = oceanPreset}, y);
    addRow({.caption = "Regularność (gamma)", .decimals = 1, .value = &ocean.peakEnhancement, .min = 1.0f, .max = 20.0f, .preset = oceanPreset}, y);
    addRow({.caption = "Prędkość fal", .unit = " x", .decimals = 2, .value = &ocean.waveSpeed, .min = 0.0f, .max = 10.0f, .preset = oceanPreset}, y);
    // Powyżej 1 - piana już przy słabym wietrze (silnik mnoży ją przez siłę wiatru i przycina wynik).
    addRow({.caption = "Piana", .decimals = 2, .value = &ocean.breakingFoam, .min = 0.0f, .max = 3.0f, .preset = oceanPreset}, y);
    // Od suchej zatoki (dno leży na 12 m) do zalanej wyspy.
    addRow({.caption = "Poziom wody", .unit = " m", .decimals = 1, .value = &ocean.waterLevel, .min = 0.0f, .max = 300.0f}, y);
    addRow({.caption = "Przejrzystość wody", .unit = " x", .decimals = 2, .value = &ocean.waterClarity, .min = 0.2f, .max = 10.0f, .logarithmic = true}, y);
    addRow({.caption = "Godzina", .decimals = 1, .value = &settings_.hour, .min = 0.0f, .max = 24.0f, .preset = skyPreset}, y);
    addRow({.caption = "Zachmurzenie", .decimals = 2, .value = &settings_.clouds, .min = 0.0f, .max = 1.0f, .preset = skyPreset}, y);
    addRow({.caption = "Burza", .decimals = 2, .value = &settings_.storm, .min = 0.0f, .max = 1.0f, .preset = skyPreset}, y);
    addRow({.caption = "Chmury pierzaste", .decimals = 2, .value = &settings_.cirrus, .min = 0.0f, .max = 2.0f, .preset = skyPreset}, y);
    // Powyżej 8 km chmurom brakuje już szczegółów - robią się rozmyte.
    addRow({.caption = "Wielkość chmur", .unit = " m", .value = &settings_.cloudSize, .min = 300.0f, .max = 8000.0f, .logarithmic = true, .preset = skyPreset}, y);
    // Najwyższe szczyty wyspy mają ok. 280 m.
    addRow({.caption = "Wysokość chmur", .unit = " m", .value = &settings_.cloudHeight, .min = 400.0f, .max = 6000.0f, .preset = skyPreset}, y);
    addRow({.caption = "Prędkość chmur", .unit = " m/s", .value = &settings_.cloudSpeed, .min = 0.0f, .max = 200.0f, .preset = skyPreset}, y);

    auto* reflectionsLabel = new GuiStaticText(window_, "reflections_label", 12, y);
    reflectionsLabel->setText("Odbicia w wodzie");
    reflections_ = new GuiComboBox(window_, "reflections", 290, y - 12, 228);
    reflections_->addItem("Samo niebo");   // kolejność = enum Reflections
    reflections_->addItem("Z ekranu (SSR)");
    if (rayTracing) reflections_->addItem("Promienie (RT)");
    reflections_->setOnSelect([this](const std::string&) {
        settings_.reflections = static_cast<Reflections>(reflections_->selectedIdx());
        changed();
    });
    y += 34;
    rtLighting_ = addCheck("rt_lighting", rayTracing ? "Światło otoczenia RT" : "Otoczenie RT (brak)", 12, y - 4, &settings_.rtLighting, rayTracing);
    lamps_ = addCheck("lamps", "Lampy na brzegu", 290, y - 4, &settings_.lamps);
    y += 34;
    auto* qualityLabel = new GuiStaticText(window_, "quality_label", 12, y + 12);
    qualityLabel->setText("Jakość");
    quality_ = new GuiComboBox(window_, "quality", 100, y - 8, 165);
    for (const auto level : {GraphicsQuality::Low, GraphicsQuality::Medium, GraphicsQuality::High}) quality_->addItem(graphicsQualityName(level));
    quality_->setOnSelect([this](const std::string&) {
        settings_.quality = static_cast<GraphicsQuality>(quality_->selectedIdx());
        changed();
    });
    auto* json = new GuiButton(window_, "json", 290, y - 8, 228, 30);
    json->setText("JSON mapy do logu");
    json->setOnClick([this] { logMapJson(); });
    y += 50;
    seaState_ = new GuiStaticText(window_, "sea_state", 12, y);
    seaState_->color_ = {1.0f, 0.9f, 0.6f, 1.0f};
    seaWind_ = new GuiStaticText(window_, "sea_wind", 12, y + 28);
    seaWind_->color_ = {0.7f, 0.85f, 1.0f, 1.0f};
    sync();
}

// Ptaszek wpisujący tak/nie do value. available = false - zaznaczenie od razu znika (karta tego nie ma).
GuiCheckBox* OceanPanel::addCheck(const char* name, const std::string& caption, int x, int y, bool* value, bool available) {
    auto* check = new GuiCheckBox(window_, name, x, y);
    check->setText(caption);
    check->setOnToggle([this, check, value, available](bool on) {
        *value = on && available;
        check->setChecked(*value);
        changed();
    });
    return check;
}

// Dodaje wiersz "podpis: wartość [suwak]"; y przesuwa się na następny.
void OceanPanel::addRow(Row row, int& y) {
    const std::string name = "row_" + std::to_string(rows_.size());
    row.text = new GuiStaticText(window_, name + "_text", 12, y);
    row.bar = new GuiTrackBar(window_, name, 290, y - 15, 222, 0, kSteps);
    row.bar->setOnChange([this, index = rows_.size()](int step) {
        const Row& r = rows_[index];
        *r.value = fromStep(step, r.min, r.max, r.logarithmic);
        if (r.preset) *r.preset = DemoSettings::kCustom;
        showPresets();
        changed();
    });
    rows_.push_back(std::move(row));
    y += 32;
}

// Uchwyty, ptaszki, listy i podpisy według ustawień.
void OceanPanel::sync() {
    for (Row& r : rows_) r.bar->setValue(toStep(*r.value, r.min, r.max, r.logarithmic));
    reflections_->setSelected(static_cast<int>(settings_.reflections));
    quality_->setSelected(static_cast<int>(settings_.quality));
    lamps_->setChecked(settings_.lamps);
    rtLighting_->setChecked(settings_.rtLighting);
    showPresets();
    refreshTexts();
}

// Liczby przy suwakach i morze, jakie wynika z wiatru (te same wzory, których używa widmo fal).
void OceanPanel::refreshTexts() {
    char buffer[160];
    for (const Row& r : rows_) {
        std::snprintf(buffer, sizeof(buffer), "%s: %.*f%s", r.caption.c_str(), r.decimals, static_cast<double>(*r.value), r.unit);
        r.text->setText(buffer);
    }
    const SeaState sea = seaStateFor(clampedWind(settings_.ocean.wind));
    std::snprintf(buffer, sizeof(buffer), "Długość fali: %.0f m, wysokość znacząca: %.1f m", static_cast<double>(sea.peakLength),
                  static_cast<double>(significantHeight(settings_.ocean)));
    seaState_->setText(buffer);
}

// Morze dochodzi do zadanego wiatru przez kilkanaście sekund - w tym czasie dolny wiersz podaje, do jakiego już doszło.
void OceanPanel::showSeaWind(float speed) {
    char buffer[96] = "";
    if (std::fabs(speed - settings_.ocean.wind.speed) > 0.3f) {
        std::snprintf(buffer, sizeof(buffer), "Fale dochodzą do wiatru: %.0f z %.0f m/s", static_cast<double>(speed),
                      static_cast<double>(settings_.ocean.wind.speed));
    }
    seaWind_->setText(buffer);
}

// Ustawienia się zmieniły: nowe podpisy i powiadomienie aplikacji.
void OceanPanel::changed() {
    refreshTexts();
    onChange_();
}

// Sekcje "skydome" i "ocean" do wklejenia w pliku mapy (assets/maps/*.map) - dobrane suwakami niebo i morze trafia do gry.
void OceanPanel::logMapJson() const {
    const OceanConfig& o = settings_.ocean;
    char buffer[400];
    std::snprintf(buffer, sizeof(buffer),
                  "\"ocean\": { \"enabled\": true, \"waterLevel\": %.1f, \"windSpeed\": %.1f, \"windDirection\": %.0f, "
                  "\"windFetch\": %.1f, \"waveHeightScale\": %.2f, \"peakEnhancement\": %.1f, \"waveSpeed\": %.2f, \"breakingFoam\": %.2f, \"waterClarity\": %.2f }",
                  static_cast<double>(o.waterLevel), static_cast<double>(o.wind.speed), static_cast<double>(o.wind.directionDegrees),
                  static_cast<double>(o.wind.fetchKm), static_cast<double>(o.waveHeightScale), static_cast<double>(o.peakEnhancement),
                  static_cast<double>(o.waveSpeed), static_cast<double>(o.breakingFoam),
                  static_cast<double>(o.waterClarity));
    LOG_INFO("{}", std::string(buffer));
    const DemoSettings& s = settings_;
    std::snprintf(buffer, sizeof(buffer),
                  "\"skydome\": { \"enabled\": true, \"timeOfDay\": %.1f, \"cloudCoverage\": %.2f, \"storminess\": %.2f, "
                  "\"cirrus\": %.2f, \"cloudScale0\": %.0f, \"cloudHeight\": %.0f, \"cloudSpeed0\": %.2f }",
                  static_cast<double>(s.hour), static_cast<double>(s.clouds), static_cast<double>(s.storm), static_cast<double>(s.cirrus),
                  static_cast<double>(s.cloudSize), static_cast<double>(s.cloudHeight), static_cast<double>(s.cloudSpeed / kCloudUnitSpeed));
    LOG_INFO("{}", std::string(buffer));
}

// Dosuwa okno do prawej krawędzi ekranu.
void OceanPanel::layout(float screenWidth) {
    window_->setPosition(static_cast<int>(screenWidth) - kWindowWidth - 20, 46);
}

// Pokazanie i ukrycie okna (klawisz Tab).
void OceanPanel::setVisible(bool visible) { window_->setVisible(visible); }
bool OceanPanel::visible() const { return window_->isVisible(); }

}  // namespace ocean_demo
