#pragma once

#include <functional>
#include <future>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace engine3d {

/**
 * @brief Przeładowanie shaderów na gorąco (Shader Hot Reload): zapis pliku `.slang` w trakcie gry od razu widać na ekranie.
 *
 * 1. Jądro Linuksa (mechanizm **inotify**) zgłasza zapis pliku w `shaderDir` albo dowolnym podkatalogu.
 * 2. Szukamy shaderów zbudowanych z tego pliku - wprost albo przez `import` (zmiana `shared/lighting/pbr.slang` dotyczy
 *    kilku shaderów). Co i jak się kompiluje, mówią pliki `bundle.txt`, które CMake zapisuje obok wyników
 *    (cmake/ShaderBundles.cmake) - silnik nie zgaduje tego z nazw.
 * 3. `slangc` kompiluje je w tle (gra się nie zatrzymuje) do plików tymczasowych. Udana paczka zastępuje stare pliki
 *    .spv; po błędzie kompilacji zostaje poprzednia, działająca wersja.
 * 4. Callback `onChanged` każe systemowi materiałów utworzyć potoki od nowa. Potoki przebiegów samego silnika (deferred,
 *    mgła, ocean...) powstają raz przy starcie - te widać dopiero po ponownym uruchomieniu, już bez budowania projektu.
 */
class ShaderHotReload {
public:
    using Callback = std::function<void(const std::string& shaderName)>;

    ShaderHotReload(const std::string& shaderDir, const std::string& outputDir);
    ~ShaderHotReload();

    ShaderHotReload(const ShaderHotReload&) = delete;
    ShaderHotReload& operator=(const ShaderHotReload&) = delete;

    /**
     * @brief Ustawia callback wywoływany (w wątku wołającym check) po udanej kompilacji paczki shaderów, np. "terrain".
     */
    void setOnChanged(Callback cb) { onChanged_ = std::move(cb); }

    /**
     * @brief Odbiera zdarzenia zapisu i gotowe wyniki kompilacji. Wołane co klatkę gry, nie czeka na nic.
     */
    void check();

private:
    // Jeden plik wynikowy .spv: z jakiego źródła, z której funkcji i dla którego etapu potoku powstaje.
    struct Target {
        std::string bundle, output, stage, entry, source;
    };

    // Obserwuje katalog i jego podkatalogi; relative - ścieżka względem katalogu shaderów ("" - on sam).
    void watchDirectory(const std::string& relative);
    // Zdarzenia inotify z tej klatki -> pending_.
    void readEvents();
    // Lista wszystkich plików wynikowych z bundle.txt.
    std::vector<Target> readTargets() const;
    // Czy plik `source` jest jednym z `changed` albo importuje (także pośrednio) któryś z nich.
    bool dependsOn(const std::string& source, const std::set<std::string>& changed, std::set<std::string>& visited) const;
    // Kompiluje wszystko, co zależy od zmienionych plików; wynik - nazwy paczek podmienionych na nowe. Działa w tle.
    std::vector<std::string> rebuild(const std::set<std::string>& changed) const;
    // Woła slangc z flagami builda; wynik trafia do pliku `output`.
    bool compile(const Target& target, const std::string& output) const;

    int inotifyFd_ = -1;                              // Deskryptor pliku inotify.
    std::string shaderDir_;                           // Katalog źródeł shaderów.
    std::string outputDir_;                           // Katalog skompilowanych plików SPIR-V.
    Callback onChanged_;
    std::unordered_map<int, std::string> watched_;    // Numer obserwacji inotify -> katalog (względny).
    std::set<std::string> pending_;                   // Zapisane pliki, które czekają na kompilację.
    std::future<std::vector<std::string>> build_;     // Trwająca kompilacja (najwyżej jedna naraz).
};

} // namespace engine3d
