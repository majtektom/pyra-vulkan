#include "scene/render_frame_prep_system.h"

#include <cmath>
#include "core/job_system.h"

namespace engine3d {

void RenderFramePrepSystem::update(Scene& scene, float /*deltaTime*/) {
    auto& packets = scene.mutableRenderPackets();
    const size_t count = packets.size();

    if (!scene.hasFrameView()) {
        // Zerowanie dystansów
        auto zeroDistances = [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) packets[i].distanceToCamera = 0.0f;
        };
        if (count < 256) zeroDistances(0, count);
        else jobs_.parallelFor(count, zeroDistances);
        return;
    }

    const Vec3 cameraPos = scene.frameView().cameraPosition;

    // Obliczanie kwadratu odległości do kamery (unikamy std::sqrt, sortowanie zachowuje tę samą kolejność)
    auto updateDistances = [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            const auto& t = packets[i].transform;
            const Vec3 objPos = {t.values[12], t.values[13], t.values[14]};
            const Vec3 diff = subtract(objPos, cameraPos);
            packets[i].distanceToCamera = dot(diff, diff);
        }
    };
    if (count < 256) updateDistances(0, count);
    else jobs_.parallelFor(count, updateDistances);
}

} // namespace engine3d
