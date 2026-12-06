#include "scene/render_frame_prep_system.h"

#include <cmath>
#include "core/job_system.h"

namespace engine3d {

// Kwadrat odległości każdej paczki od kamery (sortowanie G-Buffera od przodu, przezroczyste od tyłu, LOD cieni).
// Liczone na listach RenderScene, wielowątkowo dla dużych list.
void RenderFramePrepSystem::update(Scene& scene, float /*deltaTime*/) {
    const bool hasView = scene.hasFrameView();
    const Vec3 cameraPos = hasView ? scene.frameView().cameraPosition : Vec3{};

    scene.frameRenderScene().forEachList([&](std::vector<RenderPacket>& packets) {
        // Kwadrat odległości (bez std::sqrt - porządek przy sortowaniu ten sam); bez kamery - zera.
        auto updateDistances = [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                if (!hasView) { packets[i].distanceToCamera = 0.0f; continue; }
                const auto& t = packets[i].transform;
                const Vec3 objPos = {t.values[12], t.values[13], t.values[14]};
                const Vec3 diff = objPos - cameraPos;
                packets[i].distanceToCamera = dot(diff, diff);
            }
        };
        if (packets.size() < 256) updateDistances(0, packets.size());
        else jobs_.parallelFor(packets.size(), updateDistances);
    });
}

} // namespace engine3d
