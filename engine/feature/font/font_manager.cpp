#include <stdexcept>
#include "feature/font/font_manager.h"

namespace engine3d {

// Rejestr czcionek z listy (nazwa -> plik + wysokość w pikselach).
FontManager::FontManager(const std::vector<FontAsset>& fonts) {
    for (const auto& font : fonts) {
        add(font);
    }
}

void FontManager::add(const std::string& name, const std::string& path, uint32_t pixelHeight) {
    fonts_[name] = {name, path, pixelHeight};
}

void FontManager::add(const FontAsset& font) {
    fonts_[font.name] = font;
}

// Czcionka po nazwie; nullptr - nie ma.
const FontAsset* FontManager::get(const std::string& name) const {
    auto it = fonts_.find(name);
    return it != fonts_.end() ? &it->second : nullptr;
}

// Czcionka po nazwie albo wyjątek (gdy gra nie może działać bez niej).
const FontAsset& FontManager::require(const std::string& name) const {
    auto it = fonts_.find(name);
    if (it == fonts_.end()) {
        throw std::runtime_error("nie znaleziono czcionki: " + name);
    }
    return it->second;
}

} // namespace engine3d
