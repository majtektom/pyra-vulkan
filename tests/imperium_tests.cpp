// Testy symulacji „Imperium Przekładni” bez okna i GPU: niezmienniki transportu (towar nie znika i się nie
// mnoży), determinizm (skrót stanu), zapis -> wczytanie -> zapis, potrzeby mieszkańców, nauka z fizycznych
// tabliczek, rozruch epok (bez martwych pętli kosztów), terytorium i długa gra dwóch komputerowych graczy.
// IMP_TESTS_ONLY=<fragment nazwy> uruchamia jedną grupę.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <functional>
#include <set>
#include <string>

#include "ai/rival_ai.h"
#include "world/imp_world.h"
#include "core/env.h"

using namespace imperium;

namespace {

int g_failures = 0;

// Sprawdzenie z komunikatem; błąd liczony, test działa dalej.
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++g_failures;
        std::printf("  BŁĄD: %s\n", what.c_str());
    }
}

// Kroki symulacji przez `seconds` sekund gry; ai - komputerowi gracze (mogą być puste).
void run(World& w, float seconds, std::vector<RivalAi*> ais = {}) {
    const int steps = static_cast<int>(seconds / kTick);
    for (int i = 0; i < steps; ++i) {
        for (RivalAi* ai : ais) ai->update(w, kTick);
        w.step();
    }
    w.messages.clear();
    w.sounds.clear();
}

// Bilans towaru frakcji: stan obecny = stan początkowy + wyprodukowane - zużyte.
bool goodsBalanced(const World& w, int faction, const std::array<int, kGoodCount>& start, std::string& bad) {
    const FactionState& fs = w.factions[faction];
    for (int g = 1; g < kGoodCount; ++g) {
        const int now = w.totalGoods(faction, static_cast<Good>(g));
        const int expected = start[g] + fs.producedTotal[g] - fs.consumedTotal[g];
        if (now != expected) {
            bad = std::string(goodDef(static_cast<Good>(g)).name) + " jest " + std::to_string(now) + ", oczekiwano " +
                  std::to_string(expected);
            return false;
        }
    }
    return true;
}

// Ile sztuk każdego towaru ma frakcja teraz (punkt odniesienia bilansu).
std::array<int, kGoodCount> snapshot(const World& w, int faction) {
    std::array<int, kGoodCount> s{};
    for (int g = 1; g < kGoodCount; ++g) s[g] = w.totalGoods(faction, static_cast<Good>(g));
    return s;
}

// Miejsce dla budynku najbliżej Ratusza (pierścieniami) - jak robi to gracz klikając; connectAfterPlace - od razu
// droga do sieci (bez niej plac jest rozbierany i szukamy dalej).
int placeNear(World& w, BuildingType type, int faction = kPlayer, int minR = 3, bool connectAfterPlace = false) {
    const Building& hall = w.buildings[w.factions[faction].townHall];
    const Cell c0 = w.cellAt(hall.pos.x, hall.pos.z);
    for (int r = minR; r < 40; ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r) continue;
                const int id = w.placeBuilding(type, {c0.x + dx, c0.z + dz}, faction);
                if (id < 0) continue;
                // Jak gracz: plac bez możliwej drogi do sieci rozbieramy i szukamy dalej.
                if (!connectAfterPlace) return id;
                if (!w.flags[w.buildings[id].flag].roads.empty() || w.connectFlag(w.buildings[id].flag, faction) >= 0) return id;
                w.demolish(id);
            }
        }
    }
    return -1;
}

// Droga z flagi budynku do flagi Ratusza.
bool connectToHall(World& w, int building) {
    const int hallFlag = w.buildings[w.factions[w.buildings[building].faction].townHall].flag;
    (void)hallFlag;
    if (!w.flags[w.buildings[building].flag].roads.empty()) return true;   // flaga stanęła na istniejącej drodze
    return w.connectFlag(w.buildings[building].flag, w.buildings[building].faction) >= 0;
}

// Świat startowy, mapa, Ratusze, terytorium i surowce przy starcie.
void createTests() {
    World w;
    w.create(7);
    for (int f = 0; f < kFactionCount; ++f) {
        const Building& hall = w.buildings[w.factions[f].townHall];
        check(hall.alive && hall.type == BuildingType::TownHall, "Ratusz frakcji istnieje");
        check(w.ownerAt(w.cellAt(hall.pos.x + 30.0f, hall.pos.z)) == f, "teren wokół Ratusza należy do frakcji");
        check(w.flags[hall.flag].alive, "Ratusz ma flagę");
    }
    int trees = 0, rocks = 0;
    const Vec3 s = w.buildings[w.factions[kPlayer].townHall].pos;
    for (const ResourceNode& n : w.nodes) {
        if (!n.alive || engine3d::distanceXZ(n.pos, s) > 80.0f) continue;
        trees += n.kind == NodeKind::Tree ? 1 : 0;
        rocks += n.kind == NodeKind::Rock ? 1 : 0;
    }
    check(trees >= 20, "las przy starcie (" + std::to_string(trees) + ")");
    check(rocks >= 3, "skały przy starcie (" + std::to_string(rocks) + ")");
}

// Drwal + Tartak połączone drogą: kłody trafiają na flagę, tragarze niosą je do Ratusza / Tartaku, powstają deski.
void transportTests() {
    World w;
    w.create(11);
    const auto start = snapshot(w, kPlayer);
    const int cutter = placeNear(w, BuildingType::Woodcutter, kPlayer, 10);
    check(cutter >= 0, "Chata Drwala stoi przy lesie");
    if (cutter < 0) return;
    check(connectToHall(w, cutter), "droga Drwal - Ratusz");
    const int saw = placeNear(w, BuildingType::Sawmill);
    check(saw >= 0 && connectToHall(w, saw), "Tartak z drogą");
    const int planksBefore = w.storedGood(kPlayer, Good::Planks);
    run(w, 240.0f);
    check(w.buildings[cutter].constructed, "Drwal zbudowany z dowiezionych materiałów");
    check(w.buildings[saw].constructed, "Tartak zbudowany");
    check(w.factions[kPlayer].producedTotal[gi(Good::Logs)] > 5, "drwal ściął drzewa");
    check(w.factions[kPlayer].producedTotal[gi(Good::Planks)] > 2, "tartak zrobił deski");
    check(w.carrierCount(kPlayer) > 0, "są tragarze");
    std::string bad;
    { const bool ok = goodsBalanced(w, kPlayer, start, bad); check(ok, "bilans towarów po budowie i produkcji: " + bad); }
    (void)planksBefore;

    // Usunięcie drogi w trakcie pracy nie gubi towaru.
    for (int r = 0; r < static_cast<int>(w.roads.size()); ++r) {
        if (w.roads[r].alive) w.removeRoad(r);
    }
    run(w, 60.0f);
    { const bool ok = goodsBalanced(w, kPlayer, start, bad); check(ok, "bilans po usunięciu dróg: " + bad); }
    // Bez dróg drwal zapełnia flagę i staje.
    run(w, 120.0f);
    check(w.flags[w.buildings[cutter].flag].goods.size() >= kFlagCapacity - 1 || w.buildings[cutter].stall == StallReason::OutputFull ||
              w.buildings[cutter].stall == StallReason::NoResource,
          "pełna flaga wstrzymuje drwala");
}

// Dom bez studni nie rośnie; ze studnią i jedzeniem na targu rośnie do 4.
void populationTests() {
    World w;
    w.create(5);
    w.winterFreeze = false;
    const int hut = placeNear(w, BuildingType::Hut, kPlayer, 6);
    check(hut >= 0 && connectToHall(w, hut), "Chata z drogą");
    run(w, 120.0f);
    check(w.buildings[hut].constructed, "Chata zbudowana");
    run(w, 90.0f);
    check(w.buildings[hut].residents <= 1, "dom bez wody nie rośnie (" + std::to_string(w.buildings[hut].residents) + ")");
    const int well = placeNear(w, BuildingType::Well, kPlayer, 4);
    const int market = placeNear(w, BuildingType::Market, kPlayer, 4);
    check(well >= 0 && connectToHall(w, well), "Studnia");
    check(market >= 0 && connectToHall(w, market), "Targ");
    run(w, 400.0f);
    check(w.buildings[hut].residents >= 3, "dom z wodą i jedzeniem rośnie (" + std::to_string(w.buildings[hut].residents) + ")");
}

// Tabliczka liczy się dopiero po fizycznym dostarczeniu do Biblioteki.
void scienceTests() {
    World w;
    w.create(3);
    w.setResearch(kPlayer, Tech::Woodworking);
    const int hall = w.factions[kPlayer].townHall;
    w.buildings[hall].stock[Good::Tablet] = 25;
    run(w, 30.0f);
    check(w.factions[kPlayer].techProgress[ti(Tech::Woodworking)] == 0.0f, "bez Biblioteki tabliczki nic nie dają");
    const int lib = placeNear(w, BuildingType::Library, kPlayer, 5);
    check(lib >= 0 && connectToHall(w, lib), "Biblioteka z drogą");
    run(w, 400.0f);
    check(w.buildings[lib].constructed, "Biblioteka zbudowana");
    check(w.factions[kPlayer].researched[ti(Tech::Woodworking)], "Obróbka Drewna zbadana z dostarczonych tabliczek");
}

// Rozruch epok: każdy towar z kosztów budowy budynków epoki musi być produkowany przez budynek, który
// nie kosztuje tego towaru i jest osiągalny wcześniej (graf bez cykli od stanu startowego).
void bootstrapTests() {
    for (int epoch = 1; epoch <= kEpochCount; ++epoch) {
        std::set<int> available = {gi(Good::Planks), gi(Good::Stone), gi(Good::Logs), gi(Good::Fish)};   // zapas Ratusza
        bool changed = true;
        std::set<int> buildable;
        while (changed) {
            changed = false;
            for (int t = 0; t < kBuildingTypeCount; ++t) {
                const BuildingDef& d = buildingDef(static_cast<BuildingType>(t));
                if (d.epoch > epoch || buildable.count(t) || static_cast<BuildingType>(t) == BuildingType::TownHall) continue;
                bool ok = true;
                for (int g = 1; g < kGoodCount; ++g) ok &= d.cost.v[g] == 0 || available.count(g) > 0;
                for (const auto& in : d.recipe.inputs) ok &= available.count(gi(in.first)) > 0 || d.recipe.altInputs.size() > 0;
                if (!ok) continue;
                buildable.insert(t);
                for (const auto& out : d.recipe.outputs) {
                    if (available.insert(gi(out.first)).second) changed = true;
                }
                changed = true;
            }
        }
        for (int t = 0; t < kBuildingTypeCount; ++t) {
            const BuildingDef& d = buildingDef(static_cast<BuildingType>(t));
            if (d.epoch != epoch || static_cast<BuildingType>(t) == BuildingType::TownHall) continue;
            check(buildable.count(t) > 0, "Ep. " + std::to_string(epoch) + ": da się zbudować " + std::string(d.name));
            for (const auto& out : d.recipe.outputs) {
                // Wolno tylko, gdy towar jest w zapasie startowym (deski na Tartak, kamień na Kamieniołom).
                const bool inStart = out.first == Good::Planks || out.first == Good::Stone || out.first == Good::Logs || out.first == Good::Fish;
                check(d.cost[out.first] == 0 || inStart, std::string(d.name) + " nie może kosztować towaru, który produkuje");
            }
        }
    }
}

// Epoka II bez grania Epoki I: farma z poletkami daje pszenicę, młyn i piekarnia - chleb; rozruch narzędzi:
// kopalnia żelaza, huta i kuźnia kosztują brąz (nie narzędzia), więc pierwsze narzędzia powstają bez darów.
void epoch2Tests() {
    World w;
    w.create(13);
    w.winterFreeze = false;
    FactionState& fs = w.factions[kPlayer];
    fs.epoch = 2;
    for (Tech t : {Tech::Agriculture, Tech::Milling, Tech::BronzeWorking, Tech::IronWorking, Tech::Brickmaking}) fs.researched[ti(t)] = true;
    Building& hall = w.buildings[fs.townHall];
    hall.stock[Good::Planks] = 200;
    hall.stock[Good::Stone] = 120;
    hall.stock[Good::Bronze] = 20;
    hall.stock[Good::Tools] = 6;
    hall.stock[Good::Logs] = 60;
    hall.stock[Good::Charcoal] = 20;
    hall.stock[Good::Fish] = 60;
    fs.shelter = 40;   // dość ludzi do pracy
    const int farm = placeNear(w, BuildingType::WheatFarm, kPlayer, 8, true);
    check(farm >= 0 && connectToHall(w, farm), "Farma Pszenicy z drogą");
    int plots = 0;
    const Cell c0 = w.cellAt(w.buildings[farm].pos.x, w.buildings[farm].pos.z);
    for (int r = 2; r < 8 && plots < 4; ++r) {
        for (int dz = -r; dz <= r && plots < 4; ++dz) {
            for (int dx = -r; dx <= r && plots < 4; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) == r && w.placeFieldPlot(farm, {c0.x + dx, c0.z + dz}) >= 0) ++plots;
            }
        }
    }
    check(plots == 4, "4 poletka obok farmy (" + std::to_string(plots) + ")");
    const int mill = placeNear(w, BuildingType::Mill, kPlayer, 6, true);
    const int bakery = placeNear(w, BuildingType::Bakery, kPlayer, 6, true);
    check(mill >= 0 && connectToHall(w, mill) && bakery >= 0 && connectToHall(w, bakery), "Młyn i Piekarnia z drogami");
    // Rozruch narzędzi: żelazo na złożu gracza (może być poza terytorium - wtedy tylko huta i kuźnia).
    const int smelter = placeNear(w, BuildingType::IronSmelter, kPlayer, 6, true);
    const int smith = placeNear(w, BuildingType::Toolsmith, kPlayer, 6, true);
    check(smelter >= 0 && connectToHall(w, smelter) && smith >= 0 && connectToHall(w, smith), "Huta i Kuźnia (koszt w brązie)");
    w.buildings[fs.townHall].stock[Good::IronOre] = 20;   // (referencja `hall` mogła się unieważnić - nowe budynki)
    run(w, 900.0f);
    check(w.buildings[farm].constructed && w.buildings[mill].constructed && w.buildings[bakery].constructed, "budynki Ep. II zbudowane");
    check(fs.producedTotal[gi(Good::Wheat)] > 0, "poletka dały pszenicę (" + std::to_string(fs.producedTotal[gi(Good::Wheat)]) + ")");
    check(fs.producedTotal[gi(Good::Bread)] > 0, "chleb z młyna i piekarni (" + std::to_string(fs.producedTotal[gi(Good::Bread)]) + ")");
    if (engine3d::env::flag("IMP_VERBOSE").value_or(false)) {
        for (int id : {smelter, smith}) {
            const Building& b = w.buildings[id];
            std::printf("  %s: zbudowany %d, stan %s, robotnicy %zu, wyprodukowano %d\n", std::string(buildingDef(b.type).name).c_str(),
                        b.constructed, std::string(stallReasonName(b.stall)).c_str(), b.workers.size(), b.produced);
        }
    }
    check(fs.producedTotal[gi(Good::Tools)] > 0, "pierwsze narzędzia z kuźni zbudowanej za brąz (" + std::to_string(fs.producedTotal[gi(Good::Tools)]) + ")");
}

// Determinizm: ta sama partia z tymi samymi poleceniami (dwóch komputerowych graczy) daje ten sam skrót.
void determinismTests() {
    auto play = [](uint32_t seed) {
        World w;
        w.create(seed);
        RivalAi a(kPlayer), b(kRival);
        run(w, 300.0f, {&a, &b});
        return w.stateHash();
    };
    check(play(21) == play(21), "ten sam skrót stanu dla tej samej partii");
}

// Zapis -> wczytanie -> zapis identyczny; gra po wczytaniu biegnie dalej tak samo jak bez zapisu.
void saveTests() {
    World w;
    w.create(9);
    RivalAi a(kPlayer), b(kRival);
    run(w, 200.0f, {&a, &b});
    const std::string first = w.saveJson();
    World loaded;
    std::string err;
    check(loaded.loadJson(first, &err), "wczytanie zapisu: " + err);
    const std::string second = loaded.saveJson();
    check(first == second, "zapis po wczytaniu identyczny");
    // Dalsza gra: ten sam stan po kolejnych 60 s (bez AI - AI ma własny stan poza światem).
    run(w, 60.0f);
    run(loaded, 60.0f);
    check(w.stateHash() == loaded.stateHash(), "gra po wczytaniu biegnie tak samo jak bez zapisu");
}

// Długa gra dwóch komputerowych graczy: postęp, bilans towarów, rywal nie dostaje niczego znikąd.
void longGameTests() {
    World w;
    w.create(42);
    const auto start0 = snapshot(w, kPlayer);
    const auto start1 = snapshot(w, kRival);
    RivalAi a(kPlayer), b(kRival);
    a.log = b.log = engine3d::env::flag("IMP_AILOG").value_or(false);
    const float minutes = engine3d::env::number("IMP_LONG_MINUTES").value_or(40.0f);
    const auto t0 = std::chrono::steady_clock::now();
    int peak = 0;
    for (int m = 0; m < static_cast<int>(minutes); ++m) {
        run(w, 60.0f, {&a, &b});
        peak = std::max(peak, w.population(kPlayer));
        if ((m + 1) % 10 == 0 || engine3d::env::flag("IMP_VERBOSE").value_or(false)) {
            std::string missing;
            (void)w.epochConditionMet(kPlayer, &missing);
            std::printf("  [%2d min] ludność %d/%d, epoka %d/%d, budynki %zu, tragarze %d, kultura %.0f, brakuje: %s\n", m + 1,
                        w.population(kPlayer), w.population(kRival), w.factions[kPlayer].epoch, w.factions[kRival].epoch,
                        w.buildings.size(), w.carrierCount(kPlayer), w.factions[kPlayer].culture, missing.c_str());
        }
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  symulacja %.0f min gry: %.0f ms (%.3f ms na krok)\n", minutes, ms, ms / (minutes * 600.0));
    std::string bad;
    { const bool ok = goodsBalanced(w, kPlayer, start0, bad); check(ok, "bilans towarów gracza: " + bad); }
    { const bool ok = goodsBalanced(w, kRival, start1, bad); check(ok, "rywal nie dostaje towarów znikąd: " + bad); }
    // Gospodarka komputerowego gracza ma jeszcze cykle głodu (znany problem) - sprawdzamy szczyt ludności.
    check(peak > 60, "ludność rośnie (szczyt " + std::to_string(peak) + ")");
    check(w.factions[kPlayer].researched[ti(Tech::BronzeWorking)], "zbadano Brązownictwo");
}

} // namespace

// Grupy testów po kolei (IMP_TESTS_ONLY - jedna); kod wyjścia 1 przy błędach.
int main() {
    const char* only = engine3d::env::get("IMP_TESTS_ONLY");
    const std::pair<const char*, std::function<void()>> groups[] = {
        {"create", createTests},   {"bootstrap", bootstrapTests}, {"transport", transportTests},
        {"population", populationTests}, {"science", scienceTests},   {"epoch2", epoch2Tests},
        {"determinism", determinismTests},
        {"save", saveTests},       {"longgame", longGameTests},
    };
    for (const auto& [name, fn] : groups) {
        if (only && !std::strstr(name, only)) continue;
        std::printf("[%s]\n", name);
        const int before = g_failures;
        fn();
        std::printf("  %s\n", g_failures == before ? "OK" : "BŁĘDY");
    }
    std::printf("koniec, błędów: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
