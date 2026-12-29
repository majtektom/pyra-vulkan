#include "feature/gui/gui.h"
#include "app/engine.h"
#include "platform/platform.h"
#include "render/renderer.h"
#include <algorithm>
#include <cmath>

namespace engine3d {

// Domyślny motyw kolorów GUI (jeden wspólny obiekt).
const GuiTheme& GuiTheme::defaults() {
    static const GuiTheme theme;
    return theme;
}

// --- GuiWidget ---
GuiWidget::GuiWidget(GuiWindow* parent) : parent_(parent) {
    if (parent_) parent_->addWidget(this);
}

GuiWidget::~GuiWidget() {
    if (parent_) parent_->removeWidget(this);
}

void GuiWidget::update(int, int, bool, bool, int) {}

const GuiTheme& GuiWidget::theme() const {
    return parent_ ? parent_->theme() : GuiTheme::defaults();
}

// --- GuiMgr ---
GuiMgr::~GuiMgr() {
    windowOrder_.clear();
    windows_.clear();
    // Zasoby GPU (pipeline, bufory, tekstura) muszą zniknąć przed zniszczeniem urządzenia.
    // Renderer niszczy feature'y po vkDeviceWaitIdle, więc nic ich już nie używa.
    if (renderer_) guiRenderer_.cleanup();
}

// Przygotowanie rysowania GUI (potok prostokątów i obrazków w GuiRenderer).
void GuiMgr::init(Renderer* renderer) {
    renderer_ = renderer;
    guiRenderer_.init(renderer_->context(),
                      renderer_->overlayColorFormat(), renderer_->depthFormat());   // nakładka - po tonemapowaniu
}

// Rysuje GUI zebrane w tej klatce: wierzchołki do bufora klatki, potem polecenia rysowania.
void GuiMgr::render(VkCommandBuffer cmd, uint32_t frameIndex, const RenderView&) {
    if (!isGuiReady()) return;
    guiRenderer_.build(frameIndex);
    guiRenderer_.recordDrawCommands(cmd, frameIndex);
}

// Nowe okno (nazwa musi być unikalna - inaczej nullptr); okno dodane później leży wyżej.
GuiWindow* GuiMgr::addWindow(const std::string& name, int x, int y, int w, int h) {
    if (windows_.count(name)) return nullptr;
    auto win = std::make_unique<GuiWindow>(name, x, y, w, h);
    GuiWindow* ptr = win.get();
    ptr->setTheme(&theme_);
    windows_[name] = std::move(win);
    windowOrder_.push_back(ptr);
    return ptr;
}

// Okno po nazwie; nullptr - nie ma.
GuiWindow* GuiMgr::getWindow(const std::string& name) {
    auto it = windows_.find(name);
    return it != windows_.end() ? it->second.get() : nullptr;
}

// Aktywuje okno (na wierzch): pozostałe tracą aktywność i zamykają rozwinięte listy.
void GuiMgr::setActive(const std::string& name) {
    for (auto& [k, w] : windows_) {
        if (k != name) {
            w->setActive(false);
            w->closeWidgets();
        }
    }
    auto* win = getWindow(name);
    if (win) {
        win->setActive(true);
        win->setVisible(true);
        activeWindow_ = win;
        auto it = std::find(windowOrder_.begin(), windowOrder_.end(), win);
        if (it != windowOrder_.end()) {
            windowOrder_.erase(it);
            windowOrder_.push_back(win);
        }
    }
}

// Obsługa wejścia GUI w klatce: kliknięcie trafia do najwyższego okna pod kursorem (przeciąganie, widgety), stan
// "kursor nad GUI" mówi grze, żeby nie traktowała kliknięcia jako rozkazu w świecie.
void GuiMgr::update(const InputSnapshot& snap, Platform& platform, float screenW, float screenH) {
    screenW_ = screenW;
    screenH_ = screenH;

    mouseX_ = snap.mouseX;
    mouseY_ = snap.mouseY;
    bool leftDown = snap.mouseButtons[0];
    const bool leftClick = leftDown && !leftWasDown_;
    const bool leftUp = !leftDown && leftWasDown_;
    leftWasDown_ = leftDown;

    hoveredWindow_ = nullptr;

    platform.setGrabOnClick(!cursorEnabled_ || cursorMode_ == CursorMode::Custom);
    platform.setGuiCursorVisible(cursorEnabled_);
    padCursor_ = snap.padCursor;
    platform.showSystemCursor(!(cursorEnabled_ && padCursor_));
    if (cursorEnabled_)
        platform.grabPointer(cursorMode_ == CursorMode::Custom);

    if (!cursorEnabled_) return;

    // 1. Znajdź najwyższe widoczne okno pod kursem myszy
    GuiWindow* hoveredWindow = nullptr;
    // Najpierw sprawdź, czy kursor jest wewnątrz otwartego widgetu (np. rozwijanej listy comboboxa)
    for (auto it = windowOrder_.rbegin(); it != windowOrder_.rend(); ++it) {
        GuiWindow* w = *it;
        if (!w->isVisible()) continue;
        if (w->isPointInOpenWidget(mouseX_, mouseY_)) {
            hoveredWindow = w;
            break;
        }
    }
    // Jeśli nie znaleziono otwartego widgetu pod myszką, sprawdź normalne granice okna
    if (!hoveredWindow) {
        for (auto it = windowOrder_.rbegin(); it != windowOrder_.rend(); ++it) {
            GuiWindow* w = *it;
            if (!w->isVisible()) continue;
            if (mouseX_ >= w->x() - 4 && mouseX_ <= w->x() + w->width() + 4 &&
                mouseY_ >= w->y() - kTitleBarH && mouseY_ <= w->y() + w->height() + 4) {
                hoveredWindow = w;
                break;
            }
        }
    }

    hoveredWindow_ = hoveredWindow;

    // 2. Aktywuj okno po kliknięciu w nie
    if (leftClick && hoveredWindow) {
        setActive(hoveredWindow->name());
    }

    // 3. Aktualizuj aktywne okno (dragowanie / zmiana rozmiaru)
    if (activeWindow_ && activeWindow_->isVisible()) {
        activeWindow_->handleMouse(mouseX_, mouseY_, leftClick, leftUp);
    }

    // 4. Aktualizuj widgety tylko dla aktywnego lub najechanego okna
    if (leftDown) {
        if (activeWindow_ && activeWindow_->isVisible()) {
            activeWindow_->updateWidgets(mouseX_ - activeWindow_->x(), mouseY_ - activeWindow_->y(), leftClick, leftDown, snap.mouseWheel);
        }
    } else {
        if (hoveredWindow) {
            hoveredWindow->updateWidgets(mouseX_ - hoveredWindow->x(), mouseY_ - hoveredWindow->y(), leftClick, leftDown, snap.mouseWheel);
        }
    }
}

// Prostokąt HUD w pikselach ekranu (tryb immediate - dodawany co klatkę); depth: mniejsza = bliżej.
void GuiMgr::addOverlayRect(float x, float y, float w, float h, std::array<float, 4> color, float depth) {
    if (w <= 0.0f || h <= 0.0f) return;
    overlayRects_.push_back({x, y, w, h, color, depth});
}

void GuiMgr::addOverlayImage(int id, float x, float y, float w, float h, float depth, std::array<float, 4> tint) {
    if (id < 0 || w <= 0.0f || h <= 0.0f) return;
    overlayImages_.push_back({id, x, y, w, h, depth, tint});
}

void GuiMgr::addOverlayFrame(float x, float y, float w, float h, float t, std::array<float, 4> color, float depth) {
    addOverlayRect(x, y, w, t, color, depth);
    addOverlayRect(x, y + h - t, w, t, color, depth);
    addOverlayRect(x, y + t, t, h - 2.0f * t, color, depth);
    addOverlayRect(x + w - t, y + t, t, h - 2.0f * t, color, depth);
}

void GuiMgr::addOverlayLine(float x0, float y0, float x1, float y1, float t, std::array<float, 4> color, float depth) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.5f || len > 4000.0f) return;
    const float step = std::max(2.0f, t);
    const int n = std::min(800, static_cast<int>(len / step) + 1);
    for (int i = 0; i <= n; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(n);
        addOverlayRect(x0 + dx * k - t * 0.5f, y0 + dy * k - t * 0.5f, t, t, color, depth);
    }
}

void GuiMgr::addOverlayBar(float x, float y, float w, float h, float frac, std::array<float, 4> fill, float depth) {
    frac = frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac);
    addOverlayRect(x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f, {0.0f, 0.0f, 0.0f, 0.75f}, depth + 0.001f);
    addOverlayRect(x, y, w * frac, h, fill, depth);
}

void GuiMgr::addOverlayText(const std::string& text, float x, float y, float scale, std::array<float, 4> color, float depth) {
    if (textFn_) textFn_(text, x, y, scale, color, depth);
}

void GuiMgr::addOverlayTextCentered(const std::string& text, float cx, float y, float scale, std::array<float, 4> color,
                                    float depth) {
    addOverlayText(text, cx - measureText(text, scale) * 0.5f, y, scale, color, depth);
}

// Podłącza GUI do napisów silnika (Engine::setTextLabel / measureText / fontHeight).
void GuiMgr::useEngineText(Engine& engine) {
    textFn_ = [&engine](const std::string& text, float x, float y, float scale, std::array<float, 4> color, float z) {
        engine.setTextLabel(text, x, y, scale, color, z);
    };
    measureFn_ = [&engine](const std::string& text, float scale) { return engine.measureText(text, scale); };
    fontHeightFn_ = [&engine] { return engine.fontHeight(); };
}

float GuiMgr::fontHeight() const {
    const float height = fontHeightFn_ ? fontHeightFn_() : 0.0f;
    return height > 0.0f ? height : kGuiFontHeight;
}

// Szerokość napisu w pikselach (funkcja czcionki z gry; bez niej - przybliżenie 22 px na znak).
float GuiMgr::measureText(const std::string& text, float scale) const {
    if (measureFn_) return measureFn_(text, scale);
    return static_cast<float>(text.size()) * 22.0f * scale;   // przybliżenie bez czcionki
}

// Składa geometrię GUI klatki: prostokąty i obrazki HUD (przeliczone z pikseli na -1..1), okna od najniższego, kursor.
void GuiMgr::renderGui() {
    // Prostokąty HUD (pod oknami)
    for (const auto& r : overlayRects_) {
        const float nx = (r.x / screenW_) * 2.0f - 1.0f;
        const float ny = (r.y / screenH_) * 2.0f - 1.0f;
        guiRenderer_.addRect(nx, ny, (r.w / screenW_) * 2.0f, (r.h / screenH_) * 2.0f, r.color, r.depth);
    }
    overlayRects_.clear();
    for (const auto& im : overlayImages_) {
        guiRenderer_.addImageTinted(im.id, (im.x / screenW_) * 2.0f - 1.0f, (im.y / screenH_) * 2.0f - 1.0f,
                                    (im.w / screenW_) * 2.0f, (im.h / screenH_) * 2.0f, im.depth, im.tint);
    }
    overlayImages_.clear();

    for (size_t i = 0; i < windowOrder_.size(); ++i) {
        auto* w = windowOrder_[i];
        if (!w->isVisible()) continue;

        float windowZ = 0.9f - (float)i / (float)std::max((size_t)1, windowOrder_.size()) * 0.8f;
        guiRenderer_.setDepth(windowZ);

        // Gra może mieć większą czcionkę niż ta, dla której podane są skale widgetów - napisy zostają tej samej wielkości.
        const float fontScale = kGuiFontHeight / fontHeight();
        auto wrappedTextFn = [this, fontScale](const std::string& text, float x, float y, float scale, std::array<float,4> color) {
            float textZ = guiRenderer_.getDepth() - 0.002f;
            if (this->textFn_) this->textFn_(text, x, y, scale * fontScale, color, textZ);
        };

        w->render(guiRenderer_, wrappedTextFn, screenW_, screenH_);
    }
    // Kursor rysujemy na wierzchu
    guiRenderer_.setDepth(0.01f);
    drawCursor();
}

// Własny kursor (krzyżyk), gdy gra wybrała CursorMode::Custom albo gdy kursor prowadzi gałka pada.
void GuiMgr::drawCursor() {
    if (!cursorEnabled_ || (cursorMode_ != CursorMode::Custom && !padCursor_)) return;
    int mx = mouseX_, my = mouseY_;
    guiRenderer_.addRectPx(mx - 2, my - 2, 5, 5, {1, 1, 1, 1}, screenW_, screenH_);
    guiRenderer_.addRectPx(mx, my - 10, 1, 20, {1, 1, 1, 0.5f}, screenW_, screenH_);
    guiRenderer_.addRectPx(mx - 10, my, 20, 1, {1, 1, 1, 0.5f}, screenW_, screenH_);
}

void GuiMgr::build(uint32_t frameIndex) {
    guiRenderer_.build(frameIndex);
}

// --- GuiWindow ---
GuiWindow::GuiWindow(const std::string& name, int x, int y, int w, int h)
    : name_(name), x_(x), y_(y), w_(w), h_(h) {}

GuiWindow::~GuiWindow() = default;

// Dodaje widget do okna (bez duplikatów).
void GuiWindow::addWidget(GuiWidget* w) {
    if (!w) return;
    auto it = std::find(widgets_.begin(), widgets_.end(), w);
    if (it == widgets_.end()) widgets_.push_back(w);
}

// Usuwa widget z listy okna (sam obiekt należy do wołającego).
void GuiWindow::removeWidget(GuiWidget* w) {
    auto it = std::find(widgets_.begin(), widgets_.end(), w);
    if (it != widgets_.end()) widgets_.erase(it);
}

// Rysuje okno: ramkę i pasek tytułu (jeśli widoczne), tło, potem widgety - rozwinięta lista na końcu i wyżej, żeby
// przykrywała inne widgety.
void GuiWindow::render(GuiRenderer& r, TextDrawFn textFn, float sw, float sh) const {
    const GuiTheme& t = theme();
    float baseZ = r.getDepth();

    if (chromeVisible_) {
        r.setDepth(baseZ);
        float titleH = (float)kTitleBarH;
        r.addRectPx(x_ - 4, y_, w_ + 8, h_ + 4, t.windowBorder, sw, sh);
        r.addRectPx(x_ - 4, y_ - (int)titleH, w_ + 8, (int)titleH, t.windowTitle, sw, sh);
        r.addRectPx(x_, y_, w_, h_, t.windowBg, sw, sh);
        if (backgroundImage_ >= 0) {
            const float nx = (float(x_) / sw) * 2.0f - 1.0f;
            const float ny = (float(y_) / sh) * 2.0f - 1.0f;
            r.addImageTinted(backgroundImage_, nx, ny, (float(w_) / sw) * 2.0f, (float(h_) / sh) * 2.0f, baseZ,
                             backgroundTint_);
        }
        textFn(name_, float(x_ + 5), guiCenteredBaseline(float(y_) - titleH, titleH, 0.7f), 0.7f, t.titleText);
    }

    // Draw normal widgets at a slightly closer depth
    r.setDepth(baseZ - 0.005f);
    GuiWidget* openWidget = nullptr;
    for (auto* w : widgets_) {
        if (!w->isVisible()) continue;
        if (w->isOpen()) {
            openWidget = w;
        } else {
            w->draw(r, textFn, x_, y_, sw, sh);
        }
    }
    if (openWidget) {
        // Otwarta lista (ComboBox) jeszcze bliżej - żeby była na wierzchu
        r.setDepth(baseZ - 0.010f);
        openWidget->draw(r, textFn, x_, y_, sw, sh);
    }

    // Restore base depth
    r.setDepth(baseZ);
}

// Przeciąganie okna za pasek tytułu i zmiana wysokości za dolną krawędź. Zaczyna je tylko wciśnięcie przycisku nad oknem -
// najechanie z przyciskiem wciśniętym gdzie indziej (np. przy obracaniu kamery) okna nie łapie.
void GuiWindow::handleMouse(int mx, int my, bool leftClick, bool leftUp) {
    if (leftClick && chromeVisible_) {
        // Sprawdź pasek tytułu (przeciąganie)
        if (mx >= x_ && mx <= x_ + w_ && my >= y_ - kTitleBarH && my <= y_) {
            dragging_ = true;
            dragOffX_ = mx - x_;
            dragOffY_ = my - y_;
        }
        // Sprawdź dolną krawędź (zmiana rozmiaru)
        if (mx >= x_ && mx <= x_ + w_ && my >= y_ + h_ && my <= y_ + h_ + 12) {
            resizing_ = true;
        }
    }

    if (dragging_) {
        x_ = mx - dragOffX_;
        y_ = my - dragOffY_;
    }
    if (resizing_) {
        h_ = std::max(50, my - y_);
    }

    if (leftUp) { dragging_ = false; resizing_ = false; }
}

// Wejście dla widgetów: gdy jakaś lista jest rozwinięta, tylko ona dostaje kliknięcia (inaczej klik w jej pozycję
// trafiłby też w widget pod spodem). Współrzędne myszy względem okna.
void GuiWindow::updateWidgets(int mx, int my, bool leftClicked, bool leftDown, int wheelDelta) {
    // Klik w rozwiniętą listę ją zwija, ale przycisk myszy jest jeszcze wciśnięty - bez czekania na puszczenie złapałby
    // go suwak leżący pod listą.
    if (listTookPress_ && leftDown) return;
    listTookPress_ = false;

    GuiWidget* openWidget = nullptr;
    for (auto* w : widgets_) {
        if (w->isVisible() && w->isOpen()) {
            openWidget = w;
            break;
        }
    }

    if (openWidget) {
        openWidget->update(mx, my, leftClicked, leftDown, wheelDelta);
        if (leftClicked) {
            listTookPress_ = true;
            return;
        }
        if (openWidget->isInside(mx, my)) {
            return;
        }
    }

    for (auto* w : widgets_) {
        if (w == openWidget || !w->isVisible()) continue;
        w->update(mx, my, leftClicked, leftDown, wheelDelta);
    }
}

// Czy punkt ekranu leży w rozwiniętej liście okna (wystaje poza okno - też "kursor nad GUI").
bool GuiWindow::isPointInOpenWidget(int gx, int gy) const {
    for (auto* w : widgets_) {
        if (w->isVisible() && w->isOpen()) {
            if (w->isInside(gx - x_, gy - y_)) {
                return true;
            }
        }
    }
    return false;
}

// Zwija wszystkie rozwinięte listy okna.
void GuiWindow::closeWidgets() {
    for (auto* w : widgets_) {
        w->close();
    }
}

} // namespace engine3d
