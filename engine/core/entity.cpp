#include "core/entity.h"

namespace engine3d {

Entity::Entity(EntityId id, const std::string& entityName) : id_(id), name_(entityName) {
    transform_ = addComponent<TransformComponent>();
}

// Aktualizacja aktywnych komponentów (scena woła to tylko dla encji z komponentem nadpisującym update).
// Numer zamiast iteratora: update może dodać komponent do tej samej encji, a wtedy wektor przenosi się w pamięci.
// Komponenty dodane w trakcie dostaną pierwszy update w następnej klatce.
void Entity::update(TimeDelta deltaTime) {
    const size_t count = components_.size();
    for (size_t i = 0; i < count; ++i) {
        Component* component = components_[i].get();
        if (component->isActive()) component->update(deltaTime);
    }
}

// Rysowanie komponentów z własnym render() (stara ścieżka - zwykłe modele idą przez paczki ekstrakcji).
void Entity::render() {
    const size_t count = components_.size();   // jak w update: lista może urosnąć w trakcie
    for (size_t i = 0; i < count; ++i) {
        Component* component = components_[i].get();
        if (component->isActive()) component->render();
    }
}

} // namespace engine3d
