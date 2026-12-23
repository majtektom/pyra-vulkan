#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace engine3d {

/**
 * @brief Odczyt danych binarnych (pliki modeli) z kontrolą granic.
 *
 * Pliki modeli podają same, ile mają wierzchołków i gdzie leżą dane. Uszkodzony albo ucięty plik podaje bzdury, więc
 * czytanie "na wiarę" (fread do bufora o stałym rozmiarze) wychodzi poza pamięć. Tu każdy odczyt sprawdza, czy dane
 * istnieją - brak danych to wyjątek z opisem, a nie zepsuta pamięć.
 *
 * Czytnik nie jest właścicielem bajtów: bufor musi żyć co najmniej tak długo jak on.
 */
class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> data) : data_(data) {}

    [[nodiscard]] std::size_t size() const { return data_.size(); }
    [[nodiscard]] std::size_t remaining() const { return data_.size() - position_; }

    // Następna wartość typu T (liczba albo prosta struktura) i przesunięcie za nią. memcpy zamiast rzutowania wskaźnika:
    // dane w pliku nie muszą leżeć pod adresem podzielnym przez rozmiar T.
    template <class T> T read() {
        static_assert(std::is_trivially_copyable_v<T>, "z bajtów można odtworzyć tylko prosty typ");
        static_assert(std::endian::native == std::endian::little, "pliki 3DS i MD2 zapisują liczby od najmłodszego bajtu");
        require(sizeof(T));
        T value;
        std::memcpy(&value, data_.data() + position_, sizeof(T));
        position_ += sizeof(T);
        return value;
    }

    // Tablica `count` wartości. Rozmiar sprawdzamy PRZED rezerwacją pamięci - bzdurna liczba z pliku nie zajmie gigabajtów.
    template <class T> std::vector<T> readArray(std::size_t count) {
        static_assert(std::is_trivially_copyable_v<T>, "z bajtów można odtworzyć tylko prosty typ");
        if (count > remaining() / sizeof(T)) throw std::runtime_error("plik jest ucięty (brak danych tablicy)");
        std::vector<T> values(count);
        if (count > 0) std::memcpy(values.data(), data_.data() + position_, count * sizeof(T));
        position_ += count * sizeof(T);
        return values;
    }

    // Napis zakończony bajtem 0 (bez zera na końcu - do końca danych).
    std::string readCString() {
        const auto begin = data_.begin() + static_cast<std::ptrdiff_t>(position_);
        const auto end = std::find(begin, data_.end(), std::uint8_t{0});
        std::string text(begin, end);
        position_ += text.size() + (end != data_.end() ? 1 : 0);
        return text;
    }

    // Osobny czytnik następnych `count` bajtów (np. wnętrze jednego chunka); ten przeskakuje za nie.
    ByteReader take(std::size_t count) {
        require(count);
        ByteReader part(data_.subspan(position_, count));
        position_ += count;
        return part;
    }

    // Skok na podaną pozycję od początku danych (formaty z przesunięciami sekcji w nagłówku).
    void seek(std::size_t position) {
        if (position > data_.size()) throw std::runtime_error("plik jest ucięty (pozycja za końcem danych)");
        position_ = position;
    }

private:
    // Wyjątek, gdy zostało mniej niż `count` bajtów.
    void require(std::size_t count) const {
        if (count > remaining()) throw std::runtime_error("plik jest ucięty (odczyt za końcem danych)");
    }

    std::span<const std::uint8_t> data_;
    std::size_t position_ = 0;
};

// Cały plik do pamięci; wyjątek, gdy nie da się go otworzyć.
[[nodiscard]] inline std::vector<std::uint8_t> readFileBytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("nie można otworzyć pliku: " + path);
    file.seekg(0, std::ios::end);
    const std::streamoff length = file.tellg();
    if (length < 0) throw std::runtime_error("nie można odczytać rozmiaru pliku: " + path);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    file.seekg(0, std::ios::beg);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) throw std::runtime_error("nie udało się odczytać pliku: " + path);
    return bytes;
}

} // namespace engine3d
