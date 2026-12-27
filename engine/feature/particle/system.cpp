#include "feature/particle/system.h"
#include "feature/particle/particle_event.h"
#include "core/asset_registry.h"
#include "core/entity.h"
#include "core/mesh_builder.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "render/material_manager.h"
#include "render/material_system.h"
#include "render/renderer.h"
#include "scene/scene.h"
#include "core/types.h"
#include "core/logger.h"
#include "core/job_system.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>

namespace engine3d::particles {

// Usuwa z linii pliku efektu komentarze /* ... */ i // (komentarz niedomknięty - do końca linii).
static std::string stripLineComments(std::string line) {
    size_t start = line.find("/*");
    while (start != std::string::npos) {
        size_t end = line.find("*/", start + 2);
        if (end != std::string::npos) {
            line.erase(start, end - start + 2);
        } else {
            line.erase(start);
            break;
        }
        start = line.find("/*");
    }
    size_t sl = line.find("//");
    if (sl != std::string::npos) line = line.substr(0, sl);
    return line;
}

// Dzieli tekst po przecinkach, ale nie wewnątrz nawiasów: "XYZ(1, RealRandom(2, 3), 0)" -> 3 części.
static std::vector<std::string> splitByCommaOutsideParen(const std::string& s) {
    std::vector<std::string> parts;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '(') depth++;
        else if (s[i] == ')') depth--;
        else if (s[i] == ',' && depth == 0) {
            parts.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    parts.push_back(s.substr(start));
    return parts;
}

std::string ParticleSystem::extractParen(const std::string& s) {
    size_t start = s.find('(');
    size_t end = s.rfind(')');
    if (start == std::string::npos || end == std::string::npos || end <= start)
        return "";
    return s.substr(start + 1, end - start - 1);
}

// Liczba z tekstu (float albo int); tekst bez liczby to błąd pliku - load łapie ten wyjątek i zwraca false.
template <typename T>
static T parseNumber(std::istream& in, const std::string& text) {
    T value{};
    if (!(in >> value)) throw std::runtime_error("oczekiwano liczby: \"" + text + "\"");
    return value;
}

// Przedział "a, b" z wnętrza RealRandom(...) / IntRandom(...).
template <typename T>
static std::pair<T, T> parseRange(const std::string& inside) {
    std::stringstream ss(inside);
    const T a = parseNumber<T>(ss, inside);
    char comma = 0;
    ss >> comma;
    return {a, parseNumber<T>(ss, inside)};
}

// Liczba z pliku: stała "2.5" (min = max) albo przedział "RealRandom(1, 3)" - losowana przy każdej cząsteczce.
ValueRange ParticleSystem::processRealNumber(const std::string& str) {
    ValueRange n;
    std::string s = str;
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    if (s.find("RealRandom") == 0) {
        std::tie(n.min, n.max) = parseRange<float>(extractParen(s));
    } else {
        std::stringstream ss(s);
        n.min = n.max = parseNumber<float>(ss, s);
    }
    return n;
}

// To samo dla liczb całkowitych ("IntRandom(a, b)").
IntRange ParticleSystem::processIntNumber(const std::string& str) {
    IntRange n;
    std::string s = str;
    s.erase(0, s.find_first_not_of(" \t"));
    s.erase(s.find_last_not_of(" \t") + 1);
    if (s.find("IntRandom") == 0) {
        std::tie(n.min, n.max) = parseRange<int>(extractParen(s));
    } else {
        std::stringstream ss(s);
        n.min = n.max = parseNumber<int>(ss, s);
    }
    return n;
}

// Wektor "XYZ(x, y, z)" - każda składowa może być stałą albo RealRandom.
Vec3Range ParticleSystem::processVector3(const std::string& str) {
    Vec3Range v;
    v.min = v.max = {0, 0, 0};
    std::string inside = extractParen(str);
    auto parts = splitByCommaOutsideParen(inside);
    for (size_t c = 0; c < parts.size() && c < 3; c++) {
        ValueRange r = processRealNumber(parts[c]);
        if (c == 0) { v.min.x = r.min; v.max.x = r.max; }
        else if (c == 1) { v.min.y = r.min; v.max.y = r.max; }
        else if (c == 2) { v.min.z = r.min; v.max.z = r.max; }
    }
    return v;
}

// Kolor "RGBA(r, g, b, a)" - jak wektor, 4 składowe.
ColorRange ParticleSystem::processVector4(const std::string& str) {
    ColorRange v;
    v.min = v.max = {0, 0, 0, 0};
    std::string inside = extractParen(str);
    auto parts = splitByCommaOutsideParen(inside);
    for (size_t c = 0; c < parts.size() && c < 4; c++) {
        ValueRange r = processRealNumber(parts[c]);
        if (c == 0) { v.min[0] = r.min; v.max[0] = r.max; }
        else if (c == 1) { v.min[1] = r.min; v.max[1] = r.max; }
        else if (c == 2) { v.min[2] = r.min; v.max[2] = r.max; }
        else if (c == 3) { v.min[3] = r.min; v.max[3] = r.max; }
    }
    return v;
}

// Linia zdarzenia "czas parametr = wartość": w chwili `czas` życia cząsteczki zmienia się jej parametr (rozmiar,
// kolor, masa, prędkość...), płynnie przez `fade` sekund. false - linia niezrozumiała (zdarzenie pominięte).
bool ParticleSystem::processEvent(ParticleEmitter& emitter, float fade, const std::string& line) {
    std::stringstream ss(line);
    ParticleEvent event;
    event.duration = {fade, fade};
    if (!(ss >> event.time)) return false;

    std::string rest;
    std::getline(ss, rest);
    const size_t equals = rest.find('=');
    if (equals == std::string::npos) return false;
    std::string parameter;
    std::stringstream(rest.substr(0, equals)) >> parameter;
    const std::string value = rest.substr(equals + 1);

    const auto setVector = [&](EventType type) {
        const Vec3Range range = processVector3(value);
        event.type = type;
        event.target = {{{range.min.x, range.max.x}, {range.min.y, range.max.y}, {range.min.z, range.max.z}}};
    };
    const auto setNumber = [&](EventType type) {
        event.type = type;
        event.target[0] = processRealNumber(value);
    };
    if (parameter == "size") setNumber(EventType::Size);
    else if (parameter == "lifeTime") setNumber(EventType::LifeTime);
    else if (parameter == "mass") setNumber(EventType::Mass);
    else if (parameter == "position") setVector(EventType::Position);
    else if (parameter == "velocity") setVector(EventType::Velocity);
    else if (parameter == "color") {
        const ColorRange range = processVector4(value);
        event.type = EventType::Color;
        for (size_t c = 0; c < 4; ++c) event.target[c] = {range.min[c], range.max[c]};
    } else return false;

    emitter.addEvent(event);
    return true;
}

ParticleSystem::ParticleSystem() {}
ParticleSystem::~ParticleSystem() { destroy(); }

bool ParticleSystem::destroy() {
    // Siatki instancji tego systemu (nazwy unikalne dla systemu) - bez zwolnienia każdy nowy system
    // (np. nowa partia gry) zostawiałby w VRAM bufory poprzedniego.
    if (meshManager_) {
        for (const auto& name : meshNames_)
            if (!name.empty()) meshManager_->removeMesh(name);
    }
    meshNames_.clear();
    initialized_ = false;
    emitters_.clear();
    return true;
}

std::string ParticleSystem::infoParticles(int index) {
    if (emitters_.size() > static_cast<size_t>(index)) {
        const ParticleEmitter& e = *emitters_[static_cast<size_t>(index)];
        return e.name() + ", maks=" + std::to_string(e.numParticles()) + ", aktywne=" + std::to_string(e.aliveCount());
    }
    return "";
}

void ParticleSystem::update(float time, const Vec3&, const Vec3&) {
    for (const auto& e : emitters_) e->update(time);
}

void ParticleSystem::updateParallel(float time) {
    for (const auto& e : emitters_) e->updateParallel(time, jobSystem_);
}

ParticleEmitter* ParticleSystem::findEmitter(const std::string& name) {
    for (const auto& e : emitters_) {
        if (e->name() == name) return e.get();
    }
    return nullptr;
}

ParticleEmitter* ParticleSystem::addEmitter(const EmitterSettings& settings) {
    emitters_.push_back(std::make_unique<ParticleEmitter>());
    emitters_.back()->configure(settings);
    return emitters_.back().get();
}

ParticleEmitter* ParticleSystem::addEmitter(const std::string& name) {
    emitters_.push_back(std::make_unique<ParticleEmitter>());
    emitters_.back()->setName(name);
    return emitters_.back().get();
}

// Emiter po numerze (nullptr - poza zakresem).
ParticleEmitter* ParticleSystem::getEmitter(int index) {
    if (index < 0 || index >= static_cast<int>(emitters_.size())) return nullptr;
    return emitters_[static_cast<size_t>(index)].get();
}

// Następna niepusta linia pliku (bez komentarzy i białych znaków na brzegach).
static bool nextContentLine(std::istream& in, std::string& out) {
    while (std::getline(in, out)) {
        out = stripLineComments(out);
        out.erase(0, out.find_first_not_of(" \t\r\n"));
        out.erase(out.find_last_not_of(" \t\r\n") + 1);
        if (!out.empty()) return true;
    }
    return false;
}

/*
 * Format pliku .particle:
 *
 *   ParticleSystem 1.0 nazwa
 *   particles "ogien" {
 *       numparticles = 200          liczba cząsteczek
 *       emitrate = 30               nowych cząsteczek na sekundę
 *       texture = "plik.dds"
 *       gravity = (0, -2, 0)
 *       position = (x,y,z), (x,y,z) losowo między min a max (podobnie size, velocity, lifeTime, mass, color)
 *       fade 2 at 1 color = ...     zdarzenie: od 1. sekundy życia przez 2 s płynnie zmieniaj kolor
 *   }
 *
 * Każdy blok "particles" to jeden emiter.
 */
bool ParticleSystem::load(const std::string& file) {
    std::ifstream in(file);
    if (!in.is_open()) {
        LOG_ERROR("[ParticleSystem] nie można otworzyć pliku: {}", file);
        return false;
    }

    std::string line;
    if (!nextContentLine(in, line)) return false;
    std::stringstream header(line);
    std::string magic;
    header >> magic;
    if (magic != "ParticleSystem") {
        LOG_ERROR("[ParticleSystem] to nie jest plik systemu cząsteczek: {}", file);
        return false;
    }

    destroy();
    while (nextContentLine(in, line)) {
        std::stringstream ss(line);
        std::string keyword, name;
        ss >> keyword >> name;
        if (keyword != "particles") continue;
        // Nazwa w cudzysłowie: "ogien" -> ogien
        if (!name.empty() && name.front() == '"') name.erase(0, 1);
        if (!name.empty() && name.back() == '"') name.pop_back();

        if (!nextContentLine(in, line) || line != "{") {
            LOG_ERROR("[ParticleSystem] brak '{{' po nazwie cząsteczek w {}", file);
            return false;
        }
        ParticleEmitter* emitter = addEmitter(name);
        try {
            readEmitterBlock(in, *emitter);
        } catch (const std::exception& e) {
            LOG_ERROR("[ParticleSystem] {}, emiter \"{}\": {}", file, name, e.what());
            destroy();
            return false;
        }
        emitter->createParticles();
    }
    return true;
}

// Linie emitera aż do "}": właściwości "nazwa = wartość" oraz zdarzenia "fade ... at ..." / "at ...".
void ParticleSystem::readEmitterBlock(std::istream& in, ParticleEmitter& emitter) {
    float fadeTime = 0.0f;   // czas przejścia z ostatniego "fade" (dla następnego "at")
    bool pendingFade = false;
    std::string line;
    while (nextContentLine(in, line) && line != "}") {
        std::string name;
        std::stringstream(line) >> name;
        // "nazwa=wartość" bez spacji: nazwa kończy się na '='.
        if (const size_t eq = name.find('='); eq != std::string::npos) name.erase(eq);
        std::string value;
        if (const size_t eq = line.find('='); eq != std::string::npos) {
            value = line.substr(eq + 1);
            value.erase(0, value.find_first_not_of(" \t"));
        }

        if (name == "fade") {
            // "fade <czas> [at <zdarzenie>]" - płynna zmiana trwająca <czas> sekund.
            std::string rest = line.substr(line.find("fade") + 4);
            rest.erase(0, rest.find_first_not_of(" \t"));
            std::stringstream(rest) >> fadeTime;
            pendingFade = true;
            if (const size_t at = rest.find("at"); at != std::string::npos) {
                processEvent(emitter, fadeTime, rest.substr(at + 2));
                pendingFade = false;
            }
        } else if (name == "at") {
            // "at <czas> <właściwość> = ..." - zmiana w danej chwili życia cząsteczki (płynna po "fade").
            const float t = pendingFade ? fadeTime : 0.0f;
            processEvent(emitter, t, line.substr(line.find("at") + 2));
            pendingFade = false;
        } else {
            applyEmitterProperty(emitter, name, value);
        }
    }
}

// Jedno ustawienie emitera z pliku efektu ("nazwa = wartość"): liczba cząsteczek, tempo, grawitacja, tekstura...
void ParticleSystem::applyEmitterProperty(ParticleEmitter& e, const std::string& name, const std::string& value) {
    if (name == "numparticles") {
        e.numParticles_ = processIntNumber(value).min;
    } else if (name == "emitrate") {
        e.emitRate_ = processIntNumber(value).min;
    } else if (name == "gravity") {
        e.gravity_ = processVector3(value).min;
    } else if (name == "texture") {
        std::string path = value;
        path.erase(0, path.find_first_not_of(" \t\""));
        path.erase(path.find_last_not_of(" \t\"") + 1);
        e.texturePath_ = path;
    } else if (name == "size") {
        const auto n = processRealNumber(value);
        e.setSize(n.min, n.max);
    } else if (name == "position") {
        const auto n = processVector3(value);
        e.setPosition(n.min, n.max);
    } else if (name == "velocity") {
        const auto n = processVector3(value);
        e.setVelocity(n.min, n.max);
    } else if (name == "lifeTime") {
        const auto n = processRealNumber(value);
        e.setLifeTime(n.min, n.max);
    } else if (name == "mass") {
        const auto n = processRealNumber(value);
        e.setMass(n.min, n.max);
    } else if (name == "color") {
        const auto n = processVector4(value);
        e.setColor(n.min, n.max);
    }
}

void ParticleSystem::initialize(Scene& scene,
                                MeshManager& meshManager,
                                MaterialManager& materialManager,
                                MaterialSystem& materialSystem,
                                Renderer& renderer,
                                AssetRegistry& assetRegistry,
                                JobSystem* jobSystem) {
    if (initialized_) return;

    scene_ = &scene;
    meshManager_ = &meshManager;
    materialManager_ = &materialManager;
    materialSystem_ = &materialSystem;
    renderer_ = &renderer;
    assetRegistry_ = &assetRegistry;

    meshNames_.clear();
    jobSystem_ = jobSystem;
    // Każdy system ma własne nazwy siatek i encji - kilka systemów (np. pogoda i efekty gry) się nie nadpisuje.
    static int systemCounter = 0;
    const std::string prefix = systemCounter++ == 0 ? std::string{} : "s" + std::to_string(systemCounter - 1) + "_";

    for (int ei = 0; ei < static_cast<int>(emitters_.size()); ei++) {
        ParticleEmitter* e = emitters_[static_cast<size_t>(ei)].get();

        int numP = e->numParticles();
        if (numP <= 0) {
            meshNames_.emplace_back();   // puste miejsce: meshNames_[ei] zawsze należy do emitters_[ei]
            continue;
        }

        std::string meshName = "particles_" + prefix + std::to_string(ei);
        meshNames_.push_back(meshName);

        auto textureHandle = e->textureHandle();
        if (!textureHandle.isValid()) {
            std::string texPath = e->texturePath();
            if (texPath.empty()) texPath = "assets/textures/particles/particle.dds";
            std::string texName = "particle_tex_" + prefix + std::to_string(ei);
            textureHandle = renderer_->loadTexture(texName, texPath);
            e->setTextureHandle(textureHandle);
        }

        Material mat;
        mat.name = "particleMat_" + std::to_string(ei);
        mat.textureHandle = textureHandle;
        mat.shaderProgram = "particle";
        // Ogień i iskry świecą (addytywnie), dym i pył przesłaniają tło (przezroczystość wg alfy).
        mat.blendMode = e->additive() ? BlendMode::Additive : BlendMode::Alpha;
        mat.renderPriority = 1;
        mat.depthWrite = false;
        mat.cullMode = CullMode::Disabled;
        const auto materialHandle = materialManager_->add(mat);
        auto matInst = materialSystem_->getOrCreateMaterialInstance(mat);

        MeshData quadMesh = MeshBuilder::makeQuad(true);
        meshManager_->loadMesh(meshName, quadMesh);

        VkDeviceSize instBufSize = static_cast<VkDeviceSize>(numP) * sizeof(ParticleInstanceData);
        meshManager_->loadInstanceBuffer(meshName, instBufSize);

        auto* entity = scene_->createEntity("emitter_" + prefix + std::to_string(ei));
        auto* mc = entity->addComponent<MeshComponent>(meshName);
        mc->materialHandle = materialHandle;
        mc->materialInstance = matInst;
    }

    initialized_ = true;
}

void ParticleSystem::update(float dt) {
    if (!initialized_) return;
    if (!enabled_) {
        for (size_t ei = 0; ei < meshNames_.size(); ++ei) {
            if (meshNames_[ei].empty()) continue;
            emitters_[ei]->clear();
            meshManager_->updateInstanceBuffer(meshNames_[ei], nullptr, 0, 0);
        }
        return;
    }

    updateParallel(dt);

    int count = static_cast<int>(meshNames_.size());
    for (int ei = 0; ei < count; ei++) {
        if (meshNames_[ei].empty()) continue;   // emiter bez cząsteczek
        std::vector<ParticleInstanceData>& instData = instanceScratch_;
        emitters_[ei]->fillInstanceDataParallel(instData, jobSystem_);

        uint32_t instanceCount = static_cast<uint32_t>(instData.size());
        if (instanceCount > 0) {
            meshManager_->updateInstanceBuffer(meshNames_[ei],
                instData.data(), instData.size() * sizeof(ParticleInstanceData), instanceCount);
        } else {
            meshManager_->updateInstanceBuffer(meshNames_[ei], nullptr, 0, 0);
        }
    }
}

} // namespace engine3d::particles
