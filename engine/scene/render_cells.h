#pragma once
/**
 * render_cells.h - odrzucanie całych grup obiektów, zanim w ogóle zajrzymy do ich komponentów.
 *
 * Duża scena (las 08_game: 13 500 roślin) ma tysiące obiektów, które stoją w miejscu i się nie zmieniają. Zamiast
 * co klatkę pytać każdy z nich "czy jesteś w kadrze?", dzielimy świat na kwadratowe komórki (w poziomie, XZ)
 * i dla każdej pamiętamy prostopadłościan otaczający wszystkie jej obiekty. Test jednej komórki zastępuje test
 * kilkudziesięciu obiektów:
 *  - komórka w kadrze kamery           -> jej obiekty idą do ekstrakcji normalnie,
 *  - poza kadrem, ale w obszarze cieni -> tylko do map cieni (paczki "shadowOnly"),
 *  - poza jednym i drugim albo dalej niż najdalszy poziom LOD obiektów -> pomijana w całości.
 *
 * Do komórek trafiają tylko obiekty oznaczone MeshComponent::stationary (modele statyczne - spawnStaticModel)
 * z aktywną encją i siatką o znanych granicach. Reszta (postacie, drogi zmieniane w trakcie gry, teren, światła)
 * jest odwiedzana co klatkę jak dawniej. Gdy obiekt "stojący" jednak się przesunie, TransformSystem to zgłasza
 * (Scene::markRenderCellsMoved), a obiekt od tej pory idzie zwykłą ścieżką. Komórki budujemy od nowa po każdej
 * zmianie listy encji sceny (Scene::structureVersion) - trzymamy wskaźniki do encji.
 *
 * Uwaga: obiekt w komórce nie może zmieniać siatki (meshName, lods) - granice komórki by się zestarzały.
 */
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/math.h"

namespace engine3d {

class Entity;
struct HiZFrame;
class MeshManager;
class Scene;
struct ShadowCullVolumes;

// Stożek widoku kamery bez płaszczyzny bliskiej i dalekiej: 4 płaszczyzny boczne przechodzą przez kamerę, więc
// same odrzucają też wszystko za nią. Płaszczyzna: (a, b, c, d), punkt w środku gdy a*x + b*y + c*z + d >= 0.
struct ViewFrustum {
    float planes[4][4] = {};
    static ViewFrustum fromViewProjection(const Matrix4& viewProj);
    // Czy prostopadłościan (min, max) może być w kadrze.
    [[nodiscard]] bool intersects(const Vec3& min, const Vec3& max) const;
};

// Obiekt do odwiedzenia w ekstrakcji tej klatki: shadowOnly = poza kadrem, potrzebny tylko mapom cieni.
struct RenderVisit {
    Entity* entity = nullptr;
    bool shadowOnly = false;
};

// Podgląd odrzucania (tryb debug): stan bloku/komórki w ostatnim gather. Bloki i komórki za daleko na wszystkie
// poziomy LOD oraz bloki poza kadrem bez cieni nie są zapisywane (byłoby ich kilkadziesiąt tysięcy).
enum class RenderCellDebugState : uint8_t {
    InView,       // w kadrze - obiekty rysowane
    ShadowOnly,   // poza kadrem, ale cień może paść na coś widocznego
    Occluded,     // w kadrze, ale zasłonięte (kafle głębokości) - tylko cienie albo wcale
};
struct RenderCellDebugBox {
    Vec3 min{}, max{};
    RenderCellDebugState state = RenderCellDebugState::InView;
    bool block = false;   // blok 8 x 8 komórek (false - komórka)
};

struct RenderCellStats {
    uint32_t cells = 0;          // wszystkie komórki
    uint32_t cameraCells = 0;    // w kadrze
    uint32_t shadowCells = 0;    // tylko do cieni
    uint32_t occludedCells = 0;  // w kadrze, ale zasłonięte (test kafli głębokości) - też tylko do cieni albo wcale
    uint32_t cellEntities = 0;   // obiekty w komórkach
    uint32_t dynamicEntities = 0;
    uint32_t skippedFarEntities = 0;   // obiekty w odwiedzonych komórkach pominięte jako za dalekie (LOD "nie rysuj")
};

class RenderCells {
public:
    static constexpr float kCellSize = 80.0f;

    // Buduje komórki od nowa, gdy zmieniła się lista encji albo coś się przesunęło (wołać co klatkę).
    void update(Scene& scene, MeshManager& meshes);
    // Lista obiektów do odwiedzenia w tej klatce. frustum = nullptr: bez odrzucania (wszystko normalnie).
    // view - macierz widoku kamery tej klatki (czy obszar odbiorców cieni z poprzedniej jeszcze pasuje).
    // hiz - kafle głębokości ukończonej klatki (hiz_occlusion.h; nullptr - bez testu zasłonięcia): blok/komórka
    // w kadrze, ale w całości za tą głębokością (np. za wzgórzem), jest traktowana jak poza kadrem - jej obiekty
    // idą tylko do cieni (jeśli cień może paść na coś widocznego) albo wcale. hizCameraMove - przesunięcie kamery
    // od tamtej klatki (limit paralaksy).
    void gather(std::vector<RenderVisit>& out, const ViewFrustum* frustum, const Vec3& camera, const Matrix4* view,
                const ShadowCullVolumes& shadows, float lodScale, bool lodEnabled, const HiZFrame* hiz = nullptr,
                float hizCameraMove = 0.0f);
    [[nodiscard]] const RenderCellStats& stats() const { return stats_; }
    // Tryb debug: gather zapisuje stany bloków i komórek do `out` (nullptr - nie zapisuje).
    void setDebugOutput(std::vector<RenderCellDebugBox>* out) { debugOut_ = out; }

private:
    // Obiekt komórki: początek jego układu (od niego MeshComponent::chooseLod liczy odległość poziomów LOD) i
    // odległość, dalej której nie jest już rysowany (nieskończoność - zawsze). gather odrzuca nim pojedyncze obiekty
    // w odwiedzanej komórce - trawa i krzewy znikają dużo bliżej niż drzewa, z którymi dzielą komórkę.
    struct CellEntity {
        Entity* entity = nullptr;
        Vec3 origin{};
        float drawDistance = 0.0f;
    };
    struct Cell {
        Vec3 min{}, max{};
        float maxDrawDistance = 0.0f;   // najdalej widoczny obiekt komórki (LOD "nie rysuj"), w jednostkach świata
        bool anyShadows = false;        // czy któryś obiekt rzuca cień
        std::vector<CellEntity> entities;   // od najdalej widocznego (gather przerywa na pierwszym za dalekim)
    };
    // Drugi poziom siatki: blok kBlockCells x kBlockCells komórek z granicami i zasięgiem wszystkich swoich komórek.
    // Blok poza zasięgiem LOD albo poza kadrem i obszarem cieni odrzuca wszystkie swoje komórki jednym testem
    // (las na całym terenie 08_game: 44 tys. komórek, z czego w kadrze kilka tysięcy).
    static constexpr int kBlockCells = 8;
    struct Block {
        Vec3 min{}, max{};
        float maxDrawDistance = 0.0f;
        bool anyShadows = false;
        uint32_t firstCell = 0, endCell = 0;   // komórki bloku: cells_[firstCell, endCell)
    };
    void rebuild(Scene& scene, MeshManager& meshes);
    void buildBlocks();

    std::vector<Cell> cells_;
    std::vector<Block> blocks_;
    std::vector<RenderCellDebugBox>* debugOut_ = nullptr;
    std::vector<Entity*> dynamic_;      // odwiedzane co klatkę (poza komórkami)
    uint64_t builtVersion_ = UINT64_MAX;
    RenderCellStats stats_;
};

} // namespace engine3d
