#pragma once

#include <array>
#include <cstddef>
#include <vulkan/vulkan.h>

namespace engine3d {

// Wierzchołek nakładki 2D (GUI i napisy): pozycja NDC, UV i kolor. Oba systemy używają tych samych shaderów
// i formatu bufora, więc typ jest wspólny.
struct OverlayVertex {
    float pos[3];
    float texCoord[2];
    float color[4];

    static VkVertexInputBindingDescription bindingDescription() {
        return {0, sizeof(OverlayVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    }

    // Układ wierzchołka nakładki 2D dla potoku: location 0 pozycja (x, y, głębokość), 1 UV, 2 kolor RGBA.
    static std::array<VkVertexInputAttributeDescription, 3> attributeDescriptions() {
        return {{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(OverlayVertex, pos)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(OverlayVertex, texCoord)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(OverlayVertex, color)},
        }};
    }
};

}  // namespace engine3d
