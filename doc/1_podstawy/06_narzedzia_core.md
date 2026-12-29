# Narzędzia core: matematyka, szum, wątki, logi, profil, awarie

Pliki: `engine/core/math.h`, `engine/core/noise.h`, `engine/core/random.h`,
`engine/core/byte_reader.h`, `engine/core/job_system.h`,
`engine/core/logger.*`, `engine/profiling/profiler.*`, `engine/core/crash_handler.*`.

Te elementy nie należą do żadnego „dużego” modułu, ale są używane wszędzie.
Warto je znać, bo pozwalają pisać krótszy i bezpieczniejszy kod.

Dlaczego praca jest dzielona na kawałki, z licznikiem atomowym i buforem na wątek, wyjaśnia sekcja o `JobSystem` niżej.

## 0. Najważniejsze struktury i klasy

| Nazwa | Co to jest | Rola |
|---|---|---|
| `Vec3`, `Quaternion`, `Matrix4` | Matematyka 3D | Pozycje, obroty, macierze |
| `ValueNoise` | Szum 2D + fbm | Teren proceduralny, rozmieszczanie |
| `randomEngine`, `seedRandom`, `randomFloat`, `randomInt` | Wspólny generator losowy | Losowanie bez globalnego `srand/rand`; `seedRandom` dla powtarzalnych testów |
| `ByteReader` | Odczyt pliku binarnego z kontrolą długości | Ucięty plik daje błąd wczytania, nie czytanie obcej pamięci |
| `FrameClock` | Czas klatki | Krok czasu z ograniczeniem po zacięciu, licznik FPS |
| `JobSystem` | Pula wątków | `submit`, `parallelFor`, `currentSlot` |
| `Logger` / `LogLevel` | Logowanie | Komunikaty i ostatnie wpisy dla raportu awarii |
| `Profiler` / `ProfileScope` | Pomiar czasu | Sekcje klatki (`ENGINE_PROFILE=1`) |
| `GameSettings` | Ustawienia gracza | JSON, okno, dźwięk, VSync, FPS |

Pełny słownik: [Słownik pojęć i struktur](../slownik.md).

---

```plantuml
@startuml
title Zależności narzędzi core
package "core" {
  [math.h]
  [noise.h]
  [random.h]
  [byte_reader.h]
  [job_system.h]
  [logger.*]
  [profiler.*]
  [crash_handler.*]
}
[Scene / systemy] --> [math.h]
[Scene / systemy] --> [job_system.h]
[renderer / zasoby] --> [profiler.*]
[cały silnik] --> [logger.*]
[Engine::initialize] --> [crash_handler.*]
[noise.h] ..> [math.h]
@enduml
```

---

## 1. Matematyka (`core/math.h`)

Nagłówek-only, typy i funkcje w `namespace engine3d`. Brak zależności od glm —
wszystko jest jawnie napisane, żeby można było się nauczyć, co robi.

### Typy

```cpp
struct Vec3      { float x = 0, y = 0, z = 0; };
struct Quaternion{ float w = 1, x = 0, y = 0, z = 0; };
struct Matrix4   { float values[16]; static Matrix4 identity(); };
```

`Matrix4` jest w układzie **kolumnowym** (jak w HLSL/GLSL): translacja to
`values[12..14]`.

### Funkcje

| Grupa | Funkcje |
|---|---|
| Wektory | szablon `Vec3T<T>`: `Vec3` (float), `DVec3` (double); operatory `a + b`, `a - b`, `v * s`, `v / s`, `-v`, `+=`; `dot`, `cross`, `length`, `lengthSq`, `normalize`, `lerp`, `mulPerAxis`; zamiana precyzji `vec3Cast<float>(d)` |
| Kąty | `radians(deg)`, `rotateY`, `angleLerp`, `smoothstep`, `distanceXZ` |
| Kwaterniony | `normalize`, `conjugate`, `multiply`, `quaternionFromAxisAngle`, `rotateVector` |
| Macierze | `translation`, `rotationX/Y/Z`, `scale`, `composeTransform` (pozycja, kąty, skala), `multiply` (SSE), `perspective`, `ortho`, `lookAt`, `inverse`, `removeTranslation` |
| Punkty | `transformPoint`, `projectPoint` |

Przykład: kamera patrząca na cel.

```cpp
Vec3 eye{0, 10, -20};
Vec3 target{0, 0, 0};
Matrix4 view = lookAt(eye, target, {0, 1, 0});
Matrix4 proj = perspective(radians(60.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
```

Przykład: ruch po okręgu (bez gimbal lock, kwaternion).

```cpp
Quaternion q = quaternionFromAxisAngle({0, 1, 0}, angle);
Vec3 forward = rotateVector(q, {0, 0, 1});
```

> Kolejność rotacji w `TransformComponent`: `Rz * Ry * Rx`. Jeśli mieszasz
> kwaterniony z Eulerami, pamiętaj o tej konwencji.

`distanceXZ(a, b)` ignoruje Y — przydatne w grach RTS, gdzie odległość liczy się
na płaszczyźnie.

---

## 2. Szum (`core/noise.h`)

`ValueNoise` to tani szum wartości 2D z interpolacją smoothstep i funkcją `fbm`
(fractal Brownian motion). Ten sam `seed` daje zawsze ten sam wynik — mapę można
odtworzyć z ziarna.

```cpp
ValueNoise noise{12345};
float h = noise.fbm(x / 200.0f, z / 200.0f, 5);   // -1..1, 5 oktaw
```

Skala wejścia decyduje o rozmiarze struktur: `x / 200` = wzgórza co ~200 jednostek.
`fbm` sumuje kolejne oktawy (2× drobniejsze, 2× słabsze), więc dostajemy duże
wzgórza i drobne nierówności naraz.

Zastosowania: proceduralny teren, rozmieszczanie lasów, chmury, wariacje kolorów.

### Losowość i drobne helpery

`core/random.h` daje wspólny generator (`std::mt19937` w `thread_local`, więc
każdy wątek ma własny stan i nie ma globalnego `srand/rand`):

```cpp
engine3d::seedRandom(12345);                       // powtarzalna mapa/test
float x = engine3d::randomFloat(-1.0f, 1.0f);
int   i = engine3d::randomInt(0, 3);               // zakres domknięty
```

`core/byte_reader.h` (`ByteReader`) czyta pliki binarne: każdy odczyt sprawdza, czy dane się mieszczą. Loadery
3DS, MD2, TGA i DDS dzięki temu odrzucają ucięty albo uszkodzony plik z opisem błędu zamiast czytać poza
buforem (`tests/asset_loader_tests.cpp`).

---

## 3. `JobSystem` — pula wątków

Plik: `engine/core/job_system.h`. Jedna pula na cały silnik (`Engine::getJobSystem()`).
Konstruktor przyjmuje `0` = auto (liczba rdzeni − 1) i sam pilnuje minimum
jednego wątku roboczego, także gdy `std::thread::hardware_concurrency()` zwróci
`0` — nie ma już ryzyka utworzenia ogromnej puli.

### `submit` — pojedyncze zadanie

```cpp
auto future = jobs.submit([] { return kosztowneObliczenia(); });
// ... rób coś innego ...
int wynik = future.get();
```

### `parallelFor` — dzielenie zakresu

```cpp
std::vector<float> wyniki(n);
jobs.parallelFor(n, [&](size_t begin, size_t end) {
    for (size_t i = begin; i < end; ++i) {
        wyniki[i] = przetworz(i);
    }
});
```

* dzieli `[0, count)` na kawałki (domyślnie ~1 na wątek),
* wątek wołający **też** liczy kawałki,
* czekając na pomocników, wykonuje inne zadania z kolejki — zagnieżdżone
  `parallelFor` nie zakleszcza puli,
* nie alokuje na kawałek (kontekst na stosie wołającego).

### Bufory „na wątek”

```cpp
const size_t slots = jobs.threadCount() + 1;
std::vector<std::vector<RenderPacket>> local(slots);

jobs.parallelFor(count, [&](size_t begin, size_t end) {
    auto& mine = local[jobs.currentSlot()];
    for (size_t i = begin; i < end; ++i) mine.push_back(...);
});
```

`currentSlot()` zwraca `0..N-1` dla wątków roboczych i `N` dla wołającego.
**Nie używaj `currentWorkerIndex()`** do indeksowania buforów — wołający nie jest
wątkiem roboczym.

### Kiedy nie używać

* `MeshManager::updateMesh`, `VulkanContext`, `setParent`, `createEntity` —
  tylko wątek główny,
* małe zakresy (< ~256 elementów) — narzut kolejki może przewyższyć zysk;
  dlatego `RenderFramePrepSystem` ma próg 256.

---

### Jak działa podział pracy

**Problem:** tysiące niezależnych obiektów można przetwarzać równolegle, ale
tworzenie zadania dla każdego obiektu oraz wspólny `push_back` są kosztowne
lub wymagają blokad.

[`JobSystem::parallelFor`](../../engine/core/job_system.h) dzieli zakres na
kawałki. Atomowy licznik `next` przydziela każdy kawałek jednemu wykonawcy.
Do kolejki trafia ograniczona liczba pomocników, a wątek wywołujący również
przetwarza zakresy. Czekając na zakończenie, może wykonywać zadania z kolejki.
To ogranicza narzut i ryzyko zakleszczenia przy zagnieżdżonym `parallelFor`.

Przy ekstrakcji każdy wykonawca może dopisywać do własnej listy paczek.
Po zakończeniu listy są scalane. Rozmiar tablicy list musi wynosić
`threadCount() + 1`, bo `currentSlot()` rezerwuje ostatni slot dla wątku
wywołującego. Sam `const` obiektu ani równoległe odczyty nie czynią bezpiecznym
dopisywania do wspólnego wektora.

Zysk zależy od rozmiaru pracy; zbyt małe kawałki zwiększają narzut. Nie jest
to obietnica równoległego wykonania wszystkich systemów ECS ani nagrywania
wszystkich przebiegów Vulkan na wielu wątkach. API: [Narzędzia core: matematyka, szum, wątki, logi, profil, awarie](06_narzedzia_core.md).

### Dlaczego tak

| Rozwiązanie | Zaleta | Wada |
|---|---|---|
| osobny wątek na każde zadanie | najprostszy kod | tworzenie wątku kosztuje dziesiątki mikrosekund, a wątków bywa więcej niż rdzeni |
| osobne wątki „fizyka”, „render”, „AI” | łatwy podział odpowiedzialności | najwolniejszy wątek dyktuje tempo, reszta rdzeni czeka |
| **jedna pula + `parallelFor`** (ten silnik) | każda sekcja klatki sama rozkłada się na wszystkie rdzenie | trzeba pilnować, żeby kawałki nie pisały w to samo miejsce |
| podkradanie zadań (work stealing) | najlepsze przy bardzo nierównych zadaniach | dużo trudniejsza kolejka; przy równych kawałkach zakresu bez zysku |

Pula jest **jedna dla całego silnika**: fizyka dostaje ją przez interfejs `TaskSystem` (`threading/task_system.h`), więc biblioteka fizyki
nie zależy od silnika, a dwa podsystemy nie tworzą dwóch zestawów wątków, które wzajemnie się wypychają z rdzeni.

---

## 4. `Logger`

Plik: `engine/core/logger.h`. Singleton z backendem (konsola/plik/oba).
Formatowanie przez `std::format`.

```cpp
LOG_TRACE("szczegół {}", x);
LOG_INFO("wczytano {} modeli", count);
LOG_WARN("brak tekstury {}, używam domyślnej", path);
LOG_ERROR("nie można otworzyć {}", path);
LOG_CRITICAL("brak Vulkan 1.4: {}", reason);
```

Poziomy: `Trace < Info < Warn < Error < Critical`. Domyślnie loguje `Info` i wyżej.

```cpp
auto& log = engine3d::Logger::getInstance();
log.setLevel(engine3d::LogLevel::Warn);
log.useBothBackends("engine.log");
```

Cechy:

* bezpieczny wątkowo (`std::mutex` w momencie zapisu),
* `remember` trzyma ostatnie 64 wpisy dla raportu awarii,
* format sprawdza kompilator (`std::format_string`): brakujący albo zły argument to błąd budowania.

W kodzie silnika używamy `LOG_*`; `std::cout` jest zarezerwowane dla wyjątków
(np. help w przykładzie).

---

## 5. `Profiler`

Plik: `engine/profiling/profiler.h`. Włączany `ENGINE_PROFILE=1`.

Co 3 sekundy wypisuje do logu średni czas sekcji na klatkę:

```text
[profil] klatka 16.4 ms (61 fps) | update 9.1 | gra 8.3 | render.cienie 2.0 | ...
```

Dwa sposoby pomiaru:

```cpp
void aktualizuj() {
    PROFILE_SCOPE("update.gra");     // mierzy do końca bloku
    // ...
}

void dlugaFunkcja() {
    Profiler::get().lap("etap A");
    // ...
    Profiler::get().lap("etap B");
}
```

`lap(name)` mierzy czas od poprzedniego `lap` / początku klatki. `count(name, n)`
dodaje licznik (np. liczbę draw calli).

Używaj, gdy coś jest wolne: najpierw profil, potem optymalizacja. Nie zgaduj.

To narzędzie mierzy **CPU**. Czasy **GPU** zbiera `GpuProfiler`
(`render/backend/gpu_profiler.h`, `ENGINE_GPU_PROFILE=1`): timestamp queries na
sloty klatek, raport `[profil GPU]` i `Renderer::gpuProfile()`. `ENGINE_PROFILE=1`
włącza oba pomiary. Szczegóły: [Rozwiązywanie problemów](../6_praktyka/03_rozwiazywanie_problemow.md).

---

## 6. Raport awarii (`crash_handler`)

`Engine::initialize` instaluje handler. Przy SIGSEGV/SIGBUS/SIGFPE/SIGILL/
SIGABRT lub nieobsłużonym wyjątku C++ powstaje:

```text
crash/<program>_<data>.log
```

Zawiera:

* rodzaj awarii i adres,
* miejsce awarii (plik:linia, łańcuch funkcji inline),
* stos wywołań z nazwami funkcji (jeśli jest `addr2line` z binutils),
* ostatnie 64 wpisy logu.

Test: `ENGINE_CRASH_TEST=segv|abort|throw`.

Lekcja projektowa: w handlerze sygnału wolno wołać tylko funkcje bezpieczne dla
sygnałów (`write`, `open`, `backtrace_symbols_fd`). Dlatego najpierw zapisujemy
surowe dane, a dopiero potem próbujemy „ładnych” rzeczy (nazwy C++, `addr2line`).

---

## 7. Przykład: własny system z `JobSystem`

```cpp
class UpdateParticles : public engine3d::ISceneSystem {
public:
    explicit UpdateParticles(engine3d::JobSystem& jobs) : jobs_(jobs) {}

    void update(engine3d::Scene& scene, float dt) override {
        auto& packets = scene.mutableRenderPackets();
        jobs_.parallelFor(packets.size(), [&](size_t b, size_t e) {
            for (size_t i = b; i < e; ++i) {
                // aktualizacja niezależna dla każdej paczki
            }
        });
    }
    const char* name() const override { return "UpdateParticles"; }
private:
    engine3d::JobSystem& jobs_;
};
```

Pamiętaj: system jest wołany w kolejności dodania. Jeśli zależy ci na tym, by
działał po `TransformSystem`, dodaj go po nim (albo w konstruktorze sceny).

---

← [Zasoby: uchwyty, siatki, materiały, tekstury, rejestry](05_zasoby.md) · [Spis treści](../README.md) · [Platforma: SDL3, okno i wejście](07_platforma.md) →
