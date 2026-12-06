#pragma once
/**
 * planet_terrain.h - kształt powierzchni planet: wysokość i kolor w dowolnym kierunku oraz kafle siatki.
 *
 * Planeta to "sześcian nadmuchany do kuli": 6 ścian, każda dzielona czwórkowo (quadtree) na coraz mniejsze kafle.
 * Kafel (ściana, poziom, x, y) ma zawsze kQuads x kQuads kwadratów - poziom 0 to cała ściana, poziom 12 ok. 75 m.
 *
 * Ten sam kafel buduje grafika (planet_renderer) i FIZYKA (siatka trójkątów pod statkiem) - z tych samych wierzchołków,
 * więc nogi lądownika stoją dokładnie na tym, co widać.
 */
#include <cstdint>
#include <vector>

#include "sim/bodies.h"

namespace space {

struct TileKey {
    int8_t face = 0;
    int8_t level = 0;
    int32_t x = 0, y = 0;
    bool operator==(const TileKey& o) const { return face == o.face && level == o.level && x == o.x && y == o.y; }
    // Klucz kafla jako jedna liczba 64-bitowa (do mapy kafli): ściana w bitach 58+, poziom w 52-57, x i y po 26 bitów.
    [[nodiscard]] uint64_t packed() const {
        return (static_cast<uint64_t>(face) << 58) | (static_cast<uint64_t>(level) << 52) |
               (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 26) | static_cast<uint64_t>(static_cast<uint32_t>(y));
    }
};

// Geometria kafla względem jego środka (float wystarcza, bo kafel jest mały).
struct TileGeometry {
    DVec3 center{};                              // środek kafla względem środka planety
    std::vector<engine3d::Vec3> positions;       // (kQuads + 1)^2, wierszami
    std::vector<engine3d::Vec3> normals;
    std::vector<engine3d::Vec3> colors;
    std::vector<float> heights;                  // wysokość nad poziomem 0 (woda: dno jest poniżej 0)
    double minHeight = 0.0, maxHeight = 0.0;
};

class PlanetTerrain {
public:
    static constexpr int kQuads = 32;

    // body - dane ciała (promień, rodzaj terenu). Kopia danych - obiekt jest zwykłą wartością.
    explicit PlanetTerrain(const CelestialBody& body);

    // Wysokość gruntu nad poziomem 0 w kierunku dir (jednostkowy). Z wodą: powierzchnia morza = 0.
    [[nodiscard]] double height(const DVec3& dir) const;
    [[nodiscard]] double solidHeight(const DVec3& dir) const;   // dno morza zamiast powierzchni
    [[nodiscard]] bool hasWater() const { return kind_ == TerrainKind::Home; }
    [[nodiscard]] double radius() const { return radius_; }
    [[nodiscard]] int maxLevel() const { return maxLevel_; }
    // Normalna powierzchni (różnice wysokości w odległości step metrów).
    [[nodiscard]] DVec3 normal(const DVec3& dir, double step) const;

    // Miejsce startu na planecie domowej: kierunek, wysokość wyrównanego placu.
    [[nodiscard]] const DVec3& launchDir() const { return launchDir_; }
    [[nodiscard]] double launchHeight() const { return launchHeight_; }
    // Baza (lądowisko do lądowania na celność): na Modrej to wyrzutnia, gdzie indziej wyrównany plac na równiku.
    [[nodiscard]] bool hasBase() const { return hasLaunchSite_; }
    [[nodiscard]] const DVec3& baseDir() const { return launchDir_; }
    static constexpr double kBasePadRadius = 30.0;   // jasny plac lądowiska [m]

    [[nodiscard]] DVec3 tileDir(const TileKey& key, double u, double v) const;   // u, v w [0, 1] na kaflu
    [[nodiscard]] double tileSize(int level) const;                              // długość boku kafla [m]
    [[nodiscard]] TileKey tileAt(const DVec3& dir, int level) const;
    // withColors = false - sama geometria (kolizja).
    [[nodiscard]] TileGeometry buildTile(const TileKey& key, bool withColors = true) const;

private:
    [[nodiscard]] double lavaCrack(const DVec3& dir) const;   // 0 na środku szczeliny z lawą, rośnie w bok
    [[nodiscard]] double rawHeight(const DVec3& dir) const;
    [[nodiscard]] double craters(const DVec3& dir, double cellSize, double depth, int seed) const;
    [[nodiscard]] engine3d::Vec3 colorAt(const DVec3& dir, double h, double slope) const;
    void chooseLaunchSite();
    void chooseBaseSite();

    TerrainKind kind_;
    double radius_;
    int maxLevel_ = 0;
    DVec3 launchDir_{1.0, 0.0, 0.0};
    double launchHeight_ = 0.0;
    bool hasLaunchSite_ = false;     // wyrzutnia albo baza: wyrównany plac w launchDir_
    double flatInner_ = 350.0, flatOuter_ = 1400.0;   // płasko do flatInner_, przejście w teren do flatOuter_ [m]
};

} // namespace space
