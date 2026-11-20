#pragma once

#include <string>
#include <vector>

#include "object/gltf/model_gltf.h"

namespace engine3d {

/**
 * @brief Odtwarzacz animacji jednej postaci glTF: klipy po nazwie, płynne przejścia, klipy jednorazowe.
 *
 * GltfSkinnedInstance umie tylko "odtwarzaj klip nr N". Gra potrzebuje więcej: postać biegnie, staje,
 * zadaje cios i wraca do biegu - bez skoków między pozami. Animator trzyma dwa klipy: bieżący i poprzedni,
 * a przez czas przejścia (fade) miesza ich pozy (blendPoses).
 *
 *   GltfAnimator anim;
 *   anim.bind(&instance, &model.getModel());
 *   anim.play("jog_fwd_loop");                       // pętla, przejście 0,2 s
 *   anim.setSpeed(predkosc / naturalnaPredkosc);     // kroki zgrane z ruchem postaci
 *   anim.play("punch_jab", 0.1f, false);             // jednorazowo
 *   if (anim.finished()) anim.play("idle");
 *   anim.update(dt);                                 // co klatkę - liczy pozę i wysyła do GPU
 *
 * Ponowne play() klipu, który już gra, nic nie zmienia (bieg nie zaczyna się od nowa co klatkę);
 * restart = true wymusza odtworzenie od początku (np. drugi cios z rzędu).
 */
class GltfAnimator {
public:
    void bind(GltfSkinnedInstance* instance, const GltfModel* model);

    // Przejście do klipu w czasie fade (sekundy). loop = false: klip zatrzymuje się na ostatniej klatce
    // i finished() zwraca true. false = brak klipu o tej nazwie.
    bool play(const std::string& clip, float fade = 0.2f, bool loop = true, float speed = 1.0f, bool restart = false);
    // Tempo bieżącego klipu (1 = jak w pliku).
    void setSpeed(float speed) { current_.speed = speed; }
    // Zatrzymuje czas (np. martwa postać zastyga w ostatniej pozie).
    void setPaused(bool paused) { paused_ = paused; }

    // Przesuwa czas, miesza pozy i wysyła macierze kości do instancji.
    void update(float dt);

    [[nodiscard]] const std::string& currentClip() const { return currentName_; }
    [[nodiscard]] bool finished() const { return !current_.loop && current_.time >= current_.duration; }
    // Postęp bieżącego klipu 0..1 (np. moment trafienia ciosu: progress() >= 0,45).
    [[nodiscard]] float progress() const;
    [[nodiscard]] float duration() const { return current_.duration; }
    [[nodiscard]] bool hasClip(const std::string& clip) const;
    // Poza z ostatniego update() (np. punkt wyjścia ragdolla - płynne przejście z animacji w fizykę).
    [[nodiscard]] const GltfPose& pose() const { return mixed_; }

private:
    struct Track {
        int clip = -1;
        float time = 0.0f;
        float speed = 1.0f;
        float duration = 0.0f;
        bool loop = true;
    };
    void advance(Track& t, float dt) const;

    GltfSkinnedInstance* instance_ = nullptr;
    const GltfModel* model_ = nullptr;
    Track current_, previous_;
    std::string currentName_;
    float fade_ = 0.0f;        // długość bieżącego przejścia
    float fadeTime_ = 0.0f;    // ile z niego minęło
    bool paused_ = false;
    GltfPose poseA_, poseB_, mixed_;   // bufory wielokrotnego użytku (bez alokacji co klatkę)
    std::vector<Matrix4> joints_;
};

} // namespace engine3d
