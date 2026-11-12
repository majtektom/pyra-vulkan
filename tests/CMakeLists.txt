add_executable(scene_hierarchy_tests
    scene_hierarchy_tests.cpp
)

target_link_libraries(scene_hierarchy_tests
    PRIVATE
        engine3d
)

add_test(
    NAME scene_hierarchy_tests
    COMMAND scene_hierarchy_tests
)

# Reguły gospodarki i trasy mają działać bez uruchamiania silnika / SDL / Vulkan.
add_executable(settlers_economy_tests settlers_economy_tests.cpp)
target_link_libraries(settlers_economy_tests PRIVATE settlers_economy)
add_test(NAME settlers_economy_tests COMMAND settlers_economy_tests)

add_executable(settlers_repair_tests settlers_repair_tests.cpp)
target_link_libraries(settlers_repair_tests PRIVATE settlers_economy)
add_test(NAME settlers_repair_tests COMMAND settlers_repair_tests)

# Kontrakt zgłoszeń i odzyskiwania zasobów bez wymagania GPU / okna.
add_executable(queue_timeline_tests queue_timeline_tests.cpp)
target_include_directories(queue_timeline_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(queue_timeline_tests PRIVATE Vulkan::Headers)
add_test(NAME queue_timeline_tests COMMAND queue_timeline_tests)

add_executable(game_settings_tests game_settings_tests.cpp)
target_link_libraries(game_settings_tests PRIVATE engine3d)
add_test(NAME game_settings_tests COMMAND game_settings_tests)

add_executable(resource_retirement_tests resource_retirement_tests.cpp)
target_include_directories(resource_retirement_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
add_test(NAME resource_retirement_tests COMMAND resource_retirement_tests)
