# GUI i HUD

Pliki: `engine/feature/gui/*`.

GUI jest zrobione „od zera” na prostokątach i tekstie — bez ImGui, bez HTML.
To celowo: widać cały mechanizm (okna, widgety, kolejność, rysowanie).
Rysowanie idzie jednym potokiem 2D w nakładce (`Stage::Overlay`).

---

## Najważniejsze struktury GUI

| Struktura | Co to jest | Rola |
|---|---|---|
| `GuiMgr` | Menedżer GUI i `IRenderFeature` | Okna, HUD, kursor, obrazy, wejście myszy |
| `GuiWindow` | Okno GUI | Pozycja, belka, przeciąganie, lista widgetów |
| `GuiWidget` | Bazowy widget | `update/draw`, `isInside`, `isOpen` |
| `GuiButton`, `GuiCheckBox`, `GuiComboBox`, `GuiListBox`, `GuiMemo`, `GuiScrollBar`, `GuiStaticText`, `GuiTrackBar`, `GuiInputText` | Konkretne widgety | Callbacki i rysowanie w oknie |
| `GuiImage` | Obrazek/tekstura w oknie | Wycinek UV, tint, `createImage` |
| `GuiTabs` | Pasek zakładek | Wybór zakładki przez kliknięcie, `setOnChange(int)` |
| `GuiGraph` | Wykres liniowy | Serie liczb, oś Y, legenda; bez wiedzy o grze |
| `GuiTheme` | Wspólna paleta GUI | Kolory i grubości wszystkich kontrolek |
| `GuiMsg` | Komunikat z okna | `CLICK/STRING/BOOL/REAL` |
| `GuiRenderer` | Renderer 2D | Prostokąty, tekst, obrazki w jednym potoku |
| `GuiVertex` | `using GuiVertex = OverlayVertex` (`render/overlay_vertex.h`) | Pozycja NDC, UV, kolor; wspólny format z tekstem |
| `GuiToolbar` / `GuiCard` | Pasek ikon i karta informacji | Pasek budowy, tooltipy, skróty |
| `PixelIcon` | Ikona pixel-art z tekstu | Rysowana prostokątami HUD |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

## Architektura

```plantuml
@startuml
title Warstwy GUI
package "Dane / logika" {
  [GuiMgr] as Mgr
  [GuiWindow] as Win
  [GuiWidget\n(Button, CheckBox, ...)]
}
package "Rysowanie" {
  [GuiRenderer\n(prostokąty, tekst, obrazki)] as GuiRenderer
  [TextOverlayRenderer\n(atlas glifów)]
}
package "Renderer" {
  [IRenderFeature::Overlay]
}
Mgr --> Win
Win --> [GuiWidget\n(Button, CheckBox, ...)]
Mgr --> GuiRenderer
GuiRenderer --> [TextOverlayRenderer\n(atlas glifów)]
Mgr ..|> [IRenderFeature::Overlay]
@enduml
```

`GuiMgr` jest `IRenderFeature`:

* `update(input, platform, w, h)` — obsługa myszy i okien,
* `renderGui()` / `build(frame)` — zbieranie geometrii,
* `render(cmd, frame, view)` — nagranie draw calli w nakładce.

---

## Inicjalizacja

```cpp
#include "feature/gui/gui.h"
#include "feature/gui/gui_button.h"

auto gui = std::make_shared<GuiMgr>();

// Tekst: silnik rysuje go atlasem glifów (rysowanie, pomiar szerokości, wysokość czcionki).
gui->useEngineText(engine);

engine.getRenderer()->addFeature(gui);
engine.loadFont("assets/fonts/LiberationSerif-Regular.ttf", 28);
```

Bez `useEngineText` GUI nie jest aktywne (`isActive()` zwraca `false`).

### Gdzie wypada napis: linia bazowa i górna krawędź

`addOverlayText` i `Engine::setTextLabel` dostają w `y` **linię bazową** - litery stoją na niej i rosną w górę. Prostokąty
liczy się od górnej krawędzi, więc napis z tym samym `y` co prostokąt wyjdzie nad nim. Napis od górnej krawędzi:

```cpp
gui->addOverlayRect(16, 16, 300, 40, panel);
gui->addOverlayText("Zdrowie", 28, 26 + gui->letterHeight(0.5f), 0.5f, kolor);   // litery zaczynają się na y = 26
```

Widgety w oknach (też `GuiStaticText`) mają `x, y` w lewym górnym rogu, a na linię bazową przeliczają je
`guiLetterHeight` i `guiCenteredBaseline`. Ich napisy mają zawsze tę samą wielkość w pikselach (skale są podane dla
czcionki 28 px, `kGuiFontHeight`), niezależnie od wysokości podanej w `loadFont`.

---

## Okna i widgety

```cpp
auto* win = gui->addWindow("Sterowanie", 30, 30, 320, 260);
gui->setActive("Sterowanie");           // na wierzchu

auto* btn = new GuiButton(win, "reset", 10, 10, 140, 28);
btn->setText("Resetuj");
btn->setOnClick([&] { resetKamery(); });

auto* chk = new GuiCheckBox(win, "fps", 10, 50);
chk->setText("Pokaż FPS");
chk->setOnToggle([&](bool on) { showFps = on; });

auto* combo = new GuiComboBox(win, "tryb", 10, 80, 180);
combo->addItem("Łatwy");
combo->addItem("Trudny");
combo->setOnSelect([&](const std::string& s) { ustawTryb(s); });

auto* slider = new GuiTrackBar(win, "zoom", 10, 120, 200, 1, 50);
slider->setValue(20);
slider->setOnChange([&](int v) { zoom = v; });

auto* list = new GuiListBox(win, "obiekty", 10, 150, 180, 100);
list->addItem("Dom");
list->addItem("Wieża");
list->setOnSelect([&](const std::string& s) { wybierz(s); });

auto* memo = new GuiMemo(win, "log", 200, 10, 110, 200);
memo->addLine("start");
```

| Widget | Plik | Callback |
|---|---|---|
| `GuiButton` | `gui_button.h` | `setOnClick()` |
| `GuiCheckBox` | `gui_check_box.h` | `setOnToggle(bool)` |
| `GuiComboBox` | `gui_combo_box.h` | `setOnSelect(string)` |
| `GuiListBox` | `gui_list_box.h` | `setOnSelect(string)` |
| `GuiTrackBar` | `gui_track_bar.h` | `setOnChange(int)` |
| `GuiScrollBar` | `gui_scroll_bar.h` | `setOnChange(int)` |
| `GuiMemo` | `gui_memo.h` | brak (log) |
| `GuiStaticText` | `gui_static_text.h` | brak |
| `GuiInputText` | `gui_input_text.h` | historia tekstu |

Okno ma belkę tytułu, przeciąganie i zmianę rozmiaru. `setChromeVisible(false)`
usuwa ramkę (np. panel HUD). `GuiWindow::onMessage` dostaje `GuiMsg`
(klik, string, bool, real) — alternatywa dla callbacków widgetów.

### Motyw i ukrywanie widgetów

Wszystkie okna i kontrolki biorą kolory z jednego `GuiTheme` (domyślnie
ciemno-złoty, spójny z HUD Osadników). Gra może podmienić całą paletę:

```cpp
GuiTheme theme;                       // domyślne wartości
theme.accent = {0.4f, 0.8f, 1.0f, 1}; // np. niebieski akcent
gui->setTheme(theme);
```

`GuiWidget::setVisible(false)` ukrywa widget (nie jest rysowany ani klikalny).
Używamy tego do okien kontekstowych: pokazujemy tylko akcje sensowne dla
zaznaczonego obiektu, zamiast wygaszać całą listę.

### Zakładki

`GuiTabs` rysuje równe zakładki i woła `setOnChange(index)` po kliknięciu. Treść
zakładki rysuje aplikacja (np. własny widget albo zestaw kontrolek):

```cpp
auto* tabs = new GuiTabs(win, "tabs", 10, 8, 400, 30, {"Ludność", "Budynki", "Wojsko"});
tabs->setOnChange([&](int i) { activeTab = i; });
```

### Wykresy

`GuiGraph` (`feature/gui/gui_graph.*`) rysuje kilka serii liczb w prostokącie:
oś Y, siatkę, legendę i podpisy osi X. Nie przechowuje historii — dostaje
gotowe wektory wartości, więc może go użyć dowolna gra lub narzędzie:

```cpp
GuiGraph graph;
graph.setTitle("Ludność");
graph.setXLabels("0 min", "30 min");
graph.setSeries({{"ludność", {1, .85f, .45f, 1}, values}});
graph.draw(renderer, textFn, x, y, 300, 160, screenW, screenH);
```

### Tekstury na GUI

`GuiImage` rysuje obraz utworzony przez `GuiMgr::createImage` (dane RGBA z CPU).
Można podać wycinek atlasu i zabarwienie:

```cpp
const int id = gui->createImage(256, 128);
gui->updateImage(id, rgba);

auto* img = new GuiImage(win, "portret", 12, 40, 128, 64, id);
img->setTint({0.8f, 0.8f, 0.8f, 1.0f});   // przyciemnienie
img->setUv(0.0f, 0.0f, 0.5f, 1.0f);       // lewa połowa atlasu
```

Okno może też mieć teksturę tła (`win->setBackgroundImage(id, tint)`), a HUD
przyjmuje tint w `addOverlayImage`. Kolor wierzchołka mnoży teksturę (RGB),
a alfa ustawia przezroczystość. Combo box rysuje strzałkę rozwijania po prawej.

### Aktualizacja co klatkę

```cpp
engine.onUpdate = [&](float, Engine& e) {
    const auto& in = e.input();
    gui->update(in, *e.getPlatform(), (float)e.getRenderer()->width(),
                (float)e.getRenderer()->height());
};
```

`GuiMgr::update` sam:

* wybiera aktywne okno (klik),
* przekazuje mysz do widgetów,
* obsługuje przeciąganie/rozmiar,
* ustawia `hoveredWindow_` (patrz `isPointerOverGui()`).

Kolejność: najpierw GUI, potem logika gry. Inaczej klik w przycisk zaznaczy
jednostkę pod spodem.

---

## HUD w trybie immediate

Do pasków życia, ramek zaznaczenia, minimapy i napisów nie trzeba widgetów —
wystarczy dodać prymitywy **na jedną klatkę**:

```cpp
// prostokąt (x, y, w, h w pikselach)
gui->addOverlayRect(10, 10, 200, 20, {0.1f, 0.1f, 0.1f, 0.8f});

// ramka
gui->addOverlayFrame(10, 40, 200, 20, 2.0f, {1, 1, 1, 1});

// pasek 0..1
gui->addOverlayBar(10, 70, 200, 16, hp / maxHp, {0.8f, 0.2f, 0.2f, 1});

// linia (np. trasa)
gui->addOverlayLine(x0, y0, x1, y1, 2.0f, {1, 1, 0, 1});

// tekst
gui->addOverlayText("Złoto: 120", 10, 100, 1.0f, {1, 0.9f, 0.5f, 1});
gui->addOverlayTextCentered("Pauza", w * 0.5f, h * 0.5f, 2.0f, {1, 1, 1, 1});
```

Wszystkie prymitywy są rysowane **pod oknami GUI** i kasowane po `renderGui()`.
Domyślna głębokość: 0.95 (okna 0.1..0.9; mniejsza = bliżej).

### Obrazki (minimapa)

```cpp
int mapId = gui->createImage(256, 256);
gui->updateImage(mapId, rgba);                 // gdy treść się zmieni
gui->addOverlayImage(mapId, x, y, 200, 200, 0.95f);
```

Jedna tekstura zamiast tysięcy prostokątów. Działa przez hostImageCopy:
każda klatka w locie ma własny obraz, a `GuiRenderer::uploadImages` (wołane
w `preRender`) kopiuje dane z CPU dopiero po zmianie wersji obrazu.

### Gotowe okna silnika

* `GameSettingsWindow` - okno "Ustawienia" na `GameSettings` (dźwięk, ekran, jakość grafiki, cienie, mgła, cząsteczki).
* `RenderDebugWindow` (`feature/gui/render_debug_window.h`) - panel debugowania renderera: ptaszki efektów
  (klastry świateł, GTAO, IBL, SH, FXAA, bloom, VRS, cienie, siatka), lista "Podgląd" (dane renderera zamiast
  obrazu - `Renderer::setDebugView`, opis: [Wydajność](../2_renderer/14_wydajnosc.md)), listy jakości i rozdzielczości sceny i żywy raport czasów GPU. Gra woła
  `toggle()` na klawisz (F6 w 08_game, 03_flyaround i 15_lights_materials) i `update(dt)` co klatkę; przy otwartym panelu nie obraca
  kamery myszą (`FlyCamera::update(e, dt, prędkość, !panel.visible())`). Panel sam włącza kursor GUI.

---

## `GuiToolbar` i `GuiCard`

Pasek narzędzi z ikonami (np. dolny pasek budowy) jest rysowany w trybie
immediate, nie jako okno.

```cpp
GuiToolbar toolbar;
toolbar.setGroups({
    {"Budynki", {
        {ID_DOM, iconDom, "1", kartaDom},
        {ID_TARTAK, iconTartak, "2", kartaTartak},
    }},
    {"Drogi", {
        {ID_DROGA, iconDroga, "T", kartaDroga},
    }},
});

// co klatkę:
toolbar.layout(screenW, screenH);
toolbar.item(ID_DOM)->enabled = stacNas;
const int klik = toolbar.update(mouseX, mouseY, lewyKlik);
if (klik == ID_DOM) rozpocznijStawianie(DOM);
toolbar.draw(*gui);
```

`GuiCard` to karta informacji (tytuł, opis, „żetony” kosztu, ostrzeżenie, stopka):

```cpp
GuiCard card;
card.title = "Dom";
card.lines = {{"Zwiększa limit populacji o 15."}};
card.chipsLabel = "Koszt:";
card.chips = {{woodColor, "20 drewna", true},
              {stoneColor, "10 kamienia", false}};   // false = czerwony
card.warning = "Brakuje: 5 kamienia";
card.footer = "Klawisz 1  |  LPM: postaw";
card.draw(*gui, anchorX, bottomY);
```

---

## `PixelIcon` — ikony bez plików

```cpp
PixelIcon dom{{
    "....RR....",
    "...RRRR...",
    "..WWWWWW..",
    "..WKKWBW..",
}};                              // '.' = przezroczysty

drawPixelIcon(*gui, dom, x, y, /*px*/ 4.0f);
```

Każdy znak to piksel w kolorze z palety (`defaultPixelPalette`):
`R` dachówka, `W` tynk, `B` drewno, `K` czerń/okno, `G` zieleń, `S` kamień, ...
Można podać własną paletę (`PixelIcon::palette`). Ikona jest składana
z prostokątów HUD — zero tekstur, łatwa edycja w kodzie.

---

## Kursor

```cpp
gui->enableCursor(true);
gui->setCursorMode(GuiMgr::CursorMode::Custom);  // rysowany przez GUI
gui->setCursorMode(GuiMgr::CursorMode::System);  // kursor systemowy
```

W trybie FPS kursor jest schowany (`Platform::grabPointer(true)`). W menu
włącz normalny kursor i wyłącz przechwytywanie.

---

## Jak to jest rysowane

`GuiRenderer`:

* jeden potok 2D; wierzchołek to wspólny `OverlayVertex` (`render/overlay_vertex.h`:
  `pos[3]`, `texCoord[2]`, `color[4]`), a `GuiVertex` jest jego aliasem,
* prostokąty i tekst używają białej tekstury 1×1 (`VulkanImage`),
* sampler to RAII `VulkanSampler` (`vk::createClampSampler`), tekstury idą przez
  push descriptor (set 0 ma jedną teksturę podawaną przy rysowaniu),
* wierzchołki idą do buforów per klatka: `std::array<std::unique_ptr<VulkanBuffer>,
  kGuiMaxFrames>`, gdzie `kGuiMaxFrames = Renderer::kMaxFrames` (3 klatki w locie);
  bufor rośnie tylko wtedy, gdy trzeba,
* `build(frame)` zbiera, `recordDrawCommands` nagrywa.

Kolejność w nakładce: najpierw HUD (`addOverlay*`), potem okna, potem karta
tooltipa i kursor. Dzięki temu kursor i karta są zawsze na wierzchu.

---

## Przykład kompletnego menu pauzy

```cpp
auto* pause = gui->addWindow("Pauza", 500, 300, 280, 180);
pause->setVisible(false);

auto* resume = new GuiButton(pause, "wznow", 20, 20, 240, 32);
resume->setText("Wznów");
resume->setOnClick([&] { paused = false; pause->setVisible(false); });

auto* settings = new GuiButton(pause, "ustaw", 20, 60, 240, 32);
settings->setText("Ustawienia");
settings->setOnClick([&] { gui->getWindow("Ustawienia")->setVisible(true); });

engine.onUpdate = [&](float, Engine& e) {
    const auto& in = e.input();
    gui->update(in, *e.getPlatform(), w, h);

    if (e.keyPressed(SDL_SCANCODE_ESCAPE)) {
        paused = !paused;
        pause->setVisible(paused);
        e.getPlatform()->grabPointer(!paused);
    }
};
```

---

## Dlaczego tak

| Decyzja | Alternatywa | Dlaczego |
|---|---|---|
| okna trzymane w pamięci + HUD rysowany od nowa co klatkę | jeden styl do wszystkiego | okno ma stan (fokus, suwak, zakładkę), a pasek życia go nie ma i najprościej go narysować |
| własne GUI | Dear ImGui | wygląd gry i nauka: hit-test, warstwy, linia bazowa; ImGui byłby lepszy do narzędzi deweloperskich |
| osobna warstwa w pełnej rozdzielczości | rysowanie na scenie | tonemapowanie nie zmienia barw GUI, a skala sceny nie rozmywa napisów |
| ikony z tekstu (`PixelIcon`) | pliki graficzne | ikona powstaje i zmienia się razem z kodem |

## Pułapki

* **Brak `useEngineText`** → GUI nieaktywne, nic nie widać.
* **`gui->update` po logice gry** → klik w przycisk trafia też w świat.
* **Nowe widgety `new` bez rodzica** → wyciek. Zawsze `new GuiX(win, ...)`;
  okno usuwa je w destruktorze.
* **Tekst co klatkę** — `addOverlayText`/`setTextLabel` trzeba wołać co klatkę.
* **Minimapa aktualizowana co klatkę** — `updateImage` kopiuje całe RGBA; rób to
  tylko, gdy treść się zmieni.
* **Zbyt głębokie z** — okna mają zakres 0.1..0.9; HUD 0.95. Trzymaj się tego.

---

← [Rozpad brył: komórki Voronoi](../4_fizyka/06_rozpad_voronoi.md) · [Spis treści](../README.md) · [Czcionki i tekst 2D](02_fonty_tekst.md) →
