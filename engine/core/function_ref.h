#pragma once

/**
 * function_ref.h - FunctionRef<R(Args...)>: niewłaścicielskie odwołanie do czegoś, co da się wywołać (lambda,
 * funkcja, obiekt z operator()).
 *
 * Po co, skoro jest std::function? std::function KOPIUJE przekazaną lambdę (czasem na stercie) i wymaga ciężkiego
 * nagłówka <functional>. Gdy funkcja tylko wywołuje przekazany kod w trakcie swojego działania i go nie zapamiętuje
 * (np. "sprawdź każdy obiekt tą regułą"), wystarczy wskaźnik na obiekt + wskaźnik na funkcję, która go wywoła -
 * dwa słowa, bez alokacji.
 *
 * ZASADA: FunctionRef NIE przedłuża życia lambdy - wolno go używać tylko w trakcie wywołania funkcji, która go
 * dostała; nie wolno go zapamiętać (pole klasy, kolejka zadań). Dlatego przyjmuje tylko NAZWANY obiekt (lvalue):
 *
 *   auto test = [this](const RenderPacket& p) { return alphaTested(p); };
 *   rayTracer.buildScene(..., test);              // dobrze - test żyje do końca bloku
 *   FunctionRef<bool()> f = [] { return true; };  // błąd kompilacji - lambda zniknęłaby po średniku
 *
 * Zwykła funkcja (wskaźnik) żyje zawsze, więc ma osobny konstruktor.
 */
#include <type_traits>
#include <utility>

namespace engine3d {

template <class Signature>
class FunctionRef;

template <class R, class... Args>
class FunctionRef<R(Args...)> {
public:
    FunctionRef() = default;

    // Odwołanie do nazwanego obiektu wywoływalnego (lambda w zmiennej, obiekt z operator()). Obiekt musi żyć dłużej
    // niż to odwołanie.
    template <class F>
        requires(!std::is_same_v<std::remove_cv_t<F>, FunctionRef> && !std::is_function_v<F> &&
                 std::is_invocable_r_v<R, F&, Args...>)
    FunctionRef(F& f)  // NOLINT: niejawna zamiana z lambdy - jak std::function
        : object_(const_cast<void*>(static_cast<const void*>(std::addressof(f)))),
          call_([](void* object, Args... args) -> R {
              return (*static_cast<F*>(object))(std::forward<Args>(args)...);
          }) {}
    // Tymczasowy obiekt (lambda wpisana wprost w wywołanie) - zabronione: odwołanie wisiałoby po końcu wyrażenia.
    template <class F>
        requires(!std::is_same_v<std::remove_cvref_t<F>, FunctionRef> && !std::is_lvalue_reference_v<F> &&
                 !std::is_pointer_v<std::remove_cvref_t<F>>)
    FunctionRef(F&&) = delete;
    // Zwykła funkcja - żyje przez cały program, więc wystarczy zapamiętać jej adres.
    FunctionRef(R (*function)(Args...))  // NOLINT: niejawna zamiana z funkcji
        : object_(reinterpret_cast<void*>(function)),
          call_([](void* object, Args... args) -> R {
              return reinterpret_cast<R (*)(Args...)>(object)(std::forward<Args>(args)...);
          }) {}

    // Wywołanie przekazanego kodu.
    R operator()(Args... args) const { return call_(object_, std::forward<Args>(args)...); }
    // Czy odwołanie wskazuje na coś (domyślnie puste).
    explicit operator bool() const { return call_ != nullptr; }

private:
    void* object_ = nullptr;
    R (*call_)(void*, Args...) = nullptr;
};

}  // namespace engine3d
