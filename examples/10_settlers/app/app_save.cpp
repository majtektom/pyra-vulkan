/**
 * app_save.cpp - zapis i wczytanie gry od strony aplikacji: plik, kamera, prędkość, przyciski i klawisze.
 *
 * Pliki: save/settlers_save_*.json (lista slotów w GUI) oraz save/settlers_save.json ("Szybki zapis").
 *   { "game": "osadnicy", "world": { ...stan świata (World::saveState) }, "app": { kamera, prędkość, pokaz, saveName } }
 * Zapis idzie najpierw do pliku tymczasowego, potem podmienia stary - przerwany zapis nie niszczy poprzedniego.
 * Obok zapisu leży mały plik <zapis>.json.meta (nazwa, czas gry, poziom) - lista slotów czyta tylko jego,
 * a nie kilka MB stanu świata. Brak albo starszy plik .meta = odczyt pełnego zapisu (starsze zapisy).
 * Wczytanie najpierw czyta i sprawdza plik, dopiero potem usuwa bieżącą partię.
 */
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "app/settlers_app.h"

namespace settlers {

using nlohmann::json;

namespace {

std::string twoDigits(int v) {
    return (v < 10 ? "0" : "") + std::to_string(v);
}

// Czas gry jako "m:ss" albo "h:mm:ss".
std::string formatGameTime(float seconds) {
    const int total = std::max(0, static_cast<int>(seconds));
    const int h = total / 3600, m = (total % 3600) / 60, s = total % 60;
    return h > 0 ? std::to_string(h) + ":" + twoDigits(m) + ":" + twoDigits(s)
                 : std::to_string(m) + ":" + twoDigits(s);
}

// Nazwa poziomu trudności do listy zapisów.
std::string difficultyLabel(int difficulty) {
    switch (difficulty) {
    case 0: return "Łatwy";
    case 1: return "Normalny";
    case 2: return "Trudny";
    default: return "?";
    }
}

// Nazwa zapisu do pokazania z nazwy pliku (szybki zapis, autoplay, data i godzina z nazwy).
std::string displayNameFromFilename(const std::string& filename) {
    if (filename == "settlers_save.json") return "Szybki zapis";
    if (filename == "settlers_autoplay_save.json") return "Autoplay";
    if (filename.rfind("settlers_save_", 0) == 0) {
        const std::string stamp = filename.substr(14, filename.size() - 14 - 5);   // YYYYMMDD_HHMMSS
        if (stamp.size() >= 15 && stamp[8] == '_') {
            return "Zapis " + stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2) + " " +
                   stamp.substr(9, 2) + ":" + stamp.substr(11, 2) + ":" + stamp.substr(13, 2);
        }
    }
    return std::filesystem::path(filename).stem().string();
}

std::string metaPathFor(const std::string& savePath) {
    return savePath + ".meta";   // rozszerzenie .meta - lista slotów (tylko *.json) go nie pokaże jako zapisu
}

// Opis slotu z pliku .meta; false = brak, uszkodzony albo starszy niż sam zapis.
bool readSlotMeta(const std::filesystem::path& savePath, std::filesystem::file_time_type saveTime, SaveSlotInfo& slot) {
    std::error_code ec;
    const std::filesystem::path meta(metaPathFor(savePath.string()));
    const auto metaTime = std::filesystem::last_write_time(meta, ec);
    if (ec || metaTime < saveTime) return false;
    try {
        std::ifstream in(meta);
        if (!in) return false;
        json j;
        in >> j;
        slot.name = j.value("name", std::string());
        slot.gameTime = j.value("gameTime", 0.0f);
        slot.difficulty = j.value("difficulty", 1);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}  // namespace

// Czy plik zapisu istnieje.
bool SettlersApp::saveExists(const std::string& path) const {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

// Zapis gry do JSON: świat (World::save), stan aplikacji (kamera, ustawienia partii) i opis do listy zapisów.
bool SettlersApp::saveGame(const std::string& path, const std::string& displayName) {
    if (!world_ || !gameStarted_ || mode_ == Mode::Menu) {
        if (world_) world_->pushMessage("Nie ma czego zapisać - rozpocznij grę", MsgKind::Danger);
        return false;
    }
    json root;
    root["game"] = "osadnicy";
    world_->saveState(root["world"]);
    const Vec3 focus = cam_.focus();
    json app = {{"camFocus", {focus.x, focus.y, focus.z}}, {"camDistance", cam_.distance()},
                {"camYaw", cam_.yaw()},                   {"camPitch", cam_.pitch()},
                {"gameSpeed", gameSpeed_},                {"spectator", spectator_},
                {"freePlay", freePlay_}};
    const std::string saveName = displayName.empty()
        ? displayNameFromFilename(std::filesystem::path(path).filename().string())
        : displayName;
    if (!saveName.empty()) app["saveName"] = saveName;
    if (!statsTracker_.samples().empty()) app["stats"] = statsToJson(statsTracker_.samples());
    root["app"] = std::move(app);
    try {
        const std::filesystem::path p(path);
        if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
        const std::string tmp = path + ".tmp";
        {
            std::ofstream out(tmp);
            if (!out) throw std::runtime_error("nie można otworzyć " + tmp);
            out << root.dump();   // bez wcięć - plik dużej osady ma kilka MB
            if (!out) throw std::runtime_error("błąd zapisu na dysk");
        }
        std::filesystem::rename(tmp, path);
        // Opis dla listy slotów. Zapisany PO zapisie, więc jest nowszy; nieudany zapis .meta nie psuje gry
        // (lista wróci wtedy do odczytu pełnego pliku).
        std::ofstream meta(metaPathFor(path));
        if (meta) {
            meta << json{{"name", saveName},
                         {"gameTime", world_->gameTime},
                         {"difficulty", static_cast<int>(world_->difficulty)}}.dump();
        }
    } catch (const std::exception& e) {
        world_->pushMessage(std::string("Zapis nie powiódł się: ") + e.what(), MsgKind::Danger);
        sfx("ui_error", 0.7f);
        return false;
    }
    const int t = static_cast<int>(world_->gameTime);
    world_->pushMessage("Zapisano grę (czas " + std::to_string(t / 60) + ":" + (t % 60 < 10 ? "0" : "") + std::to_string(t % 60) +
                            ") - F8 / menu: wczytaj",
                        MsgKind::Good);
    LOG_INFO("Zapisano grę: {} (czas gry {} s)", path, t);
    return true;
}

// Wczytanie zapisu: nowa scena i świat z pliku, kamera i stan aplikacji; błąd - komunikat i gra bez zmian.
bool SettlersApp::loadGame(const std::string& path) {
    json root;
    try {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("brak pliku zapisu");
        in >> root;
        if (root.value("game", "") != "osadnicy" || !root.contains("world")) throw std::runtime_error("to nie jest zapis Osadników");
    } catch (const std::exception& e) {
        LOG_WARN("Nie można wczytać gry z {}: {}", path, e.what());
        if (world_) world_->pushMessage(std::string("Nie można wczytać gry: ") + e.what(), MsgKind::Danger);
        sfx("ui_error", 0.7f);
        return false;
    }

    std::string error;
    if (!newWorld(0, Difficulty::Normal, &root["world"], &error)) {
        // Plik był poprawnym JSON-em, ale świata nie dało się odtworzyć - zaczynamy nową grę, żeby nie zostać z niczym.
        LOG_ERROR("Wczytanie gry nie powiodło się: {}", error);
        newWorld(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()), Difficulty::Normal);
        world_->pushMessage("Nie można wczytać gry: " + error + " - rozpoczęto nową", MsgKind::Danger);
    } else if (root.contains("app")) {
        const json& a = root["app"];
        if (a.contains("camFocus")) cam_.setFocus({a["camFocus"][0].get<float>(), a["camFocus"][1].get<float>(), a["camFocus"][2].get<float>()});
        cam_.setDistance(a.value("camDistance", cam_.distance()));
        cam_.setYaw(a.value("camYaw", cam_.yaw()));
        cam_.setPitch(a.value("camPitch", cam_.pitch()));
        cam_.update(0.0f, *camera_);
        gameSpeed_ = a.value("gameSpeed", 1);
        spectator_ = a.value("spectator", false);
        freePlay_ = a.value("freePlay", false) && world_->winner == kPlayer;
        if (a.contains("stats")) {
            std::deque<StatsSample> loadedStats = statsFromJson(a["stats"]);
            if (!loadedStats.empty()) statsTracker_.replace(std::move(loadedStats), world_->gameTime);
        }
    }
    if (world_->winner >= 0) world_->revealAllFog();   // zapis po zakończeniu gry: mapa bez mgły
    world_->aiEnabled = true;
    world_->aiControlsPlayer = spectator_;
    updateSpeedButton();
    gameStarted_ = true;
    LOG_INFO("Wczytano grę: {} (czas gry {} s)", path, static_cast<int>(world_->gameTime));
    enterGame();
    return true;
}


// Lista zapisów: pliki settlers_*.json w save/ (poza ustawieniami). Nazwa i czas gry z pliku.
std::vector<SaveSlotInfo> SettlersApp::listSaveSlots() const {
    std::vector<SaveSlotInfo> slots;
    std::error_code ec;
    const std::filesystem::path dir(kSaveDir);
    if (!std::filesystem::is_directory(dir, ec)) return slots;

    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec) || ec) continue;
        const std::filesystem::path& path = entry.path();
        if (path.extension() != ".json") continue;
        const std::string filename = path.filename().string();
        if (filename.rfind("settlers_", 0) != 0 || filename == "settlers_settings.json") continue;
        SaveSlotInfo slot;
        slot.path = path.string();
        slot.modified = entry.last_write_time(ec);
        if (!readSlotMeta(path, slot.modified, slot)) {
            // Brak .meta (zapis sprzed tej wersji) - czytamy cały plik, raz na otwarcie okna.
            try {
                std::ifstream in(path);
                if (!in) continue;
                json root;
                in >> root;
                if (root.value("game", "") != "osadnicy" || !root.contains("world")) continue;
                const json& world = root["world"];
                slot.gameTime = world.value("gameTime", 0.0f);
                slot.difficulty = world.value("difficulty", 1);
                if (root.contains("app") && root["app"].is_object()) {
                    const auto& app = root["app"];
                    if (app.contains("saveName") && app["saveName"].is_string()) {
                        slot.name = app["saveName"].get<std::string>();
                    }
                }
            } catch (const std::exception&) {
                continue;   // uszkodzony albo niepełny plik - nie pokazujemy go na liście
            }
        }
        if (slot.name.empty()) slot.name = displayNameFromFilename(filename);
        slots.push_back(std::move(slot));
    }
    std::sort(slots.begin(), slots.end(), [](const SaveSlotInfo& a, const SaveSlotInfo& b) {
        return a.modified > b.modified;
    });
    return slots;
}

// Ścieżka nowego zapisu z datą i godziną w nazwie (katalog save/ tworzony w razie potrzeby).
std::string SettlersApp::makeNewSavePath() const {
    std::error_code ec;
    std::filesystem::create_directories(kSaveDir, ec);
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    const std::string base = std::string(kSaveDir) + "/settlers_save_" + stamp;
    std::string path = base + ".json";
    for (int suffix = 1; std::filesystem::exists(path, ec) && suffix < 1000; ++suffix) {
        path = base + "_" + std::to_string(suffix) + ".json";
    }
    return path;
}

// Nazwa nowego zapisu do listy (data i godzina).
std::string SettlersApp::makeNewSaveName() const {
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
    return std::string("Zapis ") + stamp;
}

// Lista zapisów w oknie zapisu/wczytania od nowa z katalogu save/.
void SettlersApp::refreshSaveBrowser(GuiWindow* window) {
    if (!window) return;
    saveSlots_ = listSaveSlots();
    GuiListBox* list = window == saveWindow_ ? saveList_ : loadList_;
    GuiStaticText* hint = window == saveWindow_ ? saveHint_ : loadHint_;
    if (list) {
        list->clear();
        for (const SaveSlotInfo& slot : saveSlots_) {
            list->addItem(slot.name + "   |   " + formatGameTime(slot.gameTime) + "   |   " +
                          difficultyLabel(slot.difficulty));
        }
        if (list == loadList_ && !saveSlots_.empty()) list->setSelected(0);
    }
    if (hint) {
        const std::string emptyText = window == saveWindow_ ? "Brak zapisów - użyj Nowy zapis."
                                                            : "Brak zapisów - zapisz grę (F5).";
        hint->setText(saveSlots_.empty()
                          ? emptyText
                          : "Zapisów: " + std::to_string(saveSlots_.size()) + " (kółko myszy przewija listę)");
    }
}

// Okno, do którego wraca przeglądarka zapisów. W trakcie gry najpierw włącza pauzę (pod spodem menu pauzy).
GuiWindow* SettlersApp::saveBrowserReturnWindow() {
    switch (mode_) {
    case Mode::Game: showPause(); return pauseWindow_;
    case Mode::Pause: return pauseWindow_;
    case Mode::Menu: return menuWindow_;
    default: return gameOverWindow_;
    }
}

// Okno zapisu (tylko w trakcie partii).
void SettlersApp::openSaveBrowser() {
    if (!gameStarted_ || !world_) {
        if (world_) world_->pushMessage("Nie ma czego zapisać - rozpocznij grę", MsgKind::Danger);
        return;
    }
    openSubWindow(saveWindow_, saveBrowserReturnWindow());
}

void SettlersApp::openLoadBrowser() {
    openSubWindow(loadWindow_, saveBrowserReturnWindow());
}

// Nadpisuje zaznaczony zapis.
void SettlersApp::saveToSelectedSlot() {
    const int selected = saveList_ ? saveList_->selected() : -1;
    if (selected < 0 || selected >= static_cast<int>(saveSlots_.size())) {
        if (world_) world_->pushMessage("Wybierz zapis do nadpisania albo kliknij Nowy zapis", MsgKind::Warning);
        return;
    }
    const SaveSlotInfo slot = saveSlots_[selected];
    if (saveGame(slot.path, slot.name)) closeSubWindow();
}

// Nowy zapis z bieżącą datą.
void SettlersApp::saveToNewSlot() {
    const std::string path = makeNewSavePath();
    const std::string name = makeNewSaveName();
    if (saveGame(path, name)) closeSubWindow();
}

// Wczytuje zaznaczony zapis.
void SettlersApp::loadSelectedSlot() {
    const int selected = loadList_ ? loadList_->selected() : -1;
    if (selected < 0 || selected >= static_cast<int>(saveSlots_.size())) {
        if (world_) world_->pushMessage("Wybierz zapis do wczytania", MsgKind::Warning);
        return;
    }
    loadGame(saveSlots_[selected].path);
}

} // namespace settlers
