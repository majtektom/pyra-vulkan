#include "object/model_md2.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "core/byte_reader.h"
#include "core/math.h"

namespace engine3d {
namespace {

constexpr std::uint32_t kMd2Ident = 844121161;   // "IDP2"
constexpr std::uint32_t kMd2Version = 8;

// Nagłówek pliku - dokładnie w tej kolejności i rozmiarze, w jakim leży na dysku. Przesunięcia (off...) liczone są od
// początku pliku.
struct Md2Header {
    std::uint32_t ident, version;
    std::uint32_t skinWidth, skinHeight;
    std::uint32_t frameSize;   // bajtów na jedną klatkę animacji
    std::uint32_t numSkins, numVertices, numTexCoords, numTriangles, numGlCommands, numFrames;
    std::uint32_t offSkins, offTexCoords, offTriangles, offFrames, offGlCommands, offEnd;
};
static_assert(sizeof(Md2Header) == 68);
static_assert(sizeof(Md2Triangle) == 12, "trójkąty czytamy z pliku wprost do tej struktury");

// Początek klatki: skala i przesunięcie, którymi odtwarza się położenia z bajtów, oraz nazwa. Za nim wierzchołki.
struct Md2FrameHeader {
    std::array<float, 3> scale, translate;
    std::array<char, 16> name;
};
static_assert(sizeof(Md2FrameHeader) == 40);

// Normalne wierzchołków jednej klatki: suma normalnych przyległych trójkątów, znormalizowana (gładkie cieniowanie).
// MD2 ma odwrotną kolejność wierzchołków trójkąta - stąd indeksy 0, 2, 1.
void computeNormals(std::vector<Vec3>& normals, const std::vector<Vec3>& verts, const std::vector<Md2Triangle>& tris) {
    normals.assign(verts.size(), Vec3{});
    for (const auto& t : tris) {
        const int i0 = t.vi[0], i1 = t.vi[2], i2 = t.vi[1];
        const Vec3 n = normalize(cross(verts[i1] - verts[i0], verts[i2] - verts[i0]));
        normals[i0] = normals[i0] + n;
        normals[i1] = normals[i1] + n;
        normals[i2] = normals[i2] + n;
    }
    for (auto& n : normals) n = normalize(n);
}

// Wierzchołki siatki między klatką `from` a `to` (t: 0..1) - po 3 na trójkąt, w kolejności 0, 2, 1 jak w computeNormals.
void writeInterpolatedMesh(const Md2ModelData& model, const Md2FrameData& from, const Md2FrameData& to, float t,
                           MeshData& out) {
    out.vertices.resize(model.tris.size() * 3);
    size_t next = 0;
    for (const Md2Triangle& tri : model.tris) {
        for (const int corner : {0, 2, 1}) {
            const int v = tri.vi[corner];
            const Vec3 p = lerp(from.vertices[v], to.vertices[v], t);
            const Vec3 n = normalize(lerp(from.normals[v], to.normals[v], t));
            out.vertices[next++] = {{p.x, p.y, p.z}, {n.x, n.y, n.z}, {1.0f, 1.0f, 1.0f}, model.texCoords[tri.ti[corner]]};
        }
    }
}

} // namespace

// Wczytuje model MD2 (format Quake 2): nagłówek z liczbami i przesunięciami sekcji, UV, trójkąty i klatki animacji.
// Każda klatka to KOMPLETNE położenia wierzchołków (animacja wierzchołkowa, bez kości), zapisane jako bajty
// przeskalowane przez scale i przesunięte o translate klatki. Uszkodzony plik - wyjątek (ByteReader pilnuje granic).
Md2ModelData loadMd2Model(const std::string& path) {
    const std::vector<std::uint8_t> bytes = readFileBytes(path);
    ByteReader reader(bytes);
    const Md2Header header = reader.read<Md2Header>();
    if (header.ident != kMd2Ident) throw std::runtime_error("to nie jest plik MD2: " + path);
    if (header.version != kMd2Version) throw std::runtime_error("zła wersja pliku MD2: " + path);
    if (header.frameSize < sizeof(Md2FrameHeader) + std::size_t{4} * header.numVertices)
        throw std::runtime_error("uszkodzony plik MD2 (rozmiar klatki): " + path);

    Md2ModelData model;

    // UV w pliku są w pikselach tekstury - skalujemy je do 0..1.
    reader.seek(header.offTexCoords);
    for (const auto& [s, t] : reader.readArray<std::array<std::int16_t, 2>>(header.numTexCoords)) {
        model.texCoords.push_back({static_cast<float>(s), static_cast<float>(t)});
    }
    float maxS = 0, maxT = 0;
    for (const auto& st : model.texCoords) {
        maxS = std::max(maxS, st[0]);
        maxT = std::max(maxT, st[1]);
    }
    if (maxS > 0.0001f) for (auto& st : model.texCoords) st[0] /= maxS;
    if (maxT > 0.0001f) for (auto& st : model.texCoords) st[1] = 1.0f - st[1] / maxT;
    if (model.texCoords.empty()) model.texCoords.push_back({0.0f, 0.0f});   // model bez UV - numer 0 zawsze istnieje

    // Trójkąty z numerami spoza listy wierzchołków odrzucamy tu - dalszy kod nie musi już tego sprawdzać.
    reader.seek(header.offTriangles);
    for (Md2Triangle tri : reader.readArray<Md2Triangle>(header.numTriangles)) {
        if (std::any_of(std::begin(tri.vi), std::end(tri.vi), [&](auto v) { return v >= header.numVertices; })) continue;
        for (auto& ti : tri.ti) {
            if (ti >= model.texCoords.size()) ti = 0;
        }
        model.tris.push_back(tri);
    }

    float maxDist = 0;
    for (std::uint32_t f = 0; f < header.numFrames; ++f) {
        reader.seek(header.offFrames + static_cast<std::size_t>(header.frameSize) * f);
        const Md2FrameHeader frameHeader = reader.read<Md2FrameHeader>();
        const auto& scale = frameHeader.scale;
        const auto& translate = frameHeader.translate;

        Md2FrameData frame;
        frame.vertices.reserve(header.numVertices);
        for (const auto& packed : reader.readArray<std::array<std::uint8_t, 4>>(header.numVertices)) {   // x, y, z, numer normalnej
            const Vec3 v{static_cast<float>(packed[0]) * scale[0] + translate[0],
                         static_cast<float>(packed[1]) * scale[1] + translate[1],
                         static_cast<float>(packed[2]) * scale[2] + translate[2]};
            maxDist = std::max(maxDist, dot(v, v));
            frame.vertices.push_back(v);
        }
        computeNormals(frame.normals, frame.vertices, model.tris);
        model.frames.push_back(std::move(frame));
    }
    model.radius = std::sqrt(maxDist);

    // Siatka startowa: klatka 0, każdy trójkąt z własnymi 3 wierzchołkami (UV w MD2 należą do rogu trójkąta).
    MeshData& mesh = model.triangles;
    if (!model.frames.empty()) writeInterpolatedMesh(model, model.frames[0], model.frames[0], 0.0f, mesh);
    mesh.indices.resize(model.tris.size() * 3);
    std::iota(mesh.indices.begin(), mesh.indices.end(), 0u);
    return model;
}

// Animacja MD2: interpol rośnie od 0 do 1 między klatką bieżącą a następną; położenia i normalne wierzchołków to
// interpolacja liniowa obu klatek. Po przekroczeniu 1 - przejście do kolejnej klatki (z zapętleniem start..end).
void animateMd2(const Md2ModelData& model, Md2AnimationState& state, float dt, MeshData& outMesh) {
    const int frameCount = static_cast<int>(model.frames.size());
    if (frameCount == 0) return;

    state.startFrame = std::clamp(state.startFrame, 0, frameCount - 1);
    state.endFrame = std::clamp(state.endFrame, state.startFrame, frameCount - 1);
    const auto following = [&](int frame) { return frame >= state.endFrame ? state.startFrame : frame + 1; };

    // Początek animacji albo stan spoza modelu (np. po podmianie modelu na krótszy).
    if (state.currentFrame < 0 || state.currentFrame >= frameCount) state.currentFrame = state.startFrame;
    if (state.nextFrame < 0 || state.nextFrame >= frameCount) state.nextFrame = following(state.currentFrame);

    state.interpol += state.speed * dt;
    while (state.interpol >= 1.0f) {
        state.interpol -= 1.0f;
        state.currentFrame = following(state.currentFrame);
        state.nextFrame = following(state.currentFrame);
    }
    writeInterpolatedMesh(model, model.frames[state.currentFrame], model.frames[state.nextFrame], state.interpol, outMesh);
}

} // namespace engine3d
