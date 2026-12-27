// Testy emitera cząsteczek (CPU, bez okna i GPU): wyrzut, wygaszanie koloru, przyspieszenie, źródło.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "core/random.h"
#include "feature/particle/emitter.h"
#include "feature/particle/system.h"
#include "feature/particle/types.h"

using namespace engine3d;
using namespace engine3d::particles;

namespace {
int failures = 0;
// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}
} // namespace

// Testy emitera cząsteczek: wyrzut (burst) w zakresie i limicie, wygaszanie koloru i rozmiaru, przyspieszenie (parabola),
// źródło ciągłe w punkcie świata i opis emitera przez EmitterSettings.
int main() {
    seedRandom(7);
    {   // Wyrzut: tyle, ile prosimy (do limitu), w okolicy punktu, z prędkością w zakresie promieniowym.
        ParticleEmitter e;
        e.setNumParticles(50);
        e.setEmitRate(0);
        e.setLifeTime(1.0f, 1.0f);
        e.setRadialSpeed(10.0f, 10.0f);
        e.createParticles();
        check(e.burst(30, {100, 5, -20}) == 30 && e.aliveCount() == 30, "burst tworzy 30 cząsteczek");
        check(e.burst(30, {0, 0, 0}) == 20, "burst nie przekracza limitu emitera");
        std::vector<ParticleInstanceData> data;
        e.fillInstanceData(data);
        e.update(0.5f);   // w pół życia: odległość od środka = 10 * 0,5
        std::vector<ParticleInstanceData> moved;
        e.fillInstanceData(moved);
        bool ok = moved.size() == 50;
        for (size_t i = 0; i < 30 && ok; ++i) {
            const float dx = moved[i].posX - 100.0f, dy = moved[i].posY - 5.0f, dz = moved[i].posZ + 20.0f;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            ok = std::abs(d - 5.0f) < 0.05f;
        }
        check(ok, "prędkość promieniowa: cząsteczki na kuli wokół punktu wyrzutu");
        e.update(0.6f);
        check(e.aliveCount() == 0, "cząsteczki znikają po czasie życia (emiter bez emisji ciągłej)");
    }
    {   // Wygaszanie: kolor i rozmiar dochodzą do wartości końcowych.
        ParticleEmitter e;
        e.setNumParticles(4);
        e.setEmitRate(0);
        e.setLifeTime(2.0f, 2.0f);
        e.setColor({1, 0.5f, 0, 1}, {1, 0.5f, 0, 1});
        e.setEndColor({0, 0, 0, 0}, {0, 0, 0, 0});
        e.setSize(1.0f, 1.0f);
        e.setEndSize(5.0f, 5.0f);
        e.createParticles();
        e.burst(1, {0, 0, 0});
        for (int i = 0; i < 19; ++i) e.update(0.1f);   // 1,9 s z 2 s
        std::vector<ParticleInstanceData> d;
        e.fillInstanceData(d);
        check(d.size() == 1 && d[0].a < 0.1f && d[0].r < 0.1f && std::abs(d[0].size - 4.8f) < 0.05f,
              "kolor gaśnie i rozmiar rośnie do wartości końcowych");
    }
    {   // Przyspieszenie: rzut w górę wraca na ziemię (parabola), a nie dryfuje ze stałą prędkością.
        ParticleEmitter e;
        e.setNumParticles(1);
        e.setEmitRate(0);
        e.setLifeTime(5.0f, 5.0f);
        e.setVelocity({0, 10, 0}, {0, 10, 0});
        e.setAcceleration({0, -10, 0});
        e.createParticles();
        e.burst(1, {0, 0, 0});
        for (int i = 0; i < 200; ++i) e.update(0.01f);   // 2 s: y = 10*2 - 5*4 = 0
        std::vector<ParticleInstanceData> d;
        e.fillInstanceData(d);
        check(d.size() == 1 && std::abs(d[0].posY) < 0.2f, "przyspieszenie: po 2 s cząsteczka wraca na wysokość startu");
    }
    {   // Źródło ciągłe w punkcie świata (ognisko).
        ParticleEmitter e;
        e.setNumParticles(100);
        e.setEmitRate(20);
        e.setLifeTime(10.0f, 10.0f);
        e.setPosition({-1, 0, -1}, {1, 0, 1});
        e.setOrigin({500, 30, 500});
        e.createParticles();
        e.update(1.0f);
        std::vector<ParticleInstanceData> d;
        e.fillInstanceData(d);
        bool near = !d.empty();
        for (const auto& p : d) near &= std::abs(p.posX - 500) <= 1.01f && std::abs(p.posZ - 500) <= 1.01f && p.posY == 30.0f;
        check(near && d.size() == 20, "emisja ciągła wokół setOrigin (20 na sekundę)");
    }
    {   // Opis emitera (EmitterSettings): pola po nazwach, pominięte - domyślne.
        ParticleEmitter e;
        e.configure({
            .name = "test",
            .maxParticles = 10,
            .lifeTime = {2.0f, 2.0f},
            .size = {1.0f, 1.0f},
            .endSize = ValueRange{3.0f, 3.0f},
            .color = {{1, 1, 1, 1}, {1, 1, 1, 1}},
            .endColor = ColorRange{{0, 0, 0, 0}, {0, 0, 0, 0}},
            .velocity = {{0, 0, 0}, {0, 0, 0}},
            .acceleration = {0, -10, 0},
        });
        check(e.name() == "test" && e.numParticles() == 10, "configure: nazwa i limit z opisu");
        check(e.burst(20, {0, 0, 0}) == 10, "configure tworzy bufor (bez osobnego createParticles)");
        for (int i = 0; i < 100; ++i) e.update(0.01f);   // 1 s małymi krokami (jak klatki gry)
        std::vector<ParticleInstanceData> d;
        e.fillInstanceData(d);
        // Po połowie życia: rozmiar 1 -> 3 jest w połowie (2), alfa 1 -> 0 też (0,5), spadek ~ g t^2 / 2 = 5.
        check(!d.empty() && std::abs(d[0].size - 2.0f) < 0.02f && std::abs(d[0].a - 0.5f) < 0.02f && d[0].posY < -4.8f,
              "configure: rozmiar, kolor i przyspieszenie zmieniają się zgodnie z opisem");
    }
    {   // Zdarzenie zachodzi raz: płynna zmiana kończy się o czasie dokładnie na celu, a skok nie losuje się co klatkę.
        ParticleEmitter e;
        e.setNumParticles(1);
        e.setEmitRate(0);
        e.setLifeTime(100.0f, 100.0f);
        e.setSize(10.0f, 10.0f);
        e.addEvent({.time = 3.0f, .type = EventType::Size, .target = {{{1.0f, 9.0f}}}});
        e.addEvent({.time = 1.0f, .type = EventType::Size, .duration = {1.0f, 1.0f}});   // dodane później, zachodzi wcześniej
        e.createParticles();
        e.burst(1, {0, 0, 0});
        const auto sizeAfter = [&](int steps) {
            for (int i = 0; i < steps; ++i) e.update(0.01f);
            std::vector<ParticleInstanceData> d;
            e.fillInstanceData(d);
            return d.empty() ? -1.0f : d[0].size;
        };
        check(std::abs(sizeAfter(150) - 5.0f) < 0.2f, "zdarzenie z przejściem: w połowie czasu połowa drogi");
        check(std::abs(sizeAfter(100)) < 0.001f, "zdarzenie z przejściem: po czasie dokładnie wartość docelowa");
        const float jumped = sizeAfter(60);
        check(jumped >= 1.0f && jumped <= 9.0f && sizeAfter(50) == jumped, "zdarzenie bez przejścia losuje wartość raz");
    }
    {   // Plik efektu: zła liczba to false i log, nie wyjątek przerywający grę.
        const auto path = std::filesystem::temp_directory_path() / ("engine3d_particle_tests_" + std::to_string(getpid()) + ".particle");
        const auto load = [&](const char* size) {
            std::ofstream(path) << "ParticleSystem 1.0 test\nparticles \"a\"\n{\nnumparticles = 5\nsize = " << size << "\n}\n";
            ParticleSystem system;
            return system.load(path.string());
        };
        check(load("2.5") && load("RealRandom(1, 3)"), "plik efektu: stała i przedział");
        bool rejected = false;
        try {
            rejected = !load("duzo") && !load("RealRandom(1)") && !load("");
        } catch (const std::exception&) {}
        check(rejected, "plik efektu: zła liczba odrzuca plik bez wyjątku");
        std::filesystem::remove(path);
    }
    std::printf("particle_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
