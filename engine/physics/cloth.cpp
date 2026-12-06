// cloth.cpp - liny i tkaniny XPBD (opis metody: physics/cloth.h).
#include "physics/cloth.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "profiling/profiler.h"
#include "physics/physics_world.h"

namespace engine3d::physics {

namespace {

// Masa uogólniona ciała w punkcie r (od środka masy) wzdłuż kierunku n: 1/m + (r x n) . I^-1 (r x n) - ile "ustępuje"
// ciało pchnięte w tym punkcie (przy krawędzi skrzyni łatwiej ją obrócić niż przesunąć). 0 - ciało niedynamiczne.
float bodyInverseMass(const RigidBody& b, const Vec3& r, const Vec3& n) {
    if (!b.isDynamic()) return 0.0f;
    const Vec3 rn = cross(r, n);
    return b.invMass + dot(rn, b.invInertiaWorld * rn);
}

Vec3 bodyPointVelocity(const RigidBody& b, const Vec3& worldPoint) {
    return b.linearVelocity + cross(b.angularVelocity, worldPoint - b.position);
}

} // namespace

Cloth Cloth::rope(const Vec3& a, const Vec3& b, int segments, float mass, const ClothSettings& settings) {
    Cloth c;
    c.settings_ = settings;
    segments = std::max(1, segments);
    c.nu_ = segments + 1;
    c.nv_ = 1;
    c.particleMass_ = mass / static_cast<float>(c.nu_);
    for (int i = 0; i <= segments; ++i) c.x_.push_back(lerp(a, b, static_cast<float>(i) / static_cast<float>(segments)));
    c.prev_ = c.x_;
    c.v_.assign(c.x_.size(), Vec3{});
    c.baseInvMass_.assign(c.x_.size(), 1.0f / c.particleMass_);
    c.w_ = c.baseInvMass_;
    for (int i = 0; i < segments; ++i) c.addConstraint(i, i + 1, Kind::Stretch);
    // Zginanie liny: co drugi punkt - lina układa się łukiem zamiast łamać się w każdym węźle.
    for (int i = 0; i + 2 <= segments; ++i) c.addConstraint(i, i + 2, Kind::Bend);
    return c;
}

Cloth Cloth::sheet(const Vec3& origin, const Vec3& edgeU, const Vec3& edgeV, int nu, int nv, float mass,
                   const ClothSettings& settings) {
    Cloth c;
    c.settings_ = settings;
    c.nu_ = std::max(2, nu);
    c.nv_ = std::max(2, nv);
    const int n = c.nu_ * c.nv_;
    c.particleMass_ = mass / static_cast<float>(n);
    for (int j = 0; j < c.nv_; ++j) {
        for (int i = 0; i < c.nu_; ++i) {
            c.x_.push_back(origin + edgeU * (static_cast<float>(i) / static_cast<float>(c.nu_ - 1)) +
                           edgeV * (static_cast<float>(j) / static_cast<float>(c.nv_ - 1)));
        }
    }
    c.prev_ = c.x_;
    c.v_.assign(c.x_.size(), Vec3{});
    c.baseInvMass_.assign(c.x_.size(), 1.0f / c.particleMass_);
    c.w_ = c.baseInvMass_;
    for (int j = 0; j < c.nv_; ++j) {
        for (int i = 0; i < c.nu_; ++i) {
            const int k = c.index(i, j);
            if (i + 1 < c.nu_) c.addConstraint(k, c.index(i + 1, j), Kind::Stretch);
            if (j + 1 < c.nv_) c.addConstraint(k, c.index(i, j + 1), Kind::Stretch);
            if (i + 1 < c.nu_ && j + 1 < c.nv_) {   // ścinanie: obie przekątne kwadratu
                c.addConstraint(k, c.index(i + 1, j + 1), Kind::Shear);
                c.addConstraint(c.index(i + 1, j), c.index(i, j + 1), Kind::Shear);
            }
            if (i + 2 < c.nu_) c.addConstraint(k, c.index(i + 2, j), Kind::Bend);
            if (j + 2 < c.nv_) c.addConstraint(k, c.index(i, j + 2), Kind::Bend);
        }
    }
    for (int j = 0; j + 1 < c.nv_; ++j) {
        for (int i = 0; i + 1 < c.nu_; ++i) {
            const auto a = static_cast<uint32_t>(c.index(i, j)), b = static_cast<uint32_t>(c.index(i + 1, j));
            const auto d = static_cast<uint32_t>(c.index(i, j + 1)), e = static_cast<uint32_t>(c.index(i + 1, j + 1));
            c.triangles_.insert(c.triangles_.end(), {a, b, e, a, e, d});
        }
    }
    return c;
}

void Cloth::addConstraint(int a, int b, Kind kind) {
    constraints_.push_back({a, b, length(x_[static_cast<size_t>(a)] - x_[static_cast<size_t>(b)]), kind});
}

// Podatność (odwrotność sztywności) danego rodzaju więzu: 0 - nierozciągliwy, większa - miękko się rozciąga/gnie.
float Cloth::compliance(Kind kind) const {
    switch (kind) {
    case Kind::Stretch: return settings_.stretchCompliance;
    case Kind::Shear: return settings_.shearCompliance;
    case Kind::Bend: return settings_.bendCompliance;
    }
    return 0.0f;
}

void Cloth::pin(int particle, const Vec3& worldPoint) {
    unpin(particle);
    attachments_.push_back({particle, kInvalidBody, worldPoint});
    x_[static_cast<size_t>(particle)] = prev_[static_cast<size_t>(particle)] = worldPoint;
    v_[static_cast<size_t>(particle)] = {};
    w_[static_cast<size_t>(particle)] = 0.0f;   // punkt świata ma nieskończoną masę - więzy przesuwają tylko sąsiadów
}

// Przesuwa punkt przypięcia cząstki do świata (np. maszt flagi jedzie razem z czymś).
void Cloth::setPinPosition(int particle, const Vec3& worldPoint) {
    for (Attachment& a : attachments_) {
        if (a.particle == particle && a.body == kInvalidBody) a.point = worldPoint;
    }
}

// Przyczepia cząstkę do ciała w punkcie `localPoint` (układ ciała) - cząstka i ciało ciągną się nawzajem.
void Cloth::attach(int particle, BodyId body, const Vec3& localPoint) {
    unpin(particle);
    attachments_.push_back({particle, body, localPoint});
}

// Odczepia cząstkę (od świata i ciał) - wraca jej masa z początku.
void Cloth::unpin(int particle) {
    std::erase_if(attachments_, [&](const Attachment& a) { return a.particle == particle; });
    w_[static_cast<size_t>(particle)] = baseInvMass_[static_cast<size_t>(particle)];
}

float Cloth::currentLength() const {
    float sum = 0.0f;
    for (const Constraint& c : constraints_) {
        if (c.kind == Kind::Stretch) sum += length(x_[static_cast<size_t>(c.a)] - x_[static_cast<size_t>(c.b)]);
    }
    return sum;
}

float Cloth::restLength() const {
    float sum = 0.0f;
    for (const Constraint& c : constraints_) {
        if (c.kind == Kind::Stretch) sum += c.rest;
    }
    return sum;
}

void Cloth::computeNormals(std::vector<Vec3>& out) const {
    out.assign(x_.size(), Vec3{});
    for (size_t t = 0; t + 2 < triangles_.size(); t += 3) {
        const uint32_t a = triangles_[t], b = triangles_[t + 1], c = triangles_[t + 2];
        const Vec3 n = cross(x_[b] - x_[a], x_[c] - x_[a]);   // długość = 2 * pole: większe trójkąty ważą więcej
        out[a] += n;
        out[b] += n;
        out[c] += n;
    }
    for (Vec3& n : out) n = lengthSq(n) > 1e-12f ? normalize(n) : Vec3{0.0f, 1.0f, 0.0f};
}

// Kontakty raz na klatkę: kula cząstki powiększona o drogę w tej klatce (szybka cząstka nie przeskoczy cienkiej
// przeszkody). Trafienie -> płaszczyzna: cząstka ma zostać w odległości `radius` od powierzchni.
void Cloth::detectContacts(float dt, const PhysicsWorld& world) {
    contacts_.clear();
    const float r = settings_.radius;
    for (int i = 0; i < particleCount(); ++i) {
        if (w_[static_cast<size_t>(i)] == 0.0f) continue;
        const Vec3& p = x_[static_cast<size_t>(i)];
        const float reach = r + length(v_[static_cast<size_t>(i)]) * dt + 0.02f;
        const auto hits = world.penetrations(Shape::sphere(reach), p, Quaternion{0.0f, 0.0f, 0.0f, 1.0f},
                                             settings_.collisionMask, kInvalidBody, settings_.collideTerrain);
        // Cząstka przyczepiona do ciała nie zderza się z nim (leży na jego powierzchni - wypychanie walczyłoby z zaczepem).
        BodyId attachedTo = kInvalidBody;
        for (const Attachment& a : attachments_) {
            if (a.particle == i) attachedTo = a.body;
        }
        for (const Penetration& h : hits) {
            if (h.body >= 0 && (h.body == attachedTo || (world.valid(h.body) && world.body(h.body).isTrigger))) continue;
            // Powierzchnia leży (reach - depth) od środka kuli, w stronę -normal.
            const Vec3 surface = p - h.normal * (reach - h.depth);
            Contact c{i, kInvalidBody, false, h.normal, surface, {}};
            if (h.body >= 0 && world.valid(h.body) && world.body(h.body).type != BodyType::Static) {
                c.body = h.body;
                c.dynamic = world.body(h.body).isDynamic();
            }
            contacts_.push_back(c);
        }
    }
}

// Chwyt: więz odległości 0 między cząstką a punktem celownika, z podatnością - jak sprężyna (XPBD: alpha / h^2).
void Cloth::solveGrab(float h) {
    if (grabParticle_ < 0 || grabParticle_ >= particleCount()) return;
    const size_t i = static_cast<size_t>(grabParticle_);
    if (w_[i] == 0.0f) return;
    const Vec3 d = x_[i] - grabTarget_;
    const float len = length(d);
    if (len < 1e-7f) return;
    const float dLambda = -len / (w_[i] + settings_.grabCompliance / (h * h));
    x_[i] += d * (w_[i] * dLambda / len);
}

void Cloth::grab(int particle, const Vec3& target) {
    if (particle < 0 || particle >= particleCount()) return;
    grabParticle_ = particle;
    grabTarget_ = target;
}

ClothRayHit Cloth::raycast(const Vec3& origin, const Vec3& dir, float maxDistance) const {
    ClothRayHit best;
    best.distance = maxDistance;
    // Najbliższa nieprzypięta cząstka z podanych (chwyt przypiętej nic by nie dał).
    auto nearestFree = [&](std::initializer_list<int> ids, const Vec3& p) {
        int pick = -1;
        float bestD = 1e30f;
        for (int k : ids) {
            const float d2 = lengthSq(x_[static_cast<size_t>(k)] - p);
            if (w_[static_cast<size_t>(k)] > 0.0f && d2 < bestD) {
                bestD = d2;
                pick = k;
            }
        }
        return pick;
    };
    if (!triangles_.empty()) {
        // Möller-Trumbore: punkt trafienia o + t*dir = a + u*e1 + v*e2.
        for (size_t t = 0; t + 2 < triangles_.size(); t += 3) {
            const int ia = static_cast<int>(triangles_[t]), ib = static_cast<int>(triangles_[t + 1]), ic = static_cast<int>(triangles_[t + 2]);
            const Vec3 &a = x_[static_cast<size_t>(ia)], &b = x_[static_cast<size_t>(ib)], &c = x_[static_cast<size_t>(ic)];
            const Vec3 e1 = b - a, e2 = c - a, pv = cross(dir, e2);
            const float det = dot(e1, pv);
            if (std::abs(det) < 1e-9f) continue;
            const float inv = 1.0f / det;
            const Vec3 tv = origin - a;
            const float u = dot(tv, pv) * inv;
            if (u < 0.0f || u > 1.0f) continue;
            const Vec3 qv = cross(tv, e1);
            const float v = dot(dir, qv) * inv;
            if (v < 0.0f || u + v > 1.0f) continue;
            const float dist = dot(e2, qv) * inv;
            if (dist < 0.0f || dist >= best.distance) continue;
            const Vec3 p = origin + dir * dist;
            const int pick = nearestFree({ia, ib, ic}, p);
            if (pick < 0) continue;
            best = {true, dist, pick, p};
        }
        return best;
    }
    // Lina: najbliższe zbliżenie promienia i odcinka, trafienie w promieniu grubości.
    const float r = std::max(settings_.radius, 0.08f);
    for (const Constraint& con : constraints_) {
        if (con.kind != Kind::Stretch) continue;
        const Vec3 &a = x_[static_cast<size_t>(con.a)], &b = x_[static_cast<size_t>(con.b)];
        const Vec3 seg = b - a, w0 = origin - a;
        const float aa = dot(seg, seg), bb = dot(seg, dir), dd = dot(seg, w0), ee = dot(dir, w0);
        const float den = aa - bb * bb;   // |dir| = 1
        float s = den > 1e-9f ? std::clamp((dd - bb * ee) / den, 0.0f, 1.0f) : 0.0f;
        const float t = std::max(0.0f, dot(a + seg * s - origin, dir));
        s = aa > 1e-12f ? std::clamp(dot(origin + dir * t - a, seg) / aa, 0.0f, 1.0f) : 0.0f;
        const Vec3 onSeg = a + seg * s, onRay = origin + dir * t;
        if (lengthSq(onSeg - onRay) > r * r || t >= best.distance) continue;
        const int pick = nearestFree({con.a, con.b}, onSeg);
        if (pick < 0) continue;
        best = {true, t, pick, onSeg};
    }
    return best;
}

// Jeden przebieg po wszystkich więzach odległości (XPBD): C = |xa - xb| - L, poprawka dLambda = (-C - alfa*lambda) /
// (wa + wb + alfa), alfa = podatność / h^2. Cząstki przesuwają się wzdłuż łączącej je linii, lżejsza bardziej.
void Cloth::solveConstraints(float h) {
    // alpha / h^2 raz na rodzaj więzu (nie na każdy z tysięcy więzów).
    const float invH2 = 1.0f / (h * h);
    const float alpha[3] = {compliance(Kind::Stretch) * invH2, compliance(Kind::Shear) * invH2, compliance(Kind::Bend) * invH2};
    for (const Constraint& c : constraints_) {
        const size_t a = static_cast<size_t>(c.a), b = static_cast<size_t>(c.b);
        const float wSum = w_[a] + w_[b];
        if (wSum == 0.0f) continue;
        const Vec3 d = x_[a] - x_[b];
        const float len = length(d);
        if (len < 1e-7f) continue;
        const float C = len - c.rest;
        const float dLambda = -C / (wSum + alpha[static_cast<size_t>(c.kind)]);
        const Vec3 n = d * (1.0f / len);
        x_[a] += n * (w_[a] * dLambda);
        x_[b] -= n * (w_[b] * dLambda);
    }
}

// Zaczepy: punkt świata trzyma cząstkę na miejscu; punkt ciała - więz odległości 0 między cząstką a ciałem, w którym
// ciało ustępuje wg swojej masy uogólnionej i dostaje impuls (lina trzyma skrzynię, skrzynia ciągnie linę).
// Ruch ciał w trakcie kroku tkaniny: świat przecałkuje je dopiero po nim, więc przesunięcie zaczepów i płaszczyzn
// sumujemy z BIEŻĄCEJ prędkości (zawiera już impulsy z wcześniejszych małych kroków - inaczej płaszczyzna uciekałaby
// od ciała i skrzynia w hamaku podskakiwała bez końca).
void Cloth::advanceBodies(float h, const PhysicsWorld& world) {
    for (Attachment& a : attachments_) {
        if (a.body == kInvalidBody || !world.valid(a.body)) continue;
        const RigidBody& b = world.body(a.body);
        const Vec3 anchor = b.position + rotateVector(b.orientation, a.point) + a.offset;
        a.offset += bodyPointVelocity(b, anchor) * h;
    }
    for (Contact& c : contacts_) {
        if (c.body == kInvalidBody || !world.valid(c.body)) continue;
        c.offset += bodyPointVelocity(world.body(c.body), c.planePoint + c.offset) * h;
    }
}

// Przyczepienia: do świata - cząstka stoi w punkcie; do ciała - twardy więz odległości 0 między cząstką a punktem
// ciała, poprawka dzielona wg mas (wb - masa ciała "widziana" w tym punkcie i kierunku, z obrotem), a ciało dostaje
// impuls przeciwny - tak tkanina ciągnie skrzynię, a skrzynia tkaninę.
void Cloth::solveAttachments(float h, PhysicsWorld& world) {
    for (const Attachment& a : attachments_) {
        const size_t i = static_cast<size_t>(a.particle);
        if (a.body == kInvalidBody) {
            x_[i] = a.point;
            continue;
        }
        if (!world.valid(a.body)) continue;
        RigidBody& b = world.body(a.body);
        // Położenie punktu ciała w tej chwili małego kroku: z początku klatki plus prędkość (świat przecałkuje ciało dopiero
        // po kroku tkaniny, ale prędkość już zawiera impulsy z wcześniejszych małych kroków).
        const Vec3 anchor = b.position + rotateVector(b.orientation, a.point);
        const Vec3 target = anchor + a.offset;
        const Vec3 d = x_[i] - target;
        const float len = length(d);
        if (len < 1e-7f) continue;
        const Vec3 n = d * (1.0f / len);
        const float wb = bodyInverseMass(b, anchor - b.position, n);
        const float wSum = w_[i] + wb;
        if (wSum == 0.0f) {
            x_[i] = target;
            continue;
        }
        const float dLambda = -len / wSum;
        x_[i] += n * (w_[i] * dLambda);
        // Przesunięcie ciała o -wb * dLambda * n w czasie h = impuls dLambda / h (w stronę cząstki).
        if (wb > 0.0f) world.applyImpulseAt(a.body, n * (-dLambda / h), anchor);
    }
}

// Płaszczyzny kontaktu: cząstka nie wchodzi pod płaszczyznę (płynącą z ciałem). Ciało dynamiczne ustępuje wg masy
// uogólnionej i dostaje impuls. Tarcie: ruch styczny w tym kroku zmniejszony o friction * przesunięcie normalne.
void Cloth::solveContacts(float h, PhysicsWorld& world) {
    const float r = settings_.radius;
    for (Contact& c : contacts_) {
        const size_t i = static_cast<size_t>(c.particle);
        const Vec3 plane = c.planePoint + c.offset;
        const float C = dot(x_[i] - plane, c.normal) - r;
        c.active = C < 0.0f;
        if (C >= 0.0f) continue;
        float wb = 0.0f;
        RigidBody* body = nullptr;
        Vec3 planeVelocity{};
        if (c.body != kInvalidBody && world.valid(c.body)) {
            body = &world.body(c.body);
            planeVelocity = bodyPointVelocity(*body, plane);
            if (c.dynamic) wb = bodyInverseMass(*body, plane - body->position, c.normal);
        }
        const float wSum = w_[i] + wb;
        if (wSum == 0.0f) continue;
        const float dLambda = -C / wSum;   // > 0: wypycha cząstkę w stronę normalnej
        x_[i] += c.normal * (w_[i] * dLambda);
        if (body && wb > 0.0f) world.applyImpulseAt(c.body, c.normal * (-dLambda / h), plane);
        // Tarcie względem ruchu płaszczyzny.
        const Vec3 move = (x_[i] - prev_[i]) - planeVelocity * h;
        const Vec3 tangential = move - c.normal * dot(move, c.normal);
        const float t = length(tangential);
        if (t > 1e-7f) {
            const float cut = std::min(1.0f, settings_.friction * w_[i] * dLambda / t);
            x_[i] -= tangential * cut;
        }
    }
}

// Przebieg prędkości po kroku (jak w XPBD dla ciał sztywnych): korekta położenia przy kontakcie zamienia się w prędkość
// rozdzielania - cząstka i ciało "odskakują" od siebie i energia rośnie (skrzynia w hamaku podskakiwała bez końca).
// Zderzenie tkaniny z ciałem jest niesprężyste: względną prędkość rozdzielania aktywnego kontaktu zerujemy, dzieląc
// zmianę wg mas (ciało dostaje impuls).
void Cloth::contactVelocities(PhysicsWorld& world) {
    for (const Contact& c : contacts_) {
        if (!c.active) continue;
        const size_t i = static_cast<size_t>(c.particle);
        const Vec3 plane = c.planePoint + c.offset;
        Vec3 vb{};
        float wb = 0.0f;
        RigidBody* body = nullptr;
        if (c.body != kInvalidBody && world.valid(c.body)) {
            body = &world.body(c.body);
            vb = bodyPointVelocity(*body, plane);
            if (c.dynamic) wb = bodyInverseMass(*body, plane - body->position, c.normal);
        }
        const float vn = dot(v_[i] - vb, c.normal);
        const float wSum = w_[i] + wb;
        if (vn <= 0.0f || wSum == 0.0f) continue;
        const float p = -vn / wSum;   // impuls (na jednostkę masy cząstki * masa): zeruje rozdzielanie
        v_[i] += c.normal * (p * w_[i]);
        if (body && wb > 0.0f) world.applyImpulseAt(c.body, c.normal * -p, plane);
    }
}

// Opór i wiatr: tkanina - siła na każdy trójkąt prostopadle do niego (żagiel), lina - na każdy odcinek w poprzek.
void Cloth::applyAerodynamics(float h) {
    const float k = 0.5f * settings_.airDensity * settings_.dragCoefficient;
    if (k <= 0.0f) return;
    // Bez wiatru i prawie w spoczynku opór jest znikomy (siła ~ v^2) - pomijamy liczenie normalnych trójkątów
    // (hamak ze skrzynią: tysiące trójkątów co klatkę na nic).
    if (lengthSq(settings_.wind) == 0.0f) {
        float maxV2 = 0.0f;
        for (const Vec3& v : v_) maxV2 = std::max(maxV2, lengthSq(v));
        if (maxV2 < 0.25f) return;   // 0,5 m/s: opór < 0,15 N/m^2
    }
    if (!triangles_.empty()) {
        for (size_t t = 0; t + 2 < triangles_.size(); t += 3) {
            const uint32_t a = triangles_[t], b = triangles_[t + 1], c = triangles_[t + 2];
            const Vec3 cr = cross(x_[b] - x_[a], x_[c] - x_[a]);
            const float twiceArea = length(cr);
            if (twiceArea < 1e-9f) continue;
            const Vec3 n = cr * (1.0f / twiceArea);
            const Vec3 rel = settings_.wind - (v_[a] + v_[b] + v_[c]) * (1.0f / 3.0f);
            const float vn = dot(rel, n);
            const Vec3 f = n * (k * vn * std::abs(vn) * twiceArea * 0.5f);   // [N]
            const Vec3 share = f * (h / 3.0f);
            v_[a] += share * w_[a];
            v_[b] += share * w_[b];
            v_[c] += share * w_[c];
        }
        return;
    }
    const float diameter = 2.0f * settings_.radius;
    for (const Constraint& c : constraints_) {
        if (c.kind != Kind::Stretch) continue;
        const size_t a = static_cast<size_t>(c.a), b = static_cast<size_t>(c.b);
        const Vec3 seg = x_[b] - x_[a];
        const float len = length(seg);
        if (len < 1e-7f) continue;
        const Vec3 dir = seg * (1.0f / len);
        Vec3 rel = settings_.wind - (v_[a] + v_[b]) * 0.5f;
        rel -= dir * dot(rel, dir);   // tylko w poprzek odcinka
        const Vec3 f = rel * (k * length(rel) * diameter * len);
        v_[a] += f * (0.5f * h * w_[a]);
        v_[b] += f * (0.5f * h * w_[b]);
    }
}

void Cloth::step(float dt, PhysicsWorld& world) {
    PROFILE_SCOPE("fizyka.tkanina");
    if (dt <= 0.0f || x_.empty()) return;
    detectContacts(dt, world);
    const int n = std::max(1, settings_.substeps);
    const float h = dt / static_cast<float>(n);
    const float keep = std::max(0.0f, 1.0f - settings_.damping * h);
    for (Attachment& a : attachments_) a.offset = {};
    // Siły powietrza zmieniają się wolno - liczone co kilka małych kroków (ok. 8 razy na klatkę) za ich łączny czas.
    const int aeroEvery = std::max(1, n / 8);
    for (int s = 0; s < n; ++s) {
        advanceBodies(h, world);
        if (s % aeroEvery == 0) applyAerodynamics(h * static_cast<float>(std::min(aeroEvery, n - s)));
        for (size_t i = 0; i < x_.size(); ++i) {
            prev_[i] = x_[i];
            if (w_[i] == 0.0f) continue;
            v_[i] = (v_[i] + world.gravityAt(x_[i]) * h) * keep;
            x_[i] += v_[i] * h;
        }
        solveAttachments(h, world);
        solveGrab(h);
        solveConstraints(h);
        solveContacts(h, world);
        const float invH = 1.0f / h;
        for (size_t i = 0; i < x_.size(); ++i) v_[i] = (x_[i] - prev_[i]) * invH;
        contactVelocities(world);
    }
    for (const Attachment& a : attachments_) {   // przypięte do świata stoją (prędkość z przesuwania punktu nic nie znaczy)
        if (a.body == kInvalidBody) v_[static_cast<size_t>(a.particle)] = {};
    }
}

} // namespace engine3d::physics
