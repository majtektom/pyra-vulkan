# Wspólny interfejs równoległości (nagłówkowy): TaskSystem. Konkretną pulę wątków daje engine3d, a moduły
# zależą tylko od tego interfejsu. Dzięki temu nie ma osobnej puli w każdej bibliotece.
add_library(engine3d_threading INTERFACE)
target_include_directories(engine3d_threading INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})

# Osobna biblioteka profilowania (*.so): Profiler i PROFILE_SCOPE. Nie zależy od reszty silnika - może jej
# używać zarówno engine3d, jak i sam silnik fizyki albo testy bez okna.
add_library(engine3d_profiling SHARED
    profiling/profiler.cpp
)
target_include_directories(engine3d_profiling PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Silnik fizyki: własna biblioteka (*.so), zależy od core/math.h i lekkiej biblioteki profilowania.
# Dzięki temu testy (tests/physics_tests) i symulacje gier działają bez okna i Vulkana.
add_library(engine3d_physics SHARED
    physics/collision.cpp
    physics/physics_world.cpp
    physics/contact_solver_wide.cpp
    physics/ragdoll.cpp
    physics/character_controller.cpp
    physics/physics_debug.cpp
    physics/aabb_tree.cpp
    physics/triangle_mesh.cpp
    physics/convex_hull.cpp
    physics/compound_shape.cpp
    physics/gjk.cpp
    physics/vehicle.cpp
    physics/cloth.cpp
    physics/fracture.cpp
)
set_target_properties(engine3d_physics PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(engine3d_physics PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(engine3d_physics PUBLIC engine3d_threading engine3d_profiling)

add_library(engine3d SHARED
    core/logger.cpp
    core/benchmark.cpp
    core/engine.cpp
    core/engine_map.cpp
    core/asset_registry.cpp
    core/component.cpp
    core/entity.cpp
    # Komponenty ECS (dane)
    core/mesh_component.cpp
    core/mesh_manager.cpp
    camera/camera_component.cpp
    camera/camera_controller.cpp
    camera/fly_camera.cpp
    camera/camera_picking.cpp
    camera/rts_camera_controller.cpp
    core/mesh_builder.cpp
    core/mesh_lod.cpp
    core/game_settings.cpp
    feature/ai/nav_grid.cpp
    feature/ai/crowd.cpp
    feature/audio/audio_system.cpp
    feature/audio/stb_vorbis_impl.cpp
    platform/platform.cpp
    platform/image_loader.cpp
    core/crash_handler.cpp
    render/renderer_core.cpp
    render/renderer_shadow_pass.cpp
    render/renderer_gbuffer_pass.cpp
    render/renderer_deferred_pass.cpp
    render/renderer_tonemap.cpp
    render/renderer_bloom.cpp
    render/renderer_scene_copy.cpp
    render/renderer_overlay_pass.cpp
    render/renderer_textures.cpp
    render/renderer_impostor_bake.cpp
    render/renderer_occlusion.cpp
    render/renderer_ao.cpp
    render/renderer_raytracing.cpp
    render/renderer_rt_passes.cpp
    render/renderer_ibl.cpp
    render/renderer_lights.cpp
    render/renderer_fog_of_war.cpp
    render/vulkan_util.cpp
    render/descriptor_layouts.cpp
    render/pipeline_builder.cpp
    render/texture_asset_loader.cpp
    render/material_manager.cpp
    render/material_compiler.cpp
    render/opaque_pass.cpp
    render/transparent_pass.cpp
    render/packet_draw.cpp
    render/material_system.cpp
    render/shader_hot_reload.cpp
    render/backend/debug_utils.cpp
    render/backend/gpu_profiler.cpp
    render/backend/pipeline_cache.cpp
    render/backend/vulkan_context.cpp
    render/backend/vulkan_image.cpp
    render/backend/vulkan_resources.cpp
    render/backend/ray_tracing.cpp
    render/backend/vulkan_swapchain.cpp
    object/model_3ds.cpp
    object/model_md2.cpp
    object/gltf/model_gltf.cpp
    object/gltf/gltf_animator.cpp
    object/gltf/gltf_ragdoll.cpp
    object/static_model.cpp
    object/impostor.cpp
    object/grid_renderer.cpp
    object/skybox_renderer.cpp
    object/skydome_renderer.cpp
    object/sky_atmosphere.cpp
    object/ocean_renderer.cpp
    object/terrain/terrain.cpp
    object/terrain/terrain_index_generator.cpp
    object/terrain/terrain_heightmap_generator.cpp
    object/terrain/terrain_placement_system.cpp
    object/terrain/terrain_system.cpp
    object/terrain/terrain_component.cpp
    object/terrain/terrain_loader.cpp
    object/terrain/terrain_layers.cpp
    feature/particle/particle_event.cpp
    feature/particle/emitter.cpp
    feature/particle/system.cpp
    feature/sprite/sprite.cpp
    feature/font/font_manager.cpp
    feature/font/font_atlas_loader.cpp
    feature/font/text_overlay_renderer.cpp
    feature/gui/gui.cpp
    feature/gui/gui_button.cpp
    feature/gui/gui_input_text.cpp
    feature/gui/gui_list_box.cpp
    feature/gui/gui_static_text.cpp
    feature/gui/gui_check_box.cpp
    feature/gui/gui_combo_box.cpp
    feature/gui/gui_memo.cpp
    feature/gui/gui_track_bar.cpp
    feature/gui/gui_scroll_bar.cpp
    feature/gui/gui_pixel_icon.cpp
    feature/gui/gui_toolbar.cpp
    feature/gui/game_settings_window.cpp
    feature/gui/render_debug_window.cpp
    feature/gui/debug_lines_overlay.cpp
    feature/gui/shape_overlay.cpp
    feature/space/space_sky.cpp
    feature/gui/gui_tabs.cpp
    feature/gui/gui_graph.cpp
    feature/gui/gui_image.cpp
    feature/gui/gui_renderer.cpp
    feature/fog/volumetric_fog_renderer.cpp
    scene/scene.cpp
    scene/camera_extraction_system.cpp
    scene/light_system.cpp
    scene/render_frame_prep_system.cpp
    scene/render_cells.cpp
    scene/render_extraction_system.cpp
    object/vegetation/vegetation_system.cpp
    scene/transform_system.cpp
    scene/scene_manager.cpp
)

add_shader_bundle(
    default
    default.vert.hlsl=default.hlsl@vertexMain
    default.frag.hlsl=default.hlsl@fragmentMain
)
add_shader_bundle(
    text_overlay
    text.vert.hlsl=text.hlsl@vertexMain
    text.frag.hlsl=text.hlsl@fragmentMain
)
add_shader_bundle(
    grid
    grid.vert.hlsl=grid.hlsl@vertexMain
    grid.frag.hlsl=grid.hlsl@fragmentMain
)
add_shader_bundle(
    skybox
    skybox.vert.hlsl=skybox.hlsl@vertexMain
    skybox.frag.hlsl=skybox.hlsl@fragmentMain
)
# "skinned" shader removed — skinning goes through gbuffer_skinned in deferred pipeline

add_shader_bundle(
    terrain
    terrain.vert.hlsl=terrain.hlsl@vertexMain
    terrain.frag.hlsl=terrain.hlsl@fragmentMain
    terrain.tesc.hlsl=terrain.hlsl@hullMain
    terrain.tese.hlsl=terrain.hlsl@domainMain
    terrain_no_tess.vert.hlsl=terrain.hlsl@vertexMainNoTess
)

add_shader_bundle(
    displacement
    displacement.vert.hlsl=displacement.hlsl@vertexMain
    displacement.frag.hlsl=displacement.hlsl@fragmentMain
    displacement.tesc.hlsl=displacement.hlsl@hullMain
    displacement.tese.hlsl=displacement.hlsl@domainMain
    displacement_no_tess.vert.hlsl=displacement.hlsl@vertexMainNoTess
)

add_shader_bundle(
    displacement_shadow
    displacement_shadow.vert.hlsl=displacement_shadow.hlsl@vertexMain
    displacement_shadow.tesc.hlsl=displacement_shadow.hlsl@hullMain
    displacement_shadow.tese.hlsl=displacement_shadow.hlsl@domainMain
    displacement_shadow.frag.hlsl=displacement_shadow.hlsl@fragmentMain
)

add_shader_bundle(
    impostor_bake
    impostor_bake.vert.hlsl=impostor_bake.hlsl@vertexMain
    impostor_bake.frag.hlsl=impostor_bake.hlsl@fragmentMain
)

add_shader_bundle(
    particle
    particle.vert.hlsl=particle.hlsl@vertexMain
    particle.frag.hlsl=particle.hlsl@fragmentMain
)

add_shader_bundle(
    sprite
    sprite.vert.hlsl=sprite.hlsl@vertexMain
    sprite.frag.hlsl=sprite.hlsl@fragmentMain
)

add_shader_bundle(
    skydome
    skydome.vert.hlsl=skydome.hlsl@vertexMain
    skydome.frag.hlsl=skydome.hlsl@fragmentMain
    skydome_clouds.frag.hlsl=skydome.hlsl@fragmentClouds
    skydome_lut.comp.hlsl=skydome.hlsl@mainSkyLut
)

add_shader_bundle(
    ocean
    ocean.vert.hlsl=ocean.hlsl@vertexMain
    ocean.frag.hlsl=ocean.hlsl@fragmentMain
)

add_shader_bundle(
    shadow_depth
    shadow_depth.vert.hlsl=shadow_depth.hlsl@vertexMain
    shadow_depth.frag.hlsl=shadow_depth.hlsl@fragmentMain
)

add_shader_bundle(
    terrain_shadow
    terrain_shadow.vert.hlsl=terrain_shadow.hlsl@vertexMain
    terrain_shadow.tesc.hlsl=terrain_shadow.hlsl@hullMain
    terrain_shadow.tese.hlsl=terrain_shadow.hlsl@domainMain
    terrain_shadow.frag.hlsl=terrain_shadow.hlsl@fragmentMain
)

add_shader_bundle(
    shadow_depth_skinned
    shadow_depth_skinned.vert.hlsl=shadow_depth_skinned.hlsl@vertexMain
    shadow_depth_skinned.frag.hlsl=shadow_depth_skinned.hlsl@fragmentMain
)

add_shader_bundle(
    gbuffer
    gbuffer.vert.hlsl=gbuffer.hlsl@vertexMain
    gbuffer.frag.hlsl=gbuffer.hlsl@fragmentMain
)

add_shader_bundle(
    gbuffer_skinned
    gbuffer_skinned.vert.hlsl=gbuffer/gbuffer_skinned.hlsl@vertexMain
    gbuffer_skinned.frag.hlsl=gbuffer/gbuffer_skinned.hlsl@fragmentMain
)

add_shader_bundle(
    deferred
    deferred.vert.hlsl=deferred.hlsl@vertexMain
    deferred.frag.hlsl=deferred.hlsl@fragmentMain
)

add_shader_bundle(
    post
    tonemap.vert.hlsl=tonemap.hlsl@vertexMain
    tonemap.frag.hlsl=tonemap.hlsl@fragmentMain
    bloom_prefilter.frag.hlsl=bloom.hlsl@prefilterMain
    bloom_blur.frag.hlsl=bloom.hlsl@blurMain
)

add_shader_bundle(
    vegetation
    vegetation.vert.hlsl=vegetation.hlsl@vertexMain
    vegetation.frag.hlsl=vegetation.hlsl@fragmentMain
)

add_shader_bundle(
    space
    space_sky.vert.hlsl=space_sky.hlsl@vertexMain
    space_sky.frag.hlsl=space_sky.hlsl@fragmentMain
    atmosphere.vert.hlsl=atmosphere.hlsl@vertexMain
    atmosphere.frag.hlsl=atmosphere.hlsl@fragmentMain
)

add_shader_bundle(
    shape_overlay
    shape_overlay.vert.hlsl=shape_overlay.hlsl@vertexMain
    shape_overlay.frag.hlsl=shape_overlay.hlsl@fragmentMain
)

add_shader_bundle(
    ao
    gtao.comp.hlsl=ao/gtao.hlsl@mainAo
    gtao_blur.comp.hlsl=ao/gtao.hlsl@mainBlur
)

# Śledzenie promieni (ray query, renderer_raytracing.cpp / renderer_rt_passes.cpp): cienie i oświetlenie RT.
add_shader_bundle(
    rt
    rt_shadows.comp.slang=rt/rt_shadows.slang@mainShadows
    rt_skin.comp.slang=rt/rt_skin.slang@mainSkin
    rt_gi_trace.comp.slang=rt/rt_gi.slang@mainTrace
    rt_gi_shade.comp.slang=rt/rt_gi_denoise.slang@mainShade
    rt_gi_temporal.comp.slang=rt/rt_gi_denoise.slang@mainTemporal
    rt_gi_filter.comp.slang=rt/rt_gi_denoise.slang@mainFilter
    rt_reflect.comp.slang=rt/rt_reflect.slang@mainReflect
    rt_reflect_temporal.comp.slang=rt/rt_reflect_denoise.slang@mainReflectTemporal
    rt_reflect_filter.comp.slang=rt/rt_reflect_denoise.slang@mainReflectFilter
)

add_shader_bundle(
    ibl
    ibl_prefilter.comp.hlsl=ibl/ibl_prefilter.hlsl@mainPrefilter
    ibl_sh.comp.hlsl=ibl/ibl_prefilter.hlsl@mainSh
)

add_shader_bundle(
    lighting
    light_cluster_build.comp.hlsl=lighting/light_cluster_build.hlsl@mainClusters
)

add_shader_bundle(
    occlusion
    depth_tiles.comp.hlsl=occlusion/depth_tiles.hlsl@main
)

add_shader_bundle(
    fog
    fog_volume.comp.hlsl=fog/fog_volume.hlsl@main
    fog_composite.vert.hlsl=fog/fog_composite.hlsl@vertexMain
    fog_composite.frag.hlsl=fog/fog_composite.hlsl@fragmentMain
)

target_compile_definitions(engine3d PUBLIC ENGINE3D_HAS_TTF=${ENGINE3D_HAS_TTF})
target_compile_definitions(engine3d PRIVATE ENGINE3D_HAS_KTX=${ENGINE3D_HAS_KTX})
# Przeładowanie shaderów na żywo (shader_hot_reload.cpp) kompiluje tym samym slangc co build.
target_compile_definitions(engine3d PRIVATE ENGINE3D_SLANGC="${SLANGC_EXECUTABLE}")
target_link_libraries(engine3d PRIVATE PkgConfig::SDL3_TTF PkgConfig::SDL3_IMAGE)
target_link_libraries(engine3d PUBLIC engine3d_physics engine3d_profiling engine3d_threading)
if(ENGINE3D_HAS_KTX)
    target_link_libraries(engine3d PRIVATE ${ENGINE3D_KTX_TARGET})
    if(ENGINE3D_KTX_BUNDLED)
        # KTX release bundle ships libktx as a shared object. Place its SONAME beside
        # engine3d so programs launched from bin/ resolve it through the existing $ORIGIN RPATH.
        add_custom_command(TARGET engine3d POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${ENGINE3D_KTX_TARGET}>"
                "${PROJECT_OUTPUT_DIR}/libktx.so.5"
            COMMENT "Copying bundled libktx runtime to ${PROJECT_OUTPUT_DIR}"
            VERBATIM
        )
    endif()
endif()

# Shadery ładowane są względnie: bin/assets/shaders/... (od katalogu, z którego uruchamia się grę).

target_include_directories(engine3d
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

if(TARGET PkgConfig::SDL3)
    target_link_libraries(engine3d PUBLIC PkgConfig::SDL3)
else()
    target_link_libraries(engine3d PUBLIC sdl3::sdl3)
endif()


find_package(Threads REQUIRED)

target_link_libraries(engine3d
    PUBLIC
        Vulkan::Vulkan
        Threads::Threads
)


add_dependencies(engine3d text_overlay_shaders grid_shaders skybox_shaders default_shaders terrain_shaders particle_shaders sprite_shaders skydome_shaders ocean_shaders shadow_depth_shaders shadow_depth_skinned_shaders gbuffer_shaders deferred_shaders post_shaders gbuffer_skinned_shaders vegetation_shaders fog_shaders)
