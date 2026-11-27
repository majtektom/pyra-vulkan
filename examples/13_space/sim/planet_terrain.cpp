// Wysokość i kolor powierzchni planet (szum 3D na kuli), kafle sześcianu nadmuchanego do kuli.
#include "sim/planet_terrain.h"

#include <algorithm>
#include <cmath>

namespace space {

using engine3d::Vec3;

namespace {
// --- Szum gradientowy 3D (Perlin) ---
// Na kuli nie ma szwów, gdy szum jest trójwymiarowy: próbkujemy go w punkcie kierunku razy częstotliwość.
inline uint32_t hash3(int x, int y, int z, int seed) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
                 static_cast<uint32_t>(z) * 2147483647u + static_cast<uint32_t>(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h = (h ^ (h >> 15)) * 2246822519u;
    return h ^ (h >> 16);
}
inline double gradDot(uint32_t h, double x, double y, double z) {
    switch (h % 12u) {   // 12 kierunków do środków krawędzi sześcianu
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    default: return -y - z;
    }
}
double noise3(const DVec3& p, int seed) {
    const double fx = std::floor(p.x), fy = std::floor(p.y), fz = std::floor(p.z);
    const int ix = static_cast<int>(fx), iy = static_cast<int>(fy), iz = static_cast<int>(fz);
    const double x = p.x - fx, y = p.y - fy, z = p.z - fz;
    auto fade = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
    const double u = fade(x), v = fade(y), w = fade(z);
    auto g = [&](int dx, int dy, int dz) { return gradDot(hash3(ix + dx, iy + dy, iz + dz, seed), x - dx, y - dy, z - dz); };
    auto mix = [](double a, double b, double t) { return a + (b - a) * t; };
    return mix(mix(mix(g(0, 0, 0), g(1, 0, 0), u), mix(g(0, 1, 0), g(1, 1, 0), u), v),
               mix(mix(g(0, 0, 1), g(1, 0, 1), u), mix(g(0, 1, 1), g(1, 1, 1), u), v), w);
}
double fbm(const DVec3& dir, double freq, int octaves, int seed, double gain = 0.5) {
    double sum = 0.0, amp = 1.0, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += noise3(dir * freq, seed + i * 17) * amp;
        norm += amp;
        amp *= gain;
        freq *= 2.03;
    }
    return sum / norm;
}
// Szum grzbietowy: 1 - |szum| daje ostre granie (pasma górskie).
double ridged(const DVec3& dir, double freq, int octaves, int seed) {
    double sum = 0.0, amp = 1.0, norm = 0.0, prev = 1.0;
    for (int i = 0; i < octaves; ++i) {
        double n = 1.0 - std::abs(noise3(dir * freq, seed + i * 31)) * 1.6;
        n = std::max(0.0, n);
        n *= n;
        sum += n * amp * prev;
        norm += amp;
        prev = std::min(1.0, n * 1.4);
        amp *= 0.5;
        freq *= 2.1;
    }
    return sum / norm;
}
double smooth(double e0, double e1, double x) {
    const double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}
Vec3 mixColor(const Vec3& a, const Vec3& b, double t) { return engine3d::lerp(a, b, static_cast<float>(std::clamp(t, 0.0, 1.0))); }
} // namespace

PlanetTerrain::PlanetTerrain(const CelestialBody& body) : kind_(body.terrain), radius_(body.radius) {
    // Najdrobniejszy poziom: kwadrat kafla ok. 2,5 m.
    while (maxLevel_ < 16 && tileSize(maxLevel_) / kQuads > 3.2) ++maxLevel_;
    if (kind_ == TerrainKind::Home) chooseLaunchSite();
    else if (kind_ != TerrainKind::None) chooseBaseSite();
}

// Plac startowy: pierwsze miejsce na równiku na płaskim lądzie tuż przy morzu na wschodzie (rakieta po starcie leci
// nad wodą). Szukamy co pół stopnia - wynik zawsze ten sam.
void PlanetTerrain::chooseLaunchSite() {
    double bestScore = -1e9;
    for (int i = 0; i < 720; ++i) {
        const double a = i * kPi / 360.0;
        const DVec3 d{std::cos(a), 0.0, -std::sin(a)};
        const double h = rawHeight(d);
        if (h < 25.0 || h > 260.0) continue;
        const DVec3 east = cross(DVec3{0.0, 1.0, 0.0}, d);
        double water = 0.0, rough = 0.0;
        for (int k = 1; k <= 8; ++k) {
            if (rawHeight(normalize(d + east * (k * 4000.0 / radius_))) < 0.0) water += 1.0;
            const DVec3 dd = normalize(d + rotateAround(east, d, k * 0.785) * (1200.0 / radius_));
            rough += std::abs(rawHeight(dd) - h);
        }
        const double score = water * 40.0 - rough;
        if (score > bestScore) {
            bestScore = score;
            launchDir_ = d;
            launchHeight_ = h;
        }
    }
    hasLaunchSite_ = true;
}

// Baza na innym ciele: najrówniejsze miejsce na równiku (orbity krążą w jego płaszczyźnie, więc każda przelatuje nad bazą).
// Plac wyrównujemy jak wyrzutnię, tylko mniejszy.
void PlanetTerrain::chooseBaseSite() {
    double best = 1e30;
    for (int i = 0; i < 720; ++i) {
        const double a = i * kPi / 360.0;
        const DVec3 d{std::cos(a), 0.0, -std::sin(a)};
        const double h = rawHeight(d);
        double rough = 0.0;
        for (const double dist : {60.0, 250.0, 700.0}) {
            for (int k = 0; k < 8; ++k) {
                const DVec3 side = rotateAround(DVec3{0.0, 1.0, 0.0}, d, k * kPi / 4.0);
                rough += std::abs(rawHeight(normalize(d + side * (dist / radius_))) - h) / dist;
            }
        }
        if (rough < best) {
            best = rough;
            launchDir_ = d;
            launchHeight_ = h;
        }
    }
    flatInner_ = 60.0;
    flatOuter_ = 260.0;
    hasLaunchSite_ = true;
}

// Kratery: przestrzeń dzielimy na sześcienne komórki, w części komórek siedzi krater o losowym środku i wielkości.
// Profil: misa z wałem na brzegu. Bierzemy komórki sąsiednie, żeby krater nie był ucięty na granicy.
double PlanetTerrain::craters(const DVec3& dir, double cellSize, double depth, int seed) const {
    const DVec3 p = dir * (radius_ / cellSize);
    const int cx = static_cast<int>(std::floor(p.x)), cy = static_cast<int>(std::floor(p.y)), cz = static_cast<int>(std::floor(p.z));
    double h = 0.0;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dz = -1; dz <= 1; ++dz) {
                const uint32_t r = hash3(cx + dx, cy + dy, cz + dz, seed);
                if ((r & 3u) != 0u) continue;
                auto frac = [&](int shift) { return static_cast<double>((r >> shift) & 0xFFu) / 255.0; };
                const DVec3 c{cx + dx + 0.2 + 0.6 * frac(8), cy + dy + 0.2 + 0.6 * frac(16), cz + dz + 0.2 + 0.6 * frac(24)};
                const double size = 0.25 + 0.4 * frac(2);
                const double d = length(p - c) / size;
                if (d > 1.6) continue;
                const double bowl = d < 1.0 ? (d * d - 1.0) : 0.0;                      // misa
                const double rim = std::exp(-(d - 1.0) * (d - 1.0) * 18.0) * 0.32;       // wał
                h += (bowl * 0.9 + rim) * depth * size;
            }
        }
    }
    return h;
}

// Szczeliny lawy: zerowa linia szumu tworzy sieć krętych linii. Wysokość i kolor biorą tę samą funkcję.
double PlanetTerrain::lavaCrack(const DVec3& d) const {
    const DVec3 warp{fbm(d, 4.0, 3, 700), fbm(d, 4.0, 3, 711), fbm(d, 4.0, 3, 723)};
    return std::abs(fbm(d + warp * 0.10, 6.0, 4, 1300));
}

double PlanetTerrain::rawHeight(const DVec3& d) const {
    switch (kind_) {
    case TerrainKind::Home: {
        // Kontynenty (duże plamy), góry tylko w głębi lądu, na wszystkim drobne nierówności.
        const DVec3 warp{fbm(d, 3.0, 3, 900), fbm(d, 3.0, 3, 911), fbm(d, 3.0, 3, 923)};
        const double cont = fbm(d + warp * 0.18, 1.7, 6, 11) + 0.03;
        double h = cont > 0.0 ? cont * 1900.0 : cont * 5200.0;
        const double inland = smooth(0.05, 0.22, cont);
        const double belt = smooth(-0.05, 0.25, fbm(d, 4.0, 3, 77));
        h += ridged(d + warp * 0.05, 14.0, 6, 300) * 4200.0 * inland * belt;
        h += fbm(d, 60.0, 5, 500) * 260.0 * smooth(-0.02, 0.08, cont);
        h += fbm(d, 1800.0, 4, 700) * (6.0 + 26.0 * inland);
        return h;
    }
    case TerrainKind::Moon: {
        double h = fbm(d, 2.2, 5, 21) * 1700.0 + fbm(d, 25.0, 5, 33) * 320.0;
        h += craters(d, 26000.0, 2600.0, 5) + craters(d, 9000.0, 900.0, 6) + craters(d, 2600.0, 280.0, 7);
        h += craters(d, 700.0, 80.0, 8) + craters(d, 160.0, 18.0, 9);
        h += fbm(d, 1500.0, 4, 44) * 12.0;
        return h;
    }
    case TerrainKind::Rust: {
        const DVec3 warp{fbm(d, 2.5, 3, 800), fbm(d, 2.5, 3, 811), fbm(d, 2.5, 3, 823)};
        double h = fbm(d + warp * 0.2, 2.0, 6, 51) * 2600.0;
        h += ridged(d + warp * 0.1, 9.0, 5, 410) * 2600.0 * smooth(0.02, 0.3, fbm(d, 3.0, 3, 66));
        // Kaniony: wąskie doliny wzdłuż zerowej linii szumu.
        const double canyon = std::abs(fbm(d + warp * 0.12, 5.0, 4, 130));
        h -= (1.0 - smooth(0.0, 0.035, canyon)) * 1300.0;
        h += craters(d, 22000.0, 1500.0, 15) + craters(d, 3000.0, 260.0, 16) + craters(d, 500.0, 45.0, 17);
        h += fbm(d, 130.0, 5, 530) * 150.0;
        h += fbm(d, 2500.0, 4, 560) * 9.0;
        return h;
    }
    case TerrainKind::Lava: {
        // Równiny zastygłej lawy, wulkaniczne masywy, szczeliny i trochę kraterów.
        double h = fbm(d, 2.0, 5, 61) * 1500.0;
        h += ridged(d, 7.0, 5, 620) * 2600.0 * smooth(0.04, 0.28, fbm(d, 2.6, 3, 640));
        h -= (1.0 - smooth(0.0, 0.030, lavaCrack(d))) * 320.0;
        h += craters(d, 24000.0, 1200.0, 25) + craters(d, 4000.0, 260.0, 26) + craters(d, 600.0, 40.0, 27);
        h += fbm(d, 110.0, 5, 660) * 110.0 + fbm(d, 2600.0, 4, 680) * 7.0;
        return h;
    }
    case TerrainKind::Ash: {
        double h = fbm(d, 1.8, 5, 71) * 1300.0 + fbm(d, 14.0, 5, 73) * 220.0;
        h += craters(d, 14000.0, 1300.0, 35) + craters(d, 4200.0, 420.0, 36) + craters(d, 1100.0, 110.0, 37) + craters(d, 250.0, 24.0, 38);
        h += fbm(d, 800.0, 4, 77) * 9.0;
        return h;
    }
    case TerrainKind::Cinder: {
        // Spieczona skorupa: niskie wzgórza, mnóstwo kraterów (blisko gwiazdy dużo okruchów), płytkie spękania.
        double h = fbm(d, 2.4, 5, 81) * 1200.0 + fbm(d, 20.0, 5, 83) * 260.0;
        h += craters(d, 18000.0, 1600.0, 45) + craters(d, 5000.0, 520.0, 46) + craters(d, 1300.0, 130.0, 47) + craters(d, 300.0, 30.0, 48);
        h -= (1.0 - smooth(0.0, 0.02, lavaCrack(d * 1.7))) * 120.0;
        h += fbm(d, 1200.0, 4, 87) * 10.0;
        return h;
    }
    case TerrainKind::Storm: {
        // Pod chmurami olbrzyma: łagodne, rozległe wyżyny - i tak nikt tu nie ląduje.
        const DVec3 warp{fbm(d, 2.0, 3, 900), fbm(d, 2.0, 3, 911), fbm(d, 2.0, 3, 923)};
        return fbm(d + warp * 0.2, 1.6, 6, 91) * 2600.0 + fbm(d, 30.0, 4, 93) * 300.0;
    }
    case TerrainKind::Ice: {
        // Lodowe równiny pocięte grzbietami (pęknięcia skorupy zamarzniętego oceanu) i nieliczne kratery.
        double h = fbm(d, 1.8, 5, 101) * 1100.0;
        h += ridged(d, 6.0, 5, 1010) * 1500.0 * smooth(0.0, 0.25, fbm(d, 2.2, 3, 1020));
        h += (1.0 - smooth(0.0, 0.025, lavaCrack(d * 1.3))) * 260.0;   // grzbiety wzdłuż pęknięć
        h += craters(d, 16000.0, 900.0, 55) + craters(d, 2500.0, 200.0, 56);
        h += fbm(d, 900.0, 4, 107) * 8.0;
        return h;
    }
    case TerrainKind::None: return 0.0;
    }
    return 0.0;
}

double PlanetTerrain::solidHeight(const DVec3& dir) const {
    const double h = rawHeight(dir);
    if (!hasLaunchSite_) return h;
    // Wyrównany plac (wyrzutnia albo baza): w promieniu flatInner_ płasko, do flatOuter_ płynne przejście w teren.
    const double dist = length(dir - launchDir_) * radius_;
    if (dist > flatOuter_) return h;
    return launchHeight_ + (h - launchHeight_) * smooth(flatInner_, flatOuter_, dist);
}

double PlanetTerrain::height(const DVec3& dir) const {
    const double h = solidHeight(dir);
    return hasWater() ? std::max(0.0, h) : h;
}

DVec3 PlanetTerrain::normal(const DVec3& dir, double step) const {
    const DVec3 side = std::abs(dir.y) < 0.9 ? DVec3{0.0, 1.0, 0.0} : DVec3{1.0, 0.0, 0.0};
    const DVec3 t1 = normalize(cross(side, dir)), t2 = cross(dir, t1);
    auto at = [&](const DVec3& t) {
        const DVec3 d = normalize(dir + t * (step / radius_));
        return d * (radius_ + height(d));
    };
    const DVec3 n = normalize(cross(at(t1) - at(-t1), at(t2) - at(-t2)));
    return dot(n, dir) < 0.0 ? -n : n;
}

Vec3 PlanetTerrain::colorAt(const DVec3& d, double h, double slope) const {
    const double n1 = fbm(d, 9.0, 6, 1001, 0.55), n2 = fbm(d, 900.0, 3, 1101);
    const double var = 1.0 + n2 * 0.16;
    Vec3 c;
    switch (kind_) {
    case TerrainKind::Home: {
        if (h <= 0.0) {   // woda: im głębiej, tym ciemniej
            c = mixColor({0.02f, 0.14f, 0.19f}, {0.004f, 0.03f, 0.10f}, std::min(1.0, -h / 900.0));
            return c;
        }
        const double lat = std::abs(d.y);
        const double dry = smooth(0.06, 0.26, n1 + 0.10 * (0.4 - std::abs(lat - 0.35)));
        const Vec3 grass = mixColor({0.035f, 0.095f, 0.018f}, {0.11f, 0.17f, 0.035f}, 0.5 + n1);
        const Vec3 desert{0.36f, 0.25f, 0.11f}, rock{0.17f, 0.15f, 0.13f}, sand{0.42f, 0.35f, 0.21f}, snow{0.86f, 0.89f, 0.93f};
        c = mixColor(grass, desert, dry);
        c = mixColor(sand, c, smooth(4.0, 26.0, h + n2 * 8.0));
        c = mixColor(c, rock, smooth(0.06, 0.2, slope));
        c = mixColor(c, rock, smooth(1500.0, 2600.0, h + n1 * 700.0));
        c = mixColor(c, snow, smooth(2300.0, 2900.0, h + n1 * 600.0 + lat * lat * 3800.0 - 400.0) * (1.0 - smooth(0.18, 0.35, slope)));
        break;
    }
    case TerrainKind::Moon:
        c = mixColor({0.10f, 0.10f, 0.105f}, {0.30f, 0.295f, 0.28f}, 0.5 + n1 * 0.9 + h / 5000.0);
        break;
    case TerrainKind::Rust: {
        c = mixColor({0.21f, 0.07f, 0.025f}, {0.46f, 0.20f, 0.085f}, 0.5 + n1 + h / 6000.0);
        c = mixColor(c, {0.12f, 0.045f, 0.025f}, smooth(0.07, 0.25, slope));
        c = mixColor(c, {0.88f, 0.85f, 0.82f}, smooth(0.90, 0.95, std::abs(d.y) + n1 * 0.05));   // czapy lodowe
        break;
    }
    case TerrainKind::Lava: {
        c = mixColor({0.035f, 0.030f, 0.030f}, {0.17f, 0.125f, 0.10f}, 0.5 + n1 * 1.1 + h / 7000.0);
        c = mixColor(c, {0.30f, 0.20f, 0.07f}, smooth(0.16, 0.34, n1) * 0.7);   // siarkowe naloty
        const double crack = lavaCrack(d);
        c = mixColor({0.95f, 0.22f, 0.02f}, c, smooth(0.004, 0.016, crack + n2 * 0.003));   // lawa na dnie szczelin
        break;
    }
    case TerrainKind::Ash:
        c = mixColor({0.055f, 0.050f, 0.048f}, {0.20f, 0.175f, 0.155f}, 0.5 + n1 * 0.9 + h / 4000.0);
        break;
    case TerrainKind::Cinder:
        c = mixColor({0.16f, 0.12f, 0.09f}, {0.48f, 0.40f, 0.30f}, 0.5 + n1 * 0.9 + h / 5000.0);
        c = mixColor(c, {0.10f, 0.07f, 0.05f}, smooth(0.08, 0.25, slope));
        break;
    case TerrainKind::Storm: {
        // Pasy jak chmury olbrzyma, ale na ziemi: szerokość geograficzna + zawirowania.
        const double band = std::sin((d.y + n1 * 0.12) * 18.0);
        c = mixColor({0.10f, 0.22f, 0.27f}, {0.35f, 0.52f, 0.55f}, 0.5 + 0.5 * band);
        break;
    }
    case TerrainKind::Ice: {
        c = mixColor({0.42f, 0.50f, 0.60f}, {0.80f, 0.86f, 0.92f}, 0.5 + n1 * 0.8 + h / 4000.0);
        c = mixColor({0.30f, 0.20f, 0.16f}, c, smooth(0.004, 0.02, lavaCrack(d * 1.3) + n2 * 0.003) * 0.6 + 0.4);   // rdzawe pęknięcia
        c = mixColor(c, {0.25f, 0.30f, 0.38f}, smooth(0.08, 0.25, slope));
        break;
    }
    case TerrainKind::None: return {1.0f, 1.0f, 1.0f};
    }
    if (hasLaunchSite_ && kind_ != TerrainKind::Home) {   // baza: jasny krąg z ciemnym obrzeżem - widać go z wysoka
        const double dist = length(d - launchDir_) * radius_;
        c = mixColor(c, {0.08f, 0.08f, 0.09f}, 1.0 - smooth(kBasePadRadius + 2.0, kBasePadRadius + 6.0, dist));
        c = mixColor({0.55f, 0.55f, 0.52f}, c, smooth(kBasePadRadius - 2.0, kBasePadRadius, dist));
    } else if (hasLaunchSite_) {   // jaśniejszy, utwardzony plac wokół wyrzutni
        const double dist = length(d - launchDir_) * radius_;
        c = mixColor({0.16f, 0.16f, 0.155f}, c, smooth(110.0, 150.0, dist));
    }
    const float v = static_cast<float>(var);
    return {std::clamp(c.x * v, 0.0f, 1.0f), std::clamp(c.y * v, 0.0f, 1.0f), std::clamp(c.z * v, 0.0f, 1.0f)};
}

double PlanetTerrain::tileSize(int level) const { return radius_ * kPi * 0.5 / static_cast<double>(1 << level); }

// Ściana sześcianu -> kierunek. tan() wyrównuje wielkość kafli (bez niego przy narożnikach są 2x mniejsze).
DVec3 PlanetTerrain::tileDir(const TileKey& k, double u, double v) const {
    const double scale = 1.0 / static_cast<double>(1 << k.level);
    const double a = std::tan(((k.x + u) * scale * 2.0 - 1.0) * kPi * 0.25);
    const double b = std::tan(((k.y + v) * scale * 2.0 - 1.0) * kPi * 0.25);
    switch (k.face) {
    case 0: return normalize(DVec3{1.0, b, -a});
    case 1: return normalize(DVec3{-1.0, b, a});
    case 2: return normalize(DVec3{a, 1.0, -b});
    case 3: return normalize(DVec3{a, -1.0, b});
    case 4: return normalize(DVec3{a, b, 1.0});
    default: return normalize(DVec3{-a, b, -1.0});
    }
}

TileKey PlanetTerrain::tileAt(const DVec3& d, int level) const {
    const double ax = std::abs(d.x), ay = std::abs(d.y), az = std::abs(d.z);
    TileKey k;
    double a, b;
    if (ax >= ay && ax >= az) {
        k.face = d.x > 0.0 ? 0 : 1;
        a = (d.x > 0.0 ? -d.z : d.z) / ax;
        b = d.y / ax;
    } else if (ay >= az) {
        k.face = d.y > 0.0 ? 2 : 3;
        a = d.x / ay;
        b = (d.y > 0.0 ? -d.z : d.z) / ay;
    } else {
        k.face = d.z > 0.0 ? 4 : 5;
        a = (d.z > 0.0 ? d.x : -d.x) / az;
        b = d.y / az;
    }
    k.level = static_cast<int8_t>(level);
    const int n = 1 << level;
    auto index = [&](double t) { return std::clamp(static_cast<int>((std::atan(t) / (kPi * 0.25) + 1.0) * 0.5 * n), 0, n - 1); };
    k.x = index(a);
    k.y = index(b);
    return k;
}

TileGeometry PlanetTerrain::buildTile(const TileKey& key, bool withColors) const {
    constexpr int n = kQuads + 1;
    constexpr int m = n + 2;   // z ramką 1 wierzchołka - do normalnych na brzegu
    TileGeometry g;
    const DVec3 cd = tileDir(key, 0.5, 0.5);
    g.center = cd * (radius_ + height(cd));
    std::vector<DVec3> grid(static_cast<size_t>(m) * m);
    std::vector<DVec3> dirs(withColors ? grid.size() : 0);
    std::vector<double> solid(grid.size());
    for (int j = 0; j < m; ++j) {
        for (int i = 0; i < m; ++i) {
            const DVec3 d = tileDir(key, static_cast<double>(i - 1) / kQuads, static_cast<double>(j - 1) / kQuads);
            const double s = solidHeight(d);
            const double h = hasWater() ? std::max(0.0, s) : s;
            const size_t k = static_cast<size_t>(j) * m + i;
            solid[k] = s;
            grid[k] = d * (radius_ + h) - g.center;
            if (withColors) dirs[k] = d;
        }
    }
    g.positions.reserve(n * n);
    g.minHeight = 1e9;
    g.maxHeight = -1e9;
    for (int j = 1; j <= n; ++j) {
        for (int i = 1; i <= n; ++i) {
            const size_t k = static_cast<size_t>(j) * m + i;
            g.positions.push_back(toFloat(grid[k]));
            const double h = hasWater() ? std::max(0.0, solid[k]) : solid[k];
            g.minHeight = std::min(g.minHeight, h);
            g.maxHeight = std::max(g.maxHeight, h);
            if (!withColors) continue;
            g.heights.push_back(static_cast<float>(solid[k]));
            const DVec3 nrm = normalize(cross(grid[k + 1] - grid[k - 1], grid[k + m] - grid[k - m]));
            g.normals.push_back(toFloat(nrm));
            g.colors.push_back(colorAt(dirs[k], solid[k], 1.0 - dot(nrm, dirs[k])));
        }
    }
    return g;
}

} // namespace space
