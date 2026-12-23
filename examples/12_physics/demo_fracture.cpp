// demo_fracture.cpp - rozpad brył metodą Voronoi (physics/fracture.h): kamienny mur, kolumny i kryształ, które
// pękają od uderzenia kuli (LPM), pocisku (F) albo wybuchu (E). Strefa za tkaninami (z = -34).
//
// Kiedy pęka: zdarzenie zderzenia (PhysicsWorld::contactEvents - prędkość zbliżania v) daje energię uderzenia
// E = 0,5 * mu * v^2, gdzie mu = m1 * m2 / (m1 + m2) to masa zredukowana pary (przy ścianie/ziemi = masa bryły).
// Kula 2 kg przy 45 m/s: ok. 2 kJ - rozbija; blok 15 kg spadający z 3 m: ok. 0,45 kJ - zostaje cały.
// Odłamki już nie pękają (każdy dostaje własną siatkę - przełomy w jaśniejszym kolorze).
#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>

#include "core/entity.h"
#include "core/logger.h"
#include "scene/mesh_component.h"
#include "render/mesh_manager.h"
#include "physics/convex_hull.h"
#include "physics_demo.h"
#include "scene/scene.h"

namespace physdemo {

namespace {
constexpr float kBreakEnergy = 600.0f;   // [J] energia uderzenia, od której bryła pęka
constexpr int kMaxFragments = 600;       // limit odłamków na scenie (potem bryły już nie pękają)
const Vec3 kWallColor{0.62f, 0.58f, 0.52f};
const Vec3 kPillarColor{0.78f, 0.76f, 0.72f};
const Vec3 kCrystalColor{0.35f, 0.6f, 0.9f};
const Vec3 kPedestalColor{0.55f, 0.55f, 0.58f};

// Kolor przełomu: jaśniejsze, cieplejsze wnętrze kamienia (kryształ - jaśniejszy błękit).
Vec3 fractureColor(const Vec3& c) { return lerp(c, Vec3{0.95f, 0.92f, 0.85f}, 0.45f); }
} // namespace

void PhysicsDemo::addBreakable(const BodyDesc& desc, const Vec3& color) {
    breakables_.push_back({addBody(desc, color), color});
}

// Strefa rozpadu: mur z 27 bloków (cegły na przemian), dwie kolumny i kryształ na cokole - wszystkie pękają od uderzenia.
void PhysicsDemo::createFractureZone() {
    const Vec3 c = fractureZone_ = {0.0f, 0.0f, -34.0f};
    fragments_ = 0;
    brokenBodies_ = 0;
    // Mur: 5 kolumn x 6 rzędów bloków na przemian (jak cegły), każdy blok 15 kg.
    const Vec3 half{0.5f, 0.25f, 0.3f};
    for (int row = 0; row < 6; ++row) {
        const float shift = (row % 2) ? 0.5f : 0.0f;
        for (int col = 0; col < 5; ++col) {
            if (row % 2 && col == 4) continue;
            BodyDesc d;
            d.shape = Shape::box(half);
            d.mass = 15.0f;
            d.friction = 0.7f;
            d.position = c + Vec3{-2.0f + shift + static_cast<float>(col) * 1.0f, half.y + static_cast<float>(row) * 2.0f * half.y, 0.0f};
            addBreakable(d, (row + col) % 2 ? kWallColor * 0.85f : kWallColor);   // odcienie - widać pojedyncze bloki
        }
    }
    // Dwie kolumny po bokach muru i kryształ (otoczka wypukła) na kamiennym cokole.
    for (const float x : {-4.5f, 4.5f}) {
        BodyDesc d;
        d.shape = Shape::box({0.3f, 1.5f, 0.3f});
        d.mass = 40.0f;
        d.position = c + Vec3{x, 1.5f, 0.0f};
        addBreakable(d, kPillarColor);
    }
    addStatic(Shape::box({0.6f, 0.5f, 0.6f}), c + Vec3{4.0f, 0.5f, 4.0f}, {0, 0, 0, 1}, kPedestalColor);   // z boku - nie zasłania muru
    if (!fractureCrystal_) {
        fractureCrystal_ = ConvexHull::create({{0.5f, 0, 0}, {-0.5f, 0, 0}, {0, 0, 0.5f}, {0, 0, -0.5f}, {0.35f, 0.9f, 0.35f},
                                               {-0.35f, 0.9f, -0.35f}, {0, 1.6f, 0}, {0, -0.7f, 0}});
    }
    BodyDesc crystal;
    crystal.shape = Shape::convex(fractureCrystal_);
    crystal.mass = 20.0f;
    crystal.position = c + Vec3{4.0f, 1.0f + 0.7f, 4.0f} + fractureCrystal_->centerOffset();
    addBreakable(crystal, kCrystalColor);
    crystalBody_ = breakables_.back().id;
}

// Model odłamka: ściany otoczki, powierzchnia bryły w jej kolorze, przełomy jaśniej. Siatka na własność widoku
// (usuwana z odłamkiem - removeFallen / clearScene).
void PhysicsDemo::addFragmentView(BodyId id, const FracturePiece& piece, const Vec3& color) {
    MeshData m;
    const ConvexHull& hull = *piece.hull;
    for (size_t f = 0; f < hull.faces().size(); ++f) {
        const auto& face = hull.faces()[f];
        const Vec3 col = piece.outerFace[f] ? color : fractureColor(color);
        const auto base = static_cast<uint32_t>(m.vertices.size());
        for (int vid : face.loop) {
            const Vec3& p = hull.vertices()[static_cast<size_t>(vid)];
            m.vertices.push_back({{p.x, p.y, p.z}, {face.normal.x, face.normal.y, face.normal.z}, {col.x, col.y, col.z}, {0.0f, 0.0f}});
        }
        for (uint32_t k = 1; k + 1 < face.loop.size(); ++k) m.indices.insert(m.indices.end(), {base, base + k, base + k + 1});
    }
    const std::string name = "phys_frag_" + std::to_string(++fragmentCounter_);
    engine_.getMeshManager()->loadMesh(name, m);
    Entity* e = scene_->createEntity(name);
    auto* mc = e->addComponent<MeshComponent>(name);
    mc->materialHandle = material_;
    views_.push_back({id, e, name});
    ++fragments_;
}

// Rozbicie jednej bryły w punkcie uderzenia: jej model znika, odłamki dostają własne. Zwraca, czy pękła.
bool PhysicsDemo::breakBody(BodyId id, const Vec3& point, float energy) {
    const auto it = std::find_if(breakables_.begin(), breakables_.end(), [&](const Breakable& b) { return b.id == id; });
    if (it == breakables_.end() || fragments_ >= kMaxFragments) return false;
    const Vec3 color = it->color;
    breakables_.erase(it);   // przed rozbiciem: pierwszy odłamek może dostać ten sam numer ciała
    for (auto v = views_.begin(); v != views_.end(); ++v) {
        if (v->id != id) continue;
        scene_->removeEntity(v->entity);
        views_.erase(v);
        break;
    }
    if (held_ == id) held_ = kInvalidBody;
    FractureSettings fs;
    fs.pieces = 14;
    fs.seed = static_cast<uint32_t>(++fractureSeed_);
    fs.burstSpeed = std::clamp(energy / 600.0f, 1.0f, 4.0f);   // mocniejsze uderzenie - szerszy rozrzut
    const auto pieces = fractureBody(physics_, id, point, fs);
    for (const FracturedBody& p : pieces) addFragmentView(p.body, p.piece, color);
    ++brokenBodies_;
    return true;
}

// Po kroku fizyki: zderzenia z energią powyżej progu rozbijają bryły (każda najwyżej raz na klatkę - zdarzenia
// przychodzą z każdego podkroku).
void PhysicsDemo::processFractures() {
    struct Hit {
        BodyId id;
        Vec3 point;
        float energy;
    };
    std::vector<Hit> hits;
    auto massOf = [&](BodyId b) {
        if (b < 0 || !physics_.valid(b)) return 0.0f;   // teren (kTerrainBody) i ciała usunięte - nieskończona masa
        const float inv = physics_.body(b).invMass;
        return inv > 0.0f ? 1.0f / inv : 0.0f;
    };
    for (const ContactEvent& ev : physics_.contactEvents()) {
        const float ma = massOf(ev.a), mb = massOf(ev.b);
        for (const auto& [self, mSelf, mOther] : {std::tuple{ev.a, ma, mb}, std::tuple{ev.b, mb, ma}}) {
            if (mSelf <= 0.0f) continue;
            if (std::none_of(breakables_.begin(), breakables_.end(), [&](const Breakable& b) { return b.id == self; })) continue;
            const float mu = mOther > 0.0f ? mSelf * mOther / (mSelf + mOther) : mSelf;
            const float energy = 0.5f * mu * ev.impulse * ev.impulse;   // impulse = prędkość zbliżania [m/s]
            if (energy < kBreakEnergy) continue;
            auto h = std::find_if(hits.begin(), hits.end(), [&](const Hit& x) { return x.id == self; });
            if (h == hits.end()) hits.push_back({self, ev.point, energy});
            else if (energy > h->energy) *h = {self, ev.point, energy};
        }
    }
    for (const Hit& h : hits) breakBody(h.id, h.point, h.energy);
}

// Wybuch rozbija bryły w promieniu (explode: 35% zasięgu wybuchu) - odłamki dostaną potem impuls wybuchu.
void PhysicsDemo::breakInRadius(const Vec3& center, float radius) {
    std::vector<BodyId> inside;
    for (const Breakable& b : breakables_) {
        if (physics_.valid(b.id) && length(physics_.body(b.id).position - center) < radius) inside.push_back(b.id);
    }
    for (BodyId id : inside) breakBody(id, center, 2000.0f);
}

// Całe bloki muru (bryły 15 kg) - do testu.
int PhysicsDemo::wallBlocks() const {
    int n = 0;
    for (const Breakable& b : breakables_)
        n += physics_.valid(b.id) && std::abs(physics_.body(b.id).invMass - 1.0f / 15.0f) < 1e-4f ? 1 : 0;
    return n;
}

void PhysicsDemo::forgetBreakable(BodyId id) {
    std::erase_if(breakables_, [&](const Breakable& b) { return b.id == id; });
}

} // namespace physdemo
