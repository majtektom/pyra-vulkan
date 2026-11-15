/**
 * app_save.cpp - zapis i wczytanie gry od strony aplikacji: plik, kamera, prędkość, przyciski i klawisze.
 *
 * Pliki: save/settlers_save_*.json (lista slotów w GUI) oraz save/settlers_save.json ("Szybki zapis").
 *   { "game": "osadnicy", "world": { ...stan świata (World::saveState) }, "app": { kamera, prędkość, pokaz, saveName } }
 * Zapis idzie najpierw do pliku tymczasowego, potem podmienia stary - przerwany zapis nie niszczy poprzedniego.
 * Wczytanie najpierw czyta i sprawdza plik, dopiero potem usuwa bieżącą partię.
 */
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include "settlers_app.h"

namespace settlers {

using nlohmann::json;

namespace {

std::string twoDigits(int v) {
    return (v < 10 ? "0" : "") + std::to_string(v);
}

std::string formatGameTime(float seconds) {
    const int total = std::max(0, static_cast<int>(seconds));
    const int h = total / 3600, m = (total % 3600) / 60, s = total % 60;
    return h > 0 ? std::to_string(h) + ":" + twoDigits(m) + ":" + twoDigits(s)
                 : std::to_string(m) + ":" + twoDigits(s);
}

std::string difficultyLabel(int difficulty) {
    switch (difficulty) {
    case 0: return "Łatwy";
    case 1: return "Normalny";
    case 2: return "Trudny";
    default: return "?";
    }
}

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

}  // namespace

bool SettlersApp::saveExists(const std::string& path) const {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

bool SettlersApp::saveGame(const std::string& path, const std::string& displayName) {
    if (!world_ || !gameStarted_ || mode_ == Mode::Menu) {
        if (world_) world_->pushMessage("Nie ma czego zapisać - rozpocznij grę", {1.0f, 0.6f, 0.4f, 1.0f});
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
    if (!statsTracker_.samples().empty()) {
        json stats = json::array();
        for (const auto& s : statsTracker_.samples()) {
            stats.push_back({{"t", s.time}, {"pop", s.population}, {"cap", s.popCap}, {"set", s.settlers},
                             {"sw", s.swordsmen}, {"ar", s.archers}, {"idle", s.idleSettlers}, {"work", s.workers},
                             {"car", s.carriers}, {"bld", s.buildings}, {"built", s.built}, {"prog", s.inProgress},
                             {"ebld", s.enemyBuilt}, {"epop", s.enemyPopulation}, {"earmy", s.enemyArmy},
                             {"food", s.food}, {"wood", s.wood}, {"stone", s.stone}, {"planks", s.planks},
                             {"weap", s.weapons}, {"kills", s.enemiesKilled}, {"lost", s.unitsLost},
                             {"destroyed", s.buildingsDestroyed}, {"captured", s.towersCaptured}});
        }
        app["stats"] = std::move(stats);
    }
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
    } catch (const std::exception& e) {
        world_->pushMessage(std::string("Zapis nie powiódł się: ") + e.what(), {1.0f, 0.5f, 0.4f, 1.0f});
        sfx("ui_error", 0.7f);
        return false;
    }
    const int t = static_cast<int>(world_->gameTime);
    world_->pushMessage("Zapisano grę (czas " + std::to_string(t / 60) + ":" + (t % 60 < 10 ? "0" : "") + std::to_string(t % 60) +
                            ") - F8 / menu: wczytaj",
                        {0.7f, 1.0f, 0.7f, 1.0f});
    LOG_INFO("Zapisano grę: {} (czas gry {} s)", path, t);
    return true;
}

bool SettlersApp::loadGame(const std::string& path) {
    json root;
    try {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("brak pliku zapisu");
        in >> root;
        if (root.value("game", "") != "osadnicy" || !root.contains("world")) throw std::runtime_error("to nie jest zapis Osadników");
    } catch (const std::exception& e) {
        LOG_WARN("Nie można wczytać gry z {}: {}", path, e.what());
        if (world_) world_->pushMessage(std::string("Nie można wczytać gry: ") + e.what(), {1.0f, 0.5f, 0.4f, 1.0f});
        sfx("ui_error", 0.7f);
        return false;
    }

    std::string error;
    if (!newWorld(0, Difficulty::Normal, &root["world"], &error)) {
        // Plik był poprawnym JSON-em, ale świata nie dało się odtworzyć - zaczynamy nową grę, żeby nie zostać z niczym.
        LOG_ERROR("Wczytanie gry nie powiodło się: {}", error);
        newWorld(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()), Difficulty::Normal);
        world_->pushMessage("Nie można wczytać gry: " + error + " - rozpoczęto nową", {1.0f, 0.5f, 0.4f, 1.0f});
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
        if (a.contains("stats") && a["stats"].is_array() && !a["stats"].empty()) {
            std::deque<StatsSample> loadedStats;
            for (const auto& j : a["stats"]) {
                StatsSample s;
                s.time = j.value("t", 0.0f);
                s.population = j.value("pop", 0);
                s.popCap = j.value("cap", 0);
                s.settlers = j.value("set", 0);
                s.swordsmen = j.value("sw", 0);
                s.archers = j.value("ar", 0);
                s.idleSettlers = j.value("idle", 0);
                s.workers = j.value("work", 0);
                s.carriers = j.value("car", 0);
                s.buildings = j.value("bld", 0);
                s.built = j.value("built", 0);
                s.inProgress = j.value("prog", 0);
                s.enemyBuilt = j.value("ebld", 0);
                s.enemyPopulation = j.value("epop", 0);
                s.enemyArmy = j.value("earmy", 0);
                s.food = j.value("food", 0);
                s.wood = j.value("wood", 0);
                s.stone = j.value("stone", 0);
                s.planks = j.value("planks", 0);
                s.weapons = j.value("weap", 0);
                s.enemiesKilled = j.value("kills", 0);
                s.unitsLost = j.value("lost", 0);
                s.buildingsDestroyed = j.value("destroyed", 0);
                s.towersCaptured = j.value("captured", 0);
                loadedStats.push_back(s);
            }
            statsTracker_.replace(std::move(loadedStats), world_->gameTime);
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
        try {
            std::ifstream in(path);
            if (!in) continue;
            json root;
            in >> root;
            if (root.value("game", "") != "osadnicy" || !root.contains("world")) continue;

            SaveSlotInfo slot;
            slot.path = path.string();
            const json& world = root["world"];
            slot.gameTime = world.value("gameTime", 0.0f);
            slot.difficulty = world.value("difficulty", 1);
            slot.modified = entry.last_write_time(ec);
            if (root.contains("app") && root["app"].is_object()) {
                const auto& app = root["app"];
                if (app.contains("saveName") && app["saveName"].is_string()) {
                    slot.name = app["saveName"].get<std::string>();
                }
            }
            if (slot.name.empty()) slot.name = displayNameFromFilename(filename);
            slots.push_back(std::move(slot));
        } catch (const std::exception&) {
            // Uszkodzony albo niepełny plik - nie pokazujemy go na liście.
        }
    }
    std::sort(slots.begin(), slots.end(), [](const SaveSlotInfo& a, const SaveSlotInfo& b) {
        return a.modified > b.modified;
    });
    return slots;
}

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

void SettlersApp::openSaveBrowser() {
    if (!gameStarted_ || !world_) {
        if (world_) world_->pushMessage("Nie ma czego zapisać - rozpocznij grę", {1.0f, 0.6f, 0.4f, 1.0f});
        return;
    }
    GuiWindow* returnTo = nullptr;
    if (mode_ == Mode::Game) {
        showPause();
        returnTo = pauseWindow_;
    } else if (mode_ == Mode::Pause) {
        returnTo = pauseWindow_;
    } else if (mode_ == Mode::Menu) {
        returnTo = menuWindow_;
    } else {
        returnTo = gameOverWindow_;
    }
    openSubWindow(saveWindow_, returnTo);
}

void SettlersApp::openLoadBrowser() {
    GuiWindow* returnTo = nullptr;
    if (mode_ == Mode::Game) {
        showPause();
        returnTo = pauseWindow_;
    } else if (mode_ == Mode::Pause) {
        returnTo = pauseWindow_;
    } else if (mode_ == Mode::Menu) {
        returnTo = menuWindow_;
    } else {
        returnTo = gameOverWindow_;
    }
    openSubWindow(loadWindow_, returnTo);
}

void SettlersApp::saveToSelectedSlot() {
    const int selected = saveList_ ? saveList_->selected() : -1;
    if (selected < 0 || selected >= static_cast<int>(saveSlots_.size())) {
        if (world_) world_->pushMessage("Wybierz zapis do nadpisania albo kliknij Nowy zapis", {1.0f, 0.8f, 0.4f, 1.0f});
        return;
    }
    const SaveSlotInfo slot = saveSlots_[selected];
    if (saveGame(slot.path, slot.name)) closeSubWindow();
}

void SettlersApp::saveToNewSlot() {
    const std::string path = makeNewSavePath();
    const std::string name = makeNewSaveName();
    if (saveGame(path, name)) closeSubWindow();
}

void SettlersApp::loadSelectedSlot() {
    const int selected = loadList_ ? loadList_->selected() : -1;
    if (selected < 0 || selected >= static_cast<int>(saveSlots_.size())) {
        if (world_) world_->pushMessage("Wybierz zapis do wczytania", {1.0f, 0.8f, 0.4f, 1.0f});
        return;
    }
    loadGame(saveSlots_[selected].path);
}

} // namespace settlers
