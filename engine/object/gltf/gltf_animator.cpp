// Odtwarzacz animacji glTF: klipy po nazwie, przejścia przez mieszanie póz, klipy jednorazowe.
#include "object/gltf/gltf_animator.h"

#include <algorithm>
#include <cmath>

namespace engine3d {

// Podpina animator do postaci (instancja + model z klipami) i zeruje stan: bez bieżącego klipu i przejścia.
void GltfAnimator::bind(GltfSkinnedInstance* instance, const GltfModel* model) {
    instance_ = instance;
    model_ = model;
    current_ = {};
    previous_ = {};
    currentName_.clear();
    fade_ = fadeTime_ = 0.0f;
}

bool GltfAnimator::hasClip(const std::string& clip) const {
    return model_ && findAnimation(*model_, clip) >= 0;
}

bool GltfAnimator::play(const std::string& clip, float fade, bool loop, float speed, bool restart) {
    if (!model_) return false;
    const int index = findAnimation(*model_, clip);
    if (index < 0) return false;
    if (index == current_.clip && !restart) {
        current_.loop = loop;
        current_.speed = speed;
        return true;
    }
    // Bieżący klip staje się poprzednim i wygasa przez `fade` sekund.
    previous_ = current_;
    current_ = Track{index, 0.0f, speed, getAnimationDuration(*model_, index), loop};
    currentName_ = clip;
    fade_ = previous_.clip >= 0 ? std::max(0.0f, fade) : 0.0f;
    fadeTime_ = 0.0f;
    return true;
}

float GltfAnimator::progress() const {
    return current_.duration > 0.0001f ? std::clamp(current_.time / current_.duration, 0.0f, 1.0f) : 1.0f;
}

// Pętla zawija czas, klip jednorazowy zatrzymuje się na końcu.
void GltfAnimator::advance(Track& t, float dt) const {
    if (t.clip < 0) return;
    t.time += dt * t.speed;
    if (t.duration <= 0.0001f) {
        t.time = 0.0f;
    } else if (t.loop) {
        t.time = std::fmod(t.time, t.duration);
        if (t.time < 0.0f) t.time += t.duration;
    } else {
        t.time = std::min(t.time, t.duration);
    }
}

void GltfAnimator::update(float dt) {
    if (!instance_ || !model_ || current_.clip < 0) return;
    if (!paused_) {
        advance(current_, dt);
        advance(previous_, dt);
        fadeTime_ += dt;
    }
    // Klip jednorazowy próbkujemy tuż przed końcem (ostatnia klatka, bez zawinięcia na początek).
    auto sampleTime = [](const Track& t) { return t.loop ? t.time : std::min(t.time, std::max(0.0f, t.duration - 0.001f)); };
    sampleAnimationPose(*model_, current_.clip, sampleTime(current_), poseB_);
    if (fade_ > 0.0f && fadeTime_ < fade_ && previous_.clip >= 0) {
        sampleAnimationPose(*model_, previous_.clip, sampleTime(previous_), poseA_);
        blendPoses(poseA_, poseB_, fadeTime_ / fade_, mixed_);
    } else {
        mixed_ = poseB_;
    }
    poseToJointMatrices(*model_, mixed_, joints_);
    instance_->setJointMatrices(joints_);
}

} // namespace engine3d
