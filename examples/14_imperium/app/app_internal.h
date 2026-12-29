#pragma once
// Wspólne nagłówki silnika dla plików app_*.cpp (żeby nie powtarzać listy w każdym pliku).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "app/imp_app.h"
#include "camera/camera_component.h"
#include "camera/camera_picking.h"
#include "core/entity.h"
#include "core/logger.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_static_text.h"
#include "object/ocean_renderer.h"
#include "object/skydome_renderer.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_component.h"
#include "object/terrain/terrain_system.h"
#include "render/renderer.h"
#include "scene/scene.h"

namespace imperium {

using namespace engine3d;


// Nazwy akcji klawiszy (Engine::inputActions).
inline constexpr const char* kActRoad = "imp.road";
inline constexpr const char* kActFlag = "imp.flag";
inline constexpr const char* kActTech = "imp.tech";
inline constexpr const char* kActEconomy = "imp.economy";
inline constexpr const char* kActHelp = "imp.help";
inline constexpr const char* kActDemolish = "imp.demolish";
inline constexpr const char* kActPause = "imp.pause";
inline constexpr const char* kActEsc = "imp.esc";
inline constexpr const char* kActSave = "imp.save";
inline constexpr const char* kActLoad = "imp.load";
inline constexpr const char* kActRotL = "imp.rotl";
inline constexpr const char* kActRotR = "imp.rotr";
inline constexpr const char* kActPanUp = "imp.panup";
inline constexpr const char* kActPanDown = "imp.pandown";
inline constexpr const char* kActPanLeft = "imp.panleft";
inline constexpr const char* kActPanRight = "imp.panright";
inline constexpr const char* kActZoomIn = "imp.zoomin";
inline constexpr const char* kActZoomOut = "imp.zoomout";

// Kolor komunikatu wg rodzaju.
inline std::array<float, 4> msgColor(MsgKind k) {
    switch (k) {
    case MsgKind::Good: return {0.6f, 1.0f, 0.6f, 1.0f};
    case MsgKind::Warning: return {1.0f, 0.85f, 0.45f, 1.0f};
    case MsgKind::Danger: return {1.0f, 0.5f, 0.42f, 1.0f};
    case MsgKind::Info: break;
    }
    return {0.85f, 0.92f, 1.0f, 1.0f};
}

// Kolor towaru jako Vec3 (modele niesionych i leżących towarów).
inline Vec3 goodColor(Good g) {
    const auto& c = goodDef(g).color;
    return {c[0], c[1], c[2]};
}

} // namespace imperium
