#include "scene/transform_system.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <unordered_map>

#include "core/entity.h"
#include "core/env.h"
#include "core/hierarchy_component.h"
#include "core/transform_component.h"
#include "core/job_system.h"
#include "core/math.h"

namespace engine3d {

void TransformSystem::update(Scene& scene, float /*deltaTime*/) {
    // Bez mapy wskaźników i rekurencji przez std::function: przechodzimy drzewo od korzeni
    // (encje bez aktywnego rodzica). Każda encja jest liczona dokładnie raz, a wynik idzie
    // bezpośrednio do TransformComponent. Poprzednia wersja budowała unordered_map i liczyła
    // macierze przez std::function, co przy ~2 tys. encji dawało zauważalny koszt na CPU.
    const auto& entities = scene.getEntities();

    // Generic lambda zamiast std::function - rekurencja bez alokacji typu i bez cache.
    // Macierz liczymy tylko, gdy zmieniła się transformacja lokalna albo macierz rodzica (TransformComponent::WorldCache):
    // las 13 500 roślin (30 000 encji) - 3 ms -> ułamek, bo nieruchome rośliny tylko porównują 9 liczb.
    auto resolve = [&](auto&& self, Entity* entity, const TransformComponent* parent) -> void {
        if (!entity || !entity->isActive()) return;
        TransformComponent& transform = entity->transform();
        auto& c = transform.worldCache;
        const uint32_t parentVersion = parent ? parent->worldVersion : 0u;
        const bool unchanged = c.valid && c.parent == parent && c.parentVersion == parentVersion &&
                               c.position == transform.position && c.rotation == transform.rotation &&
                               c.scale == transform.scale;
        if (!unchanged) {
            const Matrix4 local = transform.getLocalMatrix();
            transform.setWorldMatrix(parent ? multiply(parent->getWorldMatrix(), local) : local);
            c = {true, transform.position, transform.rotation, transform.scale, parent, parentVersion};
            ++transform.worldVersion;
            if (transform.inRenderCells) {
                // Obiekt "stojący" jednak się ruszył: komórki renderu mają stare granice - przebudowa bez niego.
                transform.inRenderCells = false;
                transform.movedFromRenderCells = true;
                scene.markRenderCellsMoved();
            }
        }

        if (auto* hierarchy = entity->hierarchy()) {
            for (Entity* child : hierarchy->children) {
                if (child) self(self, child, &transform);
            }
        }
    };

    // Korzenie (encje bez aktywnego rodzica) - każdy z całym poddrzewem; encja z aktywnym rodzicem zostanie
    // odwiedzona z rodzica. Rodzic nieaktywny lub brak rodzica oznacza korzeń - liczymy go od macierzy lokalnej.
    // Duże sceny równolegle: koszt to głównie skoki po pamięci (encja -> komponent -> hierarchia), nie arytmetyka.
    if (builtLayout_ != scene.layoutVersion() || builtCells_ != scene.renderCellsVersion()) rebuildLists(scene);
    auto visitList = [&](const Entity* const* list, size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            Entity* entity = const_cast<Entity*>(list[i]);
            if (!entity->isActive()) continue;
            const auto* hierarchy = entity->hierarchy();
            const bool hasActiveParent = hierarchy && hierarchy->parent && hierarchy->parent->isActive();
            if (hasActiveParent) continue;
            resolve(resolve, entity, nullptr);
        }
    };
    // Nieruchome korzenie: w tej klatce tylko kolejny wycinek (wykrycie przesunięcia z opóźnieniem).
    const size_t staticCount = staticRoots_.size();
    const size_t staticSlice = staticCount == 0 ? 0 : (staticCount + staticCheckFrames_ - 1) / staticCheckFrames_;
    if (staticCursor_ >= staticCount) staticCursor_ = 0;
    const size_t sliceBegin = staticCursor_;
    const size_t sliceEnd = std::min(staticCount, sliceBegin + staticSlice);
    staticCursor_ = sliceEnd;
    const size_t otherCount = others_.size();
    const size_t total = otherCount + (sliceEnd - sliceBegin);
    auto visit = [&](size_t begin, size_t end) {
        if (begin < otherCount) visitList(others_.data(), begin, std::min(end, otherCount));
        if (end > otherCount) {
            const size_t b = std::max(begin, otherCount) - otherCount + sliceBegin;
            const size_t e = end - otherCount + sliceBegin;
            visitList(staticRoots_.data(), b, e);
        }
    };
    if (jobs_ && total >= 2048) jobs_->parallelFor(total, visit, 256);
    else visit(0, total);
}

namespace {

// Czy encja i całe jej poddrzewo siedzą w komórkach renderu (nieruchome modele).
bool wholeTreeInRenderCells(const Entity* entity) {
    if (!entity->transform().inRenderCells) return false;
    if (const auto* hierarchy = entity->hierarchy()) {
        for (const Entity* child : hierarchy->children)
            if (child && !wholeTreeInRenderCells(child)) return false;
    }
    return true;
}

} // namespace

void TransformSystem::rebuildLists(Scene& scene) {
    builtLayout_ = scene.layoutVersion();
    builtCells_ = scene.renderCellsVersion();
    staticCheckFrames_ = std::max(1, env::integer("ENGINE_STATIC_CHECK").value_or(staticCheckFrames_));
    others_.clear();
    staticRoots_.clear();
    const auto& entities = scene.getEntities();
    others_.reserve(entities.size());
    for (const auto& owned : entities) {
        Entity* entity = owned.get();
        const auto* hierarchy = entity->hierarchy();
        if (hierarchy && hierarchy->parent) {
            // Dziecko: odwiedzane z rodzica; na liście co klatkę tylko, gdy jego korzeń nie jest nieruchomy
            // (gdyby rodzica wyłączono, dziecko liczy się wtedy jako korzeń).
            const Entity* root = entity;
            while (root->hierarchy() && root->hierarchy()->parent) root = root->hierarchy()->parent;
            if (!wholeTreeInRenderCells(root)) others_.push_back(entity);
            continue;
        }
        if (staticCheckFrames_ > 1 && wholeTreeInRenderCells(entity)) staticRoots_.push_back(entity);
        else others_.push_back(entity);
    }
}

} // namespace engine3d