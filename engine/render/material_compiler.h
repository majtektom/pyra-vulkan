#pragma once

#include <atomic>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/backend/vulkan_context.h"
#include "render/render_types.h"
#include "render/backend/resource_retirement.h"

namespace engine3d {

/**
 * @brief Kompilator materiałów (Material Compiler).
 * 
 * Odpowiada za tłumaczenie wysokopoziomowych stanów materiałów (klas Material)
 * na niskopoziomowe obiekty potoków graficznych Vulkan (VkPipeline). 
 * 
 * Klasa implementuje wzorzec pamięci podręcznej (Pipeline Cache), aby zapobiec 
 * nadmiarowemu i kosztownemu tworzeniu tych samych potoków (które w Vulkanie 
 * wymagają kompilacji kodu SPIR-V przez sterownik karty graficznej). Kluczem cache 
 * jest unikalny stan renderowania (np. użyty shader, tryb blendingu, test głębi, culling).
 */
class MaterialCompiler {
public:
    /**
     * @brief Inicjalizuje kompilator materiałów.
     * @param context Wskaźnik do kontekstu Vulkana (zarządzanie urządzeniem).
     * @param colorFormat Format bufora koloru (niezbędny przy tworzeniu potoku bez RenderPass w Vulkan 1.3/Dynamic Rendering).
     * @param depthFormat Format bufora głębi.
     */
    MaterialCompiler(std::shared_ptr<VulkanContext> context, VkFormat colorFormat, VkFormat depthFormat);
    
    /**
     * @brief Niszczy kompilator i zwalnia wszystkie skompilowane potoki oraz układy deskryptorów.
     */
    ~MaterialCompiler();

    /**
     * @brief Aktualizuje formaty buforów docelowych (używane np. przy zmianie rozmiaru okna lub renderowania do tekstury).
     */
    void setFormats(VkFormat colorFormat, VkFormat depthFormat) {
        settings_.colorFormat = colorFormat;
        settings_.depthFormat = depthFormat;
    }

    /**
     * @brief Zwraca potok (VkPipeline i VkPipelineLayout) dla zadanego materiału.
     * 
     * Jeśli potok o danej konfiguracji stanów (blend mode, test głębi itp.) 
     * już istnieje w pamięci podręcznej, zostanie natychmiast zwrócony. 
     * W przeciwnym razie następuje wczytanie shaderów z dysku i kompilacja nowego potoku.
     */
    const VulkanPipeline& getOrCreatePipeline(const Material& materialData);

    /**
     * @brief Czy shader materiału zapisuje G-Buffer (4 tekstury) zamiast koloru na ekran.
     *
     * Takie materiały (nieprzezroczyste) rysowane są w przebiegu G-Buffer, a oświetlenie, cienie, mgłę i mgłę wojny
     * liczy dla nich przebieg deferred - jedno miejsce dla całej sceny. Shader musi zwracać GBufferOutput
     * (shared/material/gbuffer_output.slang). Nowy taki shader = dopisać jego nazwę tutaj.
     */
    static bool writesGBuffer(const std::string& shaderProgram) {
        return shaderProgram == "terrain" || shaderProgram == "displacement";
    }

    /**
     * @brief Usuwa z pamięci podręcznej potoki korzystające ze wskazanego shadera.
     * 
     * Wywoływane głównie przez system automatycznego przeładowywania shaderów (Hot Reloading).
     * Wymusza ponowną kompilację potoku przy kolejnym zapytaniu.
     */
    void invalidatePipelinesForShader(const std::string& shaderName);
    void setWireframe(bool enabled);
    bool isWireframe() const { return settings_.wireframe; }
    // Podgląd overdrawu: potoki piszące G-Buffer (teren) dodają cel 1 zamiast go nadpisać - licznik fragmentów
    // (shared/material/gbuffer_output.slang). Zmiana unieważnia potoki, jak tryb siatki.
    void setOverdrawCount(bool enabled);
    // Który wariant shaderów oświetlających same (szkło, efekty forward) wybierać: pełny - z podglądami F6, śledzeniem
    // promieni i trybem bez świateł - czy odchudzony, znacznie szybszy na słabszej karcie (shared/frame/shader_variant.slang).
    // Oba zostają w pamięci potoków, więc przełączenie niczego nie unieważnia; drugi powstaje w tle zaraz po pierwszym.
    void setRareLighting(bool active) { rareLighting_ = active; }
    void invalidateAllPipelines();
    // Niszczy potoki odsunięte po unieważnieniu, gdy GPU skończy klatki, które mogły ich używać.
    void collectGarbage();
    
    // Włącza/wyłącza teselację terenu - potoki z teselacją i bez to inne obiekty, więc pamięć potoków idzie do kosza.
    void setTessellationEnabled(bool enabled) {
        if (settings_.tessellation != enabled) {
            settings_.tessellation = enabled;
            invalidateAllPipelines();
        }
    }
    bool isTessellationEnabled() const { return settings_.tessellation; }

private:
    /**
     * @brief Klucz jednoznacznie identyfikujący konfigurację potoku w cache.
     */
    struct PipelineKey {
        std::string shaderName;
        BlendMode blendMode;
        bool depthTest;
        bool depthWrite;
        CullMode cullMode;
        bool colorWrite = true;
        bool rareLighting = true;   // pełny shader oświetlenia (setRareLighting)
        
        bool operator==(const PipelineKey& other) const {
            return shaderName == other.shaderName &&
                   blendMode == other.blendMode &&
                   depthTest == other.depthTest &&
                   depthWrite == other.depthWrite &&
                   cullMode == other.cullMode &&
                   colorWrite == other.colorWrite &&
                   rareLighting == other.rareLighting;
        }
    };

    /**
     * @brief Haszer dla klucza potoku, umożliwiający stosowanie std::unordered_map.
     */
    struct PipelineKeyHasher {
        std::size_t operator()(const PipelineKey& k) const {
            return std::hash<std::string>{}(k.shaderName) ^
                   (static_cast<std::size_t>(k.blendMode) << 16) ^
                   (k.depthTest ? 1u : 0u) ^
                   (k.depthWrite ? 2u : 0u) ^
                   (static_cast<std::size_t>(k.cullMode) << 8) ^
                   (k.colorWrite ? 0u : 4u) ^
                   (k.rareLighting ? 0u : 8u);
        }
    };

    void retirePipeline(VulkanPipeline pipeline);
    static bool hasLightingVariants(const Material& material);
    // Ustawienia wspólne dla wszystkich potoków - kopiowane do wątku, który kompiluje w tle.
    struct BuildSettings {
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;
        VkFormat depthFormat = VK_FORMAT_UNDEFINED;
        bool wireframe = false;
        bool overdrawCount = false;   // podgląd overdrawu (setOverdrawCount)
        bool tessellation = true;
    };
    VulkanPipeline buildPipeline(const Material& materialData, bool rareLighting, const BuildSettings& settings) const;
    void abandonPendingVariants();
    void collectAbandonedVariants(bool wait);

    std::shared_ptr<VulkanContext> context_; // Kontekst renderowania
    BuildSettings settings_;

    // Cache przechowujący powiązanie klucza stanu potoku z gotowym obiektem VulkanPipeline
    std::unordered_map<PipelineKey, VulkanPipeline, PipelineKeyHasher> pipelineCache_;
    // Drugie warianty oświetlenia, jeszcze kompilowane w tle (getOrCreatePipeline).
    std::unordered_map<PipelineKey, std::future<VulkanPipeline>, PipelineKeyHasher> pendingVariants_;
    std::mutex backgroundBuild_;               // jedna kompilacja w tle naraz
    std::atomic<uint32_t> generation_{0};      // numer wersji ustawień; zmiana = czekające kompilacje są nieaktualne
    std::vector<std::future<VulkanPipeline>> abandonedVariants_;   // z nieaktualnymi ustawieniami - do zniszczenia
    struct RetiredPipeline {
        VulkanPipeline pipeline;
        vk::ResourceRetirement retirement;
    };
    std::vector<RetiredPipeline> retiredPipelines_;

    // Układy deskryptorów (Descriptor Set Layouts) określające zasoby przekazywane do shaderów
    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;     // Set 0: UBO + Bindless Samplers + Shadow Map
    VkDescriptorSetLayout boneDescriptorSetLayout_ = VK_NULL_HANDLE; // Set 1: macierze kości (push descriptor)
    bool rareLighting_ = true;     // wariant shadera oświetlenia (setRareLighting)
};

} // namespace engine3d
