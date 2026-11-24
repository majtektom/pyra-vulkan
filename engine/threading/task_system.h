#pragma once
/**
 * task_system.h - mały, niezależny od reszty silnika interfejs równoległości.
 *
 * Moduły, które chcą liczyć coś równolegle (np. silnik fizyki), zależą TYLKO od tego nagłówka.
 * Konkretną pulę wątków dostarcza właściciel aplikacji (u nas engine3d::JobSystem), więc:
 *   - jest jedna pula na proces/engine, a nie osobna w każdej bibliotece,
 *   - fizyka działa też bez silnika (TaskSystem = nullptr -> liczenie jednowątkowe),
 *   - można podmienić implementację (np. na bibliotekę zewnętrzną) bez zmian w fizyce.
 *
 * `run` może być zawołane z wątku głównego; wywołujący też wykonuje kawałki pracy.
 * Wywołania z różnych wątków jednocześnie wymagają implementacji thread-safe.
 */
#include <cstddef>
#include <functional>

namespace engine3d {

class TaskSystem {
public:
    virtual ~TaskSystem() = default;
    // Dzieli [0, count) na kawałki i wykonuje je równolegle; wraca po zakończeniu wszystkich.
    virtual void run(int count, int chunkSize, const std::function<void(int, int)>& fn) = 0;
    [[nodiscard]] virtual std::size_t threadCount() const = 0;
};

} // namespace engine3d
