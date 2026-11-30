# 13_space - "Szlak Orbitalny": lot kosmiczny z mechaniką orbitalną na silniku fizyki. Opis plików: main.cpp.

# Symulacja bez okna i GPU (orbity, rakieta, fizyka lotu, autopilot) - osobna biblioteka, żeby testować ją w ctest.
add_library(space_sim STATIC
    sim/kepler.cpp
    sim/bodies.cpp
    sim/ephemeris.cpp
    sim/planet_terrain.cpp
    sim/trajectory.cpp
    sim/trajectory_perturbed.cpp
    sim/gravity.cpp
    sim/vessel.cpp
    sim/flight_sim.cpp
    sim/flight_control.cpp
    sim/flight_vessel.cpp
    sim/flight_dock.cpp
    sim/flight_record.cpp
    sim/planner.cpp
    sim/planner_transfer.cpp
    sim/planner_assist.cpp
    sim/planner_refine.cpp
    sim/planner_lagrange.cpp
    sim/lagrange.cpp
    sim/autopilot.cpp
    sim/autopilot_landing.cpp
    sim/autopilot_dock.cpp
)
target_include_directories(space_sim PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(space_sim PUBLIC engine3d_physics)

add_executable(13_space_example
    main.cpp
    app/app_core.cpp
    app/app_missions.cpp
    app/app_tutorial.cpp
    app/app_save.cpp
    app/app_input.cpp
    app/app_camera.cpp
    app/app_vessel.cpp
    app/app_effects.cpp
    app/app_hud.cpp
    app/app_navball.cpp
    app/app_map.cpp
    app/app_node_editor.cpp
    app/app_menus.cpp
    app/app_tests.cpp
    app/planet_renderer.cpp
)
target_include_directories(13_space_example PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(13_space_example PRIVATE engine3d space_sim)

# Narzędzie diagnostyczne bez okna: czy plan przelotu (klawisz O) dociera do celu w pełnym modelu - tools/plan_check.cpp.
add_executable(space_plan_check tools/plan_check.cpp)
target_link_libraries(space_plan_check PRIVATE space_sim)
