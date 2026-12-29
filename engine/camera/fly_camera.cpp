#include "camera/fly_camera.h"

#include <SDL3/SDL.h>

#include "camera/camera_component.h"
#include "camera/camera_controller.h"
#include "app/engine.h"
#include "platform/input_actions.h"
#include "scene/scene.h"

namespace engine3d::FlyCamera {

void bindDefaultKeys(InputActionMap& map) {
    map.bindKey(kMoveForward, SDL_SCANCODE_W);
    map.bindKey(kMoveBackward, SDL_SCANCODE_S);
    map.bindKey(kMoveLeft, SDL_SCANCODE_A);
    map.bindKey(kMoveRight, SDL_SCANCODE_D);
    map.bindKey(kMoveUp, SDL_SCANCODE_SPACE);
    map.bindKey(kMoveDown, SDL_SCANCODE_LCTRL);
    map.bindPadAxis(kMoveForward, PadAxis::LeftY, 1.0f);
    map.bindPadAxis(kMoveBackward, PadAxis::LeftY, -1.0f);
    map.bindPadAxis(kMoveLeft, PadAxis::LeftX, -1.0f);
    map.bindPadAxis(kMoveRight, PadAxis::LeftX, 1.0f);
    map.bindPadAxis(kMoveUp, PadAxis::RT);
    map.bindPadAxis(kMoveDown, PadAxis::LT);
}

void update(Engine& engine, float deltaTime, float moveSpeed, bool mouseLook) {
    CameraController* controller = engine.getCameraController();
    Scene* scene = engine.getSceneManager()->activeScene();
    CameraComponent* camera = scene ? scene->activeCamera() : nullptr;
    if (!controller || !camera) return;

    // Mysz: ruch w poziomie obraca w lewo/prawo (yaw), w pionie pochyla (pitch).
    const auto& input = engine.input();
    controller->moveSpeed = moveSpeed;
    if (mouseLook) {
        controller->rotateYaw(-static_cast<float>(input.mouseDeltaX) * controller->mouseSensitivity);
        controller->rotatePitch(-static_cast<float>(input.mouseDeltaY) * controller->mouseSensitivity);
    }

    const float step = moveSpeed * deltaTime;
    controller->moveForward((engine.actionValue(kMoveForward) - engine.actionValue(kMoveBackward)) * step);
    controller->moveRight((engine.actionValue(kMoveRight) - engine.actionValue(kMoveLeft)) * step);
    controller->moveUp((engine.actionValue(kMoveUp) - engine.actionValue(kMoveDown)) * step);

    controller->update(deltaTime, *camera);
}

} // namespace engine3d::FlyCamera
