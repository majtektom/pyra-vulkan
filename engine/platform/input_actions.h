#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "platform/platform.h"

namespace engine3d {

using InputActionName = std::string;

class InputActionMap {
public:
    void clearAll() {
        bindings_.clear();
        padAxes_.clear();
    }

    // Przypisuje klawisz (kod SDL_Scancode) do akcji o nazwie, np. "camera.forward" - jedna akcja może mieć kilka
    // klawiszy, a gra pyta o akcję, nie o klawisz (łatwa zmiana sterowania).
    void bindKey(std::string_view action, int scancode) {
        if (scancode < 0 || scancode > 255) {
            return;
        }
        auto& keys = bindings_[std::string(action)];
        const auto code = static_cast<uint8_t>(scancode);
        if (std::find(keys.begin(), keys.end(), code) == keys.end()) {
            keys.push_back(code);
        }
    }

    // Przypisuje do akcji kierunek osi pada: sign +1 to prawo / góra / spust, -1 to lewo / dół.
    void bindPadAxis(std::string_view action, PadAxis axis, float sign = 1.0f) {
        auto& axes = padAxes_[std::string(action)];
        const PadAxisBinding binding{axis, sign};
        if (std::find(axes.begin(), axes.end(), binding) == axes.end()) axes.push_back(binding);
    }

    // Siła akcji 0..1: klawisz daje od razu 1, gałka i spust - tyle, ile są wychylone (pół gałki = pół prędkości).
    float value(const InputSnapshot& snapshot, std::string_view action) const {
        const std::string name(action);
        float result = 0.0f;
        if (const auto keys = bindings_.find(name); keys != bindings_.end() && anyKeyDown(snapshot, keys->second)) result = 1.0f;
        if (const auto axes = padAxes_.find(name); axes != padAxes_.end()) {
            for (const PadAxisBinding& b : axes->second) result = std::max(result, snapshot.gamepad.axis(b.axis) * b.sign);
        }
        return std::min(result, 1.0f);
    }

    // Czy akcja jest teraz wciśnięta (którykolwiek z jej klawiszy albo oś pada wychylona co najmniej do połowy).
    bool isDown(const InputSnapshot& snapshot, std::string_view action) const {
        return value(snapshot, action) >= 0.5f;
    }

    bool wasPressed(const InputSnapshot& previous, const InputSnapshot& current, std::string_view action) const {
        return !isDown(previous, action) && isDown(current, action);
    }

private:
    static bool anyKeyDown(const InputSnapshot& snapshot, const std::vector<uint8_t>& keys) {
        for (uint8_t key : keys) {
            if (snapshot.keys[key]) {
                return true;
            }
        }
        return false;
    }

    struct PadAxisBinding {
        PadAxis axis;
        float sign;
        bool operator==(const PadAxisBinding&) const = default;
    };

    std::unordered_map<InputActionName, std::vector<uint8_t>> bindings_;
    std::unordered_map<InputActionName, std::vector<PadAxisBinding>> padAxes_;
};

} // namespace engine3d