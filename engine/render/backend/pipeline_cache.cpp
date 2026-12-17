#include "render/backend/pipeline_cache.h"
#include "core/env.h"
#include "core/logger.h"

#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace engine3d::vk {

namespace {
// Jedna pamięć potoków na proces - ustawiana przez PipelineCacheFile::create, czytana przez pipelineCache().
VkPipelineCache gProcessCache = VK_NULL_HANDLE;

// Nazwa aplikacji ("engine3d: Gra") -> bezpieczna nazwa pliku ("engine3d_gra"). Osobny plik na grę,
// bo każda gra ma inne potoki, a jeden wspólny plik nadpisywałby się przy każdym starcie innej gry.
std::string sanitizeName(const std::string& name) {
    std::string out;
    for (const unsigned char c : name) {
        if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out.empty() ? std::string("engine3d") : out;
}

// Czy dane z pliku pochodzą z tej samej karty i sterownika? Porównujemy nagłówek, który sterownik
// zapisuje na początku danych (VkPipelineCacheHeaderVersionOne) z właściwościami bieżącej karty.
bool headerMatches(const std::vector<char>& data, const VkPhysicalDeviceProperties& props) {
    VkPipelineCacheHeaderVersionOne header{};
    if (data.size() < sizeof(header)) return false;
    std::memcpy(&header, data.data(), sizeof(header));
    return header.headerSize >= sizeof(header) && header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
           header.vendorID == props.vendorID && header.deviceID == props.deviceID &&
           std::memcmp(header.pipelineCacheUUID, props.pipelineCacheUUID, VK_UUID_SIZE) == 0;
}

// Wczytuje cały plik binarny; pusty wektor, gdy pliku nie ma albo nie da się go przeczytać.
std::vector<char> readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const std::streamsize size = in.tellg();
    if (size <= 0) return {};
    std::vector<char> data(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(data.data(), size)) return {};
    return data;
}
} // namespace

VkPipelineCache pipelineCache() { return gProcessCache; }

PipelineCacheFile::~PipelineCacheFile() { saveAndDestroy(); }

// Ścieżka pliku (zmienna środowiskowa albo cache/pipelines_<gra>.bin), wczytanie i kontrola nagłówka,
// potem vkCreatePipelineCache z danymi (albo pustą pamięcią, gdy plik nie pasuje).
void PipelineCacheFile::create(VkPhysicalDevice physicalDevice, VkDevice device, const std::string& appName) {
    device_ = device;
    const std::optional<std::string> envPath = env::string("ENGINE_PIPELINE_CACHE");   // "0" - bez pliku
    if (envPath && *envPath == "0") path_.clear();
    else if (envPath) path_ = *envPath;
    else path_ = "cache/pipelines_" + sanitizeName(appName) + ".bin";

    std::vector<char> data;
    if (!path_.empty()) {
        data = readFile(path_);
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physicalDevice, &props);
        if (!data.empty() && !headerMatches(data, props)) {
            LOG_INFO("Pamięć potoków {} pochodzi z innej karty/sterownika - budujemy ją od nowa", path_);
            data.clear();
        }
    }

    VkPipelineCacheCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    info.initialDataSize = data.size();
    info.pInitialData = data.empty() ? nullptr : data.data();
    if (vkCreatePipelineCache(device, &info, nullptr, &cache_) != VK_SUCCESS) {
        // Odrzucone dane: drugie podejście bez nich. Bez pamięci potoków silnik też działa, tylko wolniej startuje.
        info.initialDataSize = 0;
        info.pInitialData = nullptr;
        if (vkCreatePipelineCache(device, &info, nullptr, &cache_) != VK_SUCCESS) cache_ = VK_NULL_HANDLE;
        data.clear();
    }
    loadedBytes_ = data.size();
    gProcessCache = cache_;
    if (!path_.empty())
        LOG_INFO("Pamięć potoków: {} ({} KB wczytane)", path_, loadedBytes_ / 1024);
}

// vkGetPipelineCacheData dwa razy (rozmiar, potem dane), zapis do pliku .tmp i rename - przerwany zapis
// (awaria, zabicie procesu) nie zostawi uciętego pliku pod właściwą nazwą.
void PipelineCacheFile::saveAndDestroy() {
    if (cache_ == VK_NULL_HANDLE) return;
    if (!path_.empty()) {
        size_t size = 0;
        if (vkGetPipelineCacheData(device_, cache_, &size, nullptr) == VK_SUCCESS && size > 0) {
            std::vector<char> data(size);
            if (vkGetPipelineCacheData(device_, cache_, &size, data.data()) == VK_SUCCESS) {
                std::error_code ec;
                const std::filesystem::path target(path_);
                if (target.has_parent_path()) std::filesystem::create_directories(target.parent_path(), ec);
                const std::string tmp = path_ + ".tmp";
                bool ok = false;
                {
                    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                    ok = out && out.write(data.data(), static_cast<std::streamsize>(size)) && out.flush();
                }
                if (ok) std::filesystem::rename(tmp, target, ec);
                if (!ok || ec) LOG_WARN("Nie udało się zapisać pamięci potoków {}", path_);
            }
        }
    }
    vkDestroyPipelineCache(device_, cache_, nullptr);
    if (gProcessCache == cache_) gProcessCache = VK_NULL_HANDLE;
    cache_ = VK_NULL_HANDLE;
}

} // namespace engine3d::vk
