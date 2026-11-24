#pragma once
/**
 * convex_hull.h - otoczka wypukła jako kształt ciała (ShapeType::Convex).
 *
 * Z chmury punktów (np. wierzchołki modelu kamienia, kryształu, klina) budujemy najmniejszy wielościan
 * wypukły, który je obejmuje ("gumka naciągnięta na punkty"). Ciało z otoczką może być dynamiczne -
 * toczy się, przewraca i leży na ścianach jak prawdziwa bryła.
 *
 * Budowa przyrostowa: zaczynamy od czworościanu z 4 skrajnych punktów, potem dokładamy kolejne punkty
 * leżące na zewnątrz - ściany "widoczne" z punktu znikają, a krawędzie na granicy widocznych (horyzont)
 * łączymy z nowym punktem. Na końcu trójkąty leżące w jednej płaszczyźnie łączymy w wielokąty (ściana
 * sześcianu to kwadrat, a nie 2 trójkąty) - kontakty "ściana na ścianie" potrzebują całej ściany.
 *
 * Masa: wielościan dzielimy na czworościany (środek - trójkąt ściany); każdy wnosi objętość, środek masy
 * i tensor bezwładności (wzór na kowariancję czworościanu). Wierzchołki przesuwamy tak, żeby środek masy
 * był w (0, 0, 0) - ciało obraca się wokół środka masy. Bezwładność bierzemy z przekątnej tensora
 * (przybliżenie - dokładnie trzeba by obrócić bryłę do osi głównych).
 *
 * Kolizje: GJK (gjk.h - odległość, gdy bryły są rozdzielone) i SAT (osie: normalne ścian i iloczyny
 * kierunków krawędzi - głębokość przenikania); punkty kontaktu z obcięcia ścian jak w pudło-pudło.
 * Koszt SAT rośnie z iloczynem liczby krawędzi dwóch brył - otoczki do kilkudziesięciu wierzchołków.
 */
#include <array>
#include <memory>
#include <vector>

#include "physics/physics_types.h"

namespace engine3d::physics {

class ConvexHull {
public:
    struct Face {
        Vec3 normal{};             // na zewnątrz
        float offset = 0.0f;       // płaszczyzna: dot(normal, x) = offset
        std::vector<int> loop;     // wierzchołki ściany w kolejności przeciwnej do wskazówek zegara (patrząc z zewnątrz)
    };

    // nullptr, gdy punkty nie tworzą bryły (mniej niż 4, wszystkie w jednej płaszczyźnie albo na prostej).
    // Wierzchołki otoczki są przesunięte o -centerOffset() (środek masy w zerze): punkt wejściowy p leży w
    // otoczce w miejscu p - centerOffset(). Ciało stawiamy więc w pozycji "środek modelu + centerOffset()".
    static std::shared_ptr<const ConvexHull> create(const std::vector<Vec3>& points);

    [[nodiscard]] const std::vector<Vec3>& vertices() const { return vertices_; }
    [[nodiscard]] const std::vector<Face>& faces() const { return faces_; }
    // Krawędzie (pary wierzchołków) i ich różne kierunki - osie SAT "krawędź x krawędź" (sześcian ma 12
    // krawędzi, ale tylko 3 kierunki). edgeDirectionOf()[i] - numer kierunku krawędzi i.
    [[nodiscard]] const std::vector<std::array<int, 2>>& edges() const { return edges_; }
    [[nodiscard]] const std::vector<Vec3>& edgeDirections() const { return edgeDirs_; }
    [[nodiscard]] const std::vector<int>& edgeDirectionOf() const { return edgeDirOf_; }
    [[nodiscard]] const Vec3& centerOffset() const { return centerOffset_; }
    [[nodiscard]] float volume() const { return volume_; }
    // Bezwładność dla masy 1 (w osiach otoczki) - ciało o masie m ma m * inertiaPerMass().
    [[nodiscard]] const Vec3& inertiaPerMass() const { return inertiaPerMass_; }
    [[nodiscard]] const Vec3& boundsLo() const { return lo_; }
    [[nodiscard]] const Vec3& boundsHi() const { return hi_; }
    // Najkrótsza odległość od środka masy do ściany (grubość do CCD i rzutów kształtu).
    [[nodiscard]] float innerRadius() const { return innerRadius_; }

    // Wierzchołek najdalej w kierunku dir (układ otoczki).
    [[nodiscard]] int supportVertex(const Vec3& dir) const;
    // Ściana o normalnej najbardziej zgodnej z dir.
    [[nodiscard]] int bestFace(const Vec3& dir) const;
    // Punkt wewnątrz otoczki (wszystkie płaszczyzny ścian).
    [[nodiscard]] bool contains(const Vec3& p) const;

private:
    std::vector<Vec3> vertices_;
    std::vector<Face> faces_;
    std::vector<std::array<int, 2>> edges_;
    std::vector<Vec3> edgeDirs_;
    std::vector<int> edgeDirOf_;
    Vec3 centerOffset_{};
    float volume_ = 0.0f;
    Vec3 inertiaPerMass_{};
    Vec3 lo_{}, hi_{};
    float innerRadius_ = 0.0f;
};

} // namespace engine3d::physics
