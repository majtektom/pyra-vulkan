// Testy małych narzędzi z core/ bez okna i GPU: env.h (jedna zasada zmiennych środowiskowych) i function_ref.h
// (odwołanie tylko do nazwanych obiektów - tymczasowa lambda nie może się skompilować).
#include "core/env.h"
#include "core/function_ref.h"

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

}  // namespace

// Uruchamia oba zestawy; 0 - wszystko przeszło.
int main() {
    try {
        envTests();
        functionRefTests();
    } catch (const std::exception& e) {
        std::cerr << "core_utility_tests: BŁĄD - " << e.what() << "\n";
        return 1;
    }
    std::cout << "core_utility_tests: OK\n";
    return 0;
}
