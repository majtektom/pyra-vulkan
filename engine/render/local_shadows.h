#pragma once

/**
 * local_shadows.h - cienie świateł lokalnych (lampy, ogniska, reflektory): które światła dostają miejsce w mapie cieni
 * i z jakiej macierzy rysować ich mapę. Bez Vulkana, testy: tests/shadow_math_tests.cpp.
 *
 * Świateł może być 256, a miejsc w atlasie są 4. Dostają je światła o najwyższym priorytecie, a przy równym - najbliższe
 * punktowi skupienia (bohater gry albo kamera). Gdy ranking się zmienia, cień nie może przeskoczyć z lampy na lampę:
 * światło, które wypadło, najpierw wygasza cień (LocalShadowSlots::kFadeSeconds) i dopiero wtedy oddaje miejsce
 * następnemu, a ten swój cień stopniowo rozjaśnia.
 */
#include "core/math.h"
#include "render/shadow_layout.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace engine3d {

// Bliska płaszczyzna map cieni świateł punktowych (= kPointShadowNear w shadow_projection.slang).
inline constexpr float kPointShadowNear = 0.5f;

// Światło lokalne, które może rzucać cień.
struct LocalShadowLight {
    uint32_t lightIndex = 0;   // numer na liście świateł klatki (zmienia się między klatkami)
    uint64_t id = 0;           // stały identyfikator - po nim światło zachowuje swoje miejsce
    int priority = 0;          // LightComponent::shadowPriority
    float distance = 0.0f;     // od punktu skupienia do granicy zasięgu światła (ujemna - punkt jest oświetlony)
    float reach = 0.0f;        // dokąd sięga światło i jego cień
    bool visible = true;       // zasięg światła wchodzi w obszar, w którym widać cienie
};

class LocalShadowSlots {
public:
    static constexpr float kFadeSeconds = 0.3f;   // pojawianie się i znikanie cienia
    // Światło, które ma już miejsce, liczy się o tyle zasięgu bliżej - drobne ruchy bohatera nie przerzucają cienia tam
    // i z powrotem między dwiema podobnie odległymi lampami.
    static constexpr float kKeepBonus = 0.25f;

    struct Slot {
        uint64_t id = 0;
        uint32_t lightIndex = 0;   // aktualny po update
        float strength = 0.0f;     // siła cienia 0..1
        bool used = false;
    };

    // Nowa klatka: wszystkie światła lokalne z cieniem, liczba miejsc w użyciu (preset jakości) i czas klatki.
    // Światło, którego nie ma na liście, traci miejsce od razu; niewidoczne - po wygaszeniu.
    void update(std::span<const LocalShadowLight> lights, uint32_t slotCount, float seconds);
    // Zwalnia wszystkie miejsca bez wygaszania (cienie wyłączone albo liczone promieniami).
    void clear() { slots_ = {}; }
    [[nodiscard]] const std::array<Slot, kLocalShadowSlots>& slots() const { return slots_; }

private:
    [[nodiscard]] bool hasSlot(uint64_t id) const;

    std::array<Slot, kLocalShadowSlots> slots_{};
    // Ranking klatki (pole, nie zmienna lokalna - bez alokacji co klatkę).
    struct Candidate {
        const LocalShadowLight* light;
        float score;   // odległość po uwzględnieniu kKeepBonus; mniej = ważniejsze
    };
    std::vector<Candidate> candidates_;
};

// Reflektor: jeden widok wzdłuż osi stożka; outerAngleCos - cosinus połowy kąta stożka.
[[nodiscard]] Matrix4 spotShadowMatrix(const Vec3& position, const Vec3& direction, float outerAngleCos, float reach);

// Światło punktowe: jedna z 6 ścian kostki (+X, -X, +Y, -Y, +Z, -Z), kąt 90 stopni.
[[nodiscard]] Matrix4 pointShadowFaceMatrix(const Vec3& position, uint32_t face, float reach);

}  // namespace engine3d
