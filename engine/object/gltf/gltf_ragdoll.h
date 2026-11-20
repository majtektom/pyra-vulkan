#pragma once
/**
 * gltf_ragdoll.h - ragdoll dla postaci glTF ze szkieletem w stylu Mixamo (Hips, Spine1, Neck, LeftArm, ...).
 *
 * Dwa kierunki:
 *   1. szkielet -> fizyka: buildHumanoidRagdollRig liczy z pozy spoczynkowej (np. klatka 0 klipu "idle")
 *      szablon ragdolla (physics/ragdoll.h): 11 kapsuł na kościach (miednica, tułów, głowa, ramiona,
 *      przedramiona, uda, łydki) i przeguby w stawach;
 *   2. fizyka -> szkielet: computeRagdollPose zamienia położenia ciał na pozę szkieletu (GltfPose), którą
 *      dalej obsługuje zwykły kod animacji (blendPoses - płynne przejście z animacji, poseToJointMatrices).
 *
 * Kość "sterowana" przez część (np. LeftUpLeg przez udo) dostaje obrót ciała razy stałą poprawkę
 * zapamiętaną przy budowie (ciało ma oś Y wzdłuż kości, kość ma własną orientację). Pozostałe kości
 * (stopy, palce, barki, Spine2) zostają w lokalnej pozie z chwili śmierci i jadą za rodzicem.
 *
 *   GltfRagdollRig rig;
 *   buildHumanoidRagdollRig(model, idlePose, rig);
 *   world.spawnRagdoll(rig.tmpl, ...)                       // symulacja (physics/ragdoll.h)
 *   computeRagdollPose(model, rig, części, ramka, pozaŚmierci, poza);
 *   poseToJointMatrices(model, poza, kości); instance.setJointMatrices(kości);
 */
#include <vector>

#include "object/gltf/model_gltf.h"
#include "physics/ragdoll.h"

namespace engine3d {

struct GltfRagdollRig {
    physics::RagdollTemplate tmpl;    // w jednostkach modelu, stopy w (0,0,0) - przy spawnRagdoll podać skalę encji
    std::vector<int> partNode;        // kość sterowana przez część
    std::vector<Quaternion> partOffset;   // obrót kości względem ciała części
    Vec3 rootAnchor{};                // położenie kości korzenia (Hips) w układzie ciała miednicy (jednostki modelu)
    Vec3 feetOrigin{};                // punkt "stopy" w układzie modelu (początek szablonu)
    std::vector<int> nodeOrder;       // węzły od rodziców do dzieci
    [[nodiscard]] bool valid() const { return !tmpl.empty(); }
};

// Położenie encji modelu w świecie: model -> świat = przesunięcie * obrót * skala (jednolita).
struct RagdollFrame {
    Vec3 position{};
    Quaternion rotation{};
    float scale = 1.0f;
};

// Położenie jednej części ragdolla (z physics::RigidBody).
struct RagdollPartPose {
    Vec3 position{};
    Quaternion orientation{};
};

// false = szkielet bez wymaganych kości (Hips, Spine1, Neck, Head, ramiona, przedramiona, uda, łydki, stopy).
bool buildHumanoidRagdollRig(const GltfModel& model, const GltfPose& restPose, GltfRagdollRig& rig);

// Poza szkieletu z części ragdolla. base - poza, z której biorą się kości niesterowane (np. ostatnia klatka
// animacji). frame - gdzie stoi encja (pozę liczymy w jej układzie).
void computeRagdollPose(const GltfModel& model, const GltfRagdollRig& rig, const std::vector<RagdollPartPose>& parts,
                        const RagdollFrame& frame, const GltfPose& base, GltfPose& out);

// Poza z pełnym T/R/S każdego węzła (brakujące kanały z pliku) - do mieszania z pozą ragdolla, w której
// wszystkie węzły są "animowane".
void completePose(const GltfModel& model, const GltfPose& in, GltfPose& out);

} // namespace engine3d
