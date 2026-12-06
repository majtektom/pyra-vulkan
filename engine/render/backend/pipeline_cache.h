#pragma once

#include <vulkan/vulkan.h>
#include <string>

namespace engine3d::vk {

/**
 * @brief Trwała pamięć potoków (VkPipelineCache) zapisywana na dysk między uruchomieniami.
 *
 * Utworzenie potoku = kompilacja SPIR-V do kodu maszynowego karty przez sterownik. Przy kilkudziesięciu potokach
 * (materiały, cienie, teren, mgła, GUI) to dziesiątki-setki milisekund przy KAŻDYM starcie. VkPipelineCache
 * zapamiętuje wyniki kompilacji: przy następnym uruchomieniu sterownik znajduje je po skrócie stanu potoku
 * i tylko kopiuje gotowy kod.
 *
 * Dane z pliku są nieprzenośne - pasują tylko do tej samej karty i wersji sterownika. Nagłówek danych
 * (VkPipelineCacheHeaderVersionOne: vendorID, deviceID, pipelineCacheUUID) sprawdzamy sami przed podaniem do
 * Vulkana: niezgodny plik (nowy sterownik, inna karta) pomijamy, a sterownik zbuduje pamięć od nowa.
 * Specyfikacja każe sterownikowi samemu odrzucać złe dane, ale uszkodzony plik to częsta przyczyna awarii
 * w praktyce - podwójna kontrola nic nie kosztuje.
 *
 * Plik: `cache/pipelines_<aplikacja>.bin` względem katalogu roboczego (jak `save/` i `crash/`).
 * `ENGINE_PIPELINE_CACHE=0` - bez pliku (sama pamięć w trakcie działania), `ENGINE_PIPELINE_CACHE=<ścieżka>` - inny plik.
 */
class PipelineCacheFile {
public:
    PipelineCacheFile() = default;
    ~PipelineCacheFile();
    PipelineCacheFile(const PipelineCacheFile&) = delete;
    PipelineCacheFile& operator=(const PipelineCacheFile&) = delete;

    // Tworzy VkPipelineCache - z danymi z pliku, jeśli plik istnieje i pasuje do karty `physicalDevice`.
    // Rejestruje go jako wspólną pamięć potoków procesu (pipelineCache()).
    void create(VkPhysicalDevice physicalDevice, VkDevice device, const std::string& appName);
    // Zapisuje bieżącą zawartość na dysk (atomowo: plik tymczasowy + rename) i niszczy obiekt Vulkana.
    // Wołać przed vkDestroyDevice.
    void saveAndDestroy();

    [[nodiscard]] VkPipelineCache handle() const { return cache_; }
    // Ile bajtów wczytano z pliku (0 - pierwsze uruchomienie albo plik odrzucony) - do logu i testów.
    [[nodiscard]] size_t loadedBytes() const { return loadedBytes_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkPipelineCache cache_ = VK_NULL_HANDLE;
    std::string path_;          // pusty = bez zapisu na dysk
    size_t loadedBytes_ = 0;
};

// Wspólna pamięć potoków procesu (silnik ma jedno urządzenie). Używają jej GraphicsPipelineBuilder::build
// i createComputePipeline - nowe miejsce tworzące potok podaje pipelineCache() zamiast VK_NULL_HANDLE.
// VK_NULL_HANDLE przed utworzeniem urządzenia (Vulkan dopuszcza brak pamięci potoków).
VkPipelineCache pipelineCache();

} // namespace engine3d::vk
