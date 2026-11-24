#pragma once
/**
 * debug_lines_overlay.h - odcinki 3D (np. debuger fizyki) rysowane na nakładce GUI.
 *
 * Każdy odcinek jest rzutowany na ekran (worldToScreen) i rysowany jako linia 2D nakładki. Linie nie mają
 * testu głębokości - widać je także przez ściany (jak prześwietlenie), co w debugerze jest zaletą.
 * Odcinek częściowo za kamerą jest przycinany do płaszczyzny tuż przed kamerą (rzut punktu za kamerą
 * dałby linię przez cały ekran).
 */
#include <vector>

#include "physics/physics_debug.h"

namespace engine3d {

class GuiMgr;
class CameraComponent;

// Zwraca liczbę narysowanych odcinków (po odrzuceniu tych za kamerą i poza ekranem).
int drawDebugLines3D(GuiMgr& gui, const CameraComponent& camera, float screenW, float screenH,
                     const std::vector<physics::DebugLine>& lines, float thickness = 1.5f);

} // namespace engine3d
