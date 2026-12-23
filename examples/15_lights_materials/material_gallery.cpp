#include "material_gallery.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "camera/camera_component.h"
#include "camera/camera_picking.h"
#include "app/engine.h"
#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "core/noise.h"
#include "render/material_system.h"
#include "render/renderer.h"
#include "scene/scene.h"

using namespace engine3d;

namespace {

constexpr int kTextureSize = 256;      // tekstury proceduralne 256 x 256
constexpr float kSphereRadius = 1.4f;
constexpr float kSpacing = 4.6f;       // odstęp kul w rzędzie
constexpr float kRowSpacing = 7.5f;    // odstęp rzędów (miejsce na napisy)
constexpr int kRows = 9;               // rzędy kul; ściana stoi za ostatnim
constexpr float kCubeSize = 2.4f;      // kostki w rzędzie paralaksy

using Rgba = std::array<float, 4>;
// Kolor piksela (0..1) w punkcie tekstury (u, v) z zakresu 0..1.
using PixelFn = std::function<Rgba(float u, float v)>;

// Wspólne dane kroków budowy galerii.
struct GalleryContext {
    Renderer* renderer;
    MaterialManager* materials;
    MeshManager* meshes;
    Scene* scene;
    std::vector<GalleryLabel> labels;
    int count = 0;
};

// Tekstura liczona w kodzie: funkcja zwraca kolor dla każdego piksela (wartości 0..1 zamieniane na bajty).
TextureHandle makeTexture(Renderer* renderer, const std::string& name, const PixelFn& pixel) {
    std::vector<uint8_t> data(static_cast<size_t>(kTextureSize) * kTextureSize * 4);
    for (int y = 0; y < kTextureSize; ++y) {
        for (int x = 0; x < kTextureSize; ++x) {
            const Rgba c = pixel((x + 0.5f) / kTextureSize, (y + 0.5f) / kTextureSize);
            for (int k = 0; k < 4; ++k) {
                data[(static_cast<size_t>(y) * kTextureSize + x) * 4 + k] =
                    static_cast<uint8_t>(std::clamp(c[k], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
        }
    }
    return renderer->loadTextureFromRgba8(name, std::move(data), kTextureSize, kTextureSize);
}

// Mapa normalnych z mapy wysokości: nachylenie = różnica wysokości sąsiednich punktów (różnice skończone).
// Kodowanie jak w plikach map normalnych: składowe -1..1 zapisane jako 0..1, niebieski (z) - "w górę" od powierzchni.
TextureHandle makeNormalMap(Renderer* renderer, const std::string& name, const std::function<float(float, float)>& height,
                            float strength) {
    const float e = 1.0f / kTextureSize;
    return makeTexture(renderer, name, [&](float u, float v) -> Rgba {
        const float dx = (height(u + e, v) - height(u - e, v)) * strength;
        const float dy = (height(u, v + e) - height(u, v - e)) * strength;
        const Vec3 n = normalize(Vec3{-dx, -dy, 1.0f});
        return {n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, 1.0f};
    });
}

// Szachownica n x n pól (true dla "ciemnego" pola).
bool checker(float u, float v, int n) {
    return ((static_cast<int>(std::floor(u * n)) + static_cast<int>(std::floor(v * n))) & 1) != 0;
}

// Wysokość "blachy z nitami": 4 x 4 półkule na płaskiej płycie, z rowkami między płytami.
float rivetHeight(float u, float v) {
    const float cu = u * 4.0f - std::floor(u * 4.0f) - 0.5f;
    const float cv = v * 4.0f - std::floor(v * 4.0f) - 0.5f;
    const float r = std::sqrt(cu * cu + cv * cv);
    const float rivet = r < 0.22f ? std::sqrt(0.22f * 0.22f - r * r) / 0.22f : 0.0f;
    const float groove = std::min(std::abs(cu), std::abs(cv)) > 0.46f ? -0.6f : 0.0f;
    return rivet + groove;
}

// Kolor cegieł: przesunięte rzędy, jaśniejsza zaprawa, lekka zmienność koloru cegieł.
Rgba brickColor(float u, float v) {
    const float rows = 8.0f, cols = 4.0f;
    const float row = std::floor(v * rows);
    const float shifted = u * cols + (static_cast<int>(row) & 1 ? 0.5f : 0.0f);
    const float fu = shifted - std::floor(shifted), fv = v * rows - row;
    if (fu < 0.06f || fv < 0.1f) return {0.75f, 0.72f, 0.66f, 1.0f};   // zaprawa
    const float tone = 0.85f + 0.15f * std::sin(std::floor(shifted) * 12.9898f + row * 78.233f);
    return {0.62f * tone, 0.24f * tone, 0.16f * tone, 1.0f};
}

// Wysokość cegieł (ten sam układ co brickColor): zaprawa = 0 (dno), cegła = 1 z fazowanymi brzegami - paralaksa
// pokazuje wtedy cegły wystające z zaprawy, a nie schodki.
float brickHeight(float u, float v) {
    const float rows = 8.0f, cols = 4.0f;
    const float row = std::floor(v * rows);
    const float shifted = u * cols + (static_cast<int>(row) & 1 ? 0.5f : 0.0f);
    const float fu = shifted - std::floor(shifted), fv = v * rows - row;
    // Odległość od zaprawy w jednostkach "ułamka cegły": brzegi cegły opadają łagodnie na szerokości 0.06.
    const float edge = std::min({fu - 0.06f, 1.0f - fu, (fv - 0.1f) * 0.5f, (1.0f - fv) * 0.5f});
    return std::clamp(edge / 0.06f, 0.0f, 1.0f);
}

// Wynik szumu komórkowego: f1/f2 - odległość do najbliższego i drugiego punktu, id - który punkt jest najbliżej.
struct CobbleSample {
    float f1, f2;
    int id;
};

// Bruk: szum komórkowy 2D na siatce cells x cells, zawinięty na brzegach (tekstura się kafelkuje). Każda komórka
// ma jeden losowy punkt, a kamień to obszar najbliższy temu punktowi.
CobbleSample cobbleCells(float u, float v, int cells) {
    const float x = u * cells, y = v * cells;
    const int cx = static_cast<int>(std::floor(x)), cy = static_cast<int>(std::floor(y));
    CobbleSample r{1e9f, 1e9f, 0};
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            // Komórka z zawinięciem: indeks modulo cells, ale położenie punktu w ciągłych współrzędnych.
            const int ix = ((cx + dx) % cells + cells) % cells, iy = ((cy + dy) % cells + cells) % cells;
            const float px = cx + dx + 0.15f + 0.7f * static_cast<float>(noise::random01(ix, iy, 1, 7));
            const float py = cy + dy + 0.15f + 0.7f * static_cast<float>(noise::random01(ix, iy, 2, 7));
            const float d = std::sqrt((x - px) * (x - px) + (y - py) * (y - py));
            if (d < r.f1) {
                r.f2 = r.f1;
                r.f1 = d;
                r.id = iy * cells + ix;
            } else if (d < r.f2) {
                r.f2 = d;
            }
        }
    }
    return r;
}

// Wysokość kamienia bruku: f2 - f1 = odległość od granicy z sąsiednim kamieniem; zaokrąglona kopuła, fuga na dnie.
float cobbleHeight(float u, float v) {
    const CobbleSample c = cobbleCells(u, v, 6);
    const float t = std::clamp((c.f2 - c.f1) / 0.35f, 0.0f, 1.0f);
    return std::sqrt(t * (2.0f - t));   // ćwiartka okręgu: stromy brzeg, płaski wierzch
}

// Płytki: 4 x 4 kwadraty z szerokimi, głębokimi fugami - dobrze widać zasłanianie (wierzch płytki zakrywa fugę).
float tileHeight(float u, float v) {
    const float fu = u * 4.0f - std::floor(u * 4.0f), fv = v * 4.0f - std::floor(v * 4.0f);
    const float edge = std::min({fu, 1.0f - fu, fv, 1.0f - fv});
    return std::clamp((edge - 0.08f) / 0.03f, 0.0f, 1.0f);
}

// Kula z materiałem i napisem; pozycja w siatce galerii: rząd (0 - najbliżej kamery) i kolumna.
Entity* addSphere(GalleryContext& ctx, const Vec3& origin, int row, int column, int columns, const std::string& mesh,
                  const Material& material, const std::string& title, const std::string& detail, bool castShadows = true) {
    const float x = (static_cast<float>(column) - (columns - 1) * 0.5f) * kSpacing;
    const Vec3 center = origin + Vec3{x, kSphereRadius + 0.1f, -row * kRowSpacing};
    Entity* e = ctx.scene->createEntity("gallery_sphere_" + std::to_string(ctx.count++));
    auto* mc = e->addComponent<MeshComponent>(mesh);
    mc->materialHandle = ctx.materials->add(material);
    mc->castShadows = castShadows;
    e->transform().position = center;
    ctx.labels.push_back({center + Vec3{0.0f, kSphereRadius + 1.0f, 0.0f}, title, detail});
    return e;
}

// Płyta w płaszczyźnie XY (normalna +Z, środek w 0,0) z kratą cellsX x cellsY i wspólnymi wierzchołkami - do
// przemieszczenia z teselacją (rozłączne ściany rozjechałyby się na krawędziach). UV: metersPerRepeat metrów na
// jedno powtórzenie tekstury, v rośnie w dół (góra płyty = v 0).
MeshData makePanel(float width, float height, int cellsX, int cellsY, float metersPerRepeat) {
    MeshData m;
    for (int y = 0; y <= cellsY; ++y) {
        for (int x = 0; x <= cellsX; ++x) {
            const float px = (static_cast<float>(x) / cellsX - 0.5f) * width;
            const float py = (0.5f - static_cast<float>(y) / cellsY) * height;
            m.vertices.push_back({{px, py, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f},
                                  {(px + width * 0.5f) / metersPerRepeat, (height * 0.5f - py) / metersPerRepeat}});
        }
    }
    const uint32_t row = static_cast<uint32_t>(cellsX + 1);
    for (int y = 0; y < cellsY; ++y) {
        for (int x = 0; x < cellsX; ++x) {
            const uint32_t a = y * row + x, b = a + 1, c = a + row, d = c + 1;
            // Przeciwnie do ruchu wskazówek zegara patrząc od +Z (przód): dół-lewy, dół-prawy, góra-prawy...
            m.indices.insert(m.indices.end(), {c, d, b, b, a, c});
        }
    }
    return m;
}

// Siatki: gładka kula z UV, kula z kolorami wierzchołków (tęcza z kierunku normalnej) i kula low-poly.
// loadDetailedMesh: gładka kula ma 9216 trójkątów, a w mapach cieni wystarcza jej kilkaset.
void createGalleryMeshes(MeshManager* meshes) {
    meshes->loadDetailedMesh("gallery_sphere", MeshBuilder().uvSphere({}, kSphereRadius, 48, 96, {1, 1, 1}).build());

    MeshData rainbow = MeshBuilder().uvSphere({}, kSphereRadius, 48, 96, {1, 1, 1}).build();
    for (Vertex& v : rainbow.vertices) {
        // Kolor z normalnej (składowe -1..1 -> 0..1): każdy kierunek ma inny kolor, GPU interpoluje go między wierzchołkami.
        v.color = {v.normal[0] * 0.5f + 0.5f, v.normal[1] * 0.5f + 0.5f, v.normal[2] * 0.5f + 0.5f};
    }
    meshes->loadDetailedMesh("gallery_sphere_rainbow", rainbow);

    // MeshBuilder::sphere: każdy trójkąt ma własną normalną - ściany widać jak w modelach low-poly.
    // Kostka do paralaksy: UV z położenia (setUvScale), dwa powtórzenia tekstury na ścianę, granice wzoru na krawędziach.
    meshes->loadMesh("gallery_cube",
                     MeshBuilder().setUvScale(kCubeSize * 0.5f).box({}, {kCubeSize, kCubeSize, kCubeSize}, {1, 1, 1}).build());

    // Pokrywka garnka (bryła obrotowa): UV x - wokół osi, y - wzdłuż profilu od brzegu do gałki.
    meshes->loadMesh("gallery_lid", MeshBuilder()
                                        .lathe({{1.5f, 0.0f}, {1.5f, 0.08f}, {1.3f, 0.3f}, {0.9f, 0.55f}, {0.45f, 0.68f},
                                                {0.18f, 0.71f}, {0.18f, 0.9f}, {0.32f, 0.95f}, {0.3f, 1.05f}, {0.0f, 1.07f}},
                                               96, {1, 1, 1})
                                        .build());

    // Rzadka kula do przemieszczenia: szczegóły dodaje teselacja na GPU, a każdy trójkąt siatki bazowej kosztuje
    // w każdej kaskadzie cieni (48 x 96 dawało 9216 trójkątów na kulę i +0,4 ms cieni). Gładki obrys mimo
    // 32 segmentów - teselacja Phonga (shared/object/displacement.slang).
    meshes->loadMesh("gallery_sphere_coarse", MeshBuilder().uvSphere({}, kSphereRadius, 16, 32, {1, 1, 1}).build());

    // Płyty z kratą (wspólne wierzchołki - przemieszczenie nie rozrywa siatki): mur i płyta bruku.
    meshes->loadMesh("gallery_panel", makePanel(3.6f, 3.0f, 8, 6, 1.8f));
    meshes->loadMesh("gallery_slab", makePanel(3.6f, 3.6f, 8, 8, 1.8f));

    meshes->loadMesh("gallery_sphere_flat", MeshBuilder().sphere({}, kSphereRadius, 8, 12, {0.35f, 0.75f, 0.45f}).build());
}

// Ściana za galerią w kolorowe pasy i kratkę - przez szkło widać, jak obraz się załamuje i rozmywa.
void createBackdrop(GalleryContext& ctx, const Vec3& origin) {
    const TextureHandle tex = makeTexture(ctx.renderer, "gallery_backdrop", [](float u, float v) -> Rgba {
        const float hue = u * 6.0f;   // pasy w kolorach tęczy wzdłuż ściany
        const Rgba band = {std::clamp(std::abs(hue - 3.0f) - 1.0f, 0.0f, 1.0f),
                           std::clamp(2.0f - std::abs(hue - 2.0f), 0.0f, 1.0f),
                           std::clamp(2.0f - std::abs(hue - 4.0f), 0.0f, 1.0f), 1.0f};
        const float k = checker(u * 4.0f, v, 8) ? 0.25f : 1.0f;
        return {band[0] * k, band[1] * k, band[2] * k, 1.0f};
    });
    Material wall;
    wall.name = "gallery_backdrop";
    wall.textureHandle = tex;
    wall.roughnessFactor = 0.9f;
    MeshBuilder b;
    b.box({}, {8 * kSpacing + 6.0f, 7.0f, 0.4f}, {1, 1, 1});
    ctx.meshes->loadMesh("gallery_backdrop", b.build());
    Entity* e = ctx.scene->createEntity("gallery_backdrop");
    e->addComponent<MeshComponent>("gallery_backdrop")->materialHandle = ctx.materials->add(wall);
    e->transform().position = origin + Vec3{0.0f, 3.5f, -static_cast<float>(kRows) * kRowSpacing + 1.5f};
}

// Rząd 0 (najbliżej): szkło i przezroczystość.
void addGlassRow(GalleryContext& ctx, const Vec3& origin) {
    // Szkło: materiał przezroczysty (blendMode) z transmission > 0 - shader czyta kopię sceny za kulą
    // (shared/material/glass.slang), załamuje ją wg ior i rozmywa wg roughnessFactor.
    auto glass = [](const char* name, float roughness, float ior, float strength, Rgba tint, float transmission = 1.0f) {
        Material m;
        m.name = name;
        m.blendMode = BlendMode::Alpha;
        m.depthWrite = false;
        m.color = tint;
        m.roughnessFactor = roughness;
        m.transmission = transmission;
        m.ior = ior;
        m.refractionStrength = strength;
        return m;
    };
    const int n = 8;
    addSphere(ctx, origin, 0, 0, n, "gallery_sphere", glass("gal_glass", 0.02f, 1.5f, 1.6f, {1, 1, 1, 1}),
              "Szkło", "przepuszczalność 1, IOR 1.5", false);
    addSphere(ctx, origin, 0, 1, n, "gallery_sphere", glass("gal_frosted", 0.55f, 1.5f, 1.6f, {1, 1, 1, 1}),
              "Szkło matowe", "chropowatość 0.55 = rozmycie", false);
    addSphere(ctx, origin, 0, 2, n, "gallery_sphere", glass("gal_tinted", 0.05f, 1.5f, 1.6f, {0.35f, 0.85f, 0.45f, 1}),
              "Szkło barwione", "kolor barwi światło", false);
    addSphere(ctx, origin, 0, 3, n, "gallery_sphere", glass("gal_milky", 0.35f, 1.5f, 1.2f, {0.95f, 0.95f, 1.0f, 1}, 0.55f),
              "Szkło mleczne", "przepuszczalność 0.55", false);
    addSphere(ctx, origin, 0, 4, n, "gallery_sphere", glass("gal_diamond", 0.0f, 2.42f, 2.6f, {1, 1, 1, 1}),
              "Diament", "IOR 2.42 - silne załamanie", false);

    Material alpha;
    alpha.name = "gal_alpha";
    alpha.blendMode = BlendMode::Alpha;
    alpha.depthWrite = false;
    alpha.alphaCutoff = 0.0f;
    alpha.color = {0.9f, 0.3f, 0.2f, 0.4f};
    alpha.roughnessFactor = 0.3f;
    addSphere(ctx, origin, 0, 5, n, "gallery_sphere", alpha, "Półprzezroczysta", "mieszanie alfa 0.4, bez załamania");

    // Wycinanie alfa: piksele tekstury o alfie poniżej progu są odrzucane - dziury z ostrą krawędzią
    // (liście, siatki, ogrodzenia). Materiał dwustronny - przez dziury widać wnętrze kuli.
    Material cutout;
    cutout.name = "gal_cutout";
    cutout.textureHandle = makeTexture(ctx.renderer, "gal_cutout_tex", [](float u, float v) -> Rgba {
        const float cu = u * 8.0f - std::floor(u * 8.0f) - 0.5f, cv = v * 6.0f - std::floor(v * 6.0f) - 0.5f;
        const bool hole = cu * cu + cv * cv < 0.12f;
        return {0.9f, 0.75f, 0.3f, hole ? 0.0f : 1.0f};
    });
    cutout.alphaCutoff = 0.5f;
    cutout.cullMode = CullMode::Disabled;
    cutout.metallicFactor = 1.0f;
    cutout.roughnessFactor = 0.35f;
    addSphere(ctx, origin, 0, 6, n, "gallery_sphere", cutout, "Wycinanie alfa", "próg 0.5, dwustronna");

    // Hologram: mieszanie dodające - kolor dodaje się do tła (nic nie zasłania, jasne miejsca tylko rozjaśnia).
    Material holo;
    holo.name = "gal_holo";
    holo.blendMode = BlendMode::Additive;
    holo.depthWrite = false;
    holo.alphaCutoff = 0.0f;
    holo.textureHandle = makeTexture(ctx.renderer, "gal_holo_tex", [](float, float v) -> Rgba {
        const float line = std::pow(0.5f + 0.5f * std::cos(v * 6.2831853f * 24.0f), 6.0f);
        return {0.2f, 0.7f, 1.0f, 0.15f + 0.85f * line};
    });
    holo.emissionColor = {0.05f, 0.25f, 0.4f, 1.0f};
    addSphere(ctx, origin, 0, 7, n, "gallery_sphere", holo, "Hologram", "mieszanie dodające", false);
}

// Rząd 1: PBR bez tekstur - te same kule, różne metaliczność, chropowatość, kolor i emisja.
void addPbrRow(GalleryContext& ctx, const Vec3& origin) {
    auto pbr = [](const char* name, Rgba color, float metallic, float roughness) {
        Material m;
        m.name = name;
        m.color = color;
        m.metallicFactor = metallic;
        m.roughnessFactor = roughness;
        return m;
    };
    const int n = 9;
    addSphere(ctx, origin, 1, 0, n, "gallery_sphere", pbr("gal_matte", {0.8f, 0.8f, 0.78f, 1}, 0.0f, 1.0f),
              "Matowa", "chropowatość 1");
    addSphere(ctx, origin, 1, 1, n, "gallery_sphere", pbr("gal_plastic", {0.8f, 0.05f, 0.05f, 1}, 0.0f, 0.12f),
              "Plastik błyszczący", "chropowatość 0.12");
    addSphere(ctx, origin, 1, 2, n, "gallery_sphere", pbr("gal_chrome", {0.95f, 0.95f, 0.95f, 1}, 1.0f, 0.03f),
              "Chrom", "metal 1, chropowatość 0.03");
    addSphere(ctx, origin, 1, 3, n, "gallery_sphere", pbr("gal_gold", {1.0f, 0.76f, 0.33f, 1}, 1.0f, 0.2f),
              "Złoto", "metal 1, chropowatość 0.2");
    addSphere(ctx, origin, 1, 4, n, "gallery_sphere", pbr("gal_copper", {0.95f, 0.55f, 0.4f, 1}, 1.0f, 0.4f),
              "Miedź", "metal 1, chropowatość 0.4");
    addSphere(ctx, origin, 1, 5, n, "gallery_sphere", pbr("gal_rough_metal", {0.6f, 0.6f, 0.62f, 1}, 1.0f, 0.8f),
              "Metal chropowaty", "metal 1, chropowatość 0.8");

    // Świecenie: emissionColor * emissionStrength jest dodawane do światła - jasność > 1 łapie bloom (poświata).
    Material glow = pbr("gal_glow", {0.1f, 0.1f, 0.1f, 1}, 0.0f, 0.5f);
    glow.emissionColor = {1.0f, 0.45f, 0.1f, 1.0f};
    glow.emissionStrength = 4.0f;
    addSphere(ctx, origin, 1, 6, n, "gallery_sphere", glow, "Świecąca", "emisja x4 (bloom)");

    addSphere(ctx, origin, 1, 7, n, "gallery_sphere_rainbow", pbr("gal_vertex", {1, 1, 1, 1}, 0.0f, 0.5f),
              "Kolor wierzchołków", "kolor z siatki, bez tekstury");

    // Lakier metalik (jak karoseria ToyCar): matowa farba metaliczna pod cienką, gładką warstwą lakieru -
    // szeroki, miękki odblask farby i na nim ostry błysk słońca z lakieru.
    Material paint = pbr("gal_clearcoat", {0.55f, 0.04f, 0.06f, 1}, 0.7f, 0.5f);
    paint.clearcoat = 1.0f;
    paint.clearcoatRoughness = 0.03f;
    addSphere(ctx, origin, 1, 8, n, "gallery_sphere", paint, "Lakier metalik", "farba metal 0.7 + lakier (clearcoat 1)");
}

// Rząd 2: tekstury i sposoby ich nakładania.
void addMappingRow(GalleryContext& ctx, const Vec3& origin) {
    // Tekstura testowa UV: szachownica + kolor z położenia (u - czerwony, v - zielony) - widać, jak UV owija kulę.
    const TextureHandle uvTest = makeTexture(ctx.renderer, "gal_uv_test", [](float u, float v) -> Rgba {
        const float k = checker(u, v, 8) ? 0.55f : 1.0f;
        return {u * k, v * k, (1.0f - u) * 0.6f * k + 0.2f, 1.0f};
    });
    const int n = 8;

    Material uv;
    uv.name = "gal_uv";
    uv.textureHandle = uvTest;
    uv.roughnessFactor = 0.6f;
    addSphere(ctx, origin, 2, 0, n, "gallery_sphere", uv, "Tekstura (UV)", "u wokół, v z góry na dół");

    Material tiled = uv;
    tiled.name = "gal_uv_tiled";
    tiled.uvScale = {4.0f, 2.0f};
    addSphere(ctx, origin, 2, 1, n, "gallery_sphere", tiled, "Skala UV", "uvScale 4 x 2 (powtórzenia)");

    // Mapa normalnych: światło "widzi" nity i rowki, choć kula jest gładka (geometria się nie zmienia).
    Material normal;
    normal.name = "gal_normal";
    normal.color = {0.55f, 0.58f, 0.62f, 1.0f};
    normal.metallicFactor = 1.0f;
    normal.roughnessFactor = 0.35f;
    normal.normalMapHandle = makeNormalMap(ctx.renderer, "gal_rivets_n", rivetHeight, 6.0f);
    normal.bumpIntensity = 1.0f;
    normal.uvScale = {3.0f, 1.5f};
    addSphere(ctx, origin, 2, 2, n, "gallery_sphere", normal, "Mapa normalnych", "nity i rowki (bez geometrii)");

    // Mapa metaliczność/chropowatość (glTF ORM): G - chropowatość, B - metaliczność (shader mnoży je przez czynniki).
    Material roughMap;
    roughMap.name = "gal_rough_map";
    roughMap.color = {0.9f, 0.9f, 0.92f, 1.0f};
    roughMap.metallicFactor = 1.0f;
    roughMap.roughnessFactor = 1.0f;
    roughMap.metallicRoughnessTextureHandle = makeTexture(ctx.renderer, "gal_rough_orm", [](float u, float) -> Rgba {
        const bool smooth = static_cast<int>(std::floor(u * 12.0f)) % 2 == 0;
        return {1.0f, smooth ? 0.05f : 0.75f, 1.0f, 1.0f};
    });
    addSphere(ctx, origin, 2, 3, n, "gallery_sphere", roughMap, "Mapa chropowatości", "pasy gładkie / matowe");

    Material metalMap;
    metalMap.name = "gal_metal_map";
    metalMap.color = {0.95f, 0.7f, 0.3f, 1.0f};
    metalMap.metallicFactor = 1.0f;
    metalMap.roughnessFactor = 1.0f;
    metalMap.metallicRoughnessTextureHandle = makeTexture(ctx.renderer, "gal_metal_orm", [](float u, float v) -> Rgba {
        return {1.0f, 0.2f, checker(u, v, 8) ? 0.0f : 1.0f, 1.0f};
    });
    addSphere(ctx, origin, 2, 4, n, "gallery_sphere", metalMap, "Mapa metaliczności", "metal / farba w kratkę");

    // Mapa emisji: świecą tylko linie siatki (obwody), reszta to ciemny metal.
    Material emissiveMap;
    emissiveMap.name = "gal_emissive_map";
    emissiveMap.color = {0.08f, 0.08f, 0.1f, 1.0f};
    emissiveMap.metallicFactor = 1.0f;
    emissiveMap.roughnessFactor = 0.4f;
    emissiveMap.emissiveTextureHandle = makeTexture(ctx.renderer, "gal_emissive_tex", [](float u, float v) -> Rgba {
        const float fu = u * 12.0f - std::floor(u * 12.0f), fv = v * 8.0f - std::floor(v * 8.0f);
        const bool line = fu < 0.08f || fv < 0.1f;
        return line ? Rgba{0.1f, 0.9f, 1.0f, 1.0f} : Rgba{0.0f, 0.0f, 0.0f, 1.0f};
    });
    emissiveMap.emissionStrength = 3.0f;
    addSphere(ctx, origin, 2, 5, n, "gallery_sphere", emissiveMap, "Mapa emisji", "świecą linie tekstury, x3");

    // Mapowanie trójplanarne: cegły rzutowane z trzech osi świata (bez UV) - równe na całej kuli, także przy biegunach.
    Material triplanar;
    triplanar.name = "gal_triplanar";
    triplanar.textureHandle = makeTexture(ctx.renderer, "gal_brick", brickColor);
    triplanar.normalMapHandle = makeNormalMap(ctx.renderer, "gal_brick_n", [](float u, float v) {
        return brickColor(u, v)[0] > 0.7f ? 0.0f : 1.0f;   // zaprawa niżej niż cegły
    }, 3.0f);
    triplanar.bumpIntensity = 1.0f;
    triplanar.roughnessFactor = 0.9f;
    triplanar.triplanarScale = 1.6f;
    addSphere(ctx, origin, 2, 6, n, "gallery_sphere", triplanar, "Trójplanarne", "cegły z 3 osi, 1.6 m");

    Material flat;
    flat.name = "gal_flat";
    flat.roughnessFactor = 0.5f;
    addSphere(ctx, origin, 2, 7, n, "gallery_sphere_flat", flat, "Cieniowanie płaskie", "normalna ściany, low-poly");
}

// Mapa ORM (glTF): R - zasłonięcie (tu nieużywane - osobna mapa AO), G - chropowatość, B - metaliczność.
Rgba orm(float roughness, float metallic) {
    return {1.0f, roughness, metallic, 1.0f};
}

// Rząd 3: materiały z teksturami liczonymi z szumu - silnik bez zmian, różnią się tylko mapami i parametrami.
void addSurfacesRow(GalleryContext& ctx, const Vec3& origin) {
    const int n = 8;
    // fbmTiled: szum, który łączy się na brzegach tekstury - na kuli nie widać szwu w miejscu u = 0 / u = 1.
    const ValueNoise grain{11}, speckle{23}, rust{37}, puddle{41}, lava{53};

    // Drewno: słoje = paski wzdłuż v wygięte szumem; na wierzchu lakier (clearcoat) - połysk nad matowym drewnem.
    Material wood;
    wood.name = "gal_wood";
    wood.textureHandle = makeTexture(ctx.renderer, "gal_wood_tex", [&](float u, float v) -> Rgba {
        const float t = v * 10.0f + grain.fbmTiled(u, v, 4, 4) * 1.6f;
        const float ring = std::pow(0.5f + 0.5f * std::sin(t * 6.2831853f), 3.0f);
        const float fine = 0.9f + 0.1f * grain.fbmTiled(u * 4.0f, v, 64, 2);
        return {(0.55f - 0.25f * ring) * fine, (0.33f - 0.17f * ring) * fine, (0.17f - 0.1f * ring) * fine, 1.0f};
    });
    wood.roughnessFactor = 0.6f;
    wood.clearcoat = 1.0f;
    wood.clearcoatRoughness = 0.08f;
    addSphere(ctx, origin, 3, 0, n, "gallery_sphere", wood, "Drewno lakierowane", "słoje z szumu + lakier");

    // Granit: drobne plamki (progi szumu wysokiej częstotliwości) i lekko nierówna powierzchnia z mapy normalnych.
    auto graniteHeight = [&](float u, float v) { return speckle.fbmTiled(u, v, 32, 3); };
    Material granite;
    granite.name = "gal_granite";
    granite.textureHandle = makeTexture(ctx.renderer, "gal_granite_tex", [&](float u, float v) -> Rgba {
        const float s = speckle.fbmTiled(u, v, 64, 2);
        const float base = 0.55f + 0.1f * speckle.fbmTiled(u, v, 8, 3);
        if (s > 0.45f) return {0.12f, 0.11f, 0.11f, 1.0f};        // ciemne ziarna
        if (s < -0.5f) return {0.85f, 0.75f, 0.72f, 1.0f};        // jasny skaleń
        return {base, base * 0.95f, base * 0.93f, 1.0f};
    });
    granite.normalMapHandle = makeNormalMap(ctx.renderer, "gal_granite_n", graniteHeight, 1.5f);
    granite.roughnessFactor = 0.55f;
    addSphere(ctx, origin, 3, 1, n, "gallery_sphere", granite, "Granit", "plamki z szumu + mapa normalnych");

    // Ceramika szkliwiona: biel z niebieskim wzorem, bardzo gładka (szkliwo), niemetaliczna.
    Material ceramic;
    ceramic.name = "gal_ceramic";
    ceramic.textureHandle = makeTexture(ctx.renderer, "gal_ceramic_tex", [](float u, float v) -> Rgba {
        const float band = std::abs(std::sin(v * 3.14159f * 5.0f + std::sin(u * 6.2831853f * 6.0f) * 0.6f));
        const bool blue = band < 0.18f || (v > 0.45f && v < 0.55f && std::sin(u * 6.2831853f * 12.0f) > 0.3f);
        return blue ? Rgba{0.1f, 0.2f, 0.6f, 1.0f} : Rgba{0.93f, 0.93f, 0.9f, 1.0f};
    });
    ceramic.roughnessFactor = 0.06f;
    addSphere(ctx, origin, 3, 2, n, "gallery_sphere", ceramic, "Ceramika", "szkliwo: chropowatość 0.06");

    // Guma: ciemna, matowa, z rowkami bieżnika z mapy normalnych.
    Material rubber;
    rubber.name = "gal_rubber";
    rubber.color = {0.06f, 0.06f, 0.065f, 1.0f};
    rubber.roughnessFactor = 0.9f;
    rubber.normalMapHandle = makeNormalMap(ctx.renderer, "gal_rubber_n", [](float u, float v) {
        const float zig = std::abs(std::fmod(u * 24.0f + std::abs(std::fmod(v * 6.0f, 2.0f) - 1.0f), 1.0f) - 0.5f);
        return zig < 0.12f ? -1.0f : 0.0f;
    }, 4.0f);
    rubber.bumpIntensity = 1.0f;
    addSphere(ctx, origin, 3, 3, n, "gallery_sphere", rubber, "Guma", "chropowatość 0.9, bieżnik");

    // Rdza: maska z szumu decyduje o wszystkim naraz - kolor (stal / brąz), metaliczność (metal / tlenek)
    // i chropowatość (gładki / szorstki). Dobrze widać, po co jest mapa metaliczności.
    auto rustMask = [&](float u, float v) {
        const float m = rust.fbmTiled(u, v, 6, 5) + 0.15f;
        return std::clamp((m + 0.05f) * 6.0f, 0.0f, 1.0f);
    };
    Material rusty;
    rusty.name = "gal_rust";
    rusty.textureHandle = makeTexture(ctx.renderer, "gal_rust_tex", [&](float u, float v) -> Rgba {
        const float m = rustMask(u, v);
        const float var = 0.85f + 0.15f * rust.fbmTiled(u, v, 64, 2);
        return {(0.62f + (0.45f - 0.62f) * m) * var, (0.63f + (0.2f - 0.63f) * m) * var, (0.65f + (0.08f - 0.65f) * m) * var, 1.0f};
    });
    rusty.metallicRoughnessTextureHandle = makeTexture(ctx.renderer, "gal_rust_orm", [&](float u, float v) -> Rgba {
        const float m = rustMask(u, v);
        return orm(0.25f + 0.65f * m, 1.0f - m);
    });
    rusty.normalMapHandle = makeNormalMap(ctx.renderer, "gal_rust_n", rustMask, 0.6f);
    rusty.metallicFactor = 1.0f;
    rusty.roughnessFactor = 1.0f;
    addSphere(ctx, origin, 3, 4, n, "gallery_sphere", rusty, "Rdza", "maska: kolor + metal + chropowatość");

    // Mokre i suche: kałuże są ciemniejsze (woda wsiąka) i prawie gładkie (cienka warstwa wody odbija niebo).
    auto puddleMask = [&](float u, float v) {
        return std::clamp((puddle.fbmTiled(u, v, 4, 4) - 0.05f) * 8.0f, 0.0f, 1.0f);
    };
    Material wet;
    wet.name = "gal_wet";
    wet.textureHandle = makeTexture(ctx.renderer, "gal_wet_tex", [&](float u, float v) -> Rgba {
        const float k = 1.0f - 0.55f * puddleMask(u, v);
        const float s = 0.5f + 0.08f * puddle.fbmTiled(u, v, 32, 3);
        return {s * k, s * 0.92f * k, s * 0.85f * k, 1.0f};
    });
    wet.metallicRoughnessTextureHandle = makeTexture(ctx.renderer, "gal_wet_orm", [&](float u, float v) -> Rgba {
        return orm(0.9f - 0.85f * puddleMask(u, v), 0.0f);
    });
    wet.roughnessFactor = 1.0f;
    addSphere(ctx, origin, 3, 5, n, "gallery_sphere", wet, "Mokre i suche", "kałuże: ciemniej i gładko");

    // Mapa AO: płytki z rowkami - rowki przyciemniają tylko światło otoczenia (najlepiej widać w cieniu i w nocy).
    auto tileGroove = [](float u, float v) {
        const float fu = u * 8.0f - std::floor(u * 8.0f), fv = v * 6.0f - std::floor(v * 6.0f);
        const float d = std::min(std::min(fu, 1.0f - fu), std::min(fv, 1.0f - fv));   // odległość od fugi
        return std::clamp(d / 0.12f, 0.0f, 1.0f);
    };
    Material tiles;
    tiles.name = "gal_ao_tiles";
    tiles.color = {0.75f, 0.85f, 0.8f, 1.0f};
    tiles.roughnessFactor = 0.3f;
    tiles.normalMapHandle = makeNormalMap(ctx.renderer, "gal_tiles_n", tileGroove, 2.0f);
    tiles.bumpIntensity = 1.0f;
    tiles.occlusionTextureHandle = makeTexture(ctx.renderer, "gal_tiles_ao", [&](float u, float v) -> Rgba {
        const float ao = 0.15f + 0.85f * std::sqrt(tileGroove(u, v));
        return {ao, ao, ao, 1.0f};
    });
    addSphere(ctx, origin, 3, 6, n, "gallery_sphere", tiles, "Mapa AO", "fugi ciemniejsze w świetle otoczenia");

    // Lawa: ciemna skorupa, świecące szczeliny (mapa emisji) i powolne przesuwanie UV w czasie (uvScrollSpeed).
    auto crack = [&](float u, float v) { return 1.0f - std::clamp(std::abs(lava.fbmTiled(u, v, 4, 4)) * 9.0f, 0.0f, 1.0f); };
    Material lavaMat;
    lavaMat.name = "gal_lava";
    lavaMat.textureHandle = makeTexture(ctx.renderer, "gal_lava_tex", [&](float u, float v) -> Rgba {
        const float c = 0.08f + 0.05f * lava.fbmTiled(u, v, 32, 2);
        return {c, c * 0.8f, c * 0.7f, 1.0f};
    });
    lavaMat.emissiveTextureHandle = makeTexture(ctx.renderer, "gal_lava_em", [&](float u, float v) -> Rgba {
        const float k = crack(u, v);
        return {k, k * k * 0.45f, k * k * k * 0.1f, 1.0f};
    });
    lavaMat.emissionStrength = 4.0f;
    lavaMat.roughnessFactor = 0.85f;
    lavaMat.uvScrollSpeed = {0.02f, 0.01f};
    addSphere(ctx, origin, 3, 7, n, "gallery_sphere", lavaMat, "Lawa", "emisja + przesuwanie UV w czasie");
}

// Rząd 4 (przy ścianie): efekty liczone przez shader forward - meszek, rozpraszanie, opalizacja, rozszczepienie.
void addAdvancedRow(GalleryContext& ctx, const Vec3& origin) {
    const int n = 9;
    Material velvet;
    velvet.name = "gal_velvet";
    velvet.color = {0.3f, 0.02f, 0.05f, 1.0f};
    velvet.roughnessFactor = 1.0f;
    velvet.sheenColor = {1.0f, 0.45f, 0.55f};
    velvet.sheenRoughness = 0.35f;
    addSphere(ctx, origin, 4, 0, n, "gallery_sphere", velvet, "Aksamit", "meszek (sheen) - jasne brzegi");

    // Tkanina: splot nici w teksturze (kratka z przeplotem) + delikatny meszek.
    Material denim;
    denim.name = "gal_denim";
    denim.textureHandle = makeTexture(ctx.renderer, "gal_denim_tex", [](float u, float v) -> Rgba {
        const float x = u * 96.0f, y = v * 48.0f;
        const bool warp = (static_cast<int>(std::floor(x)) + static_cast<int>(std::floor(y))) % 4 < 2;
        const float thread = 0.8f + 0.2f * std::sin((warp ? y : x) * 6.2831853f);
        return warp ? Rgba{0.12f * thread, 0.2f * thread, 0.42f * thread, 1.0f} : Rgba{0.7f * thread, 0.72f * thread, 0.78f * thread, 1.0f};
    });
    denim.roughnessFactor = 0.95f;
    denim.sheenColor = {0.35f, 0.4f, 0.55f};
    denim.sheenRoughness = 0.6f;
    addSphere(ctx, origin, 4, 1, n, "gallery_sphere", denim, "Tkanina", "splot w teksturze + meszek");

    auto subsurface = [](const char* name, Rgba color, float roughness, float amount) {
        Material m;
        m.name = name;
        m.color = color;
        m.roughnessFactor = roughness;
        m.subsurface = amount;
        return m;
    };
    addSphere(ctx, origin, 4, 2, n, "gallery_sphere", subsurface("gal_wax", {0.95f, 0.82f, 0.55f, 1}, 0.45f, 0.9f),
              "Wosk", "rozpraszanie podpowierzchniowe 0.9");
    addSphere(ctx, origin, 4, 3, n, "gallery_sphere", subsurface("gal_jade", {0.2f, 0.55f, 0.3f, 1}, 0.12f, 0.6f),
              "Jadeit", "rozpraszanie 0.6, gładki");
    addSphere(ctx, origin, 4, 4, n, "gallery_sphere", subsurface("gal_skin", {0.85f, 0.58f, 0.48f, 1}, 0.5f, 0.45f),
              "Skóra", "rozpraszanie 0.45 - miękki cień");

    // Bańka mydlana: szkło bez załamania (IOR 1) z opalizującą warstwą wody grubości ~450 nm.
    Material bubble;
    bubble.name = "gal_bubble";
    bubble.blendMode = BlendMode::Alpha;
    bubble.depthWrite = false;
    bubble.roughnessFactor = 0.0f;
    bubble.transmission = 1.0f;
    bubble.ior = 1.0f;
    bubble.refractionStrength = 0.0f;
    bubble.iridescence = 1.0f;
    bubble.iridescenceThickness = 450.0f;
    addSphere(ctx, origin, 4, 5, n, "gallery_sphere", bubble, "Bańka mydlana", "opalizacja, warstwa 450 nm", false);

    auto iridescent = [](const char* name, Rgba color, float roughness, float thickness) {
        Material m;
        m.name = name;
        m.color = color;
        m.metallicFactor = 1.0f;
        m.roughnessFactor = roughness;
        m.iridescence = 1.0f;
        m.iridescenceThickness = thickness;
        return m;
    };
    addSphere(ctx, origin, 4, 6, n, "gallery_sphere", iridescent("gal_beetle", {0.1f, 0.35f, 0.15f, 1}, 0.2f, 550.0f),
              "Pancerz żuka", "metal + opalizacja 550 nm");
    addSphere(ctx, origin, 4, 7, n, "gallery_sphere", iridescent("gal_titanium", {0.6f, 0.6f, 0.62f, 1}, 0.25f, 320.0f),
              "Tytan anodowany", "metal + tlenek 320 nm");

    // Kryształ: szkło o dużym IOR z rozszczepieniem - czerwień i błękit załamują się inaczej (tęczowe brzegi).
    Material crystal;
    crystal.name = "gal_crystal";
    crystal.blendMode = BlendMode::Alpha;
    crystal.depthWrite = false;
    crystal.roughnessFactor = 0.0f;
    crystal.transmission = 1.0f;
    crystal.ior = 1.75f;
    crystal.refractionStrength = 2.4f;
    crystal.dispersion = 0.15f;
    addSphere(ctx, origin, 4, 8, n, "gallery_sphere", crystal, "Kryształ", "rozszczepienie 0.15 (tęczowe brzegi)", false);
}

// Mapa wysokości jako tekstura: wysokość 0..1 w kanale R (shader czyta tylko R; biel = wierzch reliefu).
TextureHandle makeHeightMap(Renderer* renderer, const std::string& name, const std::function<float(float, float)>& height) {
    return makeTexture(renderer, name, [&](float u, float v) -> Rgba {
        const float h = height(u, v);
        return {h, h, h, 1.0f};
    });
}

// Rząd 5: paralaksa (parallax occlusion mapping). Ten sam relief raz tylko z mapy normalnych (zmienia się
// oświetlenie, ale cegły są "namalowane" - patrząc z ukosa widać płaską kulę), raz z mapą wysokości: tekstury
// przesuwają się zależnie od kąta patrzenia i wierzchy cegieł zasłaniają zaprawę. Kostki pokazują to na płaskich
// ścianach, gdzie efekt jest najmocniejszy (obrys bryły się nie zmienia - to nadal sześć kwadratów).
void addReliefRow(GalleryContext& ctx, const Vec3& origin) {
    const int n = 6;
    const TextureHandle brickTex = makeTexture(ctx.renderer, "gal_relief_brick_tex", brickColor);
    const TextureHandle brickNormal = makeNormalMap(ctx.renderer, "gal_relief_brick_n", brickHeight, 3.0f);
    const TextureHandle brickHeightTex = makeHeightMap(ctx.renderer, "gal_relief_brick_h", brickHeight);

    auto bricks = [&](const char* name, float uScale, float vScale, float depth) {
        Material m;
        m.name = name;
        m.textureHandle = brickTex;
        m.normalMapHandle = brickNormal;
        m.roughnessFactor = 0.85f;
        m.uvScale = {uScale, vScale};
        m.heightMapHandle = depth > 0.0f ? brickHeightTex : TextureHandle{};
        m.parallaxDepth = depth;
        return m;
    };
    // Kula: obwód 2 pi r = 8.8 m, połowa obwodu 4.4 m - 4 x 2 powtórzenia dają cegły ok. 0.55 x 0.28 m.
    addSphere(ctx, origin, 5, 0, n, "gallery_sphere", bricks("gal_relief_brick_flat", 4.0f, 2.0f, 0.0f), "Cegły: mapa normalnych",
              "bez paralaksy - płaska kula");
    addSphere(ctx, origin, 5, 1, n, "gallery_sphere", bricks("gal_relief_brick_pom", 4.0f, 2.0f, 0.07f), "Cegły: paralaksa",
              "parallaxDepth 0.07 m");
    Entity* brickCube = addSphere(ctx, origin, 5, 2, n, "gallery_cube", bricks("gal_relief_brick_cube", 1.0f, 1.0f, 0.05f),
                                  "Kostka z cegieł", "paralaksa na płaskich ścianach");
    brickCube->transform().rotation.y = 0.6f;

    // Bruk: każdy kamień inny odcień (id komórki), fugi ciemne i szorstkie; głęboki relief.
    Material cobble;
    cobble.name = "gal_relief_cobble";
    cobble.textureHandle = makeTexture(ctx.renderer, "gal_relief_cobble_tex", [](float u, float v) -> Rgba {
        const CobbleSample c = cobbleCells(u, v, 6);
        const float h = cobbleHeight(u, v);
        const float tone = 0.4f + 0.25f * static_cast<float>(noise::random01(c.id, 0, 3, 11));
        const float shade = 0.35f + 0.65f * h;   // fugi ciemniejsze (brud w zagłębieniach)
        return {tone * shade, tone * 0.95f * shade, tone * 0.9f * shade, 1.0f};
    });
    cobble.normalMapHandle = makeNormalMap(ctx.renderer, "gal_relief_cobble_n", cobbleHeight, 2.5f);
    cobble.heightMapHandle = makeHeightMap(ctx.renderer, "gal_relief_cobble_h", cobbleHeight);
    cobble.parallaxDepth = 0.12f;
    cobble.roughnessFactor = 0.8f;
    Entity* cobbleCube = addSphere(ctx, origin, 5, 3, n, "gallery_cube", cobble, "Bruk", "szum komórkowy, głębokość 0.12 m");
    cobbleCube->transform().rotation.y = -0.5f;

    // Płytki: gładkie (szkliwo), z głębokimi fugami - zasłanianie fug przez wierzch płytek przy patrzeniu z ukosa.
    Material tiles;
    tiles.name = "gal_relief_tiles";
    tiles.textureHandle = makeTexture(ctx.renderer, "gal_relief_tiles_tex", [](float u, float v) -> Rgba {
        const float h = tileHeight(u, v);
        const bool dark = checker(u, v, 4);
        const Rgba tile = dark ? Rgba{0.08f, 0.25f, 0.35f, 1.0f} : Rgba{0.85f, 0.84f, 0.8f, 1.0f};
        const Rgba grout{0.3f, 0.29f, 0.27f, 1.0f};
        return {grout[0] + (tile[0] - grout[0]) * h, grout[1] + (tile[1] - grout[1]) * h, grout[2] + (tile[2] - grout[2]) * h, 1.0f};
    });
    tiles.normalMapHandle = makeNormalMap(ctx.renderer, "gal_relief_tiles_n", tileHeight, 2.0f);
    tiles.heightMapHandle = makeHeightMap(ctx.renderer, "gal_relief_tiles_h", tileHeight);
    tiles.parallaxDepth = 0.1f;
    tiles.roughnessFactor = 0.15f;
    tiles.uvScale = {4.0f, 2.0f};
    addSphere(ctx, origin, 5, 4, n, "gallery_sphere", tiles, "Płytki", "głębokie fugi, gładkie szkliwo");

    // Blacha z nitami: metal z paralaksą - nity i rowki zasłaniają się nawzajem, odbicia (IBL) idą z mapy normalnych.
    Material plate;
    plate.name = "gal_relief_plate";
    plate.color = {0.62f, 0.63f, 0.66f, 1.0f};
    plate.metallicFactor = 1.0f;
    plate.roughnessFactor = 0.35f;
    auto plateHeight = [](float u, float v) { return std::clamp(rivetHeight(u, v) * 0.6f + 0.4f, 0.0f, 1.0f); };
    plate.normalMapHandle = makeNormalMap(ctx.renderer, "gal_relief_plate_n", plateHeight, 3.0f);
    plate.heightMapHandle = makeHeightMap(ctx.renderer, "gal_relief_plate_h", plateHeight);
    plate.parallaxDepth = 0.06f;
    Entity* plateCube = addSphere(ctx, origin, 5, 5, n, "gallery_cube", plate, "Blacha z nitami", "metal + paralaksa 0.06 m");
    plateCube->transform().rotation.y = 0.8f;
}

// Rysy metalu szczotkowanego w teksturze: jasność zmienia się szybko w poprzek rys i wcale wzdłuż nich (każda
// "kolumna" ma losowy odcień z kilku skal). acrossU = true - rysy biegną wzdłuż v (jasność zmienia się z u).
TextureHandle makeBrushedTexture(Renderer* renderer, const std::string& name, const Rgba& color, bool acrossU) {
    return makeTexture(renderer, name, [=](float u, float v) -> Rgba {
        const float t = acrossU ? u : v;
        float streak = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const int columns = 512 >> k;   // 512, 256, 128 kolumn - zawsze całkowita liczba na teksturę (bez szwu)
            streak += static_cast<float>(noise::random01(static_cast<int>(t * columns) % columns, k, 0, 5)) - 0.5f;
        }
        const float tone = 1.0f + 0.07f * streak;
        return {color[0] * tone, color[1] * tone, color[2] * tone, 1.0f};
    });
}

// Rząd 6: anizotropia (metal szczotkowany). Rysy po szczotkowaniu rozciągają odblask w pasek PROSTOPADŁY do rys.
// Ta sama stal: polerowana (okrągły odblask), szczotkowana w poprzek (anisotropyRotation 0 - odblask wzdłuż u,
// czyli dookoła kuli), wzdłuż (obrót 90 stopni - odblask od bieguna do bieguna), miedź ukośnie i pokrywka garnka
// szczotkowana po okręgach - odblask biegnie od środka do brzegu jak promienie.
void addBrushedRow(GalleryContext& ctx, const Vec3& origin) {
    const int n = 5;
    const float quarter = 1.5707963f;
    auto metal = [&](const char* name, const Rgba& color, float roughness, float anisotropy, float rotation, bool acrossU) {
        Material m;
        m.name = name;
        m.textureHandle = makeBrushedTexture(ctx.renderer, std::string(name) + "_tex", color, acrossU);
        m.metallicFactor = 1.0f;
        m.roughnessFactor = roughness;
        m.anisotropy = anisotropy;
        m.anisotropyRotation = rotation;
        return m;
    };
    const Rgba steel{0.66f, 0.67f, 0.7f, 1.0f};
    addSphere(ctx, origin, 6, 0, n, "gallery_sphere", metal("gal_steel_polished", steel, 0.3f, 0.0f, 0.0f, true),
              "Stal (bez anizotropii)", "chropowatość 0.3 - okrągły odblask");
    addSphere(ctx, origin, 6, 1, n, "gallery_sphere", metal("gal_steel_brushed_u", steel, 0.3f, 0.85f, 0.0f, true),
              "Stal szczotkowana", "anizotropia 0.85, odblask wzdłuż u");
    addSphere(ctx, origin, 6, 2, n, "gallery_sphere", metal("gal_steel_brushed_v", steel, 0.3f, 0.85f, quarter, false),
              "Stal szczotkowana", "obrót 90 stopni - odblask wzdłuż v");
    addSphere(ctx, origin, 6, 3, n, "gallery_sphere",
              metal("gal_copper_brushed", {0.95f, 0.64f, 0.54f, 1.0f}, 0.25f, 0.7f, quarter * 0.5f, true),
              "Miedź szczotkowana", "anizotropia 0.7, obrót 45 stopni");
    // Pokrywka: u biegnie wokół osi, więc kierunek promienia (od środka do brzegu) to oś v - obrót o 90 stopni.
    Entity* lid = addSphere(ctx, origin, 6, 4, n, "gallery_lid", metal("gal_lid", {0.8f, 0.8f, 0.82f, 1.0f}, 0.2f, 0.9f, quarter, false),
                            "Pokrywka garnka", "szczotkowana po okręgach");
    lid->transform().position.y = origin.y + 0.9f;
    lid->transform().rotation.x = 0.35f;  // przechylona do kamery - widać cały wierzch
}

// Wysokość rozmyta (średnia 5 x 5 punktów w promieniu radius, w ułamkach tekstury). Przemieszczenie próbkuje mapę
// tylko w wierzchołkach po podziale (co kilka pikseli ekranu) - ostry uskok między nimi wychodzi jako schodki
// ("ząbki" na brzegach cegieł). Miękka mapa daje gładkie zbocza, ostrość krawędzi dorysuje mapa normalnych.
std::function<float(float, float)> softened(std::function<float(float, float)> height, float radius) {
    return [height = std::move(height), radius](float u, float v) {
        float sum = 0.0f;
        for (int y = -2; y <= 2; ++y)
            for (int x = -2; x <= 2; ++x) sum += height(u + x * radius * 0.5f, v + y * radius * 0.5f);
        return sum / 25.0f;
    };
}

// Wypukłości w dwóch wersjach, z tymi samymi obiektami w tych samych kolumnach - rząd 7 BEZ teselacji (mapa
// normalnych + paralaksa na zwykłej siatce: relief tylko "namalowany" w pikselach) i za nim rząd 8 Z TESELACJĄ
// (przemieszczenie: GPU dzieli trójkąty i przesuwa wierzchołki o wysokość z mapy). Patrząc wzdłuż kolumny widać,
// co daje prawdziwa geometria: obrys bryły (brzeg kuli z cegieł, garby kamienia, kamienie w przekroju na brzegu
// płyty bruku), cienie reliefu na nim samym i na ziemi. Mapy obu wersji liczone z tej samej wysokości; do
// przemieszczenia - rozmytej (softened), bo wysokość czytana jest tylko w wierzchołkach po podziale.
struct ReliefSet {
    Material bricks, wall, cobble, rock, tiles;
};

// Tekstury wypukłości wspólne dla obu rzędów (liczone raz): kolor, mapa normalnych, mapa wysokości ostra
// (paralaksa) i rozmyta (przemieszczenie).
struct ReliefTextures {
    TextureHandle brickTex, brickNormal, brickSharp, brickSoft, cobbleTex, cobbleNormal, cobbleSharp, cobbleSoft,
        rockTex, rockNormal, rockHeightTex, tilesTex, tilesNormal, tilesSharp, tilesSoft;
};

// Liczy tekstury wypukłości (cegły, bruk, kamień, płytki).
ReliefTextures makeReliefTextures(GalleryContext& ctx) {
    ReliefTextures t;
    const ValueNoise rock{71};
    // Kamień: garby z szumu; przy biegunach relief wygaszony do poziomu środka (tam schodzą się wierzchołki kuli
    // o różnym u - przy przemieszczeniu różna wysokość rozerwałaby siatkę).
    auto rockHeight = [&](float u, float v) {
        const float h = 0.5f + 0.55f * rock.fbmTiled(u, v, 4, 5);
        const float pole = smoothstep(0.0f, 0.12f, v) * smoothstep(1.0f, 0.88f, v);
        return 0.5f + (std::clamp(h, 0.0f, 1.0f) - 0.5f) * pole;
    };
    t.brickTex = makeTexture(ctx.renderer, "gal_disp_brick_tex", brickColor);
    t.brickNormal = makeNormalMap(ctx.renderer, "gal_disp_brick_n", brickHeight, 3.0f);
    t.brickSharp = makeHeightMap(ctx.renderer, "gal_disp_brick_h", brickHeight);
    t.brickSoft = makeHeightMap(ctx.renderer, "gal_disp_brick_hs", softened(brickHeight, 0.012f));
    t.cobbleTex = makeTexture(ctx.renderer, "gal_disp_cobble_tex", [](float u, float v) -> Rgba {
        const CobbleSample c = cobbleCells(u, v, 6);
        const float tone = 0.4f + 0.25f * static_cast<float>(noise::random01(c.id, 0, 3, 11));
        const float shade = 0.5f + 0.5f * cobbleHeight(u, v);
        return {tone * shade, tone * 0.95f * shade, tone * 0.9f * shade, 1.0f};
    });
    t.cobbleNormal = makeNormalMap(ctx.renderer, "gal_disp_cobble_n", cobbleHeight, 2.5f);
    t.cobbleSharp = makeHeightMap(ctx.renderer, "gal_disp_cobble_h", cobbleHeight);
    t.cobbleSoft = makeHeightMap(ctx.renderer, "gal_disp_cobble_hs", softened(cobbleHeight, 0.008f));
    t.rockTex = makeTexture(ctx.renderer, "gal_disp_rock_tex", [&](float u, float v) -> Rgba {
        const float g = 0.22f + 0.14f * rockHeight(u, v) + 0.05f * rock.fbmTiled(u * 4.0f, v * 4.0f, 32, 3);
        return {g, g * 0.97f, g * 0.92f, 1.0f};
    });
    t.rockNormal = makeNormalMap(ctx.renderer, "gal_disp_rock_n", rockHeight, 3.0f);
    t.rockHeightTex = makeHeightMap(ctx.renderer, "gal_disp_rock_h", rockHeight);
    t.tilesTex = makeTexture(ctx.renderer, "gal_disp_tiles_tex", [](float u, float v) -> Rgba {
        const Rgba tile = checker(u, v, 4) ? Rgba{0.08f, 0.25f, 0.35f, 1.0f} : Rgba{0.85f, 0.84f, 0.8f, 1.0f};
        const float h = tileHeight(u, v);
        return {0.3f + (tile[0] - 0.3f) * h, 0.29f + (tile[1] - 0.29f) * h, 0.27f + (tile[2] - 0.27f) * h, 1.0f};
    });
    t.tilesNormal = makeNormalMap(ctx.renderer, "gal_disp_tiles_n", tileHeight, 2.0f);
    t.tilesSharp = makeHeightMap(ctx.renderer, "gal_disp_tiles_h", tileHeight);
    t.tilesSoft = makeHeightMap(ctx.renderer, "gal_disp_tiles_hs", softened(tileHeight, 0.012f));
    return t;
}

// Materiały jednej wersji: tekstury wspólne, różnią się tylko sposobem reliefu (paralaksa albo przemieszczenie).
ReliefSet makeReliefMaterials(const ReliefTextures& t, bool tessellated) {
    const std::string suffix = tessellated ? "_tess" : "_flat";
    // Wspólny przepis: kolor, mapa normalnych, relief o głębokości depth jako paralaksa albo przemieszczenie.
    // midLevel - który poziom mapy zostaje na siatce przy przemieszczeniu (paralaksa zawsze wcina od wierzchu).
    auto relief = [&](const char* name, TextureHandle color, TextureHandle normal, TextureHandle sharp, TextureHandle soft,
                      float depth, float midLevel, float roughness) {
        Material m;
        m.name = name + suffix;
        m.textureHandle = color;
        m.normalMapHandle = normal;
        m.roughnessFactor = roughness;
        if (tessellated) {
            m.heightMapHandle = soft;
            m.displacementHeight = depth;
            m.displacementMidLevel = midLevel;
            m.tessellationEdgePixels = 4.0f;   // gęsty podział - brzegi bez schodków
            m.tessellationMaxFactor = 32.0f;
        } else {
            m.heightMapHandle = sharp;
            m.parallaxDepth = depth;
        }
        return m;
    };
    ReliefSet set;
    // Cegły: zaprawa na siatce, cegły na zewnątrz (na biegunach kuli zaprawa - wysokość stała).
    set.bricks = relief("gal_rel_bricks", t.brickTex, t.brickNormal, t.brickSharp, t.brickSoft, 0.08f, 0.0f, 0.85f);
    set.bricks.uvScale = {4.0f, 2.0f};
    set.wall = relief("gal_rel_wall", t.brickTex, t.brickNormal, t.brickSharp, t.brickSoft, 0.1f, 0.0f, 0.85f);
    set.cobble = relief("gal_rel_cobble", t.cobbleTex, t.cobbleNormal, t.cobbleSharp, t.cobbleSoft, 0.12f, 0.0f, 0.8f);
    // Kamień: przemieszczenie 0.9 m zmienia całą bryłę; paralaksa tak głębokiego reliefu "pływa", więc 0.4 m.
    set.rock = relief("gal_rel_rock", t.rockTex, t.rockNormal, t.rockHeightTex, t.rockHeightTex, tessellated ? 0.9f : 0.4f, 0.5f, 0.9f);
    // Płytki: wierzch płytek na siatce, fugi wcięte do środka (jak paralaksa).
    set.tiles = relief("gal_rel_tiles", t.tilesTex, t.tilesNormal, t.tilesSharp, t.tilesSoft, 0.08f, 1.0f, 0.15f);
    set.tiles.uvScale = {4.0f, 2.0f};
    return set;
}

// Jeden rząd wypukłości: kula z cegieł, mur, płyta bruku, kamień, płytki. Wersja z teselacją stoi na rzadkich
// siatkach (szczegóły dodaje GPU, teselacja Phonga wygładza obrys), bez teselacji - na gęstej kuli.
void addBumpRow(GalleryContext& ctx, const Vec3& origin, const ReliefTextures& textures, int row, bool tessellated) {
    const int n = 5;
    const ReliefSet set = makeReliefMaterials(textures, tessellated);
    const std::string sphere = tessellated ? "gallery_sphere_coarse" : "gallery_sphere";
    const std::string how = tessellated ? "z teselacją: przemieszczenie " : "bez teselacji: paralaksa ";
    auto depthText = [](float d) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.2g m", d);
        return std::string(buf);
    };
    addSphere(ctx, origin, row, 0, n, sphere, set.bricks, "Cegły", how + depthText(0.08f));
    Entity* wall = addSphere(ctx, origin, row, 1, n, "gallery_panel", set.wall, "Mur", how + depthText(0.1f));
    wall->transform().rotation.y = 0.5f;
    Entity* slab = addSphere(ctx, origin, row, 2, n, "gallery_slab", set.cobble, "Bruk", how + depthText(0.12f));
    slab->transform().position.y = origin.y + 0.02f;
    slab->transform().rotation.x = -1.5707963f;   // płyta z płaszczyzny XY kładziona na ziemi (normalna +Y)
    addSphere(ctx, origin, row, 3, n, sphere, set.rock, "Kamień", how + depthText(tessellated ? 0.9f : 0.4f));
    addSphere(ctx, origin, row, 4, n, sphere, set.tiles, "Płytki", how + depthText(0.08f));
}

} // namespace

// Galeria: siatki, ściana w tle i dziewięć rzędów kul; zwraca napisy do drawGalleryLabels.
std::vector<GalleryLabel> createMaterialGallery(Engine& engine, Scene* scene, const Vec3& origin) {
    GalleryContext ctx{engine.getRenderer(), engine.getMaterialManager(), engine.getMeshManager(), scene, {}, 0};
    createGalleryMeshes(ctx.meshes);
    createBackdrop(ctx, origin);
    addGlassRow(ctx, origin);
    addPbrRow(ctx, origin);
    addMappingRow(ctx, origin);
    addSurfacesRow(ctx, origin);
    addAdvancedRow(ctx, origin);
    addReliefRow(ctx, origin);
    addBrushedRow(ctx, origin);
    const ReliefTextures relief = makeReliefTextures(ctx);
    addBumpRow(ctx, origin, relief, 7, false);   // wypukłości bez teselacji
    addBumpRow(ctx, origin, relief, 8, true);    // te same obiekty z teselacją
    return ctx.labels;
}

// Napisy w trybie "co klatkę": rzut punktu nad kulą na ekran, wyśrodkowanie szerokością tekstu; daleko i za
// kamerą - bez napisu. Skala maleje z odległością (jak obiekt w perspektywie), ale nie poniżej czytelnej.
// Kolejność od najbliższej kuli, a napis zachodzący na już narysowany jest pomijany - dalsze rzędy nie
// zamieniają się w nieczytelną plątaninę liter (podejdź bliżej, żeby je zobaczyć).
void drawGalleryLabels(Engine& engine, const std::vector<GalleryLabel>& labels) {
    Scene* scene = engine.getSceneManager()->activeScene();
    CameraComponent* camera = scene ? scene->activeCamera() : nullptr;
    if (!camera) return;
    const Vec3 eye = camera->getOwner()->transform().position;
    const auto w = static_cast<float>(engine.getRenderer()->width());
    const auto h = static_cast<float>(engine.getRenderer()->height());
    const std::array<float, 4> titleColor{1.0f, 0.95f, 0.7f, 1.0f};
    const std::array<float, 4> detailColor{0.75f, 0.8f, 0.9f, 1.0f};

    std::vector<std::pair<float, const GalleryLabel*>> order;
    for (const GalleryLabel& label : labels) {
        const float distance = length(label.position - eye);
        if (distance < 40.0f) order.push_back({distance, &label});
    }
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    struct Box { float x0, y0, x1, y1; };
    std::vector<Box> taken;
    for (const auto& [distance, label] : order) {
        float x = 0.0f, y = 0.0f;
        if (!worldToScreen(*camera, label->position, w, h, x, y)) continue;
        const float scale = std::clamp(9.0f / distance, 0.3f, 0.6f);
        const float detailScale = scale * 0.7f;
        const float titleWidth = engine.measureText(label->title, scale);
        const float detailWidth = engine.measureText(label->detail, detailScale);
        const float half = std::max(titleWidth, detailWidth) * 0.5f;
        const Box box{x - half, y - 4.0f, x + half, y + 48.0f * scale + 40.0f * detailScale};
        const bool overlaps = std::any_of(taken.begin(), taken.end(), [&](const Box& o) {
            return box.x0 < o.x1 && o.x0 < box.x1 && box.y0 < o.y1 && o.y0 < box.y1;
        });
        if (overlaps) continue;
        taken.push_back(box);
        engine.setTextLabel(label->title, x - titleWidth * 0.5f, y, scale, titleColor);
        engine.setTextLabel(label->detail, x - detailWidth * 0.5f, y + 48.0f * scale, detailScale, detailColor);
    }
}
