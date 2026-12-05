#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine3d {

// Zdekodowany obraz 8 bitów na kanał w kolejności RGBA (gotowy do tekstury lub obliczeń na pikselach).
struct ImageRgba {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;

    bool empty() const { return width == 0 || height == 0 || pixels.empty(); }
};

// Wczytuje obraz z pliku (PNG/JPG/BMP/TGA...) przez SDL3_image i konwertuje do RGBA8.
[[nodiscard]] ImageRgba loadImageRgba(const std::string& path, const char* context = "obraz");

// Dekoduje obraz z pamięci (np. osadzony w glTF) przez SDL3_image i konwertuje do RGBA8.
[[nodiscard]] ImageRgba decodeImageRgba(const unsigned char* bytes, size_t size, const char* context = "obraz");

// Zapisuje obraz RGBA8 do pliku PNG (SDL3_image). false - błąd (opis w logu).
bool saveImageRgbaPng(const std::string& path, const ImageRgba& image);

}  // namespace engine3d
