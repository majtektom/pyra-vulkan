#pragma once

/**
 * radix_sort.h - sortowanie pozycyjne (radix sort, LSD) par (klucz 64-bitowy, numer elementu).
 *
 * Po co: renderer co klatkę układa tysiące paczek (G-Buffer, mapy cieni) według liczby-klucza. std::sort
 * porównuje elementy ok. n * log2(n) razy (9 tys. paczek - ok. 120 tys. porównań, każde z rozgałęzieniem,
 * którego procesor nie przewidzi). Radix sort nie porównuje wcale: w każdym przejściu liczy, ile kluczy ma
 * dany bajt (0..255), i przepisuje je do tablicy pomocniczej na wyliczone miejsca. 8 przejść po 8 bitów =
 * 8 * n przepisań, bez rozgałęzień zależnych od danych.
 *
 * LSD (od najmłodszego bajtu): każde przejście jest STABILNE (równe bajty zachowują kolejność z poprzedniego),
 * więc po ostatnim (najstarszym) bajcie tablica jest posortowana po całym kluczu. Przejście, w którym wszystkie
 * klucze mają ten sam bajt (np. górne bity małych liczb), nic by nie zmieniło - pomijamy je.
 */
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace engine3d {

// Klucz do sortowania i numer elementu, którego dotyczy (sortujemy małe pary, nie duże struktury).
struct SortKey64 {
    uint64_t key = 0;
    uint32_t index = 0;
};

// Sortuje `items` rosnąco po `key` (stabilnie). `scratch` - pamięć pomocnicza (jej zawartość jest nieistotna;
// trzymana przez wołającego między klatkami, żeby nie alokować co klatkę).
inline void radixSort(std::vector<SortKey64>& items, std::vector<SortKey64>& scratch) {
    const size_t n = items.size();
    if (n < 2) return;
    scratch.resize(n);
    // Histogramy wszystkich 8 bajtów w jednym przejściu po danych (zamiast 8 osobnych odczytów tablicy).
    std::array<std::array<uint32_t, 256>, 8> counts{};
    for (const SortKey64& item : items) {
        for (int b = 0; b < 8; ++b) ++counts[b][(item.key >> (b * 8)) & 0xFF];
    }
    SortKey64* src = items.data();
    SortKey64* dst = scratch.data();
    for (int b = 0; b < 8; ++b) {
        auto& count = counts[b];
        // Wszystkie klucze mają ten sam bajt b - przejście niczego nie przestawi.
        if (count[(src[0].key >> (b * 8)) & 0xFF] == n) continue;
        // Suma prefiksowa: od którego miejsca zaczynają się klucze z danym bajtem.
        uint32_t offset = 0;
        for (uint32_t& c : count) {
            const uint32_t c0 = c;
            c = offset;
            offset += c0;
        }
        for (size_t i = 0; i < n; ++i) dst[count[(src[i].key >> (b * 8)) & 0xFF]++] = src[i];
        std::swap(src, dst);
    }
    // Nieparzysta liczba wykonanych przejść - wynik leży w tablicy pomocniczej.
    if (src != items.data()) items.swap(scratch);
}

} // namespace engine3d
