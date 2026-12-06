#pragma once
/**
 * impostor_bake.h - dane do wypiekania impostorów na GPU (Renderer::bakeImpostor). Opis całości: object/impostor.h.
 *
 * Renderer rysuje podane siatki rzutem prostokątnym z kilku kierunków, każdy kierunek do osobnej klatki atlasu,
 * i oddaje piksele dwóch obrazów RGBA8: koloru (alfa = pokrycie) i normalnych w układzie klatki.
 */
#include <array>
#include <cstdint>
#include <vector>

#include "core/asset_registry.h"
#include "core/math.h"
#include "core/types.h"

namespace engine3d {

// Część modelu do narysowania: siatka w pamięci CPU, tekstura i kolor jej materiału.
struct ImpostorBakeMesh {
    const MeshData* mesh = nullptr;
    TextureHandle texture{};                       // pusta - biała
    std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
    float alphaCutoff = 0.5f;
};

// Kierunek patrzenia jednej klatki: prostokąt o środku origin i osiach right/up (połowy boków halfRight/halfUp),
// patrzący stoi po stronie toViewer. halfDepth - połowa zakresu głębokości wokół origin (model musi się w nim zmieścić).
struct ImpostorBakeView {
    Vec3 origin{};
    Vec3 right{1.0f, 0.0f, 0.0f};
    Vec3 up{0.0f, 1.0f, 0.0f};
    Vec3 toViewer{0.0f, 0.0f, 1.0f};
    float halfRight = 1.0f;
    float halfUp = 1.0f;
    float halfDepth = 1.0f;
};

struct ImpostorBakeRequest {
    std::vector<ImpostorBakeMesh> meshes;
    std::vector<ImpostorBakeView> views;   // klatka i: kolumna i % columns, wiersz i / columns
    uint32_t frameSize = 256;              // bok klatki w pikselach
    uint32_t columns = 4;
    uint32_t rows = 2;
};

// Piksele atlasu, wiersz po wierszu od góry: width = columns * frameSize, height = rows * frameSize.
struct ImpostorBakeResult {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> albedo;   // RGBA8, alfa 255 tam, gdzie jest model, 0 - tło
    std::vector<uint8_t> normal;   // RGBA8, xyz * 0,5 + 0,5 w układzie klatki (prawo, góra, do patrzącego)
};

} // namespace engine3d
