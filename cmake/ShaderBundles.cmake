# Kompilacja shaderów: wszystkie przez Slang (slangc, ProjectSettings.cmake) do SPIR-V.
#
# Wpis w add_shader_bundle: <wyjście>.<etap>.<język>=<plik źródłowy>@<funkcja wejścia>, np.
#   gtao.comp.slang=ao/gtao.slang@mainAo  ->  bin/shaders/ao/gtao.comp.spv z funkcji mainAo
# Etap: vert, frag, comp, tesc (hull), tese (domain). Wszystkie shadery są w natywnym Slangu (.slang) - rozszerzenie
# .hlsl włączałoby w slangc tryb zgodności z HLSL (inne reguły, np. zasięg zmiennych pętli), więc go nie przyjmujemy.
#
# Flagi slangc:
#   -fvk-use-entrypoint-name     - punkt wejścia w SPIR-V ma nazwę funkcji (silnik podaje "mainAo", "fragmentMain"),
#   -matrix-layout-column-major  - macierze kolumnowe jak w C++ (Matrix4) i w dotychczasowych shaderach,
#   -profile spirv_1_6           - SPIR-V 1.6 (Vulkan 1.3+); potrzebne możliwości (ray query, half, adresy buforów)
#                                  slangc dopisuje sam - ostrzeżenie o tym (41012) wyłączamy,
#   -warnings-disable 39001      - tekstura i sampler pod jednym numerem (binding) to celowo jeden deskryptor
#                                  "combined image sampler" (np. textures[] + globalSampler w globals.slang).

# Moduły wspólne (import) - CMake nie analizuje ich w shaderach, więc ich zmiana musi jawnie
# przebudować wszystkie shadery.
file(GLOB SHADER_INCLUDES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/../engine/shaders/shared/*/*.slang"   # shared/<przeznaczenie>/moduł.slang
    "${CMAKE_CURRENT_LIST_DIR}/../engine/shaders/*/*_common.slang")

function(add_shader_bundle bundle_name)
    set(bundle_output_dir ${SHADER_BINARY_ROOT}/${bundle_name})
    file(MAKE_DIRECTORY ${bundle_output_dir})

    set(bundle_outputs)
    set(bundle_list "")
    foreach(shader_spec IN LISTS ARGN)
        set(compiled_shader_name ${shader_spec})
        set(source_shader_name ${shader_spec})
        set(shader_entry_point main)

        string(FIND "${shader_spec}" "=" spec_equals_index)
        if(NOT spec_equals_index EQUAL -1)
            string(SUBSTRING "${shader_spec}" 0 ${spec_equals_index} compiled_shader_name)
            math(EXPR spec_value_start "${spec_equals_index} + 1")
            string(SUBSTRING "${shader_spec}" ${spec_value_start} -1 source_shader_name)
        endif()

        string(FIND "${source_shader_name}" "@" spec_entry_index)
        if(NOT spec_entry_index EQUAL -1)
            set(source_shader_name_with_entry ${source_shader_name})
            string(SUBSTRING "${source_shader_name_with_entry}" 0 ${spec_entry_index} source_shader_name)
            math(EXPR spec_entry_start "${spec_entry_index} + 1")
            string(SUBSTRING "${source_shader_name_with_entry}" ${spec_entry_start} -1 shader_entry_point)
        endif()

        string(FIND "${source_shader_name}" "/" source_shader_name_has_path)
        if(source_shader_name_has_path EQUAL -1)
            set(input_file ${SHADER_SOURCE_ROOT}/${bundle_name}/${source_shader_name})
        else()
            set(input_file ${SHADER_SOURCE_ROOT}/${source_shader_name})
        endif()
        get_filename_component(shader_language_extension ${compiled_shader_name} LAST_EXT)
        get_filename_component(shader_name_without_language ${compiled_shader_name} NAME_WLE)
        if(NOT shader_language_extension STREQUAL ".slang")
            message(FATAL_ERROR "Shader ${compiled_shader_name}: oczekiwano .slang (kompilator: slangc)")
        endif()
        get_filename_component(shader_stage_extension ${shader_name_without_language} LAST_EXT)

        if(shader_stage_extension STREQUAL ".vert")
            set(slang_stage vertex)
        elseif(shader_stage_extension STREQUAL ".frag")
            set(slang_stage fragment)
        elseif(shader_stage_extension STREQUAL ".comp")
            set(slang_stage compute)
        elseif(shader_stage_extension STREQUAL ".tesc")
            set(slang_stage hull)
        elseif(shader_stage_extension STREQUAL ".tese")
            set(slang_stage domain)
        else()
            message(FATAL_ERROR "Nieznany etap shadera: ${compiled_shader_name}")
        endif()

        set(output_file ${bundle_output_dir}/${shader_name_without_language}.spv)
        add_custom_command(
            OUTPUT ${output_file}
            COMMAND ${SLANGC_EXECUTABLE} ${input_file} -entry ${shader_entry_point} -stage ${slang_stage}
                    -target spirv -profile spirv_1_6 -I ${SHADER_SOURCE_ROOT}
                    -fvk-use-entrypoint-name -matrix-layout-column-major -warnings-disable 39001,41012
                    -o ${output_file}
            DEPENDS ${input_file} ${SHADER_INCLUDES}
            VERBATIM
        )
        list(APPEND bundle_outputs ${output_file})
        file(RELATIVE_PATH source_relative ${SHADER_SOURCE_ROOT} ${input_file})
        string(APPEND bundle_list "${shader_name_without_language}.spv ${slang_stage} ${shader_entry_point} ${source_relative}\n")
    endforeach()

    # Spis dla przeładowania shaderów w trakcie gry (render/shader_hot_reload.cpp): wynik, etap, funkcja, źródło.
    file(WRITE ${bundle_output_dir}/bundle.txt "${bundle_list}")

    add_custom_target(${bundle_name}_shaders DEPENDS ${bundle_outputs})
    add_dependencies(compile_shaders ${bundle_name}_shaders)

    set(${bundle_name}_SHADER_DIR ${bundle_output_dir} PARENT_SCOPE)
    set(${bundle_name}_SHADER_TARGET ${bundle_name}_shaders PARENT_SCOPE)
endfunction()
