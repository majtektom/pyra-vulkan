#pragma once

#include <string>
#include <unordered_map>
#include <memory>
#include <optional>
#include <span>
#include <vector>
#include <chrono>
#include <functional>
#include <future>
#include "core/asset_registry.h"
#include "render/backend/vulkan_context.h"
#include "render/backend/vulkan_resources.h"
#include "core/types.h"
#include "render/backend/resource_retirement.h"
#include "render/render_types.h"

namespace engine3d {

struct GpuMesh {
    std::unique_ptr<VulkanBuffer> vertexBuffer;
    std::unique_ptr<VulkanBuffer> indexBuffer;
    std::unique_ptr<VulkanBuffer> instanceBuffer;
    uint32_t indexCount;   // pełna siatka - początek bufora indeksów
    // Uproszczone wersje (dalsze fragmenty tego samego bufora indeksów) - tylko z loadDetailedMesh.
    MeshDetail detail;
    bool closed = false;   // zamknięta bryła (isClosedMesh, tylko z loadDetailedMesh)
    uint32_t instanceCount = 0;
    // Prostopadłościan otaczający wierzchołki w układzie lokalnym siatki (do dopasowania cieni).
    bool hasBounds = false;
    Vec3 boundsMin{}, boundsMax{};
};

struct MeshUploadStats {
    bool dedicatedTransferQueue = false;
    uint64_t submittedBatches = 0;
    uint64_t submittedBytes = 0;
    uint64_t completedBatches = 0;
    double lastCompletionLatencyMs = 0.0;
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
    // Siatka z pliku (dużo trójkątów): jak loadMesh, a do tego trójkąty w kolejności dobrej dla karty i uproszczone wersje,
    // które renderer sam bierze, gdy różnicy nie widać (core/mesh_simplify.h, render/mesh_detail.h; ENGINE_MESH_DETAIL).
    // Liczy się to w tle (ok. 0,5 s na 100 000 trójkątów) - do tego czasu rysowana jest siatka w kolejności z pliku.
    // boneMotion - postać z kośćmi (simplifyMesh).
    void loadDetailedMesh(const std::string& name, const MeshData& meshData, std::span<const Vec3> boneMotion = {});
    // Wysyła zebrane kopie jako jedną partię (Engine woła to przed renderem klatki).
    void flushUploads();
    [[nodiscard]] MeshUploadStats uploadStats() const { return uploadStats_; }
    void updateMesh(const std::string& name, const MeshData& meshData);
    void loadInstanceBuffer(const std::string& name, VkDeviceSize size);
    void updateInstanceBuffer(const std::string& name, const void* data, VkDeviceSize size, uint32_t instanceCount);
    std::shared_ptr<GpuMesh> getMesh(const std::string& name);
    // To samo bez kopii shared_ptr - dla ścieżki renderu (paczka co klatkę dla każdego obiektu). Kopia shared_ptr to
    // atomowa zmiana licznika, a wątki ekstrakcji biorą tę samą siatkę (np. jeden gatunek drzewa) naraz - licznik
    // skacze między rdzeniami. Wskaźnik ważny do usunięcia/nadpisania siatki (paczki trzymają i tak same VkBuffer).
    [[nodiscard]] const GpuMesh* findMesh(const std::string& name) const;
    // Usuwa siatkę (albo wszystkie o nazwie zaczynającej się od prefix). Bufory nie są niszczone od razu -
    // GPU może jeszcze z nich czytać; zwalniamy je po osiągnięciu wartości timeline.
    // Siatki tworzone w trakcie gry (drogi, teren nowej mapy) trzeba usuwać, inaczej zostają w pamięci GPU.
    void removeMesh(const std::string& name);
    void removeMeshesWithPrefix(const std::string& prefix);
    // Liczba zarejestrowanych siatek (diagnostyka wycieków).
    [[nodiscard]] size_t meshCount() const { return meshes_.size(); }

    // Zwraca uchwyt mesha po nazwie, jesli mesh byl zarejestrowany.
    std::optional<MeshHandle> handle(const std::string& name) const;

    // Wywoływane, gdy bufor siatki przestaje do niej należeć (nadpisanie, updateMesh, usunięcie). Renderer RT
    // zapomina wtedy BVH zbudowane z tego bufora - ten sam VkBuffer może wrócić z innymi danymi (pula, nowa siatka).
    void setBufferRetiredCallback(std::function<void(VkBuffer)> callback) { onBufferRetired_ = std::move(callback); }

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

    // Wynik pracy w tle: bufor indeksów z pełną siatką i jej uproszczonymi wersjami.
    struct DetailedIndices {
        std::vector<uint32_t> indices;
        MeshDetail detail;
    };
    struct DetailJob {
        std::weak_ptr<GpuMesh> mesh;            // pusty - siatki już nie ma albo ma nowe dane
        std::future<DetailedIndices> result;
    };
    static DetailedIndices buildDetailedIndices(const std::string& name, const MeshData& mesh, const std::vector<Vec3>& boneMotion);
    // Wołane na początku klatki, zanim powstaną paczki - podmieniony bufor nie może być użyty w klatce, która go zwalnia.
    void adoptDetailedIndices();
    std::vector<DetailJob> detailJobs_;

    struct PendingCopy {
        std::unique_ptr<VulkanBuffer> staging;
        VkBuffer dst = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        VkAccessFlags2 destinationAccess = 0;
    };
    struct BufferAcquire {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        VkAccessFlags2 destinationAccess = 0;
    };
    struct UploadBatch {
        VkCommandBuffer transferCmd = VK_NULL_HANDLE;
        VkCommandBuffer graphicsCmd = VK_NULL_HANDLE;
        uint64_t transferCompletionValue = 0;
        uint64_t completionValue = 0;
        std::chrono::steady_clock::time_point submittedAt{};
        std::vector<std::unique_ptr<VulkanBuffer>> staging;
        std::vector<BufferAcquire> acquires;
    };
    std::vector<PendingCopy> pending_;     // kopie czekające na flushUploads
    std::vector<UploadBatch> inFlight_;    // wysłane, GPU jeszcze może je wykonywać

    std::shared_ptr<VulkanContext> context_;
    std::vector<RetiredBuffer> retired_;
    uint64_t completedValue_ = 0;
    MeshUploadStats uploadStats_{};
    std::unordered_map<std::string, std::shared_ptr<GpuMesh>> meshes_;
    AssetRegistry* assetRegistry_ = nullptr;
    std::function<void(VkBuffer)> onBufferRetired_;
    // Dodatkowe użycia buforów siatek przy włączonym RT: adres w pamięci GPU i wejście budowy BVH (rtUsage()).
    VkBufferUsageFlags rtUsage_ = 0;
};

} // namespace engine3d
