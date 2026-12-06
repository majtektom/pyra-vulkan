#pragma once
/**
 * cloth.h - liny i tkaniny metodą XPBD (Extended Position Based Dynamics) sprzężone z PhysicsWorld.
 *
 * Lina i tkanina to zbiór cząstek (punktów z masą) połączonych więzami odległości. Zamiast sił i sprężyn (sztywna
 * sprężyna wymaga bardzo małego kroku) XPBD poprawia POŁOŻENIA: w każdym małym kroku
 *   1. przewiduje ruch: v += (grawitacja + wiatr) * h, x += v * h,
 *   2. dla każdego więzu C(x) = |x1 - x2| - długość przesuwa oba końce wzdłuż łączącej je linii:
 *          dλ = -C / (w1 + w2 + α / h^2),   x1 += w1 * dλ * n,   x2 -= w2 * dλ * n
 *      (w = 1 / masa; α - podatność [m/N]: 0 = nierozciągliwy, większa = bardziej elastyczny),
 *   3. prędkość z przesunięcia: v = (x - x_poprzednie) / h.
 * Wiele małych kroków z jedną iteracją ("small steps", Müller i in. 2019) zbiega lepiej niż jeden krok z wieloma
 * iteracjami - dlatego `substeps` jest duże (domyślnie 32), a każdy krok przegląda więzy raz.
 *
 * Tkanina ma trzy rodzaje więzów: rozciąganie (sąsiedzi w siatce), ścinanie (przekątne) i zginanie (co drugi punkt -
 * miękkie, żeby materiał się fałdował, a nie łamał). Lina: rozciąganie i zginanie.
 *
 * Zderzenia: raz na klatkę każda cząstka pyta świat (`PhysicsWorld::penetrations`, kula o promieniu cząstki
 * powiększonym o drogę w tej klatce) o pobliskie ciała i teren; każde trafienie staje się płaszczyzną kontaktu, której
 * cząstka nie może przekroczyć w żadnym z małych kroków. Płaszczyzna ciała ruchomego przesuwa się z jego prędkością.
 * Kontakt z ciałem dynamicznym działa w obie strony: ciało dostaje impuls (masa uogólniona ciała z bezwładnością,
 * jak w przegubach), więc hamak łapie skrzynię, a skrzynia naciąga hamak. Tarcie - przy kontakcie zmniejsza ruch
 * styczny, a po każdym małym kroku względna prędkość rozdzielania aktywnego kontaktu jest zerowana (zderzenie
 * niesprężyste - inaczej korekta położenia "odbijała" ciało). Bez zderzeń tkaniny z samą sobą. Ciało podtrzymywane
 * przez tkaninę nie zasypia (impulsy tkaniny budzą je co klatkę).
 *
 * Zaczepy: `pin` - nieruchomy punkt świata, `attach` - punkt ciała sztywnego (też dwustronny: lina trzyma skrzynię).
 * Chwyt myszą: `raycast` znajduje cząstkę pod celownikiem, `grab`/`moveGrab` ciągną ją miękkim więzem do punktu
 * (podatność `grabCompliance` - siła rośnie z odległością jak sprężyna, więc przypiętej tkaniny nie da się wyrwać
 * z zaczepów, tylko naciągnąć), `release` puszcza.
 *
 * Kolejność w grze: `cloth.step(dt, world)` PRZED `world.step(dt)` - impulsy tkaniny zmieniają prędkości ciał, które
 * świat zaraz przecałkuje (położenia ciał w trakcie kroku tkaniny przewidujemy z ich prędkości).
 *
 *   Cloth flag = Cloth::sheet(róg, oś U, oś V, 24, 16, 0.6f, {});
 *   for (int j = 0; j < 16; ++j) flag.pin(flag.index(0, j), flag.position(flag.index(0, j)));   // krawędź przy maszcie
 *   flag.settings().wind = {6, 0, 0};
 *   flag.step(dt, world); world.step(dt);
 */
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "physics/physics_types.h"

namespace engine3d::physics {

class PhysicsWorld;

struct ClothSettings {
    float stretchCompliance = 0.0f;   // podatność rozciągania [m/N] (0 - nierozciągliwa)
    float shearCompliance = 1e-4f;    // przekątne tkaniny
    float bendCompliance = 0.02f;     // zginanie (większa = miększe fałdy)
    float damping = 0.5f;             // tłumienie prędkości [1/s]
    float radius = 0.06f;             // grubość do zderzeń [m]
    float friction = 0.4f;            // tarcie o ciała i teren
    // Małe kroki na klatkę (każdy - jedna iteracja więzów). Hamak ze skrzynią 5 kg: 6 - skrzynia przelatuje, 16 - drga
    // (+-3 cm), 32 - leży spokojnie. Sama flaga czy lina wystarczy 12-16.
    int substeps = 32;
    Vec3 wind{};                      // prędkość wiatru [m/s]
    float airDensity = 1.2f;          // kg/m^3 - opór i wiatr: siła = 0,5 * gęstość * |v_wzgl| * (v_wzgl . n) * pole * n
    float dragCoefficient = 1.0f;
    uint32_t collisionMask = ~0u;     // warstwy ciał, z którymi zderzają się cząstki
    bool collideTerrain = true;
    float grabCompliance = 1e-3f;     // chwyt (grab): podatność więzu do punktu [m/N] - 1 m odchylenia = ok. 1 kN
};

// Trafienie promieniem w tkaninę / linę: najbliższa nieprzypięta cząstka przy punkcie trafienia.
struct ClothRayHit {
    bool hit = false;
    float distance = 0.0f;
    int particle = -1;
    Vec3 point{};
};

class Cloth {
public:
    // Lina od a do b z `segments` odcinków (segments + 1 cząstek), masa całkowita `mass` [kg].
    static Cloth rope(const Vec3& a, const Vec3& b, int segments, float mass, const ClothSettings& settings = {});
    // Prostokąt tkaniny: róg `origin`, krawędzie `edgeU` i `edgeV` (wektory - długość = wymiar), nu x nv cząstek.
    static Cloth sheet(const Vec3& origin, const Vec3& edgeU, const Vec3& edgeV, int nu, int nv, float mass,
                       const ClothSettings& settings = {});

    // Krok o dt (zwykle 1/60 s) w `substeps` małych krokach; grawitacja i ciała z `world`. Wołać przed world.step.
    void step(float dt, PhysicsWorld& world);

    // Zaczepy. pin - punkt świata (można go potem przesuwać: setPinPosition), attach - punkt ciała sztywnego (w jego
    // układzie lokalnym). unpin zdejmuje oba rodzaje.
    void pin(int particle, const Vec3& worldPoint);
    void setPinPosition(int particle, const Vec3& worldPoint);
    void attach(int particle, BodyId body, const Vec3& localPoint);
    void unpin(int particle);

    // Promień (dir - jednostkowy) w trójkąty tkaniny (obie strony) albo w odcinki liny (grubość co najmniej 8 cm).
    [[nodiscard]] ClothRayHit raycast(const Vec3& origin, const Vec3& dir, float maxDistance) const;
    // Chwyt jednej cząstki: miękki więz do punktu `target` (przesuwanego co klatkę moveGrab), release - puszczenie.
    void grab(int particle, const Vec3& target);
    void moveGrab(const Vec3& target) { grabTarget_ = target; }
    void release() { grabParticle_ = -1; }
    [[nodiscard]] int grabbedParticle() const { return grabParticle_; }

    [[nodiscard]] int particleCount() const { return static_cast<int>(x_.size()); }
    [[nodiscard]] const Vec3& position(int i) const { return x_[static_cast<size_t>(i)]; }
    [[nodiscard]] const Vec3& velocity(int i) const { return v_[static_cast<size_t>(i)]; }
    [[nodiscard]] const std::vector<Vec3>& positions() const { return x_; }
    // Tkanina: indeks cząstki w siatce (i wzdłuż U, j wzdłuż V), wymiary, trójkąty (po 3 indeksy) i normalne wierzchołków.
    [[nodiscard]] int index(int i, int j) const { return j * nu_ + i; }
    [[nodiscard]] int columns() const { return nu_; }
    [[nodiscard]] int rows() const { return nv_; }
    [[nodiscard]] const std::vector<uint32_t>& triangles() const { return triangles_; }
    void computeNormals(std::vector<Vec3>& out) const;
    [[nodiscard]] bool isRope() const { return nv_ == 1; }

    [[nodiscard]] ClothSettings& settings() { return settings_; }
    [[nodiscard]] const ClothSettings& settings() const { return settings_; }
    // Długość liny (suma odcinków) i ich długość spoczynkowa - do testów rozciągania.
    [[nodiscard]] float currentLength() const;
    [[nodiscard]] float restLength() const;
    // Diagnostyka: kontakty (płaszczyzny) z ostatniego kroku.
    [[nodiscard]] int contactCount() const { return static_cast<int>(contacts_.size()); }

private:
    // Rodzaj więzu - podatność czytana z ustawień przy każdym kroku (zmiana settings() działa od razu).
    enum class Kind : uint8_t { Stretch, Shear, Bend };
    struct Constraint {
        int a, b;
        float rest;
        Kind kind;
    };
    struct Attachment {
        int particle;
        BodyId body;        // kInvalidBody - nieruchomy punkt świata
        Vec3 point;         // świat (pin) albo lokalny punkt ciała
        Vec3 offset{};      // przesunięcie ciała od początku klatki (suma prędkość * h z małych kroków)
    };
    struct Contact {
        int particle;
        BodyId body;        // ciało ruchome (płaszczyzna płynie z nim); kInvalidBody - teren albo ciało statyczne
        bool dynamic;       // ciało dynamiczne - dostaje impuls (dwustronnie)
        Vec3 normal;
        Vec3 planePoint;    // punkt płaszczyzny na początku klatki
        Vec3 offset{};      // przesunięcie płaszczyzny od początku klatki (z bieżącej prędkości ciała - także po impulsach)
        bool active = false;   // cząstka dotknęła płaszczyzny w tym małym kroku (przebieg prędkości)
    };

    void addConstraint(int a, int b, Kind kind);
    [[nodiscard]] float compliance(Kind kind) const;
    void advanceBodies(float h, const PhysicsWorld& world);
    void detectContacts(float dt, const PhysicsWorld& world);
    void solveConstraints(float h);
    void solveAttachments(float h, PhysicsWorld& world);
    void solveContacts(float h, PhysicsWorld& world);
    void contactVelocities(PhysicsWorld& world);
    void applyAerodynamics(float h);
    void solveGrab(float h);

    ClothSettings settings_;
    int nu_ = 0, nv_ = 0;
    std::vector<Vec3> x_, prev_, v_;
    std::vector<float> w_;               // odwrotność masy (0 - przypięta do świata)
    std::vector<float> baseInvMass_;     // odwrotność masy bez przypięcia
    std::vector<Constraint> constraints_;
    std::vector<Attachment> attachments_;
    std::vector<Contact> contacts_;
    std::vector<uint32_t> triangles_;
    float particleMass_ = 0.0f;
    int grabParticle_ = -1;
    Vec3 grabTarget_{};
};

} // namespace engine3d::physics
