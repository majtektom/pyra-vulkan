#pragma once

#include <istream>
#include <memory>
#include <string>
#include <vector>
#include "core/math.h"
#include "feature/particle/types.h"
#include "feature/particle/emitter.h"
#include "render/render_feature.h"

namespace engine3d {

class MaterialManager;
class MaterialSystem;
class MeshManager;
class Renderer;
class Scene;
class AssetRegistry;
class JobSystem;

namespace particles {

/**
 * @brief System cząsteczkowy odpowiedzialny za efekty wizualne (Particle System).
 *
 * Klasa dziedziczy z IRenderFeature i zarządza grupą emiterów cząsteczek.
 * Umożliwia ładowanie skryptów cząsteczek z plików tekstowych (np. definicje dymu, ognia, iskier)
 * i symulację ich zachowania w przestrzeni 3D.
 *
 * Efekty z kodu: addEmitter(EmitterSettings{...}) - pola opisu po nazwach (emitter.h), potem initialize(). Ciągłe źródło (ognisko) - setEmitRate; jednorazowy efekt
 * (wybuch, iskry trafienia) - setEmitRate(0) i burst(liczba, punkt). Wszystkie emitery muszą powstać
 * przed initialize (każdy dostaje własną siatkę instancji).
 *
 * Cząsteczki są renderowane jako tzw. billboardy (płaskie kwadraty z teksturą), 
 * które w każdej klatce są obracane przodem do obiektywu kamery (na podstawie wektorów kamery `camRight` i `camUp`).
 */
class ParticleSystem : public IRenderFeature {
public:
    ParticleSystem();
    ~ParticleSystem();

    /**
     * @brief Ładuje definicję systemu cząsteczkowego z pliku dyskowego.
     */
    bool load(const std::string& file);
    
    /**
     * @brief Niszczy system cząsteczek i czyści powiązane zasoby.
     */
    bool destroy();
    
    /**
     * @brief Aktualizuje fizykę i stan cząsteczek dla wszystkich emiterów (wersja jednowątkowa).
     * @param time Delta time w sekundach.
     * @param camRight Wektor kierunku w prawo kamery (dla billboardowania).
     * @param camUp Wektor kierunku w górę kamery (dla billboardowania).
     */
    void update(float time, const Vec3& camRight, const Vec3& camUp);
    
    /**
     * @brief Aktualizuje fizykę cząsteczek z użyciem puli wątków procesora (Parallel Update).
     */
    void updateParallel(float time);   // na puli wątków podanej w initialize (bez niej - jednowątkowo)
    
    // Zwraca informacje tekstowe o cząsteczkach dla celów debugowania.
    std::string infoParticles(int index);

    /**
     * @brief Inicjalizuje system cząsteczek i rejestruje wskaźniki do menedżerów zasobów.
     */
    void initialize(Scene& scene,
                    MeshManager& meshManager,
                    MaterialManager& materialManager,
                    MaterialSystem& materialSystem,
                    Renderer& renderer,
                    AssetRegistry& assetRegistry,
                    JobSystem* jobSystem = nullptr);   // pula wątków silnika: Engine::getJobSystem()
    
    /**
     * @brief Główny update wywoływany przez ECS w każdej klatce.
     */
    void update(float dt);

    void setCameraPosition(const Vec3& pos) { camPos_ = pos; }
    // Wyłączony system (ustawienie gracza "Cząsteczki") nic nie rysuje, nie liczy i czyści cząsteczki;
    // burst() na wyłączonym systemie można wołać - cząsteczki znikną w najbliższym update.
    void setEnabled(bool enabled) { enabled_ = enabled; }
    [[nodiscard]] bool enabled() const { return enabled_; }
    
    // Dodawanie i pobieranie emiterów cząsteczek (ParticleEmitter).
    ParticleEmitter* addEmitter(const std::string& name);
    // Emiter skonfigurowany od razu z opisu (bufor cząsteczek gotowy - bez osobnego createParticles).
    ParticleEmitter* addEmitter(const EmitterSettings& settings);
    ParticleEmitter* getEmitter(int index);
    ParticleEmitter* findEmitter(const std::string& name);   // nullptr = brak
    int emitterCount() const { return static_cast<int>(emitters_.size()); }
    
    // Pozycja w przestrzeni 3D, z której emitowane są cząsteczki.
    void setPosition(const Vec3& pos) { position_ = pos; }
    const Vec3& position() const { return position_; }

    // Nadpisane metody z interfejsu IRenderFeature:
    void init(Renderer*) override {}
    void render(VkCommandBuffer, uint32_t, const RenderView&) override {}
    bool isActive() const override { return initialized_; }
    const std::string& getName() const override { static std::string n = "ParticleSystem"; return n; }

private:
    // Pomocnicze funkcje parsujące pliki definicji cząsteczek:
    static std::string extractParen(const std::string& s);
    static ValueRange processRealNumber(const std::string& str);
    static IntRange processIntNumber(const std::string& str);
    static Vec3Range processVector3(const std::string& str);
    static ColorRange processVector4(const std::string& str);
    static bool processEvent(ParticleEmitter& emitter, float fade, const std::string& line);
    static void readEmitterBlock(std::istream& in, ParticleEmitter& emitter);
    static void applyEmitterProperty(ParticleEmitter& emitter, const std::string& name, const std::string& value);

    std::vector<std::unique_ptr<ParticleEmitter>> emitters_;
    JobSystem* jobSystem_ = nullptr;
    std::vector<ParticleInstanceData> instanceScratch_;   // dane instancji - jeden wektor na wszystkie klatki
    Vec3 position_{0, 0, 0};
    Vec3 camPos_{0, 0, 0};
    std::vector<std::string> meshNames_;   // siatka emitera o tym samym numerze; pusta nazwa - emiter bez cząsteczek
    Scene* scene_ = nullptr;
    MeshManager* meshManager_ = nullptr;
    MaterialManager* materialManager_ = nullptr;
    MaterialSystem* materialSystem_ = nullptr;
    Renderer* renderer_ = nullptr;
    AssetRegistry* assetRegistry_ = nullptr;
    bool initialized_ = false;
    bool enabled_ = true;
};

} // namespace particles
} // namespace engine3d
