// Test przeładowania shaderów w trakcie gry: prawdziwy slangc i inotify na małych shaderach w katalogu tymczasowym,
// bez okna i GPU. Zmiana pliku albo modułu, z którego korzysta, ma przebudować właściwe paczki - każdą raz.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "core/logger.h"
#include "render/shader_hot_reload.h"

using namespace engine3d;
namespace fs = std::filesystem;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}

// Zapisuje cały plik tekstowy (tworzy też katalogi).
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

// Zawartość pliku jako bajty.
std::string read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Shader compute zapisujący do bufora wynik wyrażenia.
std::string shader(const std::string& imports, const std::string& expression) {
    return imports + "[[vk::binding(0, 0)]] RWStructuredBuffer<float> result;\n"
                     "[shader(\"compute\")] [numthreads(1, 1, 1)] void mainTest() { result[0] = " + expression + "; }\n";
}

} // namespace

// Test przeładowania shaderów; kod wyjścia != 0 przy błędzie.
int main() {
    Logger::getInstance().setLevel(LogLevel::Critical);   // błąd kompilacji jest tu zamierzony
    const fs::path root = fs::temp_directory_path() / ("engine3d_hot_reload_tests_" + std::to_string(getpid()));
    const fs::path source = root / "src", output = root / "out";
    // Nazwa pliku inna niż paczki (jak fog/fog_volume.slang), wspólny moduł dwa katalogi głębiej i importowany pośrednio.
    write(source / "shared/math/base.slang", "public float base() { return 1.0; }\n");
    write(source / "shared/math/middle.slang", "import shared.math.base;\npublic float middle() { return base() * 2.0; }\n");
    write(source / "fog/fog_volume.slang", shader("import shared.math.middle;\n", "middle()"));
    write(source / "sky/sky.slang", shader("", "3.0"));
    write(output / "fog/bundle.txt", "fog_volume.comp.spv compute mainTest fog/fog_volume.slang\n");
    write(output / "sky/bundle.txt", "sky.comp.spv compute mainTest sky/sky.slang\n");

    std::vector<std::string> reported;
    {
        ShaderHotReload reload(source.string(), output.string());
        reload.setOnChanged([&](const std::string& name) { reported.push_back(name); });
        // Kolejne klatki gry: do zgłoszenia paczki (najwyżej 20 s), potem jeszcze chwilę - drugie zgłoszenie byłoby błędem.
        const auto frames = [&](bool expectReport) {
            reported.clear();
            using Clock = std::chrono::steady_clock;
            const auto limit = Clock::now() + std::chrono::seconds(expectReport ? 20 : 2);
            while (reported.empty() && Clock::now() < limit) {
                reload.check();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            const auto quiet = Clock::now() + std::chrono::milliseconds(expectReport ? 700 : 0);
            while (Clock::now() < quiet) {
                reload.check();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        };

        write(source / "sky/sky.slang", shader("", "4.0"));
        frames(true);
        check(reported == std::vector<std::string>{"sky"} && !read(output / "sky/sky.comp.spv").empty(), "zmiana pliku: jedna paczka, raz");

        write(source / "shared/math/base.slang", "public float base() { return 5.0; }\n");
        frames(true);
        check(reported == std::vector<std::string>{"fog"} && !read(output / "fog/fog_volume.comp.spv").empty(),
              "zmiana modułu wspólnego przebudowuje shader, który importuje go pośrednio");

        const std::string working = read(output / "sky/sky.comp.spv");
        write(source / "sky/sky.slang", "to nie jest shader");
        frames(false);
        check(reported.empty() && read(output / "sky/sky.comp.spv") == working && !fs::exists(output / "sky/sky.comp.spv.tmp"),
              "błąd kompilacji: zostaje poprzednia wersja, bez powiadomienia");

        // Edytory zapisują często do pliku tymczasowego i zmieniają mu nazwę.
        write(source / "sky/sky.slang.nowy", shader("", "6.0"));
        fs::rename(source / "sky/sky.slang.nowy", source / "sky/sky.slang");
        frames(true);
        check(reported == std::vector<std::string>{"sky"} && read(output / "sky/sky.comp.spv") != working, "zapis przez zmianę nazwy pliku");
    }
    fs::remove_all(root);
    std::printf("shader_hot_reload_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
