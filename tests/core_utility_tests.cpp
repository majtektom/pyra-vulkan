// Testy małych narzędzi z core/ bez okna i GPU: env.h (jedna zasada zmiennych środowiskowych), function_ref.h
// (odwołanie tylko do nazwanych obiektów - tymczasowa lambda nie może się skompilować), byte_reader.h (granice danych)
// job_system.h (wyjątki z zadań) frame_clock.h (czas klatki, ograniczenie kroku, FPS)
// i render/hdr_luminance.h (jasność na ekranie HDR).
#include "core/byte_reader.h"
#include "core/env.h"
#include "core/frame_clock.h"
#include "core/function_ref.h"
#include "core/job_system.h"
#include "core/math.h"
#include "render/hdr_luminance.h"

#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <type_traits>

using namespace engine3d;

namespace {

// Przerywa test z opisem, gdy warunek nie jest spełniony.
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Zwykła funkcja do konstruktora FunctionRef ze wskaźnikiem funkcji.
int twice(int x) { return 2 * x; }

// Typ lambdy bez przechwyceń - do sprawdzeń w czasie kompilacji.
using Lambda = decltype([](int x) { return x + 1; });
using Ref = FunctionRef<int(int)>;
// Nazwany obiekt i zwykła funkcja - tak; obiekt tymczasowy (rvalue) - nie (odwołanie wisiałoby po średniku).
static_assert(std::is_constructible_v<Ref, Lambda&>);
static_assert(std::is_constructible_v<Ref, const Lambda&>);
static_assert(std::is_constructible_v<Ref, int (*)(int)>);
static_assert(!std::is_constructible_v<Ref, Lambda>);
static_assert(!std::is_constructible_v<Ref, Lambda&&>);
static_assert(std::is_copy_constructible_v<Ref>);

// env.h: pusta wartość = brak zmiennej, "0" wyłącza flagę, inne wartości włączają, liczby z tekstu.
void envTests() {
    setenv("ENGINE_TEST_FLAG", "", 1);
    require(!env::isSet("ENGINE_TEST_FLAG") && !env::flag("ENGINE_TEST_FLAG"), "pusta zmienna = brak zmiennej");
    require(!env::string("ENGINE_TEST_FLAG") && !env::number("ENGINE_TEST_FLAG"), "pusta zmienna - brak tekstu/liczby");
    setenv("ENGINE_TEST_FLAG", "0", 1);
    require(env::flag("ENGINE_TEST_FLAG") == false, "\"0\" wyłącza");
    for (const char* on : {"1", "2", "yes", "no"}) {
        setenv("ENGINE_TEST_FLAG", on, 1);
        require(env::flag("ENGINE_TEST_FLAG") == true, "każda wartość poza \"0\" włącza");
    }
    setenv("ENGINE_TEST_NUMBER", "12.75", 1);
    require(env::number("ENGINE_TEST_NUMBER") == 12.75f, "liczba zmiennoprzecinkowa");
    require(env::integer("ENGINE_TEST_NUMBER") == 12, "liczba całkowita z początku tekstu");
    setenv("ENGINE_TEST_NUMBER", "4000000000", 1);
    require(env::unsignedInteger("ENGINE_TEST_NUMBER") == 4000000000u, "ziarno ponad zakres int");
    setenv("ENGINE_TEST_NUMBER", "abc", 1);
    require(!env::number("ENGINE_TEST_NUMBER") && !env::integer("ENGINE_TEST_NUMBER") &&
                !env::unsignedInteger("ENGINE_TEST_NUMBER"), "tekst bez liczby = brak");
    require(env::string("ENGINE_TEST_NUMBER") == std::string("abc"), "tekst bez zmian");
    unsetenv("ENGINE_TEST_FLAG");
    unsetenv("ENGINE_TEST_NUMBER");
    require(!env::get("ENGINE_TEST_FLAG"), "brak zmiennej");
}

// Czy wywołanie rzuciło std::runtime_error.
template <class F> bool throwsError(F&& f) {
    try {
        f();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

// byte_reader.h: liczby od najmłodszego bajtu, napis, podzakres - i wyjątek zamiast odczytu za końcem.
void byteReaderTests() {
    const std::vector<std::uint8_t> bytes{1, 2, 'a', 'b', 0, 7, 8, 9};
    ByteReader reader(bytes);
    require(reader.read<std::uint16_t>() == 0x0201, "liczba od najmłodszego bajtu");
    require(reader.readCString() == "ab" && reader.remaining() == 3, "napis kończy bajt 0");
    ByteReader part = reader.take(2);
    require(part.read<std::uint8_t>() == 7 && reader.remaining() == 1, "take: osobny czytnik, ten przeskakuje dalej");
    require(throwsError([&] { (void)part.read<std::uint32_t>(); }), "odczyt za końcem - wyjątek");
    require(throwsError([&] { (void)reader.readArray<double>(~std::size_t{0} / 4); }), "bzdurny rozmiar tablicy - wyjątek");
    require(throwsError([&] { reader.seek(9); }), "skok za koniec - wyjątek");
    require(reader.read<std::uint8_t>() == 9, "nieudany odczyt nie przesuwa pozycji");
}

// parallelFor: wyjątek z dowolnego wątku wraca do wywołującego, a po powrocie żaden wątek nie używa już jego danych.
void jobSystemTests() {
    JobSystem jobs(4);
    const auto caller = std::this_thread::get_id();
    for (const bool throwOnCaller : {true, false}) {
        std::atomic<bool> returned{false}, lateWork{false};
        require(throwsError([&] {
            jobs.parallelFor(400, [&](size_t, size_t) {
                if ((std::this_thread::get_id() == caller) == throwOnCaller) throw std::runtime_error("test");
                std::this_thread::sleep_for(std::chrono::microseconds(200));
                if (returned) lateWork = true;
            }, 1);
        }), "wyjątek z parallelFor dociera do wywołującego");
        returned = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        require(!lateWork, "po powrocie z parallelFor nic już nie działa");
    }
    std::atomic<int> sum{0};
    jobs.parallelFor(1000, [&](size_t begin, size_t end) { sum += static_cast<int>(end - begin); });
    require(sum == 1000, "pula działa dalej po wyjątku");
}

// function_ref.h: wywołanie przez lambdę z przechwyceniem i przez zwykłą funkcję, puste odwołanie.
void functionRefTests() {
    int calls = 0;
    auto counted = [&calls](int x) {
        ++calls;
        return x * 3;
    };
    const Ref byLambda = counted;
    require(byLambda(4) == 12 && calls == 1, "lambda z przechwyceniem");
    const Ref byFunction = twice;
    require(byFunction(5) == 10, "zwykła funkcja");
    require(!Ref{} && byLambda, "puste odwołanie");
}

// Zegar pętli na sztucznym czasie: zwykła klatka, zacięcie (krok ograniczony, prawdziwy czas nie) i średni FPS.
void frameClockTests() {
    using namespace std::chrono_literals;
    FrameClock clock;
    FrameClock::Clock::time_point now{};
    clock.start(now);
    clock.tick(now += 10ms);
    require(clock.frame() == 1 && clock.delta() == TimeDelta{10.0} && clock.step() == clock.delta(), "zwykła klatka");
    require(clock.fps() == 0.0f, "FPS dopiero po pół sekundy");
    for (int i = 0; i < 49; ++i) clock.tick(now += 10ms);
    require(clock.fps() > 99.9f && clock.fps() < 100.1f, "50 klatek po 10 ms = 100 FPS");
    clock.tick(now += 3s);
    require(clock.delta() == TimeDelta{3000.0} && clock.step() == FrameClock::kMaxStep, "zacięcie nie daje ogromnego kroku");
}

// Jasność HDR: domyślnie z zapasu ekranu, wartości gry na stałe, zmienna środowiskowa wygrywa z grą.
void hdrLuminanceTests() {
    const HdrDisplay sdr{};
    const HdrDisplay tv{true, true, 4.0f};
    const HdrDisplay weak{true, true, 1.3f};   // monitor udający HDR
    HdrLuminance auto_;
    require(auto_.paperWhiteNits(tv) == 260.0f && auto_.peakNits(tv) == 4.0f * 203.0f, "szczyt z zapasu jasności ekranu");
    require(auto_.paperWhiteNits(weak) == 203.0f, "mały zapas - zwykła biel, bez przepalenia");
    require(auto_.peakNits(sdr) == auto_.paperWhiteNits(sdr), "bez HDR w systemie nic nie świeci jaśniej od bieli");
    HdrLuminance fixed;
    fixed.set(600.0f, 150.0f);
    require(fixed.peakNits(tv) == 600.0f && fixed.paperWhiteNits(weak) == 150.0f, "wartości podane przez grę");
    fixed.set(100.0f, 0.0f);
    require(fixed.paperWhiteNits(tv) == 100.0f, "biel papieru nie przekracza szczytu");
    setenv("ENGINE_HDR_PEAK", "900", 1);
    fixed.readEnvironment();
    fixed.set(500.0f, 0.0f);
    require(fixed.peakNits(tv) == 900.0f, "ENGINE_HDR_PEAK wygrywa z grą");
    unsetenv("ENGINE_HDR_PEAK");
}

// math.h takeWholeSteps: ułamki ruchu myszy sumują się, zamiast ginąć przy zamianie na int.
void wholeStepsTests() {
    float remainder = 0.0f;
    int moved = 0;
    for (int i = 0; i < 40; ++i) moved += takeWholeSteps(remainder, 0.25f);
    require(moved == 10, "40 ruchów po 0,25 piksela to 10 pikseli");
    for (int i = 0; i < 40; ++i) moved += takeWholeSteps(remainder, -0.25f);
    require(moved == 0 && remainder == 0.0f, "ruch z powrotem wraca do zera");
}

}  // namespace

// Uruchamia wszystkie zestawy; 0 - wszystko przeszło.
int main() {
    try {
        envTests();
        functionRefTests();
        byteReaderTests();
        jobSystemTests();
        frameClockTests();
        hdrLuminanceTests();
        wholeStepsTests();
    } catch (const std::exception& e) {
        std::cerr << "core_utility_tests: BŁĄD - " << e.what() << "\n";
        return 1;
    }
    std::cout << "core_utility_tests: OK\n";
    return 0;
}
