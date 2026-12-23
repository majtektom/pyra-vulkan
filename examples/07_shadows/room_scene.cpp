// Pomieszczenie pokazu cieni - siatki z MeshBuildera (kolor w wierzchołkach) i ich rozstawienie w scenie.
// Każda bryła jest osobną siatką i encją, żeby łatwo było ją przesunąć albo wyłączyć przy eksperymentach.
#include "room_scene.h"

#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "render/material_manager.h"
#include "scene/scene.h"

using namespace engine3d;

namespace shadows07 {
namespace {

// Kolory powierzchni (liniowe). Ściany boczne są mocno nasycone, żeby światło od nich odbite miało wyraźną barwę.
const Vec3 kWallWhite{0.78f, 0.76f, 0.72f};
const Vec3 kWallRed{0.70f, 0.12f, 0.10f};
const Vec3 kWallGreen{0.15f, 0.55f, 0.20f};
const Vec3 kTileLight{0.72f, 0.70f, 0.66f};
const Vec3 kTileDark{0.30f, 0.29f, 0.28f};
const Vec3 kGround{0.33f, 0.36f, 0.28f};
const Vec3 kStone{0.70f, 0.66f, 0.58f};
const Vec3 kIron{0.18f, 0.18f, 0.20f};
const Vec3 kWood{0.55f, 0.36f, 0.20f};

// Prostopadłościan podany narożnikami (min, max) zamiast środka i rozmiaru - wygodniej składać z nich ściany z otworami.
void boxFromTo(MeshBuilder& b, const Vec3& min, const Vec3& max, const Vec3& color) {
    b.box((min + max) * 0.5f, max - min, color);
}

// Graniastosłup: dolna ściana to wypukły czworokąt q (wierzchołki w kolejności obwodu), górna to ta sama ściana
// przesunięta o `offset`, boki łączą je czworokątami. Z takich klocków składamy kamienie łuku i kliny schodów.
// Normalne każdej ściany wskazują od środka bryły (polygon odwraca je od punktu `inside`).
void prism(MeshBuilder& b, const std::array<Vec3, 4>& q, const Vec3& offset, const Vec3& color) {
    const Vec3 inside = (q[0] + q[1] + q[2] + q[3]) * 0.25f + offset * 0.5f;
    b.polygon({q[0], q[1], q[2], q[3]}, inside, color);
    b.polygon({q[0] + offset, q[1] + offset, q[2] + offset, q[3] + offset}, inside, color);
    for (int i = 0; i < 4; ++i) {
        const Vec3& p = q[i];
        const Vec3& n = q[(i + 1) % 4];
        b.polygon({p, n, n + offset, p + offset}, inside, color);
    }
}

// Podłoga pokoju w szachownicę (płytki 1 x 1 m) - na kratce łatwo ocenić kształt i miękkość cieni.
MeshData buildFloor() {
    MeshBuilder b;
    int row = 0;
    for (float z = kRoomFrontZ; z < kRoomBackZ; z += 1.0f, ++row) {
        int col = 0;
        for (float x = -kRoomHalfWidth; x < kRoomHalfWidth; x += 1.0f, ++col) {
            boxFromTo(b, {x, -0.1f, z}, {x + 1.0f, 0.0f, z + 1.0f}, (row + col) % 2 == 0 ? kTileLight : kTileDark);
        }
    }
    return b.build();
}

// Ściany i sufit z otworami: tylna ściana z oknem (krata w kształcie krzyża dzieli plamę słońca na szyby),
// czerwona od strony -x, zielona od strony +x z pięcioma szczelinami (pasy światła na podłodze) i sufit ze świetlikiem.
// Kamera patrzy wzdłuż +z, więc ścianę -x (czerwoną) widzi po prawej, a +x (zieloną) po lewej.
// Przód jest otwarty - przez niego patrzy kamera; nad nim belka nadproża.
MeshData buildShell() {
    constexpr float t = 0.3f;   // grubość ścian - cienkie ściany przepuszczają światło przez błąd mapy cieni
    constexpr float w = kRoomHalfWidth, h = kRoomHeight, front = kRoomFrontZ, back = kRoomBackZ;
    MeshBuilder b;

    // Tylna ściana z oknem x [-2.5, 2.5], y [1.5, 4.5].
    boxFromTo(b, {-w - t, 0, back}, {w + t, 1.5f, back + t}, kWallWhite);
    boxFromTo(b, {-w - t, 4.5f, back}, {w + t, h, back + t}, kWallWhite);
    boxFromTo(b, {-w - t, 1.5f, back}, {-2.5f, 4.5f, back + t}, kWallWhite);
    boxFromTo(b, {2.5f, 1.5f, back}, {w + t, 4.5f, back + t}, kWallWhite);
    for (float x : {-1.25f, 0.0f, 1.25f}) {
        boxFromTo(b, {x - 0.06f, 1.5f, back + 0.1f}, {x + 0.06f, 4.5f, back + 0.2f}, kIron);
    }
    boxFromTo(b, {-2.5f, 2.94f, back + 0.1f}, {2.5f, 3.06f, back + 0.2f}, kIron);

    // Ściana -x (czerwona) - pełna.
    boxFromTo(b, {-w - t, 0, front}, {-w, h, back}, kWallRed);

    // Ściana +x (zielona) ze szczelinami 0,4 m szerokości, y [1, 5].
    boxFromTo(b, {w, 0, front}, {w + t, 1.0f, back}, kWallGreen);
    boxFromTo(b, {w, 5.0f, front}, {w + t, h, back}, kWallGreen);
    const float slits[] = {-3.5f, -1.5f, 0.5f, 2.5f, 4.5f};
    float z = front;
    for (float s : slits) {
        boxFromTo(b, {w, 1.0f, z}, {w + t, 5.0f, s - 0.2f}, kWallGreen);
        z = s + 0.2f;
    }
    boxFromTo(b, {w, 1.0f, z}, {w + t, 5.0f, back}, kWallGreen);

    // Sufit ze świetlikiem x [-1.5, 1.5], z [0.5, 3.5] i dwiema belkami w poprzek otworu.
    boxFromTo(b, {-w - t, h, front}, {w + t, h + t, 0.5f}, kWallWhite);
    boxFromTo(b, {-w - t, h, 3.5f}, {w + t, h + t, back + t}, kWallWhite);
    boxFromTo(b, {-w - t, h, 0.5f}, {-1.5f, h + t, 3.5f}, kWallWhite);
    boxFromTo(b, {1.5f, h, 0.5f}, {w + t, h + t, 3.5f}, kWallWhite);
    for (float x : {-0.5f, 0.5f}) boxFromTo(b, {x - 0.08f, h, 0.5f}, {x + 0.08f, h + t, 3.5f}, kWood);

    // Nadproże nad otwartym przodem.
    boxFromTo(b, {-w - t, h - 0.6f, front - t}, {w + t, h + t, front}, kWallWhite);
    return b.build();
}

// Kolumna z tokarki (lathe): profil {promień, wysokość} od dołu - cokół, wklęsłe przejście, smukły trzon, głowica.
// Gładkie normalne trzonu dają miękkie przejście światła, ostre załamania cokołu - wyraźne krawędzie cieni.
MeshData buildColumn(float height) {
    MeshBuilder b;
    b.lathe({{0.0f, 0.0f}, {0.55f, 0.0f}, {0.55f, 0.25f}, {0.42f, 0.32f}, {0.34f, 0.45f}, {0.30f, height - 0.5f},
             {0.36f, height - 0.35f}, {0.50f, height - 0.2f}, {0.50f, height}, {0.0f, height}},
            32, kStone);
    return b.build();
}

// Łuk półkolisty z 14 kamieni (klińców) między dwiema kolumnami - każdy klin to graniastosłup wycięty z pierścienia.
// Środek półkola w (0, springY), łuk leży w płaszczyźnie XY i ma głębokość `depth` wzdłuż Z.
MeshData buildArch(float springY, float inner, float outer, float depth) {
    constexpr int kStones = 14;
    MeshBuilder b;
    for (int i = 0; i < kStones; ++i) {
        const float a0 = PI * static_cast<float>(i) / kStones;
        const float a1 = PI * static_cast<float>(i + 1) / kStones;
        auto at = [&](float r, float a) { return Vec3{std::cos(a) * r, springY + std::sin(a) * r, -depth * 0.5f}; };
        prism(b, {at(inner, a0), at(outer, a0), at(outer, a1), at(inner, a1)}, {0, 0, depth}, kStone);
    }
    return b.build();
}

// Kręte schody wokół słupa: 15 klinowych stopni po 24 stopnie obrotu i 0,3 m wzniosu. Każdy stopień rzuca
// wąski, klinowy cień na stopień poniżej - widać na nich, jak cień "owija się" wokół osi.
MeshData buildSpiralStairs() {
    constexpr int kSteps = 15;
    constexpr float kRise = 0.3f, kInner = 0.25f, kOuter = 1.8f, kThickness = 0.12f;
    const float stepAngle = 24.0f * PI / 180.0f;
    MeshBuilder b;
    b.cylinder({0, 0, 0}, kInner, kRoomHeight, 16, kStone);
    for (int i = 0; i < kSteps; ++i) {
        const float a0 = stepAngle * static_cast<float>(i);
        const float a1 = a0 + stepAngle;
        const float y = kRise * static_cast<float>(i + 1) - kThickness;
        auto at = [&](float r, float a) { return Vec3{std::cos(a) * r, y, std::sin(a) * r}; };
        prism(b, {at(kInner, a0), at(kOuter, a0), at(kOuter, a1), at(kInner, a1)}, {0, kThickness, 0}, kWood);
        // Tralka (pionowy pręt balustrady) na zewnętrznym końcu stopnia.
        const Vec3 post = at(kOuter - 0.1f, (a0 + a1) * 0.5f);
        b.cylinder({post.x, y + kThickness, post.z}, 0.03f, 0.9f, 6, kIron);
    }
    return b.build();
}

// Parawan z kratą (jak maszrabija): rama i siatka cienkich prętów w płaszczyźnie x = 0. Światło punktowe krążące
// obok rzuca przez nią na zieloną ścianę powiększony, ruchomy cień kratki.
MeshData buildLattice(float width, float height) {
    constexpr float kFrame = 0.12f, kBar = 0.05f;
    MeshBuilder b;
    const float hw = width * 0.5f;
    boxFromTo(b, {-kFrame, 0, -hw}, {kFrame, height, -hw + kFrame}, kWood);
    boxFromTo(b, {-kFrame, 0, hw - kFrame}, {kFrame, height, hw}, kWood);
    boxFromTo(b, {-kFrame, height - kFrame, -hw}, {kFrame, height, hw}, kWood);
    boxFromTo(b, {-kFrame, 0.4f, -hw}, {kFrame, 0.4f + kFrame, hw}, kWood);
    for (float z = -hw + 0.4f; z < hw - 0.2f; z += 0.4f) {
        boxFromTo(b, {-kBar * 0.5f, 0.4f, z - kBar * 0.5f}, {kBar * 0.5f, height, z + kBar * 0.5f}, kWood);
    }
    for (float y = 0.8f; y < height - 0.2f; y += 0.4f) {
        boxFromTo(b, {-kBar * 0.5f, y - kBar * 0.5f, -hw}, {kBar * 0.5f, y + kBar * 0.5f, hw}, kWood);
    }
    // Stopki, żeby parawan "stał", a nie wisiał w powietrzu.
    for (float z : {-hw + 0.06f, hw - 0.06f}) boxFromTo(b, {-0.35f, 0, z - 0.08f}, {0.35f, 0.08f, z + 0.08f}, kWood);
    return b.build();
}

// Wazon na postumencie: bryła obrotowa z wywiniętym brzegiem i wnętrzem (profil schodzi do środka - normalne
// wnętrza patrzą do osi), postument to zwykły prostopadłościan.
MeshData buildVase() {
    MeshBuilder b;
    boxFromTo(b, {-0.45f, 0, -0.45f}, {0.45f, 0.9f, 0.45f}, kWallWhite);
    b.lathe({{0.0f, 0.0f}, {0.25f, 0.0f}, {0.35f, 0.12f}, {0.46f, 0.42f}, {0.44f, 0.72f}, {0.26f, 1.0f}, {0.17f, 1.12f},
             {0.27f, 1.3f}, {0.22f, 1.3f}, {0.13f, 1.12f}, {0.0f, 1.0f}},
            40, {0.20f, 0.35f, 0.75f}, {0, 0.9f, 0});
    return b.build();
}

// Torus (pierścień) też z tokarki: profilem jest okrąg o promieniu r odsunięty o R od osi. Kierunek obiegu
// profilu (przeciwnie do zegara w płaszczyźnie promień-wysokość) ustala, że normalne patrzą na zewnątrz.
// W środku torusa leży kula - jej cień pada na wewnętrzną stronę pierścienia.
MeshData buildTorusWithSphere() {
    constexpr float R = 1.0f, r = 0.3f;
    constexpr int kProfile = 24;
    std::vector<std::array<float, 2>> profile;
    for (int i = 0; i <= kProfile; ++i) {
        const float a = -0.5f * PI + 2.0f * PI * static_cast<float>(i) / kProfile;
        profile.push_back({R + std::cos(a) * r, r + std::sin(a) * r});
    }
    MeshBuilder b;
    b.lathe(profile, 48, {0.80f, 0.55f, 0.15f}, {}, 50.0f);
    b.uvSphere({0, 0.55f, 0}, 0.55f, 32, 64, {0.75f, 0.75f, 0.78f});
    return b.build();
}

// "Wieża" w środku orbity światła punktowego: okrągły cokół, ostrosłup i kula na szczycie. Światło krąży
// wokół niej, więc jej cień obiega ściany jak wskazówka zegara słonecznego.
MeshData buildTower() {
    MeshBuilder b;
    b.cylinder({0, 0, 0}, 0.7f, 0.4f, 32, kStone);
    b.pyramid({0, 0.4f, 0}, 0.9f, 0.9f, 1.8f, {0.65f, 0.25f, 0.55f});
    b.uvSphere({0, 2.45f, 0}, 0.35f, 24, 48, {0.85f, 0.80f, 0.30f});
    return b.build();
}

// Duża kula w przedniej części pokoju - na zaokrągleniu widać miękkie przejście światła w cień (terminator).
// uvSphere, a nie sphere: sphere to bryła low-poly z płaskimi ściankami (każdy trójkąt ma własną normalną, więc
// światło układa się w "kafelki"), uvSphere ma wspólne wierzchołki i normalną od środka - cieniowanie jest gładkie.
MeshData buildBigSphere() {
    MeshBuilder b;
    b.uvSphere({0, 1.0f, 0}, 1.0f, 48, 96, {0.85f, 0.85f, 0.88f});
    return b.build();
}

// Stożek przy zielonej ścianie - jego cień od słońca wpadającego przez szczeliny jest ostrym klinem.
MeshData buildCone() {
    MeshBuilder b;
    b.cone({0, 0, 0}, 0.55f, 1.7f, 32, {0.25f, 0.55f, 0.75f});
    return b.build();
}

// Neonówka pod oknem: długa, cienka rurka. Świeci własnym światłem (materiał z emisją) - w zwykłym renderze tylko
// sama jest jasna, a przy oświetleniu RT (G) oświetla też podłogę i ścianę wokół siebie na różowo.
MeshData buildNeonTube() {
    MeshBuilder b;
    b.box({0, 0, 0}, {4.6f, 0.09f, 0.09f}, {1, 1, 1});
    return b.build();
}

// Lampa-kula na cienkim stojaku: stojak zwykły, kula osobną siatką, bo ma inny (świecący) materiał.
MeshData buildOrbStand() {
    MeshBuilder b;
    b.cylinder({0, 0, 0}, 0.3f, 0.06f, 24, kIron);
    b.cylinder({0, 0.06f, 0}, 0.04f, 1.0f, 8, kIron);
    return b.build();
}

// Kula lampy (gładka uvSphere) - dostaje świecący materiał "room_orb".
MeshData buildOrb() {
    MeshBuilder b;
    b.uvSphere({0, 0, 0}, 0.28f, 24, 48, {1, 1, 1});
    return b.build();
}

// Wstawia encję z siatką `mesh` w miejscu `position` (obrót wokół osi Y w stopniach). Nazwy encji muszą być
// unikalne, a ta sama siatka bywa użyta kilka razy (kolumny) - stąd numer w nazwie.
void place(Scene* scene, MaterialHandle material, const char* mesh, const Vec3& position, float yawDegrees = 0.0f) {
    static int counter = 0;
    Entity* e = scene->createEntity(std::string(mesh) + "_" + std::to_string(counter++));
    e->addComponent<MeshComponent>(mesh)->materialHandle = material;
    e->transform().position = position;
    e->transform().rotation.y = yawDegrees;
}

} // namespace

void loadRoomMeshes(MeshManager* meshes) {
    meshes->loadMesh("ground", MeshBuilder::makeBox({60.0f, 0.2f, 60.0f}, kGround));
    meshes->loadMesh("room_floor", buildFloor());
    meshes->loadMesh("room_shell", buildShell());
    meshes->loadMesh("column", buildColumn(2.6f));
    meshes->loadMesh("arch", buildArch(2.6f, 2.15f, 2.95f, 0.7f));
    meshes->loadMesh("spiral_stairs", buildSpiralStairs());
    meshes->loadMesh("lattice", buildLattice(3.0f, 2.8f));
    meshes->loadMesh("vase", buildVase());
    meshes->loadMesh("torus", buildTorusWithSphere());
    meshes->loadMesh("tower", buildTower());
    meshes->loadMesh("big_sphere", buildBigSphere());
    meshes->loadMesh("cone", buildCone());
    meshes->loadMesh("neon_tube", buildNeonTube());
    meshes->loadMesh("orb_stand", buildOrbStand());
    meshes->loadMesh("orb", buildOrb());
}

RoomMaterials createRoomMaterials(MaterialManager* materials) {
    RoomMaterials m;
    // Kolor bierze się z wierzchołków (kolor materiału zostaje biały) - materiały różnią się tylko powierzchnią.
    auto add = [&](const char* name, auto setup) {
        Material mat;
        mat.name = name;
        setup(mat);
        return materials->add(mat);
    };
    m.matte = add("room_matte", [](Material&) {});
    // Lśniąca posadzka (polerowany kamień): chropowatość 0,06 - z odbiciami RT (T) widać w niej kolumny, bryły
    // i świecące lampy; bez nich odbija tylko mapę nieba (IBL) i robi się mleczna. Bez lakieru (clearcoat) - jego
    // odbicie zostaje przy mapie nieba.
    m.polishedFloor = add("room_polished_floor", [](Material& mat) { mat.roughnessFactor = 0.06f; });
    // Metal: kolor wierzchołków staje się kolorem odbicia (metal nie ma rozproszonego światła).
    m.metal = add("room_metal", [](Material& mat) {
        mat.metallicFactor = 1.0f;
        mat.roughnessFactor = 0.3f;
    });
    m.gold = add("room_gold", [](Material& mat) {
        mat.metallicFactor = 1.0f;
        mat.roughnessFactor = 0.4f;
    });
    // Lakier: matowy kolor pod gładką, bezbarwną warstwą (jak lakierowane drewno) - ostry odblask na miękkim kolorze.
    m.lacquer = add("room_lacquer", [](Material& mat) {
        mat.roughnessFactor = 0.6f;
        mat.clearcoat = 1.0f;
        mat.clearcoatRoughness = 0.05f;
    });
    // Świecące (emisja > 1 - jaśniejsze od bieli sceny, łapie je też bloom). Światłem dla otoczenia stają się
    // dopiero przy oświetleniu RT: promień GI, który trafi w świecącą powierzchnię, przynosi jej barwę.
    m.neon = add("room_neon", [](Material& mat) {
        mat.emissionColor = {1.0f, 0.15f, 0.55f, 1.0f};
        mat.emissionStrength = 14.0f;
    });
    m.orb = add("room_orb", [](Material& mat) {
        mat.emissionColor = {0.2f, 0.75f, 1.0f, 1.0f};
        mat.emissionStrength = 14.0f;
    });
    return m;
}

void createRoom(Scene* scene, const RoomMaterials& m) {
    // Grunt na zewnątrz leży odrobinę niżej niż podłoga pokoju - inaczej obie powierzchnie migotałyby (z-fighting).
    place(scene, m.matte, "ground", {0, -0.13f, 0});
    place(scene, m.polishedFloor, "room_floor", {0, 0, 0});
    place(scene, m.matte, "room_shell", {0, 0, 0});
    // Portal: dwie kolumny z łukiem - przez niego kamera patrzy w głąb pokoju.
    place(scene, m.matte, "column", {-2.55f, 0, -1.5f});
    place(scene, m.matte, "column", {2.55f, 0, -1.5f});
    place(scene, m.matte, "arch", {0, 0, -1.5f});
    place(scene, m.matte, "spiral_stairs", {-4.8f, 0, 4.8f});
    place(scene, m.matte, "lattice", {3.9f, 0, 3.0f});
    place(scene, m.lacquer, "vase", {-3.6f, 0, 0.9f}, 30.0f);
    place(scene, m.gold, "torus", {4.0f, 0, -3.3f});
    place(scene, m.lacquer, "tower", {kPointOrbitCenter.x, 0, kPointOrbitCenter.z}, 15.0f);
    place(scene, m.metal, "big_sphere", {-4.2f, 0, -3.2f});
    place(scene, m.matte, "cone", {5.6f, 0, -1.8f});
    // Neonówka pod oknem (tuż przy tylnej ścianie) i lampa-kula przy zielonej ścianie.
    place(scene, m.neon, "neon_tube", {0, 1.15f, kRoomBackZ - 0.1f});
    place(scene, m.matte, "orb_stand", {5.8f, 0, 0.8f});
    place(scene, m.orb, "orb", {5.8f, 1.34f, 0.8f});
}

} // namespace shadows07
