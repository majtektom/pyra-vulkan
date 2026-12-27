#ifndef ENGINE3D_SLANGC
#define ENGINE3D_SLANGC "slangc"   // CMake podaje pełną ścieżkę (third_party/slang-*)
#endif
#include "render/shader_hot_reload.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

#include <sys/inotify.h>
#include <unistd.h>

#include "core/logger.h"

namespace engine3d {

namespace fs = std::filesystem;

// Włącza obserwację katalogu źródeł (z podkatalogami); bez inotify przeładowanie po prostu nie działa.
ShaderHotReload::ShaderHotReload(const std::string& shaderDir, const std::string& outputDir)
    : shaderDir_(shaderDir), outputDir_(outputDir) {
    // Tryb nieblokujący: read() bez nowych zdarzeń wraca od razu, zamiast zatrzymać wątek gry.
    inotifyFd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotifyFd_ < 0) {
        LOG_ERROR("[ShaderHotReload] inotify_init się nie powiódł - brak śledzenia zmian shaderów");
        return;
    }
    watchDirectory("");
}

// Zamyka inotify (razem ze wszystkimi obserwacjami). Trwającą kompilację dokańcza destruktor build_.
ShaderHotReload::~ShaderHotReload() {
    if (inotifyFd_ >= 0) close(inotifyFd_);
}

// inotify nie schodzi do podkatalogów, więc każdy dostaje własną obserwację. Zapis pliku to IN_CLOSE_WRITE albo - gdy
// edytor pisze do pliku tymczasowego i zmienia mu nazwę - IN_MOVED_TO. (IN_MODIFY zgłaszałoby ten sam zapis kilka razy.)
void ShaderHotReload::watchDirectory(const std::string& relative) {
    const fs::path directory = fs::path(shaderDir_) / relative;
    const int watch = inotify_add_watch(inotifyFd_, directory.c_str(), IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
    if (watch < 0) {
        LOG_ERROR("[ShaderHotReload] nie można śledzić katalogu shaderów: {}", directory.string());
        return;
    }
    watched_[watch] = relative;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(directory, error))
        if (entry.is_directory(error)) watchDirectory((fs::path(relative) / entry.path().filename()).string());
}

void ShaderHotReload::readEvents() {
    alignas(inotify_event) char buffer[4096];
    for (ssize_t length; (length = read(inotifyFd_, buffer, sizeof(buffer))) > 0;) {
        for (const char* at = buffer; at < buffer + length;) {
            inotify_event event;
            std::memcpy(&event, at, sizeof(event));
            const char* name = at + sizeof(event);   // nazwa pliku leży zaraz za zdarzeniem
            at += sizeof(event) + event.len;
            const auto directory = watched_.find(event.wd);
            if (event.len == 0 || directory == watched_.end()) continue;
            const fs::path file = fs::path(directory->second) / name;
            if (event.mask & IN_ISDIR) {
                watchDirectory(file.string());   // nowy podkatalog
            } else if (!(event.mask & IN_CREATE) && file.extension() == ".slang") {
                pending_.insert(file.generic_string());
            }
        }
    }
}

void ShaderHotReload::check() {
    if (inotifyFd_ < 0) return;
    readEvents();

    if (build_.valid() && build_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::vector<std::string> bundles = build_.get();
        if (onChanged_)
            for (const std::string& bundle : bundles) onChanged_(bundle);
    }
    // Zapis w trakcie kompilacji czeka na jej koniec: dwie naraz pisałyby do tych samych plików.
    if (!build_.valid() && !pending_.empty()) {
        build_ = std::async(std::launch::async, [this, changed = std::move(pending_)] { return rebuild(changed); });
        pending_.clear();
    }
}

// Wiersz bundle.txt: "gbuffer.vert.spv vertex vertexMain gbuffer/gbuffer.slang"; nazwa paczki to nazwa katalogu.
std::vector<ShaderHotReload::Target> ShaderHotReload::readTargets() const {
    std::vector<Target> targets;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(outputDir_, error)) {
        std::ifstream list(entry.path() / "bundle.txt");
        for (std::string line; std::getline(list, line);) {
            Target target;
            std::stringstream words(line);
            if (!(words >> target.output >> target.stage >> target.entry >> target.source)) continue;
            target.bundle = entry.path().filename().string();
            target.output = (entry.path() / target.output).string();
            targets.push_back(std::move(target));
        }
    }
    return targets;
}

// Wiersze "import shared.lighting.pbr;" wskazują plik shared/lighting/pbr.slang. visited - pliki już sprawdzone
// (ten sam moduł importuje wiele innych, a dwa moduły mogą importować się nawzajem).
bool ShaderHotReload::dependsOn(const std::string& source, const std::set<std::string>& changed, std::set<std::string>& visited) const {
    if (changed.contains(source)) return true;
    if (!visited.insert(source).second) return false;
    std::ifstream file(fs::path(shaderDir_) / source);
    for (std::string line; std::getline(file, line);) {
        std::string word, module;
        if (!(std::stringstream(line) >> word >> module) || word != "import") continue;
        module.erase(std::min(module.find(';'), module.size()));
        std::replace(module.begin(), module.end(), '.', '/');
        if (dependsOn(module + ".slang", changed, visited)) return true;
    }
    return false;
}

bool ShaderHotReload::compile(const Target& target, const std::string& output) const {
    // Te same flagi co w cmake/ShaderBundles.cmake (ich znaczenie opisuje komentarz na górze tamtego pliku).
    const std::string command = std::string("\"") + ENGINE3D_SLANGC + "\" \"" + shaderDir_ + "/" + target.source + "\" -entry " +
                                target.entry + " -stage " + target.stage + " -target spirv -profile spirv_1_6 -I \"" + shaderDir_ +
                                "\" -fvk-use-entrypoint-name -matrix-layout-column-major -warnings-disable 39001,41012 -o \"" +
                                output + "\"";
    return std::system(command.c_str()) == 0;
}

std::vector<std::string> ShaderHotReload::rebuild(const std::set<std::string>& changed) const {
    std::vector<Target> targets = readTargets();
    std::erase_if(targets, [&](const Target& target) {
        std::set<std::string> visited;
        return !dependsOn(target.source, changed, visited);
    });
    if (targets.empty()) {
        for (const std::string& file : changed) LOG_WARN("[ShaderHotReload] żaden shader nie używa pliku {}", file);
        return {};
    }

    // Moduł wspólny potrafi dotyczyć prawie stu plików - kompilujemy równolegle na połowie rdzeni, resztę zostawiamy grze.
    std::vector<char> compiled(targets.size(), 0);
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t i; (i = next++) < targets.size();) compiled[i] = compile(targets[i], targets[i].output + ".tmp");
    };
    {
        std::vector<std::jthread> workers;
        const size_t count = std::min<size_t>(std::max(1u, std::thread::hardware_concurrency() / 2), targets.size());
        for (size_t i = 0; i < count; ++i) workers.emplace_back(work);
    }   // destruktory jthread czekają na koniec pracy

    // Paczka podmienia się w całości: shader wierzchołków z nowej wersji nie pasowałby do pikseli ze starej.
    std::map<std::string, bool> bundles;
    for (size_t i = 0; i < targets.size(); ++i) bundles.try_emplace(targets[i].bundle, true).first->second &= compiled[i] != 0;
    std::error_code error;
    for (const Target& target : targets) {
        if (bundles[target.bundle]) fs::rename(target.output + ".tmp", target.output, error);
        else fs::remove(target.output + ".tmp", error);
    }
    std::vector<std::string> replaced;
    for (const auto& [bundle, ok] : bundles) {
        if (ok) {
            LOG_INFO("[ShaderHotReload] przekompilowano: {}", bundle);
            replaced.push_back(bundle);
        } else {
            LOG_ERROR("[ShaderHotReload] błąd kompilacji: {} - zostaje poprzednia wersja", bundle);
        }
    }
    return replaced;
}

} // namespace engine3d
