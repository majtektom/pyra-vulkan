#pragma once

#include "core/types.h"
#include "core/math.h"
#include "core/asset_registry.h"
#include "render/backend/vulkan_resources.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>


namespace engine3d {

class Renderer;
class MeshManager;
class MaterialManager;
class AssetRegistry;
class Scene;
class Entity;


struct GltfTextureRef {
    std::string path;             // tekstura z pliku (URI w glTF)
    std::vector<uint8_t> rgba;    // tekstura osadzona w pliku - zdekodowane piksele RGBA8
    uint32_t width = 0;
    uint32_t height = 0;
    bool ignoreAlpha = false;     // materiał alphaMode OPAQUE: alfa w pliku nic nie znaczy (specyfikacja glTF)

    bool empty() const { return path.empty() && rgba.empty(); }
    // Ładuje teksturę do renderera: z pliku albo wprost z pamięci (bez plików tymczasowych).
    [[nodiscard]] TextureHandle load(Renderer& renderer, const std::string& name, bool mirroredRepeat = false) const;
};

struct GltfUvTransform {
    float scaleU = 1.0f;
    float scaleV = 1.0f;
    float offsetU = 0.0f;
    float offsetV = 0.0f;
    float rotation = 0.0f;
};

struct GltfPrimitive {
    MeshData mesh;
    int nodeIndex = -1;          // węzeł, z którego przyszła siatka (do przypięcia sztywnych części do kości)
    int materialIndex = -1;
    std::string materialName;
    GltfTextureRef baseColorTexture;
    GltfTextureRef normalTexture;
    GltfTextureRef ormTexture;
    GltfTextureRef emissiveTexture;
    GltfTextureRef occlusionTexture;
    GltfUvTransform baseColorUv;   // KHR_texture_transform (wpiekane w UV siatki)
    std::string alphaMode = "OPAQUE";
    std::array<float, 4> baseColor{1,1,1,1};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    std::array<float, 3> emissiveFactor{0, 0, 0};   // kolor emisji (mnoży mapę emisji; bez mapy - świeci sam)
    float emissiveStrength = 1.0f;                  // KHR_materials_emissive_strength
    float clearcoat = 0.0f;                         // KHR_materials_clearcoat - lakier
    float clearcoatRoughness = 0.0f;
    float transmission = 0.0f;                      // KHR_materials_transmission - szkło
    float ior = 1.5f;                               // KHR_materials_ior
    std::array<float, 3> sheenColor{0.0f, 0.0f, 0.0f};   // KHR_materials_sheen - meszek tkaniny
    float sheenRoughness = 0.0f;
    float iridescence = 0.0f;                       // KHR_materials_iridescence - opalizacja
    float iridescenceThickness = 400.0f;            // grubość warstwy [nm] (bez tekstury grubości - maksimum)
    float thickness = 0.0f;                         // KHR_materials_volume - grubość bryły szkła (jednostki modelu)
    std::array<float, 3> attenuationColor{1.0f, 1.0f, 1.0f};   // barwa po przejściu attenuationDistance
    float attenuationDistance = 0.0f;               // 0 - bez pochłaniania (nieskończoność w glTF)
    float dispersion = 0.0f;                        // KHR_materials_dispersion (20 / liczba Abbego)
    float anisotropy = 0.0f;                        // KHR_materials_anisotropy - metal szczotkowany
    float anisotropyRotation = 0.0f;                // obrót kierunku względem tangentu (osi u) [rad]
    std::vector<std::array<uint8_t, 4>> joints;
    std::vector<std::array<float, 4>> weights;
};

// Przejście między klatkami kluczowymi: po prostej, skok (wartość trzyma się do następnej klatki) albo gładka krzywa.
enum class GltfInterpolation { Linear, Step, CubicSpline };

struct GltfAnimChannel {
    int nodeIndex = -1;
    std::string path;            // "translation", "rotation" albo "scale"
    GltfInterpolation interpolation = GltfInterpolation::Linear;
    std::vector<float> times;
    std::vector<float> values;   // na klatkę 3 liczby (obrót: 4); CubicSpline - 3 razy tyle: styczna, wartość, styczna
};

struct GltfAnimation {
    std::string name;
    std::vector<GltfAnimChannel> channels;
};

struct GltfSkin {
    std::vector<int> joints;
    std::vector<Matrix4> inverseBindMatrices;
};

struct GltfModel {
    std::vector<GltfPrimitive> primitives;
    std::vector<GltfAnimation> animations;
    std::vector<GltfSkin> skins;
    std::vector<Matrix4> nodeTransforms;
    std::vector<Matrix4> nodeLocalTransforms;
    std::vector<int> nodeParents;
    std::vector<Vec3> nodeTranslations;
    std::vector<Vec3> nodeScales;
    std::vector<Quaternion> nodeRotations;   // obrót lokalny z pliku (węzły bez kanału obrotu w klipie)
    std::vector<std::string> nodeNames;      // np. "mixamorig:LeftArm" - wyszukiwanie kości po nazwie
};

// Indeks węzła o nazwie kończącej się na `suffix` (np. "LeftArm" pasuje do "mixamorig:LeftArm"); -1 = brak.
int findNodeBySuffix(const GltfModel& model, const std::string& suffix);

GltfModel loadGltfModel(const std::string& path);

// Przenosi do materiału silnika to, czego nie ma w podstawowym PBR glTF: emisję (kolor i siła), lakier
// (KHR_materials_clearcoat), szkło (KHR_materials_transmission + KHR_materials_ior - materiał staje się
// przezroczysty z załamaniem; KHR_materials_volume - grubość i barwa szkła, KHR_materials_dispersion - tęczowe
// brzegi), meszek (KHR_materials_sheen), opalizację (KHR_materials_iridescence) i anizotropię
// (KHR_materials_anisotropy). Tekstur nie rusza; tekstury samych rozszerzeń (grubość, meszek, opalizacja,
// kierunek anizotropii) nie są czytane - działają współczynniki.
void applyGltfMaterialExtensions(const GltfPrimitive& prim, Material& material);

// Poza szkieletu: lokalne T/R/S każdego węzła w jednej chwili klipu. Kroki animacji szkieletowej:
//   sampleAnimationPose (klip -> poza) -> [blendPoses (płynne przejście między klipami)] -> poseToJointMatrices.
struct GltfNodePose {
    Vec3 t{0, 0, 0};
    Quaternion r{0, 0, 0, 1};
    Vec3 s{1, 1, 1};
    bool animated = false;            // false = węzeł bez kanałów w klipie (zostaje macierz z pliku)
    bool hasT = false, hasR = false, hasS = false;
};
using GltfPose = std::vector<GltfNodePose>;   // indeks = węzeł modelu

void sampleAnimationPose(const GltfModel& model, int animIdx, float time, GltfPose& pose);
// weight 0 = poza a, 1 = poza b (ten sam szkielet).
void blendPoses(const GltfPose& a, const GltfPose& b, float weight, GltfPose& out);
void poseToJointMatrices(const GltfModel& model, const GltfPose& pose, std::vector<Matrix4>& jointMatrices);
// Wszystkie trzy kroki naraz, bez mieszania.
void evaluateAnimation(const GltfModel& model, int animIdx, float time, std::vector<Matrix4>& jointMatrices);
float getAnimationDuration(const GltfModel& model, int animIdx);
// Indeks klipu o tej nazwie (np. "walk_loop"); -1 = brak.
int findAnimation(const GltfModel& model, const std::string& name);

// Pudełko wierzchołków, na które wpływa jedna kość (w pozie spoczynkowej).
struct JointBounds {
    uint32_t joint = 0;
    Vec3 min{}, max{};
};

// Pudełka wszystkich kości części modelu. Wierzchołek to średnia ważona swoich położeń w układach kości, więc w dowolnej
// pozie leży wewnątrz pudełka obejmującego te pudełka przekształcone macierzami kości.
std::vector<JointBounds> computeJointBounds(const GltfPrimitive& prim);

struct GltfPrimitiveInstanceInfo {
    std::string meshName;
    MaterialHandle materialHandle;
    std::vector<JointBounds> jointBounds;             // do granic postaci w bieżącej pozie
    std::unique_ptr<VulkanBuffer> skinVertexBuffer;   // wagi i indeksy kości (pamięć karty, stałe)
};

class GltfSkinnedModel {
public:
    GltfSkinnedModel() = default;
    ~GltfSkinnedModel();

    GltfSkinnedModel(const GltfSkinnedModel&) = delete;
    GltfSkinnedModel& operator=(const GltfSkinnedModel&) = delete;

    bool load(Renderer* renderer, MeshManager* meshManager, MaterialManager* materialManager, AssetRegistry* assets, const std::string& path);
    void cleanup();

    const std::vector<GltfPrimitiveInstanceInfo>& getPrimitives() const { return primitives_; }
    const GltfModel& getModel() const { return model_; }

private:
    GltfModel model_;
    std::vector<GltfPrimitiveInstanceInfo> primitives_;
};

class GltfSkinnedInstance {
public:
    GltfSkinnedInstance() = default;
    ~GltfSkinnedInstance();

    GltfSkinnedInstance(const GltfSkinnedInstance&) = delete;
    GltfSkinnedInstance& operator=(const GltfSkinnedInstance&) = delete;
    
    GltfSkinnedInstance(GltfSkinnedInstance&& other) noexcept;
    GltfSkinnedInstance& operator=(GltfSkinnedInstance&& other) noexcept;

    bool initialize(Renderer* renderer, const GltfSkinnedModel& model);
    Entity* instantiate(Scene* scene, const std::string& namePrefix);
    void update(float dt, int animIdx = 0, float speed = 1.0f);
    void cleanup();

    void setAnimationTime(float time) { animTime_ = time; }
    // Wysyła gotowe macierze kości (np. policzone przez GltfAnimator z mieszania dwóch klipów).
    void setJointMatrices(const std::vector<Matrix4>& jointMatrices);
    // Pokazuje / ukrywa cały model: korzeń i wszystkie części (renderer sprawdza aktywność każdej encji osobno,
    // więc samo wyłączenie korzenia zostawiłoby widoczne części).
    void setVisible(bool visible);

    // Liczba slotów macierzy kości: GPU może jeszcze czytać kMaxFrames poprzednich klatek,
    // więc zapis idzie do slotu, którego żadna klatka w locie nie używa.
    static constexpr uint32_t kBoneSlots = kFramesInFlight + 1;
    static constexpr VkDeviceSize kSlotSize = 64 * sizeof(Matrix4);

private:
    Renderer* renderer_ = nullptr;
    const GltfSkinnedModel* model_ = nullptr;
    std::unique_ptr<VulkanBuffer> boneBuffer_;       // kBoneSlots slotów po 64 macierze
    uint32_t boneSlot_ = 0;

    Entity* rootEntity_ = nullptr;
    std::vector<Entity*> partEntities_;
    float animTime_ = 0.0f;
};

} // namespace engine3d

