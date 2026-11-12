#pragma once

#include <string>
#include <unordered_map>
#include <memory>
#include <optional>
#include <vector>
#include "core/asset_registry.h"
#include "render/backend/vulkan_context.h"
#include "render/backend/vulkan_resources.h"
#include "core/types.h"
#include "render/backend/resource_retirement.h"

namespace engine3d {

struct GpuMesh {
    std::unique_ptr<VulkanBuffer> vertexBuffer;
    std::unique_ptr<VulkanBuffer> indexBuffer;
    std::unique_ptr<VulkanBuffer> instanceBuffer;
    uint32_t indexCount;
    uint32_t instanceCount = 0;
    // Prostopadłościan otaczający wierzchołki w układzie lokalnym siatki (do dopasowania cieni).
    bool hasBounds = false;
    Vec3 boundsMin{}, boundsMax{};
};

class MeshManager {
public:
    MeshManager(std::shared_ptr<VulkanContext> context);
    ~MeshManager();

    // Odpytuje GPU i odzyskuje zakończone bufory także wtedy, gdy renderer pomija klatki.
    void beginFrame();

    // Podpina rejestr typowanych uchwytow zasobow.
    void setAssetRegistry(AssetRegistry* registry) { assetRegistry_ = registry; }
    
    // Siatka statyczna: bufory w pamięci karty (DEVICE_LOCAL), dane idą przez bufor pośredni (staging) -
    // kopia trafia do GPU w flushUploads(). Siatki zmieniane co klatkę (updateMesh) zostają w pamięci hosta.
    void loadMesh(const std::string& name, const MeshData& meshData);
    // Wysyła zebrane kopie z buforów pośrednich do GPU jednym zgłoszeniem (Engine woła to przed renderem klatki).
    void flushUploads();
    void updateMesh(const std::string& name, const MeshData& meshData);
    void loadInstanceBuffer(const std::string& name, VkDeviceSize size);
    void updateInstanceBuffer(const std::string& name, const void* data, VkDeviceSize size, uint32_t instanceCount);
    std::shared_ptr<GpuMesh> getMesh(const std::string& name);
    // Usuwa siatkę (albo wszystkie o nazwie zaczynającej się od prefix). Bufory nie są niszczone od razu -
    // GPU może jeszcze z nich czytać; zwalniamy je po osiągnięciu wartości timeline.
    // Siatki tworzone w trakcie gry (drogi, teren nowej mapy) trzeba usuwać, inaczej zostają w pamięci GPU.
    void removeMesh(const std::string& name);
    void removeMeshesWithPrefix(const std::string& prefix);
    // Liczba zarejestrowanych siatek (diagnostyka wycieków).
    [[nodiscard]] size_t meshCount() const { return meshes_.size(); }

    // Zwraca uchwyt mesha po nazwie, jesli mesh byl zarejestrowany.
    std::optional<MeshHandle> handle(const std::string& name) const;

private:
    // Bufor można ponownie wykorzystać lub zniszczyć dopiero po zakończeniu ostatniego zgłoszenia.
    struct RetiredBuffer {
        vk::ResourceRetirement retirement;
        std::unique_ptr<VulkanBuffer> buffer;
    };

    // Zwraca bufor do zapisu: zwolniony bufor o tym samym rozmiarze i usage albo nowy.
    std::unique_ptr<VulkanBuffer> acquireBuffer(VkDeviceSize size, VkBufferUsageFlags usage);
    // Odkłada bufor do kolejki — nie wolno go niszczyć ani nadpisywać, dopóki GPU może go czytać.
    void retire(std::unique_ptr<VulkanBuffer> buffer);
    // Bufor DEVICE_LOCAL z danymi: tworzy go, a dane kopiuje do bufora pośredniego i dopisuje kopię do pending_.
    std::unique_ptr<VulkanBuffer> createStaticBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage);
    // Zwalnia bufory pośrednie i bufory poleceń zgłoszeń, które GPU już wykonało (wait = czekaj na wszystkie).
    void collectFinishedUploads(bool wait);

    struct PendingCopy {
        std::unique_ptr<VulkanBuffer> staging;
        VkBuffer dst = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
    };
    struct UploadBatch {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        uint64_t completionValue = 0;
        std::vector<std::unique_ptr<VulkanBuffer>> staging;
    };
    std::vector<PendingCopy> pending_;     // kopie czekające na flushUploads
    std::vector<UploadBatch> inFlight_;    // wysłane, GPU jeszcze może je wykonywać

    std::shared_ptr<VulkanContext> context_;
    std::vector<RetiredBuffer> retired_;
    uint64_t completedValue_ = 0;
    std::unordered_map<std::string, std::shared_ptr<GpuMesh>> meshes_;
    AssetRegistry* assetRegistry_ = nullptr;
};

} // namespace engine3d
