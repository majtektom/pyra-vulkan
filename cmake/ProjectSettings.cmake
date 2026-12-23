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
# Zwykły zestaw ostrzeżeń: nieużyte zmienne, porównania liczb ze znakiem i bez, brak zwracanej wartości... Build ma być
# bez ostrzeżeń, inaczej nowe giną wśród starych. Pominięte: nieużyte parametry (puste metody interfejsów) i pola
# struktur bez wartości (struktury Vulkana wypełniamy tylko częściowo, reszta jest zerem).
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

# Sanitizery - program sam zgłasza błędy pamięci (address + undefined) albo wyścigi wątków (thread). 2-10x wolniej, więc
# w osobnym katalogu: cmake -S . -B build-asan -DENGINE3D_SANITIZE=address -DENGINE3D_OUTPUT_DIR=$PWD/build-asan/bin
# (GCC potrzebuje pakietu libasan/libubsan/libtsan, Clang ma je w compiler-rt: -DCMAKE_CXX_COMPILER=clang++).
set(ENGINE3D_SANITIZE "" CACHE STRING "Sanitizer: puste (wyłączony), address albo thread")
set_property(CACHE ENGINE3D_SANITIZE PROPERTY STRINGS "" address thread)
if(ENGINE3D_SANITIZE STREQUAL "address")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
elseif(ENGINE3D_SANITIZE STREQUAL "thread")
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
elseif(ENGINE3D_SANITIZE)
    message(FATAL_ERROR "ENGINE3D_SANITIZE=${ENGINE3D_SANITIZE} - dozwolone: address, thread albo puste")
endif()
# Nazwy funkcji binarki w zrzucie stosu po awarii (crash_handler: backtrace_symbols) - eksport symboli wykonywalnych.
set(CMAKE_ENABLE_EXPORTS ON)

# Katalog z binarkami i skompilowanymi shaderami (domyślnie <repo>/bin; skrypt wydania buduje gdzie indziej,
# żeby nie nadpisać binarek używanych na co dzień).
set(ENGINE3D_OUTPUT_DIR ${CMAKE_SOURCE_DIR}/bin CACHE PATH "Katalog wyjściowy binarek i shaderów")
set(PROJECT_OUTPUT_DIR ${ENGINE3D_OUTPUT_DIR})
set(PROJECT_SHADER_OUTPUT_DIR ${PROJECT_OUTPUT_DIR}/shaders)   # = kShaderBinaryDir w engine/render/shader_path.h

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

# Optymalizacje całego programu (opcjonalne, dłuższe budowanie - pomiary w changelog.md, wersja 0.9):
# ENGINE3D_LTO=ON - optymalizacja przy łączeniu (LTO): kompilator widzi wszystkie pliki biblioteki naraz i może
#   wstawiać funkcje z jednego pliku .cpp do drugiego (bez LTO każdy plik kompiluje się osobno).
# ENGINE3D_PGO=generate|use - optymalizacja z profilu (PGO), dwa przebiegi w TYM SAMYM katalogu budowania:
#   1) generate: binarki zliczają, które gałęzie i funkcje są gorące (wolniejsze, piszą pliki .gcda),
#   2) uruchomić typowe scenariusze (tools/pgo_train.sh),
#   3) use: kompilator układa kod wg zebranego profilu (gorące ścieżki razem, rzadkie gałęzie na bok).
#   Profil leży w ENGINE3D_PGO_DIR. Po zmianach w kodzie profil starzeje się - funkcje bez profilu kompilują się
#   jak zwykle (-fprofile-partial-training), więc stary profil nie psuje wyniku, najwyżej mniej daje.
option(ENGINE3D_LTO "Optymalizacja przy łączeniu (LTO)" OFF)
set(ENGINE3D_PGO "" CACHE STRING "Optymalizacja z profilu: puste, generate albo use")
set_property(CACHE ENGINE3D_PGO PROPERTY STRINGS "" generate use)
set(ENGINE3D_PGO_DIR ${CMAKE_BINARY_DIR}/pgo-profile CACHE PATH "Katalog profilu PGO (pliki .gcda)")
if(ENGINE3D_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ENGINE3D_LTO_OK OUTPUT ENGINE3D_LTO_ERROR LANGUAGES CXX)
    if(ENGINE3D_LTO_OK)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            # Łączenie LTO na wszystkich rdzeniach (domyślnie GCC dzieli pracę, ale uruchamia ją szeregowo).
            add_link_options(-flto=auto)
        endif()
    else()
        message(WARNING "LTO niedostępne: ${ENGINE3D_LTO_ERROR}")
    endif()
endif()
if(ENGINE3D_PGO STREQUAL "generate")
    # -fprofile-update=atomic: liczniki zwiększane atomowo - fizyka i tłum liczą na wielu wątkach naraz.
    add_compile_options(-fprofile-generate=${ENGINE3D_PGO_DIR} -fprofile-update=atomic)
    add_link_options(-fprofile-generate=${ENGINE3D_PGO_DIR})
elseif(ENGINE3D_PGO STREQUAL "use")
    add_compile_options(-fprofile-use=${ENGINE3D_PGO_DIR} -fprofile-partial-training -fprofile-correction -Wno-missing-profile)
    add_link_options(-fprofile-use=${ENGINE3D_PGO_DIR})
elseif(NOT ENGINE3D_PGO STREQUAL "")
    message(FATAL_ERROR "ENGINE3D_PGO: dozwolone generate albo use, podano '${ENGINE3D_PGO}'")
endif()

set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "$ORIGIN")

set(SHADER_SOURCE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/engine/shaders)   # shadery są częścią silnika
set(SHADER_BINARY_ROOT ${PROJECT_SHADER_OUTPUT_DIR})

# Shadery kompiluje wyłącznie Slang (slangc): pliki *.slang oraz starsze *.hlsl (Slang czyta składnię HLSL).
# Najpierw kopia z tools/install_slang.sh (third_party/slang-<wersja>/), potem PATH (np. Vulkan SDK).
file(GLOB _slang_bin_dirs "${CMAKE_CURRENT_SOURCE_DIR}/third_party/slang-*/bin")
find_program(SLANGC_EXECUTABLE NAMES slangc HINTS ${_slang_bin_dirs})
if(NOT SLANGC_EXECUTABLE)
    message(FATAL_ERROR "Brak kompilatora shaderów slangc - uruchom tools/install_slang.sh (pobiera go do third_party/)")
endif()
message(STATUS "Kompilator shaderów: ${SLANGC_EXECUTABLE}")

include(${CMAKE_CURRENT_LIST_DIR}/ShaderBundles.cmake)
