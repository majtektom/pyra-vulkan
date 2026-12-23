#include "render/local_shadows.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace engine3d {

bool LocalShadowSlots::hasSlot(uint64_t id) const {
    return std::any_of(slots_.begin(), slots_.end(), [id](const Slot& s) { return s.used && s.id == id; });
}

void LocalShadowSlots::update(std::span<const LocalShadowLight> lights, uint32_t slotCount, float seconds) {
    slotCount = std::min(slotCount, kLocalShadowSlots);

    // 1. Ranking: `wanted` najważniejszych świateł na początku listy (częściowe sortowanie - reszta nas nie obchodzi).
    candidates_.clear();
    for (const LocalShadowLight& light : lights) {
        if (light.visible) candidates_.push_back({&light, light.distance - (hasSlot(light.id) ? light.reach * kKeepBonus : 0.0f)});
    }
    const size_t wantedCount = std::min<size_t>(candidates_.size(), slotCount);
    const auto wantedEnd = candidates_.begin() + static_cast<std::ptrdiff_t>(wantedCount);
    std::partial_sort(candidates_.begin(), wantedEnd, candidates_.end(), [](const Candidate& a, const Candidate& b) {
        return a.light->priority != b.light->priority ? a.light->priority > b.light->priority : a.score < b.score;
    });

    // 2. Zajęte miejsca: światła z rankingu rozjaśniają cień, pozostałe go wygaszają i na końcu zwalniają miejsce.
    const float step = seconds / kFadeSeconds;
    for (uint32_t s = 0; s < kLocalShadowSlots; ++s) {
        Slot& slot = slots_[s];
        if (!slot.used) continue;
        const auto light = std::find_if(lights.begin(), lights.end(), [&](const LocalShadowLight& l) { return l.id == slot.id; });
        if (light == lights.end() || s >= slotCount) {
            slot = {};   // światło zniknęło ze sceny albo preset ma mniej miejsc - bez wygaszania
            continue;
        }
        slot.lightIndex = light->lightIndex;
        const bool wanted = std::any_of(candidates_.begin(), wantedEnd, [&](const Candidate& c) { return c.light->id == slot.id; });
        slot.strength = wanted ? std::min(1.0f, slot.strength + step) : slot.strength - step;
        if (slot.strength <= 0.0f) slot = {};
    }

    // 3. Światła z rankingu bez miejsca biorą wolne; gdy wolnego nie ma, czekają, aż któreś wygaśnie.
    for (auto c = candidates_.begin(); c != wantedEnd; ++c) {
        if (hasSlot(c->light->id)) continue;
        const auto usable = slots_.begin() + slotCount;
        const auto free = std::find_if(slots_.begin(), usable, [](const Slot& s) { return !s.used; });
        if (free == usable) break;
        *free = {c->light->id, c->light->lightIndex, std::min(1.0f, step), true};
    }
}

Matrix4 spotShadowMatrix(const Vec3& position, const Vec3& direction, float outerAngleCos, float reach) {
    const Vec3 up = std::abs(direction.y) > 0.99f ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const float coneAngle = std::acos(outerAngleCos) * 2.0f;
    return multiply(perspective(coneAngle, 1.0f, 0.1f, reach), lookAt(position, position + direction, up));
}

// Ten sam wybór osi i wektora "góra" liczy shader (projectPointShadow w shared/shadows/shadow_projection.slang).
Matrix4 pointShadowFaceMatrix(const Vec3& position, uint32_t face, float reach) {
    static constexpr Vec3 kForward[kPointShadowFaces] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static constexpr Vec3 kUp[kPointShadowFaces] = {{0, 1, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
    const Matrix4 view = lookAt(position, position + kForward[face], kUp[face]);
    return multiply(perspective(radians(90.0f), 1.0f, kPointShadowNear, std::max(reach, kPointShadowNear + 1.0f)), view);
}

}  // namespace engine3d
