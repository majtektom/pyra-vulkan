/**
 * app_autoplay.cpp - Tryb SETTLERS_AUTOPLAY: AI gra za obie strony, stan partii w logu co 30 s gry (budynki, place, transport,
 * wydajność warsztatów), opcjonalny zapis w zadanej chwili.
 */
#include <filesystem>
#include <set>
#include <random>
#include <nlohmann/json.hpp>
#include "app/settlers_app.h"
#include "core/env.h"

namespace settlers {

// SETTLERS_AUTOPLAY: co 30 s gry wypisuje stan obu stron, a po zadanym czasie (lub końcu partii) zamyka program.
void SettlersApp::updateAutoplay() {
    const World& w = *world_;
    // SETTLERS_SAVEAT=<s>: zapis stanu w tej chwili gry (osobny plik - nie nadpisuje zapisu gracza).
    if (const auto sa = env::number("SETTLERS_SAVEAT"); sa && !autoplaySaved_ && w.gameTime >= *sa) {
        autoplaySaved_ = true;
        saveGame("save/settlers_autoplay_save.json");
    }
    if (slowAt_ > 0.0f && w.gameTime >= slowAt_ && gameSpeed_ != 1) {
        gameSpeed_ = 1;
        LOG_INFO("[autoplay] t={}s: zwolnienie do x1 (pomiar wydajności)", static_cast<int>(w.gameTime));
    }
    if (w.gameTime >= nextAutoplayLog_) {
        nextAutoplayLog_ += 30.0f;
        for (int f = 0; f < kFactionCount; ++f) {
            const FactionState& fs = w.factions[f];
            int built = 0, sites = 0, soldiers = 0, workers = 0;
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f) continue;
                (b.constructed ? built : sites)++;
            }
            for (const auto& u : w.units) {
                if (!u.alive || u.faction != f) continue;
                if (u.type != UnitType::Settler) ++soldiers;
                else if (u.building >= 0) ++workers;
            }
            LOG_INFO("[autoplay] t={}s {}: deski={} kamień={} żywność={} pop={}/{} bud={} plac={} wojsko={} pracuje={} zabici={} straty={} fale={}",
                     static_cast<int>(w.gameTime), factionName(f), fs.res[CarryType::Planks], fs.res[CarryType::Stone], fs.res.food(),
                     fs.population, fs.popCap, built, sites, soldiers, workers, fs.enemiesKilled, fs.unitsLost,
                     fs.waveNumber);
        }
        for (int f = 0; f < kFactionCount; ++f) {
            // Transport: drogi, tragarze, towary na flagach, dostawy, magazyny, przestoje warsztatów.
            int roadCount = 0, onFlags = 0, producers = 0, blocked = 0, unlinked = 0;
            for (const auto& r : w.roads) roadCount += (r.alive && r.faction == f) ? 1 : 0;
            for (const auto& fl : w.flags) {
                if (fl.alive && fl.faction == f) onFlags += static_cast<int>(fl.goods.size());
            }
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f || !b.constructed || !producesGoods(b.type)) continue;
                ++producers;
                if (!w.buildingLinked(b)) ++unlinked;
                else if (b.outputBlocked) ++blocked;
            }
            const TransportStats ts = w.transportStats(f);
            Resources unfunded;   // na jakie towary czekają dostawy bez pokrycia w magazynach
            for (const auto& o : w.orders) {
                if (o.alive && o.faction == f && !o.funded) unfunded[o.type] += o.amount;
            }
            if (unfunded.total() > 0) LOG_INFO("[autoplay] {}: dostawy czekają na: {}", factionName(f), stockSummary(unfunded, 6));
            int barracks = 0, queued = 0, garrisoned = 0, towers = 0;   // wojsko: koszary, kolejka, wieże i ich załogi
            for (const auto& b : w.buildings) {
                towers += (b.alive && b.faction == f && w.isCapturable(b)) ? 1 : 0;
                if (!b.alive || b.faction != f || b.type != BuildingType::Barracks) continue;
                barracks += b.constructed ? 1 : 0;
                queued += static_cast<int>(b.trainQueue.size());
            }
            for (const auto& u : w.units) garrisoned += (u.alive && u.faction == f && u.state == UnitState::Garrison) ? 1 : 0;
            {   // Budynki wg typu (ukończone; w nawiasie place budowy) - gdzie urywa się łańcuch produkcji.
                std::array<int, static_cast<size_t>(BuildingType::Count)> done{}, sites{};
                for (const auto& b : w.buildings) {
                    if (b.alive && b.faction == f) (b.constructed ? done : sites)[static_cast<size_t>(b.type)]++;
                }
                std::string list;
                for (size_t t = 0; t < done.size(); ++t) {
                    if (done[t] + sites[t] == 0) continue;
                    list += std::string(list.empty() ? "" : ", ") + buildingDef(static_cast<BuildingType>(t)).name + " " +
                            std::to_string(done[t]) + (sites[t] ? "(+" + std::to_string(sites[t]) + ")" : "");
                }
                std::string trees;   // drzewa w zasięgu każdego drwala (las się nie kończy = leśniczy działa)
                for (const auto& b : w.buildings) {
                    if (b.alive && b.faction == f && b.type == BuildingType::Woodcutter && b.constructed) {
                        trees += (trees.empty() ? "" : "/") + std::to_string(b.resourcesInRange);
                    }
                }
                LOG_INFO("[autoplay] budynki {}: {} | drzewa przy drwalach: {} | magazyny: {}", factionName(f), list,
                         trees.empty() ? "-" : trees, stockSummary(w.factions[f].res, 12));
            }
            // Place budowy: droga, dowiezione materiały, zlecenia i czy ich źródło jest osiągalne drogami.
            for (const auto& b : w.buildings) {
                if (!b.alive || b.faction != f || b.constructed) continue;
                int ord = 0, unreachable = 0;
                std::vector<float> dist;
                std::vector<int> prev;
                if (b.flag >= 0) w.roadDistancesFrom(b.flag, dist, prev);
                for (const auto& o : w.orders) {
                    if (!o.alive || &w.buildings[o.dest] != &b) continue;
                    ++ord;
                    const int src = o.source >= 0 ? w.buildings[o.source].flag : o.sourceFlag;
                    if (o.funded && !o.picked && src >= 0 && (dist.empty() || dist[src] >= 1e8f)) ++unreachable;
                }
                LOG_INFO("[autoplay] plac {} {}: droga {}, dowiezione {}/{}, zlecenia {} (źródło bez drogi: {}), postęp {:.0f}%",
                         factionName(f), buildingDef(b.type).name, w.flagConnected(b.flag) ? "tak" : "NIE", b.delivered.total(),
                         buildingDef(b.type).cost.total(), ord, unreachable, b.progress * 100.0f);
            }
            int freeSoldiers = 0;
            for (const auto& u : w.units) {
                freeSoldiers += (u.alive && u.faction == f && u.type != UnitType::Settler && u.state != UnitState::Garrison &&
                                 u.state != UnitState::GoGarrison) ? 1 : 0;
            }
            LOG_INFO("[autoplay] wojsko {}: broń={} koszary={} w kolejce={} wieże={} w załogach={} wolni żołnierze={} "
                     "ludność={}/{} fale={}", factionName(f), w.factions[f].res[CarryType::Weapons], barracks, queued, towers,
                     garrisoned, freeSoldiers, w.factions[f].population, w.factions[f].popCap, w.factions[f].waveNumber);
            LOG_INFO("[autoplay] transport {}: drogi={} tragarze={}/{} zajęci={} na flagach={} dostawy={} (bez towaru {}) "
                     "magazyn={}/{} warsztaty={} bez drogi={} wstrzymane={}",
                     factionName(f), roadCount, ts.carriers, ts.target, ts.busy, onFlags, ts.ordersWaiting, ts.ordersUnfunded,
                     w.storageUsedOf(f), w.storageCapacityOf(f), producers, unlinked, blocked);
        }
        {
            int units = 0;
            for (const auto& u : w.units) units += u.alive ? 1 : 0;
            LOG_INFO("[autoplay] wydajność gry: fps={:.0f} jednostek={} (przyspieszenie x{})", engine_.getCurrentFPS(), units, gameSpeed_);
            // Mgła wojny AI: ile mapy zna każda strona i czy odkryła już budynki przeciwnika.
            for (int f = 0; f < kFactionCount; ++f) {
                int known = 0;
                for (const auto& b : w.buildings) known += (b.alive && b.faction != f && w.exploredBy(f, b.pos)) ? 1 : 0;
                const int scout = w.factions[f].aiScout;
                LOG_INFO("[autoplay] zwiad {}: odkryte {:.0f}% mapy, znane budynki wroga {}, zwiadowca {}", factionName(f),
                         w.exploredFraction(f) * 100.0f, known,
                         scout >= 0 && w.units[scout].alive ? World::stateName(w.units[scout].state) : "brak");
            }
            // Sloty: rozmiar wektora / żywe obiekty - przy ponownym używaniu slotów wektor nie rośnie przez całą partię.
            auto alive = [](const auto& v) { int n = 0; for (const auto& x : v) n += x.alive ? 1 : 0; return n; };
            LOG_INFO("[autoplay] sloty (wektor/żywe): jednostki {}/{} budynki {}/{} flagi {}/{} drogi {}/{} zlecenia {}/{} "
                     "surowce {}/{}", w.units.size(), alive(w.units), w.buildings.size(), alive(w.buildings), w.flags.size(),
                     alive(w.flags), w.roads.size(), alive(w.roads), w.orders.size(), alive(w.orders), w.nodes.size(), alive(w.nodes));
        }
        if (audio_) LOG_INFO("[autoplay] audio: muzyka={} grająca={} szczyt={:.3f} głosy={}", audio_->currentMusic(),
                             audio_->isMusicPlaying(), audio_->peakLevel(), audio_->activeVoices());
    }
    if (w.winner >= 0 || w.gameTime >= autoplaySeconds_) {
        if (env::flag("SETTLERS_FLAGDUMP").value_or(false)) {
            for (size_t i = 0; i < w.flags.size(); ++i) {
                const Flag& fl = w.flags[i];
                if (!fl.alive || fl.goods.empty()) continue;
                LOG_INFO("[flagi] {} f={} bud={} towary={} wolne={} conn={}", i, fl.faction,
                         fl.building >= 0 ? buildingDef(w.buildings[fl.building].type).name : "-", fl.goods.size(),
                         w.flagAvailableGoods(fl), fl.connected);
            }
        }
        // Wydajność warsztatów: najlepszy budynek danego typu (bez przestojów), towary na minutę od ukończenia.
        // Do strojenia czasów pracy tak, by zgadzały się proporcje AI (np. tartak przerabia kłody 4 drwali).
        {
            std::array<float, kBuildingTypeCount> best{};
            for (const auto& b : w.buildings) {
                const float minutes = (w.gameTime - b.constructedTime) / 60.0f;
                if (!b.alive || !b.constructed || !producesGoods(b.type) || minutes < 5.0f) continue;
                best[static_cast<size_t>(b.type)] =
                    std::max(best[static_cast<size_t>(b.type)], static_cast<float>(b.produced * productionDef(b.type).outputCount) / minutes);
            }
            std::string line;
            for (size_t t = 0; t < best.size(); ++t) {
                if (best[t] <= 0.0f) continue;
                line += std::format("{}{} {:.1f}", line.empty() ? "" : ", ", buildingDef(static_cast<BuildingType>(t)).name, best[t]);
            }
            LOG_INFO("[autoplay] wydajność (najlepszy budynek, towary/min): {}", line);
        }
        LOG_INFO("[autoplay] koniec: t={}s zwycięzca={}", static_cast<int>(w.gameTime),
                 w.winner >= 0 ? factionName(w.winner) : "brak");
        autoplaySeconds_ = 0.0f;
        pushQuitEvent();
    }
}

} // namespace settlers
