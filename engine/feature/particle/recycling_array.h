#pragma once

#include <cstddef>
#include <vector>

namespace engine3d::particles {

/**
 * @brief Tablica o stałym rozmiarze, w której zwolnione miejsca są używane ponownie.
 *
 * Cząsteczki rodzą się i giną tysiącami na sekundę. Pamięć rezerwujemy raz, a "usunięcie" tylko oznacza miejsce jako
 * wolne - bez alokacji w trakcie gry i bez przesuwania pozostałych elementów (indeksy żywych się nie zmieniają).
 */
template <class T>
class RecyclingArray {
public:
    explicit RecyclingArray(std::size_t capacity = 0) : elements_(capacity), alive_(capacity, 0) {}

    [[nodiscard]] std::size_t capacity() const { return elements_.size(); }
    [[nodiscard]] std::size_t aliveCount() const { return aliveCount_; }
    [[nodiscard]] bool isAlive(std::size_t index) const { return alive_[index] != 0; }
    [[nodiscard]] T& operator[](std::size_t index) { return elements_[index]; }
    [[nodiscard]] const T& operator[](std::size_t index) const { return elements_[index]; }

    // Zajmuje wolne miejsce i ustawia w nim wartość domyślną; nullptr - tablica pełna. Szukanie zaczyna się od miejsca
    // zajętego ostatnio: wolne leżą zwykle tuż za nim, więc rzadko trzeba przejrzeć całą tablicę.
    T* create() {
        if (aliveCount_ == elements_.size()) return nullptr;
        while (alive_[cursor_]) cursor_ = (cursor_ + 1) % elements_.size();
        alive_[cursor_] = 1;
        ++aliveCount_;
        elements_[cursor_] = T{};
        return &elements_[cursor_];
    }

    // Zwalnia miejsce (już wolne - bez zmian).
    void remove(std::size_t index) {
        if (!alive_[index]) return;
        alive_[index] = 0;
        --aliveCount_;
    }

private:
    std::vector<T> elements_;
    std::vector<unsigned char> alive_;   // nie vector<bool>: bity w jednym bajcie byłyby wspólne dla kilku wątków
    std::size_t aliveCount_ = 0;
    std::size_t cursor_ = 0;
};

} // namespace engine3d::particles
