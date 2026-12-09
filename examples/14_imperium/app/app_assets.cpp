// Zasoby graficzne: tekstury proceduralne, materiały, modele budynków z części (każda część = osobny materiał
// z teksturą), ludzie, flagi, towary, skały, uprawy. Wszystko budowane raz przy starcie.
#include "app/app_internal.h"
#include "core/noise.h"
#include "core/mesh_manager.h"
#include "render/material_manager.h"

namespace imperium {

namespace {

constexpr int kTex = 256;   // bok tekstur proceduralnych

// Tekstura RGBA z funkcji koloru piksela (u, v w 0..1), z kafelkowaniem (brzegi pasują do siebie).
std::vector<uint8_t> makeTexture(const std::function<Vec3(float u, float v)>& fn) {
    std::vector<uint8_t> px(static_cast<size_t>(kTex) * kTex * 4);
    for (int y = 0; y < kTex; ++y) {
        for (int x = 0; x < kTex; ++x) {
            const Vec3 c = fn((static_cast<float>(x) + 0.5f) / kTex, (static_cast<float>(y) + 0.5f) / kTex);
            const size_t i = (static_cast<size_t>(y) * kTex + x) * 4;
            px[i + 0] = static_cast<uint8_t>(std::clamp(c.x, 0.0f, 1.0f) * 255.0f);
            px[i + 1] = static_cast<uint8_t>(std::clamp(c.y, 0.0f, 1.0f) * 255.0f);
            px[i + 2] = static_cast<uint8_t>(std::clamp(c.z, 0.0f, 1.0f) * 255.0f);
            px[i + 3] = 255;
        }
    }
    return px;
}

// Szum kafelkowany 0..1 (okres = liczba komórek na całą teksturę).
float tiled(const ValueNoise& n, float u, float v, int period, int octaves = 3) {
    return 0.5f + 0.5f * n.fbmTiled(u * static_cast<float>(period), v * static_cast<float>(period), period, octaves);
}

// Tekstury proceduralne po nazwie ("planks", "stone"...) - wspólne dla materiałów.
std::map<std::string, TextureHandle>& textureTable() {
    static std::map<std::string, TextureHandle> t;
    return t;
}

} // namespace

// Tekstury materiałów budynków i terenu, generowane szumem (bez plików): deski z usłojeniem i szparami,
// tynk, kamień ciosany, strzecha (źdźbła), dachówka w rzędach, cegła z zaprawą, ziemia z bruzdami, droga.
void ImperiumApp::createTextures() {
    const ValueNoise n1{11}, n2{23}, n3{37};
    auto& t = textureTable();
    auto add = [&](const std::string& name, const std::function<Vec3(float, float)>& fn) {
        t[name] = renderer_->loadTextureFromRgba8("imp_" + name, makeTexture(fn), kTex, kTex);
    };
    add("planks", [&](float u, float v) {
        const float board = std::floor(v * 6.0f);
        const float local = v * 6.0f - board;
        const float grain = tiled(n1, u * 1.0f, v * 0.25f + board * 0.37f, 16, 4);
        const float seam = local < 0.06f || local > 0.95f ? 0.55f : 1.0f;
        const float tone = 0.85f + 0.15f * std::sin(board * 2.3f);
        const float k = (0.75f + 0.25f * grain) * seam * tone;
        return Vec3{0.62f, 0.45f, 0.28f} * k;
    });
    add("plaster", [&](float u, float v) {
        const float k = 0.88f + 0.12f * tiled(n2, u, v, 8, 4);
        return Vec3{0.92f, 0.88f, 0.78f} * k;
    });
    add("stone", [&](float u, float v) {
        // Ciosy: rzędy kamieni przesuniętych co drugi rząd, ciemniejsza zaprawa na krawędziach.
        const float row = std::floor(v * 5.0f);
        const float lu = u * 4.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
        const float fu = lu - std::floor(lu), fv = v * 5.0f - row;
        const float edge = std::min({fu, 1.0f - fu, fv, 1.0f - fv});
        const float mortar = edge < 0.05f ? 0.55f : 1.0f;
        const float tone = 0.8f + 0.2f * tiled(n3, u, v, 8, 4) + 0.08f * std::sin(std::floor(lu) * 3.1f + row);
        return Vec3{0.62f, 0.61f, 0.58f} * (tone * mortar);
    });
    add("thatch", [&](float u, float v) {
        const float straw = tiled(n1, u * 1.0f, v * 0.08f, 32, 2);
        const float layer = std::fmod(v * 8.0f, 1.0f) < 0.08f ? 0.7f : 1.0f;
        return Vec3{0.72f, 0.6f, 0.32f} * ((0.7f + 0.35f * straw) * layer);
    });
    add("tiles", [&](float u, float v) {
        const float row = std::floor(v * 8.0f);
        const float lu = u * 8.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
        const float fu = lu - std::floor(lu), fv = v * 8.0f - row;
        const float curve = 0.75f + 0.25f * std::sin(fu * 3.14159f);
        const float shade = fv > 0.85f ? 0.6f : 1.0f;
        return Vec3{0.66f, 0.28f, 0.18f} * (curve * shade * (0.9f + 0.1f * tiled(n2, u, v, 8)));
    });
    add("brick", [&](float u, float v) {
        const float row = std::floor(v * 10.0f);
        const float lu = u * 5.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
        const float fu = lu - std::floor(lu), fv = v * 10.0f - row;
        if (fu < 0.05f || fv < 0.1f) return Vec3{0.75f, 0.72f, 0.66f};
        return Vec3{0.62f, 0.27f, 0.18f} * (0.85f + 0.15f * tiled(n3, u, v, 16));
    });
    add("slate", [&](float u, float v) {
        // Łupek: ciemnoszare, nieregularne płytki w rzędach.
        const float row = std::floor(v * 10.0f);
        const float lu = u * 7.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
        const float fv = v * 10.0f - row;
        const float tone = 0.8f + 0.2f * std::sin(std::floor(lu) * 5.7f + row * 1.3f);
        return Vec3{0.32f, 0.34f, 0.38f} * (tone * (fv > 0.88f ? 0.55f : 1.0f) * (0.9f + 0.1f * tiled(n3, u, v, 16)));
    });
    add("shingle", [&](float u, float v) {
        // Gont: drewniane deszczułki, brązowoszare, przesunięte rzędy.
        const float row = std::floor(v * 9.0f);
        const float lu = u * 10.0f + (static_cast<int>(row) % 2 ? 0.5f : 0.0f);
        const float fu = lu - std::floor(lu), fv = v * 9.0f - row;
        const float edge = fu < 0.06f || fv > 0.9f ? 0.6f : 1.0f;
        return Vec3{0.48f, 0.4f, 0.32f} * (edge * (0.8f + 0.2f * tiled(n1, u * 0.5f, v * 2.0f, 16)));
    });
    add("soil", [&](float u, float v) {
        const float furrow = 0.75f + 0.25f * std::sin(v * 3.14159f * 16.0f);
        return Vec3{0.38f, 0.27f, 0.17f} * (furrow * (0.85f + 0.15f * tiled(n1, u, v, 16)));
    });
    add("road", [&](float u, float v) {
        return Vec3{0.55f, 0.46f, 0.33f} * (0.8f + 0.2f * tiled(n2, u, v, 16, 4));
    });
    roadTexture_ = t["road"];
}

// Materiały: jeden bez tekstury (kolor w wierzchołkach) i po jednym na każdą teksturę budulca;
// podgląd stawiania półprzezroczysty (zielony / czerwony).
void ImperiumApp::createMaterials() {
    auto* mm = engine_.getMaterialManager();
    auto& t = textureTable();
    Material solid;
    solid.name = "imp_solid";
    solid.roughnessFactor = 0.85f;
    mats_.solid = mm->add(solid);
    auto textured = [&](const std::string& name, float rough) {
        Material m;
        m.name = "imp_" + name + "_mat";
        m.textureHandle = t[name];
        m.roughnessFactor = rough;
        return mm->add(m);
    };
    mats_.planks = textured("planks", 0.8f);
    mats_.plaster = textured("plaster", 0.9f);
    mats_.stone = textured("stone", 0.85f);
    mats_.thatch = textured("thatch", 0.95f);
    mats_.tiles = textured("tiles", 0.7f);
    mats_.brick = textured("brick", 0.85f);
    mats_.soil = textured("soil", 1.0f);
    mats_.road = textured("road", 1.0f);
    mats_.slate = textured("slate", 0.6f);
    mats_.shingle = textured("shingle", 0.9f);
    Material ghost;
    ghost.name = "imp_ghost_ok";
    ghost.blendMode = BlendMode::Alpha;
    ghost.depthWrite = false;
    ghost.depthPrepass = true;
    ghost.color = {0.55f, 1.25f, 0.55f, 0.55f};
    mats_.ghostOk = mm->add(ghost);
    ghost.name = "imp_ghost_bad";
    ghost.color = {1.35f, 0.45f, 0.4f, 0.55f};
    mats_.ghostBad = mm->add(ghost);
}

namespace {

// Części modelu budynku: siatka na każdy materiał (ściany, dach, drewno, kamień, akcenty w kolorze frakcji,
// szczegóły w kolorach własnych - ogień, woda, tkaniny, zboże).
enum Part { kWalls, kRoof, kWood, kStone, kAccent, kDetail, kPartCount };

struct BuildingParts {
    std::array<MeshBuilder, kPartCount> b;
    BuildingParts() {
        for (int i = 0; i < kPartCount; ++i) b[i].setUvScale(i == kDetail || i == kAccent ? 0.0f : 2.0f);
    }
};

const Vec3 kWhite{1.0f, 1.0f, 1.0f};
const Vec3 kDark{0.55f, 0.5f, 0.45f};
const Vec3 kGlow{1.8f, 0.75f, 0.2f};        // żar pieca / ogień (> 1 - świeci w HDR)
const Vec3 kWater{0.25f, 0.45f, 0.65f};
const Vec3 kSoot{0.15f, 0.14f, 0.13f};

// Typowy dom: ściany, dwuspadowy dach, drzwi i okna; rozmiar w metrach, środek podstawy w (cx, 0, cz).
void house(BuildingParts& p, float w, float d, float h, float roofH, bool chimney = false, float cx = 0.0f, float cz = 0.0f) {
    p.b[kWalls].box({cx, h * 0.5f, cz}, {w, h, d}, kWhite);
    p.b[kRoof].gableRoof({cx, h, cz}, w + 0.8f, d + 0.8f, roofH, kWhite);
    p.b[kWood].box({cx, 1.0f, cz - d * 0.5f - 0.05f}, {1.1f, 2.0f, 0.15f}, kDark);            // drzwi (z przodu, -Z)
    p.b[kDetail].box({cx + w * 0.28f, h * 0.6f, cz - d * 0.5f - 0.05f}, {0.8f, 0.8f, 0.12f}, {0.2f, 0.18f, 0.16f});   // okna
    p.b[kDetail].box({cx - w * 0.28f, h * 0.6f, cz - d * 0.5f - 0.05f}, {0.8f, 0.8f, 0.12f}, {0.2f, 0.18f, 0.16f});
    p.b[kStone].box({cx, 0.15f, cz}, {w + 0.4f, 0.3f, d + 0.4f}, kWhite);                       // podmurówka
    if (chimney) p.b[kStone].box({cx + w * 0.3f, h + roofH * 0.6f, cz + d * 0.15f}, {0.8f, roofH * 1.3f, 0.8f}, kWhite);
}

// Stos kłód (n warstw) wzdłuż osi X.
void logPile(BuildingParts& p, Vec3 at, int n) {
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < n - k; ++i) {
            p.b[kDetail].cylinder({at.x - 0.6f, at.y + 0.25f + k * 0.42f, at.z - (n - k) * 0.22f + i * 0.45f}, 0.22f, 1.6f, 6,
                                  {0.5f, 0.35f, 0.2f});
        }
    }
}

// Beczka i skrzynia - drobne rekwizyty warsztatów.
void barrel(BuildingParts& p, Vec3 at) { p.b[kDetail].cylinder(at, 0.4f, 1.0f, 8, {0.45f, 0.3f, 0.18f}, 0.35f); }
void crate(BuildingParts& p, Vec3 at, float s = 0.8f) { p.b[kWood].box({at.x, at.y + s * 0.5f, at.z}, {s, s, s}, kWhite); }

// Płot z kołków wokół prostokąta (w x d) o środku (cx, cz).
void fence(BuildingParts& p, float cx, float cz, float w, float d) {
    for (float x = -w * 0.5f; x <= w * 0.5f + 0.01f; x += 1.0f) {
        p.b[kWood].box({cx + x, 0.5f, cz - d * 0.5f}, {0.1f, 1.0f, 0.1f}, kDark);
        p.b[kWood].box({cx + x, 0.5f, cz + d * 0.5f}, {0.1f, 1.0f, 0.1f}, kDark);
    }
    for (float z = -d * 0.5f; z <= d * 0.5f + 0.01f; z += 1.0f) {
        p.b[kWood].box({cx - w * 0.5f, 0.5f, cz + z}, {0.1f, 1.0f, 0.1f}, kDark);
        p.b[kWood].box({cx + w * 0.5f, 0.5f, cz + z}, {0.1f, 1.0f, 0.1f}, kDark);
    }
    p.b[kWood].box({cx, 0.75f, cz - d * 0.5f}, {w, 0.08f, 0.06f}, kDark);
    p.b[kWood].box({cx, 0.75f, cz + d * 0.5f}, {w, 0.08f, 0.06f}, kDark);
    p.b[kWood].box({cx - w * 0.5f, 0.75f, cz}, {0.06f, 0.08f, d}, kDark);
    p.b[kWood].box({cx + w * 0.5f, 0.75f, cz}, {0.06f, 0.08f, d}, kDark);
}

// Wiata: dach na czterech słupach (bez ścian) - tartak, suszarnia.
void shed(BuildingParts& p, float w, float d, float h, float cx = 0.0f, float cz = 0.0f) {
    for (int i = -1; i <= 1; i += 2) {
        for (int k = -1; k <= 1; k += 2) p.b[kWood].box({cx + i * w * 0.45f, h * 0.5f, cz + k * d * 0.45f}, {0.25f, h, 0.25f}, kWhite);
    }
    p.b[kRoof].gableRoof({cx, h, cz}, w + 0.6f, d + 0.6f, 1.4f, kWhite);
}

// Piec z żarem (huty, kuźnie): murowany walec z otworem, wysoki komin.
void furnace(BuildingParts& p, Vec3 at, float r, float h, float chimneyH) {
    p.b[kStone].cylinder(at, r, h, 10, kWhite, r * 0.8f);
    p.b[kDetail].box({at.x, at.y + 0.6f, at.z - r * 0.85f}, {r * 0.8f, 0.7f, 0.2f}, kGlow);
    p.b[kStone].cylinder({at.x, at.y + h, at.z}, r * 0.35f, chimneyH, 8, kWhite);
    p.b[kDetail].cylinder({at.x, at.y + h + chimneyH, at.z}, r * 0.38f, 0.15f, 8, kSoot);
}

// Kowadło na pniaku.
void anvil(BuildingParts& p, Vec3 at) {
    p.b[kWood].cylinder(at, 0.35f, 0.6f, 8, kWhite);
    p.b[kDetail].box({at.x, at.y + 0.75f, at.z}, {0.8f, 0.3f, 0.35f}, {0.25f, 0.25f, 0.27f});
}

// Model budynku danego typu. Rozmiar podstawy = size komórek x 3 m; przód (flaga, drzwi) po stronie -Z.
// Każdy typ ma własny, rozpoznawalny kształt i rekwizyty (co robi budynek - widać z daleka).
BuildingParts buildingModel(BuildingType t) {
    BuildingParts p;
    const float s = static_cast<float>(buildingDef(t).size) * kCellSize;
    using B = BuildingType;
    switch (t) {
    case B::TownHall:
        house(p, s * 0.75f, s * 0.55f, 5.5f, 3.2f, true, -s * 0.08f, 0.0f);
        p.b[kWalls].box({s * 0.3f, 4.5f, s * 0.12f}, {2.6f, 9.0f, 2.6f}, kWhite);                 // wieża
        p.b[kRoof].pyramid({s * 0.3f, 9.0f, s * 0.12f}, 3.2f, 3.2f, 3.0f, kWhite);
        p.b[kDetail].box({s * 0.3f, 7.0f, s * 0.12f - 1.32f}, {1.0f, 1.0f, 0.1f}, {0.9f, 0.85f, 0.6f});   // zegar
        p.b[kWood].cylinder({s * 0.3f, 12.0f, s * 0.12f}, 0.08f, 2.5f, 6, kDark);
        p.b[kAccent].box({s * 0.3f + 0.65f, 14.0f, s * 0.12f}, {1.3f, 0.8f, 0.05f}, kWhite);
        break;
    case B::Hut:
        house(p, s * 0.62f, s * 0.55f, 2.4f, 2.0f, false, 0.0f, 0.3f);
        logPile(p, {s * 0.38f, 0.0f, 0.4f}, 2);
        break;
    case B::Townhouse:
        house(p, s * 0.72f, s * 0.62f, 5.4f, 2.6f, true);
        for (float x : {-1.6f, 0.0f, 1.6f}) p.b[kWood].box({x, 2.7f, -s * 0.31f - 0.08f}, {0.18f, 5.4f, 0.1f}, kDark);   // mur pruski
        p.b[kWood].box({0.0f, 2.7f, -s * 0.31f - 0.08f}, {s * 0.72f, 0.2f, 0.12f}, kDark);
        p.b[kDetail].box({1.0f, 4.0f, -s * 0.31f - 0.08f}, {0.7f, 0.8f, 0.1f}, {0.2f, 0.18f, 0.16f});
        p.b[kDetail].box({-1.0f, 4.0f, -s * 0.31f - 0.08f}, {0.7f, 0.8f, 0.1f}, {0.2f, 0.18f, 0.16f});
        break;
    case B::Well:   // studnia: kamienna cembrowina z wodą, daszek na słupkach, kołowrót z wiadrem
        p.b[kStone].cylinder({0, 0, 0}, 1.3f, 1.1f, 12, kWhite);
        p.b[kDetail].cylinder({0, 0.9f, 0}, 1.0f, 0.12f, 12, kWater);
        p.b[kWood].box({-1.15f, 1.6f, 0.0f}, {0.2f, 3.2f, 0.2f}, kDark);
        p.b[kWood].box({1.15f, 1.6f, 0.0f}, {0.2f, 3.2f, 0.2f}, kDark);
        p.b[kWood].cylinder({-1.2f, 2.3f, 0.0f}, 0.12f, 2.4f, 6, kWhite);
        p.b[kWood].box({0.0f, 2.3f, 0.0f}, {2.4f, 0.22f, 0.22f}, kWhite);                         // wał kołowrotu
        p.b[kDetail].cylinder({0.0f, 1.4f, 0.0f}, 0.25f, 0.4f, 8, {0.4f, 0.3f, 0.2f}, 0.3f);    // wiadro
        p.b[kRoof].gableRoof({0.0f, 3.2f, 0.0f}, 3.0f, 2.2f, 1.1f, kWhite);
        break;
    case B::Market:
        for (int i = -1; i <= 1; i += 2) {
            p.b[kWood].box({i * 1.8f, 0.5f, -0.6f}, {2.4f, 1.0f, 1.2f}, kWhite);                   // lady
            const Vec3 stripe = i < 0 ? Vec3{0.85f, 0.2f, 0.15f} : Vec3{0.2f, 0.45f, 0.8f};
            p.b[kDetail].box({i * 1.8f, 2.5f, -0.6f}, {2.8f, 0.12f, 1.9f}, stripe);               // markizy
            for (int k = -1; k <= 1; k += 2) p.b[kWood].box({i * 1.8f + k * 1.3f, 1.25f, -0.1f}, {0.12f, 2.5f, 0.12f}, kDark);
            p.b[kDetail].sphere({i * 1.8f - 0.5f, 1.15f, -0.6f}, 0.25f, 4, 6, {0.9f, 0.5f, 0.2f});   // towary na ladzie
            p.b[kDetail].sphere({i * 1.8f + 0.4f, 1.15f, -0.6f}, 0.25f, 4, 6, {0.4f, 0.65f, 0.3f});
        }
        crate(p, {-2.2f, 0.0f, 1.6f});
        crate(p, {-1.3f, 0.0f, 1.8f}, 0.6f);
        barrel(p, {2.2f, 0.0f, 1.6f});
        barrel(p, {1.4f, 0.0f, 1.9f});
        p.b[kStone].box({0, 0.05f, 0}, {s * 0.95f, 0.1f, s * 0.95f}, kWhite);
        break;
    case B::Campfire:   // ognisko rady: krąg kamieni, ogień, ławy z bali dookoła, totem
        for (int i = 0; i < 10; ++i) {
            const float a = static_cast<float>(i) * 0.628f;
            p.b[kStone].sphere({std::cos(a) * 1.2f, 0.2f, std::sin(a) * 1.2f}, 0.32f, 4, 6, kWhite);
        }
        p.b[kDetail].cone({0, 0, 0}, 0.7f, 1.5f, 6, kGlow);
        for (int i = 0; i < 4; ++i) {
            const float a = static_cast<float>(i) * 1.571f + 0.785f;
            p.b[kDetail].cylinder({std::cos(a) * 2.4f - 0.8f * std::sin(a), 0.25f, std::sin(a) * 2.4f + 0.8f * std::cos(a)}, 0.22f, 0.4f, 6, {0.5f, 0.35f, 0.2f});
        }
        p.b[kWood].cylinder({2.2f, 0.0f, 2.2f}, 0.25f, 3.5f, 8, kWhite);                       // totem
        p.b[kAccent].box({2.2f, 3.2f, 2.0f}, {0.6f, 0.5f, 0.1f}, kWhite);
        break;
    case B::Fisher:   // chata rybaka: pomost, łódź, rama z sieciami
        house(p, s * 0.5f, s * 0.45f, 2.4f, 1.8f, false, -0.8f, 0.6f);
        p.b[kWood].box({1.3f, 0.35f, -1.0f}, {1.3f, 0.15f, 4.0f}, kWhite);
        p.b[kDetail].box({1.3f, 0.3f, -3.6f}, {1.0f, 0.4f, 2.4f}, {0.45f, 0.3f, 0.2f});        // łódź
        p.b[kWood].box({-2.4f, 1.0f, -1.4f}, {0.1f, 2.0f, 0.1f}, kDark);
        p.b[kWood].box({-2.4f, 1.0f, 0.4f}, {0.1f, 2.0f, 0.1f}, kDark);
        p.b[kDetail].box({-2.4f, 1.2f, -0.5f}, {0.05f, 1.4f, 1.8f}, {0.55f, 0.6f, 0.5f});        // sieć
        break;
    case B::Hunter:   // chata łowczego: rama z suszącymi się skórami, poroże nad drzwiami
        house(p, s * 0.5f, s * 0.48f, 2.5f, 1.9f, false, -0.6f, 0.6f);
        p.b[kWood].box({1.9f, 1.0f, -1.4f}, {0.12f, 2.0f, 0.12f}, kDark);
        p.b[kWood].box({1.9f, 1.0f, 0.4f}, {0.12f, 2.0f, 0.12f}, kDark);
        p.b[kWood].box({1.9f, 1.9f, -0.5f}, {0.1f, 0.1f, 2.0f}, kDark);
        p.b[kDetail].box({1.9f, 1.3f, -0.9f}, {0.06f, 1.0f, 0.8f}, {0.55f, 0.38f, 0.22f});
        p.b[kDetail].box({1.9f, 1.3f, 0.0f}, {0.06f, 0.9f, 0.7f}, {0.45f, 0.3f, 0.18f});
        p.b[kDetail].box({-0.6f, 2.7f, -s * 0.24f - 0.1f}, {1.2f, 0.12f, 0.1f}, {0.85f, 0.8f, 0.7f});   // poroże
        p.b[kDetail].box({-1.1f, 3.0f, -s * 0.24f - 0.1f}, {0.1f, 0.6f, 0.1f}, {0.85f, 0.8f, 0.7f});
        p.b[kDetail].box({-0.1f, 3.0f, -s * 0.24f - 0.1f}, {0.1f, 0.6f, 0.1f}, {0.85f, 0.8f, 0.7f});
        break;
    case B::Woodcutter:   // drwal: chata, duży stos kłód, pniak z siekierą
        house(p, s * 0.48f, s * 0.45f, 2.4f, 1.8f, false, -0.8f, 0.7f);
        logPile(p, {1.4f, 0.0f, 0.2f}, 3);
        p.b[kWood].cylinder({1.0f, 0.0f, -1.8f}, 0.45f, 0.6f, 8, kWhite);
        p.b[kDetail].box({1.0f, 0.85f, -1.8f}, {0.08f, 0.6f, 0.08f}, {0.5f, 0.35f, 0.2f});
        p.b[kDetail].box({1.0f, 1.1f, -1.7f}, {0.06f, 0.25f, 0.3f}, {0.55f, 0.55f, 0.6f});
        break;
    case B::Forester:   // leśniczy: chata i ogrodzona szkółka sadzonek
        house(p, s * 0.42f, s * 0.42f, 2.3f, 1.7f, false, -1.2f, 0.8f);
        fence(p, 1.3f, -0.4f, 2.4f, 3.6f);
        for (int i = 0; i < 6; ++i) {
            p.b[kDetail].cone({0.7f + (i % 2) * 1.2f, 0.0f, -1.7f + (i / 2) * 1.2f}, 0.35f, 1.1f, 6, {0.2f, 0.5f, 0.2f});
        }
        break;
    case B::Sawmill:   // tartak: otwarta wiata z kozłem i piłą, kłody i stosy desek
        shed(p, s * 0.7f, s * 0.55f, 3.0f);
        p.b[kWood].box({0.0f, 0.9f, 0.0f}, {3.2f, 0.25f, 0.9f}, kWhite);                         // kozioł
        p.b[kDetail].cylinder({0.0f, 1.0f, 0.0f}, 0.25f, 3.0f, 8, {0.5f, 0.35f, 0.2f});
        p.b[kDetail].box({0.4f, 1.6f, 0.0f}, {0.06f, 1.4f, 0.9f}, {0.6f, 0.62f, 0.65f});         // piła
        logPile(p, {-2.3f, 0.0f, 1.8f}, 2);
        for (int k = 0; k < 4; ++k) p.b[kWood].box({2.2f, 0.12f + k * 0.18f, 1.8f}, {2.4f, 0.15f, 1.0f}, kWhite);
        break;
    case B::Quarry:   // kamieniołom: bloki kamienia, żuraw-trójnóg, mała szopa
        house(p, s * 0.36f, s * 0.36f, 2.2f, 1.4f, false, -1.5f, 1.3f);
        for (int i = 0; i < 5; ++i) p.b[kStone].box({0.6f + (i % 3) * 1.0f, 0.4f + (i / 3) * 0.75f, -0.8f + (i % 2) * 0.3f}, {0.9f, 0.75f, 0.9f}, kWhite);
        for (int i = 0; i < 3; ++i) {
            const float a = static_cast<float>(i) * 2.094f;
            p.b[kWood].box({1.6f + std::cos(a) * 0.9f, 1.8f, 1.2f + std::sin(a) * 0.9f}, {0.15f, 3.6f, 0.15f}, kDark);
        }
        p.b[kDetail].box({1.6f, 1.6f, 1.2f}, {0.05f, 2.0f, 0.05f}, {0.4f, 0.35f, 0.3f});
        break;
    case B::Tanner:   // garbarz: chata, ramy z rozpiętymi skórami, kadzie
        house(p, s * 0.48f, s * 0.45f, 2.5f, 1.8f, false, -0.9f, 0.7f);
        for (int i = 0; i < 2; ++i) {
            const float x = 1.0f + i * 1.1f;
            p.b[kWood].box({x, 0.9f, -1.6f}, {0.08f, 1.8f, 1.4f}, kDark);
            p.b[kDetail].box({x, 1.0f, -1.6f}, {0.05f, 1.2f, 1.1f}, {0.6f, 0.42f, 0.25f});
        }
        barrel(p, {1.6f, 0.0f, 1.2f});
        barrel(p, {2.4f, 0.0f, 0.6f});
        break;
    case B::ClayPit:   // glinianka: wykop z gliną, kopce urobku, szopa
        p.b[kDetail].cylinder({0.6f, 0.0f, -0.6f}, 2.0f, 0.08f, 12, {0.45f, 0.3f, 0.2f});
        p.b[kDetail].sphere({-1.6f, 0.3f, -1.4f}, 0.8f, 4, 6, {0.7f, 0.42f, 0.28f});
        p.b[kDetail].sphere({-0.9f, 0.25f, -2.0f}, 0.6f, 4, 6, {0.72f, 0.45f, 0.3f});
        shed(p, 2.4f, 2.0f, 2.2f, -1.6f, 1.6f);
        barrel(p, {1.8f, 0.0f, 1.8f});
        break;
    case B::Scriptorium:   // skryptorium: dom z wieżyczką i dużymi oknami (praca przy świetle)
        house(p, s * 0.6f, s * 0.5f, 3.6f, 2.0f);
        p.b[kWalls].box({-s * 0.22f, 3.0f, s * 0.12f}, {1.6f, 6.0f, 1.6f}, kWhite);
        p.b[kRoof].pyramid({-s * 0.22f, 6.0f, s * 0.12f}, 2.0f, 2.0f, 1.8f, kWhite);
        p.b[kDetail].box({-s * 0.22f, 4.8f, s * 0.12f - 0.82f}, {0.5f, 0.8f, 0.1f}, {0.95f, 0.85f, 0.5f});
        break;
    case B::Library:
    case B::BookScriptorium:
        house(p, s * 0.8f, s * 0.55f, 5.0f, 2.4f);
        for (int i = -2; i <= 2; ++i) p.b[kStone].cylinder({i * s * 0.16f, 0.0f, -s * 0.28f - 0.9f}, 0.32f, 5.0f, 8, kWhite);
        p.b[kStone].box({0.0f, 5.1f, -s * 0.28f - 0.9f}, {s * 0.8f, 0.4f, 1.0f}, kWhite);          // architraw
        p.b[kStone].box({0.0f, 0.15f, -s * 0.28f - 0.9f}, {s * 0.85f, 0.3f, 1.4f}, kWhite);        // stopnie
        break;
    case B::CharcoalKiln:   // mielerz: dymiący kopiec ziemi, stos drewna
        p.b[kDetail].cone({0.6f, 0.0f, -0.4f}, 2.4f, 2.0f, 12, {0.25f, 0.22f, 0.18f});
        p.b[kDetail].cylinder({0.6f, 1.9f, -0.4f}, 0.25f, 0.4f, 6, kSoot);
        logPile(p, {-1.8f, 0.0f, 1.6f}, 2);
        p.b[kDetail].box({2.2f, 0.3f, 1.8f}, {1.2f, 0.6f, 0.8f}, kSoot);                        // worki węgla
        break;
    case B::BronzeMine:
    case B::IronMine: {   // kopalnia: pagórek ze sztolnią w drewnianej obudowie, wózek z rudą, hałda
        const Vec3 ore = t == B::IronMine ? Vec3{0.45f, 0.28f, 0.24f} : Vec3{0.6f, 0.45f, 0.3f};
        p.b[kStone].sphere({0.0f, 0.2f, 1.2f}, 2.4f, 5, 8, kWhite);
        p.b[kDetail].box({0.0f, 1.0f, -0.9f}, {1.6f, 2.0f, 0.4f}, kSoot);                           // wejście
        p.b[kWood].box({-0.95f, 1.1f, -1.1f}, {0.25f, 2.3f, 0.25f}, kWhite);
        p.b[kWood].box({0.95f, 1.1f, -1.1f}, {0.25f, 2.3f, 0.25f}, kWhite);
        p.b[kWood].box({0.0f, 2.3f, -1.1f}, {2.2f, 0.25f, 0.3f}, kWhite);
        p.b[kWood].box({0.0f, 0.05f, -2.2f}, {0.9f, 0.1f, 2.4f}, kDark);                           // tory
        p.b[kDetail].box({0.0f, 0.5f, -2.6f}, {0.9f, 0.6f, 1.0f}, {0.35f, 0.35f, 0.38f});          // wózek
        p.b[kDetail].sphere({0.0f, 0.85f, -2.6f}, 0.35f, 4, 6, ore);
        p.b[kDetail].sphere({1.9f, 0.3f, -1.8f}, 0.8f, 4, 6, ore);
        break;
    }
    case B::BronzeFoundry:
    case B::IronSmelter:   // odlewnia / huta: hala, duży piec z żarem i wysokim kominem, stos rudy
        house(p, s * 0.5f, s * 0.6f, 3.2f, 2.0f, false, -1.2f, 0.4f);
        furnace(p, {1.6f, 0.0f, -0.6f}, 1.2f, 2.6f, t == B::IronSmelter ? 4.5f : 3.0f);
        p.b[kDetail].sphere({1.8f, 0.3f, 1.8f}, 0.7f, 4, 6, t == B::IronSmelter ? Vec3{0.45f, 0.28f, 0.24f} : Vec3{0.6f, 0.45f, 0.3f});
        break;
    case B::Bronzesmith:
    case B::Toolsmith:
    case B::Armorer:   // kuźnia: otwarta z przodu, palenisko z żarem, kowadło; płatnerz - stojak z bronią
        p.b[kWalls].box({0.0f, 1.6f, s * 0.2f}, {s * 0.65f, 3.2f, s * 0.35f}, kWhite);
        p.b[kRoof].gableRoof({0.0f, 3.2f, 0.0f}, s * 0.75f, s * 0.75f, 1.8f, kWhite);
        p.b[kWood].box({-s * 0.33f, 1.6f, -s * 0.3f}, {0.25f, 3.2f, 0.25f}, kWhite);
        p.b[kWood].box({s * 0.33f, 1.6f, -s * 0.3f}, {0.25f, 3.2f, 0.25f}, kWhite);
        p.b[kStone].box({-1.0f, 0.5f, 0.0f}, {1.4f, 1.0f, 1.2f}, kWhite);
        p.b[kDetail].box({-1.0f, 1.05f, 0.0f}, {1.0f, 0.12f, 0.8f}, kGlow);
        p.b[kStone].box({-1.0f, 3.0f, 0.4f}, {0.6f, 3.0f, 0.6f}, kWhite);
        anvil(p, {0.8f, 0.0f, -0.4f});
        if (t == B::Armorer) {
            for (int i = 0; i < 3; ++i) p.b[kDetail].box({2.2f, 1.0f, -1.2f + i * 0.5f}, {0.06f, 1.6f, 0.1f}, {0.7f, 0.72f, 0.75f});
            p.b[kAccent].box({2.3f, 1.0f, 0.6f}, {0.1f, 1.0f, 0.8f}, kWhite);                      // tarcza
        }
        if (t == B::Toolsmith) crate(p, {2.0f, 0.0f, -1.6f}, 0.7f);
        break;
    case B::Watchtower:   // strażnica: wieża na palach, platforma z barierką, daszek, proporzec
        for (int i = -1; i <= 1; i += 2) {
            for (int k = -1; k <= 1; k += 2) p.b[kWood].box({i * 1.3f, 3.5f, k * 1.3f}, {0.3f, 7.0f, 0.3f}, kWhite);
        }
        p.b[kWood].box({0, 7.0f, 0}, {3.4f, 0.3f, 3.4f}, kWhite);
        p.b[kWalls].box({0, 7.7f, 0}, {3.2f, 1.1f, 3.2f}, kWhite);
        p.b[kRoof].pyramid({0, 8.3f, 0}, 4.0f, 4.0f, 2.4f, kWhite);
        p.b[kWood].box({0.0f, 3.5f, 1.4f}, {0.15f, 7.0f, 0.15f}, kDark);                           // drabina
        p.b[kWood].cylinder({0, 10.6f, 0}, 0.08f, 1.8f, 5, kDark);
        p.b[kAccent].box({0.55f, 12.0f, 0.0f}, {1.0f, 0.7f, 0.05f}, kWhite);
        break;
    case B::Shrine:   // kapliczka: kamienny cokół, filary, dach, figura
        p.b[kStone].box({0, 0.4f, 0}, {2.6f, 0.8f, 2.6f}, kWhite);
        for (int i = -1; i <= 1; i += 2) {
            for (int k = -1; k <= 1; k += 2) p.b[kStone].cylinder({i * 0.9f, 0.8f, k * 0.9f}, 0.18f, 2.0f, 6, kWhite);
        }
        p.b[kRoof].pyramid({0, 2.8f, 0}, 2.8f, 2.8f, 1.6f, kWhite);
        p.b[kDetail].cylinder({0, 0.8f, 0}, 0.25f, 1.2f, 8, {0.9f, 0.85f, 0.7f});
        p.b[kDetail].sphere({0, 2.15f, 0}, 0.2f, 4, 6, {0.9f, 0.85f, 0.7f});
        break;
    case B::StoneCircle:   // kamienny krąg: menhiry z nadprożami (trylity), ołtarz
        for (int i = 0; i < 10; ++i) {
            const float a = static_cast<float>(i) * 0.628f;
            p.b[kStone].box({std::cos(a) * 4.5f, 1.9f, std::sin(a) * 4.5f}, {1.0f, 3.8f, 0.8f}, kWhite);
            if (i % 2 == 0) {
                const float am = a + 0.314f;
                p.b[kStone].box({std::cos(am) * 4.5f, 4.0f, std::sin(am) * 4.5f}, {2.9f, 0.5f, 0.8f}, kWhite);
            }
        }
        p.b[kStone].box({0, 0.45f, 0}, {1.8f, 0.9f, 1.1f}, kWhite);
        p.b[kDetail].cone({0, 0.9f, 0}, 0.3f, 0.6f, 6, kGlow);
        break;
    case B::University:
        house(p, s * 0.85f, s * 0.55f, 7.0f, 3.0f);
        p.b[kWalls].box({s * 0.3f, 6.0f, s * 0.18f}, {3.0f, 12.0f, 3.0f}, kWhite);
        p.b[kRoof].cone({s * 0.3f, 12.0f, s * 0.18f}, 2.0f, 2.0f, 12, kWhite);                   // kopuła obserwatorium
        for (int i = -3; i <= 3; ++i) p.b[kStone].cylinder({i * 1.6f, 0.0f, -s * 0.28f - 1.0f}, 0.3f, 6.5f, 8, kWhite);
        break;
    case B::Temple:   // świątynia: bazylika z dzwonnicą
        house(p, s * 0.55f, s * 0.8f, 6.0f, 3.2f, false, 0.0f, 0.4f);
        p.b[kWalls].box({0, 6.0f, -s * 0.33f}, {2.6f, 12.0f, 2.6f}, kWhite);
        p.b[kRoof].pyramid({0, 12.0f, -s * 0.33f}, 3.2f, 3.2f, 4.0f, kWhite);
        p.b[kDetail].box({0, 10.0f, -s * 0.33f - 1.32f}, {1.0f, 1.4f, 0.1f}, kSoot);               // okno dzwonu
        p.b[kDetail].cylinder({0, 16.0f, -s * 0.33f}, 0.06f, 1.2f, 4, {0.85f, 0.75f, 0.3f});
        break;
    case B::Bathhouse:   // łaźnia: budynek z basenem pod kolumnadą
        house(p, s * 0.4f, s * 0.6f, 3.4f, 1.8f, true, -s * 0.2f, 0.0f);
        p.b[kStone].box({s * 0.18f, 0.25f, 0.0f}, {3.0f, 0.5f, 4.0f}, kWhite);
        p.b[kDetail].box({s * 0.18f, 0.45f, 0.0f}, {2.4f, 0.12f, 3.4f}, kWater);
        for (int k = -1; k <= 1; k += 2) {
            for (int i = -1; i <= 1; i += 2) p.b[kStone].cylinder({s * 0.18f + i * 1.4f, 0.5f, k * 1.9f}, 0.2f, 2.6f, 6, kWhite);
        }
        break;
    case B::WheatFarm: case B::BarleyFarm: case B::HopFarm: case B::FlaxFarm: {   // farma: stodoła z wysokim dachem, silos / chmielnik
        p.b[kWalls].box({-0.6f, 1.8f, 0.4f}, {3.6f, 3.6f, 4.0f}, kWhite);
        p.b[kRoof].gableRoof({-0.6f, 3.6f, 0.4f}, 4.2f, 4.6f, 2.8f, kWhite);
        p.b[kWood].box({-0.6f, 1.4f, -1.62f}, {2.0f, 2.8f, 0.12f}, kDark);                          // wrota
        const Vec3 crop = t == B::HopFarm ? Vec3{0.35f, 0.65f, 0.25f} : t == B::FlaxFarm ? Vec3{0.45f, 0.55f, 0.85f} : Vec3{0.9f, 0.78f, 0.3f};
        if (t == B::HopFarm) {
            for (int i = 0; i < 3; ++i) {
                p.b[kWood].box({2.0f, 2.0f, -1.5f + i * 1.3f}, {0.12f, 4.0f, 0.12f}, kDark);
                p.b[kDetail].cone({2.0f, 0.2f, -1.5f + i * 1.3f}, 0.35f, 3.4f, 6, crop);
            }
        } else {
            p.b[kWood].cylinder({2.0f, 0.0f, 1.0f}, 0.9f, 4.0f, 10, kWhite);                        // silos
            p.b[kRoof].cone({2.0f, 4.0f, 1.0f}, 1.0f, 1.2f, 10, kWhite);
            p.b[kDetail].box({2.0f, 0.4f, -1.6f}, {1.2f, 0.8f, 0.9f}, crop);                         // snopki
        }
        break;
    }
    case B::SheepFarm:   // owczarnia: niska obora i zagroda z owcami
        house(p, s * 0.55f, s * 0.4f, 2.2f, 1.6f, false, -0.6f, 1.2f);
        fence(p, 0.4f, -1.2f, 4.6f, 2.4f);
        for (int i = 0; i < 3; ++i) p.b[kDetail].sphere({-0.8f + i * 1.2f, 0.5f, -1.2f}, 0.42f, 4, 6, {0.95f, 0.95f, 0.9f});
        break;
    case B::Mill:   // młyn: kamienna wieża wiatraka, cztery śmigła
        p.b[kStone].cylinder({0, 0, 0}, 2.2f, 6.5f, 12, kWhite, 1.6f);
        p.b[kRoof].cone({0, 6.5f, 0}, 1.9f, 2.0f, 12, kWhite);
        p.b[kWood].box({0, 1.0f, -2.05f}, {1.0f, 2.0f, 0.15f}, kDark);
        p.b[kWood].box({0, 6.0f, -2.2f}, {0.5f, 10.0f, 0.12f}, kWhite);
        p.b[kWood].box({0, 6.0f, -2.2f}, {10.0f, 0.5f, 0.12f}, kWhite);
        p.b[kDetail].box({0, 8.5f, -2.25f}, {0.9f, 4.0f, 0.05f}, {0.9f, 0.88f, 0.8f});              // płótno śmigieł
        p.b[kDetail].box({2.5f, 6.0f, -2.25f}, {4.0f, 0.9f, 0.05f}, {0.9f, 0.88f, 0.8f});
        break;
    case B::Bakery:   // piekarnia: dom i duży kopułowy piec chlebowy z żarem
        house(p, s * 0.5f, s * 0.55f, 3.0f, 2.0f, true, -1.0f, 0.2f);
        p.b[kStone].sphere({1.7f, 0.6f, -0.6f}, 1.3f, 5, 8, kWhite);
        p.b[kDetail].box({1.7f, 0.6f, -1.85f}, {0.6f, 0.5f, 0.15f}, kGlow);
        crate(p, {1.8f, 0.0f, 1.6f}, 0.6f);
        break;
    case B::Brewery:   // browar: dom i kadzie / beczki
        house(p, s * 0.55f, s * 0.55f, 3.4f, 2.2f, true, -0.9f, 0.4f);
        p.b[kWood].cylinder({1.8f, 0.0f, -0.4f}, 0.9f, 1.8f, 10, kWhite);
        for (int i = 0; i < 3; ++i) barrel(p, {1.2f + i * 0.8f, 0.0f, 1.8f});
        break;
    case B::Tavern:   // tawerna: piętrowa, szyld na wysięgniku, ława i beczki przed wejściem
        house(p, s * 0.7f, s * 0.6f, 5.0f, 2.4f, true);
        p.b[kWood].box({-1.8f, 3.0f, -s * 0.3f - 0.6f}, {0.1f, 0.1f, 1.2f}, kDark);
        p.b[kDetail].box({-1.8f, 2.5f, -s * 0.3f - 1.1f}, {0.8f, 0.7f, 0.06f}, {0.85f, 0.6f, 0.15f});   // szyld (kufel)
        p.b[kWood].box({1.5f, 0.45f, -s * 0.3f - 1.0f}, {2.0f, 0.12f, 0.5f}, kWhite);
        barrel(p, {2.6f, 0.0f, -s * 0.3f - 0.6f});
        break;
    case B::Spinnery:   // przędzalnia: dom i koło przędzalnicze
        house(p, s * 0.55f, s * 0.55f, 3.0f, 2.0f, false, -0.8f, 0.4f);
        p.b[kDetail].cylinder({1.8f, 1.0f, -1.0f}, 0.8f, 0.12f, 12, {0.5f, 0.35f, 0.2f});
        p.b[kWood].box({1.8f, 0.5f, -1.0f}, {0.15f, 1.0f, 0.15f}, kDark);
        p.b[kDetail].sphere({1.8f, 0.4f, 0.3f}, 0.45f, 4, 6, {0.95f, 0.95f, 0.9f});                  // kłębek wełny
        break;
    case B::Tailor:   // krawiec: dom i sznur z kolorowymi ubraniami
        house(p, s * 0.55f, s * 0.55f, 3.2f, 2.0f, false, -0.8f, 0.4f);
        p.b[kWood].box({1.9f, 1.1f, -1.8f}, {0.1f, 2.2f, 0.1f}, kDark);
        p.b[kWood].box({1.9f, 1.1f, 1.2f}, {0.1f, 2.2f, 0.1f}, kDark);
        for (int i = 0; i < 3; ++i) {
            const Vec3 c = i == 0 ? Vec3{0.7f, 0.2f, 0.2f} : i == 1 ? Vec3{0.2f, 0.3f, 0.7f} : Vec3{0.85f, 0.75f, 0.3f};
            p.b[kDetail].box({1.9f, 1.6f, -1.1f + i * 0.9f}, {0.05f, 0.9f, 0.6f}, c);
        }
        break;
    case B::LinenWeaver:   // tkacz lnu: dom i krosno z białym płótnem
        house(p, s * 0.55f, s * 0.55f, 3.0f, 2.0f, false, -0.8f, 0.4f);
        p.b[kWood].box({1.8f, 0.9f, -0.6f}, {1.4f, 1.8f, 0.15f}, kDark);
        p.b[kDetail].box({1.8f, 1.0f, -0.65f}, {1.1f, 1.2f, 0.05f}, {0.92f, 0.9f, 0.82f});
        break;
    case B::AshKiln:   // popielnik: mały piec i kupki popiołu
        furnace(p, {0.8f, 0.0f, -0.4f}, 1.0f, 1.8f, 1.5f);
        p.b[kDetail].sphere({-1.4f, 0.25f, 0.8f}, 0.7f, 4, 6, {0.75f, 0.75f, 0.72f});
        p.b[kDetail].sphere({-0.4f, 0.2f, 1.6f}, 0.5f, 4, 6, {0.7f, 0.7f, 0.68f});
        break;
    case B::SandPit:   // piaskownia: wykop i kopce piasku, taczka
        p.b[kDetail].cylinder({0.4f, 0.0f, -0.4f}, 2.0f, 0.08f, 12, {0.75f, 0.65f, 0.45f});
        p.b[kDetail].sphere({-1.6f, 0.3f, 1.4f}, 0.9f, 4, 6, {0.9f, 0.82f, 0.6f});
        p.b[kDetail].sphere({1.4f, 0.25f, 1.7f}, 0.7f, 4, 6, {0.88f, 0.8f, 0.58f});
        p.b[kWood].box({0.0f, 0.4f, 1.8f}, {0.8f, 0.4f, 1.2f}, kWhite);
        break;
    case B::Glassworks:   // huta szkła: hala i stożkowy piec szklarski z żarem
        house(p, s * 0.5f, s * 0.6f, 3.2f, 2.0f, false, -1.2f, 0.4f);
        p.b[kStone].cone({1.5f, 0.0f, -0.4f}, 1.6f, 4.8f, 12, kWhite);
        p.b[kDetail].box({1.5f, 0.6f, -1.85f}, {0.7f, 0.6f, 0.15f}, kGlow);
        p.b[kDetail].sphere({1.8f, 0.3f, 1.8f}, 0.3f, 4, 6, {0.6f, 0.85f, 0.95f});
        break;
    case B::PaperMill:   // papiernia: dom i koło wodne
        house(p, s * 0.55f, s * 0.6f, 3.4f, 2.0f, false, -0.6f, 0.2f);
        p.b[kWood].cylinder({s * 0.38f, 1.6f, 0.0f}, 1.6f, 0.4f, 12, kWhite);
        p.b[kDetail].box({s * 0.38f + 0.2f, 1.6f, 0.0f}, {0.1f, 3.0f, 0.3f}, {0.4f, 0.3f, 0.2f});
        break;
    case B::Warehouse:   // skład: długa szopa, skrzynie i beczki
        house(p, s * 0.8f, s * 0.5f, 3.6f, 2.4f, false, 0.0f, 0.8f);
        p.b[kWood].box({0.0f, 1.6f, -s * 0.25f + 0.75f - 0.06f}, {3.0f, 3.2f, 0.12f}, kDark);
        for (int i = 0; i < 4; ++i) crate(p, {-3.0f + i * 1.0f, 0.0f, -2.8f});
        crate(p, {-2.5f, 0.8f, -2.8f});
        for (int i = 0; i < 3; ++i) barrel(p, {1.6f + i * 0.9f, 0.0f, -2.8f});
        break;
    default:
        house(p, s * 0.6f, s * 0.55f, 3.0f, 2.0f);
        break;
    }
    return p;
}

// Materiał części: epoka i rodzaj budynku decydują o ścianach i dachu (Ep. I drewno i strzecha,
// Ep. II tynk / cegła i dachówka; kamienne budynki władzy).
MaterialHandle partMaterial(const AppMaterials& m, BuildingType t, int part) {
    const BuildingDef& d = buildingDef(t);
    using B = BuildingType;
    const bool stoneHall = t == B::TownHall || t == B::Library || t == B::Temple || t == B::University || t == B::Watchtower;
    switch (part) {
    case kWalls:
        if (stoneHall) return m.stone;
        if (t == B::Townhouse || t == B::Tavern || t == B::Bathhouse || t == B::Mill) return m.plaster;
        if (t == B::Brickworks || t == B::Glassworks || t == B::IronSmelter) return m.brick;
        return d.epoch >= 2 ? m.plaster : m.planks;
    case kRoof: return d.epoch >= 2 || stoneHall ? m.tiles : m.thatch;
    case kWood: return m.planks;
    case kStone: return m.stone;
    default: return m.solid;
    }
}

} // namespace

// Nazwa siatki części budynku (frakcja wpływa tylko na akcent - proporzec, markizy).
std::string ImperiumApp::buildingMesh(BuildingType t, int faction, int part) const {
    return "imp_b" + std::to_string(bi(t)) + "_" + std::to_string(part) + (part == kAccent ? "_f" + std::to_string(faction) : "");
}

// Wszystkie siatki: budynki (części), rusztowanie, ludzie (tragarz, pracownik), towar, flaga, skały, uprawy.
void ImperiumApp::buildMeshes() {
    auto* mm = engine_.getMeshManager();
    const Vec3 factionColor[kFactionCount] = {{0.2f, 0.35f, 0.85f}, {0.85f, 0.2f, 0.18f}};
    for (int t = 0; t < kBuildingTypeCount; ++t) {
        BuildingParts p = buildingModel(static_cast<BuildingType>(t));
        for (int part = 0; part < kPartCount; ++part) {
            if (part == kAccent) {
                for (int f = 0; f < kFactionCount; ++f) {
                    MeshData data = p.b[part].build();
                    for (auto& v : data.vertices) v.color = {factionColor[f].x, factionColor[f].y, factionColor[f].z};
                    mm->loadMesh(buildingMesh(static_cast<BuildingType>(t), f, part),
                                 data.vertices.empty() ? MeshBuilder{}.box({0, -10, 0}, {0.01f, 0.01f, 0.01f}, kWhite).build() : data);
                }
            } else {
                MeshData data = p.b[part].build();
                if (data.vertices.empty()) data = MeshBuilder{}.box({0, -10, 0}, {0.01f, 0.01f, 0.01f}, kWhite).build();
                mm->loadMesh(buildingMesh(static_cast<BuildingType>(t), 0, part), data);
            }
        }
    }
    // Rusztowanie placu budowy (deski) i fundament.
    {
        MeshBuilder b;
        b.setUvScale(2.0f);
        for (int i = -1; i <= 1; i += 2) {
            for (int k = -1; k <= 1; k += 2) b.box({i * 2.2f, 1.6f, k * 2.2f}, {0.2f, 3.2f, 0.2f}, kWhite);
        }
        b.box({0, 3.2f, 0}, {4.8f, 0.15f, 0.3f}, kWhite);
        b.box({0, 1.6f, -2.2f}, {4.6f, 0.15f, 0.3f}, kWhite);
        mm->loadMesh("imp_scaffold", b.build());
    }
    // Człowiek: nogi, tunika (kolor wg roli), głowa, ręce. Skala ok. 1,7 m.
    auto person = [&](const std::string& name, Vec3 tunic, Vec3 hat) {
        MeshBuilder b;
        b.box({-0.13f, 0.4f, 0}, {0.16f, 0.8f, 0.18f}, {0.3f, 0.25f, 0.2f});
        b.box({0.13f, 0.4f, 0}, {0.16f, 0.8f, 0.18f}, {0.3f, 0.25f, 0.2f});
        b.cylinder({0, 0.75f, 0}, 0.28f, 0.7f, 8, tunic, 0.22f);
        b.box({-0.34f, 1.1f, 0}, {0.12f, 0.5f, 0.12f}, tunic);
        b.box({0.34f, 1.1f, 0}, {0.12f, 0.5f, 0.12f}, tunic);
        b.sphere({0, 1.6f, 0}, 0.17f, 6, 8, {0.9f, 0.72f, 0.58f});
        b.cylinder({0, 1.68f, 0}, 0.2f, 0.1f, 8, hat);
        mm->loadMesh(name, b.build());
    };
    person("imp_carrier", {0.55f, 0.45f, 0.3f}, {0.5f, 0.4f, 0.25f});
    person("imp_worker", {0.35f, 0.45f, 0.3f}, {0.6f, 0.55f, 0.35f});
    person("imp_builder", {0.65f, 0.55f, 0.35f}, {0.85f, 0.75f, 0.3f});
    // Towar: skrzynka w kolorze towaru (kolor wierzchołków nadpisany przez instancję - osobna siatka na towar).
    for (int g = 1; g < kGoodCount; ++g) {
        MeshBuilder b;
        b.box({0, 0.18f, 0}, {0.42f, 0.36f, 0.42f}, goodColor(static_cast<Good>(g)));
        mm->loadMesh("imp_good_" + std::to_string(g), b.build());
    }
    // Flaga: drzewce i płachta w kolorze frakcji.
    for (int f = 0; f < kFactionCount; ++f) {
        MeshBuilder b;
        b.cylinder({0, 0, 0}, 0.06f, 2.6f, 6, {0.4f, 0.3f, 0.2f});
        b.box({0.4f, 2.25f, 0}, {0.75f, 0.5f, 0.04f}, factionColor[f]);
        mm->loadMesh("imp_flag_" + std::to_string(f), b.build());
    }
    // Skała, sadzonka, uprawy (zboże, chmiel, len, owce - pastwisko).
    {
        MeshBuilder b;
        b.setUvScale(1.5f);
        b.sphere({0, 0.6f, 0}, 1.2f, 4, 6, kWhite);
        b.sphere({0.8f, 0.4f, 0.4f}, 0.8f, 4, 6, kWhite);
        mm->loadMesh("imp_rock", b.build());
    }
    {
        MeshBuilder b;
        b.cylinder({0, 0, 0}, 0.08f, 0.8f, 5, {0.4f, 0.3f, 0.2f});
        b.cone({0, 0.5f, 0}, 0.5f, 1.2f, 6, {0.25f, 0.5f, 0.2f});
        mm->loadMesh("imp_sapling", b.build());
    }
    {
        MeshBuilder b;
        b.setUvScale(3.0f);
        b.box({0, 0.05f, 0}, {kPlotSize * kCellSize - 0.4f, 0.1f, kPlotSize * kCellSize - 0.4f}, kWhite);
        mm->loadMesh("imp_plot", b.build());
    }
    auto crop = [&](const std::string& name, Vec3 color) {
        MeshBuilder b;
        const float half = kPlotSize * kCellSize * 0.5f - 0.6f;
        for (float x = -half; x <= half; x += 0.9f) {
            for (float z = -half; z <= half; z += 0.9f) b.cone({x, 0.1f, z}, 0.22f, 1.0f, 4, color);
        }
        mm->loadMesh(name, b.build());
    };
    crop("imp_crop_wheat", {0.9f, 0.78f, 0.3f});
    crop("imp_crop_barley", {0.8f, 0.75f, 0.4f});
    crop("imp_crop_hops", {0.35f, 0.65f, 0.25f});
    crop("imp_crop_flax", {0.45f, 0.55f, 0.85f});
    {
        MeshBuilder b;   // owce na pastwisku
        for (int i = 0; i < 5; ++i) {
            const float x = -2.5f + static_cast<float>(i % 3) * 2.4f, z = -2.0f + static_cast<float>(i / 3) * 3.0f;
            b.sphere({x, 0.55f, z}, 0.45f, 4, 6, {0.95f, 0.95f, 0.9f});
            b.sphere({x + 0.45f, 0.7f, z}, 0.18f, 4, 6, {0.2f, 0.2f, 0.2f});
        }
        mm->loadMesh("imp_crop_sheep", b.build());
    }
}

} // namespace imperium
