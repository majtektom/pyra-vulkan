// Odcinki 3D na nakładce GUI: przycięcie do płaszczyzny przed kamerą, rzut na ekran, linia 2D.
#include "feature/gui/debug_lines_overlay.h"

#include <algorithm>

#include "camera/camera_component.h"
#include "camera/camera_picking.h"
#include "core/entity.h"
#include "feature/gui/gui.h"

namespace engine3d {

void appendBoxLines(std::vector<physics::DebugLine>& out, const Vec3& min, const Vec3& max,
                    const std::array<float, 4>& color) {
    auto corner = [&](int i) {
        return Vec3{(i & 1) ? max.x : min.x, (i & 2) ? max.y : min.y, (i & 4) ? max.z : min.z};
    };
    // Krawędź łączy rogi różniące się jednym bitem (jedną osią).
    for (int i = 0; i < 8; ++i)
        for (int bit = 1; bit < 8; bit <<= 1)
            if (!(i & bit)) out.push_back({corner(i), corner(i | bit), color});
}

int drawDebugLines3D(GuiMgr& gui, const CameraComponent& camera, float screenW, float screenH,
                     const std::vector<physics::DebugLine>& lines, float thickness) {
    const Vec3 eye = camera.getOwner()->transform().position;
    const Vec3 forward = normalize(camera.target - eye);
    const float nearDist = camera.nearPlane + 0.05f;
    int drawn = 0;
    for (const auto& l : lines) {
        Vec3 a = l.a, b = l.b;
        const float da = dot(a - eye, forward) - nearDist;
        const float db = dot(b - eye, forward) - nearDist;
        if (da < 0.0f && db < 0.0f) continue;   // cały odcinek za kamerą
        if (da < 0.0f) a = lerp(a, b, da / (da - db));
        if (db < 0.0f) b = lerp(b, a, db / (db - da));
        float ax, ay, bx, by;
        if (!worldToScreen(camera, a, screenW, screenH, ax, ay) || !worldToScreen(camera, b, screenW, screenH, bx, by)) continue;
        if (std::max(ax, bx) < 0.0f || std::min(ax, bx) > screenW || std::max(ay, by) < 0.0f || std::min(ay, by) > screenH) continue;
        gui.addOverlayLine(ax, ay, bx, by, thickness, l.color, 0.9f);
        ++drawn;
    }
    return drawn;
}

} // namespace engine3d
