// Impostory dalekich modeli (opis w impostor.h): prostokąty, wypiekanie atlasu, obróbka tekstur na CPU.
#include "object/impostor.h"
#include "core/env.h"

#include <algorithm>
#include <cmath>
#include <chrono>

#include "app/engine.h"
#include "core/logger.h"
#include "render/mesh_manager.h"
#include "object/static_model.h"
#include "platform/image_loader.h"
#include "render/impostor_bake.h"
#include "render/material_manager.h"
#include "render/renderer.h"

namespace engine3d {

namespace {

constexpr uint32_t kColumns = 4;   // atlas 4 x 2: 6 widoków dookoła + widok z góry (+ jedna pusta klatka)
constexpr uint32_t kRows = 2;
constexpr float kFrameMargin = 1.04f;   // zapas wokół modelu w klatce - obrys nie dotyka brzegu klatki

// Piksel RGBA w liczbach 0..1.
struct Texel {
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
};

// Piksele RGBA 8 bit -> float 0..1 (uśrednianie mipmap liczymy w float, bez błędów zaokrągleń).
std::vector<Texel> toFloat(const std::vector<uint8_t>& rgba) {
    std::vector<Texel> out(rgba.size() / 4);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = {rgba[i * 4] / 255.0f, rgba[i * 4 + 1] / 255.0f, rgba[i * 4 + 2] / 255.0f, rgba[i * 4 + 3] / 255.0f};
    return out;
}

// Odwrotnie: float 0..1 -> bajty (z zaokrągleniem i obcięciem zakresu).
std::vector<uint8_t> toBytes(const std::vector<Texel>& texels) {
    std::vector<uint8_t> out(texels.size() * 4);
    auto byte = [](float v) { return static_cast<uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
    for (size_t i = 0; i < texels.size(); ++i) {
        out[i * 4] = byte(texels[i].r);
        out[i * 4 + 1] = byte(texels[i].g);
        out[i * 4 + 2] = byte(texels[i].b);
        out[i * 4 + 3] = byte(texels[i].a);
    }
    return out;
}

// Zmniejszenie o połowę (blok 2x2 -> 1 piksel). Kolor ważony wagą (alfą koloru albo osobnymi wagami) - piksele tła
// nie przyciemniają brzegu; normal = true: xyz jako wektor (dekodowanie, uśrednienie, normalizacja).
std::vector<Texel> halve(const std::vector<Texel>& src, const std::vector<float>& weights, uint32_t w, uint32_t h,
                         uint32_t factor, bool normal) {
    const uint32_t nw = w / factor, nh = h / factor;
    std::vector<Texel> out(size_t{nw} * nh);
    for (uint32_t y = 0; y < nh; ++y) {
        for (uint32_t x = 0; x < nw; ++x) {
            Texel sum, plain;
            float wsum = 0.0f;
            for (uint32_t dy = 0; dy < factor; ++dy) {
                for (uint32_t dx = 0; dx < factor; ++dx) {
                    const size_t i = size_t{y * factor + dy} * w + x * factor + dx;
                    const Texel& t = src[i];
                    const float k = weights[i];
                    Texel v = t;
                    if (normal) v = {t.r * 2.0f - 1.0f, t.g * 2.0f - 1.0f, t.b * 2.0f - 1.0f, t.a};
                    sum.r += v.r * k;
                    sum.g += v.g * k;
                    sum.b += v.b * k;
                    plain.r += v.r;
                    plain.g += v.g;
                    plain.b += v.b;
                    plain.a += t.a;
                    wsum += k;
                }
            }
            const float n = static_cast<float>(factor * factor);
            Texel& o = out[size_t{y} * nw + x];
            o = wsum > 1e-6f ? Texel{sum.r / wsum, sum.g / wsum, sum.b / wsum, 0.0f}
                             : Texel{plain.r / n, plain.g / n, plain.b / n, 0.0f};
            o.a = plain.a / n;
            if (normal) {
                const float len = std::sqrt(o.r * o.r + o.g * o.g + o.b * o.b);
                const Vec3 v = len > 1e-4f ? Vec3{o.r / len, o.g / len, o.b / len} : Vec3{0.0f, 0.0f, 1.0f};
                o = {v.x * 0.5f + 0.5f, v.y * 0.5f + 0.5f, v.z * 0.5f + 0.5f, 1.0f};
            }
        }
    }
    return out;
}

// Zmniejszenie mapy wag (krycia) `factor` razy: średnia z bloku factor x factor - wagi do mipmap uśrednianych wg krycia.
std::vector<float> halveWeights(const std::vector<float>& w0, uint32_t w, uint32_t h, uint32_t factor) {
    const uint32_t nw = w / factor, nh = h / factor;
    std::vector<float> out(size_t{nw} * nh, 0.0f);
    for (uint32_t y = 0; y < nh; ++y)
        for (uint32_t x = 0; x < nw; ++x) {
            float s = 0.0f;
            for (uint32_t dy = 0; dy < factor; ++dy)
                for (uint32_t dx = 0; dx < factor; ++dx) s += w0[size_t{y * factor + dy} * w + x * factor + dx];
            out[size_t{y} * nw + x] = s / static_cast<float>(factor * factor);
        }
    return out;
}

// "Rozlanie" koloru poza obrys: piksele tła (waga 0) dostają średnią sąsiadów, którzy już mają kolor - kilka
// przejść, każde poszerza obrys o piksel. Alfa się nie zmienia; filtrowanie tekstury i mipmapy przy brzegu liścia
// mieszają wtedy kolor liścia z kolorem liścia, a nie z czarnym tłem (ciemna obwódka).
void dilate(std::vector<Texel>& texels, const std::vector<float>& weights, uint32_t w, uint32_t h, int passes) {
    std::vector<uint8_t> known(texels.size());
    for (size_t i = 0; i < texels.size(); ++i) known[i] = weights[i] > 0.0f ? 1 : 0;
    std::vector<uint8_t> next = known;
    for (int pass = 0; pass < passes; ++pass) {
        bool changed = false;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                const size_t i = size_t{y} * w + x;
                if (known[i]) continue;
                Texel sum;
                int n = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = static_cast<int>(x) + dx, ny = static_cast<int>(y) + dy;
                        if (nx < 0 || ny < 0 || nx >= static_cast<int>(w) || ny >= static_cast<int>(h)) continue;
                        const size_t j = size_t(ny) * w + size_t(nx);
                        if (!known[j]) continue;
                        sum.r += texels[j].r;
                        sum.g += texels[j].g;
                        sum.b += texels[j].b;
                        ++n;
                    }
                if (n == 0) continue;
                texels[i].r = sum.r / static_cast<float>(n);
                texels[i].g = sum.g / static_cast<float>(n);
                texels[i].b = sum.b / static_cast<float>(n);
                next[i] = 1;
                changed = true;
            }
        }
        known = next;
        if (!changed) break;
    }
}

// Krycie kafla atlasu: ułamek pikseli z alfą (razy scale) powyżej progu alpha-testu. Mipmapy dobierają skalę alfy tak,
// żeby krycie było jak na pełnym poziomie - inaczej dalekie drzewo "łysieje" (uśrednione liście spadają pod próg).
float coverage(const std::vector<Texel>& t, uint32_t w, uint32_t fs, uint32_t col, uint32_t row, float cutoff,
               float scale) {
    uint32_t hit = 0;
    for (uint32_t y = row * fs; y < (row + 1) * fs; ++y)
        for (uint32_t x = col * fs; x < (col + 1) * fs; ++x)
            if (std::min(1.0f, t[size_t{y} * w + x].a * scale) >= cutoff) ++hit;
    return static_cast<float>(hit) / static_cast<float>(fs * fs);
}

// Liczba mipmap dla kafla frameSize: aż do 1 piksela (128 -> 8 poziomów). Mipmapy liczone w obrębie kafla, nie całego
// atlasu - kolor sąsiedniego kafla nie przecieka.
uint32_t mipCountForFrame(uint32_t frameSize) {
    uint32_t n = 1;
    while ((frameSize >> (n - 1)) > 1) ++n;
    return n;
}

} // namespace

std::vector<ImpostorCard> impostorCards(const Vec3& boundsMin, const Vec3& boundsMax, float radius,
                                        const ImpostorSettings& settings) {
    const float height = boundsMax.y - boundsMin.y;
    const Vec3 axis{(boundsMin.x + boundsMax.x) * 0.5f, (boundsMin.y + boundsMax.y) * 0.5f,
                    (boundsMin.z + boundsMax.z) * 0.5f};
    const float halfRight = radius * kFrameMargin, halfUp = height * 0.5f * kFrameMargin;
    // Dwie strony tej samej płaszczyzny leżą o włos od siebie, każda bliżej swojego patrzącego - z przodu wygrywa
    // test głębokości przednia (tam, gdzie jej piksele są odrzucane, tylna ma ten sam obrys - lustrzany widok).
    const float sideOffset = 0.002f * radius;
    std::vector<ImpostorCard> cards;
    for (uint32_t k = 0; k < 6; ++k) {
        const float a = static_cast<float>(k) * (3.14159265f / 3.0f);   // co 60°: płaszczyzny 0..2 i ich tył 3..5
        const Vec3 toViewer{std::sin(a), 0.0f, std::cos(a)};
        const Vec3 right{std::cos(a), 0.0f, -std::sin(a)};               // "w prawo" dla patrzącego z toViewer
        cards.push_back({axis + toViewer * sideOffset, right * halfRight, Vec3{0.0f, halfUp, 0.0f}, toViewer, k});
    }
    if (settings.topView) {
        const Vec3 center{axis.x, boundsMin.y + settings.topHeight * height, axis.z};
        // Z góry: "w prawo" = +X, "w górę" obrazu = -Z (tak, by prawo, góra i kierunek do patrzącego tworzyły
        // ten sam układ co w widokach z boku).
        cards.push_back({center, Vec3{halfRight, 0.0f, 0.0f}, Vec3{0.0f, 0.0f, -halfRight}, Vec3{0.0f, 1.0f, 0.0f}, 6});
    }
    return cards;
}

MeshData buildImpostorMesh(const std::vector<ImpostorCard>& cards, uint32_t columns, uint32_t rows) {
    MeshData mesh;
    for (const ImpostorCard& c : cards) {
        const float u0 = static_cast<float>(c.frame % columns) / static_cast<float>(columns);
        const float u1 = u0 + 1.0f / static_cast<float>(columns);
        const float v0 = static_cast<float>(c.frame / columns) / static_cast<float>(rows);   // góra klatki
        const float v1 = v0 + 1.0f / static_cast<float>(rows);
        const auto base = static_cast<uint32_t>(mesh.vertices.size());
        // Kolejność jak MeshBuilder::makeQuad: przeciwnie do wskazówek zegara, patrząc od strony toViewer.
        const Vec3 corners[4] = {c.center - c.right - c.up, c.center + c.right - c.up, c.center + c.right + c.up,
                                 c.center - c.right + c.up};
        const float uv[4][2] = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
        for (int i = 0; i < 4; ++i) {
            Vertex v{};
            v.position = {corners[i].x, corners[i].y, corners[i].z};
            v.normal = {c.toViewer.x, c.toViewer.y, c.toViewer.z};
            v.color = {1.0f, 1.0f, 1.0f};
            v.texCoord = {uv[i][0], uv[i][1]};
            mesh.vertices.push_back(v);
        }
        for (uint32_t i : {0u, 1u, 2u, 2u, 3u, 0u}) mesh.indices.push_back(base + i);
    }
    return mesh;
}

float impostorCoverage(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t frameSize, uint32_t column,
                       uint32_t row, float cutoff) {
    uint32_t hit = 0;
    for (uint32_t y = row * frameSize; y < (row + 1) * frameSize; ++y)
        for (uint32_t x = column * frameSize; x < (column + 1) * frameSize; ++x)
            if (static_cast<float>(rgba[(size_t{y} * width + x) * 4 + 3]) >= cutoff * 255.0f) ++hit;
    return static_cast<float>(hit) / static_cast<float>(frameSize * frameSize);
}

std::vector<std::vector<uint8_t>> impostorMips(const std::vector<uint8_t>& level0, uint32_t width, uint32_t height,
                                               uint32_t frameSize, bool colorWithAlpha, float cutoff,
                                               const std::vector<uint8_t>* weights) {
    std::vector<std::vector<uint8_t>> out{level0};
    std::vector<Texel> chain = toFloat(level0);   // poziom bez skalowania alfy - z niego liczymy następny
    std::vector<float> wts(chain.size());
    if (weights) {
        for (size_t i = 0; i < wts.size(); ++i) wts[i] = (*weights)[i * 4 + 3] / 255.0f;
    } else {
        for (size_t i = 0; i < wts.size(); ++i) wts[i] = colorWithAlpha ? chain[i].a : 1.0f;
    }
    const uint32_t columns = width / frameSize, rows = height / frameSize;
    // Pokrycie każdej klatki na poziomie 0 - cel dla mniejszych poziomów.
    std::vector<float> target(size_t{columns} * rows);
    for (uint32_t r = 0; r < rows; ++r)
        for (uint32_t c = 0; c < columns; ++c) target[size_t{r} * columns + c] = coverage(chain, width, frameSize, c, r, cutoff, 1.0f);

    uint32_t w = width, h = height, fs = frameSize;
    const uint32_t levels = mipCountForFrame(frameSize);
    for (uint32_t level = 1; level < levels; ++level) {
        chain = halve(chain, wts, w, h, 2, !colorWithAlpha);
        wts = halveWeights(wts, w, h, 2);
        w /= 2;
        h /= 2;
        fs /= 2;
        dilate(chain, wts, w, h, 2);   // brzeg obrysu na tym poziomie znów ma kolor sąsiadów, nie średnią z tłem
        std::vector<Texel> scaled = chain;
        if (colorWithAlpha) {
            // Alfa razy s, gdzie s (szukane połowieniem przedziału) daje w klatce to samo pokrycie co poziom 0.
            for (uint32_t r = 0; r < rows; ++r) {
                for (uint32_t c = 0; c < columns; ++c) {
                    const float goal = target[size_t{r} * columns + c];
                    if (goal <= 0.0f) continue;
                    float lo = 0.25f, hi = 16.0f;
                    for (int it = 0; it < 24; ++it) {
                        const float mid = 0.5f * (lo + hi);
                        if (coverage(chain, w, fs, c, r, cutoff, mid) < goal) lo = mid;
                        else hi = mid;
                    }
                    for (uint32_t y = r * fs; y < (r + 1) * fs; ++y)
                        for (uint32_t x = c * fs; x < (c + 1) * fs; ++x) {
                            float& a = scaled[size_t{y} * w + x].a;
                            a = std::min(1.0f, a * hi);
                        }
                }
            }
        }
        out.push_back(toBytes(scaled));
    }
    return out;
}

bool addStaticModelImpostor(Engine& engine, StaticModel& model, const ImpostorSettings& settings) {
    if (!model.valid() || model.height() <= 0.0f) return false;
    const auto started = std::chrono::steady_clock::now();
    Renderer* renderer = engine.getRenderer();
    MaterialManager* materials = engine.getMaterialManager();

    // Promień poziomy: najdalszy wierzchołek od osi środka granic (walec obejmujący model).
    const Vec3 axis = (model.boundsMin + model.boundsMax) * 0.5f;
    float radius = 0.0f;
    ImpostorBakeRequest request;
    const Material* mainMaterial = nullptr;
    size_t mainTriangles = 0;
    for (const StaticModelPart& part : model.parts) {
        if (!part.cpuMesh) continue;
        for (const Vertex& v : part.cpuMesh->vertices) {
            const float dx = v.position[0] - axis.x, dz = v.position[2] - axis.z;
            radius = std::max(radius, std::sqrt(dx * dx + dz * dz));
        }
        const Material* m = materials->get(part.material);
        ImpostorBakeMesh mesh;
        mesh.mesh = part.cpuMesh.get();
        if (m) {
            mesh.texture = m->textureHandle;
            mesh.color = m->color;
            mesh.alphaCutoff = m->alphaCutoff;
            if (part.cpuMesh->indices.size() > mainTriangles) {
                mainTriangles = part.cpuMesh->indices.size();
                mainMaterial = m;
            }
        }
        request.meshes.push_back(mesh);
    }
    if (request.meshes.empty() || radius <= 0.0f) {
        LOG_WARN("Impostor: model bez siatek w pamięci CPU - pomijam");
        return false;
    }

    // Kierunki wypiekania = kierunki prostokątów; rzut obejmuje cały model (środek w osi, głębokość z zapasem).
    const std::vector<ImpostorCard> cards = impostorCards(model.boundsMin, model.boundsMax, radius, settings);
    const uint32_t ss = std::max(1u, settings.supersample);
    request.frameSize = settings.frameSize * ss;
    request.columns = kColumns;
    request.rows = kRows;
    for (const ImpostorCard& c : cards) {
        ImpostorBakeView view;
        view.origin = axis;
        view.halfRight = length(c.right);
        view.halfUp = length(c.up);
        view.right = c.right * (1.0f / view.halfRight);
        view.up = c.up * (1.0f / view.halfUp);
        view.toViewer = c.toViewer;
        view.halfDepth = (c.toViewer.y > 0.5f ? model.height() * 0.5f : radius) * 1.05f;
        request.views.push_back(view);
    }
    ImpostorBakeResult baked;
    if (!renderer->bakeImpostor(request, baked)) return false;

    // Uśrednienie supersamplingu (gładkie brzegi i pokrycie ułamkowe), rozlanie kolorów, mipmapy.
    std::vector<Texel> albedo = toFloat(baked.albedo), normal = toFloat(baked.normal);
    std::vector<float> coverageWeights(albedo.size());
    for (size_t i = 0; i < albedo.size(); ++i) coverageWeights[i] = albedo[i].a;
    uint32_t w = baked.width, h = baked.height;
    if (ss > 1) {
        albedo = halve(albedo, coverageWeights, w, h, ss, false);
        normal = halve(normal, coverageWeights, w, h, ss, true);
        w /= ss;
        h /= ss;
        coverageWeights.resize(albedo.size());
        for (size_t i = 0; i < albedo.size(); ++i) coverageWeights[i] = albedo[i].a;
    }
    // Kilka pikseli wystarczy: mniejsze poziomy mipmap rozlewają kolor same (impostorMips).
    dilate(albedo, coverageWeights, w, h, 4);
    dilate(normal, coverageWeights, w, h, 4);
    const std::vector<uint8_t> albedoBytes = toBytes(albedo);
    const auto albedoMips = impostorMips(albedoBytes, w, h, settings.frameSize, true, settings.alphaCutoff);
    const auto normalMips = impostorMips(toBytes(normal), w, h, settings.frameSize, false, 0.0f, &albedoBytes);

    const std::string name = model.parts[0].meshName + "_impostor";
    // ENGINE_IMPOSTOR_DUMP=<katalog>: atlasy do plików PNG (podgląd, co wypiekł renderer).
    if (const std::optional<std::string> dir = env::string("ENGINE_IMPOSTOR_DUMP")) {
        std::string file = name;
        std::replace_if(file.begin(), file.end(), [](char c) { return c == '/' || c == '.'; }, '_');
        saveImageRgbaPng(*dir + "/" + file + "_albedo.png", ImageRgba{w, h, albedoMips[0]});
        saveImageRgbaPng(*dir + "/" + file + "_normal.png", ImageRgba{w, h, normalMips[0]});
    }
    Material material;
    material.name = name;
    material.textureHandle = renderer->loadTextureFromRgba8Mips(name + "_albedo", albedoMips, w, h);
    material.normalMapHandle = renderer->loadTextureFromRgba8Mips(name + "_normal", normalMips, w, h);
    material.bumpIntensity = 1.0f;
    material.alphaCutoff = settings.alphaCutoff;
    material.cullMode = CullMode::Disabled;   // każda płaszczyzna ma dwie strony (osobne prostokąty)
    if (mainMaterial) {
        material.metallicFactor = mainMaterial->metallicFactor;
        material.roughnessFactor = mainMaterial->roughnessFactor;
    }
    const MaterialHandle handle = materials->add(material);
    engine.getMeshManager()->loadMesh(name, buildImpostorMesh(cards, kColumns, kRows));

    // Ostatni poziom LOD: dalsze poziomy modelu znikają, część 0 rysuje impostor, pozostałe - nic.
    for (size_t i = 0; i < model.parts.size(); ++i) {
        auto& lods = model.parts[i].lods;
        std::erase_if(lods, [&](const MeshLod& l) { return l.fromDistance >= settings.distance; });
        lods.push_back(i == 0 ? MeshLod{name, settings.distance, handle, nullptr} : MeshLod{"", settings.distance});
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    LOG_INFO("Impostor {}: od {:.0f}, atlas {}x{} ({} prostokątów), wypiekanie {:.0f} ms", name, settings.distance, w, h,
             cards.size(), ms);
    return true;
}

} // namespace engine3d
