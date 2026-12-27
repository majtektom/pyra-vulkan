#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#include "core/entity.h"
#include "core/light_component.h"
#include "feature/fog/volumetric_fog_renderer.h"
#include "scene/scene.h"

using namespace engine3d;

namespace {

// Wypisuje błąd testu i zwraca false (wygodne w return).
bool fail(const std::string& message) {
    std::cerr << "[FAIL] " << message << std::endl;
    return false;
}

// Sprawdzenie warunku: przy fałszu wypisuje opis (fail).
bool expect(bool condition, const std::string& message) {
    if (!condition) {
        return fail(message);
    }
    return true;
}

bool containsEntity(const std::vector<Entity*>& entities, const Entity* needle) {
    return std::find(entities.begin(), entities.end(), needle) != entities.end();
}

bool nearlyEqual(float a, float b, float eps = 0.0001f) {
    return std::fabs(a - b) <= eps;
}

// Lokalne wolumeny mgły: liczba jest ograniczona, a złe wartości poprawiane (ujemna gęstość -> 0, rozmiary dodatnie, edgeFade <= 1).
bool testLocalFogVolumesAreBoundedAndSanitized() {
    VolumetricFogRenderer fog;
    std::vector<LocalFogVolume> volumes(VolumetricFogRenderer::kMaxLocalVolumes + 1);
    volumes[0].density = -1.0f;
    volumes[0].halfExtents = {-2.0f, 0.0f, 5.0f};
    volumes[0].edgeFade = 2.0f;

    fog.setLocalVolumes(std::move(volumes));
    const auto& result = fog.localVolumes();

    return expect(result.size() == VolumetricFogRenderer::kMaxLocalVolumes,
                  "Local fog volume count should be limited") &&
           expect(nearlyEqual(result[0].density, 0.0f),
                  "Local fog density should not be negative") &&
           expect(result[0].halfExtents.x > 0.0f && result[0].halfExtents.y > 0.0f,
                  "Local fog extents should be positive") &&
           expect(nearlyEqual(result[0].edgeFade, 1.0f),
                  "Local fog edge fade should be clamped");
}

// Rodzic-dziecko: podpinanie, odpinanie i ochrona przed cyklem (encja nie może być własnym przodkiem).
bool testBasicParentChildAndCycleProtection() {
    Scene scene("hierarchy_basic");

    Entity* grandParent = scene.createEntity("grand_parent");
    Entity* parent = scene.createEntity("parent");
    Entity* child = scene.createEntity("child");

    if (!expect(scene.setParent(parent, grandParent), "setParent(parent, grandParent) should succeed")) {
        return false;
    }
    if (!expect(scene.setParent(child, parent), "setParent(child, parent) should succeed")) {
        return false;
    }

    if (!expect(scene.parentOf(child) == parent, "child should have parent")) {
        return false;
    }

    const std::vector<Entity*> parentChildren = scene.childrenOf(parent);
    if (!expect(containsEntity(parentChildren, child), "parent should contain child")) {
        return false;
    }

    // Re-parenting grand parent under child would create a cycle and must be rejected.
    if (!expect(!scene.setParent(grandParent, child), "cycle creation should be rejected")) {
        return false;
    }

    if (!expect(scene.parentOf(grandParent) == nullptr, "grand parent should remain root after rejected cycle")) {
        return false;
    }

    return true;
}

// Usuwanie encji z polityką "usuń całe poddrzewo" - znikają też wszystkie dzieci.
bool testRemoveSubtreePolicy() {
    Scene scene("hierarchy_remove_subtree");

    Entity* root = scene.createEntity("root");
    Entity* parent = scene.createEntity("parent");
    Entity* child = scene.createEntity("child");

    const EntityId rootId = root->id();
    const EntityId parentId = parent->id();
    const EntityId childId = child->id();

    if (!expect(scene.setParent(parent, root), "setParent(parent, root) should succeed")) {
        return false;
    }
    if (!expect(scene.setParent(child, parent), "setParent(child, parent) should succeed")) {
        return false;
    }

    if (!expect(scene.removeEntity(parentId, HierarchyRemovalPolicy::RemoveSubtree), "removeEntity RemoveSubtree should succeed")) {
        return false;
    }

    if (!expect(scene.getEntity(parentId) == nullptr, "parent should be removed")) {
        return false;
    }
    if (!expect(scene.getEntity(childId) == nullptr, "child should be removed with subtree")) {
        return false;
    }
    if (!expect(scene.getEntity(rootId) != nullptr, "root should stay alive")) {
        return false;
    }

    return true;
}

// Usuwanie z polityką "dzieci do dziadka" - dzieci przechodzą do rodzica usuwanej encji.
bool testReparentChildrenToParentPolicy() {
    Scene scene("hierarchy_reparent_children");

    Entity* grandParent = scene.createEntity("grand_parent");
    Entity* parent = scene.createEntity("parent");
    Entity* child = scene.createEntity("child");

    const EntityId grandParentId = grandParent->id();
    const EntityId parentId = parent->id();
    const EntityId childId = child->id();

    if (!expect(scene.setParent(parent, grandParent), "setParent(parent, grandParent) should succeed")) {
        return false;
    }
    if (!expect(scene.setParent(child, parent), "setParent(child, parent) should succeed")) {
        return false;
    }

    if (!expect(scene.removeEntity(parentId, HierarchyRemovalPolicy::ReparentChildrenToParent), "removeEntity ReparentChildrenToParent should succeed")) {
        return false;
    }

    Entity* grandParentAfter = scene.getEntity(grandParentId);
    Entity* childAfter = scene.getEntity(childId);

    if (!expect(grandParentAfter != nullptr, "grand parent should stay alive")) {
        return false;
    }
    if (!expect(childAfter != nullptr, "child should stay alive")) {
        return false;
    }
    if (!expect(scene.getEntity(parentId) == nullptr, "parent should be removed")) {
        return false;
    }
    if (!expect(scene.parentOf(childAfter) == grandParentAfter, "child should be reparented to grand parent")) {
        return false;
    }

    const std::vector<Entity*> grandChildren = scene.childrenOf(grandParentAfter);
    if (!expect(containsEntity(grandChildren, childAfter), "grand parent should list child after reparent")) {
        return false;
    }

    return true;
}

// Usuwanie z polityką "odepnij dzieci" - dzieci zostają w scenie jako korzenie.
bool testDetachChildrenPolicy() {
    Scene scene("hierarchy_detach_children");

    Entity* parent = scene.createEntity("parent");
    Entity* child = scene.createEntity("child");

    const EntityId parentId = parent->id();
    const EntityId childId = child->id();

    if (!expect(scene.setParent(child, parent), "setParent(child, parent) should succeed")) {
        return false;
    }

    if (!expect(scene.removeEntity(parentId, HierarchyRemovalPolicy::DetachChildren), "removeEntity DetachChildren should succeed")) {
        return false;
    }

    Entity* childAfter = scene.getEntity(childId);
    if (!expect(childAfter != nullptr, "child should stay alive after detach")) {
        return false;
    }
    if (!expect(scene.parentOf(childAfter) == nullptr, "child should be detached from parent")) {
        return false;
    }

    return true;
}

// Dwie encje o tej samej nazwie: usunięcie po wskaźniku albo ID dotyczy tej wskazanej, nie jej imienniczki.
bool testRemoveWithDuplicateNames() {
    Scene scene("duplicates");
    Entity* first = scene.createEntity("same");
    Entity* second = scene.createEntity("same");
    const EntityId firstId = first->id(), secondId = second->id();
    if (!expect(scene.removeEntity(first), "removing the first duplicate should succeed")) return false;
    if (!expect(!scene.getEntity(firstId) && scene.getEntity(secondId) == second, "only the pointed entity is removed") ||
        !expect(scene.getEntity("same") == second, "name lookup should still find the other duplicate")) return false;

    Entity* child = scene.createEntity("same");   // dziecko o nazwie rodzica
    const EntityId childId = child->id();
    scene.setParent(child, second);
    return expect(scene.removeEntity(secondId), "removing a parent named like its child should succeed") &&
           expect(!scene.getEntity(secondId) && !scene.getEntity(childId), "the whole subtree should be gone") &&
           expect(scene.getEntities().empty(), "no entity should remain");
}

// Liczy swoje wywołania update.
struct CountingComponent : Component {
    int* calls = nullptr;
    void update(TimeDelta) override { ++*calls; }
};

// W swoim update usuwa ze sceny podaną encję (także tę, do której sam należy).
struct RemovingComponent : Component {
    Scene* scene = nullptr;
    Entity* victim = nullptr;
    // Usuwa encję raz, przy pierwszej aktualizacji.
    void update(TimeDelta) override {
        if (victim) scene->removeEntity(victim);
        victim = nullptr;   // zapis do pola po usunięciu właściciela - pamięć musi jeszcze istnieć
    }
};

// Encja usunięta w trakcie updateEntities nie dostaje już update, a usunięcie samej siebie jest bezpieczne.
bool testRemoveDuringUpdate() {
    Scene scene("update");
    int calls = 0;
    Entity* killer = scene.createEntity("killer");
    Entity* victim = scene.createEntity("victim");
    Entity* suicidal = scene.createEntity("suicidal");
    victim->addComponent<CountingComponent>()->calls = &calls;
    auto* removing = killer->addComponent<RemovingComponent>();
    removing->scene = &scene;
    removing->victim = victim;
    auto* self = suicidal->addComponent<RemovingComponent>();
    self->scene = &scene;
    self->victim = suicidal;
    scene.updateEntities(TimeDelta(16));
    return expect(calls == 0, "a removed entity should not be updated") &&
           expect(scene.getEntities().size() == 1 && scene.getEntity("killer") == killer, "only the killer should remain");
}

// Komponent, który w pierwszym update dodaje do swojej encji wiele innych (lista komponentów przenosi się w pamięci).
class SpawningComponent : public Component {
public:
    int* calls = nullptr;
    bool spawn = false;
    void update(TimeDelta) override {
        if (spawn) {
            spawn = false;
            for (int i = 0; i < 64; ++i) getOwner()->addComponent<SpawningComponent>()->calls = calls;
        }
        ++*calls;
    }
};

// Dodanie komponentu w update jest dozwolone; nowe komponenty ruszają od następnej klatki.
bool testAddComponentDuringUpdate() {
    Scene scene("adding");
    int calls = 0;
    auto* first = scene.createEntity("entity")->addComponent<SpawningComponent>();
    first->calls = &calls;
    first->spawn = true;
    scene.updateEntities(TimeDelta(16));
    const bool firstFrame = expect(calls == 1, "components added during update should wait for the next frame");
    scene.updateEntities(TimeDelta(16));
    return firstFrame && expect(calls == 1 + 65, "added components should be updated in the next frame");
}

} // namespace

// Testy hierarchii sceny; kod wyjścia != 0 przy błędzie.
int main() {
    bool ok = true;

    ok = testBasicParentChildAndCycleProtection() && ok;
    ok = testRemoveSubtreePolicy() && ok;
    ok = testReparentChildrenToParentPolicy() && ok;
    ok = testDetachChildrenPolicy() && ok;
    ok = testRemoveWithDuplicateNames() && ok;
    ok = testRemoveDuringUpdate() && ok;
    ok = testAddComponentDuringUpdate() && ok;
    ok = testLocalFogVolumesAreBoundedAndSanitized() && ok;

    if (!ok) {
        return 1;
    }

    std::cout << "[PASS] scene_hierarchy_tests" << std::endl;
    return 0;
}
