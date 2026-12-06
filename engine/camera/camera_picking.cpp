#include "camera/camera_picking.h"

#include <cmath>

#include "camera/camera_component.h"
#include "core/entity.h"

namespace engine3d {

namespace {

struct CameraBasis {
    Vec3 eye;
    Vec3 forward;
    Vec3 right;
    Vec3 up;
};

// Trzy prostopadłe osie kamery w świecie: forward (do celu), right (forward x góra świata) i up (right x forward -
// prawdziwa "góra" pochylonej kamery). Z nich przeliczamy piksel na kierunek i odwrotnie.
CameraBasis cameraBasis(const CameraComponent& camera) {
    CameraBasis b{};
    b.eye = camera.getOwner()->transform().position;
    b.forward = normalize(camera.target - b.eye);
    b.right = normalize(cross(b.forward, camera.up));
    b.up = cross(b.right, b.forward);
    return b;
}

} // namespace

// Piksel ekranu -> promień w świecie. Ekran przy odległości 1 przed kamerą ma pół-wysokość tan(fov/2), a pół-szerokość
// tyle razy aspect - więc kierunek = forward + right * x * tan * aspect + up * y * tan (x, y w zakresie -1..1).
Ray screenPointToRay(const CameraComponent& camera, float pixelX, float pixelY,
                     float screenWidth, float screenHeight) {
    const CameraBasis b = cameraBasis(camera);
    const float w = screenWidth > 0.0f ? screenWidth : 1.0f;
    const float h = screenHeight > 0.0f ? screenHeight : 1.0f;

    // Piksel -> NDC: X w prawo, Y w górę (ekran ma Y w dół).
    const float ndcX = (pixelX / w) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (pixelY / h) * 2.0f;

    const float tanHalfFov = std::tan(radians(camera.fieldOfViewDegrees) * 0.5f);
    const float aspect = camera.aspectRatio > 0.0001f ? camera.aspectRatio : 4.0f / 3.0f;

    Vec3 dir = b.forward;
    dir = dir + b.right * (ndcX * tanHalfFov * aspect);
    dir = dir + b.up * (ndcY * tanHalfFov);

    Ray ray;
    ray.origin = b.eye;
    ray.direction = normalize(dir);
    return ray;
}

// Odwrotność screenPointToRay: punkt świata -> piksel. Dzielimy przesunięcie w bok i w górę przez głębokość
// (rzut perspektywiczny - dalsze rzeczy bliżej środka ekranu). false - punkt za kamerą.
bool worldToScreen(const CameraComponent& camera, const Vec3& worldPoint,
                   float screenWidth, float screenHeight, float& outX, float& outY) {
    const CameraBasis b = cameraBasis(camera);
    const Vec3 rel = worldPoint - b.eye;
    const float depth = dot(rel, b.forward);
    if (depth <= 0.001f) {
        return false;
    }
    const float tanHalfFov = std::tan(radians(camera.fieldOfViewDegrees) * 0.5f);
    const float aspect = camera.aspectRatio > 0.0001f ? camera.aspectRatio : 4.0f / 3.0f;

    const float ndcX = dot(rel, b.right) / (depth * tanHalfFov * aspect);
    const float ndcY = dot(rel, b.up) / (depth * tanHalfFov);

    outX = (ndcX * 0.5f + 0.5f) * screenWidth;
    outY = (0.5f - ndcY * 0.5f) * screenHeight;
    return true;
}

// Przecięcie promienia z poziomą płaszczyzną y = planeY: o.y + t * d.y = planeY -> t = (planeY - o.y) / d.y.
bool rayPlaneY(const Ray& ray, float planeY, Vec3& outHit) {
    if (std::abs(ray.direction.y) < 1e-6f) {
        return false;
    }
    const float t = (planeY - ray.origin.y) / ray.direction.y;
    if (t < 0.0f) {
        return false;
    }
    outHit = ray.at(t);
    return true;
}

// Przecięcie promienia z kulą: |o + t*d - c|^2 = r^2 to równanie kwadratowe t^2 + 2bt + c = 0 (|d| = 1, b = oc.d,
// c = |oc|^2 - r^2). Ujemny wyróżnik - promień mija kulę; bierzemy bliższy pierwiastek przed nami (albo dalszy,
// gdy początek promienia jest w środku kuli).
bool raySphere(const Ray& ray, const Vec3& center, float radius, float& outT) {
    const Vec3 oc = ray.origin - center;
    const float b = dot(oc, ray.direction);
    const float c = dot(oc, oc) - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.0f) {
        return false;
    }
    const float sq = std::sqrt(disc);
    float t = -b - sq;
    if (t < 0.0f) {
        t = -b + sq;
    }
    if (t < 0.0f) {
        return false;
    }
    outT = t;
    return true;
}

} // namespace engine3d
