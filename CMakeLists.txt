cmake_minimum_required(VERSION 3.20)

project(engine3d_examples LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type: Debug or Release" FORCE)
endif()
# Literówka w typie (np. "Release~") po cichu dawałaby build bez optymalizacji i bez NDEBUG (czyli z walidacją Vulkana).
if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|Release|RelWithDebInfo|MinSizeRel)$")
    message(FATAL_ERROR "Nieznany CMAKE_BUILD_TYPE='${CMAKE_BUILD_TYPE}' - użyj -DCMAKE_BUILD_TYPE=Release albo Debug")
endif()

include(cmake/ProjectSettings.cmake)

enable_testing()

add_custom_target(compile_shaders ALL)

# Dokumentacja w PDF: cmake --build build --target docs -> dist/dokumentacja-engine3d.pdf (nie wchodzi do zwykłego budowania).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    add_custom_target(docs COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/build_docs.py USES_TERMINAL)
endif()

add_subdirectory(engine)
add_subdirectory(examples)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
