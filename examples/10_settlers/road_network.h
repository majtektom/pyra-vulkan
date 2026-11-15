#pragma once
/**
 * road_network.h - zgodność wstecz dla Osadników.
 *
 * Implementacja jest teraz w silniku: feature/ai/road_network.h (engine3d::RoadNetwork).
 * Nowe gry mogą używać jej bezpośrednio; Osadnicy zachowują starą nazwę w swoim namespace.
 */
#include "feature/ai/road_network.h"

namespace settlers {
using engine3d::RoadNetwork;
} // namespace settlers
