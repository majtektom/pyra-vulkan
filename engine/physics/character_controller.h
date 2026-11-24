#pragma once
/**
 * character_controller.h - ruch postaci "zderz się i ślizgaj" (collide and slide) na rzutach kształtu.
 *
 * Postać to pionowa kapsuła, ale nie ciało dynamiczne - nie przewraca się, nie odbija i nie "płynie" po
 * zboczu jak skrzynia. Gra mówi, o ile postać chce się przesunąć w tej klatce (displacement), a kontroler:
 *   1. wypycha kapsułę z przeszkód, w których ewentualnie stoi (np. po odrzucie ciosem),
 *   2. przesuwa ją w poziomie: rzut kapsuły po drodze, przy trafieniu dochodzi do przeszkody, a resztę ruchu
 *      rzutuje na jej powierzchnię (ślizg wzdłuż ściany zamiast zatrzymania) - do 4 odbić na klatkę,
 *   3. próbuje wejść na stopień (do stepHeight): podnosi kapsułę, przesuwa i opuszcza; wybiera tę wersję,
 *      która zaszła dalej,
 *   4. ruch w pionie i "przyklejenie" do ziemi (groundSnap) - postać schodząca ze zbocza nie podskakuje.
 * Powierzchnia o nachyleniu większym niż maxSlopeDegrees jest ścianą (nie da się po niej wejść).
 *
 *   CharacterSettings s;  s.radius = 0.4f;  s.halfHeight = 0.5f;
 *   CharacterMove m = moveCharacter(physics, s, srodekKapsuly, predkosc * dt);
 *   srodekKapsuly = m.position;  if (m.onGround) predkosc.y = 0;
 *
 * Kontroler tylko czyta świat fizyki (const) - kapsuła postaci może mieć w nim osobne ciało kinematyczne
 * (żeby pchać skrzynie), które wtedy podaje się jako ignoreBody.
 */
#include "physics/physics_world.h"

namespace engine3d::physics {

struct CharacterSettings {
    float radius = 0.4f;            // kapsuła pionowa: promień i połowa odcinka (wysokość = 2 * (half + r))
    float halfHeight = 0.5f;
    float maxSlopeDegrees = 45.0f;  // stromsze powierzchnie są ścianami
    float stepHeight = 0.3f;        // najwyższy stopień, na który postać wchodzi bez skoku
    float skinWidth = 0.02f;        // odstęp od przeszkód (kapsuła nie stoi dokładnie na powierzchni)
    float groundSnap = 0.2f;        // o ile wolno "dociągnąć" postać w dół do ziemi (schodzenie ze zbocza)
    uint32_t collidesWith = ~0u;    // warstwy przeszkód
    BodyId ignoreBody = kInvalidBody;
    bool includeTerrain = true;
    // Tryb "tylko ściany": każda przeszkoda zatrzymuje ruch w poziomie, wysokość ustala gra (np. postać
    // stoi zawsze na mapie wysokości terenu). Bez stopni, bez grawitacji.
    bool wallsOnly = false;
};

struct CharacterMove {
    Vec3 position{};                // nowy środek kapsuły
    bool onGround = false;
    Vec3 groundNormal{0.0f, 1.0f, 0.0f};
    bool hitWall = false;           // ruch w poziomie zatrzymała / zmieniła przeszkoda
    int collisions = 0;             // ile razy kapsuła w coś trafiła (diagnostyka)
    // Podłoże, na którym stoi postać (kInvalidBody = teren), i jego prędkość w punkcie kontaktu.
    // Gra dodaje groundVelocity * dt do ruchu postaci, żeby jechała na ruchomej platformie.
    BodyId groundBody = kInvalidBody;
    Vec3 groundVelocity{};
};

CharacterMove moveCharacter(const PhysicsWorld& world, const CharacterSettings& settings, const Vec3& center,
                            const Vec3& displacement);

} // namespace engine3d::physics
