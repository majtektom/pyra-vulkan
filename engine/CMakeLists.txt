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
    app/benchmark.cpp
    app/engine.cpp
    app/json_map.cpp
    core/asset_registry.cpp
    core/component.cpp
    core/entity.cpp
    # Komponenty ECS (dane)
    scene/mesh_component.cpp
    render/mesh_manager.cpp
    camera/camera_component.cpp
    camera/camera_controller.cpp
    camera/fly_camera.cpp
    camera/camera_picking.cpp
    camera/rts_camera_controller.cpp
    core/mesh_builder.cpp
    core/mesh_lod.cpp
    core/mesh_simplify.cpp
    app/game_settings.cpp
    feature/ai/nav_grid.cpp
    feature/ai/crowd.cpp
    feature/audio/audio_system.cpp
    feature/audio/stb_vorbis_impl.cpp
    platform/platform.cpp
    platform/gamepad_device.cpp
    platform/gamepad_mapper.cpp
    platform/image_loader.cpp
    core/crash_handler.cpp
    render/renderer_core.cpp
    render/renderer_shadow_pass.cpp
    render/sun_shadow_cascades.cpp
    render/local_shadows.cpp
    render/renderer_gbuffer_pass.cpp
    render/renderer_deferred_pass.cpp
    render/renderer_tonemap.cpp
    render/renderer_quality.cpp
    render/bloom.cpp
    render/final_pass.cpp
    render/ambient_occlusion.cpp
    render/occlusion_culler.cpp
    render/fog_of_war.cpp
    render/screenshot_writer.cpp
    render/renderer_effects.cpp
    render/renderer_scene_copy.cpp
    render/renderer_overlay_pass.cpp
    render/renderer_textures.cpp
    render/renderer_impostor_bake.cpp
    render/renderer_raytracing.cpp
    render/ray_tracer.cpp
    render/ray_tracer_scene.cpp
    render/ray_tracer_passes.cpp
    render/renderer_ibl.cpp
    render/image_based_lighting.cpp
    render/renderer_lights.cpp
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
    object/sky_sun.cpp
    object/skydome_renderer.cpp
    object/cloud_noise.cpp
    object/sky_atmosphere.cpp
    object/ocean_renderer.cpp
    object/ocean_spectrum.cpp
    object/ocean_waves.cpp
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
    feature/gui/gamepad_help.cpp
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
    default.vert.slang=default.slang@vertexMain
    default.frag.slang=default.slang@fragmentMain
)
add_shader_bundle(
    text_overlay
    text.vert.slang=text.slang@vertexMain
    text.frag.slang=text.slang@fragmentMain
)
add_shader_bundle(
    grid
    grid.vert.slang=grid.slang@vertexMain
    grid.frag.slang=grid.slang@fragmentMain
)
add_shader_bundle(
    skybox
    skybox.vert.slang=skybox.slang@vertexMain
    skybox.frag.slang=skybox.slang@fragmentMain
)
# "skinned" shader removed — skinning goes through gbuffer_skinned in deferred pipeline

add_shader_bundle(
    terrain
    terrain.vert.slang=terrain.slang@vertexMain
    terrain.frag.slang=terrain.slang@fragmentMain
    terrain.tesc.slang=terrain.slang@hullMain
    terrain.tese.slang=terrain.slang@domainMain
    terrain_no_tess.vert.slang=terrain.slang@vertexMainNoTess
)

add_shader_bundle(
    displacement
    displacement.vert.slang=displacement.slang@vertexMain
    displacement.frag.slang=displacement.slang@fragmentMain
    displacement.tesc.slang=displacement.slang@hullMain
    displacement.tese.slang=displacement.slang@domainMain
    displacement_no_tess.vert.slang=displacement.slang@vertexMainNoTess
)

add_shader_bundle(
    displacement_shadow
    displacement_shadow.vert.slang=displacement_shadow.slang@vertexMain
    displacement_shadow.tesc.slang=displacement_shadow.slang@hullMain
    displacement_shadow.tese.slang=displacement_shadow.slang@domainMain
    displacement_shadow.frag.slang=displacement_shadow.slang@fragmentMain
)

add_shader_bundle(
    impostor_bake
    impostor_bake.vert.slang=impostor_bake.slang@vertexMain
    impostor_bake.frag.slang=impostor_bake.slang@fragmentMain
)

add_shader_bundle(
    particle
    particle.vert.slang=particle.slang@vertexMain
    particle.frag.slang=particle.slang@fragmentMain
)

add_shader_bundle(
    sprite
    sprite.vert.slang=sprite.slang@vertexMain
    sprite.frag.slang=sprite.slang@fragmentMain
)

add_shader_bundle(
    skydome
    skydome.vert.slang=skydome.slang@vertexMain
    skydome.frag.slang=skydome.slang@fragmentMain
    skydome_half.frag.slang=skydome.slang@fragmentHalf
    skydome_upscale.frag.slang=skydome.slang@fragmentUpscale
    skydome_clouds.frag.slang=skydome.slang@fragmentClouds
    skydome_lut.comp.slang=skydome.slang@mainSkyLut
)

add_shader_bundle(
    ocean
    ocean.vert.slang=ocean.slang@vertexMain
    ocean.frag.slang=ocean.slang@fragmentMain
    ocean_reflect.frag.slang=ocean.slang@reflectionMain
    ocean_reflect_rt.frag.slang=ocean.slang@reflectionRtMain
    ocean_underwater.frag.slang=ocean.slang@underwaterMain
    ocean_fullscreen.vert.slang=ocean.slang@fullscreenVertexMain
    ocean_underwater_absorb.frag.slang=ocean.slang@underwaterAbsorbMain
    ocean_underwater_scatter.frag.slang=ocean.slang@underwaterScatterMain
    ocean_fft_rows.comp.slang=ocean_fft.slang@mainFftRows
    ocean_fft_columns.comp.slang=ocean_fft.slang@mainFftColumns
    ocean_mips.comp.slang=ocean_mips.slang@mainDownsample
    ocean_probe.comp.slang=ocean_probe.slang@mainSurfaceHeight
)

add_shader_bundle(
    shadow_depth
    shadow_depth.vert.slang=shadow_depth.slang@vertexMain
    shadow_depth.frag.slang=shadow_depth.slang@fragmentMain
)

add_shader_bundle(
    terrain_shadow
    terrain_shadow.vert.slang=terrain_shadow.slang@vertexMain
    terrain_shadow.tesc.slang=terrain_shadow.slang@hullMain
    terrain_shadow.tese.slang=terrain_shadow.slang@domainMain
    terrain_shadow.frag.slang=terrain_shadow.slang@fragmentMain
)

add_shader_bundle(
    shadow_depth_skinned
    shadow_depth_skinned.vert.slang=shadow_depth_skinned.slang@vertexMain
    shadow_depth_skinned.frag.slang=shadow_depth_skinned.slang@fragmentMain
)

add_shader_bundle(
    gbuffer
    gbuffer.vert.slang=gbuffer.slang@vertexMain
    gbuffer.frag.slang=gbuffer.slang@fragmentMain
    gbuffer_opaque.frag.slang=gbuffer.slang@fragmentOpaqueMain
)

add_shader_bundle(
    gbuffer_skinned
    gbuffer_skinned.vert.slang=gbuffer/gbuffer_skinned.slang@vertexMain
    gbuffer_skinned.frag.slang=gbuffer/gbuffer_skinned.slang@fragmentMain
)

add_shader_bundle(
    deferred
    deferred.vert.slang=deferred.slang@vertexMain
    deferred.frag.slang=deferred.slang@fragmentMain
)

add_shader_bundle(
    post
    tonemap.vert.slang=tonemap.slang@vertexMain
    tonemap.frag.slang=tonemap.slang@fragmentMain
    bloom_prefilter.frag.slang=bloom.slang@prefilterMain
    bloom_blur.frag.slang=bloom.slang@blurMain
)

add_shader_bundle(
    vegetation
    vegetation.vert.slang=vegetation.slang@vertexMain
    vegetation.frag.slang=vegetation.slang@fragmentMain
)

add_shader_bundle(
    space
    space_sky.vert.slang=space_sky.slang@vertexMain
    space_sky.frag.slang=space_sky.slang@fragmentMain
    atmosphere.vert.slang=atmosphere.slang@vertexMain
    atmosphere.frag.slang=atmosphere.slang@fragmentMain
)

add_shader_bundle(
    shape_overlay
    shape_overlay.vert.slang=shape_overlay.slang@vertexMain
    shape_overlay.frag.slang=shape_overlay.slang@fragmentMain
)

add_shader_bundle(
    ao
    gtao.comp.slang=ao/gtao.slang@mainAo
    gtao_blur.comp.slang=ao/gtao.slang@mainBlur
    gtao_half_depth.comp.slang=ao/gtao.slang@mainHalfDepth
)

# Śledzenie promieni (ray query, RayTracer - render/ray_tracer*.cpp): cienie, oświetlenie i odbicia RT.
add_shader_bundle(
    rt
    rt_shadows.comp.slang=rt/rt_shadows.slang@mainShadows
    rt_shadow_window.comp.slang=rt/rt_shadow_window.slang@mainShadowWindow
    rt_shadow_blur.comp.slang=rt/rt_shadow_blur.slang@mainShadowBlur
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
    ibl_prefilter.comp.slang=ibl/ibl_prefilter.slang@mainPrefilter
    ibl_sh.comp.slang=ibl/ibl_prefilter.slang@mainSh
)

add_shader_bundle(
    lighting
    light_cluster_build.comp.slang=lighting/light_cluster_build.slang@mainClusters
)

add_shader_bundle(
    occlusion
    depth_tiles.comp.slang=occlusion/depth_tiles.slang@main
)

add_shader_bundle(
    fog
    fog_volume.comp.slang=fog/fog_volume.slang@main
    fog_column_depth.comp.slang=fog/fog_volume.slang@mainColumnDepth
    fog_column_spread.comp.slang=fog/fog_volume.slang@mainColumnSpread
    fog_composite.vert.slang=fog/fog_composite.slang@vertexMain
    fog_composite.frag.slang=fog/fog_composite.slang@fragmentMain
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

# Shadery: źródła w engine/shaders/, SPIR-V w bin/shaders/... - kod bierze ścieżkę z shaderPath (render/shader_path.h),
# względnie od katalogu, z którego uruchamia się grę.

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


# Wszystkie paczki shaderów (cel zbiorczy z ShaderBundles.cmake) - nowa paczka nie wymaga dopisania tutaj, a budowa jednego
# przykładu nie zostawia starych plików .spv.
add_dependencies(engine3d compile_shaders)
