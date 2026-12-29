# Platforma: SDL3, okno i wejście

Pliki: `engine/platform/platform.h`, `platform.cpp`, `image_loader.h/.cpp`,
`engine/platform/input_actions.h`.

`engine/platform/image_loader.*` to jedyne miejsce dekodujące PNG/JPG/BMP/TGA przez
SDL3_image. Zwraca `ImageRgba` (`width`, `height`, `pixels` w RGBA8):

```cpp
ImageRgba obraz = loadImageRgba("assets/teren/wysokosc.png", "mapa wysokości");
ImageRgba osadzony = decodeImageRgba(bajty, rozmiar, "tekstura glTF");
```

Korzystają z niego teren (mapy wysokości), model glTF (tekstury osadzone w GLB)
i inne miejsca, które potrzebują pikseli w RAM. Wynik można wysłać na GPU przez
`Renderer::loadTextureFromRgba8`.

`Platform` to cienka warstwa nad SDL3. Odpowiada za:

* okno i kontekst systemowy (surface Vulkana jest tworzona w `VulkanContext`),
* pętlę zdarzeń (`processEvents`),
* migawkę wejścia (`pollInput`),
* tryb pełnoekranowy, rozmiar okna, minimalizację,
* przechwytywanie kursora (`grabPointer`).

Reszta silnika **nie woła SDL3 bezpośrednio** (poza pojedynczymi miejscami, jak
pushing quit event w przykładach). Dzięki temu wymiana platformy jest ograniczona
do jednego modułu.

---

## 1. Inicjalizacja

`Engine::initialize` tworzy `Platform`, a `Platform`:

1. `SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)`,
2. `SDL_CreateWindow(title, width, height, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE)`,
3. przygotowuje ukryty kursor (do trybu własnego kursora GUI).

Błąd SDL3 kończy się wyjątkiem `std::runtime_error`, który `Engine` łapie i loguje
jako `LOG_CRITICAL`.

---

## 2. Zdarzenia i migawka wejścia

```plantuml
@startuml
title Klatka: zdarzenia -> InputSnapshot -> akcje
start
:SDL_PollEvent (pętla);
note right
  QUIT -> shouldClose_ = true
  WINDOW_RESIZED -> resized_ = true
  KEY_DOWN / KEY_UP -> keys[scancode]
  MOUSE_MOTION -> mouseX/Y, delta
  MOUSE_BUTTON_* -> mouseButtons[]
  MOUSE_WHEEL -> mouseWheel, mouseWheelF
  FOCUS_LOST -> wyczyść klawisze/mysz
end note
:pollInput() -> InputSnapshot;
:Engine: previousInput_ = currentInput_;
:Engine: currentInput_ = nowa migawka;
:actionDown/Pressed czytają migawkę;
stop
@enduml
```

`InputSnapshot` (w `platform.h`):

```cpp
struct InputSnapshot {
    bool keys[256];          // indeks = SDL_Scancode
    int mouseDeltaX, mouseDeltaY;
    bool mouseButtons[5];    // 0 LPM, 1 PPM, 2 środkowy
    int mouseX, mouseY;
    int mouseWheel;          // pełne ząbki (z akumulacją)
    float mouseWheelF;       // dokładna wartość
};
```

Dwie migawki w `Engine` pozwalają odróżnić „trzymany” od „wciśnięty w tej klatce”:

```cpp
if (input.keys[SDL_SCANCODE_W]) { /* trzymany */ }
if (engine.keyPressed(SDL_SCANCODE_W)) { /* pierwszy raz w tej klatce */ }
```

### Kółko myszy

Zawsze używaj `mouseWheelF`:

```cpp
const float wheel = engine.input().mouseWheelF;
if (wheel != 0.0f) cameraDistance *= std::pow(0.9f, wheel);
```

`mouseWheel` (int) akumuluje ułamki i nadaje się tylko do rzeczy „skokowych”.

---

## 3. Akcje wejściowe

`InputActionMap` mapuje nazwę akcji na wiele klawiszy:

```cpp
auto& map = engine.inputActions();
map.clearAll();
map.bindKey("move.forward", SDL_SCANCODE_W);
map.bindKey("move.forward", SDL_SCANCODE_UP);     // alternatywny klawisz
map.bindKey("skok", SDL_SCANCODE_SPACE);

if (engine.actionDown("move.forward")) { /* ... */ }
if (engine.actionPressed("skok"))      { /* ... */ }
```

Zaleta: gra pyta o **intencję** (`move.forward`), a nie o klawisz. Można zmienić
bindingi w ustawieniach bez zmiany kodu logiki.

`InputActionMap` ma tylko trzy rzeczy: `clearAll`, `bindKey`, `isDown`/`wasPressed`.
Nie ma akcji na mysz — do myszy używaj `mouseDown/Pressed/Released`.

---

## 4. Okno i tryby wyświetlania

```cpp
engine.getPlatform()->setFullscreen(true);
bool fs = engine.getPlatform()->isFullscreen();

engine.getPlatform()->setWindowSize(1920, 1080);      // okno wyśrodkowane albo tryb fullscreen
uint32_t dw, dh;
engine.getPlatform()->usableDisplaySize(dw, dh);         // użyteczny obszar ekranu (bez paska zadań)

engine.getRenderer()->setPresentMode(PresentMode::Mailbox);
engine.setFrameRateLimit(144);
```

Po `SDL_EVENT_WINDOW_RESIZED` ustawiana jest flaga `resized_`. Renderer sprawdza
ją na początku klatki i przebudowuje swapchain. Nie rób tego ręcznie.

Lista rozdzielczości (`GameSettings::resolutionList`) zawiera typowe tryby 16:9,
21:9 i 32:9 oraz tryby zgłoszone przez SDL dla bieżącego ekranu; etykiety z
`resolutionLabel()` pokazują proporcję, np. `2560 x 1080 (21:9)`
(`Platform::fullscreenDisplayModes`). W pełnym ekranie `setWindowSize()` wybiera przez SDL najbliższy tryb fullscreen
(`SDL_SetWindowFullscreenMode`) i przebudowuje swapchain, więc rozdzielczość
działa tak samo jak w oknie. `GameSettings::applyDisplay` ustawia najpierw tryb
okna, a potem wchodzi w fullscreen.

Gdy okno jest zminimalizowane, powierzchnia ma rozmiar 0×0 — renderer **pomija
klatkę** (`isMinimized()`). Bez tego Vulkan zgłosiłby błąd tworzenia swapchaina.

### Przechwytywanie kursora

```cpp
platform->grabPointer(true);   // tryb FPS: kursor schowany i zamknięty w oknie
platform->grabPointer(false);  // tryb GUI: normalny kursor
```

`Engine::run` domyślnie woła `grabPointer(true)`. Gry z GUI przełączają to
zależnie od stanu (menu vs rozgrywka).

---

## 5. Zdarzenia a GUI

Kolejność w klatce:

1. `Platform::processEvents()` aktualizuje surowy stan,
2. `GuiMgr::update(input, platform, screenW, screenH)` (jeśli dodane) konsumuje
   kliknięcia w okna,
3. logika gry sprawdza `isPointerOverGui()` przed reakcją na klik w świat.

Dzięki temu klik w przycisk nie zaznacza jednocześnie jednostki pod spodem.

---

## 6. Minimalna aplikacja bez `Engine`?

Można użyć `Platform` i `VulkanContext` bez `Engine`, ale tracisz pętlę,
scenę i menedżery. Do nauki Vulkan to sensowne; do gry używaj `Engine`.

```cpp
engine3d::Platform platform("test", 800, 600);
while (!platform.shouldClose()) {
    platform.processEvents();
    auto input = platform.pollInput();
    if (input.keys[SDL_SCANCODE_ESCAPE]) break;
    // ... własna logika ...
}
```

---

## Dlaczego tak

* **SDL3 zamiast własnej obsługi okien.** Okno, klawiatura i dźwięk działają inaczej w X11, Waylandzie i Windowsie. SDL3 ukrywa to
  za jednym API i daje rozszerzenia tej samej rodziny (SDL3_ttf, SDL3_image). GLFW obsługuje okna i wejście, ale nie dźwięk.
* **Migawka wejścia raz na klatkę** (`InputSnapshot`), a nie pytanie SDL w każdym miejscu gry: cała klatka widzi ten sam stan,
  a „wciśnięty w tej klatce” to porównanie dwóch migawek. Dzięki temu test może wstrzyknąć zdarzenia i dostać powtarzalny wynik.
* **Akcje zamiast klawiszy** (`"build.road"`): logika gry nie zna klawisza, więc zmiana sterowania nie dotyka logiki.

---

## 7. Pułapki

* **Pozycja myszy przed pierwszym ruchem to (0, 0).** Przewijanie krawędzią
  ekranu włączaj dopiero po pierwszym ruchu myszy (`mouseDeltaX`/`mouseDeltaY` różne od 0).
* **`SDL_Scancode` vs `SDL_Keycode`.** Silnik używa scancode (fizyczny klawisz,
  niezależny od układu). `bindKey` przyjmuje scancode.
* **Fokus okna.** Przy `WINDOW_FOCUS_LOST` silnik czyści klawisze — inaczej po
  Alt+Tab gracz wraca z „wciśniętym” W.
* **Nie wołaj `pollInput` dwa razy w klatce** — drugie wywołanie może zgubić
  zdarzenia i wyzerować delty.
* **Nie ustawiaj rozmiaru okna co klatkę.** To przebudowuje swapchain i zabija FPS.

---

← [Narzędzia core: matematyka, szum, wątki, logi, profil, awarie](06_narzedzia_core.md) · [Spis treści](../README.md) · [Kamera, sterowanie i picking](08_kamera.md) →
