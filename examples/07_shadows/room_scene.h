#pragma once
// Pomieszczenie pokazu cieni (07_shadows): pokój z kolorowymi ścianami, oknem z kratą, szczelinami w ścianie,
// świetlikiem w suficie i bryłami o różnych kształtach (kolumny z łukiem, kręte schody, krata, wazon, torus, kule).
// Ściany czerwona i zielona są po to, żeby przy oświetleniu RT (klawisz G) było widać kolorowe światło odbite.

#include "core/math.h"
#include "core/asset_registry.h"

namespace engine3d {
class MaterialManager;
class MeshManager;
class Scene;
}

namespace shadows07 {

// Wymiary pokoju (wnętrze): x od -kRoomHalfWidth do +kRoomHalfWidth, z od kRoomFrontZ (otwarty przód) do kRoomBackZ.
inline constexpr float kRoomHalfWidth = 7.0f;
inline constexpr float kRoomFrontZ = -6.0f;
inline constexpr float kRoomBackZ = 7.0f;
inline constexpr float kRoomHeight = 6.0f;

// Środek okręgu, po którym krąży światło punktowe - wokół niego stoi "wieża", której cień obiega pokój.
inline constexpr engine3d::Vec3 kPointOrbitCenter{0.5f, 0.0f, 2.5f};
inline constexpr float kPointOrbitRadius = 2.4f;

// Tworzy siatki pokoju i brył (raz, przy starcie) w menedżerze siatek.
void loadRoomMeshes(engine3d::MeshManager* meshes);

// Materiały pokoju (jak w 15_lights_materials): mat, połysk, metal, lakier i świecące. Kolor dają wierzchołki siatek.
struct RoomMaterials {
    engine3d::MaterialHandle matte;           // ściany, kolumny, schody
    engine3d::MaterialHandle polishedFloor;   // lśniąca, lakierowana posadzka
    engine3d::MaterialHandle metal;           // duża kula
    engine3d::MaterialHandle gold;            // torus
    engine3d::MaterialHandle lacquer;         // wazon, wieża (lakier - clearcoat)
    engine3d::MaterialHandle neon;            // różowa neonówka pod oknem (emisja)
    engine3d::MaterialHandle orb;             // błękitna lampa-kula (emisja)
};

// Tworzy materiały pokoju w menedżerze materiałów (raz, przy starcie).
RoomMaterials createRoomMaterials(engine3d::MaterialManager* materials);

// Ustawia w scenie encje pokoju i brył; wszystkie rzucają cienie.
void createRoom(engine3d::Scene* scene, const RoomMaterials& materials);

} // namespace shadows07
