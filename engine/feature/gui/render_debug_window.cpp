// Panel debugowania renderera: przełączniki efektów w trakcie gry i raport czasów GPU na ekranie.
#include "feature/gui/render_debug_window.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "app/engine.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_check_box.h"
#include "feature/gui/gui_combo_box.h"
#include "feature/gui/gui_static_text.h"
#include "render/pipeline_builder.h"
#include "render/renderer.h"

namespace engine3d {

namespace {
// Pozycja listy "Cienie" dla stanu renderera: 0 - mapy cieni, 1 - RT ostre, 2 - RT miękkie.
int shadowModeIndex(const Renderer& r) {
    if (!r.rayTracedShadows() || !r.rayTracingSupported()) return 0;
    return r.rayTracedSoftShadows() ? 2 : 1;
}
}  // namespace

namespace {
constexpr int kReportLines = 14;      // FPS + klatka + 12 przebiegów
constexpr float kRefreshSeconds = 0.5f;
constexpr float kRenderScales[4] = {0.5f, 0.67f, 0.85f, 1.0f};   // lista "Rozdzielczość"
}

// Okno 620 x 794: dwie kolumny ptaszków (każdy od razu zmienia renderer), wybór oświetlenia, cieni i odbić (klasyczne / RT),
// lista podglądów, pod nią raport GPU.
RenderDebugWindow::RenderDebugWindow(GuiMgr& gui, Engine& engine) : gui_(gui), engine_(engine) {
    window_ = gui_.addWindow("Renderer (debug)", 20, 100, 620, 794);
    GuiWindow* w = window_;
    Renderer* r = engine_.getRenderer();
    int y = 26;
    // Ptaszek z podpisem i działaniem; kolumna 0 - lewa, 1 - prawa.
    auto check = [&](const char* name, const char* text, int column, auto onToggle) {
        auto* c = new GuiCheckBox(w, name, column == 0 ? 12 : 320, y);
        c->setText(text);
        c->setOnToggle(onToggle);
        if (column == 1) y += 26;
        return c;
    };
    clusters_ = check("rdbg_clusters", "Światła w klastrach", 0, [r](bool on) { r->setLightClustersEnabled(on); });
    clusterHeat_ = check("rdbg_heat", "Mapa klastrów", 1, [r](bool on) { r->setLightClusterDebug(on); });
    ao_ = check("rdbg_ao", "GTAO", 0, [r](bool on) {
        GraphicsQualityPreset q = r->qualityPreset();   // niska jakość nie pozwala na GTAO - ptaszek pozwala
        q.ambientOcclusion = on;
        r->setQualityPreset(q);
        r->setAmbientOcclusion(on);
    });
    ibl_ = check("rdbg_ibl", "Odbicia nieba (IBL)", 1, [r](bool on) { r->setImageBasedLighting(on); });
    skyAmbient_ = check("rdbg_sh", "Otoczenie z nieba (SH)", 0, [r](bool on) { r->setSkyAmbient(on); });
    fxaa_ = check("rdbg_fxaa", "FXAA", 1, [r](bool on) { r->setAntialiasing(on); });
    bloom_ = check("rdbg_bloom", "Bloom", 0, [r](bool on) {
        GraphicsQualityPreset q = r->qualityPreset();
        q.bloom = on;
        r->setQualityPreset(q);
        r->setBloomEnabled(on);
    });
    vrs_ = check("rdbg_vrs", "Zgrubne niebo", 1, [](bool on) { vk::setCoarseShadingActive(on); });
    shadows_ = check("rdbg_shadows", "Cienie", 0, [this](bool on) { engine_.getRenderer()->setShadowsEnabled(on); });
    // Przez Engine, nie Renderer: siatkę muszą przełączyć też potoki materiałów (teren, roślinność - MaterialCompiler).
    wireframe_ = check("rdbg_wire", "Siatka", 1, [this](bool on) { engine_.setWireframeEnabled(on); });
    // Pomiar "ile karta wyciągnie": bez VSync (Immediate) i bez limitu FPS klatki idą najszybciej, jak się da.
    // Z VSync karta czeka na monitor i obniża zegary, więc czasy GPU są zawyżone (ENGINE_NOVSYNC=1 wygrywa z ptaszkiem).
    vsync_ = check("rdbg_vsync", "VSync", 0, [this](bool on) {
        engine_.getRenderer()->setPresentMode(on ? PresentMode::Fifo : PresentMode::Immediate);
        vsync_->setChecked(engine_.getRenderer()->presentMode() != PresentMode::Immediate);
    });
    fpsLimit_ = check("rdbg_fps_limit", "Limit FPS", 1, [this](bool on) {
        if (!on) {
            if (engine_.frameRateLimit() > 0) savedFpsLimit_ = engine_.frameRateLimit();
            engine_.setFrameRateLimit(0);
        } else {
            engine_.setFrameRateLimit(savedFpsLimit_);
        }
        fpsLimit_->setChecked(engine_.frameRateLimit() > 0);
    });

    // Oświetlenie i cienie: klasyczne (rasteryzacja) albo ze śledzenia promieni. Lista z podpisem; karta bez RT -
    // wybór RT wraca do klasycznego (rayTracingSupported() = false).
    y += 16;
    auto combo = [&](const char* name, const char* text, std::initializer_list<const char*> items) {
        auto* caption = new GuiStaticText(w, std::string(name) + "_label", 12, y + 6);
        caption->setText(text);
        auto* c = new GuiComboBox(w, name, 150, y, 300);
        for (const char* item : items) c->addItem(item);
        y += 36;
        return c;
    };
    // Poziom jakości i sama skala rozdzielczości sceny - co ile kosztuje, widać od razu w raporcie niżej.
    quality_ = combo("rdbg_quality", "Jakość:", {graphicsQualityName(GraphicsQuality::Low), graphicsQualityName(GraphicsQuality::Medium),
                                                  graphicsQualityName(GraphicsQuality::High)});
    quality_->setOnSelect([this, r](const std::string&) {
        r->setGraphicsQuality(static_cast<GraphicsQuality>(quality_->selectedIdx()));
        sync();
    });
    renderScale_ = combo("rdbg_scale", "Rozdzielczość:", {"50%", "67%", "85%", "100%"});
    renderScale_->setOnSelect([this, r](const std::string&) {
        GraphicsQualityPreset q = r->qualityPreset();
        q.renderScale = kRenderScales[std::clamp(renderScale_->selectedIdx(), 0, 3)];
        r->setQualityPreset(q);
    });
    const bool rtSupported = r->rayTracingSupported();
    lighting_ = combo("rdbg_lighting", "Oświetlenie:",
                      {"klasyczne (niebo x GTAO)", rtSupported ? "RT (globalne, promienie)" : "RT - brak w karcie"});
    lighting_->setOnSelect([this, r](const std::string&) {
        r->setRayTracedLighting(lighting_->selectedIdx() == 1 && r->rayTracingSupported());
        lighting_->setSelected(r->rayTracedLighting() ? 1 : 0);
    });
    // Cienie RT: ostre (promień do środka światła) albo miękkie (do punktów źródła o rozmiarze sourceSize - półcień).
    shadowMode_ = combo("rdbg_shadow_mode", "Cienie:",
                        {"mapy cieni", rtSupported ? "RT ostre (promień do światła)" : "RT - brak w karcie",
                         rtSupported ? "RT miękkie (półcień)" : "RT - brak w karcie"});
    shadowMode_->setOnSelect([this, r](const std::string&) {
        const int idx = shadowMode_->selectedIdx();
        r->setRayTracedShadows(idx >= 1 && r->rayTracingSupported());
        if (idx >= 1) r->setRayTracedSoftShadows(idx == 2);
        shadowMode_->setSelected(shadowModeIndex(*r));
    });
    reflections_ = combo("rdbg_reflections", "Odbicia:",
                         {"mapa nieba (IBL)", rtSupported ? "RT (promień odbicia)" : "RT - brak w karcie"});
    reflections_->setOnSelect([this, r](const std::string&) {
        r->setRayTracedReflections(reflections_->selectedIdx() == 1 && r->rayTracingSupported());
        reflections_->setSelected(r->rayTracedReflections() ? 1 : 0);
    });

    // Podgląd danych: lista wszystkich RenderDebugView, wybór od razu przełącza obraz.
    auto* label = new GuiStaticText(w, "rdbg_view_label", 12, y + 6);
    label->setText("Podgląd:");
    view_ = new GuiComboBox(w, "rdbg_view", 150, y, 300);
    for (uint32_t i = 0; i < static_cast<uint32_t>(RenderDebugView::Count); ++i) {
        view_->addItem(renderDebugViewName(static_cast<RenderDebugView>(i)));
    }
    // Przez Engine: overdraw przebudowuje też potoki materiałów (teren).
    view_->setOnSelect([this](const std::string&) {
        engine_.setRenderDebugView(static_cast<RenderDebugView>(view_->selectedIdx()));
    });
    y += 40;
    constexpr int kColumnX[3] = {12, 120, 400};
    for (int i = 0; i < kReportLines; ++i) {
        std::array<GuiStaticText*, 3> line{};
        for (int c = 0; c < 3; ++c) {
            line[c] = new GuiStaticText(w, "rdbg_line" + std::to_string(i) + "_" + std::to_string(c), kColumnX[c],
                                        y + i * 22);
            line[c]->color_ = i < 2 ? std::array<float, 4>{1.0f, 0.9f, 0.6f, 1.0f}
                                    : std::array<float, 4>{0.85f, 0.9f, 1.0f, 1.0f};
        }
        lines_.push_back(line);
    }
    w->setVisible(false);
}

// Ptaszki <- bieżący stan renderera (zmienne ENGINE_* mogły coś wyłączyć przy starcie).
void RenderDebugWindow::sync() {
    Renderer* r = engine_.getRenderer();
    clusters_->setChecked(r->lightClustersEnabled());
    clusterHeat_->setChecked(r->lightClusterDebug());
    ao_->setChecked(r->ambientOcclusionEnabled());
    ibl_->setChecked(r->imageBasedLightingEnabled());
    skyAmbient_->setChecked(r->skyAmbient());
    fxaa_->setChecked(r->antialiasing());
    bloom_->setChecked(r->bloomEnabled());
    vrs_->setChecked(vk::coarseShadingWanted());
    shadows_->setChecked(r->shadowsEnabled());
    wireframe_->setChecked(engine_.getRenderer()->isWireframeEnabled());
    vsync_->setChecked(engine_.getRenderer()->presentMode() != PresentMode::Immediate);
    if (engine_.frameRateLimit() > 0) savedFpsLimit_ = engine_.frameRateLimit();
    fpsLimit_->setChecked(engine_.frameRateLimit() > 0);
    fpsLimit_->setText(savedFpsLimit_ > 0 ? "Limit FPS (" + std::to_string(savedFpsLimit_) + ")" : "Limit FPS (brak)");
    view_->setSelected(static_cast<int>(r->debugView()));
    quality_->setSelected(static_cast<int>(r->graphicsQuality()));
    for (int i = 0; i < 4; ++i) {
        if (kRenderScales[i] == r->qualityPreset().renderScale) renderScale_->setSelected(i);
    }
    lighting_->setSelected(r->rayTracedLighting() && r->rayTracingSupported() ? 1 : 0);
    shadowMode_->setSelected(shadowModeIndex(*r));
    reflections_->setSelected(r->rayTracedReflections() && r->rayTracingSupported() ? 1 : 0);
}

// Pokazanie okna włącza pomiar GPU (raz, potem zostaje) - bez niego raport byłby pusty - i kursor GUI
// (gra z kamerą na myszy go chowa); zamknięcie przywraca poprzedni stan kursora.
void RenderDebugWindow::toggle() {
    const bool show = !visible();
    if (show) {
        engine_.getRenderer()->enableGpuProfiling();
        sync();
        refreshTimer_ = 0.0f;
        cursorBefore_ = gui_.isCursorEnabled();
        gui_.enableCursor(true);
    } else {
        gui_.enableCursor(cursorBefore_);
    }
    window_->setVisible(show);
}

// Czy okno jest teraz na ekranie.
bool RenderDebugWindow::visible() const { return window_ && window_->isVisible(); }

// Liczy czas do następnego odświeżenia napisów; przy ukrytym oknie nic nie robi.
void RenderDebugWindow::update(float dt) {
    if (!visible()) return;
    refreshTimer_ -= dt;
    if (refreshTimer_ > 0.0f) return;
    refreshTimer_ = kRefreshSeconds;
    refreshReport();
}

// Liczba trójkątów czytelnie: do 10 tysięcy wprost, wyżej w tysiącach.
std::string RenderDebugWindow::formatCount(uint64_t count) {
    if (count < 10000) return std::to_string(count);
    return std::to_string(count / 1000) + " tys.";
}

// Wiersze raportu: FPS, czas całej klatki GPU, potem przebiegi od najdroższego (ms, overdraw, trójkąty).
void RenderDebugWindow::refreshReport() {
    const GpuProfileSnapshot profile = engine_.getRenderer()->gpuProfile();
    auto setLine = [this](int i, const std::string& a, const std::string& b, const std::string& c) {
        lines_[i][0]->setText(a);
        lines_[i][1]->setText(b);
        lines_[i][2]->setText(c);
    };
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.0f", engine_.getCurrentFPS());
    setLine(0, "FPS", buffer, "");
    std::vector<const GpuTiming*> passes;
    double frameMs = 0.0;
    for (const GpuTiming& t : profile.timings) {
        if (t.name == "klatka") frameMs = t.milliseconds;
        else passes.push_back(&t);
    }
    std::snprintf(buffer, sizeof(buffer), "%.2f ms", frameMs);
    setLine(1, "GPU", profile.enabled ? std::string("klatka ") + buffer : "pomiar niedostępny", "px x, trójkąty");
    std::sort(passes.begin(), passes.end(),
              [](const GpuTiming* a, const GpuTiming* b) { return a->milliseconds > b->milliseconds; });
    for (int i = 2; i < kReportLines; ++i) {
        const size_t index = static_cast<size_t>(i - 2);
        if (index >= passes.size()) {
            setLine(i, "", "", "");
            continue;
        }
        const GpuTiming& t = *passes[index];
        std::snprintf(buffer, sizeof(buffer), "%.2f ms", t.milliseconds);
        std::string stats;
        if (t.hasStatistics && t.fragmentsPerPixel > 0.0) {
            char px[32];
            std::snprintf(px, sizeof(px), "x%.1f", t.fragmentsPerPixel);
            stats = px;
            if (t.primitives > 0) stats += "  " + formatCount(t.primitives);
        }
        setLine(i, buffer, t.name, stats);
    }
}

} // namespace engine3d
