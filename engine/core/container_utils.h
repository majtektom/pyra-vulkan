#pragma once

namespace engine3d {

// Usuwa wszystkie wskaźniki z kontenera i czyści go (kontenery surowych wskaźników w starszych loaderach).
template <typename Container>
void deleteAllPointers(Container& container) {
    for (auto* pointer : container) delete pointer;
    container.clear();
}

}  // namespace engine3d
