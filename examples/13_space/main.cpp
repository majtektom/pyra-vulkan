// 13_space - "Szlak Orbitalny": lot kosmiczny od wyrzutni do lądowania na innej planecie.
//
// Gracz prowadzi trzystopniową rakietę: start z wyrzutni, zakręt grawitacyjny, wejście na orbitę, okno startowe, przelot
// międzyplanetarny z korektą kursu, hamowanie i lądowanie na nogach. Wszystko według prawdziwej mechaniki orbitalnej, a ruch
// statku (ciąg, opór, obroty, kontakty, zaczepy wyrzutni, odrzucane stopnie, rozbicie) liczy silnik fizyki engine3d_physics.
//
// WARSTWY
//   sim/  symulacja bez okna i GPU (biblioteka space_sim, testy: tests/space_tests.cpp)
//     dvec3.h          wektory double                    kepler.*          orbity, propagacja, Lambert
//     bodies.*         gwiazda, planety, strefy wpływu   planet_terrain.*  kształt i kolor powierzchni, kafle
//     trajectory.*     prognoza toru, węzły manewru      planner.cpp       manewry wokół jednego ciała, spotkanie, nachylenie
//                                                        planner_transfer.cpp przeloty między ciałami, korekty
//                                                        planner_assist.cpp asysta grawitacyjna, korekta przez cały tor
//     vessel.*         stopnie, paliwo, wzór Ciołkowskiego
//     flight_sim.*     lot: fizyka w ruchomym układzie odniesienia, przyspieszenie czasu
//     flight_vessel.cpp bryły, wyrzutnia, kolidery terenu  flight_control.cpp siły i stabilizacja
//     autopilot.*      start, manewry, cała misja; autopilot_landing.cpp - lądowanie, autopilot_dock.cpp - cumowanie
//   app/  grafika, wejście, HUD, mapa (space_app.h - mapa plików)
//
// DOKUMENTACJA: doc/README.md (równania, gdzie co jest liczone, podręcznik pilota)
//
// TRYBY (zmienne środowiskowe)
//   SPACE_TEST=1              test w oknie: lot ręczny, mapa, kamera, cała misja autopilota tam i z powrotem, "koniec, błędów: N"
//   SPACE_START=pad|orbit|high|polar|target|moon|landing|surface|moonsurface|return|home|dock|inner|ash|innersurface|ashsurface|sky   miejsce startu (zrzuty ekranu, ćwiczenie lądowania)
//   SPACE_MAP=1 (albo odległość widoku w km), SPACE_AUTO=1, SPACE_HELP=1, SPACE_CAM=yaw,pitch,odl, SPACE_NOHUD=1, SPACE_DEBUG=1, SPACE_SPEED=<x>
#include "app/space_app.h"

int main() {
    space::SpaceApp app;
    if (!app.initialize()) return 1;
    app.run();
    return 0;
}
