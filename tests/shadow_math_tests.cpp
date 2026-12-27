// Testy matematyki map cieni (bez okna i GPU): kaskady słońca (render/sun_shadow_cascades.h) i przydział miejsc w atlasie
// świateł lokalnych (render/local_shadows.h).
#include "render/local_shadows.h"
#include "render/render_types.h"
#include "render/sun_shadow_cascades.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("BŁĄD: %s\n", what);
        ++failures;
    }
}

// Kamera w punkcie `eye` patrząca na `target` (rzut 60 stopni, 0,5..1000).
struct Camera {
    RenderView view;
    std::array<Vec3, 8> corners;
    // Liczy macierze widoku i rzutu oraz 8 rogów ostrosłupa widzenia.
    Camera(const Vec3& eye, const Vec3& target) {
        view.view = lookAt(eye, target, {0, 1, 0});
        view.projection = perspective(radians(60.0f), 1.6f, 0.5f, 1000.0f);
        view.cameraPosition = eye;
        corners = cameraFrustumCorners(inverse(multiply(view.projection, view.view)));
    }
};

// Czy punkt świata trafia w mapę cieni o tej macierzy.
bool insideMap(const Matrix4& m, const Vec3& p) {
    const Vec3 c = projectPoint(m, p);
    return std::abs(c.x) <= 1.001f && std::abs(c.y) <= 1.001f && c.z >= -0.001f && c.z <= 1.001f;
}

const Vec3 kSun = normalize(Vec3{0.4f, 0.8f, 0.3f});

// Granice kaskad rosną, ostatnia kończy się na zasięgu, a każdy punkt przed kamerą leży w mapie "swojej" kaskady.
void splitTests() {
    const Camera cam({0, 10, 0}, {0, 5, -50});
    SunShadowCascades cascades;
    cascades.configure(200.0f, 0.0f, 0.6f);
    cascades.beginFrame(cam.view, cam.corners);
    cascades.aim(kSun);
    check(cascades.count() == 4, "domyślnie 4 kaskady");
    for (uint32_t c = 1; c < 4; ++c) check(cascades.splitDepth(c) > cascades.splitDepth(c - 1), "granice kaskad rosną");
    check(std::abs(cascades.splitDepth(3) - 200.0f) < 0.1f, "ostatnia kaskada kończy się na zasięgu cieni");
    const Vec3 forward = normalize(Vec3{0, 5, -50} - cam.view.cameraPosition);
    for (float depth = 1.0f; depth < 199.0f; depth += 3.0f) {
        uint32_t c = 0;
        while (depth > cascades.splitDepth(c)) ++c;
        check(insideMap(cascades.matrix(c), cam.view.cameraPosition + forward * depth), "punkt widoku w mapie swojej kaskady");
        check(cascades.receivers(c).count >= 3, "kaskada ma obszar odbiorców");
    }

    // Równy podział (lambda 0) i mniej kaskad (preset jakości); za duża liczba jest przycinana.
    cascades.configure(100.0f, 0.0f, 0.0f);
    cascades.setCount(2);
    cascades.beginFrame(cam.view, cam.corners);
    check(std::abs(cascades.splitDepth(0) - 50.25f) < 0.5f && std::abs(cascades.splitDepth(1) - 100.0f) < 0.1f, "podział równy");
    cascades.setCount(99);
    check(cascades.count() == kShadowCascades, "liczba kaskad najwyżej kShadowCascades");
    cascades.setCount(0);
    check(cascades.count() == 1, "co najmniej jedna kaskada");
}

// Kaskady zaczynają się tam, gdzie widać geometrię; bez niej - przy kamerze. Drobna zmiana jest wygładzana, duża nie.
void visibleRangeTests() {
    const Camera cam({0, 0, 0}, {0, 0, -1});
    std::vector<RenderPacket> packets(3);
    auto box = [](RenderPacket& p, const Vec3& center) {
        p.hasBounds = true;
        p.boundsMin = center - Vec3{1, 1, 1};
        p.boundsMax = center + Vec3{1, 1, 1};
    };
    box(packets[0], {0, 0, -301});    // w kadrze: głębokość 300..302
    box(packets[1], {0, 0, 50});      // za kamerą
    box(packets[2], {900, 0, -100});  // poza prawą krawędzią
    const std::optional<DepthRange> range = visibleDepthRange(packets, cam.view);
    check(range && std::abs(range->nearest - 300.0f) < 0.01f && std::abs(range->farthest - 302.0f) < 0.01f,
          "zakres głębokości tylko z obiektów w kadrze");
    check(!visibleDepthRange({packets.data() + 1, 2}, cam.view), "pusty kadr - brak zakresu");

    SunShadowCascades cascades;
    cascades.configure(100.0f, 0.0f, 0.6f);
    cascades.setVisibleRange(DepthRange{300.0f, 900.0f});
    cascades.beginFrame(cam.view, cam.corners);
    check(cascades.splitDepth(0) > 300.0f && std::abs(cascades.splitDepth(3) - 400.0f) < 0.1f,
          "kaskady od najbliższej widocznej geometrii, zasięg liczony od niej");
    cascades.setVisibleRange(DepthRange{320.0f, 900.0f});
    cascades.beginFrame(cam.view, cam.corners);
    check(cascades.splitDepth(3) > 400.5f && cascades.splitDepth(3) < 405.0f, "mała zmiana zakresu jest wygładzana");
    cascades.setVisibleRange(DepthRange{50.0f, 900.0f});
    cascades.beginFrame(cam.view, cam.corners);
    check(std::abs(cascades.splitDepth(3) - 150.0f) < 0.1f, "duża zmiana (teleport) działa od razu");
    cascades.setVisibleRange(std::nullopt);
    cascades.beginFrame(cam.view, cam.corners);
    check(std::abs(cascades.splitDepth(3) - 100.0f) < 0.1f, "bez widocznej geometrii kaskady od kamery");
}

// Mapa dalekiej kaskady: używana ponownie przy małym ruchu, rysowana od nowa po dużym, po obrocie słońca i po przerwie.
void farReuseTests() {
    auto frame = [](SunShadowCascades& cascades, const Vec3& eye, const Vec3& sun) {
        const Camera cam(eye, eye + Vec3{0, -0.2f, -1});
        cascades.beginFrame(cam.view, cam.corners);
        cascades.aim(sun);
    };
    SunShadowCascades cascades;
    cascades.configure(200.0f, 0.0f, 0.6f);
    cascades.setFarInterval(3);
    frame(cascades, {0, 20, 0}, kSun);
    check(!cascades.reused(3), "pierwsza klatka rysuje wszystkie kaskady");
    check(cascades.reuseMargin(3) > 0.0f && cascades.reuseMargin(0) == 0.0f, "zapas tylko dla dalekich kaskad");
    const Matrix4 drawn = cascades.matrix(3);
    frame(cascades, {0.05f, 20, 0}, kSun);
    check(cascades.reused(3) && cascades.matrix(3).values == drawn.values, "mały ruch kamery - mapa z poprzedniej klatki");
    frame(cascades, {0.1f, 20, 0}, kSun);
    check(cascades.reused(3), "druga klatka z rzędu przy odstępie 3");
    frame(cascades, {0.15f, 20, 0}, kSun);
    check(!cascades.reused(3), "po upływie odstępu - rysowanie od nowa");
    frame(cascades, {60, 20, 0}, kSun);
    check(!cascades.reused(3), "duży ruch kamery - rysowanie od nowa");
    frame(cascades, {60, 20, 0}, normalize(kSun + Vec3{0.05f, 0, 0}));
    check(!cascades.reused(3), "obrót słońca - rysowanie od nowa");
    // Klatki bez cieni słońca (noc): mapa nie była rysowana, więc nie wolno jej potem użyć.
    cascades.skip();
    frame(cascades, {60, 20, 0}, normalize(kSun + Vec3{0.05f, 0, 0}));
    check(!cascades.reused(3), "po przerwie w rysowaniu cieni - od nowa");
    // Zmiana liczby kaskad tam i z powrotem między klatkami (gracz przełącza jakość): mapy są już inne, choć liczba ta sama.
    cascades.setCount(2);
    cascades.setCount(4);
    frame(cascades, {60, 20, 0}, normalize(kSun + Vec3{0.05f, 0, 0}));
    check(!cascades.reused(3), "po zmianie liczby kaskad - od nowa");
    cascades.setFarInterval(1);
    frame(cascades, {60, 20, 0}, normalize(kSun + Vec3{0.05f, 0, 0}));
    check(!cascades.reused(3), "odstęp 1 - daleka kaskada co klatkę");

    // Odstęp 2: najdalsza i przedostatnia kaskada na zmianę - w każdej klatce od trzeciej dokładnie jedna z nich zostaje.
    SunShadowCascades pair;
    pair.configure(200.0f, 0.0f, 0.6f);
    pair.setFarInterval(2);
    bool nearAlwaysDrawn = true, alternate = true, previousFar = false;
    for (int i = 0; i < 8; ++i) {
        frame(pair, {0.02f * static_cast<float>(i), 20, 0}, kSun);
        nearAlwaysDrawn = nearAlwaysDrawn && !pair.reused(0) && !pair.reused(1);
        if (i >= 2) alternate = alternate && pair.reused(2) != pair.reused(3) && pair.reused(3) != previousFar;
        previousFar = pair.reused(3);
    }
    check(nearAlwaysDrawn, "bliskie kaskady rysowane co klatkę");
    check(alternate, "dwie dalekie kaskady rysowane na zmianę");
}

// Światło lokalne o danym id w odległości `distance` od punktu skupienia.
LocalShadowLight lamp(uint64_t id, float distance, int priority = 0) {
    return {.lightIndex = static_cast<uint32_t>(id), .id = id, .priority = priority, .distance = distance, .reach = 10.0f};
}

// Siła cienia światła (0 - nie ma miejsca).
float strengthOf(const LocalShadowSlots& slots, uint64_t id) {
    for (const auto& s : slots.slots())
        if (s.used && s.id == id) return s.strength;
    return 0.0f;
}

// Miejsca w atlasie: ranking, płynna zamiana, stałe miejsce przy drobnych zmianach odległości, znikające światła.
void localSlotTests() {
    LocalShadowSlots slots;
    std::vector<LocalShadowLight> lights{lamp(1, 50), lamp(2, 10), lamp(3, 30), lamp(4, 90, 5)};
    slots.update(lights, 2, 1.0f);
    check(strengthOf(slots, 4) == 1.0f && strengthOf(slots, 2) == 1.0f, "priorytet, potem najbliższe");
    check(strengthOf(slots, 1) == 0.0f && strengthOf(slots, 3) == 0.0f, "dla dalszych zabrakło miejsca");

    // Inne światło tylko trochę bliżej: miejsce zostaje (premia 25% zasięgu).
    lights[2].distance = 9.0f;
    slots.update(lights, 2, 0.1f);
    check(strengthOf(slots, 2) == 1.0f && strengthOf(slots, 3) == 0.0f, "drobna różnica nie przerzuca cienia");

    // Wyraźnie bliżej: stare wygasza cień, nowe czeka na miejsce i dopiero potem rozjaśnia swój.
    lights[2].distance = 0.0f;
    slots.update(lights, 2, 0.1f);
    check(strengthOf(slots, 2) > 0.5f && strengthOf(slots, 2) < 1.0f, "tracące miejsce światło wygasza cień stopniowo");
    check(strengthOf(slots, 3) == 0.0f, "następne czeka na zwolnienie miejsca");
    for (int i = 0; i < 3; ++i) slots.update(lights, 2, 0.1f);
    check(strengthOf(slots, 2) == 0.0f && strengthOf(slots, 3) > 0.0f && strengthOf(slots, 3) < 1.0f, "zamiana z rozjaśnianiem");

    // Numer światła na liście może się zmienić - miejsce idzie za identyfikatorem.
    lights = {lamp(3, 0), lamp(4, 90, 5)};
    lights[0].lightIndex = 7;
    slots.update(lights, 2, 1.0f);
    for (const auto& s : slots.slots()) check(!s.used || s.id != 3 || s.lightIndex == 7, "miejsce zna aktualny numer światła");

    // Światło niewidoczne wygasza cień, usunięte ze sceny traci miejsce od razu, mniejszy preset też.
    lights[0].visible = false;
    slots.update(lights, 2, 0.1f);
    check(strengthOf(slots, 3) > 0.0f && strengthOf(slots, 3) < 1.0f, "poza zasięgiem cieni - wygaszanie");
    lights.erase(lights.begin());
    slots.update(lights, 2, 0.1f);
    check(strengthOf(slots, 3) == 0.0f, "usunięte światło nie trzyma miejsca");
    slots.update(lights, 0, 0.1f);
    check(strengthOf(slots, 4) == 0.0f, "preset bez świateł lokalnych");
}

// Ściany kostki razem obejmują wszystkie kierunki wokół światła punktowego; reflektor widzi punkt na swojej osi.
void localMatrixTests() {
    const Vec3 pos{3, 4, 5};
    for (const Vec3& dir : {Vec3{1, 0.2f, -0.3f}, Vec3{-1, 0.5f, 0.1f}, Vec3{0.1f, 1, 0.2f}, Vec3{0.3f, -1, 0}, Vec3{0, 0.4f, 1},
                            Vec3{0.2f, 0.1f, -1}}) {
        int faces = 0;
        for (uint32_t face = 0; face < kPointShadowFaces; ++face) {
            const Matrix4 m = pointShadowFaceMatrix(pos, face, 20.0f);
            const Vec3 p = pos + dir * 5.0f;
            const float w = m.values[3] * p.x + m.values[7] * p.y + m.values[11] * p.z + m.values[15];
            faces += w > 0.0f && insideMap(m, p) ? 1 : 0;
        }
        check(faces == 1, "każdy kierunek w dokładnie jednej ścianie kostki");
    }
    const Matrix4 spot = spotShadowMatrix(pos, {0, -1, 0}, std::cos(radians(30.0f)), 20.0f);
    check(insideMap(spot, pos + Vec3{0, -10, 0}), "reflektor w dół widzi punkt na osi");
    check(!insideMap(spot, pos + Vec3{9, -10, 0}), "punkt poza stożkiem jest poza mapą");
}

}  // namespace

// Uruchamia wszystkie zestawy; 0 - wszystko przeszło.
int main() {
    splitTests();
    visibleRangeTests();
    farReuseTests();
    localSlotTests();
    localMatrixTests();
    std::printf("shadow_math_tests: %s\n", failures ? "BŁĘDY" : "OK");
    return failures ? 1 : 0;
}
