#pragma once

#include <array>
#include <initializer_list>
#include <vector>

#include "core/math.h"
#include "core/types.h"

namespace engine3d {

/**
 * @brief Budowniczy proceduralnych siatek złożonych z prostych brył (low-poly).
 *
 * Pozwala szybko składać modele (budynki, postacie, drzewa, pociski) z prymitywów:
 * prostopadłościanów, walców, stożków, sfer, dachów dwuspadowych, pierścieni.
 * Każda bryła ma własny kolor zapisany w kolorze wierzchołka (shader mnoży go przez
 * kolor materiału i teksturę), dzięki czemu cały model może używać jednego materiału.
 *
 * Ściany są cieniowane płasko (flat shading): każdy trójkąt ma własne wierzchołki
 * i normalną ściany. Orientacja trójkątów jest automatycznie ustawiana na zewnątrz
 * bryły (względem jej środka), co pasuje do back-face cullingu.
 *
 * Przykład:
 * @code
 *   MeshBuilder b;
 *   b.box({0, 1, 0}, {2, 2, 2}, {0.8f, 0.7f, 0.5f});
 *   b.gableRoof({0, 2, 0}, 2.4f, 2.4f, 1.2f, {0.7f, 0.2f, 0.1f});
 *   meshManager->loadMesh("house", b.build());
 * @endcode
 */
class MeshBuilder {
public:

    // Prostopadłościan o środku center i wymiarach size.
    MeshBuilder& box(const Vec3& center, const Vec3& size, const Vec3& color);

    // Walec / ścięty stożek z podstawą w baseCenter (oś Y). topRadius < 0 => walec.
    MeshBuilder& cylinder(const Vec3& baseCenter, float radius, float height, int segments,
                          const Vec3& color, float topRadius = -1.0f);

    // Stożek (szczyt na górze).
    MeshBuilder& cone(const Vec3& baseCenter, float radius, float height, int segments, const Vec3& color);

    // Sfera (UV sphere).
    MeshBuilder& sphere(const Vec3& center, float radius, int rings, int segments, const Vec3& color);

    // Gładka kula z UV (u - wokół osi Y, v - od bieguna północnego do południowego) i normalnymi z kierunku od
    // środka - do materiałów z teksturą, mapą normalnych i odbiciami. Wierzchołki są wspólne dla sąsiednich
    // trójkątów (gładkie cieniowanie), a na szwie u = 0 / u = 1 podwojone, żeby tekstura się nie zawijała.
    MeshBuilder& uvSphere(const Vec3& center, float radius, int rings, int segments, const Vec3& color);

    // Dach dwuspadowy: podstawa na wysokości base.y, kalenica wzdłuż osi X.
    MeshBuilder& gableRoof(const Vec3& baseCenter, float width, float depth, float height, const Vec3& color);

    // Ostrosłup o podstawie prostokąta (dach namiotowy, wieża).
    MeshBuilder& pyramid(const Vec3& baseCenter, float width, float depth, float height, const Vec3& color);

    // Płaski pierścień w płaszczyźnie XZ (np. znacznik zaznaczenia), widoczny z góry.
    MeshBuilder& ring(const Vec3& center, float innerRadius, float outerRadius, int segments, const Vec3& color);

    // Płaski dysk w płaszczyźnie XZ, widoczny z góry.
    MeshBuilder& disk(const Vec3& center, float radius, int segments, const Vec3& color);

    // Dowolny wypukły wielokąt (wierzchołki w kolejności obwodu). Normalna skierowana od insidePoint.
    MeshBuilder& polygon(std::initializer_list<Vec3> points, const Vec3& insidePoint, const Vec3& color);

    // Bryła obrotowa wokół osi Y (jak z tokarki): profil = kolejne punkty {promień, y} od dołu do góry. Normalne gładkie
    // w obwodzie; załamania profilu ostrzejsze niż sharpDegrees zostają ostre. UV: x - wokół, y - wzdłuż profilu (0..1).
    MeshBuilder& lathe(const std::vector<std::array<float, 2>>& profile, int segments, const Vec3& color, const Vec3& base = {},
                       float sharpDegrees = 35.0f);

    // Dokleja istniejącą siatkę (normalne są normalizowane).
    MeshBuilder& append(const MeshData& mesh);

    // Współrzędne tekstury z położenia (metry na jedno powtórzenie tekstury; 0 = dawne UV trójkątów).
    // Dla brył teksturowanych (deski, kamień, dachówka): kolejne bryły dostają spójne UV bez szwów.
    MeshBuilder& setUvScale(float metersPerRepeat) {
        uvScale_ = metersPerRepeat;
        return *this;
    }

    [[nodiscard]] MeshData build() const { return mesh_; }
    [[nodiscard]] const MeshData& data() const { return mesh_; }
    void clear() { mesh_ = {}; }

    // Pomocnicze gotowe siatki
    static MeshData makeBox(const Vec3& size, const Vec3& color);
    static MeshData makeRing(float innerRadius, float outerRadius, int segments, const Vec3& color);
    // Kwadrat 1x1 w płaszczyźnie XY (środek w 0,0, normalna +Z). flipV odwraca pion UV
    // (sprite'y i cząsteczki mają różną konwencję początku tekstury).
    static MeshData makeQuad(bool flipV = false);

private:
    // Trójkąt z płaską normalną skierowaną od insidePoint.
    void addTriangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& insidePoint, const Vec3& color);
    // Trójkąt z zadaną normalną (np. dla płaskich elementów widocznych z góry).
    void addTriangleFacing(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& normal, const Vec3& color);

    MeshData mesh_;
    float uvScale_ = 0.0f;
};

} // namespace engine3d
