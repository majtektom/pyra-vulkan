#pragma once
/**
 * impostor.h - impostory: daleki model zastąpiony kilkoma płaskimi prostokątami z jego "zdjęciem".
 *
 * Drzewo 500 m dalej zajmuje na ekranie ~100 pikseli, a nawet najprostszy poziom LOD to wciąż setki kartek liści
 * (każda rysowana do G-Bufferu i do map cieni). Impostor to 7 prostokątów: 3 pionowe płaszczyzny skrzyżowane co
 * 60° (każda ma dwie strony - 6 widoków dookoła) i jedna pozioma (widok z góry, dla kamery patrzącej z wysoka).
 * Na każdym prostokącie jest obraz modelu widzianego z tego kierunku, wypieczony raz przy wczytywaniu gry:
 *  - atlas koloru (alfa = gdzie jest model; piksele poniżej progu G-Buffer odrzuca jak przy liściach),
 *  - atlas normalnych (kierunek powierzchni w każdym pikselu) - deferred oświetla impostor jak prawdziwe drzewo,
 *    więc słońce, pora dnia i cienie zgadzają się z modelem stojącym obok.
 *
 * Wypiekanie robi GPU (Renderer::bakeImpostor - rzut prostokątny z każdego kierunku do klatki atlasu), a CPU
 * przygotowuje tekstury: uśrednienie podwójnej rozdzielczości (gładkie brzegi), "rozlanie" kolorów poza obrys
 * (filtrowanie tekstury nie wciąga czarnego tła) i własne mipmapy z zachowaniem pokrycia - zwykłe uśrednianie
 * alfy sprawia, że z daleka korona "chudnie" i prześwituje (coraz mniej pikseli przechodzi próg).
 *
 * Impostor staje się ostatnim poziomem LOD modelu (MeshComponent::lods): część 0 dostaje siatkę impostora
 * z jego materiałem, pozostałe części - "nie rysuj". Przejście z poprzedniego poziomu jest płynne (dithering).
 */
#include <cstdint>
#include <string>
#include <vector>

#include "core/math.h"
#include "core/types.h"

namespace engine3d {

class Engine;
struct StaticModel;

struct ImpostorSettings {
    float distance = 400.0f;      // od tej odległości od kamery (jednostki świata) impostor zamiast modelu
    uint32_t frameSize = 256;     // bok klatki atlasu w pikselach (atlas 4 x 2 klatki)
    uint32_t supersample = 2;     // wypiekanie w tylu razy większej rozdzielczości, potem uśrednienie
    bool topView = true;          // poziomy prostokąt z widokiem z góry
    float topHeight = 0.6f;       // jego wysokość jako ułamek wysokości modelu (środek korony)
    float alphaCutoff = 0.5f;     // próg alfy materiału impostora
};

// Wypieka impostor modelu i dopisuje go jako ostatni poziom LOD wszystkich części (poziomy od `distance` dalej
// są zastępowane). Wołać po addStaticModelLods, przed spawnStaticModel. false - model bez siatek CPU albo błąd.
bool addStaticModelImpostor(Engine& engine, StaticModel& model, const ImpostorSettings& settings);

// ---- Części niezależne od GPU (testy: tests/impostor_tests.cpp) ----

// Prostokąt impostora: środek, osie (połowy boków) i kierunek do patrzącego; klatka atlasu `frame`.
struct ImpostorCard {
    Vec3 center{};
    Vec3 right{};       // oś "w prawo" razy połowa szerokości
    Vec3 up{};          // oś "w górę" razy połowa wysokości
    Vec3 toViewer{};
    uint32_t frame = 0;
};

// Prostokąty impostora modelu o granicach (boundsMin, boundsMax) i promieniu poziomym `radius` wokół osi
// środka granic (wierzchołki modelu mieszczą się w walcu o tym promieniu).
[[nodiscard]] std::vector<ImpostorCard> impostorCards(const Vec3& boundsMin, const Vec3& boundsMax, float radius,
                                                      const ImpostorSettings& settings);
// Siatka prostokątów (UV w klatkach atlasu columns x rows).
[[nodiscard]] MeshData buildImpostorMesh(const std::vector<ImpostorCard>& cards, uint32_t columns, uint32_t rows);

// Łańcuch mipmap atlasu RGBA8 (wiersze od góry) o klatkach frameSize x frameSize: levels poziomów (najmniejszy
// ma klatkę 1 piksel - poziomy nie mieszają sąsiednich klatek). colorWithAlpha = true: kolor ważony alfą, a alfa
// każdego poziomu przeskalowana tak, żeby w każdej klatce próg `cutoff` przechodziło tyle samo pikseli (ułamek),
// co na poziomie 0. false: atlas normalnych (xyz uśrednione i znormalizowane, wagi z alfy `weights`).
[[nodiscard]] std::vector<std::vector<uint8_t>> impostorMips(const std::vector<uint8_t>& level0, uint32_t width,
                                                             uint32_t height, uint32_t frameSize, bool colorWithAlpha,
                                                             float cutoff, const std::vector<uint8_t>* weights = nullptr);
// Ułamek pikseli klatki (kolumna, wiersz) z alfą >= cutoff.
[[nodiscard]] float impostorCoverage(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t frameSize,
                                     uint32_t column, uint32_t row, float cutoff);

} // namespace engine3d
