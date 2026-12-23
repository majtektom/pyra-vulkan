#pragma once
/**
 * space_sky.h - niebo kosmosu i atmosfery planet (dwa przebiegi pełnoekranowe, dla gier kosmicznych).
 *
 *   auto sky = std::make_shared<SpaceSkyFeature>();
 *   renderer->addFeature(sky);
 *   sky->setSun(kierunekDoSłońca, promieńKątowy);
 *
 *   auto air = std::make_shared<AtmosphereFeature>();
 *   renderer->addFeature(air);
 *   air->setSun(...);  air->setPlanets({...});       // co klatkę: położenia względem kamery
 *
 * SpaceSkyFeature rysuje gwiazdy, drogę mleczną i słońce przed sceną. AtmosphereFeature po scenie dodaje światło rozproszone
 * w powietrzu (niebo, zamglenie odległych gór, poświata planety z orbity) - czyta głębokość sceny.
 */
#include <array>
#include <string>
#include <vector>

#include "core/math.h"
#include "render/render_feature.h"

namespace engine3d {

// Wspólna część obu przebiegów: potok z pełnoekranowym trójkątem i push constants.
class FullscreenFeature : public IRenderFeature {
public:
    ~FullscreenFeature() override;
    bool isActive() const override { return enabled_ && pipeline_ != VK_NULL_HANDLE; }
    const std::string& getName() const override { return name_; }
    void setEnabled(bool e) { enabled_ = e; }

protected:
    FullscreenFeature(std::string name, std::string shader) : name_(std::move(name)), shader_(std::move(shader)) {}
    enum class Layer { Background, Overlay };   // za sceną (tylko puste piksele) / na scenie (mieszanie)
    void createPipeline(Renderer* renderer, uint32_t pushSize, Layer layer);
    void draw(VkCommandBuffer cmd, uint32_t frameIndex, const void* push, uint32_t size);

    Renderer* renderer_ = nullptr;

private:
    std::string name_, shader_;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    bool enabled_ = true;
};

class SpaceSkyFeature : public FullscreenFeature {
public:
    SpaceSkyFeature() : FullscreenFeature("SpaceSky", "space_sky") {}
    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    Stage getStage() const override { return Stage::BeforeOpaque; }
    void setSun(const Vec3& direction, float angularRadius, float brightness = 1.0f);
    void setStarBrightness(float b) { push_.params[0] = b; }

private:
    struct Push {
        float sun[4] = {0.0f, 1.0f, 0.0f, 0.03f};
        float params[4] = {1.0f, 1.0f, 1.0f, 0.0f};
    } push_;
};

// Atmosfera jednej planety (położenie względem kamery, w prawdziwych metrach).
struct AtmospherePlanet {
    Vec3 center{};
    float radius = 1.0f;
    float height = 0.0f;          // grubość atmosfery
    float scaleHeight = 1.0f;     // co tyle metrów gęstość spada e razy
    Vec3 rayleigh{};              // rozpraszanie na poziomie 0 [1/m] dla R, G, B
    float mie = 0.0f;             // zamglenie (pył, kropelki) [1/m]
    float mieG = 0.76f;           // jak bardzo do przodu (1 = cała poświata wokół słońca)
};

class AtmosphereFeature : public FullscreenFeature {
public:
    static constexpr int kMaxPlanets = 2;
    AtmosphereFeature() : FullscreenFeature("Atmosphere", "atmosphere") {}
    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    Stage getStage() const override { return Stage::AfterTransparent; }

    void setSun(const Vec3& direction, float intensity);
    void setExposure(float e) { push_.misc[2] = e; }
    // Od dalszej do bliższej; najwyżej kMaxPlanets.
    void setPlanets(const std::vector<AtmospherePlanet>& planets);
    // Planety rysowane w zmniejszonej skali wokół kamery: do nearEnd skala 1, do zone1End odległość z bufora razy mul1,
    // do zone2End razy mul2, dalej - tło.
    void setScaleZones(float nearEnd, float zone1End, float mul1, float zone2End, float mul2);

private:
    struct Push {
        float planet[kMaxPlanets][4] = {};
        float shape[kMaxPlanets][4] = {};
        float rayleigh[kMaxPlanets][4] = {};
        float sun[4] = {0.0f, 1.0f, 0.0f, 20.0f};
        float zones[4] = {1e9f, 1.0f, 1e9f, 1.0f};
        float misc[4] = {0.0f, 1e9f, 1.0f, 0.0f};
    } push_;
};

} // namespace engine3d
