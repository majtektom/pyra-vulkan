// Testy GUI i czcionki bez okna i GPU: przeciąganie okna myszą, przebudowa atlasu znaków, położenie napisów w widgetach.
#include <array>
#include <cmath>
#include <cstdio>
#include <set>

#include <SDL3_ttf/SDL_ttf.h>

#include "feature/font/font_atlas_loader.h"
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"
#include "feature/gui/gui_combo_box.h"
#include "feature/gui/gui_static_text.h"

using namespace engine3d;

namespace {

int failures = 0;

// Wynik sprawdzenia - przy błędzie wypisuje opis i liczy błędy.
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "[ OK ]" : "[BŁĄD]", what);
    if (!ok) ++failures;
}

// Okno rusza tylko od wciśnięcia przycisku na pasku tytułu, nie od najechania z przyciskiem już wciśniętym.
void windowDragTest() {
    GuiWindow window("Test", 100, 100, 200, 150);
    window.handleMouse(150, 95, false, false);   // przycisk wciśnięty wcześniej, poza oknem
    window.handleMouse(300, 300, false, false);
    check(window.x() == 100 && window.y() == 100 && window.height() == 150, "najechanie na pasek tytułu nie łapie okna");
    window.handleMouse(150, 255, false, false);
    window.handleMouse(150, 400, false, false);
    check(window.height() == 150, "najechanie na dolną krawędź nie zmienia rozmiaru");
    window.handleMouse(150, 95, true, false);
    window.handleMouse(170, 125, false, false);
    check(window.x() == 120 && window.y() == 130, "przeciąganie za pasek tytułu");
    window.handleMouse(170, 125, false, true);
    window.handleMouse(500, 500, false, false);
    check(window.x() == 120 && window.y() == 130, "puszczenie przycisku kończy przeciąganie");
}

// Znak spoza atlasu dochodzi do starych, zamiast je zastąpić.
void atlasRebuildTest() {
    const FontAsset font{"test", "assets/fonts/LiberationSerif-Regular.ttf", 16};
    const FontAtlasData start = FontAtlasLoader::load(font, {});
    check(FontAtlasLoader::codepointsForRebuild(start, {'A', 'b', '\n'}).empty(), "znaki z atlasu i koniec linii: bez przebudowy");
    const FontAtlasData rebuilt = FontAtlasLoader::load(font, FontAtlasLoader::codepointsForRebuild(start, {'A', 0x20AC}));
    bool kept = true;
    for (const auto& [codepoint, glyph] : start.glyphs) kept = kept && rebuilt.glyphs.contains(codepoint);
    check(kept && rebuilt.glyphs.contains(0x20AC) && rebuilt.glyphs.size() == start.glyphs.size() + 1, "nowy znak dochodzi do starych");
}

// Górna i dolna krawędź liter pierwszego napisu, który rysuje widget w oknie od (100, 200).
struct LetterSpan {
    float top = 0.0f, bottom = 0.0f;
};
LetterSpan lettersOf(const GuiWidget& widget) {
    GuiRenderer renderer;   // bez karty: tylko zbiera wierzchołki
    LetterSpan span;
    bool first = true;
    widget.draw(renderer, [&](const std::string&, float, float y, float scale, std::array<float, 4>) {
        if (first) span = {y - guiLetterHeight(scale), y};
        first = false;
    }, 100, 200, 1440.0f, 900.0f);
    return span;
}

// Litery mieszczą się w prostokącie widgetu, a etykieta zaczyna się w swoim lewym górnym rogu (nie na belce okna).
void textPlacementTest() {
    GuiWindow window("Test", 100, 200, 300, 300);
    auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    auto* label = new GuiStaticText(&window, "etykieta", 10, 5);
    check(near(lettersOf(*label).top, 205.0f), "etykieta: y to górna krawędź liter");
    label->scale_ = 1.0f;
    check(near(lettersOf(*label).top, 205.0f), "etykieta: większy napis zaczyna się w tym samym miejscu");

    auto centered = [&](const GuiWidget& widget, float top, float height) {
        const LetterSpan s = lettersOf(widget);
        return s.top >= top && s.bottom <= top + height && near(s.top - top, top + height - s.bottom);
    };
    check(centered(*new GuiButton(&window, "przycisk", 10, 50, 100, 30), 250.0f, 30.0f), "przycisk: napis na środku");
    auto* combo = new GuiComboBox(&window, "lista", 10, 100, 100);
    combo->addItem("pozycja");
    check(centered(*combo, 300.0f, static_cast<float>(combo->h())), "lista rozwijana: napis na środku");
}

} // namespace

// Testy GUI i czcionki; uruchamiać z katalogu głównego repo (assets/fonts).
int main() {
    if (!TTF_Init()) {
        std::printf("[BŁĄD] TTF_Init: %s\n", SDL_GetError());
        return 1;
    }
    windowDragTest();
    atlasRebuildTest();
    textPlacementTest();
    TTF_Quit();
    std::printf("gui_text_tests: błędów %d\n", failures);
    return failures == 0 ? 0 : 1;
}
