# Osadnicy - układ katalogów (warstwy od najprostszej):
#   model/      dane obiektów gry (Unit, Building, Flag...) - bez silnika i grafiki
#   rules/      reguły i balans bez świata i grafiki - biblioteka settlers_rules
#   world/      symulacja (klasa World), logistics/ - transport towarów, territory/ - granice,
#   ai/         komputerowy przeciwnik, app/ - aplikacja (wejście, HUD, dźwięk), test/ - testy UI
# Include zawsze z katalogiem: #include "rules/settlers_defs.h".

# Reguły niezależne od świata i grafiki: wspólne dla gry i testów bez okna (tests/settlers_*_tests.cpp),
# które dzięki temu kompilują się i działają bez silnika, SDL i Vulkana.
add_library(settlers_rules STATIC
    rules/settlers_defs.cpp
    rules/production_planner.cpp
)
target_include_directories(settlers_rules PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/engine)

add_executable(10_settlers_example
    main.cpp
    # Symulacja świata (klasa World)
    world/world_create.cpp
    world/world_entities.cpp
    world/world_queries.cpp
    world/world_movement.cpp
    world/world_roads.cpp
    world/world_save.cpp
    world/world_fog.cpp
    world/world_update.cpp
    world/world_jobs.cpp
    world/world_economy.cpp
    world/world_logistics.cpp
    world/world_settlers.cpp
    world/world_combat.cpp
    world/unit_crowd.cpp
    # Transport towarów (klasa Transport)
    logistics/transport.cpp
    logistics/transport_orders.cpp
    logistics/transport_dispatch.cpp
    logistics/transport_carrier.cpp
    # Terytorium (klasa Territory)
    territory/territory.cpp
    territory/territory_capture.cpp
    # Komputerowy przeciwnik (klasa AiPlanner)
    ai/ai_planner.cpp
    ai/ai_economy.cpp
    ai/ai_placement.cpp
    ai/ai_military.cpp
    # Aplikacja (klasa SettlersApp)
    app/app_core.cpp
    app/app_menus.cpp
    app/app_input.cpp
    app/app_hud.cpp
    app/app_buildbar.cpp
    app/app_audio.cpp
    app/app_particles.cpp
    app/app_debug.cpp
    app/app_autoplay.cpp
    app/app_save.cpp
    app/app_economy.cpp
    app/settlers_assets.cpp
    app/game_stats.cpp
    app/stats_panel.cpp
    # Testy UI (SETTLERS_UITEST)
    test/app_tests.cpp
    test/tests_economy.cpp
    test/tests_military.cpp
    test/tests_systems.cpp
)
target_link_libraries(10_settlers_example PRIVATE engine3d settlers_rules)
