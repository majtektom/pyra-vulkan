# 12_physics - plac zabaw silnika fizyki (engine/physics) z debugerem fizyki. Opis plików: physics_demo.h.
add_executable(12_physics_example
    main.cpp
    demo_scene.cpp
    demo_tools.cpp
    demo_hud.cpp
    demo_tests.cpp
    demo_vehicle.cpp
    demo_experiments.cpp
    demo_cloth.cpp
    demo_fracture.cpp
)
target_include_directories(12_physics_example PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(12_physics_example PRIVATE engine3d)
