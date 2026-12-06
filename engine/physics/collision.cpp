// Faza wąska: kontakty par kształtów (kula, kapsuła, pudło) i kształtów z terenem.
#include "physics/collision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "physics/compound_shape.h"
#include "physics/convex_hull.h"
#include "physics/gjk.h"
#include "physics/triangle_mesh.h"

namespace engine3d::physics {

namespace {

constexpr float kEpsilon = 1e-6f;

// Pudło w świecie: środek, trzy osie (kolumny obrotu) i połówki boków.
struct WorldBox {
    Vec3 center;
    Vec3 axis[3];
    float half[3];
};

// Osie pudła = kolumny macierzy obrotu (jedno przeliczenie kwaternionu zamiast trzech obrotów wektorów).
WorldBox worldBox(const ShapeInstance& s) {
    WorldBox b;
    b.center = s.position;
    const Matrix3 r = Matrix3::fromQuaternion(s.orientation);
    b.axis[0] = r.col[0];
    b.axis[1] = r.col[1];
    b.axis[2] = r.col[2];
    b.half[0] = s.shape->halfExtents.x;
    b.half[1] = s.shape->halfExtents.y;
    b.half[2] = s.shape->halfExtents.z;
    return b;
}

// Końce odcinka kapsuły w świecie.
void capsuleSegment(const ShapeInstance& s, Vec3& p0, Vec3& p1) {
    const Vec3 up = rotateVector(s.orientation, {0.0f, s.shape->halfHeight, 0.0f});
    p0 = s.position - up;
    p1 = s.position + up;
}

// Najbliższe punkty dwóch odcinków (Ericson, "Real-Time Collision Detection", 5.1.9).
void closestPointsSegments(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2, Vec3& c1, Vec3& c2) {
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= kEpsilon && e <= kEpsilon) {
        c1 = p1;
        c2 = p2;
        return;
    }
    if (a <= kEpsilon) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= kEpsilon) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2);
            const float denom = a * e - b * b;
            s = denom > kEpsilon ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    c1 = p1 + d1 * s;
    c2 = p2 + d2 * t;
}

// Dwie kule (środki ca, cb). Normalna od a do b.
bool spheres(const Vec3& ca, float ra, const Vec3& cb, float rb, Manifold& out) {
    const Vec3 d = cb - ca;
    const float dist2 = lengthSq(d);
    const float r = ra + rb;
    if (dist2 >= r * r) return false;
    const float dist = std::sqrt(dist2);
    const Vec3 n = dist > kEpsilon ? d * (1.0f / dist) : Vec3{0.0f, 1.0f, 0.0f};
    out.normal = n;
    out.add(ca + n * (ra - (r - dist) * 0.5f), r - dist);
    return true;
}

// Najbliższy punkt pudła do punktu p (zaciśnięcie współrzędnych w układzie pudła). inside = p we wnętrzu.
Vec3 closestPointOnBox(const WorldBox& b, const Vec3& p, bool& inside) {
    const Vec3 d = p - b.center;
    Vec3 q = b.center;
    inside = true;
    for (int i = 0; i < 3; ++i) {
        float t = dot(d, b.axis[i]);
        if (t > b.half[i]) { t = b.half[i]; inside = false; }
        if (t < -b.half[i]) { t = -b.half[i]; inside = false; }
        q += b.axis[i] * t;
    }
    return q;
}

// Kula (środek c, promień r) i pudło. Normalna od kuli do pudła. Zwraca głębokość albo < 0.
float sphereBoxContact(const Vec3& c, float r, const WorldBox& b, Vec3& normal, Vec3& point) {
    bool inside = false;
    const Vec3 q = closestPointOnBox(b, c, inside);
    if (!inside) {
        const Vec3 d = q - c;
        const float dist2 = lengthSq(d);
        if (dist2 >= r * r) return -1.0f;
        const float dist = std::sqrt(dist2);
        normal = dist > kEpsilon ? d * (1.0f / dist) : Vec3{0.0f, -1.0f, 0.0f};
        point = q;
        return r - dist;
    }
    // Środek kuli we wnętrzu pudła: wypychamy przez najbliższą ścianę.
    const Vec3 d = c - b.center;
    float best = 1e30f;
    int axis = 0;
    float sign = 1.0f;
    for (int i = 0; i < 3; ++i) {
        const float t = dot(d, b.axis[i]);
        const float toFace = b.half[i] - std::abs(t);
        if (toFace < best) {
            best = toFace;
            axis = i;
            sign = t >= 0.0f ? 1.0f : -1.0f;
        }
    }
    normal = b.axis[axis] * -sign;   // od kuli w głąb pudła
    point = c;
    return r + best;
}

// Kula-pudło: najbliższy kuli punkt pudła; kontakt, gdy jest bliżej niż promień (jeden punkt, głębokość r - odległość).
bool sphereBox(const Vec3& c, float r, const WorldBox& b, Manifold& out) {
    Vec3 n, p;
    const float depth = sphereBoxContact(c, r, b, n, p);
    if (depth <= 0.0f) return false;
    out.normal = n;
    out.add(p, depth);
    return true;
}

// Kula (środek c, promień r) i pudło - wszystko w układzie pudła (pudło w początku, osie = osie układu, połowy
// wymiarów h). Normalna od kuli do pudła i punkt kontaktu też w tym układzie. Zwraca głębokość albo < 0.
float sphereBoxLocal(const Vec3& c, float r, const Vec3& h, Vec3& normal, Vec3& point) {
    // Najbliższy punkt pudła: każda współrzędna obcięta do [-h, h].
    const Vec3 q{std::clamp(c.x, -h.x, h.x), std::clamp(c.y, -h.y, h.y), std::clamp(c.z, -h.z, h.z)};
    if (q.x != c.x || q.y != c.y || q.z != c.z) {   // środek kuli na zewnątrz pudła
        const Vec3 d = q - c;
        const float dist2 = lengthSq(d);
        if (dist2 >= r * r) return -1.0f;
        const float dist = std::sqrt(dist2);
        normal = dist > kEpsilon ? d * (1.0f / dist) : Vec3{0.0f, -1.0f, 0.0f};
        point = q;
        return r - dist;
    }
    // Środek kuli we wnętrzu pudła: wypychamy przez najbliższą ścianę.
    const float toFace[3] = {h.x - std::abs(c.x), h.y - std::abs(c.y), h.z - std::abs(c.z)};
    const float coord[3] = {c.x, c.y, c.z};
    int axis = 0;
    if (toFace[1] < toFace[axis]) axis = 1;
    if (toFace[2] < toFace[axis]) axis = 2;
    Vec3 n{};
    (axis == 0 ? n.x : axis == 1 ? n.y : n.z) = coord[axis] >= 0.0f ? -1.0f : 1.0f;   // od kuli w głąb pudła
    normal = n;
    point = c;
    return r + toFace[axis];
}

// Kapsuła i pudło: kule na obu końcach odcinka i w punkcie odcinka najbliższym pudłu (leżąca kapsuła
// opiera się wtedy na dwóch punktach i nie kołysze). Normalna - z najgłębszego kontaktu.
// Liczymy w układzie pudła: odcinek przenosimy raz (6 iloczynów skalarnych), a potem rzut punktu na pudło to
// samo obcięcie współrzędnych - w układzie świata każdy z 6 rzutów to 3 iloczyny z osiami pudła i dzielenie,
// a każdy czeka na poprzedni (połowa czasu całej pary: 147 z 283 ns).
bool capsuleBox(const Vec3& p0, const Vec3& p1, float r, const WorldBox& b, Manifold& out) {
    const auto toLocal = [&](const Vec3& p) {
        const Vec3 d = p - b.center;
        return Vec3{dot(d, b.axis[0]), dot(d, b.axis[1]), dot(d, b.axis[2])};
    };
    const auto toWorldDir = [&](const Vec3& v) { return b.axis[0] * v.x + b.axis[1] * v.y + b.axis[2] * v.z; };
    const Vec3 h{b.half[0], b.half[1], b.half[2]};
    const Vec3 a0 = toLocal(p0), a1 = toLocal(p1);
    const Vec3 dir = a1 - a0;
    const float len2 = lengthSq(dir);
    const float invLen2 = len2 > kEpsilon ? 1.0f / len2 : 0.0f;
    // Najbliższy punkt odcinka do pudła: kilka naprzemiennych rzutów (punkt pudła <-> punkt odcinka).
    Vec3 s = (a0 + a1) * 0.5f;
    for (int i = 0; i < 6; ++i) {
        const Vec3 q{std::clamp(s.x, -h.x, h.x), std::clamp(s.y, -h.y, h.y), std::clamp(s.z, -h.z, h.z)};
        s = a0 + dir * std::clamp(dot(q - a0, dir) * invLen2, 0.0f, 1.0f);
    }
    float bestDepth = -1.0f;
    Vec3 bestNormal{0.0f, -1.0f, 0.0f};
    Vec3 pts[3];
    float depths[3];
    int count = 0;
    for (const Vec3& c : {a0, a1, s}) {
        Vec3 n, p;
        const float depth = sphereBoxLocal(c, r, h, n, p);
        if (depth <= 0.0f) continue;
        bool duplicate = false;
        for (int i = 0; i < count; ++i) duplicate |= lengthSq(pts[i] - p) < 1e-4f;   // obrót nie zmienia odległości
        if (duplicate) continue;
        pts[count] = p;
        depths[count] = depth;
        ++count;
        if (depth > bestDepth) {
            bestDepth = depth;
            bestNormal = n;
        }
    }
    if (count == 0) return false;
    out.normal = toWorldDir(bestNormal);
    for (int i = 0; i < count; ++i) out.add(b.center + toWorldDir(pts[i]), depths[i]);
    return true;
}

// Rzut pudła na oś: połowa długości "cienia" pudła na osi L.
float projectBox(const WorldBox& b, const Vec3& L) {
    return std::abs(dot(b.axis[0], L)) * b.half[0] + std::abs(dot(b.axis[1], L)) * b.half[1] +
           std::abs(dot(b.axis[2], L)) * b.half[2];
}

// 8 narożników pudła w świecie: środek +- półwymiary wzdłuż osi pudła (bit 0/1/2 numeru = znak na osi x/y/z).
void boxVertices(const WorldBox& b, Vec3 out[8]) {
    for (int i = 0; i < 8; ++i) {
        const float sx = (i & 1) ? 1.0f : -1.0f, sy = (i & 2) ? 1.0f : -1.0f, sz = (i & 4) ? 1.0f : -1.0f;
        out[i] = b.center + b.axis[0] * (sx * b.half[0]) + b.axis[1] * (sy * b.half[1]) + b.axis[2] * (sz * b.half[2]);
    }
}

// Punkty kontaktu ściana-ściana przez obcinanie (clipping):
//   ściana odniesienia - ściana pudła R prostopadła do normalnej (zwrócona w stronę drugiego pudła),
//   ściana padająca    - ściana pudła I najbardziej zwrócona przeciw normalnej,
// czworokąt ściany padającej obcinamy czterema płaszczyznami boków ściany odniesienia (Sutherland-Hodgman),
// a punkty leżące pod ścianą odniesienia (albo minimalnie nad nią - kontakt "na zapas") są kontaktami.
// Przechylona skrzynia nadal ma 4 punkty podparcia - przy samych "wierzchołkach wewnątrz" zostawały 2
// (linia), skrzynia się kiwała, a wysoki stos się walił.
int clipFaceContacts(const WorldBox& R, int refAxis, const Vec3& nr, const WorldBox& I, Vec3 outPts[8], float outDepth[8]) {
    const float sign = dot(R.axis[refAxis], nr) >= 0.0f ? 1.0f : -1.0f;
    const Vec3 refCenter = R.center + R.axis[refAxis] * (sign * R.half[refAxis]);
    const int u = (refAxis + 1) % 3, v = (refAxis + 2) % 3;

    int inc = 0;
    float most = 1e30f;
    for (int k = 0; k < 3; ++k) {
        const float d = dot(I.axis[k], nr);
        if (-std::abs(d) < most) {
            most = -std::abs(d);
            inc = k;
        }
    }
    const float incSign = dot(I.axis[inc], nr) > 0.0f ? -1.0f : 1.0f;   // ściana I zwrócona do R
    const Vec3 incCenter = I.center + I.axis[inc] * (incSign * I.half[inc]);
    const int a = (inc + 1) % 3, b = (inc + 2) % 3;
    // Wielokąt na stałej tablicy (bez alokacji - to najczęściej liczona para w scenach ze skrzyniami). Czworokąt obcięty
    // czterema płaszczyznami ma najwyżej 8 wierzchołków (każde obcięcie wielokąta wypukłego dodaje najwyżej jeden).
    Vec3 poly[12] = {
        incCenter + I.axis[a] * I.half[a] + I.axis[b] * I.half[b],
        incCenter - I.axis[a] * I.half[a] + I.axis[b] * I.half[b],
        incCenter - I.axis[a] * I.half[a] - I.axis[b] * I.half[b],
        incCenter + I.axis[a] * I.half[a] - I.axis[b] * I.half[b],
    };
    int polyCount = 4;
    // Obcięcie wielokąta płaszczyzną dot(p - refCenter, axis) <= limit.
    auto clip = [&](const Vec3& axis, float limit) {
        Vec3 outPoly[12];
        int outCount = 0;
        // Tolerancja: narożnik leżący dokładnie na granicy (skrzynie równe co do milimetra) przez błąd
        // zaokrąglenia wypadał "na zewnątrz" i ginął - zostawały 3 punkty zamiast 4.
        const float eps = 1e-4f * (1.0f + limit);
        for (int k = 0; k < polyCount; ++k) {
            const Vec3& p0 = poly[k];
            const Vec3& p1 = poly[(k + 1) % polyCount];
            const float d0 = dot(p0 - refCenter, axis) - limit;
            const float d1 = dot(p1 - refCenter, axis) - limit;
            const bool in0 = d0 <= eps, in1 = d1 <= eps;
            if (in0 && outCount < 12) outPoly[outCount++] = p0;
            if (in0 != in1 && std::abs(d0 - d1) > 1e-9f && outCount < 12) {
                outPoly[outCount++] = p0 + (p1 - p0) * std::clamp(d0 / (d0 - d1), 0.0f, 1.0f);
            }
        }
        for (int k = 0; k < outCount; ++k) poly[k] = outPoly[k];
        polyCount = outCount;
    };
    clip(R.axis[u], R.half[u]);
    clip(-R.axis[u], R.half[u]);
    clip(R.axis[v], R.half[v]);
    clip(-R.axis[v], R.half[v]);

    int count = 0;
    constexpr float kSpeculative = 0.02f;   // kontakt także tuż nad powierzchnią (stabilny spoczynek)
    for (int k = 0; k < polyCount; ++k) {
        const Vec3& p = poly[k];
        const float depth = dot(refCenter - p, nr);
        if (depth < -kSpeculative || count >= 8) continue;
        outPts[count] = p + nr * (std::max(depth, 0.0f) * 0.5f);
        outDepth[count] = std::max(depth, 0.0f);
        ++count;
    }
    return count;
}

// Do 4 punktów z większej liczby, tak by podparcie było jak największe:
//   1. bez duplikatów (narożnik leżący dokładnie na krawędzi obcinania pojawia się dwa razy),
//   2. najgłębszy punkt, najdalszy od niego, a potem po jednym najdalszym od ich prostej z każdej strony.
// Wcześniejsza wersja (skrajne wzdłuż dwóch osi) przy kwadracie ułożonym wzdłuż tych osi trafiała na remisy
// i wybierała ten sam narożnik dwa razy - 3 punkty zamiast 4 i skrzynia w stosie się przewracała.
void addReduced(Manifold& out, const Vec3& n, const Vec3* ptsIn, const float* depthIn, int countIn) {
    Vec3 pts[32];
    float depth[32];
    int count = 0;
    for (int i = 0; i < countIn && count < 32; ++i) {
        bool dup = false;
        for (int k = 0; k < count && !dup; ++k) dup = lengthSq(pts[k] - ptsIn[i]) < 1e-6f;
        if (dup) continue;
        pts[count] = ptsIn[i];
        depth[count] = depthIn[i];
        ++count;
    }
    if (count <= 4) {
        for (int i = 0; i < count; ++i) out.add(pts[i], depth[i]);
        return;
    }
    int a = 0;
    for (int i = 1; i < count; ++i) {
        if (depth[i] > depth[a]) a = i;
    }
    int b = a == 0 ? 1 : 0;
    for (int i = 0; i < count; ++i) {
        if (lengthSq(pts[i] - pts[a]) > lengthSq(pts[b] - pts[a])) b = i;
    }
    // Strona prostej a-b: znak dot(cross(b - a, p - a), n).
    int c = -1, d = -1;
    float bestPos = 0.0f, bestNeg = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (i == a || i == b) continue;
        const float side = dot(cross(pts[b] - pts[a], pts[i] - pts[a]), n);
        if (side > bestPos) {
            bestPos = side;
            c = i;
        }
        if (side < bestNeg) {
            bestNeg = side;
            d = i;
        }
    }
    out.add(pts[a], depth[a]);
    out.add(pts[b], depth[b]);
    if (c >= 0) out.add(pts[c], depth[c]);
    if (d >= 0) out.add(pts[d], depth[d]);
}

// Pudło-pudło metodą osi rozdzielających (SAT): 3 osie A, 3 osie B, 9 iloczynów wektorowych. Brak przerwy
// na którejkolwiek osi = przenikanie; oś z najmniejszym nakładaniem daje normalną. Gdy to oś ściany -
// punkty z obcinania ścian (clipFaceContacts), gdy krawędź-krawędź - jeden punkt między krawędziami.
bool boxBox(const WorldBox& A, const WorldBox& B, Manifold& out) {
    const Vec3 T = B.center - A.center;
    // Wszystkie 15 osi korzysta z tych samych iloczynów: R[i][j] = osie A razy osie B (cosinusy kątów między nimi)
    // i T w układzie A. Rzut pudła na oś to wtedy kilka mnożeń przez |R| zamiast 6 iloczynów skalarnych na oś
    // (test OBB Gottschalka, "Real-Time Collision Detection" 4.4). Wynik ten sam co przy liczeniu wprost.
    float R[3][3], absR[3][3], t[3];
    for (int i = 0; i < 3; ++i) {
        t[i] = dot(T, A.axis[i]);
        for (int j = 0; j < 3; ++j) {
            R[i][j] = dot(A.axis[i], B.axis[j]);
            absR[i][j] = std::abs(R[i][j]);
        }
    }
    float bestOverlap = 1e30f, bestRaw = 0.0f;
    Vec3 bestAxis{0.0f, 1.0f, 0.0f};
    int faceOwner = 0, faceIndex = 0;   // 1 = oś ściany A, 2 = oś ściany B, 0 = krawędź-krawędź
    // Oś L (jednostkowa po podzieleniu przez invLen): projA + projB = suma rzutów pudeł, tL = rzut odstępu środków.
    // Brak nakładania na jakiejkolwiek osi = pudła się nie stykają.
    auto consider = [&](float projSum, float tL, float invLen, int owner, int index, auto axisFn) {
        const float overlap = (projSum - std::abs(tL)) * invLen;
        if (overlap < 0.0f) return false;
        // Osie ścian lekko preferowane (stabilniejsze kontakty niż krawędź-krawędź przy podobnym wyniku).
        const float score = owner != 0 ? overlap : overlap * 1.05f + 0.01f;
        if (score < bestOverlap) {
            bestOverlap = score;
            bestRaw = overlap;
            const Vec3 L = axisFn();
            bestAxis = tL < 0.0f ? -L : L;
            faceOwner = owner;
            faceIndex = index;
        }
        return true;
    };
    for (int i = 0; i < 3; ++i) {
        // Oś ściany A nr i: A rzutuje się na nią połową boku, B - przez cosinusy.
        const float projA = A.half[i];
        const float projB = B.half[0] * absR[i][0] + B.half[1] * absR[i][1] + B.half[2] * absR[i][2];
        if (!consider(projA + projB, t[i], 1.0f, 1, i, [&] { return A.axis[i]; })) return false;
        // Oś ściany B nr i.
        const float projA2 = A.half[0] * absR[0][i] + A.half[1] * absR[1][i] + A.half[2] * absR[2][i];
        const float tB = t[0] * R[0][i] + t[1] * R[1][i] + t[2] * R[2][i];
        if (!consider(projA2 + B.half[i], tB, 1.0f, 2, i, [&] { return B.axis[i]; })) return false;
    }
    for (int i = 0; i < 3; ++i) {
        const int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
        for (int j = 0; j < 3; ++j) {
            const int j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            // Oś krawędź-krawędź: a_i x b_j (długość = sinus kąta; równoległe krawędzie - oś zdegenerowana, pomijamy).
            const Vec3 L = cross(A.axis[i], B.axis[j]);
            const float len2 = lengthSq(L);
            if (len2 < 1e-8f) continue;
            const float projA = A.half[i1] * absR[i2][j] + A.half[i2] * absR[i1][j];
            const float projB = B.half[j1] * absR[i][j2] + B.half[j2] * absR[i][j1];
            const float invLen = 1.0f / std::sqrt(len2);
            if (!consider(projA + projB, dot(T, L), invLen, 0, i * 3 + j, [&] { return L * invLen; })) return false;
        }
    }
    const Vec3 n = bestAxis;   // od A do B
    out.normal = n;
    if (faceOwner != 0) {
        Vec3 pts[8];
        float depth[8];
        // Ściana odniesienia na A: normalna ściany = n (od A do B); na B: normalna ściany = -n.
        const int count = faceOwner == 1 ? clipFaceContacts(A, faceIndex, n, B, pts, depth)
                                         : clipFaceContacts(B, faceIndex, -n, A, pts, depth);
        addReduced(out, n, pts, depth, count);
    }
    if (out.count == 0) {
        // Krawędź o krawędź: punkt w połowie między najbliższymi punktami dwóch stykających się krawędzi.
        // Krawędź A biegnie wzdłuż osi ei, krawędź B - wzdłuż ej (oś rozdzielająca to ei x ej). Wzdłuż pozostałych osi
        // wybieramy stronę zwróconą do drugiego pudła. Wzdłuż osi samej krawędzi dot(oś, n) to w teorii zero - jego
        // znak zależał od zaokrągleń i punkt lądował na losowym końcu krawędzi, dlatego ta oś zostaje w środku.
        const int ei = faceOwner == 0 ? faceIndex / 3 : -1, ej = faceOwner == 0 ? faceIndex % 3 : -1;
        Vec3 sa = A.center, sb = B.center;
        for (int i = 0; i < 3; ++i) {
            if (i != ei) sa += A.axis[i] * (A.half[i] * (dot(A.axis[i], n) >= 0.0f ? 1.0f : -1.0f));
            if (i != ej) sb -= B.axis[i] * (B.half[i] * (dot(B.axis[i], n) >= 0.0f ? 1.0f : -1.0f));
        }
        if (ei >= 0) {
            Vec3 ca, cb;
            closestPointsSegments(sa - A.axis[ei] * A.half[ei], sa + A.axis[ei] * A.half[ei], sb - B.axis[ej] * B.half[ej],
                                  sb + B.axis[ej] * B.half[ej], ca, cb);
            sa = ca;
            sb = cb;
        }
        out.add((sa + sb) * 0.5f, bestRaw);
    }
    return true;
}

// Kontakt kuli (środek c, promień r) z terenem: płaszczyzna styczna pod środkiem kuli.
bool sphereTerrain(const Vec3& c, float r, const HeightFunction& height, Manifold& out) {
    const float h = height(c.x, c.z);
    if (c.y - r > h + 0.01f) return false;   // szybki test: kula wyraźnie nad terenem
    const Vec3 n = terrainNormal(height, c.x, c.z);
    const float dist = dot(c - Vec3{c.x, h, c.z}, n);   // odległość środka od płaszczyzny stycznej
    const float depth = r - dist;
    if (depth <= 0.0f) return false;
    if (out.count == 0) out.normal = -n;
    out.add(c - n * (r - depth * 0.5f), depth);
    return true;
}

} // namespace

void Manifold::add(const Vec3& p, float depth) {
    if (count < 4) {
        points[count++] = {p, depth};
        return;
    }
    // Pełno: zastępujemy najpłytszy punkt, jeśli nowy jest głębszy.
    int shallow = 0;
    for (int i = 1; i < 4; ++i) {
        if (points[i].depth < points[shallow].depth) shallow = i;
    }
    if (depth > points[shallow].depth) points[shallow] = {p, depth};
}

Vec3 closestPointOnSegment(const Vec3& p, const Vec3& q, const Vec3& x) {
    const Vec3 d = q - p;
    const float len2 = lengthSq(d);
    if (len2 < kEpsilon) return p;
    const float t = std::clamp(dot(x - p, d) / len2, 0.0f, 1.0f);
    return p + d * t;
}

Vec3 terrainNormal(const HeightFunction& height, float x, float z, float e) {
    const float hl = height(x - e, z), hr = height(x + e, z);
    const float hd = height(x, z - e), hu = height(x, z + e);
    return normalize(Vec3{hl - hr, 2.0f * e, hd - hu});
}

// Kształt powiększony o d we wszystkie strony (kontakty spekulacyjne).
Shape inflated(const Shape& s, float d) {
    Shape r = s;
    if (s.type == ShapeType::Box) {
        r.halfExtents = s.halfExtents + Vec3{d, d, d};
    } else {
        r.radius = s.radius + d;
        r.halfExtents = s.halfExtents + Vec3{d, d, d};
    }
    return r;
}

// =====================================================================================
// Siatka trójkątów (ShapeType::Mesh)
// =====================================================================================
//
// Liczymy w układzie siatki: kształt wypukły przenosimy do niego (odwrotny obrót i przesunięcie ciała
// siatki), drzewo trójkątów daje kandydatów z AABB kształtu, a każdy trójkąt - osobny kontakt.

namespace {

// Wynik jednego trójkąta: normalna od kształtu do trójkąta i punkty (układ siatki).
struct TriContact {
    Vec3 normal{};
    Vec3 points[8];
    float depth[8];
    int count = 0;
    void add(const Vec3& p, float d) {
        if (count < 8) {
            points[count] = p;
            depth[count] = d;
            ++count;
        }
    }
};

// Kula-trójkąt. Krawędź wewnętrzna: kula tocząca się po płaskiej siatce dotyka też krawędzi sąsiedniego
// trójkąta - normalna z krawędzi jest lekko przechylona i kula "podskakuje" na szwach. Gdy normalna z
// krawędzi lub wierzchołka jest bliska normalnej ściany (kula nad trójkątem, nie z boku), używamy normalnej
// ściany ("przyciąganie do normalnej trójkąta"). Z boku (zewnętrzna krawędź schodka) zostaje normalna krawędzi.
bool sphereTriangle(const Vec3& c, float r, const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn, TriContact& out) {
    bool interior = false;
    const Vec3 q = closestPointOnTriangle(c, A, B, C, &interior);
    const Vec3 d = c - q;
    const float dist2 = lengthSq(d);
    if (dist2 >= r * r) return false;
    const float dist = std::sqrt(dist2);
    const Vec3 face = dot(c - A, fn) >= 0.0f ? fn : -fn;   // strona trójkąta, po której jest kula
    Vec3 toSphere = dist > kEpsilon ? d * (1.0f / dist) : face;
    if (!interior && dot(toSphere, face) > 0.7f) toSphere = face;
    out.normal = -toSphere;
    out.add(q, r - dist);
    return true;
}

// Kapsuła-trójkąt: kule w końcach odcinka i w punkcie odcinka najbliższym trójkątowi (kilka naprzemiennych
// rzutów punkt trójkąta <-> punkt odcinka) - leżąca kapsuła ma 2 punkty podparcia.
bool capsuleTriangle(const Vec3& p0, const Vec3& p1, float r, const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn,
                     TriContact& out) {
    Vec3 s = (p0 + p1) * 0.5f;
    for (int i = 0; i < 4; ++i) s = closestPointOnSegment(p0, p1, closestPointOnTriangle(s, A, B, C));
    bool any = false;
    float deepest = -1.0f;
    for (const Vec3& c : {p0, p1, s}) {
        TriContact one;
        if (!sphereTriangle(c, r, A, B, C, fn, one)) continue;
        bool duplicate = false;
        for (int i = 0; i < out.count; ++i) duplicate |= lengthSq(out.points[i] - one.points[0]) < 1e-4f;
        if (duplicate) continue;
        out.add(one.points[0], one.depth[0]);
        if (one.depth[0] > deepest) {
            deepest = one.depth[0];
            out.normal = one.normal;
        }
        any = true;
    }
    return any;
}

// Pudło-trójkąt: SAT na 13 osiach (normalna trójkąta, 3 osie pudła, 9 iloczynów krawędzi pudła i trójkąta).
// Oś najmniejszego nałożenia = normalna. Punkty: narożniki pudła pod płaszczyzną trójkąta, leżące nad jego
// wnętrzem, oraz wierzchołki trójkąta wewnątrz pudła (mały trójkąt pod dużą skrzynią); gdy ich brak
// (styk krawędź-krawędź) - środek najbliższej pary krawędzi.
bool boxTriangle(const WorldBox& box, const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn, TriContact& out) {
    const Vec3 tv[3] = {A, B, C};
    const Vec3 te[3] = {B - A, C - B, A - C};
    float bestWeighted = 1e30f, bestDepth = 0.0f;
    Vec3 bestN{};
    int bestKind = 0;
    // kind: 0 - normalna trójkąta, 1 - oś pudła, 2 - krawędzie. Wagi faworyzują osie ścian (stabilne punkty)
    // przed krawędziowymi, gdy nałożenia są prawie równe. Bez tego zapasu sąsiednie trójkąty prawie płaskiej
    // siatki dawały kontakt o normalnej z osi krawędzi (prawie poziomej) i skrzynia zatrzymywała się na zboczu
    // rynny, zamiast zsunąć się na dno.
    auto test = [&](Vec3 L, int kind) {
        const float len = length(L);
        if (len < 1e-6f) return true;
        L = L * (1.0f / len);
        const float pc = dot(box.center, L), rb = projectBox(box, L);
        const float d0 = dot(tv[0], L), d1 = dot(tv[1], L), d2 = dot(tv[2], L);
        const float tmin = std::min({d0, d1, d2}), tmax = std::max({d0, d1, d2});
        const float o1 = pc + rb - tmin, o2 = tmax - (pc - rb);
        if (o1 < 0.0f || o2 < 0.0f) return false;   // oś rozdzielająca - brak kontaktu
        const float o = std::min(o1, o2);
        const float weighted = kind == 0 ? o : kind == 1 ? o * 1.02f + 1e-4f : o * 1.15f + 1e-3f;
        if (weighted < bestWeighted) {
            bestWeighted = weighted;
            bestDepth = o;
            bestN = o1 < o2 ? L : -L;   // od pudła do trójkąta
            bestKind = kind;
        }
        return true;
    };
    if (!test(fn, 0)) return false;
    for (int i = 0; i < 3; ++i) {
        if (!test(box.axis[i], 1)) return false;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!test(cross(box.axis[i], te[j]), 2)) return false;
        }
    }
    out.normal = bestN;
    if (bestKind != 2) {
        // Normalna trójkąta zwrócona od pudła - narożnik "za" płaszczyzną jest w trójkącie.
        const Vec3 away = dot(fn, bestN) >= 0.0f ? fn : -fn;
        Vec3 verts[8];
        boxVertices(box, verts);
        for (const Vec3& v : verts) {
            const float d = dot(v - A, away);
            if (d <= 0.0f) continue;
            const Vec3 onPlane = v - away * d;
            bool interior = false;
            const Vec3 q = closestPointOnTriangle(onPlane, A, B, C, &interior);
            if (lengthSq(q - onPlane) > 1e-6f) continue;   // poza trójkątem
            out.add(v - away * (d * 0.5f), bestKind == 0 ? d : std::min(d, bestDepth));
        }
        // Wierzchołek trójkąta wewnątrz pudła: głębokość = droga wzdłuż normalnej do wyjścia z pudła (promień
        // z wierzchołka w układzie pudła). Rzut pudła na normalną byłby zły dla przechylonej skrzyni - mierzyłby
        // do jej narożnika, a nie do ściany nad wierzchołkiem.
        for (const Vec3& t : tv) {
            const Vec3 rel = t - box.center;
            bool inside = true;
            float exitDist = 1e30f;
            for (int i = 0; i < 3; ++i) {
                const float p = dot(rel, box.axis[i]), dn = dot(bestN, box.axis[i]);
                inside &= std::abs(p) <= box.half[i] + 1e-4f;
                if (std::abs(dn) > 1e-6f) exitDist = std::min(exitDist, ((dn > 0.0f ? box.half[i] - p : box.half[i] + p)) / std::abs(dn));
            }
            if (inside) out.add(t, std::min(bestDepth, exitDist));
        }
    }
    if (out.count == 0) {
        // Krawędź-krawędź: najbliższa para (12 krawędzi pudła x 3 krawędzie trójkąta).
        Vec3 verts[8];
        boxVertices(box, verts);
        float bestDist = 1e30f;
        Vec3 point{};
        for (int i = 0; i < 8; ++i) {
            for (int bit = 1; bit < 8; bit <<= 1) {
                if (i & bit) continue;
                for (int j = 0; j < 3; ++j) {
                    Vec3 cb, ct;
                    closestPointsSegments(verts[i], verts[i | bit], tv[j], tv[(j + 1) % 3], cb, ct);
                    const float d2 = lengthSq(cb - ct);
                    if (d2 < bestDist) {
                        bestDist = d2;
                        point = (cb + ct) * 0.5f;
                    }
                }
            }
        }
        out.add(point, bestDepth);
    }
    return true;
}

bool convexTriangle(const ShapeInstance& s, const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn, float margin, Manifold& out);

// Kontakt z trójkątem t siatki dla kształtu w układzie siatki. margin - tylko dla otoczki (pozostałe
// kształty są już powiększone o zapas przez collideMesh).
bool shapeTriangle(const ShapeInstance& s, const TriangleMesh& mesh, int t, TriContact& out, float margin) {
    Vec3 A, B, C;
    mesh.triangle(t, A, B, C);
    const Vec3& fn = mesh.normal(t);
    switch (s.shape->type) {
    case ShapeType::Sphere: return sphereTriangle(s.position, s.shape->radius, A, B, C, fn, out);
    case ShapeType::Capsule: {
        Vec3 p0, p1;
        capsuleSegment(s, p0, p1);
        return capsuleTriangle(p0, p1, s.shape->radius, A, B, C, fn, out);
    }
    case ShapeType::Box: return boxTriangle(worldBox(s), A, B, C, fn, out);
    case ShapeType::Convex: {
        Manifold m;
        if (!s.shape->hull || !convexTriangle(s, A, B, C, fn, margin, m)) return false;
        out.normal = m.normal;
        for (int i = 0; i < m.count; ++i) out.add(m.points[i].position, m.points[i].depth + margin);   // collideMesh odejmie zapas
        return true;
    }
    case ShapeType::Compound:   // części rozdziela collideMulti
    case ShapeType::Mesh: return false;
    }
    return false;
}

} // namespace

int collideMesh(const ShapeInstance& a, const ShapeInstance& meshInst, Manifold* out, int maxOut, float margin) {
    const TriangleMesh* mesh = meshInst.shape->mesh.get();
    if (!mesh || maxOut <= 0 || a.shape->type == ShapeType::Mesh) return 0;
    const Quaternion inv = conjugate(meshInst.orientation);
    // Kształt w układzie siatki, powiększony o zapas kontaktów spekulacyjnych (trójkątów nie powiększamy).
    const Shape grown = margin > 0.0f ? inflated(*a.shape, margin) : *a.shape;
    const ShapeInstance local{&grown, rotateVector(inv, a.position - meshInst.position), normalize(multiply(inv, a.orientation))};
    Vec3 lo, hi;
    shapeAabb(local, lo, hi);
    lo -= Vec3{margin, margin, margin};   // otoczka nie jest powiększana - zapas dokładamy do AABB
    hi += Vec3{margin, margin, margin};
    int count = 0;
    mesh->query(lo, hi, [&](int t) {
        TriContact tc;
        if (!shapeTriangle(local, *mesh, t, tc, margin)) return;
        const Vec3 n = rotateVector(meshInst.orientation, tc.normal);
        // Grupa kontaktów o podobnej normalnej (kilka trójkątów jednej płaszczyzny = jeden manifold).
        int g = -1;
        float bestDot = -2.0f;
        for (int i = 0; i < count; ++i) {
            const float d = dot(out[i].normal, n);
            if (d > bestDot) {
                bestDot = d;
                g = i;
            }
        }
        if (bestDot < 0.98f && count < maxOut) {
            g = count++;
            out[g] = Manifold{};
            out[g].normal = n;
        }
        for (int k = 0; k < tc.count; ++k) {
            const Vec3 p = meshInst.position + rotateVector(meshInst.orientation, tc.points[k]);
            const float depth = tc.depth[k] - margin;
            // Ten sam punkt z dwóch trójkątów (wspólna krawędź) - zostaje głębszy.
            bool merged = false;
            for (int i = 0; i < out[g].count; ++i) {
                if (lengthSq(out[g].points[i].position - p) < 1e-4f) {
                    out[g].points[i].depth = std::max(out[g].points[i].depth, depth);
                    merged = true;
                    break;
                }
            }
            if (!merged) out[g].add(p, depth);
        }
    });
    return count;
}

// =====================================================================================
// Bryły wypukłe: otoczka z kulą / kapsułą (GJK), otoczka z pudłem / otoczką / trójkątem siatki (SAT)
// =====================================================================================

namespace {

// Rdzeń kształtu do GJK: kula - środek (+ promień), kapsuła - odcinek (+ promień), pudło - 8 narożników,
// otoczka - jej wierzchołki, trójkąt - 3 wierzchołki. Punkty małych kształtów trzyma CoreStore wołającego.
struct CoreStore {
    Vec3 pts[8];
};

// Rdzeń kształtu dla GJK (punkty + promień zaokrąglenia) - GJK potrzebuje tylko funkcji podparcia.
ConvexCore makeCore(const ShapeInstance& s, CoreStore& st) {
    ConvexCore c;
    c.position = s.position;
    c.orientation = s.orientation;
    c.points = st.pts;
    switch (s.shape->type) {
    case ShapeType::Sphere:
        st.pts[0] = {};
        c.count = 1;
        c.radius = s.shape->radius;
        break;
    case ShapeType::Capsule:
        st.pts[0] = {0.0f, -s.shape->halfHeight, 0.0f};
        st.pts[1] = {0.0f, s.shape->halfHeight, 0.0f};
        c.count = 2;
        c.radius = s.shape->radius;
        break;
    case ShapeType::Box: {
        const Vec3& h = s.shape->halfExtents;
        for (int i = 0; i < 8; ++i) st.pts[i] = {(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z};
        c.count = 8;
        break;
    }
    case ShapeType::Convex:
        c.points = s.shape->hull->vertices().data();
        c.count = static_cast<int>(s.shape->hull->vertices().size());
        break;
    default:
        st.pts[0] = {};
        c.count = 1;
        break;
    }
    return c;
}

// Ściana bryły najbardziej zwrócona w kierunku dir (świat) jako wielokąt - do punktów kontaktu "ściana na
// ścianie". Kula: brak (count 0). Kapsuła: odcinek (2 punkty), gdy leży w poprzek kierunku, inaczej koniec.
struct FacePoly {
    Vec3 n{};
    Vec3 p[32];
    int count = 0;
};

// Ściana kształtu najbardziej zwrócona w kierunku dir (pudło - jedna z 6 ścian, otoczka - ściana o największym
// dot(normalna, dir)). Z dwóch takich ścian obcinanie (clipContacts) robi kilka punktów kontaktu - skrzynia leżąca
// płasko na drugiej dostaje 4 punkty, nie 1, i nie kołysze się.
void supportFace(const ShapeInstance& s, const Vec3& dir, FacePoly& f) {
    f.count = 0;
    const Vec3 local = rotateVector(conjugate(s.orientation), dir);
    auto world = [&](const Vec3& p) { return s.position + rotateVector(s.orientation, p); };
    switch (s.shape->type) {
    case ShapeType::Box: {
        const float c[3] = {local.x, local.y, local.z};
        int ax = 0;
        for (int i = 1; i < 3; ++i) {
            if (std::abs(c[i]) > std::abs(c[ax])) ax = i;
        }
        const float sign = c[ax] >= 0.0f ? 1.0f : -1.0f;
        const float h[3] = {s.shape->halfExtents.x, s.shape->halfExtents.y, s.shape->halfExtents.z};
        const int iu = (ax + 1) % 3, iv = (ax + 2) % 3;   // u x v = oś ściany
        Vec3 e[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        const Vec3 n = e[ax] * sign, u = e[iu] * h[iu], v = e[iv] * h[iv], center = n * h[ax];
        // Kolejność przeciwna do wskazówek zegara patrząc z zewnątrz (od strony n).
        const float su[4] = {1, -1, -1, 1}, sv[4] = {1, 1, -1, -1};
        for (int k = 0; k < 4; ++k) {
            const int kk = sign > 0.0f ? k : 3 - k;
            f.p[k] = world(center + u * su[kk] + v * sv[kk]);
        }
        f.count = 4;
        f.n = rotateVector(s.orientation, n);
        break;
    }
    case ShapeType::Convex: {
        const ConvexHull& hull = *s.shape->hull;
        const ConvexHull::Face& face = hull.faces()[hull.bestFace(local)];
        for (int id : face.loop) {
            if (f.count < 32) f.p[f.count++] = world(hull.vertices()[id]);
        }
        f.n = rotateVector(s.orientation, face.normal);
        break;
    }
    case ShapeType::Capsule: {
        const Vec3 axis = rotateVector(s.orientation, {0.0f, 1.0f, 0.0f});
        const Vec3 a = world({0.0f, -s.shape->halfHeight, 0.0f}), b = world({0.0f, s.shape->halfHeight, 0.0f});
        if (std::abs(dot(axis, dir)) < 0.3f) {
            f.p[0] = a;
            f.p[1] = b;
            f.count = 2;
        } else {
            f.p[0] = dot(b - a, dir) > 0.0f ? b : a;
            f.count = 1;
        }
        f.n = dir;
        break;
    }
    default: break;
    }
}

// Obcinanie wielokąta (albo odcinka, count 2) półprzestrzenią dot(x - p0, side) <= 0 (Sutherland-Hodgman).
int clipByPlane(const Vec3* in, int count, const Vec3& p0, const Vec3& side, Vec3* out) {
    int k = 0;
    if (count == 1) {
        if (dot(in[0] - p0, side) <= 1e-5f) out[k++] = in[0];
        return k;
    }
    const int edges = count == 2 ? 1 : count;   // odcinek: jedna krawędź, bez zamykania
    for (int i = 0; i < edges; ++i) {
        const Vec3& a = in[i];
        const Vec3& b = in[(i + 1) % count];
        const float da = dot(a - p0, side), db = dot(b - p0, side);
        if (da <= 1e-5f && k < 32) out[k++] = a;
        if ((da < 0.0f) != (db < 0.0f) && std::abs(da - db) > 1e-12f && k < 32) out[k++] = a + (b - a) * (da / (da - db));
        if (count == 2 && db <= 1e-5f && k < 32) out[k++] = b;
    }
    return k;
}

// Punkty kontaktu dwóch brył wypukłych o znanej normalnej n (od A do B): ściana odniesienia (ta z brył,
// której ściana jest najbardziej zgodna z normalną) i wielokąt drugiej bryły obcięty bokami tej ściany -
// jak w pudło-pudło. Zwraca false, gdy ściany nie pasują (styk krawędzią) - wtedy jeden punkt z GJK/EPA.
bool clipContacts(const FacePoly& fa, float ra, const FacePoly& fb, float rb, const Vec3& n, float margin, Manifold& out) {
    const float alignA = fa.count >= 3 ? dot(fa.n, n) : -1.0f;
    const float alignB = fb.count >= 3 ? dot(fb.n, -n) : -1.0f;
    if (std::max(alignA, alignB) < 0.7f) return false;
    const bool refIsA = alignA >= alignB - 0.01f;   // remis -> A (stabilny wybór z klatki na klatkę)
    const FacePoly& ref = refIsA ? fa : fb;
    const FacePoly& inc = refIsA ? fb : fa;
    const float incRadius = refIsA ? rb : ra;
    if (inc.count == 0) return false;   // kula - jeden punkt
    Vec3 bufA[32], bufB[32];
    int count = 0;
    for (int i = 0; i < inc.count && i < 32; ++i) bufA[count++] = inc.p[i] - ref.n * incRadius;   // powierzchnia kapsuły
    Vec3* cur = bufA;
    Vec3* next = bufB;
    for (int i = 0; i < ref.count && count > 0; ++i) {
        const Vec3 edge = ref.p[(i + 1) % ref.count] - ref.p[i];
        const Vec3 side = cross(edge, ref.n);   // na zewnątrz ściany (wielokąt przeciwnie do wskazówek zegara)
        count = clipByPlane(cur, count, ref.p[i], side, next);
        std::swap(cur, next);
    }
    Vec3 pts[32];
    float depth[32];
    int k = 0;
    for (int i = 0; i < count; ++i) {
        const float sep = dot(cur[i] - ref.p[0], ref.n);   // < 0 - pod ścianą odniesienia
        if (sep > margin) continue;
        pts[k] = cur[i] - ref.n * (sep * 0.5f);
        depth[k] = -sep;
        ++k;
    }
    if (k == 0) return false;
    out.count = 0;
    out.normal = refIsA ? ref.n : -ref.n;
    addReduced(out, out.normal, pts, depth, k);
    return true;
}

// Wielościan wypukły (pudło, otoczka, trójkąt) w świecie - dane do SAT: wierzchołki, normalne ścian,
// różne kierunki krawędzi i krawędzie (do punktu styku krawędź-krawędź).
struct Polytope {
    std::vector<Vec3> verts;
    std::vector<Vec3> faceN;
    std::vector<Vec3> edgeDirs;
    std::vector<std::array<int, 2>> edges;
    std::vector<int> edgeDirOf;
    // Czyści listy, zostawiając zarezerwowaną pamięć (wielościan jest używany ponownie w kolejnych testach).
    void clear() {
        verts.clear();
        faceN.clear();
        edgeDirs.clear();
        edges.clear();
        edgeDirOf.clear();
    }
};

// Wielościan do SAT w świecie: wierzchołki, normalne ścian, kierunki krawędzi (pudło - 3 osie, otoczka - z jej danych).
void makePolytope(const ShapeInstance& s, Polytope& p) {
    p.clear();
    auto world = [&](const Vec3& v) { return s.position + rotateVector(s.orientation, v); };
    if (s.shape->type == ShapeType::Box) {
        const Vec3& h = s.shape->halfExtents;
        for (int i = 0; i < 8; ++i) p.verts.push_back(world({(i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z}));
        const Vec3 ax[3] = {rotateVector(s.orientation, {1, 0, 0}), rotateVector(s.orientation, {0, 1, 0}),
                            rotateVector(s.orientation, {0, 0, 1})};
        p.faceN.assign(ax, ax + 3);
        p.edgeDirs.assign(ax, ax + 3);
        for (int i = 0; i < 8; ++i) {
            for (int bit = 0; bit < 3; ++bit) {
                if (i & (1 << bit)) continue;
                p.edges.push_back({i, i | (1 << bit)});
                p.edgeDirOf.push_back(bit);
            }
        }
        return;
    }
    const ConvexHull& hull = *s.shape->hull;
    for (const Vec3& v : hull.vertices()) p.verts.push_back(world(v));
    for (const auto& f : hull.faces()) p.faceN.push_back(rotateVector(s.orientation, f.normal));
    for (const Vec3& d : hull.edgeDirections()) p.edgeDirs.push_back(rotateVector(s.orientation, d));
    p.edges = hull.edges();
    p.edgeDirOf = hull.edgeDirectionOf();
}

// Trójkąt (np. z siatki terenu) jako płaski wielościan do SAT: 3 wierzchołki, jedna normalna, 3 krawędzie.
void makeTriangle(const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn, Polytope& p) {
    p.clear();
    p.verts = {A, B, C};
    p.faceN = {fn};
    p.edgeDirs = {normalize(B - A), normalize(C - B), normalize(A - C)};
    p.edges = {{0, 1}, {1, 2}, {2, 0}};
    p.edgeDirOf = {0, 1, 2};
}

// SAT dla dwóch wielościanów: osie = normalne ścian A, ścian B i iloczyny kierunków krawędzi. Brak przerwy
// większej niż margin na każdej osi = kontakt; oś najmniejszego nałożenia daje normalną (od A do B) i
// głębokość (ujemna = odstęp, kontakt spekulacyjny). Osie krawędziowe mają lekką karę (stabilniejsze ściany).
struct SatResult {
    Vec3 n{};
    float depth = 0.0f;
    bool edgeAxis = false;
    int dirA = -1, dirB = -1;
};

// SAT (twierdzenie o osi rozdzielającej): dwie bryły wypukłe NIE stykają się, jeśli istnieje oś, na której ich rzuty
// (przedziały [lo, hi]) się nie nakładają. Osie do sprawdzenia: normalne ścian obu brył i iloczyny wektorowe par
// krawędzi. Oś z najmniejszym nałożeniem to normalna kontaktu, a nałożenie - głębokość.
bool polytopeSat(const Polytope& A, const Polytope& B, float margin, SatResult& r) {
    auto project = [](const Polytope& P, const Vec3& L, float& lo, float& hi) {
        lo = hi = dot(P.verts[0], L);
        for (size_t i = 1; i < P.verts.size(); ++i) {
            const float d = dot(P.verts[i], L);
            lo = std::min(lo, d);
            hi = std::max(hi, d);
        }
    };
    float bestWeighted = 1e30f;
    auto test = [&](Vec3 L, bool edge, int da, int db) {
        const float len = length(L);
        if (len < 1e-5f) return true;   // równoległe krawędzie - brak osi
        L = L * (1.0f / len);
        float loA, hiA, loB, hiB;
        project(A, L, loA, hiA);
        project(B, L, loB, hiB);
        const float o1 = hiA - loB, o2 = hiB - loA;
        const float o = std::min(o1, o2);
        if (o < -margin) return false;   // oś rozdzielająca
        const float weighted = edge ? o * 1.05f + 1e-3f : o;
        if (weighted < bestWeighted) {
            bestWeighted = weighted;
            r.n = o1 < o2 ? L : -L;
            r.depth = o;
            r.edgeAxis = edge;
            r.dirA = da;
            r.dirB = db;
        }
        return true;
    };
    for (const Vec3& n : A.faceN) {
        if (!test(n, false, -1, -1)) return false;
    }
    for (const Vec3& n : B.faceN) {
        if (!test(n, false, -1, -1)) return false;
    }
    for (int i = 0; i < static_cast<int>(A.edgeDirs.size()); ++i) {
        for (int j = 0; j < static_cast<int>(B.edgeDirs.size()); ++j) {
            if (!test(cross(A.edgeDirs[i], B.edgeDirs[j]), true, i, j)) return false;
        }
    }
    return bestWeighted < 1e29f;
}

// Styk krawędź-krawędź: krawędź A o kierunku dirA wysunięta najdalej wzdłuż n, krawędź B o kierunku dirB
// najdalej przeciw n; punkt między ich najbliższymi punktami.
Vec3 edgeContactPoint(const Polytope& A, const Polytope& B, const SatResult& r) {
    auto pick = [](const Polytope& P, int dir, const Vec3& n) {
        int best = -1;
        float bd = -1e30f;
        for (size_t i = 0; i < P.edges.size(); ++i) {
            if (P.edgeDirOf[i] != dir) continue;
            const float d = dot(P.verts[P.edges[i][0]] + P.verts[P.edges[i][1]], n);
            if (d > bd) {
                bd = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    };
    const int ea = pick(A, r.dirA, r.n), eb = pick(B, r.dirB, -r.n);
    if (ea < 0 || eb < 0) return (A.verts[0] + B.verts[0]) * 0.5f;
    Vec3 ca, cb;
    closestPointsSegments(A.verts[A.edges[ea][0]], A.verts[A.edges[ea][1]], B.verts[B.edges[eb][0]], B.verts[B.edges[eb][1]], ca, cb);
    return (ca + cb) * 0.5f;
}

// Dwa wielościany: SAT, potem punkty z obcięcia ścian (albo jeden punkt krawędź-krawędź).
template <class FaceA, class FaceB>
bool polytopePair(const Polytope& A, FaceA faceA, const Polytope& B, FaceB faceB, float margin, Manifold& out) {
    out.count = 0;
    SatResult r;
    if (!polytopeSat(A, B, margin, r)) return false;
    if (!r.edgeAxis) {
        FacePoly fa, fb;
        faceA(r.n, fa);
        faceB(-r.n, fb);
        if (clipContacts(fa, 0.0f, fb, 0.0f, r.n, margin, out)) return true;
    }
    out.normal = r.n;
    out.add(r.edgeAxis ? edgeContactPoint(A, B, r) : (A.verts[0] + B.verts[0]) * 0.5f, r.depth);
    if (!r.edgeAxis) {
        // Ściany nie dały punktów (rzadkie - np. wierzchołek w wierzchołek): najgłębszy wierzchołek B.
        int deepest = 0;
        for (size_t i = 1; i < B.verts.size(); ++i) {
            if (dot(B.verts[i], r.n) < dot(B.verts[deepest], r.n)) deepest = static_cast<int>(i);
        }
        out.points[0].position = B.verts[deepest] + r.n * (r.depth * 0.5f);
    }
    return true;
}

// Kula / kapsuła (rdzeń z promieniem) i otoczka. GJK daje odległość rdzeni; gdy rdzeń wszedł do środka
// otoczki - najpłytsza ściana (najmniejsze wypchnięcie). Normalna od kształtu okrągłego do otoczki.
bool roundHull(const ShapeInstance& round, const ShapeInstance& hullInst, float margin, Manifold& out) {
    out.count = 0;
    CoreStore sr, sh;
    const ConvexCore cr = makeCore(round, sr), ch = makeCore(hullInst, sh);
    const GjkResult g = gjkDistance(cr, ch);
    Vec3 n;
    float depth;
    if (!g.overlap && g.distance > 1e-5f) {
        if (g.distance >= cr.radius + margin) return false;
        n = (g.pointB - g.pointA) * (1.0f / g.distance);
        depth = cr.radius - g.distance;
    } else {
        // Rdzeń w otoczce: dla każdej ściany najgłębszy punkt rdzenia; wygrywa ściana z najmniejszym wypchnięciem.
        const ConvexHull& hull = *hullInst.shape->hull;
        const Quaternion inv = conjugate(hullInst.orientation);
        float bestPen = 1e30f;
        Vec3 bestN{0, 1, 0};
        for (const auto& f : hull.faces()) {
            float minS = 1e30f;
            for (int k = 0; k < cr.count; ++k) {
                const Vec3 pw = cr.position + rotateVector(cr.orientation, cr.points[k]);
                minS = std::min(minS, dot(f.normal, rotateVector(inv, pw - hullInst.position)) - f.offset);
            }
            const float pen = cr.radius - minS;
            if (pen < bestPen) {
                bestPen = pen;
                bestN = f.normal;
            }
        }
        n = -rotateVector(hullInst.orientation, bestN);   // od kuli do otoczki = przeciw normalnej ściany
        depth = bestPen;
    }
    FacePoly fr, fh;
    supportFace(round, n, fr);
    supportFace(hullInst, -n, fh);
    if (clipContacts(fr, cr.radius, fh, 0.0f, n, margin, out)) return true;   // leżąca kapsuła: 2 punkty
    out.normal = n;
    const Vec3 deepestRound = cr.support(n) + n * cr.radius;
    out.add(deepestRound - n * (depth * 0.5f), depth);
    return true;
}

// Kontakt dwóch kształtów wypukłych: zaokrąglone (kula, kapsuła) przez GJK na rdzeniu + promień, wielościany przez SAT
// i obcinanie ścian (wiele punktów kontaktu).
bool convexPair(const ShapeInstance& a, const ShapeInstance& b, Manifold& out, float margin) {
    const ShapeType ta = a.shape->type, tb = b.shape->type;
    const bool roundA = ta == ShapeType::Sphere || ta == ShapeType::Capsule;
    const bool roundB = tb == ShapeType::Sphere || tb == ShapeType::Capsule;
    if (roundA) return roundHull(a, b, margin, out);
    if (roundB) {
        if (!roundHull(b, a, margin, out)) return false;
        out.normal = -out.normal;
        return true;
    }
    thread_local Polytope pa, pb;
    makePolytope(a, pa);
    makePolytope(b, pb);
    return polytopePair(
        pa, [&](const Vec3& d, FacePoly& f) { supportFace(a, d, f); }, pb, [&](const Vec3& d, FacePoly& f) { supportFace(b, d, f); },
        margin, out);
}

// Otoczka wypukła z trójkątem siatki (układ siatki). Trójkąt jest dwustronny - ściana zwrócona do bryły.
bool convexTriangle(const ShapeInstance& s, const Vec3& A, const Vec3& B, const Vec3& C, const Vec3& fn, float margin, Manifold& out) {
    thread_local Polytope ps, pt;
    makePolytope(s, ps);
    makeTriangle(A, B, C, fn, pt);
    return polytopePair(
        ps, [&](const Vec3& d, FacePoly& f) { supportFace(s, d, f); }, pt,
        [&](const Vec3& d, FacePoly& f) {
            // Ściana trójkąta zwrócona w kierunku d, wierzchołki przeciwnie do wskazówek zegara od jej strony.
            const bool front = dot(fn, d) >= 0.0f;
            f.n = front ? fn : -fn;
            f.p[0] = A;
            f.p[1] = front ? B : C;
            f.p[2] = front ? C : B;
            f.count = 3;
        },
        margin, out);
}

// Część kształtu złożonego postawiona w świecie (położenie i obrót bryły złożone z położeniem części).
ShapeInstance childInstance(const ShapeInstance& parent, const CompoundShape::Child& ch) {
    return {&ch.shape, parent.position + rotateVector(parent.orientation, ch.position), normalize(multiply(parent.orientation, ch.orientation))};
}

} // namespace

int collideMulti(const ShapeInstance& a, const ShapeInstance& b, Manifold* out, int maxOut, float margin) {
    if (maxOut <= 0) return 0;
    const ShapeType ta = a.shape->type, tb = b.shape->type;
    if (ta == ShapeType::Compound || tb == ShapeType::Compound) {
        // Każda część osobno; normalne zostają "od a do b", bo część a to nadal a.
        const bool split = ta == ShapeType::Compound;
        const ShapeInstance& whole = split ? a : b;
        if (!whole.shape->compound) return 0;
        int n = 0;
        for (const auto& ch : whole.shape->compound->children()) {
            const ShapeInstance part = childInstance(whole, ch);
            n += split ? collideMulti(part, b, out + n, maxOut - n, margin) : collideMulti(a, part, out + n, maxOut - n, margin);
            if (n >= maxOut) break;
        }
        return n;
    }
    if (tb == ShapeType::Mesh) return collideMesh(a, b, out, maxOut, margin);
    if (ta == ShapeType::Mesh) {
        const int n = collideMesh(b, a, out, maxOut, margin);
        for (int i = 0; i < n; ++i) out[i].normal = -out[i].normal;
        return n;
    }
    return collideShapes(a, b, out[0], margin) ? 1 : 0;
}

// Kontakty kształtu z terenem (kształt złożony - każda część osobno); zwraca liczbę zapisanych manifoldów.
int collideTerrainMulti(const ShapeInstance& a, const HeightFunction& height, Manifold* out, int maxOut, float margin) {
    if (maxOut <= 0) return 0;
    if (a.shape->type == ShapeType::Compound) {
        if (!a.shape->compound) return 0;
        int n = 0;
        for (const auto& ch : a.shape->compound->children()) {
            n += collideTerrainMulti(childInstance(a, ch), height, out + n, maxOut - n, margin);
            if (n >= maxOut) break;
        }
        return n;
    }
    return collideTerrain(a, height, out[0], margin) ? 1 : 0;
}

// Kontakt spekulacyjny: kształty powiększone o połowę zapasu każdy, potem głębokość pomniejszona o cały
// zapas - punkt oddalony o mniej niż margin dostaje ujemną głębokość (= odstęp ze znakiem minus).
bool collideShapes(const ShapeInstance& a, const ShapeInstance& b, Manifold& out, float margin) {
    if (a.shape->type == ShapeType::Compound || b.shape->type == ShapeType::Compound) {
        // Kształt złożony: najgłębsza z grup kontaktów części (zapytaniom wystarcza jedna).
        out.count = 0;
        Manifold groups[8];
        const int n = collideMulti(a, b, groups, 8, margin);
        int best = -1;
        float deepest = -1e30f;
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < groups[i].count; ++k) {
                if (groups[i].points[k].depth > deepest) {
                    deepest = groups[i].points[k].depth;
                    best = i;
                }
            }
        }
        if (best < 0) return false;
        out = groups[best];
        return true;
    }
    if ((a.shape->type == ShapeType::Convex || b.shape->type == ShapeType::Convex) && a.shape->type != ShapeType::Mesh &&
        b.shape->type != ShapeType::Mesh) {
        if ((a.shape->type == ShapeType::Convex && !a.shape->hull) || (b.shape->type == ShapeType::Convex && !b.shape->hull)) return false;
        return convexPair(a, b, out, margin);
    }
    if (a.shape->type == ShapeType::Mesh || b.shape->type == ShapeType::Mesh) {
        // Siatka: z kilku grup kontaktów (różne normalne) zwracamy najgłębszą - wystarcza zapytaniom
        // (rzut kształtu, przenikania). Symulacja woła collideMesh i dostaje wszystkie.
        out.count = 0;
        const bool aIsMesh = a.shape->type == ShapeType::Mesh;
        Manifold groups[4];
        const int n = collideMesh(aIsMesh ? b : a, aIsMesh ? a : b, groups, 4, margin);
        int best = -1;
        float deepest = -1e30f;
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < groups[i].count; ++k) {
                if (groups[i].points[k].depth > deepest) {
                    deepest = groups[i].points[k].depth;
                    best = i;
                }
            }
        }
        if (best < 0) return false;
        out = groups[best];
        if (aIsMesh) out.normal = -out.normal;
        return true;
    }
    if (margin > 0.0f && a.shape->type == ShapeType::Box && b.shape->type == ShapeType::Box) {
        // Najczęstsza para (skrzynie): pudła powiększone wprost w WorldBox, bez kopiowania kształtów.
        WorldBox wa = worldBox(a), wb = worldBox(b);
        for (int k = 0; k < 3; ++k) {
            wa.half[k] += margin * 0.5f;
            wb.half[k] += margin * 0.5f;
        }
        out.count = 0;
        if (!boxBox(wa, wb, out)) return false;
        for (int i = 0; i < out.count; ++i) out.points[i].depth -= margin;
        return true;
    }
    if (margin > 0.0f) {
        const Shape sa = inflated(*a.shape, margin * 0.5f), sb = inflated(*b.shape, margin * 0.5f);
        if (!collideShapes({&sa, a.position, a.orientation}, {&sb, b.position, b.orientation}, out, 0.0f)) return false;
        for (int i = 0; i < out.count; ++i) out.points[i].depth -= margin;
        return true;
    }
    out.count = 0;
    const ShapeType ta = a.shape->type, tb = b.shape->type;
    // Kolejność par: kula < kapsuła < pudło. Para odwrotna - zamieniamy i odwracamy normalną.
    if (static_cast<int>(ta) > static_cast<int>(tb)) {
        if (!collideShapes(b, a, out, 0.0f)) return false;
        out.normal = -out.normal;
        std::swap(out.a, out.b);
        return true;
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Sphere) {
        return spheres(a.position, a.shape->radius, b.position, b.shape->radius, out);
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Capsule) {
        Vec3 p0, p1;
        capsuleSegment(b, p0, p1);
        return spheres(a.position, a.shape->radius, closestPointOnSegment(p0, p1, a.position), b.shape->radius, out);
    }
    if (ta == ShapeType::Capsule && tb == ShapeType::Capsule) {
        Vec3 a0, a1, b0, b1, ca, cb;
        capsuleSegment(a, a0, a1);
        capsuleSegment(b, b0, b1);
        closestPointsSegments(a0, a1, b0, b1, ca, cb);
        return spheres(ca, a.shape->radius, cb, b.shape->radius, out);
    }
    if (ta == ShapeType::Sphere && tb == ShapeType::Box) {
        return sphereBox(a.position, a.shape->radius, worldBox(b), out);
    }
    if (ta == ShapeType::Capsule && tb == ShapeType::Box) {
        Vec3 p0, p1;
        capsuleSegment(a, p0, p1);
        return capsuleBox(p0, p1, a.shape->radius, worldBox(b), out);
    }
    return boxBox(worldBox(a), worldBox(b), out);
}

bool collideTerrain(const ShapeInstance& a, const HeightFunction& height, Manifold& out, float margin) {
    out.count = 0;
    if (!height || a.shape->type == ShapeType::Mesh) return false;
    if (a.shape->type == ShapeType::Compound) {
        // Najgłębsza grupa części (symulacja woła collideTerrainMulti i dostaje wszystkie).
        Manifold groups[8];
        const int n = collideTerrainMulti(a, height, groups, 8, margin);
        int best = -1;
        float deepest = -1e30f;
        for (int i = 0; i < n; ++i) {
            for (int k = 0; k < groups[i].count; ++k) {
                if (groups[i].points[k].depth > deepest) {
                    deepest = groups[i].points[k].depth;
                    best = i;
                }
            }
        }
        if (best < 0) return false;
        out = groups[best];
        return true;
    }
    if (margin > 0.0f && a.shape->type != ShapeType::Box && a.shape->type != ShapeType::Convex) {
        const Shape sa = inflated(*a.shape, margin);
        if (!collideTerrain({&sa, a.position, a.orientation}, height, out, 0.0f)) return false;
        for (int i = 0; i < out.count; ++i) out.points[i].depth -= margin;
        return true;
    }
    switch (a.shape->type) {
    case ShapeType::Sphere:
        return sphereTerrain(a.position, a.shape->radius, height, out);
    case ShapeType::Capsule: {
        Vec3 p0, p1;
        capsuleSegment(a, p0, p1);
        bool any = sphereTerrain(p0, a.shape->radius, height, out);
        any |= sphereTerrain(p1, a.shape->radius, height, out);
        return any;
    }
    case ShapeType::Box:
    case ShapeType::Convex: {
        // Narożniki pudła / wierzchołki otoczki pod powierzchnią terenu (głębokość wzdłuż normalnej).
        Vec3 boxVerts[8];
        const Vec3* verts = boxVerts;
        int count = 8;
        std::vector<Vec3> hullVerts;
        if (a.shape->type == ShapeType::Box) {
            boxVertices(worldBox(a), boxVerts);
        } else {
            if (!a.shape->hull) return false;
            for (const Vec3& v : a.shape->hull->vertices()) hullVerts.push_back(a.position + rotateVector(a.orientation, v));
            verts = hullVerts.data();
            count = static_cast<int>(hullVerts.size());
        }
        Vec3 nSum{};
        Vec3 pts[32];
        float depths[32];
        int k = 0;
        for (int i = 0; i < count && k < 32; ++i) {
            const Vec3& v = verts[i];
            const float h = height(v.x, v.z);
            if (v.y >= h + margin) continue;
            const Vec3 n = terrainNormal(height, v.x, v.z);
            const float depth = (h - v.y) * n.y;
            if (depth <= -margin) continue;   // margin > 0: narożnik tuż nad terenem - kontakt spekulacyjny
            nSum += n;
            pts[k] = v + n * (depth * 0.5f);
            depths[k] = depth;
            ++k;
        }
        if (k == 0) return false;
        out.normal = -normalize(nSum);
        addReduced(out, out.normal, pts, depths, k);   // z wielu wierzchołków - 4 o największej podstawie
        return true;
    }
    case ShapeType::Compound:
    case ShapeType::Mesh: return false;
    }
    return false;
}

// =====================================================================================
// Promień
// =====================================================================================

namespace {
// Promień-kula: rozwiązanie równania |o + t d - c|^2 = r^2 (d znormalizowany). -1 = brak trafienia.
float raySphere(const Vec3& o, const Vec3& d, const Vec3& c, float r) {
    const Vec3 m = o - c;
    const float b = dot(m, d);
    const float cc = dot(m, m) - r * r;
    if (cc > 0.0f && b > 0.0f) return -1.0f;
    const float disc = b * b - cc;
    if (disc < 0.0f) return -1.0f;
    return std::max(0.0f, -b - std::sqrt(disc));
}
} // namespace

bool rayShape(const ShapeInstance& s, const Vec3& origin, const Vec3& d, float maxT, float& tHit, Vec3& normal) {
    float best = maxT;
    bool hit = false;
    auto consider = [&](float t, const Vec3& n) {
        if (t < 0.0f || t >= best) return;
        best = t;
        normal = n;
        hit = true;
    };
    const Quaternion inv = conjugate(s.orientation);
    switch (s.shape->type) {
    case ShapeType::Sphere: {
        const float t = raySphere(origin, d, s.position, s.shape->radius);
        if (t >= 0.0f) consider(t, normalize((origin + d * t) - s.position));
        break;
    }
    case ShapeType::Capsule: {
        // Kapsuła = walec + dwie kule: walec w układzie osi kapsuły, kule na końcach odcinka.
        const Vec3 axis = rotateVector(s.orientation, {0.0f, 1.0f, 0.0f});
        const Vec3 p0 = s.position - axis * s.shape->halfHeight;
        for (const Vec3& c : {p0, s.position + axis * s.shape->halfHeight}) {
            const float t = raySphere(origin, d, c, s.shape->radius);
            if (t >= 0.0f) consider(t, normalize((origin + d * t) - c));
        }
        const Vec3 m = origin - p0;
        const float md = dot(m, axis), dd = dot(d, axis);
        const float a = 1.0f - dd * dd;
        const float k = dot(m, d) - md * dd;
        const float c = dot(m, m) - md * md - s.shape->radius * s.shape->radius;
        const float disc = k * k - a * c;
        if (a > 1e-6f && disc >= 0.0f) {
            const float t = (-k - std::sqrt(disc)) / a;
            const float sAx = md + t * dd;
            if (t >= 0.0f && sAx >= 0.0f && sAx <= 2.0f * s.shape->halfHeight) consider(t, normalize(origin + d * t - (p0 + axis * sAx)));
        }
        break;
    }
    case ShapeType::Box: {
        // Metoda płyt (slab) w układzie pudła.
        const Vec3 o = rotateVector(inv, origin - s.position);
        const Vec3 dl = rotateVector(inv, d);
        const float h[3] = {s.shape->halfExtents.x, s.shape->halfExtents.y, s.shape->halfExtents.z};
        const float oc[3] = {o.x, o.y, o.z}, dc[3] = {dl.x, dl.y, dl.z};
        float tmin = 0.0f, tmax = best;
        int axisHit = -1;
        float sign = 1.0f;
        for (int ax = 0; ax < 3; ++ax) {
            if (std::abs(dc[ax]) < 1e-8f) {
                if (oc[ax] < -h[ax] || oc[ax] > h[ax]) return false;
                continue;
            }
            float t1 = (-h[ax] - oc[ax]) / dc[ax], t2 = (h[ax] - oc[ax]) / dc[ax];
            float sg = -1.0f;
            if (t1 > t2) {
                std::swap(t1, t2);
                sg = 1.0f;
            }
            if (t1 > tmin) {
                tmin = t1;
                axisHit = ax;
                sign = sg;
            }
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
        Vec3 nl{};
        if (axisHit == 0) nl.x = sign;
        if (axisHit == 1) nl.y = sign;
        if (axisHit == 2) nl.z = sign;
        consider(tmin, axisHit >= 0 ? rotateVector(s.orientation, nl) : -d);
        break;
    }
    case ShapeType::Convex: {
        // Jak metoda płyt, ale płaszczyznami ścian otoczki: wejście = najpóźniejsze przejście przez ścianę
        // "od zewnątrz", wyjście = najwcześniejsze "od środka".
        if (!s.shape->hull) break;
        const Vec3 o = rotateVector(inv, origin - s.position);
        const Vec3 dl = rotateVector(inv, d);
        float tmin = 0.0f, tmax = best;
        int faceHit = -1;
        const auto& faces = s.shape->hull->faces();
        for (int i = 0; i < static_cast<int>(faces.size()); ++i) {
            const float denom = dot(faces[i].normal, dl);
            const float dist = faces[i].offset - dot(faces[i].normal, o);   // > 0: początek po wewnętrznej stronie
            if (std::abs(denom) < 1e-9f) {
                if (dist < 0.0f) return false;
                continue;
            }
            const float t = dist / denom;
            if (denom < 0.0f) {
                if (t > tmin) {
                    tmin = t;
                    faceHit = i;
                }
            } else {
                tmax = std::min(tmax, t);
            }
            if (tmin > tmax) return false;
        }
        consider(tmin, faceHit >= 0 ? rotateVector(s.orientation, faces[faceHit].normal) : -d);
        break;
    }
    case ShapeType::Compound: {
        if (!s.shape->compound) break;
        for (const auto& ch : s.shape->compound->children()) {
            const ShapeInstance part{&ch.shape, s.position + rotateVector(s.orientation, ch.position), multiply(s.orientation, ch.orientation)};
            float t = 0.0f;
            Vec3 n;
            if (rayShape(part, origin, d, best, t, n)) consider(t, n);
        }
        break;
    }
    case ShapeType::Mesh: {
        // Promień w układzie siatki, trójkąty z drzewa siatki (Möller-Trumbore); normalna ściany
        // zwrócona w stronę początku promienia (trójkąty są dwustronne).
        if (!s.shape->mesh) break;
        const Vec3 o = rotateVector(inv, origin - s.position);
        const Vec3 dl = rotateVector(inv, d);
        float t = 0.0f;
        const int tri = s.shape->mesh->raycast(o, dl, best, t);
        if (tri >= 0) {
            Vec3 nl = s.shape->mesh->normal(tri);
            if (dot(nl, dl) > 0.0f) nl = -nl;
            consider(t, rotateVector(s.orientation, nl));
        }
        break;
    }
    }
    if (hit) tHit = best;
    return hit;
}

// =====================================================================================
// Rzut kształtu
// =====================================================================================

void shapeAabb(const ShapeInstance& s, Vec3& lo, Vec3& hi) {
    Vec3 ext;
    switch (s.shape->type) {
    case ShapeType::Sphere:
        ext = {s.shape->radius, s.shape->radius, s.shape->radius};
        break;
    case ShapeType::Capsule: {
        const Vec3 up = rotateVector(s.orientation, {0.0f, s.shape->halfHeight, 0.0f});
        ext = {std::abs(up.x) + s.shape->radius, std::abs(up.y) + s.shape->radius, std::abs(up.z) + s.shape->radius};
        break;
    }
    case ShapeType::Box: {
        const Vec3& h = s.shape->halfExtents;
        const Matrix3 r = Matrix3::fromQuaternion(s.orientation);   // osie pudła - jedno przeliczenie zamiast 3 obrotów
        const Vec3 ax = r.col[0] * h.x, ay = r.col[1] * h.y, az = r.col[2] * h.z;
        ext = {std::abs(ax.x) + std::abs(ay.x) + std::abs(az.x), std::abs(ax.y) + std::abs(ay.y) + std::abs(az.y),
               std::abs(ax.z) + std::abs(ay.z) + std::abs(az.z)};
        break;
    }
    case ShapeType::Compound: {
        // Suma AABB części.
        if (!s.shape->compound) {
            lo = hi = s.position;
            return;
        }
        bool first = true;
        for (const auto& ch : s.shape->compound->children()) {
            const ShapeInstance part{&ch.shape, s.position + rotateVector(s.orientation, ch.position), multiply(s.orientation, ch.orientation)};
            Vec3 l, h;
            shapeAabb(part, l, h);
            lo = first ? l : Vec3{std::min(lo.x, l.x), std::min(lo.y, l.y), std::min(lo.z, l.z)};
            hi = first ? h : Vec3{std::max(hi.x, h.x), std::max(hi.y, h.y), std::max(hi.z, h.z)};
            first = false;
        }
        return;
    }
    case ShapeType::Convex:
    case ShapeType::Mesh: {
        // Granice otoczki / siatki (w ich układzie) obrócone jak pudło - AABB obróconego prostopadłościanu.
        const bool isHull = s.shape->type == ShapeType::Convex;
        if (isHull ? !s.shape->hull : !s.shape->mesh) {
            lo = hi = s.position;
            return;
        }
        const Vec3 mlo = isHull ? s.shape->hull->boundsLo() : s.shape->mesh->boundsLo();
        const Vec3 mhi = isHull ? s.shape->hull->boundsHi() : s.shape->mesh->boundsHi();
        const Vec3 center = s.position + rotateVector(s.orientation, (mlo + mhi) * 0.5f);
        const Vec3 h = (mhi - mlo) * 0.5f;
        const Vec3 ax = rotateVector(s.orientation, {h.x, 0.0f, 0.0f});
        const Vec3 ay = rotateVector(s.orientation, {0.0f, h.y, 0.0f});
        const Vec3 az = rotateVector(s.orientation, {0.0f, 0.0f, h.z});
        ext = {std::abs(ax.x) + std::abs(ay.x) + std::abs(az.x), std::abs(ax.y) + std::abs(ay.y) + std::abs(az.y),
               std::abs(ax.z) + std::abs(ay.z) + std::abs(az.z)};
        lo = center - ext;
        hi = center + ext;
        return;
    }
    }
    lo = s.position - ext;
    hi = s.position + ext;
}

float shapeThickness(const Shape& s) {
    switch (s.type) {
    case ShapeType::Sphere:
    case ShapeType::Capsule: return s.radius;
    case ShapeType::Box: return std::min({s.halfExtents.x, s.halfExtents.y, s.halfExtents.z});
    // Siatka to same powierzchnie (zero grubości) - o gęstości próbek rzutu decyduje drugi, wypukły kształt
    // (próbka co pół jego grubości nie przeskoczy przez płaszczyznę trójkąta).
    case ShapeType::Mesh: return 1e6f;
    case ShapeType::Convex: return s.hull ? s.hull->innerRadius() : 0.1f;
    case ShapeType::Compound: return s.compound ? s.compound->thinnest() : 0.1f;
    }
    return s.radius;
}

namespace {
// Wspólny rzut: overlap(t, manifold) mówi, czy kształt przesunięty o motion * t przenika cel.
// 1. start - już przenika? (startOverlap, fraction 0),
// 2. próbki co minThickness / 2 - pierwsza z przenikaniem,
// 3. bisekcja między ostatnią wolną a pierwszą zajętą próbką (12 kroków = dokładność 1/4096 odcinka).
template <class Overlap>
bool castGeneric(const Vec3& motion, float minThickness, Overlap overlap, bool normalPointsFromA, CastResult& out) {
    Manifold m;
    out = CastResult{};
    auto fill = [&](float t, const Manifold& hit) {
        out.fraction = t;
        // collideShapes: normalna od a (przesuwany) do b; teren: od kształtu w głąb terenu - w obu
        // przypadkach powierzchnia patrzy w przeciwną stronę.
        out.normal = normalPointsFromA ? -hit.normal : hit.normal;
        out.point = hit.count > 0 ? hit.points[0].position : Vec3{};
    };
    if (overlap(0.0f, m)) {
        fill(0.0f, m);
        out.startOverlap = true;
        return true;
    }
    const float len = length(motion);
    if (len < 1e-7f) return false;
    const int samples = std::clamp(static_cast<int>(std::ceil(len / std::max(minThickness * 0.5f, 1e-3f))), 1, 512);
    float prev = 0.0f;
    for (int i = 1; i <= samples; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(samples);
        if (!overlap(t, m)) {
            prev = t;
            continue;
        }
        float lo = prev, hi = t;
        Manifold hitM = m;
        for (int it = 0; it < 12; ++it) {
            const float mid = 0.5f * (lo + hi);
            if (overlap(mid, m)) {
                hi = mid;
                hitM = m;
            } else {
                lo = mid;
            }
        }
        fill(lo, hitM);   // lo - ostatnie położenie bez przenikania (kształt dotyka, ale nie wchodzi)
        return true;
    }
    return false;
}
} // namespace

namespace {
bool gjkCastable(const Shape& s) {
    return s.type == ShapeType::Sphere || s.type == ShapeType::Capsule || s.type == ShapeType::Box || (s.type == ShapeType::Convex && s.hull);
}

// Rzut postępowy ("conservative advancement") dwóch brył wypukłych: GJK daje odległość d między bryłami i
// kierunek n od A do B. A zbliża się do B wzdłuż n z prędkością dot(motion, n), więc przez ułamek drogi
// d / dot(motion, n) na pewno się nie zetkną - przesuwamy A o tyle i powtarzamy. Po kilku krokach odległość
// spada poniżej tolerancji: to miejsce styku (dokładne, bez próbek). dot(motion, n) <= 0 - A się oddala.
bool castConservative(const ConvexCore& a0, const Vec3& motion, const ConvexCore& b, CastResult& out) {
    constexpr float kTolerance = 1e-3f;
    out = CastResult{};
    const float rsum = a0.radius + b.radius;
    ConvexCore a = a0;
    float t = 0.0f;
    for (int iter = 0; iter < 40; ++iter) {
        a.position = a0.position + motion * t;
        const GjkResult g = gjkDistance(a, b);
        if (g.overlap || g.distance < 1e-6f) {
            // Rdzenie się przenikają - możliwe tylko na starcie (dalej zatrzymujemy się przed stykiem).
            out.fraction = t;
            out.startOverlap = t == 0.0f;
            const Vec3 c = b.position - a.position;
            out.normal = lengthSq(c) > 1e-12f ? -normalize(c) : Vec3{0.0f, 1.0f, 0.0f};
            out.point = a.position;
            return true;
        }
        const Vec3 n = (g.pointB - g.pointA) * (1.0f / g.distance);
        const float d = g.distance - rsum;
        if (d < kTolerance) {
            // Styk już na starcie, a ruch od przeszkody - nic nie blokuje (np. postać stojąca przy ścianie odchodzi).
            if (t == 0.0f && d >= 0.0f && dot(motion, n) <= 0.0f) return false;
            out.fraction = t;
            out.startOverlap = t == 0.0f && d < 0.0f;
            out.normal = -n;   // powierzchnia B zwrócona do A
            out.point = g.pointB - n * b.radius;
            return true;
        }
        const float closing = dot(motion, n);
        if (closing <= 1e-9f) return false;
        t += (d - kTolerance * 0.5f) / closing;   // zatrzymujemy się tuż przed stykiem
        if (t > 1.0f) return false;
    }
    out.fraction = std::min(t, 1.0f);
    return true;
}

// Lepszy z dwóch wyników: wcześniejszy; przy remisie na starcie - ten, który blokuje ruch.
void keepEarlier(const CastResult& r, const Vec3& motion, bool& any, CastResult& best) {
    const bool better = !any || r.fraction < best.fraction - 1e-6f ||
                        (r.fraction <= best.fraction + 1e-6f && dot(motion, r.normal) < dot(motion, best.normal));
    if (better) best = r;
    any = true;
}
} // namespace

bool castShape(const ShapeInstance& a, const Vec3& motion, const ShapeInstance& b, CastResult& out) {
    // Kształt złożony: każda część osobno, wygrywa najwcześniejszy styk.
    if (a.shape->type == ShapeType::Compound || b.shape->type == ShapeType::Compound) {
        const bool split = a.shape->type == ShapeType::Compound;
        const ShapeInstance& whole = split ? a : b;
        if (!whole.shape->compound) return false;
        bool any = false;
        for (const auto& ch : whole.shape->compound->children()) {
            const ShapeInstance part = childInstance(whole, ch);
            CastResult r;
            if (split ? castShape(part, motion, b, r) : castShape(a, motion, part, r)) keepEarlier(r, motion, any, out);
        }
        return any;
    }
    if (gjkCastable(*a.shape) && gjkCastable(*b.shape)) {
        CoreStore sa, sb;
        return castConservative(makeCore(a, sa), motion, makeCore(b, sb), out);
    }
    if (gjkCastable(*a.shape) && b.shape->type == ShapeType::Mesh && b.shape->mesh) {
        // Siatka: trójkąty z obszaru przemiatanego przez kształt (układ siatki), każdy rzutem postępowym.
        const Quaternion inv = conjugate(b.orientation);
        const ShapeInstance local{a.shape, rotateVector(inv, a.position - b.position), normalize(multiply(inv, a.orientation))};
        const Vec3 m = rotateVector(inv, motion);
        Vec3 lo, hi;
        shapeAabb(local, lo, hi);
        const Vec3 lo2 = Vec3{std::min(lo.x, lo.x + m.x), std::min(lo.y, lo.y + m.y), std::min(lo.z, lo.z + m.z)};
        const Vec3 hi2 = Vec3{std::max(hi.x, hi.x + m.x), std::max(hi.y, hi.y + m.y), std::max(hi.z, hi.z + m.z)};
        CoreStore sa;
        const ConvexCore ca = makeCore(local, sa);
        bool any = false;
        b.shape->mesh->query(lo2, hi2, [&](int t) {
            CoreStore st;
            b.shape->mesh->triangle(t, st.pts[0], st.pts[1], st.pts[2]);
            ConvexCore ct;
            ct.points = st.pts;
            ct.count = 3;
            CastResult r;
            if (castConservative(ca, m, ct, r)) keepEarlier(r, m, any, out);
        });
        if (any) {
            out.normal = rotateVector(b.orientation, out.normal);
            out.point = b.position + rotateVector(b.orientation, out.point);
        }
        return any;
    }
    // Pozostałe (siatka jako kształt przesuwany) - próbki i bisekcja.
    const float thin = std::min(shapeThickness(*a.shape), shapeThickness(*b.shape));
    return castGeneric(motion, thin, [&](float t, Manifold& mf) {
        ShapeInstance moved = a;
        moved.position = a.position + motion * t;
        return collideShapes(moved, b, mf);
    }, true, out);
}

// Rzut kształtu wzdłuż `motion` na teren: pierwsza chwila t (0..1), w której zaczyna się styk (castGeneric - wyszukiwanie
// wzdłuż ruchu krokami nie większymi niż grubość kształtu).
bool castShapeTerrain(const ShapeInstance& a, const Vec3& motion, const HeightFunction& height, CastResult& out) {
    if (!height) return false;
    return castGeneric(motion, shapeThickness(*a.shape), [&](float t, Manifold& m) {
        ShapeInstance moved = a;
        moved.position = a.position + motion * t;
        return collideTerrain(moved, height, m);
    }, true, out);
}

} // namespace engine3d::physics
