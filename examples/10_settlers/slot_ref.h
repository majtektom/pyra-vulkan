#pragma once
/**
 * slot_ref.h - zgodność wstecz dla Osadników.
 *
 * Generyczne Ref<T> / SlotFreeList są teraz w silniku: core/slot_ref.h.
 * Ten nagłówek tylko wystawia je w przestrzeni settlers, żeby kod gry nie musiał
 * zmieniać nazw. Nowe gry powinny używać bezpośrednio engine3d::Ref / SlotFreeList.
 */
#include "core/slot_ref.h"

namespace settlers {
using engine3d::Ref;
using engine3d::SlotFreeList;
using engine3d::SlotRegistry;
} // namespace settlers
