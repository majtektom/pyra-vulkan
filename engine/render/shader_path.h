#pragma once
// Gdzie leżą shadery silnika - JEDNO miejsce dla całego kodu (renderer, dodatki, przykłady, hot reload).
//
// Źródła (.slang) są częścią silnika: engine/shaders/ (moduły wspólne w engine/shaders/shared/). CMake kompiluje je
// do SPIR-V w bin/shaders/ (cmake/ShaderBundles.cmake, ten sam podział na katalogi). Program czyta pliki .spv
// względem katalogu, z którego go uruchomiono (katalog główny repo albo paczki wydania), tak jak assets/.

#include <string>
#include <string_view>

namespace engine3d {

// Katalog skompilowanych shaderów (SPIR-V) - = PROJECT_SHADER_OUTPUT_DIR w cmake/ProjectSettings.cmake.
inline constexpr std::string_view kShaderBinaryDir = "bin/shaders";
// Katalog źródeł shaderów (.slang) - potrzebny tylko przy hot reload (kompilacja w trakcie gry).
inline constexpr std::string_view kShaderSourceDir = "engine/shaders";

// Ścieżka do skompilowanego shadera albo katalogu shaderów: shaderPath("ao/gtao.comp.spv")
// -> "bin/shaders/ao/gtao.comp.spv", shaderPath("skydome") -> "bin/shaders/skydome". Bez argumentu - sam katalog.
inline std::string shaderPath(std::string_view relative = {})
{
    std::string path(kShaderBinaryDir);
    if (!relative.empty()) {
        path += '/';
        path += relative;
    }
    return path;
}

} // namespace engine3d
