#pragma once

#include <cstdint>

#include "core/component.h"
#include "core/math.h"

namespace engine3d {

// Komponent przechowujacy transformacje lokalna obiektu oraz
// wynikowa transformacje swiatowa wyliczana przez system ECS.
struct TransformComponent : public Component {
    TransformComponent() : Component("Transform") {}

    Vec3 position{};
    Vec3 rotation{};
    Vec3 scale{1.0f, 1.0f, 1.0f};
    Matrix4 worldMatrix = Matrix4::identity();

    // Zwraca macierz lokalna (TRS) dla encji.
    Matrix4 getLocalMatrix() const {
        return composeTransform(position, rotation, scale);
    }

    // Ustawia macierz swiatowa wyliczona przez system transformacji.
    void setWorldMatrix(const Matrix4& matrix) {
        worldMatrix = matrix;
    }

    // Pobiera aktualna macierz swiatowa encji.
    const Matrix4& getWorldMatrix() const {
        return worldMatrix;
    }

    // Pamięć TransformSystem: z jakich danych policzono worldMatrix. Nieruchoma encja (drzewo, dom) nie liczy macierzy
    // od nowa w każdej klatce - system porównuje położenie, obrót, skalę i wersję macierzy rodzica z zapamiętanymi.
    // worldVersion rośnie przy każdym przeliczeniu - dzieci po nim widzą, że rodzic się zmienił (także gdy same były
    // w tym czasie wyłączone).
    struct WorldCache {
        bool valid = false;
        Vec3 position{}, rotation{}, scale{};
        const TransformComponent* parent = nullptr;
        uint32_t parentVersion = 0;
    };
    WorldCache worldCache;
    uint32_t worldVersion = 0;
    // Komórki renderu (RenderExtractionSystem): encja jest w komórce - TransformSystem zgłasza jej przesunięcie
    // (Scene::markRenderCellsMoved) i zapamiętuje, że się rusza (movedFromRenderCells) - od tej pory zwykła ścieżka.
    bool inRenderCells = false;
    bool movedFromRenderCells = false;
};

} // namespace engine3d
