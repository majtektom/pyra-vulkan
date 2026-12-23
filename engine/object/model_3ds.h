#pragma once

#include <array>
#include <optional>
#include <string>
#include <vector>

#include "core/types.h"

namespace engine3d {

// Materiał z pliku 3DS (Model3ds::materials).
struct Material3ds {
    std::string name;
    std::string textureFile;      // nazwa z pliku (często WIELKIMI literami, format 8.3 z czasów DOS)
    std::string texturePath;      // znaleziony plik tekstury; pusty - nie ma go obok modelu ani we wspólnym katalogu
    std::string opacityMapPath;   // mapa przezroczystości (pusta - brak)
    std::array<float, 4> ambientColor{0.2f, 0.2f, 0.2f, 1.0f};
    std::array<float, 4> diffuseColor{0.8f, 0.8f, 0.8f, 1.0f};
    std::array<float, 4> specularColor{0.0f, 0.0f, 0.0f, 1.0f};
    float transparency = 1.0f;    // 1 - nieprzezroczysty, 0 - niewidoczny
    bool twoSided = false;
};

// Obiekt z pliku 3DS. Światła i kamery też są obiektami - mają pustą siatkę.
struct Object3ds {
    std::string name;
    int materialIndex = -1;       // numer w Model3ds::materials, -1 - bez materiału
    MeshData mesh;
};

// Zawartość pliku 3DS: siatki i materiały. Sekcji animacji nie czytamy (silnik używa 3DS jako modeli statycznych).
struct Model3ds {
    std::vector<Material3ds> materials;
    std::vector<Object3ds> objects;
};

// Wczytuje plik .3ds; std::nullopt (i wpis w logu), gdy pliku nie ma, nie jest to 3DS albo dane są uszkodzone.
[[nodiscard]] std::optional<Model3ds> load3dsModel(const std::string& path);

// Materiał silnika z materiału 3DS (bez tekstur - wczytuje je ten, kto ma renderer).
[[nodiscard]] Material materialFrom3ds(const Material3ds& source);

} // namespace engine3d
