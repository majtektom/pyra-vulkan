#pragma once

/**
 * display_types.h - ustawienia obrazu wspólne dla publicznego Renderera i przebiegu końcowego: krzywa tonemapowania i
 * podgląd danych renderera.
 */
#include <cstdint>

namespace engine3d {

// Tonemapowanie (final_pass.h, engine/shaders/post/tonemap.slang): jak jasność sceny HDR zamienić na
// kolor ekranu 0..1. None - samo obcięcie (wygląd jak przed wprowadzeniem HDR), Aces - filmowa krzywa ACES,
// AgX - neutralniejsza krzywa z Blendera (jasne kolory blakną w stronę bieli).
enum class ToneMapping : uint32_t { None = 0, Aces = 1, AgX = 2 };

// Podgląd danych renderera zamiast obrazu (panel F6, Renderer::setDebugView, ENGINE_DEBUG_VIEW=<numer>).
// Numery = stałe kDebug* w engine/shaders/shared/frame/debug_views.slang. Widoki powierzchni (Albedo..Reflections) liczy
// shadeSurface - deferred i obiekty forward (szkło, woda) tak samo; Overdraw - G-Buffer i deferred (wymaga przebudowy
// potoków - zmieniać przez Engine::setRenderDebugView); ShadowMap i HdrLuminance - przebieg końcowy.
// W podglądzie tonemapowanie jest wyłączone (krzywa, ekspozycja, bloom i FXAA zmieniałyby wartości).
enum class RenderDebugView : uint32_t {
    None = 0,
    Albedo,             // kolor materiału (tekstura x kolor), bez światła
    Normals,            // normalna w świecie: x - czerwień, y - zieleń, z - błękit
    Depth,              // odległość od kamery (logarytmicznie: blisko biało)
    Roughness,          // chropowatość 0..1
    Metallic,           // metaliczność 0..1
    AmbientOcclusion,   // zasłonięcie otoczenia: mapa AO materiału x GTAO
    Emission,           // świecenie własne
    Clearcoat,          // siła lakieru
    LightingOnly,       // samo światło: wszystkie powierzchnie jasnoszare i matowe
    SunShadow,          // cień słońca (biel - oświetlone)
    ShadowCascades,     // kaskada cieni słońca: czerwona, zielona, niebieska, żółta
    Reflections,        // mapa otoczenia (IBL) w odbiciu lustrzanym
    Overdraw,           // ile razy shader G-Buffera policzył piksel (mapa cieplna; przezroczyste - czarne)
    ShadowMap,          // same mapy cieni: kaskady słońca i atlas świateł lokalnych
    HdrLuminance,       // mapa jasności HDR: szarości do bieli, kolory - ile razy jaśniej od bieli
    Count
};
// Czy podgląd zastępuje kolor powierzchni - liczy go shader oświetlenia (te same numery co kDebugLastSurfaceView w
// debug_views.slang). Dalsze podglądy rysuje sam przebieg końcowy.
[[nodiscard]] constexpr bool isSurfaceDebugView(RenderDebugView view) {
    return view != RenderDebugView::None && view <= RenderDebugView::Overdraw;
}
// Polska nazwa podglądu (lista w panelu F6).
[[nodiscard]] const char* renderDebugViewName(RenderDebugView view);

}  // namespace engine3d
