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
target_link_libraries(settlers_economy_tests PRIVATE settlers_rules)
add_test(NAME settlers_economy_tests COMMAND settlers_economy_tests)

add_executable(settlers_repair_tests settlers_repair_tests.cpp)
target_link_libraries(settlers_repair_tests PRIVATE settlers_rules)
add_test(NAME settlers_repair_tests COMMAND settlers_repair_tests)

# Kontrakt zgłoszeń i odzyskiwania zasobów bez wymagania GPU / okna.
add_executable(queue_timeline_tests queue_timeline_tests.cpp)
target_include_directories(queue_timeline_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(queue_timeline_tests PRIVATE Vulkan::Headers)
add_test(NAME queue_timeline_tests COMMAND queue_timeline_tests)

add_executable(game_settings_tests game_settings_tests.cpp)
target_link_libraries(game_settings_tests PRIVATE engine3d)
add_test(NAME game_settings_tests COMMAND game_settings_tests)

add_executable(core_utility_tests core_utility_tests.cpp)
target_include_directories(core_utility_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
add_test(NAME core_utility_tests COMMAND core_utility_tests)

add_executable(resource_retirement_tests resource_retirement_tests.cpp)
target_include_directories(resource_retirement_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
add_test(NAME resource_retirement_tests COMMAND resource_retirement_tests)

add_executable(validation_config_tests validation_config_tests.cpp)
target_include_directories(validation_config_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(validation_config_tests PRIVATE Vulkan::Headers)
add_test(NAME validation_config_tests COMMAND validation_config_tests)

# Własność obrazu, widoków i alokacji VMA; mockowane API Vulkan, bez GPU.
add_executable(vulkan_image_tests
    vulkan_image_tests.cpp
    ${PROJECT_SOURCE_DIR}/engine/render/backend/vulkan_image.cpp
    ${PROJECT_SOURCE_DIR}/engine/render/backend/debug_utils.cpp)
target_include_directories(vulkan_image_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(vulkan_image_tests PRIVATE Vulkan::Headers)
add_test(NAME vulkan_image_tests COMMAND vulkan_image_tests)

# Binarka jest zawsze budowana. Test CTest jest opcjonalny: wymaga GPU, warstwy walidacyjnej i menedżera okien.
add_executable(synchronization_validation_gpu_tests synchronization_validation_gpu_tests.cpp)
target_link_libraries(synchronization_validation_gpu_tests PRIVATE engine3d)
option(ENGINE3D_ENABLE_GPU_TESTS "Register windowed Vulkan validation regression tests" OFF)
if(ENGINE3D_ENABLE_GPU_TESTS)
    add_test(NAME synchronization_validation_gpu_tests COMMAND synchronization_validation_gpu_tests)
    set_tests_properties(synchronization_validation_gpu_tests PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        ENVIRONMENT "ENGINE_VALIDATION=1;ENGINE_SYNC_VALIDATION=1;SDL_AUDIO_DRIVER=dummy"
        LABELS "gpu;validation"
        TIMEOUT 180
        RUN_SERIAL TRUE)
endif()

# Testy opóźnionego odczytu, zawijania licznika i niezależnych zakresów query; bez GPU.
add_executable(gpu_profiler_tests gpu_profiler_tests.cpp
    ${PROJECT_SOURCE_DIR}/engine/render/backend/gpu_profiler.cpp
    ${PROJECT_SOURCE_DIR}/engine/render/backend/debug_utils.cpp
    ${PROJECT_SOURCE_DIR}/engine/core/logger.cpp)
target_include_directories(gpu_profiler_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
target_link_libraries(gpu_profiler_tests PRIVATE Vulkan::Headers)
add_test(NAME gpu_profiler_tests COMMAND gpu_profiler_tests)

# Własny silnik fizyki - bez okna i GPU.
add_executable(physics_tests physics_tests.cpp)
target_link_libraries(physics_tests PRIVATE engine3d_physics)
add_test(NAME physics_tests COMMAND physics_tests)

# Emiter cząsteczek (CPU) - bez okna i GPU.
add_executable(particle_tests particle_tests.cpp)
target_link_libraries(particle_tests PRIVATE engine3d)
add_test(NAME particle_tests COMMAND particle_tests)

# Gra 13_space: mechanika orbitalna, lot w silniku fizyki, autopilot - bez okna i GPU.
add_executable(space_tests space_tests.cpp)
target_link_libraries(space_tests PRIVATE space_sim)
add_test(NAME space_tests COMMAND space_tests)

add_executable(graphics_quality_tests graphics_quality_tests.cpp)
target_link_libraries(graphics_quality_tests PRIVATE engine3d)
add_test(NAME graphics_quality_tests COMMAND graphics_quality_tests)

add_executable(mesh_lod_tests mesh_lod_tests.cpp)
target_link_libraries(mesh_lod_tests PRIVATE engine3d)
add_test(NAME mesh_lod_tests COMMAND mesh_lod_tests)

# Widmo fal oceanu z wiatru (JONSWAP) - bez okna i GPU.
add_executable(ocean_spectrum_tests ocean_spectrum_tests.cpp ${PROJECT_SOURCE_DIR}/engine/object/ocean_spectrum.cpp)
target_include_directories(ocean_spectrum_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
add_test(NAME ocean_spectrum_tests COMMAND ocean_spectrum_tests)

add_executable(impostor_tests impostor_tests.cpp)
target_link_libraries(impostor_tests PRIVATE engine3d)
add_test(NAME impostor_tests COMMAND impostor_tests)

add_executable(occlusion_tests occlusion_tests.cpp)
target_link_libraries(occlusion_tests PRIVATE engine3d)
add_test(NAME occlusion_tests COMMAND occlusion_tests)

# Listy paczek klatki (RenderScene): geometria BVH niezależna od cieni - bez okna i GPU.
add_executable(render_scene_tests render_scene_tests.cpp)
target_link_libraries(render_scene_tests PRIVATE engine3d)
add_test(NAME render_scene_tests COMMAND render_scene_tests)

# Kaskady słońca i przydział map cieni światłom lokalnym - bez okna i GPU.
add_executable(shadow_math_tests shadow_math_tests.cpp)
target_link_libraries(shadow_math_tests PRIVATE engine3d)
add_test(NAME shadow_math_tests COMMAND shadow_math_tests)

# Tekstury szumu chmur - bez okna i GPU.
add_executable(cloud_noise_tests cloud_noise_tests.cpp)
target_link_libraries(cloud_noise_tests PRIVATE engine3d)
add_test(NAME cloud_noise_tests COMMAND cloud_noise_tests)

# Wczytywanie plików 3DS, MD2, TGA i DDS: poprawne, ucięte i uszkodzone - bez okna i GPU.
add_executable(asset_loader_tests asset_loader_tests.cpp)
target_link_libraries(asset_loader_tests PRIVATE engine3d)
add_test(NAME asset_loader_tests COMMAND asset_loader_tests WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")

# Symulacja „Imperium Przekładni” (14_imperium) - bez okna i GPU.
add_executable(imperium_tests imperium_tests.cpp)
target_link_libraries(imperium_tests PRIVATE imperium_sim)
add_test(NAME imperium_tests COMMAND imperium_tests)

# Statystyka pomiaru wydajności (ENGINE_BENCHMARK) - bez okna i GPU.
add_executable(benchmark_tests benchmark_tests.cpp ${PROJECT_SOURCE_DIR}/engine/app/benchmark.cpp)
target_include_directories(benchmark_tests PRIVATE ${PROJECT_SOURCE_DIR}/engine)
add_test(NAME benchmark_tests COMMAND benchmark_tests)

# Kierunek zależności między katalogami silnika (np. engine/core nie dołącza niczego z render/).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    add_test(NAME layers_check COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_layers.py)
    # Odnośniki między rozdziałami dokumentacji.
    add_test(NAME docs_check COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/build_docs.py check)
endif()

# Pliki glTF: typy liczb, układ na przemian, animacje, uszkodzone pliki - bez okna i GPU.
add_executable(gltf_tests gltf_tests.cpp)
target_link_libraries(gltf_tests PRIVATE engine3d)
add_test(NAME gltf_tests COMMAND gltf_tests)

# Teren: mapa wysokości z obrazu, granice węzłów, generatory - bez okna i GPU.
add_executable(terrain_tests terrain_tests.cpp)
target_link_libraries(terrain_tests PRIVATE engine3d)
add_test(NAME terrain_tests COMMAND terrain_tests)

# Przeładowanie shaderów: inotify i slangc na plikach tymczasowych - bez okna i GPU.
add_executable(shader_hot_reload_tests shader_hot_reload_tests.cpp)
target_link_libraries(shader_hot_reload_tests PRIVATE engine3d)
add_test(NAME shader_hot_reload_tests COMMAND shader_hot_reload_tests)

# Okna GUI i atlas czcionki - bez okna i GPU.
if(ENGINE3D_HAS_TTF)
    add_executable(gui_text_tests gui_text_tests.cpp)
    target_link_libraries(gui_text_tests PRIVATE engine3d PkgConfig::SDL3_TTF)
    add_test(NAME gui_text_tests COMMAND gui_text_tests WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endif()

# Pad: układ przycisków, kursor z gałki, podłączanie w trakcie gry (wirtualny pad SDL, bez okna)
add_executable(gamepad_tests gamepad_tests.cpp)
target_link_libraries(gamepad_tests PRIVATE engine3d)
add_test(NAME gamepad_tests COMMAND gamepad_tests)
