// Ragdoll postaci glTF: szkielet Mixamo -> szablon kapsuł i z powrotem ciała fizyki -> poza kości.
#include "object/gltf/gltf_ragdoll.h"

#include <algorithm>
#include <cmath>

namespace engine3d {

using physics::RagdollPart;

namespace {
Quaternion conj(const Quaternion& q) { return {-q.x, -q.y, -q.z, q.w}; }
Vec3 add3(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub3(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul3(const Vec3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }

// Węzły w kolejności "rodzic przed dzieckiem".
std::vector<int> topologicalOrder(const GltfModel& model) {
    const int n = static_cast<int>(model.nodeParents.size());
    std::vector<int> order;
    std::vector<char> done(n, 0);
    for (int pass = 0; pass < n && static_cast<int>(order.size()) < n; ++pass) {
        for (int i = 0; i < n; ++i) {
            const int p = model.nodeParents[i];
            if (done[i] || (p >= 0 && !done[p])) continue;
            done[i] = 1;
            order.push_back(i);
        }
    }
    return order;
}

// Lokalne T/R/S węzła: z pozy, jeśli klip go animuje, inaczej z pliku.
void localTRS(const GltfModel& model, const GltfPose& pose, int i, Vec3& t, Quaternion& r, Vec3& s) {
    const bool has = i < static_cast<int>(pose.size()) && pose[i].animated;
    t = has && pose[i].hasT ? pose[i].t : model.nodeTranslations[i];
    r = has && pose[i].hasR ? pose[i].r : model.nodeRotations[i];
    s = has && pose[i].hasS ? pose[i].s : model.nodeScales[i];
}

// Położenia i obroty wszystkich węzłów w układzie modelu (skala węzłów traktowana jako jednolita).
void worldTransforms(const GltfModel& model, const std::vector<int>& order, const GltfPose& pose, std::vector<Vec3>& pos,
                     std::vector<Quaternion>& rot) {
    const size_t n = model.nodeParents.size();
    pos.assign(n, Vec3{});
    rot.assign(n, Quaternion{});
    std::vector<float> scl(n, 1.0f);
    for (int i : order) {
        Vec3 t, s;
        Quaternion r;
        localTRS(model, pose, i, t, r, s);
        const int p = model.nodeParents[i];
        const Vec3 pp = p >= 0 ? pos[p] : Vec3{};
        const Quaternion pq = p >= 0 ? rot[p] : Quaternion{};
        const float ps = p >= 0 ? scl[p] : 1.0f;
        pos[i] = add3(pp, rotateVector(pq, mul3(t, ps)));
        rot[i] = normalize(multiply(pq, r));
        scl[i] = ps * s.x;
    }
}
} // namespace

void completePose(const GltfModel& model, const GltfPose& in, GltfPose& out) {
    const size_t n = model.nodeParents.size();
    out.assign(n, GltfNodePose{});
    for (size_t i = 0; i < n; ++i) {
        GltfNodePose& o = out[i];
        localTRS(model, in, static_cast<int>(i), o.t, o.r, o.s);
        o.animated = o.hasT = o.hasR = o.hasS = true;
    }
}

bool buildHumanoidRagdollRig(const GltfModel& model, const GltfPose& restPose, GltfRagdollRig& rig) {
    rig = GltfRagdollRig{};
    auto node = [&](const char* name) { return findNodeBySuffix(model, name); };
    const int hips = node("Hips"), spine1 = node("Spine1"), neck = node("Neck"), head = node("Head");
    const int arm[2] = {node("LeftArm"), node("RightArm")};
    const int fore[2] = {node("LeftForeArm"), node("RightForeArm")};
    const int upLeg[2] = {node("LeftUpLeg"), node("RightUpLeg")};
    const int leg[2] = {node("LeftLeg"), node("RightLeg")};
    const int foot[2] = {node("LeftFoot"), node("RightFoot")};
    for (int i : {hips, spine1, neck, head, arm[0], arm[1], fore[0], fore[1], upLeg[0], upLeg[1], leg[0], leg[1], foot[0], foot[1]}) {
        if (i < 0) return false;
    }
    rig.nodeOrder = topologicalOrder(model);
    std::vector<Vec3> P;
    std::vector<Quaternion> Q;
    worldTransforms(model, rig.nodeOrder, restPose, P, Q);

    // Stopy: najniższy punkt kości stóp i palców; wysokość postaci do kości głowy.
    float minY = std::min(P[foot[0]].y, P[foot[1]].y);
    for (const char* toe : {"LeftToeBase", "RightToeBase"}) {
        const int t = node(toe);
        if (t >= 0) minY = std::min(minY, P[t].y);
    }
    rig.feetOrigin = {P[hips].x, minY, P[hips].z};
    const float H = std::max(0.01f, P[head].y - minY);
    auto local = [&](const Vec3& p) { return sub3(p, rig.feetOrigin); };
    auto dir = [](const Vec3& a, const Vec3& b) { return normalize(sub3(b, a)); };

    auto addPart = [&](const char* name, int parent, int driven, const Vec3& a, const Vec3& b, float radius, float mass,
                       float swing) {
        RagdollPart part;
        part.name = name;
        part.parent = parent;
        part.start = local(a);
        part.end = local(b);
        part.radius = radius * H;
        part.massFraction = mass;
        part.swingLimit = swing;
        rig.tmpl.parts.push_back(part);
        rig.partNode.push_back(driven);
        // Poprawka obrotu: kość = ciało * offset, więc offset = ciało^-1 * kość (w pozie spoczynkowej).
        rig.partOffset.push_back(normalize(multiply(conj(physics::ragdollPartOrientation(part)), Q[driven])));
        return static_cast<int>(rig.tmpl.parts.size()) - 1;
    };
    const int pelvis = addPart("pelvis", -1, hips, P[hips], P[spine1], 0.085f, 0.15f, 1.0f);
    const int chest = addPart("chest", pelvis, spine1, P[spine1], P[neck], 0.095f, 0.25f, 0.45f);
    const Vec3 headTop = add3(P[head], mul3(dir(P[neck], P[head]), 0.1f * H));
    addPart("head", chest, neck, P[neck], headTop, 0.075f, 0.08f, 0.6f);
    const char* side[2] = {"_l", "_r"};
    for (int s = 0; s < 2; ++s) {
        const Vec3 handEnd = add3(P[fore[s]], mul3(sub3(P[fore[s]], P[arm[s]]), 0.85f));
        const int a = addPart(s == 0 ? "arm_l" : "arm_r", chest, arm[s], P[arm[s]], P[fore[s]], 0.04f, 0.035f, 1.4f);
        addPart(s == 0 ? "forearm_l" : "forearm_r", a, fore[s], P[fore[s]], handEnd, 0.035f, 0.025f, 1.3f);
        const int t = addPart(s == 0 ? "thigh_l" : "thigh_r", pelvis, upLeg[s], P[upLeg[s]], P[leg[s]], 0.055f, 0.1f, 1.2f);
        addPart(s == 0 ? "shin_l" : "shin_r", t, leg[s], P[leg[s]], P[foot[s]], 0.045f, 0.065f, 1.3f);
        (void)side;
    }
    // Kość Hips w układzie ciała miednicy (do odtworzenia położenia całego szkieletu).
    const RagdollPart& root = rig.tmpl.parts[pelvis];
    const Vec3 center = mul3(add3(root.start, root.end), 0.5f);
    rig.rootAnchor = rotateVector(conj(physics::ragdollPartOrientation(root)), sub3(local(P[hips]), center));
    return true;
}

// Poza z fizyki. Wszystko liczymy w układzie modelu encji: obrót i położenie ciała ze świata przeliczamy
// przez odwrotność ramki (frame), kość sterowana dostaje obrót świata = ciało * offset, a do pozy trafia
// obrót lokalny = obrót rodzica^-1 * obrót świata. Kość korzenia dostaje też położenie z miednicy.
void computeRagdollPose(const GltfModel& model, const GltfRagdollRig& rig, const std::vector<RagdollPartPose>& parts,
                        const RagdollFrame& frame, const GltfPose& base, GltfPose& out) {
    const size_t n = model.nodeParents.size();
    out.assign(n, GltfNodePose{});
    if (!rig.valid() || parts.size() < rig.partNode.size()) return;
    std::vector<int> drivenBy(n, -1);
    for (size_t k = 0; k < rig.partNode.size(); ++k) drivenBy[rig.partNode[k]] = static_cast<int>(k);
    const Quaternion frameInv = conj(frame.rotation);
    const float invScale = frame.scale > 1e-6f ? 1.0f / frame.scale : 1.0f;

    std::vector<Vec3> pos(n);
    std::vector<Quaternion> rot(n);
    std::vector<float> scl(n, 1.0f);
    for (int i : rig.nodeOrder) {
        Vec3 t, s;
        Quaternion r;
        localTRS(model, base, i, t, r, s);
        const int p = model.nodeParents[i];
        const Vec3 pp = p >= 0 ? pos[p] : Vec3{};
        const Quaternion pq = p >= 0 ? rot[p] : Quaternion{};
        const float ps = p >= 0 ? scl[p] : 1.0f;
        const int k = drivenBy[i];
        if (k >= 0) {
            const RagdollPartPose& body = parts[k];
            const Quaternion boneWorld = multiply(multiply(frameInv, body.orientation), rig.partOffset[k]);
            r = normalize(multiply(conj(pq), boneWorld));
            if (rig.tmpl.parts[k].parent < 0) {
                const Vec3 world = add3(body.position, rotateVector(body.orientation, mul3(rig.rootAnchor, frame.scale)));
                const Vec3 modelPos = mul3(rotateVector(frameInv, sub3(world, frame.position)), invScale);
                t = mul3(rotateVector(conj(pq), sub3(modelPos, pp)), 1.0f / std::max(1e-6f, ps));
            }
        }
        pos[i] = add3(pp, rotateVector(pq, mul3(t, ps)));
        rot[i] = normalize(multiply(pq, r));
        scl[i] = ps * s.x;
        GltfNodePose& o = out[i];
        o.t = t;
        o.r = r;
        o.s = s;
        o.animated = o.hasT = o.hasR = o.hasS = true;
    }
}

} // namespace engine3d
