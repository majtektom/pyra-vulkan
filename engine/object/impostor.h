#pragma once
/**
 * impostor.h - impostory: daleki model zastąpiony kilkoma płaskimi prostokątami z jego "zdjęciem".
 *
 * Drzewo 500 m dalej zajmuje na ekranie ~100 pikseli, a nawet najprostszy poziom LOD to wciąż setki kartek liści
 * (każda rysowana do G-Bufferu i do map cieni). Impostor to 13 prostokątów: 6 pionowych co 60°, 6 pochylonych
 * (widok z ukosa, 45° nad poziomem - kamera gry strategicznej) i jeden poziomy (widok z góry).
 * Na każdym prostokącie jest obraz modelu widzianego z tego kierunku, wypieczony raz przy wczytywaniu gry:
 *  - atlas koloru (alfa = gdzie jest model; piksele poniżej progu G-Buffer odrzuca jak przy liściach),
 *  - atlas normalnych (kierunek powierzchni w każdym pikselu) - deferred oświetla impostor jak prawdziwe drzewo,
 *    więc słońce, pora dnia i cienie zgadzają się z modelem stojącym obok.
 *
 * Każdy obraz zawiera CAŁE drzewo, więc widać zawsze tylko jeden prostokąt - zwrócony do patrzącego (kamery, światła
 * w mapie cieni, promienia RT). Wybiera go shader (shared/object/impostor_cards.slang), a między sąsiednimi
 * kierunkami przechodzi ditheringiem. Wszystkie naraz dałyby kilka drzew w jednym: koronę 2-3 razy gęstszą i kilka pni.
 *
 * Wypiekanie robi GPU (Renderer::bakeImpostor - rzut prostokątny z każdego kierunku do klatki atlasu), a CPU liczy
 * własne mipmapy: piksel mniejszego poziomu to jeden WYLOSOWANY z czterech pikseli poprzedniego. Zwykłe uśrednianie
 * skleja liście w jednolite plamy i uśrednia ich normalne - znikają prześwity, połysk i cienie między liśćmi. Losowanie
 * zachowuje jedno i drugie: z daleka i tak widać co któryś liść. Shader czyta taki atlas bez filtrowania
 * (shared/object/impostor_texel.slang).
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
    uint32_t frameSize = 128;     // bok klatki atlasu w pikselach (atlas 4 x 4 klatki) - tyle, ile drzewo ma na ekranie
    float topHeight = 0.6f;       // wysokość prostokąta z widokiem z góry jako ułamek wysokości modelu (środek korony)
    float alphaCutoff = 0.5f;     // próg alfy materiału impostora
};

// Wypieka impostor modelu i dopisuje go jako ostatni poziom LOD wszystkich części (poziomy od `distance` dalej
// są zastępowane). Wołać po addStaticModelLods, przed spawnStaticModel. false - model bez siatek CPU albo błąd.
bool addStaticModelImpostor(Engine& engine, StaticModel& model, const ImpostorSettings& settings);

// Gotowy zestaw poziomów drzewa: bliżej rzadsze liście, dalej impostor. Odległości wynikają z worldHeight -
// wysokości drzewa w świecie gry: o tym, ile szczegółów widać, decyduje rozmiar na ekranie, a ten zależy od ilorazu
// wysokości i odległości. Wołać raz na model, przed spawnStaticModel.
void addTreeLods(Engine& engine, StaticModel& model, float worldHeight);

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

// Łańcuch mipmap atlasu RGBA8 (wiersze od góry) o klatkach frameSize x frameSize, aż do klatki 1 piksela - poziomy nie
// mieszają sąsiednich klatek. Każdy piksel to jeden z czterech pikseli poprzedniego poziomu (los zależy od miejsca,
// więc dwa atlasy tego samego rozmiaru wybierają te same piksele).
[[nodiscard]] std::vector<std::vector<uint8_t>> impostorMips(const std::vector<uint8_t>& level0, uint32_t width,
                                                             uint32_t height, uint32_t frameSize);

} // namespace engine3d
