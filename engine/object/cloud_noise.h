#pragma once
/**
 * cloud_noise.h - szum chmur policzony raz na CPU, żeby shader nieba tylko go czytał (skydome.slang).
 *
 * Jeden piksel chmury potrzebuje kilkudziesięciu odczytów szumu. Liczenie losowych wartości i odległości do komórek
 * od nowa w każdym pikselu było najdroższą częścią nieba; tutaj trafiają do dwóch małych, kafelkowalnych tekstur:
 *   siatka   - losowa wartość w każdym węźle; interpolację (gładką) dalej liczy shader, więc wzór się nie zmienia,
 *   komórki  - gotowy gładki szum komórkowy (kłęby); sam jest gładki, więc wystarcza zwykłe filtrowanie tekstury.
 *
 * Bez Vulkana - test: tests/cloud_noise_tests.cpp.
 */
#include <cstdint>
#include <vector>

namespace engine3d {

// Rozmiary = stałe kCloudLattice / kCloudCells w skydome.slang.
inline constexpr uint32_t kCloudLatticeSize = 256;     // węzłów siatki na bok (szum powtarza się co tyle komórek)
inline constexpr uint32_t kCloudCellCount = 32;        // komórek na bok tekstury kłębów
inline constexpr uint32_t kCloudTexelsPerCell = 16;    // tekseli na komórkę
inline constexpr uint32_t kCloudCellSize = kCloudCellCount * kCloudTexelsPerCell;

// Losowe wartości 0..255 w węzłach (ten sam wzór co hash21 w noise.slang).
std::vector<uint8_t> buildCloudLattice();

// Gładki szum komórkowy (smoothWorley2 z ostrością 6) jako liczby half - brzegi kafla pasują do siebie.
std::vector<uint16_t> buildCloudCells();

}  // namespace engine3d
