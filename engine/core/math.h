#pragma once
/**
 * math.h - matematyka silnika: wektor 3D (szablon dla float i double), kwaterniony, macierze 4x4.
 *
 * WEKTOR JAKO SZABLON. `Vec3T<T>` to jeden kod dla dwóch typów liczb:
 *   Vec3  = Vec3T<float>  - grafika, fizyka, gry (karta graficzna liczy we float, 12 bajtów na wektor),
 *   DVec3 = Vec3T<double> - duże odległości (orbity w 13_space: float przy 4e7 m ma krok aż 4 m).
 * Szablon nie kosztuje nic w czasie działania: kompilator tworzy osobny kod dla każdego typu, a krótkie funkcje
 * `inline` wkleja w miejsce wywołania - `a + b * 0.5f` daje ten sam kod maszynowy co ręczne liczenie x, y, z.
 * Tak robi większość bibliotek: GLM (`vec3`/`dvec3`), Unreal (`TVector<T>`), glam w Bevy (`Vec3`/`DVec3`).
 *
 * OPERATORY. Wzory czyta się jak w podręczniku: `p + v * dt` (dawniej `add(p, multiply(v, dt))`).
 *
 * SIMD (jedna instrukcja procesora liczy 4 liczby naraz - SSE na x86-64). Opłaca się tam, gdzie dane naturalnie
 * mają 4 liczby: mnożenie macierzy 4x4 (`multiply(Matrix4, Matrix4)` - ok. 2x szybciej). Pojedynczego Vec3 nie
 * pakujemy w rejestr SSE: ma 3 liczby (czwarta zmarnowana, a wektor musiałby urosnąć do 16 bajtów, co psuje
 * układ wierzchołków dla GPU), a iloczyn skalarny wymaga dodawania "w poprzek" rejestru - zysk bywa ujemny.
 * Duże zyski z SIMD daje przetwarzanie WIELU wektorów naraz (osobne tablice x[], y[], z[]) - to zadanie dla
 * konkretnej pętli, nie dla typu Vec3.
 */

#include <array>
#include <cmath>
#include <type_traits>

#if defined(__SSE__) || defined(_M_X64)
#include <xmmintrin.h>
#define ENGINE3D_MATH_SSE 1
#endif

namespace engine3d {

constexpr float PI	= 3.14159265358979323846264338327950288f;
constexpr float G	= -32.174f;		/// acceleration due to gravity, 

/**
 * Wektor 3D: pozycja, kierunek, prędkość, skala. Agregat (bez konstruktorów), więc działa `Vec3{1, 2, 3}`,
 * `Vec3{}` (zera) i `{.x = 1}`. Operatory są zdefiniowane jako "ukryci przyjaciele" (friend wewnątrz klasy):
 * dla każdego T to zwykłe funkcje, nie szablony, więc `v * 0.5` (double) działa też dla wektora float
 * - kompilator po prostu zamienia liczbę na T, nie musi zgadywać typu.
 */
template <typename T>
struct Vec3T {
    T x = T(0);
    T y = T(0);
    T z = T(0);

    constexpr Vec3T& operator+=(const Vec3T& o) { x += o.x; y += o.y; z += o.z; return *this; }
    constexpr Vec3T& operator-=(const Vec3T& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    constexpr Vec3T& operator*=(T s) { x *= s; y *= s; z *= s; return *this; }
    constexpr Vec3T& operator/=(T s) { x /= s; y /= s; z /= s; return *this; }

    friend constexpr Vec3T operator+(Vec3T a, const Vec3T& b) { return a += b; }
    friend constexpr Vec3T operator-(Vec3T a, const Vec3T& b) { return a -= b; }
    friend constexpr Vec3T operator-(const Vec3T& a) { return {-a.x, -a.y, -a.z}; }
    friend constexpr Vec3T operator*(Vec3T a, T s) { return a *= s; }
    friend constexpr Vec3T operator*(T s, Vec3T a) { return a *= s; }
    friend constexpr Vec3T operator/(Vec3T a, T s) { return a /= s; }
    friend constexpr bool operator==(const Vec3T&, const Vec3T&) = default;
};

using Vec3 = Vec3T<float>;
using DVec3 = Vec3T<double>;
static_assert(sizeof(Vec3) == 12, "Vec3 trafia do wierzchołków i buforów GPU - musi mieć dokładnie 3 floaty");

// Jawna zamiana typu liczb: vec3Cast<float>(dvec) - przy double -> float tracimy precyzję, więc nie dzieje się to samo.
template <typename To, typename From>
[[nodiscard]] constexpr Vec3T<To> vec3Cast(const Vec3T<From>& v) {
    return {static_cast<To>(v.x), static_cast<To>(v.y), static_cast<To>(v.z)};
}

// --- Działania na wektorach: szablony dla każdego T ---
// Skalary (t, kąt) mają typ std::type_identity_t<T>: kompilator bierze T tylko z wektorów, więc lerp(a, b, 0.5)
// z wektorami float nie jest błędem "T to float czy double?".

// Iloczyn skalarny: rzut jednego wektora na drugi, kąt między nimi (a·b = |a||b|cos), długość (v·v = |v|^2).
template <typename T>
[[nodiscard]] constexpr T dot(const Vec3T<T>& a, const Vec3T<T>& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Iloczyn wektorowy: wektor prostopadły do obu (reguła prawej dłoni), długość = pole równoległoboku.
template <typename T>
[[nodiscard]] constexpr Vec3T<T> cross(const Vec3T<T>& a, const Vec3T<T>& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// Kwadrat długości - do porównań odległości wystarczy (bez kosztownego pierwiastka).
template <typename T>
[[nodiscard]] constexpr T lengthSq(const Vec3T<T>& v) { return dot(v, v); }

template <typename T>
[[nodiscard]] T length(const Vec3T<T>& v) { return std::sqrt(dot(v, v)); }

// Normalizacja sprowadza wektor do długości 1, zachowując kierunek (wektor zerowy zostaje zerowy).
template <typename T>
[[nodiscard]] Vec3T<T> normalize(const Vec3T<T>& v) {
    const T l = length(v);
    return l > T(0) ? v / l : Vec3T<T>{};
}

// Liniowe przejście od a (t = 0) do b (t = 1).
template <typename T>
[[nodiscard]] constexpr Vec3T<T> lerp(const Vec3T<T>& a, const Vec3T<T>& b, std::type_identity_t<T> t) {
    return a + (b - a) * t;
}

// Składowe mnożone parami (skala na osiach, odwrotny tensor bezwładności w układzie ciała razy wektor).
template <typename T>
[[nodiscard]] constexpr Vec3T<T> mulPerAxis(const Vec3T<T>& a, const Vec3T<T>& b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }

// Odległość w poziomie (bez wysokości; płaszczyzna XZ = poziom) - zasięgi, szukanie najbliższych obiektów na mapie.
template <typename T>
[[nodiscard]] T distanceXZ(const Vec3T<T>& a, const Vec3T<T>& b) {
    const T dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// Obrót wektora wokół osi Y o kąt a (zgodny z TransformComponent::rotation.y).
template <typename T>
[[nodiscard]] Vec3T<T> rotateY(const Vec3T<T>& v, std::type_identity_t<T> a) {
    const T c = std::cos(a), s = std::sin(a);
    return {c * v.x + s * v.z, v.y, -s * v.x + c * v.z};
}

// Wersje dla Vec3 (float), żeby działało też podanie wektora w klamrach: normalize({0, 1, 0}), distanceXZ({x, 0, z}, p).
// Z szablonem kompilator nie zgadnie T z samych klamer. Funkcja zwykła wygrywa z szablonem, więc nie ma niejednoznaczności.
[[nodiscard]] constexpr float dot(const Vec3& a, const Vec3& b) { return dot<float>(a, b); }
[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) { return cross<float>(a, b); }
[[nodiscard]] constexpr float lengthSq(const Vec3& v) { return lengthSq<float>(v); }
[[nodiscard]] inline float length(const Vec3& v) { return length<float>(v); }
[[nodiscard]] inline Vec3 normalize(const Vec3& v) { return normalize<float>(v); }
[[nodiscard]] constexpr Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return lerp<float>(a, b, t); }
[[nodiscard]] inline float distanceXZ(const Vec3& a, const Vec3& b) { return distanceXZ<float>(a, b); }
[[nodiscard]] inline Vec3 rotateY(const Vec3& v, float a) { return rotateY<float>(v, a); }

struct Quaternion {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

// Macierz 4x4 w ukladzie kolumnowym (values[kolumna * 4 + wiersz]), zgodnym z tym, czego oczekuja shadery Vulkan.
// alignas(16): kazda kolumna zaczyna sie na granicy 16 bajtow, wiec SSE wczytuje ja jedna instrukcja (_mm_load_ps).
struct Matrix4 {
    alignas(16) std::array<float, 16> values{};

    // Zwraca macierz jednostkowa, czyli taka, ktora nie zmienia transformowanego punktu.
    [[nodiscard]] static Matrix4 identity() {
        Matrix4 matrix{};
        matrix.values = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        return matrix;
    }
};

[[nodiscard]] inline float radians(float degrees) {
    return degrees * PI / 180.0f;
}

// Kwaternion o długości 1. Obrót opisuje tylko kwaternion jednostkowy; po wielu mnożeniach błędy zaokrągleń
// rozciągają go - normalizacja przywraca długość 1 (zerowy zostawiamy jako "brak obrotu").
[[nodiscard]] inline Quaternion normalize(const Quaternion& quaternion) {
    const float length = std::sqrt(
        quaternion.x * quaternion.x +
        quaternion.y * quaternion.y +
        quaternion.z * quaternion.z +
        quaternion.w * quaternion.w
    );
    if (length == 0.0f) {
        return {};
    }

    return {
        quaternion.x / length,
        quaternion.y / length,
        quaternion.z / length,
        quaternion.w / length,
    };
}

[[nodiscard]] inline Quaternion conjugate(const Quaternion& quaternion) {
    return {-quaternion.x, -quaternion.y, -quaternion.z, quaternion.w};
}

// Złożenie obrotów: multiply(a, b) = najpierw b, potem a (jak przy macierzach - prawy działa pierwszy).
// Wzór to iloczyn Hamiltona: część skalarna w = wa*wb - ua.ub, wektorowa = wa*ub + wb*ua + ua x ub.
[[nodiscard]] inline Quaternion multiply(const Quaternion& left, const Quaternion& right) {
    return {
        left.w * right.x + left.x * right.w + left.y * right.z - left.z * right.y,
        left.w * right.y - left.x * right.z + left.y * right.w + left.z * right.x,
        left.w * right.z + left.x * right.y - left.y * right.x + left.z * right.w,
        left.w * right.w - left.x * right.x - left.y * right.y - left.z * right.z,
    };
}

// Obrót o kąt wokół osi: kwaternion (oś * sin(kąt/2), cos(kąt/2)). Połowa kąta, bo wektor obracamy wzorem
// q * v * q^-1 - kwaternion "działa" na wektor dwa razy.
[[nodiscard]] inline Quaternion quaternionFromAxisAngle(const Vec3& axis, float angleRadians) {
    const Vec3 unitAxis = normalize(axis);
    const float halfAngle = angleRadians * 0.5f;
    const float sine = std::sin(halfAngle);
    return normalize({
        unitAxis.x * sine,
        unitAxis.y * sine,
        unitAxis.z * sine,
        std::cos(halfAngle),
    });
}

// Obrót wektora kwaternionem: q * v * q^-1. Zamiast dwóch pełnych iloczynów kwaternionów (32 mnożenia) rozpisany wzór
// (u = część wektorowa q, w = skalarna): v' = (w^2 - u.u) v + 2 (u.v) u + 2 w (u x v) - ok. 2x mniej działań,
// a wynik ten sam (także dla kwaternionu o długości różnej od 1 - wtedy, jak q v q*, skaluje przez |q|^2).
[[nodiscard]] inline Vec3 rotateVector(const Quaternion& rotation, const Vec3& vector) {
    const Vec3 u{rotation.x, rotation.y, rotation.z};
    const float w = rotation.w;
    return vector * (w * w - dot(u, u)) + u * (2.0f * dot(u, vector)) + cross(u, vector) * (2.0f * w);
}

/**
 * Macierz 3x3 (kolumnami) - obrót i bezwładność w fizyce. Np. tensor bezwładności w świecie: liczony raz na krok
 * z orientacji ciała, potem każde "I^-1 razy wektor" to 9 mnożeń zamiast dwóch obrotów kwaternionem.
 */
struct Matrix3 {
    Vec3 col[3]{};

    [[nodiscard]] constexpr Vec3 operator*(const Vec3& v) const { return col[0] * v.x + col[1] * v.y + col[2] * v.z; }

    // Macierz obrotu z (jednostkowego) kwaternionu: kolumny = obrócone osie X, Y, Z.
    [[nodiscard]] static Matrix3 fromQuaternion(const Quaternion& q) {
        const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
        Matrix3 m;
        m.col[0] = {1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy)};
        m.col[1] = {2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx)};
        m.col[2] = {2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy)};
        return m;
    }

    // R * diag(d) * R^T - macierz o osiach głównych R i wartościach d (tensor bezwładności ciała obróconego o R).
    [[nodiscard]] static Matrix3 rotatedDiagonal(const Matrix3& r, const Vec3& d) {
        Matrix3 m;
        for (int j = 0; j < 3; ++j) {
            // kolumna j = suma po k: R[:,k] * d[k] * R[j,k]
            const float rj0 = (&r.col[0].x)[j], rj1 = (&r.col[1].x)[j], rj2 = (&r.col[2].x)[j];
            m.col[j] = r.col[0] * (d.x * rj0) + r.col[1] * (d.y * rj1) + r.col[2] * (d.z * rj2);
        }
        return m;
    }
};

// Mnozy dwie macierze 4x4, aby laczyc kolejne transformacje w jedna (najpierw right, potem left).
// Kolumna j wyniku = left * (kolumna j z right) = suma po k: (kolumna k z left) * right[j][k].
// Wersja SSE liczy cala kolumne (4 liczby) jedna instrukcja: _mm_set1_ps powiela liczbe na 4 miejsca,
// _mm_mul_ps / _mm_add_ps mnoza i dodaja 4 pary naraz. Wynik identyczny z wersja skalarna, ok. 2x szybciej.
[[nodiscard]] inline Matrix4 multiply(const Matrix4& left, const Matrix4& right) {
    Matrix4 result{};
#if ENGINE3D_MATH_SSE
    const __m128 c0 = _mm_load_ps(&left.values[0]);
    const __m128 c1 = _mm_load_ps(&left.values[4]);
    const __m128 c2 = _mm_load_ps(&left.values[8]);
    const __m128 c3 = _mm_load_ps(&left.values[12]);
    for (int column = 0; column < 4; ++column) {
        const float* r = &right.values[column * 4];
        __m128 v = _mm_mul_ps(c0, _mm_set1_ps(r[0]));
        v = _mm_add_ps(v, _mm_mul_ps(c1, _mm_set1_ps(r[1])));
        v = _mm_add_ps(v, _mm_mul_ps(c2, _mm_set1_ps(r[2])));
        v = _mm_add_ps(v, _mm_mul_ps(c3, _mm_set1_ps(r[3])));
        _mm_store_ps(&result.values[column * 4], v);
    }
#else
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float value = 0.0f;
            for (int index = 0; index < 4; ++index) {
                value += left.values[index * 4 + row] * right.values[column * 4 + index];
            }
            result.values[column * 4 + row] = value;
        }
    }
#endif
    return result;
}

// Tworzy macierz przesuniecia o zadany wektor.
[[nodiscard]] inline Matrix4 translation(float x, float y, float z) {
    Matrix4 matrix = Matrix4::identity();
    matrix.values[12] = x;
    matrix.values[13] = y;
    matrix.values[14] = z;
    return matrix;
}

// Tworzy macierz obrotu wokol osi X.
[[nodiscard]] inline Matrix4 rotationX(float angle) {
    Matrix4 matrix = Matrix4::identity();
    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    matrix.values[5] = cosine;
    matrix.values[6] = sine;
    matrix.values[9] = -sine;
    matrix.values[10] = cosine;
    return matrix;
}

// Tworzy macierz skali niezaleznej dla kazdej osi.
[[nodiscard]] inline Matrix4 scale(float x, float y, float z) {
    Matrix4 matrix = Matrix4::identity();
    matrix.values[0] = x;
    matrix.values[5] = y;
    matrix.values[10] = z;
    return matrix;
}

// Tworzy macierz obrotu wokol osi Y.
[[nodiscard]] inline Matrix4 rotationY(float angle) {
    Matrix4 matrix = Matrix4::identity();
    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    matrix.values[0] = cosine;
    matrix.values[2] = -sine;
    matrix.values[8] = sine;
    matrix.values[10] = cosine;
    return matrix;
}

// Tworzy macierz obrotu wokol osi Z.
[[nodiscard]] inline Matrix4 rotationZ(float angle) {
    Matrix4 matrix = Matrix4::identity();
    const float sine = std::sin(angle);
    const float cosine = std::cos(angle);
    matrix.values[0] = cosine;
    matrix.values[1] = sine;
    matrix.values[4] = -sine;
    matrix.values[5] = cosine;
    return matrix;
}

// Macierz obiektu: skala, potem obroty X, Y, Z (katy Eulera w radianach), na koncu przesuniecie -
// to samo co translation * rotationZ * rotationY * rotationX * scale, ale ze wzoru zamiast 4 mnozen macierzy
// (ok. 3,5x szybciej; liczone dla kazdej encji w kazdej klatce). Kolumny 0-2 to osie X, Y, Z obiektu w swiecie
// (kolumny macierzy obrotu Rz*Ry*Rx razy skala osi), kolumna 3 to pozycja.
[[nodiscard]] inline Matrix4 composeTransform(const Vec3& position, const Vec3& rotation, const Vec3& scaleXYZ) {
    const float sx = std::sin(rotation.x), cx = std::cos(rotation.x);
    const float sy = std::sin(rotation.y), cy = std::cos(rotation.y);
    const float sz = std::sin(rotation.z), cz = std::cos(rotation.z);
    Matrix4 m;
    m.values = {
        cz * cy * scaleXYZ.x, sz * cy * scaleXYZ.x, -sy * scaleXYZ.x, 0.0f,
        (cz * sy * sx - sz * cx) * scaleXYZ.y, (sz * sy * sx + cz * cx) * scaleXYZ.y, cy * sx * scaleXYZ.y, 0.0f,
        (cz * sy * cx + sz * sx) * scaleXYZ.z, (sz * sy * cx - cz * sx) * scaleXYZ.z, cy * cx * scaleXYZ.z, 0.0f,
        position.x, position.y, position.z, 1.0f,
    };
    return m;
}

// Buduje macierz perspektywy, ktora zamienia frustum kamery na przestrzen clip-space.
[[nodiscard]] inline Matrix4 perspective(
    float fieldOfViewRadians,
    float aspectRatio,
    float nearPlane,
    float farPlane
) {
    const float inverseTanHalfFov = 1.0f / std::tan(fieldOfViewRadians * 0.5f);

    Matrix4 matrix{};
    // Vulkan NDC: Y points DOWN, so negate Y-scale vs. OpenGL
    matrix.values = {
        inverseTanHalfFov / aspectRatio, 0.0f, 0.0f, 0.0f,
        0.0f, -inverseTanHalfFov, 0.0f, 0.0f,
        0.0f, 0.0f, farPlane / (nearPlane - farPlane), -1.0f,
        0.0f, 0.0f, (farPlane * nearPlane) / (nearPlane - farPlane), 0.0f,
    };
    return matrix;
}

// Rzut prostokątny (bez perspektywy - daleko nie znaczy mniejsze), używany do kaskad cieni słońca: prostopadłościan
// left..right, bottom..top, near..far przechodzi w przestrzeń clip Vulkana (x, y od -1 do 1, Y w dół, z od 0 do 1).
[[nodiscard]] inline Matrix4 ortho(float left, float right, float bottom, float top, float nearPlane, float farPlane) {
    Matrix4 matrix = Matrix4::identity();
    matrix.values[0] = 2.0f / (right - left);
    matrix.values[5] = 2.0f / (bottom - top); // Flip Y for Vulkan
    matrix.values[10] = -1.0f / (farPlane - nearPlane); // Map negative Z to [0,1]
    matrix.values[12] = -(right + left) / (right - left);
    matrix.values[13] = -(bottom + top) / (bottom - top);
    matrix.values[14] = -nearPlane / (farPlane - nearPlane);
    return matrix;
}

// Buduje macierz widoku kamery na podstawie pozycji oka, celu patrzenia i wektora "gora".
[[nodiscard]] inline Matrix4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
    const Vec3 forward = normalize(center - eye);
    const Vec3 side = normalize(cross(forward, up));
    const Vec3 upVector = cross(side, forward);

    Matrix4 matrix = Matrix4::identity();
    matrix.values = std::array<float, 16>{
        side.x, upVector.x, -forward.x, 0.0f,
        side.y, upVector.y, -forward.y, 0.0f,
        side.z, upVector.z, -forward.z, 0.0f,
        -dot(side, eye), -dot(upVector, eye), dot(forward, eye), 1.0f,
    };
    return matrix;
}

// Macierz odwrotna 4x4 (cofa przekształcenie: świat -> widok -> z powrotem świat). Metoda: wyznaczniki 2x2 z dwóch
// pierwszych (s) i dwóch ostatnich (c) kolumn - z nich wyznacznik całej macierzy i dopełnienia algebraiczne
// (rozwinięcie Laplace'a). Macierz osobliwa (wyznacznik ~0, np. skala 0) nie ma odwrotnej - zwracamy jednostkową.
[[nodiscard]] inline Matrix4 inverse(const Matrix4& m) {
    const auto& v = m.values;
    float s[6];
    s[0] = v[0]*v[5] - v[4]*v[1];
    s[1] = v[0]*v[6] - v[4]*v[2];
    s[2] = v[0]*v[7] - v[4]*v[3];
    s[3] = v[1]*v[6] - v[5]*v[2];
    s[4] = v[1]*v[7] - v[5]*v[3];
    s[5] = v[2]*v[7] - v[6]*v[3];

    float c[6];
    c[0] = v[8]*v[13] - v[12]*v[9];
    c[1] = v[8]*v[14] - v[12]*v[10];
    c[2] = v[8]*v[15] - v[12]*v[11];
    c[3] = v[9]*v[14] - v[13]*v[10];
    c[4] = v[9]*v[15] - v[13]*v[11];
    c[5] = v[10]*v[15] - v[14]*v[11];

    float det = s[0]*c[5] - s[1]*c[4] + s[2]*c[3] + s[3]*c[2] - s[4]*c[1] + s[5]*c[0];
    if (std::abs(det) < 1e-30f) return Matrix4::identity();
    float inv = 1.0f / det;

    Matrix4 r;
    r.values[0] = ( v[5]*c[5] - v[6]*c[4] + v[7]*c[3]) * inv;
    r.values[1] = (-v[1]*c[5] + v[2]*c[4] - v[3]*c[3]) * inv;
    r.values[2] = ( v[13]*s[5] - v[14]*s[4] + v[15]*s[3]) * inv;
    r.values[3] = (-v[9]*s[5] + v[10]*s[4] - v[11]*s[3]) * inv;
    r.values[4] = (-v[4]*c[5] + v[6]*c[2] - v[7]*c[1]) * inv;
    r.values[5] = ( v[0]*c[5] - v[2]*c[2] + v[3]*c[1]) * inv;
    r.values[6] = (-v[12]*s[5] + v[14]*s[2] - v[15]*s[1]) * inv;
    r.values[7] = ( v[8]*s[5] - v[10]*s[2] + v[11]*s[1]) * inv;
    r.values[8] = ( v[4]*c[4] - v[5]*c[2] + v[7]*c[0]) * inv;
    r.values[9] = (-v[0]*c[4] + v[1]*c[2] - v[3]*c[0]) * inv;
    r.values[10] = ( v[12]*s[4] - v[13]*s[2] + v[15]*s[0]) * inv;
    r.values[11] = (-v[8]*s[4] + v[9]*s[2] - v[11]*s[0]) * inv;
    r.values[12] = (-v[4]*c[3] + v[5]*c[1] - v[6]*c[0]) * inv;
    r.values[13] = ( v[0]*c[3] - v[1]*c[1] + v[2]*c[0]) * inv;
    r.values[14] = (-v[12]*s[3] + v[13]*s[1] - v[14]*s[0]) * inv;
    r.values[15] = ( v[8]*s[3] - v[9]*s[1] + v[10]*s[0]) * inv;
    return r;
}

// Ta sama macierz bez przesunięcia (np. widok nieba - niebo "jedzie" z kamerą, obraca się tylko z nią).
[[nodiscard]] inline Matrix4 removeTranslation(const Matrix4& matrix) {
    Matrix4 result = matrix;
    result.values[12] = 0.0f;
    result.values[13] = 0.0f;
    result.values[14] = 0.0f;
    return result;
}

// Punkt razy macierz (w = 1 - punkt, przesunięcie działa; w = 0 - kierunek, tylko obrót i skala).
[[nodiscard]] inline Vec3 transformPoint(const Matrix4& matrix, const Vec3& point, float w = 1.0f) {
    return {
        matrix.values[0] * point.x + matrix.values[4] * point.y + matrix.values[8] * point.z + matrix.values[12] * w,
        matrix.values[1] * point.x + matrix.values[5] * point.y + matrix.values[9] * point.z + matrix.values[13] * w,
        matrix.values[2] * point.x + matrix.values[6] * point.y + matrix.values[10] * point.z + matrix.values[14] * w,
    };
}

// Punkt przez macierz rzutu z dzieleniem perspektywicznym (x/w, y/w, z/w) - wynik w przestrzeni NDC.
[[nodiscard]] inline Vec3 projectPoint(const Matrix4& matrix, const Vec3& point, float w = 1.0f) {
    const float clipX = matrix.values[0] * point.x + matrix.values[4] * point.y + matrix.values[8] * point.z + matrix.values[12] * w;
    const float clipY = matrix.values[1] * point.x + matrix.values[5] * point.y + matrix.values[9] * point.z + matrix.values[13] * w;
    const float clipZ = matrix.values[2] * point.x + matrix.values[6] * point.y + matrix.values[10] * point.z + matrix.values[14] * w;
    const float clipW = matrix.values[3] * point.x + matrix.values[7] * point.y + matrix.values[11] * point.z + matrix.values[15] * w;
    if (std::abs(clipW) < 1e-6f) {
        return {clipX, clipY, clipZ};
    }
    return {clipX / clipW, clipY / clipW, clipZ / clipW};
}

// --- Pomocnicze funkcje dla gier (płaszczyzna XZ = poziom, Y = wysokość) ---

// Płynne przejście 0..1, gdy x rośnie od e0 do e1 (działa też dla e0 > e1).
[[nodiscard]] inline float smoothstep(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return t * t * (3.0f - 2.0f * t);
}

// Dodaje ułamkowy przyrost i oddaje pełne jednostki, a resztę zostawia na później (powolny ruch myszy po 0,3 piksela).
[[nodiscard]] inline int takeWholeSteps(float& remainder, float delta) {
    remainder += delta;
    const int steps = static_cast<int>(remainder);
    remainder -= static_cast<float>(steps);
    return steps;
}

// Interpolacja kąta najkrótszą drogą (350° -> 10° obraca się o 20°, a nie o 340°).
[[nodiscard]] inline float angleLerp(float from, float to, float t) {
    float d = std::fmod(to - from + PI, 2.0f * PI);
    if (d < 0.0f) d += 2.0f * PI;
    return from + (d - PI) * t;
}

}  // namespace engine3d
