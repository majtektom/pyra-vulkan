#include "platform/image_loader.h"

#include <SDL3_image/SDL_image.h>
#include <cstring>
#include <stdexcept>

namespace engine3d {

namespace {

// Obraz SDL w dowolnym formacie -> nasze piksele RGBA 8 bitów. Kopiujemy wiersz po wierszu, bo wiersz SDL może mieć
// dopełnienie (pitch > szerokość * 4), a nasz bufor jest ciasny.
ImageRgba convertSurface(SDL_Surface* loaded, const char* context) {
    if (!loaded) {
        throw std::runtime_error(std::string("nie można wczytać ") + context + ": " + SDL_GetError());
    }
    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(loaded);
    if (!rgba) {
        throw std::runtime_error(std::string("nie można przekonwertować ") + context + " do RGBA: " + SDL_GetError());
    }

    ImageRgba image;
    image.width = static_cast<uint32_t>(rgba->w);
    image.height = static_cast<uint32_t>(rgba->h);
    image.pixels.resize(static_cast<size_t>(image.width) * image.height * 4);
    for (uint32_t y = 0; y < image.height; ++y) {
        std::memcpy(image.pixels.data() + static_cast<size_t>(y) * image.width * 4,
                    static_cast<const uint8_t*>(rgba->pixels) + static_cast<size_t>(y) * rgba->pitch,
                    static_cast<size_t>(image.width) * 4);
    }
    SDL_DestroySurface(rgba);
    return image;
}

}  // namespace

ImageRgba loadImageRgba(const std::string& path, const char* context) {
    SDL_Surface* loaded = IMG_Load(path.c_str());
    return convertSurface(loaded, context);
}

ImageRgba decodeImageRgba(const unsigned char* bytes, size_t size, const char* context) {
    SDL_IOStream* io = SDL_IOFromConstMem(bytes, size);
    SDL_Surface* loaded = io ? IMG_Load_IO(io, true) : nullptr;   // true = IMG_Load_IO zamyka strumień
    return convertSurface(loaded, context);
}

bool saveImageRgbaPng(const std::string& path, const ImageRgba& image) {
    if (image.empty()) return false;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(static_cast<int>(image.width), static_cast<int>(image.height),
                                                 SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(image.pixels.data()),
                                                 static_cast<int>(image.width * 4));
    if (!surface) return false;
    const bool ok = IMG_SavePNG(surface, path.c_str());
    SDL_DestroySurface(surface);
    return ok;
}

}  // namespace engine3d
