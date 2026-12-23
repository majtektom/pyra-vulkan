#include "core/entity.h"

namespace engine3d {

Entity::Entity(EntityId id, const std::string& entityName) : id_(id), name_(entityName) {
    transform_ = addComponent<TransformComponent>();
}

// Aktualizacja aktywnych komponentów (scena woła to tylko dla encji z komponentem nadpisującym update).
void Entity::update(TimeDelta deltaTime) {
    for (auto& component : components_) {
        if (component->isActive()) {
            component->update(deltaTime);
        }
    }
}

// Rysowanie komponentów z własnym render() (stara ścieżka - zwykłe modele idą przez paczki ekstrakcji).
void Entity::render() {
    for (auto& component : components_) {
        if (component->isActive()) {
            component->render();
        }
    }
}

} // namespace engine3d
