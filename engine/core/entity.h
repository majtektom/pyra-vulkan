#pragma once

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

#include "core/component.h"
#include "core/types.h"
#include "core/transform_component.h"
#include "core/hierarchy_component.h"

namespace engine3d {

// Typy komponentów, o które systemy silnika pytają co klatkę u KAŻDEJ encji (ekstrakcja paczek, światła, teren).
// Encja zapamiętuje je w szybkich slotach przy addComponent - getComponent<T> dla nich to jeden odczyt zamiast
// przeglądania listy komponentów z dynamic_cast (przy 30 000 encji lasu w 08_game: ok. 10 ms CPU na klatkę, bo
// prawie każde zapytanie kończyło się "nie ma" po sprawdzeniu wszystkich komponentów). Wystarczy deklaracja klasy.
class MeshComponent;
class TerrainComponent;
struct LightComponent;
class TerrainPlacementComponent;
class CameraComponent;

namespace detail {
template <class... T>
struct ComponentTypeList {};
using FastComponentTypes =
    ComponentTypeList<MeshComponent, TerrainComponent, LightComponent, TerrainPlacementComponent, CameraComponent>;

// Numer slotu typu T na liście (albo -1 - zwykłe wyszukiwanie).
template <class T, class List>
struct FastSlot;
template <class T>
struct FastSlot<T, ComponentTypeList<>> {
    static constexpr int value = -1;
};
template <class T, class Head, class... Rest>
struct FastSlot<T, ComponentTypeList<Head, Rest...>> {
    static constexpr int next = FastSlot<T, ComponentTypeList<Rest...>>::value;
    static constexpr int value = std::is_same_v<T, Head> ? 0 : (next < 0 ? -1 : next + 1);
};
template <class... T>
constexpr int listSize(ComponentTypeList<T...>) { return static_cast<int>(sizeof...(T)); }
inline constexpr int kFastComponentSlots = listSize(FastComponentTypes{});
} // namespace detail

/**
 * @brief Klasa reprezentująca encję w silniku (byt/obiekt).
 * 
 * Silnik używa wzorca ECS-lite (Entity-Component-System). W tym podejściu:
 * - Encja (Entity) to "pojemnik" na komponenty. Sama w sobie nie posiada logiki,
 *   a jedynie tożsamość w postaci unikalnego identyfikatora (EntityId).
 * - Komponenty (Component) przechowują dane i specyficzne zachowania.
 * - Systemy (System) operują na grupach komponentów w sposób masowy.
 * 
 * Dlaczego używamy EntityId?
 * Stabilne ID pozwala na bezpieczne odwoływanie się do obiektów między systemami
 * oraz ułatwia serializację i sieciową synchronizację stanu sceny. W przeciwieństwie
 * do surowych wskaźników, ID nie zmienia się, gdy wektor encji jest realokowany w pamięci.
 */
class Entity {
public:
    Entity(EntityId id, const std::string& entityName);
    ~Entity() = default;

    // Stabilny identyfikator encji (nie zalezy od nazwy).
    // Pozwala on na jednoznaczną identyfikację obiektu w ramach sceny,
    // co jest kluczowe dla systemów zarządzania zasobami i fizyki.
    EntityId id() const { return id_; }
    const std::string& getName() const { return name_; }
    bool isActive() const { return active_; }
    void setActive(bool isActive) { active_ = isActive; }

    // Każda encja posiada komponent transformacji, ponieważ w silniku 3D
    // niemal każdy obiekt musi mieć określoną pozycję, rotację i skalę w świecie.
    TransformComponent& transform() { return *transform_; }
    const TransformComponent& transform() const { return *transform_; }
    // Hierarchia dodawana leniwie; wskaźnik jest ustawiany przy addComponent, żeby systemy
    // (np. TransformSystem) nie robiły dynamic_cast po wszystkich komponentach co klatkę.
    // Komponentów się nie usuwa, więc wskaźnik żyje tyle co encja. Gdyby kiedyś pojawiło się
    // removeComponent, musi ono wyzerować hierarchy_.
    HierarchyComponent* hierarchy() const { return hierarchy_; }

    void initialize();
    void update(TimeDelta deltaTime);
    void render();

    /**
     * @brief Dynamiczne dodawanie komponentu do encji.
     * 
     * Używamy szablonów (templates), aby zapewnić bezpieczeństwo typów na etapie kompilacji.
     * Komponent jest automatycznie rejestrowany i przypisany do tej encji jako właściciela.
     */
    template <typename T, typename... Args>
    T* addComponent(Args&&... args) {
        static_assert(std::is_base_of<Component, T>::value, "T must derive from Component");
        auto component = std::make_unique<T>(std::forward<Args>(args)...);
        T* componentPtr = component.get();
        componentPtr->setOwner(this);
        // is_base_of (nie is_same): klasa pochodna od HierarchyComponent też jest hierarchią.
        if constexpr (std::is_base_of_v<HierarchyComponent, T>) {
            if (!hierarchy_) hierarchy_ = componentPtr;
        }
        rememberFastSlots(componentPtr, detail::FastComponentTypes{});
        // Czy klasa T (albo jej baza między nią a Component) nadpisuje update - jeśli nie, &T::update to wprost
        // Component::update. Encje bez takich komponentów scena pomija w updateEntities (las: 200 tys. pustych wywołań).
        if constexpr (!std::is_same_v<decltype(&T::update), void (Component::*)(TimeDelta)>) hasUpdate_ = true;
        if (layoutCounter_) ++*layoutCounter_;   // listy encji wg typów komponentów w scenie (Scene::entitiesWith)
        components_.push_back(std::move(component));
        componentPtr->initialize();
        return componentPtr;
    }

    /**
     * @brief Pobieranie komponentu określonego typu.
     * 
     * W ECS-lite wyszukiwanie komponentu odbywa się poprzez iterację. Dla optymalizacji
     * wydajności (cache-friendliness), w pełnych systemach ECS komponenty tego samego typu
     * leżą obok siebie w pamięci. Tutaj stosujemy podejście uproszczone, oparte na wektorze wskaźników.
     */
    template <typename T>
    T* getComponent() const {
        static_assert(std::is_base_of<Component, T>::value, "T must derive from Component");
        // Szybkie sloty (typy pytane co klatkę przez systemy) - ten sam wynik co przeglądanie listy: ostatnio dodany
        // komponent typu T albo pochodnego.
        if constexpr (detail::FastSlot<T, detail::FastComponentTypes>::value >= 0) {
            return static_cast<T*>(fast_[detail::FastSlot<T, detail::FastComponentTypes>::value]);
        } else if constexpr (std::is_same_v<T, HierarchyComponent>) {
            return hierarchy_;
        }
        for (auto it = components_.rbegin(); it != components_.rend(); ++it) {
            if (auto* casted = dynamic_cast<T*>(it->get())) {
                return casted;
            }
        }
        return nullptr;
    }

    // Komponent z szybkiego slotu numer `slot` (kolejność detail::FastComponentTypes) - dla indeksu sceny.
    Component* fastComponent(int slot) const { return fast_[slot]; }
    // Ma komponent z własnym update (Scene::updateEntities woła tylko takie encje).
    bool hasUpdate() const { return hasUpdate_; }
    // Licznik sceny zwiększany przy addComponent (Scene::layoutVersion) - ustawia Scene::createEntity.
    void setLayoutCounter(uint64_t* counter) { layoutCounter_ = counter; }

private:
    // Wpisuje nowy komponent do slotów typów, którymi jest (is_base_of - klasa pochodna też się liczy). Późniejszy
    // komponent tego samego typu nadpisuje slot - jak getComponent, które szuka od końca listy.
    template <class T, class... Fast>
    void rememberFastSlots(T* component, detail::ComponentTypeList<Fast...>) {
        int slot = 0;
        ((std::is_base_of_v<Fast, T> ? (fast_[slot++] = component) : (++slot, nullptr)), ...);
    }

    EntityId id_ = 0;
    std::string name_;
    bool active_ = true;
    TransformComponent* transform_ = nullptr;
    HierarchyComponent* hierarchy_ = nullptr;
    std::vector<std::unique_ptr<Component>> components_;
    Component* fast_[detail::kFastComponentSlots] = {};
    bool hasUpdate_ = false;
    uint64_t* layoutCounter_ = nullptr;
};

} // namespace engine3d
