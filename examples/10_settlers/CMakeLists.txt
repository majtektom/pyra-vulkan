# Reguły niezależne od świata i grafiki: wspólne dla gry i testów bez okna.
add_library(settlers_economy STATIC
    settlers_defs.cpp
    production_planner.cpp
    road_network.cpp
    stock_ledger.cpp
)
target_include_directories(settlers_economy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/engine)

add_executable(10_settlers_example
    main.cpp
    # Definicje i zasoby
    settlers_assets.cpp
    # Symulacja świata (klasa World)
    world_create.cpp
    world_entities.cpp
    world_queries.cpp
    world_movement.cpp
    unit_crowd.cpp
    world_update.cpp
    world_jobs.cpp
    world_economy.cpp
    world_logistics.cpp
    world_settlers.cpp
    world_combat.cpp
    ai_planner.cpp
    ai_economy.cpp
    ai_placement.cpp
    ai_military.cpp
    world_roads.cpp
    transport.cpp
    transport_orders.cpp
    transport_dispatch.cpp
    transport_carrier.cpp
    world_save.cpp
    world_fog.cpp
    # Aplikacja (klasa SettlersApp)
    app_core.cpp
    app_menus.cpp
    app_input.cpp
    app_hud.cpp
    app_buildbar.cpp
    app_audio.cpp
    app_debug.cpp
    app_tests.cpp
    app_save.cpp
    app_stats.cpp
    app_economy.cpp
)
target_link_libraries(10_settlers_example PRIVATE engine3d settlers_economy)
