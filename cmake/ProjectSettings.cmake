set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_CXX_FLAGS_DEBUG "-g -O0")
# -g1: tablice linii (bez pełnych informacji debuggera) - raport awarii pokazuje plik:linię. Binarki są przez to
# ~4x większe (gra ~5,6 MB, libengine3d.so ~12 MB); kod wykonywany jest ten sam, szybkość bez zmian.
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -g1 -DNDEBUG")
set(CMAKE_C_FLAGS_DEBUG "-g -O0")
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")

# printf/snprintf: argumenty przez "..." nie mają sprawdzanych typów - obiekt zamiast int dla %d kompiluje się bez
# słowa, a w grze kończy wywaleniem (tak było z Ref<T> w widoku debug). -Werror=format robi z tego błąd kompilacji.
add_compile_options(-Wformat -Werror=format)
# Nazwy funkcji binarki w zrzucie stosu po awarii (crash_handler: backtrace_symbols) - eksport symboli wykonywalnych.
set(CMAKE_ENABLE_EXPORTS ON)

# Katalog z binarkami i skompilowanymi shaderami (domyślnie <repo>/bin; skrypt wydania buduje gdzie indziej,
# żeby nie nadpisać binarek używanych na co dzień).
set(ENGINE3D_OUTPUT_DIR ${CMAKE_SOURCE_DIR}/bin CACHE PATH "Katalog wyjściowy binarek i shaderów")
set(PROJECT_OUTPUT_DIR ${ENGINE3D_OUTPUT_DIR})
set(PROJECT_SHADER_OUTPUT_DIR ${PROJECT_OUTPUT_DIR}/assets/shaders)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_OUTPUT_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_OUTPUT_DIR})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${PROJECT_OUTPUT_DIR})

foreach(config ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER ${config} config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${config_upper} ${PROJECT_OUTPUT_DIR})
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${config_upper} ${PROJECT_OUTPUT_DIR})
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${config_upper} ${PROJECT_OUTPUT_DIR})
endforeach()

find_package(Vulkan REQUIRED)
find_package(PkgConfig REQUIRED)

# SDL3
find_package(sdl3 CONFIG QUIET)
if(NOT sdl3_FOUND)
    pkg_check_modules(SDL3 IMPORTED_TARGET sdl3)
endif()
if(NOT SDL3_FOUND AND NOT TARGET PkgConfig::SDL3)
    message(FATAL_ERROR "SDL3 not found. Install libsdl3-dev or sdl3 package.")
endif()

# SDL3_ttf - rasteryzacja czcionek (wymagana; Fedora: SDL3_ttf-devel, Ubuntu: libsdl3-ttf-dev)
pkg_check_modules(SDL3_TTF REQUIRED IMPORTED_TARGET sdl3-ttf)
set(ENGINE3D_HAS_TTF 1)

# SDL3_image - wczytywanie obrazów (mapy wysokości, tekstury glTF; Fedora: SDL3_image-devel, Ubuntu: libsdl3-image-dev)
pkg_check_modules(SDL3_IMAGE REQUIRED IMPORTED_TARGET sdl3-image)

# KTX-Software / libktx is optional so existing builds work without the external package.
set(ENGINE3D_HAS_KTX 0)
set(ENGINE3D_KTX_BUNDLED 0)
set(ENGINE3D_KTX_ROOT "${CMAKE_SOURCE_DIR}/third_party/KTX-Software-5.0.0-rc2-Linux-x86_64")
if(EXISTS "${ENGINE3D_KTX_ROOT}/lib/cmake/ktx/KtxConfig.cmake")
    set(Ktx_DIR "${ENGINE3D_KTX_ROOT}/lib/cmake/ktx")
    set(ENGINE3D_KTX_BUNDLED 1)
endif()
find_package(Ktx CONFIG QUIET)
if(TARGET KTX::ktx)
    set(ENGINE3D_HAS_KTX 1)
    set(ENGINE3D_KTX_TARGET KTX::ktx)
else()
    find_path(ENGINE3D_KTX_INCLUDE_DIR NAMES ktx.h)
    find_library(ENGINE3D_KTX_LIBRARY NAMES ktx)
    if(ENGINE3D_KTX_INCLUDE_DIR AND ENGINE3D_KTX_LIBRARY)
        set(ENGINE3D_HAS_KTX 1)
        add_library(engine3d_ktx UNKNOWN IMPORTED)
        set_target_properties(engine3d_ktx PROPERTIES
            IMPORTED_LOCATION "${ENGINE3D_KTX_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${ENGINE3D_KTX_INCLUDE_DIR}")
        set(ENGINE3D_KTX_TARGET engine3d_ktx)
    else()
        message(STATUS "KTX-Software not found; .ktx2 textures will report an install hint")
    endif()
endif()

# Binarki szukają libengine3d.so we własnym katalogu ($ORIGIN) - katalog bin/ można przenieść w dowolne miejsce.
# ENGINE3D_PORTABLE=ON (paczka dla innych, tools/build_release.sh): libstdc++ i libgcc wkompilowane statycznie,
# więc u odbiorcy nie jest potrzebna ta sama wersja kompilatora C++. Biblioteka C (glibc) zostaje dynamiczna -
# o zgodności decyduje system, na którym budujemy (dlatego wydanie budujemy w starszym kontenerze Ubuntu).
option(ENGINE3D_PORTABLE "Statyczne libstdc++/libgcc (paczka do przekazania)" OFF)
if(ENGINE3D_PORTABLE)
    add_link_options(-static-libstdc++ -static-libgcc)
endif()
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")

set(SHADER_SOURCE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders)
set(SHADER_BINARY_ROOT ${PROJECT_SHADER_OUTPUT_DIR})

find_program(GLSLC_EXECUTABLE NAMES glslc)
find_program(GLSLANG_VALIDATOR_EXECUTABLE NAMES glslangValidator)
find_program(SLANGC_EXECUTABLE NAMES slangc)
find_program(DXC_EXECUTABLE NAMES dxc)

if(GLSLC_EXECUTABLE)
    set(GLSL_SHADER_COMPILER ${GLSLC_EXECUTABLE})
    set(GLSL_SHADER_COMPILER_MODE glslc)
elseif(GLSLANG_VALIDATOR_EXECUTABLE)
    set(GLSL_SHADER_COMPILER ${GLSLANG_VALIDATOR_EXECUTABLE})
    set(GLSL_SHADER_COMPILER_MODE glslangValidator)
else()
    message(FATAL_ERROR "Neither glslc nor glslangValidator was found in PATH")
endif()

include(${CMAKE_CURRENT_LIST_DIR}/ShaderBundles.cmake)
