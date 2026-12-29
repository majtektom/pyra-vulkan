#pragma once

#include "feature/gui/gui_renderer.h"
#include "core/math.h"
#include "core/types.h"
#include "render/render_feature.h"
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <memory>

namespace engine3d {

class Engine;
class Platform;
class Renderer;
struct InputSnapshot;

using TextDrawFn = std::function<void(const std::string& text, float x, float y, float scale, std::array<float,4> color)>;
using EngineTextDrawFn = std::function<void(const std::string& text, float x, float y, float scale, std::array<float,4> color, float z)>;
using TextMeasureFn = std::function<float(const std::string& text, float scale)>;

static constexpr int kTitleBarH = 25;

// Położenie napisów w widgetach. Funkcja rysująca tekst dostaje LINIĘ BAZOWĄ (litery stoją na niej), a widgety mają
// prostokąty liczone od lewego górnego rogu - przelicza to guiLetterHeight / guiCenteredBaseline.
// Skale w widgetach są podane dla czcionki o tej wysokości; GuiMgr przelicza je na czcionkę wczytaną przez grę.
static constexpr float kGuiFontHeight = 28.0f;
static constexpr float kLetterHeightRatio = 0.7f;   // wysokość wielkiej litery / wysokość czcionki

// Wysokość wielkich liter napisu w widgecie [px].
constexpr float guiLetterHeight(float scale) { return kGuiFontHeight * kLetterHeightRatio * scale; }
// Linia bazowa napisu wyśrodkowanego w pionie w polu od top o wysokości height.
constexpr float guiCenteredBaseline(float top, float height, float scale) { return top + (height + guiLetterHeight(scale)) * 0.5f; }

/**
 * @brief Wspólny motyw GUI - jedno miejsce na kolory i wymiary wszystkich widgetów.
 *
 * Dzięki temu okna, przyciski, listy i pola wyboru wyglądają spójnie, a gra może podmienić
 * całą paletę jednym wywołaniem GuiMgr::setTheme (np. na złoto-brązową, jak HUD Osadników).
 */
struct GuiTheme {
    std::array<float, 4> windowBorder{0.62f, 0.50f, 0.27f, 0.95f};
    std::array<float, 4> windowTitle{0.20f, 0.15f, 0.09f, 0.96f};
    std::array<float, 4> windowBg{0.09f, 0.075f, 0.055f, 0.94f};
    std::array<float, 4> titleText{1.0f, 0.88f, 0.55f, 1.0f};

    std::array<float, 4> controlBorder{0.45f, 0.36f, 0.20f, 1.0f};
    std::array<float, 4> controlBg{0.18f, 0.145f, 0.10f, 0.95f};
    std::array<float, 4> controlHover{0.32f, 0.26f, 0.16f, 0.98f};
    std::array<float, 4> controlActive{0.48f, 0.37f, 0.18f, 1.0f};

    std::array<float, 4> accent{1.0f, 0.85f, 0.45f, 1.0f};
    std::array<float, 4> text{0.94f, 0.92f, 0.86f, 1.0f};
    std::array<float, 4> textDim{0.72f, 0.70f, 0.64f, 1.0f};

    std::array<float, 4> checkMark{1.0f, 0.85f, 0.45f, 1.0f};
    std::array<float, 4> trackBg{0.06f, 0.05f, 0.04f, 0.90f};
    std::array<float, 4> listSelection{0.26f, 0.21f, 0.12f, 0.98f};
    std::array<float, 4> listHover{0.20f, 0.16f, 0.10f, 0.98f};
    std::array<float, 4> scrollThumb{0.75f, 0.65f, 0.40f, 1.0f};

    int controlHeight = 25;   // wysokość przycisku / combo boxa
    int border = 2;           // grubość obramowania kontrolek

    static const GuiTheme& defaults();
};

struct GuiMsg {
    void* element = nullptr;
    enum { CLICK, STRING, BOOL, REAL } type = CLICK;
    std::string text;
    bool flag = false;
    float value = 0.0f;
};

class GuiWindow;

class GuiWidget {
public:
    explicit GuiWidget(GuiWindow* parent);
    virtual ~GuiWidget();

    virtual void update(int mx, int my, bool leftClicked, bool leftDown, int wheelDelta);
    virtual void draw(GuiRenderer& r, TextDrawFn textFn, int winX, int winY, float sw, float sh) const = 0;
    virtual bool isInside(int mx, int my) const { return false; }
    virtual bool isOpen() const { return false; }
    virtual void close() {}

    // Ukryty widget nie jest rysowany ani obsługiwany (np. akcje niepasujące do budynku).
    void setVisible(bool visible) { visible_ = visible; if (!visible) close(); }
    [[nodiscard]] bool isVisible() const { return visible_; }

protected:
    // Motyw okna, do którego należy widget (wygodne w draw/update).
    [[nodiscard]] const GuiTheme& theme() const;

    GuiWindow* parent_;
    bool visible_ = true;
};

class GuiMgr : public IRenderFeature {
public:
    enum class CursorMode { System, Custom };

    GuiMgr() = default;
    ~GuiMgr();

    void init(Renderer* renderer) override;
    void render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView& view) override;
    bool isActive() const override { return guiRenderer_.isReady() && textFn_ != nullptr; }
    const std::string& getName() const override { static std::string name = "GuiMgr"; return name; }
    Stage getStage() const override { return Stage::Overlay; }

    // Napisy GUI czcionką silnika: rysowanie, pomiar szerokości i wysokość czcionki. Wystarczy w każdej grze.
    void useEngineText(Engine& engine);
    // Szerokość napisu w pikselach (bez useEngineText - przybliżenie).
    [[nodiscard]] float measureText(const std::string& text, float scale) const;
    // Wysokość wielkich liter napisu HUD [px]: górna krawędź liter + letterHeight = linia bazowa dla addOverlayText.
    [[nodiscard]] float letterHeight(float scale) const { return fontHeight() * kLetterHeightRatio * scale; }

    GuiWindow* addWindow(const std::string& name, int x, int y, int w, int h);
    GuiWindow* getWindow(const std::string& name);

    void setActive(const std::string& name);
    void update(const InputSnapshot& input, Platform& platform, float screenW, float screenH);

    void enableCursor(bool enabled) { cursorEnabled_ = enabled; }
    [[nodiscard]] bool isCursorEnabled() const { return cursorEnabled_; }
    [[nodiscard]] int mouseX() const { return mouseX_; }
    [[nodiscard]] int mouseY() const { return mouseY_; }

    void setCursorMode(CursorMode mode) { cursorMode_ = mode; }

    // Wspólny wygląd wszystkich okien i widgetów (jedno miejsce na paletę GUI).
    void setTheme(const GuiTheme& theme) { theme_ = theme; }
    [[nodiscard]] const GuiTheme& theme() const { return theme_; }

    void renderGui();
    void build(uint32_t frameIndex);

    /**
     * @brief Natychmiastowe (immediate-mode) prostokąty HUD w pikselach ekranu.
     *
     * Rysowane pod oknami GUI w najbliższym wywołaniu renderGui(), potem kasowane.
     * Służą do pasków życia, ramki zaznaczenia, minimapy, paneli HUD itp.
     * Domyślna głębokość 0.95 (okna leżą w zakresie 0.1..0.9, mniejsza = bliżej).
     */
    // Obrazek w nakładce HUD (np. minimapa): createImage raz, updateImage gdy treść się zmieni (dane RGBA 8 bit,
    // width * height * 4 bajty), addOverlayImage co klatkę - jedna tekstura zamiast tysięcy prostokątów.
    int createImage(uint32_t width, uint32_t height) { return guiRenderer_.createImage(width, height); }
    void updateImage(int id, const std::vector<uint8_t>& rgba) { guiRenderer_.updateImage(id, rgba); }
    // Obrazek HUD; tint (RGB + alfa) pozwala przyciemnić/zabarwić teksturę.
    void addOverlayImage(int id, float x, float y, float w, float h, float depth,
                         std::array<float, 4> tint = {1.0f, 1.0f, 1.0f, 1.0f});
    void preRender(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) override { guiRenderer_.uploadImages(frameIndex); (void)cmd; }
    void addOverlayRect(float x, float y, float w, float h, std::array<float, 4> color, float depth = 0.95f);
    // Ramka (obrys) prostokąta o grubości thickness.
    void addOverlayFrame(float x, float y, float w, float h, float thickness, std::array<float, 4> color, float depth = 0.95f);
    // Linia (z małych kwadratów - GUI rysuje tylko prostokąty): ścieżki, podglądy tras, wskaźniki.
    void addOverlayLine(float x0, float y0, float x1, float y1, float thickness, std::array<float, 4> color, float depth = 0.949f);
    // Pasek postępu / życia: czarne tło + wypełnienie proporcjonalne do frac (0..1).
    void addOverlayBar(float x, float y, float w, float h, float frac, std::array<float, 4> fill, float depth = 0.95f);
    // Napis HUD (y = linia bazowa tekstu). Wymaga useEngineText.
    void addOverlayText(const std::string& text, float x, float y, float scale, std::array<float, 4> color, float depth = 0.93f);
    // Napis wyśrodkowany względem cx.
    void addOverlayTextCentered(const std::string& text, float cx, float y, float scale, std::array<float, 4> color,
                                float depth = 0.93f);

    // Czy kursor znajduje się nad widocznym oknem GUI (do blokowania kliknięć w świat gry).
    [[nodiscard]] bool isPointerOverGui() const { return hoveredWindow_ != nullptr; }
    [[nodiscard]] float screenWidth() const { return screenW_; }
    [[nodiscard]] float screenHeight() const { return screenH_; }
    [[nodiscard]] bool isGuiReady() const { return guiRenderer_.isReady() && textFn_ != nullptr; }

private:
    void drawCursor();
    // Wysokość wczytanej czcionki; bez niej - ta, dla której podane są skale widgetów.
    [[nodiscard]] float fontHeight() const;

    std::map<std::string, std::unique_ptr<GuiWindow>> windows_;
    std::vector<GuiWindow*> windowOrder_;
    GuiWindow* activeWindow_ = nullptr;
    GuiWindow* hoveredWindow_ = nullptr;
    struct OverlayRect {
        float x, y, w, h;
        std::array<float, 4> color;
        float depth;
    };
    std::vector<OverlayRect> overlayRects_;
    struct OverlayImage {
        int id;
        float x, y, w, h, depth;
        std::array<float, 4> tint;
    };
    std::vector<OverlayImage> overlayImages_;
    int mouseX_ = 0, mouseY_ = 0;
    bool leftWasDown_ = false;   // lewy przycisk w poprzedniej klatce
    bool cursorEnabled_ = true;
    bool padCursor_ = false;     // kursor prowadzi gałka pada (rysujemy go sami, systemowy stoi w miejscu)
    CursorMode cursorMode_ = CursorMode::Custom;

    GuiRenderer guiRenderer_;
    GuiTheme theme_;
    EngineTextDrawFn textFn_;
    TextMeasureFn measureFn_;
    std::function<float()> fontHeightFn_;   // pytana co klatkę - gra może wczytać czcionkę po utworzeniu GUI
    float screenW_ = 1024.0f, screenH_ = 768.0f;
    Renderer* renderer_ = nullptr;
};

class GuiWindow {
public:
    GuiWindow(const std::string& name, int x, int y, int w, int h);
    ~GuiWindow();

    const std::string& name() const { return name_; }
    bool isVisible() const { return visible_; }
    void setVisible(bool v) { visible_ = v; }
    bool isActive() const { return active_; }
    void setActive(bool a) { active_ = a; }

    // Każde okno ma tytuł i prostokątne tło, chyba że ukryte przez setChromeVisible(false)
    int x() const { return x_; } int y() const { return y_; }
    int width() const { return w_; } int height() const { return h_; }
    void setPosition(int x, int y) { x_ = x; y_ = y; }
    void setSize(int w, int h) { w_ = w; h_ = h; }

    void setChromeVisible(bool v) { chromeVisible_ = v; }
    [[nodiscard]] bool isChromeVisible() const { return chromeVisible_; }

    // Tekstura tła okna (id z GuiMgr::createImage) - pozwala "okleić" okno grafiką.
    // tint: RGB przyciemnia/zabarwia, alfa = przezroczystość (1 = pełna).
    void setBackgroundImage(int id, std::array<float, 4> tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        backgroundImage_ = id;
        backgroundTint_ = tint;
    }
    void clearBackgroundImage() { backgroundImage_ = -1; }
    [[nodiscard]] int backgroundImage() const { return backgroundImage_; }

    [[nodiscard]] const GuiTheme& theme() const { return theme_ ? *theme_ : GuiTheme::defaults(); }
    void setTheme(const GuiTheme* theme) { theme_ = theme; }

    void addWidget(GuiWidget* w);
    void removeWidget(GuiWidget* w);
    void render(GuiRenderer& r, TextDrawFn textFn, float sw, float sh) const;
    void updateWidgets(int mx, int my, bool leftClicked, bool leftDown, int wheelDelta);
    // Przeciąganie i zmiana wysokości okna; leftClick - przycisk wciśnięty w tej klatce, leftUp - puszczony.
    void handleMouse(int mx, int my, bool leftClick, bool leftUp);
    bool isPointInOpenWidget(int gx, int gy) const;
    void closeWidgets();

     // Callback dla kliknięć w przycisk zamknięcia itp
    std::function<void(GuiMsg)> onMessage;

private:
    friend class GuiMgr;

    std::string name_;
    int x_, y_, w_, h_;
    bool visible_ = true, active_ = false;
    bool chromeVisible_ = true;
    bool dragging_ = false, resizing_ = false;
    int dragOffX_ = 0, dragOffY_ = 0;
    int backgroundImage_ = -1;
    std::array<float, 4> backgroundTint_{1.0f, 1.0f, 1.0f, 1.0f};
    const GuiTheme* theme_ = nullptr;
    std::vector<GuiWidget*> widgets_;
    bool listTookPress_ = false;   // wciśnięcie myszy zabrała rozwinięta lista (do puszczenia przycisku)

    static constexpr int kBorderW = 4;
};

} // namespace engine3d
