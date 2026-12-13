# 11_rpg - RPG akcji z kamerą z trzeciej osoby. Katalogi = warstwy (opis w main.cpp),
# include zawsze z katalogiem: #include "world/rpg_world.h".
add_executable(11_rpg_example
    main.cpp
    # Symulacja (klasa World)
    world/world_core.cpp
    world/world_combat.cpp
    world/world_quest.cpp
    world/world_physics.cpp
    world/world_nav.cpp
    # Aplikacja (klasa RpgApp)
    app/app_core.cpp
    app/app_characters.cpp
    app/app_props.cpp
    app/app_lights.cpp
    app/app_effects.cpp
    app/app_camera.cpp
    app/app_hud.cpp
    app/app_menus.cpp
    app/app_terrain.cpp
    app/app_daynight.cpp
    app/app_vegetation.cpp
    # Testy
    test/app_tests.cpp
)
target_include_directories(11_rpg_example PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(11_rpg_example PRIVATE engine3d)
