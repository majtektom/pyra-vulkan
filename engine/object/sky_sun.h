#pragma once

#include <string>

namespace engine3d {

class Engine;
class Scene;
class SkydomeRenderer;
struct LightComponent;

// Słońce sceny zgodne z niebem. Skydome rysuje tylko tarczę i barwy nieba - światło, które oświetla teren, rzuca cienie
// i daje odblask na wodzie, to osobna encja. Użycie: raz addSkySun, potem co klatkę updateSkySun.

// Tworzy światło kierunkowe według bieżącej godziny nieba.
LightComponent* addSkySun(Scene& scene, const SkydomeRenderer& skydome, const std::string& name = "sun");

// Kierunek, barwa i siła słońca oraz światło otoczenia dla bieżącej godziny (wschód, południe, zachód, noc).
void updateSkySun(Engine& engine, const SkydomeRenderer& skydome, LightComponent& sun);

}  // namespace engine3d
