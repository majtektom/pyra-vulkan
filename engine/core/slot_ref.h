#pragma once
/**
 * slot_ref.h - stabilne uchwyty z generacją (Ref<T>) i ponowne używanie slotów (SlotFreeList).
 *
 * Po co to jest:
 * obiekty gry leżą w wektorach, a indeks jest identyfikatorem. Martwy slot nie może rosnąć
 * w nieskończoność (pamięć, skanowanie), a po ponownym użyciu stare odwołanie nie może wskazać
 * nowego obiektu. Ref<T> pamięta indeks i generację slotu; SlotFreeList zwalnia sloty po
 * kwarantannie i zwiększa generację przy ponownym użyciu.
 *
 * Zakres: tylko struktury danych, bez wiedzy o grach, Entity ani rendererze.
 */
#include <cstdint>
#include <deque>
#include <format>
#include <utility>
#include <vector>

namespace engine3d {

// Wektor obiektów typu T, do którego Ref przypisuje indeks. Rejestracja jest potrzebna tylko
// w chwili przypisania - Ref przechowuje wskaźnik do właściwego wektora, więc działa też
// kilka światów naraz (np. podgląd zapisu obok aktywnej gry).
//
// UWAGA - to globalny stan (jeden wskaźnik na typ T, wspólny dla całego programu):
//  * przypisanie Ref = indeks bierze wektor ZAREJESTROWANY w tej chwili. Przy dwóch światach
//    trzeba przed zmianą odwołań aktywować właściwy (Osadnicy: World::activate() na wejściu do
//    kroku symulacji, zapisu i wczytania) - inaczej Ref wskaże wektor drugiego świata;
//  * Ref pamięta adres obiektu std::vector, nie jego danych: realokacja jest bezpieczna, ale
//    przeniesienie/skopiowanie całego świata (move wektora) unieważnia wszystkie odwołania;
//  * nie przypisywać Ref z wątków roboczych, gdy inny wątek może przełączać rejestr.
// Bez rejestru (items == nullptr) Ref jest zawsze nieważny (-1).
template <class T>
struct SlotRegistry {
    static inline const std::vector<T>* items = nullptr;
};

/**
 * @brief Indeks obiektu z generacją; niejawnie konwertuje się na int (-1 = brak/nieaktualny).
 *
 * Ref<T> nie jest właścicielem obiektu i nie śledzi realokacji wektora. Przypisanie indeksu
 * zapamiętuje bieżący wektor i generację slotu; odczyt sprawdza, czy slot nie został zajęty
 * przez nowy obiekt. Do zapisu/wczytania służy setLoadedIndex (po wczytaniu generacje startują od 0).
 */
template <class T>
class Ref {
public:
    Ref() = default;
    explicit Ref(int index) { *this = index; }

    Ref& operator=(int index) {
        pool_ = SlotRegistry<T>::items;
        index_ = index < 0 ? -1 : index;
        gen_ = (pool_ && index_ >= 0 && index_ < static_cast<int>(pool_->size()))
                   ? (*pool_)[static_cast<size_t>(index_)].gen : 0u;
        return *this;
    }

    // Odtworzenie odwołania z zapisu gry: indeks z pliku, generacja 0 (wczytane obiekty też mają generację 0).
    void setLoadedIndex(int index) {
        pool_ = SlotRegistry<T>::items;
        index_ = index < 0 ? -1 : index;
        gen_ = 0;
    }

    operator int() const { return valid() ? index_ : -1; }
    // Ważne, gdy indeks mieści się w wektorze, a generacja slotu jest ta sama co przy tworzeniu odwołania (slot nie
    // został w międzyczasie użyty ponownie przez inny obiekt).
    [[nodiscard]] int get() const { return *this; }
    [[nodiscard]] bool valid() const {
        if (index_ < 0 || !pool_ || index_ >= static_cast<int>(pool_->size())) return false;
        return (*pool_)[static_cast<size_t>(index_)].gen == gen_;
    }
    // Odwołanie "do niczego".
    void reset() {
        index_ = -1;
        gen_ = 0;
    }

private:
    const std::vector<T>* pool_ = nullptr;   // wektor, do którego należy obiekt
    int index_ = -1;
    uint32_t gen_ = 0;
};

/**
 * @brief Lista wolnych slotów z kwarantanną.
 *
 * release() odkłada indeks z czasem śmierci. allocate() użyje najstarszego wolnego slotu dopiero
 * po kwarantannie (w tym czasie świat może jeszcze widzieć martwy obiekt pod starym indeksem),
 * wyzeruje obiekt i zwiększy jego generację. Gdy wolnych slotów nie ma, dopisuje nowy na końcu.
 */
class SlotFreeList {
public:
    explicit SlotFreeList(float quarantineSeconds) : quarantine_(quarantineSeconds) {}

    void release(int index, float time) { free_.emplace_back(index, time); }
    void clear() { free_.clear(); }
    [[nodiscard]] size_t size() const { return free_.size(); }

    // Nowy obiekt: najpierw slot zwolniony co najmniej `quarantine_` sekund temu (kwarantanna - stare odwołania zdążą
    // zauważyć śmierć obiektu), z generacją +1, więc stare Ref<T> do tego slotu przestają być ważne. Brak takiego slotu -
    // nowy element na końcu wektora.
    template <class T>
    int allocate(std::vector<T>& items, float now) {
        while (!free_.empty() && now - free_.front().second >= quarantine_) {
            const int i = free_.front().first;
            free_.pop_front();
            if (i < 0 || i >= static_cast<int>(items.size()) || items[static_cast<size_t>(i)].alive) continue;
            const uint32_t gen = items[static_cast<size_t>(i)].gen + 1;
            items[static_cast<size_t>(i)] = T{};
            items[static_cast<size_t>(i)].gen = gen;
            return i;
        }
        items.emplace_back();
        return static_cast<int>(items.size()) - 1;
    }

private:
    std::deque<std::pair<int, float>> free_;
    float quarantine_;
};

} // namespace engine3d

// Logi (std::format / LOG_INFO): Ref wypisuje się jak indeks (-1 = brak).
template <class T>
struct std::formatter<engine3d::Ref<T>> : std::formatter<int> {
    auto format(const engine3d::Ref<T>& r, std::format_context& ctx) const {
        return std::formatter<int>::format(static_cast<int>(r), ctx);
    }
};
