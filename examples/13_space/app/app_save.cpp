// Zapis lotu na dysk (F5, menu pauzy) i wczytanie (F9 po ponownym uruchomieniu gry, menu główne).
// Plik JSON: "flight" - stan lotu z FlightSim::record (sim/flight_record.h), "app" - misja, odhaczone cele, samouczek.
#include <filesystem>
#include <fstream>
#include <sstream>

#include <nlohmann/json.hpp>

#include "app/space_app.h"
#include "core/logger.h"
#include "feature/gui/gui_button.h"

namespace space {

using nlohmann::json;

// W trybach testowych osobny plik - test nie nadpisuje zapisu gracza.
std::string SpaceApp::savePath() const { return test_ ? "save/space_test_save.json" : "save/space_save.json"; }

// Zapis lotu do JSON: stan symulacji (FlightRecord - orbita, statek, stopnie, czas) i stan aplikacji (misja,
// wykonane cele, krok samouczka...). Zniszczonego statku nie zapisujemy.
bool SpaceApp::saveFlight() {
    if (sim_.destroyed()) return false;
    json done = json::array();
    for (const Objective& o : objectives_) done.push_back(o.done);
    const json j{
        {"flight", json::parse(flightRecordToJson(sim_.record()))},
        {"app",
         {{"mission", static_cast<int>(mission_)},
          {"keepStage", keepStage_},
          {"objectives", done},
          {"missionComplete", missionComplete_},
          {"tutorialStep", static_cast<int>(tutorialStep_)},
          {"targetInclination", targetInclination_},
          {"flybyDone", flybyDone_}}},
    };
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(savePath()).parent_path(), ec);
    std::ofstream f(savePath());
    f << j.dump(2);
    if (!f) {
        LOG_WARN("Nie udało się zapisać lotu do {}", savePath());
        return false;
    }
    return true;
}

// Wczytanie: najpierw misja od nowa (cele, ustawienia), potem stan lotu i odhaczone cele z pliku.
// Wczytanie zapisu (odwrotność saveFlight). Zwraca false, gdy pliku nie ma albo JSON jest uszkodzony.
bool SpaceApp::loadFlight() {
    std::ifstream f(savePath());
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    try {
        const json j = json::parse(ss.str());
        FlightRecord record;
        if (!flightRecordFromJson(j.at("flight").dump(), record)) return false;
        const json& a = j.at("app");
        const int mission = a.at("mission").get<int>();
        if (mission < 0 || mission > static_cast<int>(MissionKind::AssistIce)) return false;
        keepStage_ = a.at("keepStage").get<bool>();
        keepStageButton_->setText(keepStage_ ? "Stopień 2: zostaje, cumowanie" : "Stopień 2: odrzucany (łatwiej)");
        newGame(static_cast<MissionKind>(mission));
        if (!sim_.restore(record)) {
            newGame();
            return false;
        }
        const json& done = a.at("objectives");
        for (size_t i = 0; i < objectives_.size() && i < done.size(); ++i) objectives_[i].done = done[i].get<bool>();
        missionComplete_ = a.at("missionComplete").get<bool>();
        tutorialStep_ = static_cast<TutorialStep>(std::clamp(a.at("tutorialStep").get<int>(), 0, static_cast<int>(TutorialStep::Done)));
        targetInclination_ = a.at("targetInclination").get<double>();
        flybyDone_ = a.value("flybyDone", 0u);   // starsze zapisy nie mają tego pola
        prevRef_ = sim_.refBody();
        sim_.events().clear();
        camUp_ = toFloat(sim_.up());
        return true;
    } catch (const json::exception& e) {
        LOG_WARN("Uszkodzony zapis lotu {}: {}", savePath(), e.what());
        return false;
    }
}

} // namespace space
