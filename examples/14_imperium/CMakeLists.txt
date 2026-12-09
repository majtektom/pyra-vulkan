# Imperium Przekładni - układ katalogów (warstwy od najprostszej):
#   rules/      tabele balansu (towary, budynki, technologie, klasy, epoki)
#   model/      dane obiektów symulacji
#   world/      symulacja (klasa World) - bez okna i silnika renderującego
#   ai/         komputerowy gracz (rywal i bot autoplay)
#   app/        aplikacja: grafika, wejście, HUD, dźwięk; test/ - test UI
# Include zawsze z katalogiem: #include "rules/imp_defs.h". Plan gry: doc/plan.md.

# Symulacja bez okna: wspólna dla gry i testów bez GPU (tests/imperium_tests.cpp).
add_library(imperium_sim STATIC
    rules/imp_defs.cpp
    world/world_map.cpp
    world/world_roads.cpp
    world/world_build.cpp
    world/world_transport.cpp
    world/world_production.cpp
    world/world_population.cpp
    world/world_science.cpp
    world/world_update.cpp
    world/world_save.cpp
    ai/rival_ai.cpp
)
target_include_directories(imperium_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/engine)

add_executable(14_imperium_example
    main.cpp
    app/app_core.cpp
    app/app_assets.cpp
    app/app_view.cpp
    app/app_input.cpp
    app/app_hud.cpp
    app/app_tests.cpp
)
target_link_libraries(14_imperium_example PRIVATE engine3d imperium_sim)
