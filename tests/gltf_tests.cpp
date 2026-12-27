// Testy wczytywania glTF i próbkowania animacji (bez okna i GPU). Małe pliki .glb powstają w pamięci: atrybuty
// zapisane jako liczby całkowite, ułożone na przemian, wszystkie rodzaje interpolacji, pliki uszkodzone.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <unistd.h>

#include "core/logger.h"
#include "object/gltf/model_gltf.h"

using namespace engine3d;
using nlohmann::json;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what.c_str());
    if (!ok) ++failures;
}

// Czy trzy liczby są (prawie) równe oczekiwanym.
bool near(const Vec3& a, const Vec3& b) { return length(a - b) < 1e-3f; }
// To samo dla atrybutu wierzchołka.
bool near(const std::array<float, 3>& a, const Vec3& b) { return near(Vec3{a[0], a[1], a[2]}, b); }

constexpr int kFloat = 5126, kUByte = 5121, kUShort = 5123;   // componentType z glTF

// Składa plik .glb: dane binarne i opis JSON z jednym węzłem i jedną siatką-trójkątem.
struct GlbBuilder {
    std::vector<uint8_t> binary;
    json doc = {{"asset", {{"version", "2.0"}}}, {"accessors", json::array()}, {"bufferViews", json::array()},
                {"nodes", {{{"mesh", 0}}}},      {"scenes", {{{"nodes", {0}}}}}, {"scene", 0}};

    // Dopisuje dane jako osobny bufferView (stride 0 - ciasno) i zwraca jego numer.
    template <typename T>
    int view(const std::vector<T>& values, int stride = 0) {
        while (binary.size() % 4 != 0) binary.push_back(0);
        json v = {{"buffer", 0}, {"byteOffset", binary.size()}, {"byteLength", values.size() * sizeof(T)}};
        if (stride > 0) v["byteStride"] = stride;
        const auto* bytes = reinterpret_cast<const uint8_t*>(values.data());
        binary.insert(binary.end(), bytes, bytes + values.size() * sizeof(T));
        doc["bufferViews"].push_back(v);
        return static_cast<int>(doc["bufferViews"].size()) - 1;
    }
    // Dodaje akcesor i zwraca jego numer.
    int accessor(int bufferView, int type, int count, const char* shape, bool normalized = false, int offset = 0) {
        json a = {{"bufferView", bufferView}, {"componentType", type}, {"count", count}, {"type", shape}, {"byteOffset", offset}};
        if (normalized) a["normalized"] = true;
        if (std::string(shape) == "VEC3" && type == kFloat) a["min"] = {0, 0, 0}, a["max"] = {1, 1, 1};
        doc["accessors"].push_back(a);
        return static_cast<int>(doc["accessors"].size()) - 1;
    }
    // Siatka z podanymi atrybutami.
    void mesh(const json& attributes) { doc["meshes"] = {{{"primitives", {{{"attributes", attributes}}}}}}; }
    // Klip z jednym kanałem węzła 0.
    void animation(const char* path, int input, int output, const char* interpolation) {
        doc["animations"].push_back({{"name", interpolation},
                                     {"samplers", {{{"input", input}, {"output", output}, {"interpolation", interpolation}}}},
                                     {"channels", {{{"sampler", 0}, {"target", {{"node", 0}, {"path", path}}}}}}});
    }
    // Gotowe bajty pliku .glb: nagłówek, część JSON i część binarna (obie wyrównane do 4 bajtów).
    std::vector<uint8_t> bytes() const {
        json full = doc;
        full["buffers"] = {{{"byteLength", binary.size()}}};
        std::string text = full.dump();
        while (text.size() % 4 != 0) text += ' ';
        std::vector<uint8_t> data = binary;
        while (data.size() % 4 != 0) data.push_back(0);
        std::vector<uint8_t> out;
        const auto put = [&](size_t value) {
            for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
        };
        put(0x46546C67), put(2), put(12 + 8 + text.size() + 8 + data.size());
        put(text.size()), put(0x4E4F534A);
        out.insert(out.end(), text.begin(), text.end());
        put(data.size()), put(0x004E4942);
        out.insert(out.end(), data.begin(), data.end());
        return out;
    }
};

// Wczytuje model z bajtów przez plik tymczasowy; false - loader zgłosił błąd.
bool load(const std::vector<uint8_t>& bytes, GltfModel& model) {
    const auto path = std::filesystem::temp_directory_path() / ("engine3d_gltf_tests_" + std::to_string(getpid()) + ".glb");
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    bool ok = true;
    try {
        model = loadGltfModel(path.string());
    } catch (const std::exception&) {
        ok = false;
    }
    std::filesystem::remove(path);
    return ok;
}

const std::vector<float> kTriangle = {0, 0, 0, 1, 0, 0, 0, 1, 0};

// Kolory, UV, wagi i kości zapisane jako liczby całkowite (tak eksportuje Blender i narzędzia kompresujące).
void integerAttributesTest() {
    GlbBuilder b;
    const int position = b.accessor(b.view(kTriangle), kFloat, 3, "VEC3");
    const int color = b.accessor(b.view(std::vector<uint8_t>{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 51, 255}), kUByte, 3, "VEC4", true);
    const int uv = b.accessor(b.view(std::vector<uint16_t>{0, 0, 65535, 0, 0, 65535}), kUShort, 3, "VEC2", true);
    const int joints = b.accessor(b.view(std::vector<uint8_t>{0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0}), kUByte, 3, "VEC4");
    const int weights = b.accessor(b.view(std::vector<uint8_t>{255, 0, 0, 0, 51, 204, 0, 0, 0, 255, 0, 0}), kUByte, 3, "VEC4", true);
    b.mesh({{"POSITION", position}, {"COLOR_0", color}, {"TEXCOORD_0", uv}, {"JOINTS_0", joints}, {"WEIGHTS_0", weights}});
    GltfModel model;
    const bool ok = load(b.bytes(), model) && model.primitives.size() == 1 && model.primitives[0].mesh.vertices.size() == 3;
    check(ok, "glTF: siatka z atrybutami całkowitymi");
    if (!ok) return;
    const auto& v = model.primitives[0].mesh.vertices;
    check(near(v[0].color, {1, 0, 0}) && near(v[1].color, {0, 1, 0}) && near(v[2].color, {0, 0, 0.2f}), "glTF: kolor RGBA z bajtów");
    check(std::abs(v[1].texCoord[0] - 1.0f) < 1e-4f && std::abs(v[2].texCoord[1] - 1.0f) < 1e-4f, "glTF: UV z liczb 16-bitowych");
    const auto& w = model.primitives[0].weights;
    check(w.size() == 3 && std::abs(w[1][0] - 0.2f) < 1e-4f && std::abs(w[1][1] - 0.8f) < 1e-4f && model.primitives[0].joints[1][1] == 1,
          "glTF: wagi kości z bajtów");
}

// Pozycja i normalna na przemian w jednym buforze (byteStride 24).
void interleavedTest() {
    GlbBuilder b;
    std::vector<float> data;
    for (size_t i = 0; i < 3; ++i) {
        data.insert(data.end(), kTriangle.begin() + static_cast<long>(i * 3), kTriangle.begin() + static_cast<long>(i * 3 + 3));
        data.insert(data.end(), {0, 1, 0});
    }
    const int view = b.view(data, 24);
    b.mesh({{"POSITION", b.accessor(view, kFloat, 3, "VEC3")}, {"NORMAL", b.accessor(view, kFloat, 3, "VEC3", false, 12)}});
    GltfModel model;
    const bool ok = load(b.bytes(), model) && model.primitives.size() == 1;
    const auto& v = ok ? model.primitives[0].mesh.vertices : std::vector<Vertex>(3);
    check(ok && near(v[1].position, {1, 0, 0}) && near(v[2].position, {0, 1, 0}) && near(v[2].normal, {0, 1, 0}),
          "glTF: atrybuty ułożone na przemian (byteStride)");
}

// Brak normalnych w pliku i normalne przy nierównej skali węzła.
void normalsTest() {
    GlbBuilder flat;
    flat.mesh({{"POSITION", flat.accessor(flat.view(kTriangle), kFloat, 3, "VEC3")}});
    GltfModel model;
    check(load(flat.bytes(), model) && near(model.primitives[0].mesh.vertices[2].normal, {0, 0, 1}), "glTF: brak normalnych - płaskie z trójkątów");

    // Ściana x + y = 1 rozciągnięta 4 razy w osi x: normalna ma się odchylić ku osi y, a nie ku x.
    GlbBuilder scaled;
    const float d = std::sqrt(0.5f);
    const int position = scaled.accessor(scaled.view(std::vector<float>{1, 0, 0, 0, 1, 0, 0, 1, 1}), kFloat, 3, "VEC3");
    const int normal = scaled.accessor(scaled.view(std::vector<float>{d, d, 0, d, d, 0, d, d, 0}), kFloat, 3, "VEC3");
    scaled.mesh({{"POSITION", position}, {"NORMAL", normal}});
    scaled.doc["nodes"][0]["scale"] = {4, 1, 1};
    const bool ok = load(scaled.bytes(), model);
    check(ok && near(model.primitives[0].mesh.vertices[0].normal, normalize(Vec3{1, 4, 0})), "glTF: normalne przy nierównej skali węzła");
}

// Przesunięcie węzła 0 w danej chwili klipu.
Vec3 translationAt(const GltfModel& model, int clip, float time) {
    GltfPose pose;
    sampleAnimationPose(model, clip, time, pose);
    return pose.empty() ? Vec3{-1, -1, -1} : pose[0].t;
}

// Animacje: LINEAR, STEP, CUBICSPLINE, jedna klatka kluczowa, obrót spoczynkowy węzła i obrót krótszą drogą.
void animationTest() {
    GlbBuilder b;
    b.mesh({{"POSITION", b.accessor(b.view(kTriangle), kFloat, 3, "VEC3")}});
    const float half = std::sqrt(0.5f);
    b.doc["nodes"][0]["rotation"] = {0, half, 0, half};   // 90 stopni wokół Y
    const int times = b.accessor(b.view(std::vector<float>{0, 2}), kFloat, 2, "SCALAR");
    const int linear = b.accessor(b.view(std::vector<float>{0, 0, 0, 10, 0, 0}), kFloat, 2, "VEC3");
    // Styczna wejściowa, wartość, styczna wyjściowa: start z nachyleniem 4 na sekundę, koniec z zerowym.
    const int cubic = b.accessor(b.view(std::vector<float>{0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0}), kFloat, 6, "VEC3");
    const int single = b.accessor(b.view(std::vector<float>{0}), kFloat, 1, "SCALAR");
    const int constant = b.accessor(b.view(std::vector<float>{5, 6, 7}), kFloat, 1, "VEC3");
    const int turn = b.accessor(b.view(std::vector<float>{0, 0, 0, 1, 0, -half, 0, -half}), kFloat, 2, "VEC4");
    b.animation("translation", times, linear, "LINEAR");
    b.animation("translation", times, linear, "STEP");
    b.animation("translation", times, cubic, "CUBICSPLINE");
    b.animation("translation", single, constant, "LINEAR");
    b.animation("rotation", times, turn, "LINEAR");
    GltfModel model;
    const bool ok = load(b.bytes(), model) && model.animations.size() == 5;
    check(ok, "glTF: wczytanie animacji");
    if (!ok) return;
    check(near(translationAt(model, 0, 0.5f), {2.5f, 0, 0}) && near(translationAt(model, 0, 9.0f), {10, 0, 0}) &&
              near(translationAt(model, 0, -1.0f), {0, 0, 0}), "animacja LINEAR i czas poza klipem");
    check(near(translationAt(model, 1, 1.9f), {0, 0, 0}) && near(translationAt(model, 1, 2.0f), {10, 0, 0}), "animacja STEP: skok na klatce kluczowej");
    // Hermite w połowie: 0,5 * 10 + 2 s * 0,125 * 4 = 6.
    check(near(translationAt(model, 2, 1.0f), {6, 0, 0}) && near(translationAt(model, 2, 2.0f), {10, 0, 0}), "animacja CUBICSPLINE");
    check(near(translationAt(model, 3, 0.7f), {5, 6, 7}), "animacja z jedną klatką kluczową");
    GltfPose pose;
    sampleAnimationPose(model, 0, 1.0f, pose);
    check(near(rotateVector(pose[0].r, Vec3{1, 0, 0}), {0, 0, -1}), "kanał samego przesunięcia zachowuje obrót węzła");
    sampleAnimationPose(model, 4, 1.0f, pose);   // -q to ten sam obrót co q: w połowie 45 stopni, nie dookoła
    check(near(rotateVector(pose[0].r, Vec3{1, 0, 0}), {half, 0, -half}), "obrót krótszą drogą");
}

// Pojedyncze uszkodzenia opisu: każde ma dać błąd wczytania, nigdy awarię.
void brokenFilesTest() {
    const auto broken = [](const char* what, const std::function<void(GlbBuilder&)>& damage) {
        GlbBuilder b;
        const int position = b.accessor(b.view(kTriangle), kFloat, 3, "VEC3");
        const int index = b.accessor(b.view(std::vector<uint16_t>{0, 1, 2}), kUShort, 3, "SCALAR");
        b.mesh({{"POSITION", position}});
        b.doc["meshes"][0]["primitives"][0]["indices"] = index;
        const int times = b.accessor(b.view(std::vector<float>{0, 1}), kFloat, 2, "SCALAR");
        b.animation("translation", times, b.accessor(b.view(std::vector<float>(6)), kFloat, 2, "VEC3"), "LINEAR");
        GltfModel model;
        if (!load(b.bytes(), model)) check(false, "plik przed uszkodzeniem");
        damage(b);
        check(!load(b.bytes(), model), std::string("uszkodzony glTF: ") + what);
    };
    broken("numer akcesora", [](GlbBuilder& b) { b.doc["meshes"][0]["primitives"][0]["attributes"]["POSITION"] = 99; });
    broken("więcej wierzchołków niż danych", [](GlbBuilder& b) { b.doc["accessors"][0]["count"] = 1000000; });
    broken("przesunięcie poza buforem", [](GlbBuilder& b) { b.doc["accessors"][0]["byteOffset"] = 1 << 30; });
    broken("indeks spoza wierzchołków", [](GlbBuilder& b) { b.binary[36] = 200; });
    broken("próbnik animacji", [](GlbBuilder& b) { b.doc["animations"][0]["channels"][0]["sampler"] = 7; });
    broken("za mało wartości animacji", [](GlbBuilder& b) { b.doc["animations"][0]["samplers"][0]["interpolation"] = "CUBICSPLINE"; });
    broken("dziecko węzła spoza pliku", [](GlbBuilder& b) { b.doc["nodes"][0]["children"] = {5}; });
    broken("pętla węzłów", [](GlbBuilder& b) { b.doc["nodes"] = {{{"mesh", 0}, {"children", {1}}}, {{"children", {0}}}}; });
}

// Losowo podmienione bajty prawdziwego modelu i pliku testowego: liczy się dojście do końca bez awarii.
void randomDamageTest() {
    GlbBuilder b;
    b.mesh({{"POSITION", b.accessor(b.view(kTriangle), kFloat, 3, "VEC3")}});
    const int times = b.accessor(b.view(std::vector<float>{0, 1}), kFloat, 2, "SCALAR");
    b.animation("translation", times, b.accessor(b.view(std::vector<float>(6)), kFloat, 2, "VEC3"), "LINEAR");
    const std::vector<uint8_t> original = b.bytes();
    std::mt19937 random(5);
    int loaded = 0;
    for (int i = 0; i < 3000; ++i) {
        std::vector<uint8_t> bytes = original;
        for (int k = 0; k <= i % 3; ++k) {
            const size_t at = 20 + random() % (bytes.size() - 20);
            // Cyfra na inną cyfrę zostawia poprawny JSON ze złą liczbą - to najczęściej dochodzi do naszego kodu.
            bytes[at] = std::isdigit(bytes[at]) ? static_cast<uint8_t>('0' + random() % 10) : static_cast<uint8_t>(random());
        }
        GltfModel model;
        if (!load(bytes, model)) continue;
        ++loaded;
        for (int clip = 0; clip < static_cast<int>(model.animations.size()); ++clip) {
            std::vector<Matrix4> joints;
            evaluateAnimation(model, clip, 0.5f, joints);
        }
    }
    check(loaded > 0 && loaded < 3000, "glTF z losowo podmienionymi bajtami: bez awarii");
}

} // namespace

// Testy glTF; kod wyjścia != 0 przy błędzie.
int main() {
    Logger::getInstance().setLevel(LogLevel::Critical);   // błędy plików są tu zamierzone
    integerAttributesTest();
    interleavedTest();
    normalsTest();
    animationTest();
    brokenFilesTest();
    randomDamageTest();
    std::printf("gltf_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
