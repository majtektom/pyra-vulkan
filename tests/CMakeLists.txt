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
