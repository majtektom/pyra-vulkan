#pragma once
/**
 * world_internal.h - wspólne nagłówki i drobne funkcje matematyczne dla plików world_*.cpp.
 *
 * To nagłówek "wewnętrzny": dołączają go adaptery World, AiPlanner i Transport,
 * reszta gry korzysta z settlers_world.h.
 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "core/arg_min.h"
#include "core/ring_search.h"
#include "app/engine.h"
#include "core/entity.h"
#include "core/logger.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "object/terrain/terrain.h"
#include "object/terrain/terrain_component.h"
#include "render/material_manager.h"
#include "render/renderer.h"
#include "scene/scene.h"
#include "world/settlers_world.h"
#include "rules/building_repair.h"

namespace settlers {

using namespace engine3d;

// distanceXZ, smoothstep, rotateY i angleLerp pochodzą z silnika (core/math.h).

} // namespace settlers
