#pragma once

/**
 * half_float.h - zamiana float (32 bity) na half (16 bitów, format IEEE 754 binary16) i pakowanie dwóch half
 * w jedno słowo 32-bitowe. Shader odczytuje je funkcją f16tof32 (HLSL). Half ma ok. 3 cyfry znaczące
 * i zakres do 65504 - wystarczy na kolory, współczynniki i skale materiału, a zajmuje połowę miejsca
 * (pakiet parametrów materiału - packMaterialParams; dawniej w 256 B push constants, dziś w rekordzie
 * bufora materiałów).
 */
#include <bit>
#include <cstdint>

namespace engine3d {

// float -> half z zaokrągleniem do najbliższej; za duże -> nieskończoność, bardzo małe -> liczby podnormalne / 0.
constexpr uint16_t floatToHalf(float value) {
    const uint32_t x = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (x >> 16) & 0x8000u;
    const int32_t exponent = static_cast<int32_t>((x >> 23) & 0xFFu) - 127 + 15;   // wykładnik w układzie half
    uint32_t mantissa = x & 0x7FFFFFu;
    if (exponent >= 31) return static_cast<uint16_t>(sign | 0x7C00u);
    if (exponent <= 0) {
        // Liczba podnormalna half: jawna jedynka mantysy i przesunięcie zależne od wykładnika.
        if (exponent < -10) return static_cast<uint16_t>(sign);
        mantissa |= 0x800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - exponent);
        uint32_t h = mantissa >> shift;
        if ((mantissa >> (shift - 1)) & 1u) ++h;
        return static_cast<uint16_t>(sign | h);
    }
    uint32_t h = sign | (static_cast<uint32_t>(exponent) << 10) | (mantissa >> 13);
    if (mantissa & 0x1000u) ++h;   // zaokrąglenie; przeniesienie do wykładnika jest poprawne
    return static_cast<uint16_t>(h);
}

// Dwie liczby w jednym słowie: a w młodszych 16 bitach, b w starszych (shader: f16tof32(v), f16tof32(v >> 16)).
constexpr uint32_t packHalf2(float a, float b) {
    return static_cast<uint32_t>(floatToHalf(a)) | (static_cast<uint32_t>(floatToHalf(b)) << 16);
}

} // namespace engine3d
