#include <algorithm>
#include <cstring>
#include <format>
#include <span>
#include <stdexcept>
#include "core/logger.h"
#include "core/mesh_simplify.h"
#include "render/vulkan_util.h"
#include "render/mesh_manager.h"

namespace engine3d {

namespace {

// Granice siatki w jej układzie lokalnym (pusta siatka - bez granic).
void computeMeshBounds(GpuMesh& mesh, const MeshData& data) {
    if (data.vertices.empty()) return;
    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (const auto& v : data.vertices) {
        mn = {std::min(mn.x, v.position[0]), std::min(mn.y, v.position[1]), std::min(mn.z, v.position[2])};
        mx = {std::max(mx.x, v.position[0]), std::max(mx.y, v.position[1]), std::max(mx.z, v.position[2])};
    }
    mesh.hasBounds = true;
    mesh.boundsMin = mn;
    mesh.boundsMax = mx;
}

// Bariera bufora (synchronization2): zapis z etapu `src` musi być widoczny dla odczytu na etapie `dst`. Różne rodziny
// kolejek (transfer -> grafika) oznaczają też przekazanie własności bufora ("release" na jednej kolejce, "acquire"
// na drugiej - ta sama bariera nagrana w obu).
VkBufferMemoryBarrier2 makeTransferBarrier(VkBuffer buffer, VkDeviceSize size,
                                           VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                                           VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
                                           uint32_t srcQueueFamily, uint32_t dstQueueFamily) {
    VkBufferMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    barrier.srcQueueFamilyIndex = srcQueueFamily;
    barrier.dstQueueFamilyIndex = dstQueueFamily;
    barrier.buffer = buffer;
    barrier.size = size;
    return barrier;
}

}  // namespace

// Menedżer siatek: zapamiętuje kontekst, sprawdza kolejkę transferową i flagi buforów potrzebne śledzeniu promieni.
MeshManager::MeshManager(std::shared_ptr<VulkanContext> context) : context_(std::move(context)) {
    uploadStats_.dedicatedTransferQueue = context_->hasDedicatedTransferQueue();
    // Z włączonym śledzeniem promieni siatki są też wejściem budowy BVH (czytanej po adresie bufora) i danymi
    // czytanymi w shaderach compute RT (wierzchołki trafionego trójkąta, skinning).
    if (context_->rayQueryEnabled()) {
        rtUsage_ = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                   VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    }
}

namespace {
// Etapy i dostępy, które czytają świeżo skopiowaną siatkę: rysowanie, a z RT także budowa BVH i compute.
VkPipelineStageFlags2 meshReadStages(bool rt, VkPipelineStageFlags2 draw) {
    return rt ? draw | VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT : draw;
}
VkAccessFlags2 meshReadAccess(bool rt, VkAccessFlags2 draw) {
    return rt ? draw | VK_ACCESS_2_SHADER_READ_BIT : draw;
}
}  // namespace

// Przed zniszczeniem czekamy, aż obie kolejki (grafika i transfer) skończą pracę, i zwalniamy bufory uploadów.
MeshManager::~MeshManager() {
    context_->graphicsTimeline().wait(context_->graphicsTimeline().submittedValue());
    if (auto* transfer = context_->transferTimeline()) transfer->wait(transfer->submittedValue());
    collectFinishedUploads(true);
}

std::unique_ptr<VulkanBuffer> MeshManager::createStaticBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage) {
    auto buffer = std::make_unique<VulkanBuffer>(context_, size, usage | rtUsage_ | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    PendingCopy copy;
    copy.staging = std::make_unique<VulkanBuffer>(context_, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    copy.staging->upload(data, size);
    copy.dst = buffer->handle();
    copy.size = size;
    copy.destinationAccess = (usage & VK_BUFFER_USAGE_INDEX_BUFFER_BIT)
        ? VK_ACCESS_2_INDEX_READ_BIT : VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
    pending_.push_back(std::move(copy));
    return buffer;
}

/**
 * Kopie zebrane z wielu siatek idą jedną partią. Na dedykowanej kolejce timeline
 * grafiki czeka na transfer i wykonuje acquire bariery przed następnym renderem.
 * Bufory pośrednie zwalniamy dopiero po ukończeniu zależnego zgłoszenia grafiki.
 */
void MeshManager::flushUploads() {
    collectFinishedUploads(false);
    if (pending_.empty()) return;
    VkDevice device = context_->device();

    // Rezerwujemy wpis przed submitami: po wysłaniu GPU właściciel stagingu musi pozostać w kolejce.
    inFlight_.reserve(inFlight_.size() + 1);
    UploadBatch batch;
    VkCommandBufferAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = context_->transferCommandPool();
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device, &alloc, &batch.transferCmd) != VK_SUCCESS)
        throw std::runtime_error("nie udało się zaalokować transferowego bufora poleceń");

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(batch.transferCmd, &begin) != VK_SUCCESS)
        throw std::runtime_error("nie udało się rozpocząć transferowego bufora poleceń");
    for (auto& copy : pending_) {
        VkBufferCopy region{0, 0, copy.size};
        vkCmdCopyBuffer(batch.transferCmd, copy.staging->handle(), copy.dst, 1, &region);
        batch.acquires.push_back({copy.dst, copy.size, copy.destinationAccess});
        batch.staging.push_back(std::move(copy.staging));
    }
    if (context_->hasDedicatedTransferQueue()) {
        std::vector<VkBufferMemoryBarrier2> releases;
        releases.reserve(batch.acquires.size());
        for (const auto& acquire : batch.acquires) {
            releases.push_back(makeTransferBarrier(acquire.buffer, acquire.size,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                context_->transferFamily(), context_->graphicsFamily()));
        }
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.bufferMemoryBarrierCount = static_cast<uint32_t>(releases.size());
        dependency.pBufferMemoryBarriers = releases.data();
        vkCmdPipelineBarrier2(batch.transferCmd, &dependency);
    } else {
        const bool rt = rtUsage_ != 0;
        vk::memoryBarrier(batch.transferCmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                          meshReadStages(rt, VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT),
                          meshReadAccess(rt, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT));
    }
    if (vkEndCommandBuffer(batch.transferCmd) != VK_SUCCESS)
        throw std::runtime_error("nie udało się zakończyć transferowego bufora poleceń");
    pending_.clear();

    if (context_->hasDedicatedTransferQueue()) {
        auto* transfer = context_->transferTimeline();
        if (!transfer) throw std::logic_error("brak osi timeline kolejki transferowej");
        alloc.commandPool = context_->commandPool();
        if (vkAllocateCommandBuffers(device, &alloc, &batch.graphicsCmd) != VK_SUCCESS)
            throw std::runtime_error("nie udało się zaalokować bufora odbioru uploadów");
        if (vkBeginCommandBuffer(batch.graphicsCmd, &begin) != VK_SUCCESS)
            throw std::runtime_error("nie udało się rozpocząć bufora odbioru uploadów");
        std::vector<VkBufferMemoryBarrier2> acquires;
        acquires.reserve(batch.acquires.size());
        for (const auto& acquire : batch.acquires) {
            const VkPipelineStageFlags2 dstStage = (acquire.destinationAccess & VK_ACCESS_2_INDEX_READ_BIT)
                ? VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT : VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;
            acquires.push_back(makeTransferBarrier(acquire.buffer, acquire.size,
                VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                meshReadStages(rtUsage_ != 0, dstStage), meshReadAccess(rtUsage_ != 0, acquire.destinationAccess),
                context_->transferFamily(), context_->graphicsFamily()));
        }
        VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        dependency.bufferMemoryBarrierCount = static_cast<uint32_t>(acquires.size());
        dependency.pBufferMemoryBarriers = acquires.data();
        vkCmdPipelineBarrier2(batch.graphicsCmd, &dependency);
        if (vkEndCommandBuffer(batch.graphicsCmd) != VK_SUCCESS)
            throw std::runtime_error("nie udało się zakończyć bufora odbioru uploadów");

        batch.submittedAt = std::chrono::steady_clock::now();
        batch.transferCompletionValue = transfer->submit(batch.transferCmd);
        VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        wait.semaphore = transfer->semaphore();
        wait.value = batch.transferCompletionValue;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        try {
            batch.completionValue = context_->graphicsTimeline().submit(batch.graphicsCmd, {&wait, 1});
        } catch (...) {
            // Submit transferu już się udał: staging musi pozostać żywy do jego zakończenia.
            transfer->wait(batch.transferCompletionValue);
            vkFreeCommandBuffers(device, context_->transferCommandPool(), 1, &batch.transferCmd);
            vkFreeCommandBuffers(device, context_->commandPool(), 1, &batch.graphicsCmd);
            throw;
        }
    } else {
        // Karta bez osobnej rodziny transferowej zachowuje dotychczasową ścieżkę.
        batch.submittedAt = std::chrono::steady_clock::now();
        batch.completionValue = context_->graphicsTimeline().submit(batch.transferCmd);
    }
    uploadStats_.submittedBatches++;
    for (const auto& acquire : batch.acquires) uploadStats_.submittedBytes += acquire.size;
    inFlight_.push_back(std::move(batch));
}

void MeshManager::collectFinishedUploads(bool wait) {
    VkDevice device = context_->device();
    if (inFlight_.empty()) return;
    if (wait) {
        context_->graphicsTimeline().wait(inFlight_.back().completionValue);
        if (auto* transfer = context_->transferTimeline()) transfer->wait(transfer->submittedValue());
    }
    const uint64_t completed = context_->graphicsTimeline().completedValue();
    for (auto it = inFlight_.begin(); it != inFlight_.end();) {
        if (it->completionValue > completed) {
            ++it;
            continue;
        }
        if (it->transferCmd) vkFreeCommandBuffers(device, context_->transferCommandPool(), 1, &it->transferCmd);
        if (it->graphicsCmd) vkFreeCommandBuffers(device, context_->commandPool(), 1, &it->graphicsCmd);
        uploadStats_.completedBatches++;
        uploadStats_.lastCompletionLatencyMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - it->submittedAt).count();
        it = inFlight_.erase(it);   // bufory pośrednie zwalniają się razem z wpisem
    }
}

void MeshManager::beginFrame() {
    completedValue_ = context_->graphicsTimeline().completedValue();
    collectFinishedUploads(false);
    adoptDetailedIndices();
    // Gotowe bufory hosta zachowujemy do ponownego użycia, z limitem pamięci.
    // Czas CPU ani liczba pominiętych klatek nie decydują o bezpieczeństwie zwolnienia.
    constexpr VkDeviceSize cacheBudget = 64 * 1024 * 1024;
    constexpr size_t cacheBufferLimit = 128;
    VkDeviceSize cachedBytes = 0;
    size_t cachedBuffers = 0;
    std::erase_if(retired_, [&](const RetiredBuffer& r) {
        if (!r.retirement.ready(completedValue_)) return false;
        if (!r.buffer->hostVisible() || cachedBuffers >= cacheBufferLimit ||
            r.buffer->size() > cacheBudget - cachedBytes) return true;
        cachedBytes += r.buffer->size();
        ++cachedBuffers;
        return false;
    });
}

std::unique_ptr<VulkanBuffer> MeshManager::acquireBuffer(VkDeviceSize size, VkBufferUsageFlags usage) {
    for (auto it = retired_.begin(); it != retired_.end(); ++it) {
        if (it->retirement.ready(completedValue_) && it->buffer->hostVisible() &&
            it->buffer->size() == size && it->buffer->usage() == usage) {
            auto buffer = std::move(it->buffer);
            retired_.erase(it);
            return buffer;
        }
    }
    return std::make_unique<VulkanBuffer>(
        context_, size, usage,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

void MeshManager::retire(std::unique_ptr<VulkanBuffer> buffer) {
    if (!buffer) return;
    if (onBufferRetired_) onBufferRetired_(buffer->handle());
    // Siatka zastąpiona/usunięta, zanim jej dane poszły do GPU - kopia jest już zbędna.
    pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                  [&](const PendingCopy& c) { return c.dst == buffer->handle(); }),
                   pending_.end());
    retired_.push_back({vk::ResourceRetirement(context_->graphicsTimeline().submittedValue()), std::move(buffer)});
}

void MeshManager::loadMesh(const std::string& name, const MeshData& meshData) {
    auto gpuMesh = std::make_shared<GpuMesh>();
    
    VkDeviceSize vertexBufferSize = sizeof(Vertex) * meshData.vertices.size();
    if (vertexBufferSize > 0) {
        gpuMesh->vertexBuffer = createStaticBuffer(meshData.vertices.data(), vertexBufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    }

    // Granice siatki (lokalne) - renderer dopasowuje do nich zakres kaskad cieni i odrzuca obiekty poza kadrem.
    computeMeshBounds(*gpuMesh, meshData);

    gpuMesh->indexCount = static_cast<uint32_t>(meshData.indices.size());
    if (!meshData.indices.empty()) {
        VkDeviceSize indexBufferSize = sizeof(uint32_t) * meshData.indices.size();
        gpuMesh->indexBuffer = createStaticBuffer(meshData.indices.data(), indexBufferSize, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    }
    
    // Nazwy buforów w RenderDoc/Nsight (sklejamy tekst tylko, gdy etykiety są włączone).
    if (vk::debugUtilsEnabled()) {
        if (gpuMesh->vertexBuffer) gpuMesh->vertexBuffer->setName(name + " (wierzchołki)");
        if (gpuMesh->indexBuffer) gpuMesh->indexBuffer->setName(name + " (indeksy)");
    }

    // Siatka o tej nazwie mogła być już rysowana — jej bufory odkładamy, zamiast niszczyć od razu.
    if (auto old = meshes_.find(name); old != meshes_.end() && old->second) {
        retire(std::move(old->second->vertexBuffer));
        retire(std::move(old->second->indexBuffer));
        retire(std::move(old->second->instanceBuffer));
    }
    meshes_[name] = gpuMesh;
    if (assetRegistry_) {
        assetRegistry_->registerMesh(name);
    }
}

// Praca w tle dla loadDetailedMesh (bez Vulkana): pełna siatka w dobrej kolejności, za nią uproszczone wersje na ekran,
// a na końcu sam kształt do cieni - cała siatka ze sklejonymi szwami i jej uproszczone wersje.
MeshManager::DetailedIndices MeshManager::buildDetailedIndices(const std::string& name, const MeshData& mesh, const std::vector<Vec3>& boneMotion) {
    constexpr float kRatios[kMaxMeshDetailLevels] = {0.35f, 0.1f, 0.03f};
    const auto start = std::chrono::steady_clock::now();
    DetailedIndices out;
    out.indices = optimizeVertexCache(mesh.indices, mesh.vertices.size());
    const float missesBefore = vertexCacheMissRatio(mesh.indices, mesh.vertices.size());
    const float missesAfter = vertexCacheMissRatio(out.indices, mesh.vertices.size());
    std::string report;
    auto append = [&](const std::vector<uint32_t>& indices, float error) {
        const MeshDetailLevel level{static_cast<uint32_t>(out.indices.size()), static_cast<uint32_t>(indices.size()), error};
        out.indices.insert(out.indices.end(), indices.begin(), indices.end());
        report += std::format(" -> {} (błąd {:.4f})", indices.size() / 3, error);
        return level;
    };
    MeshDetail& detail = out.detail;
    for (const SimplifiedLevel& level : simplifyMesh(mesh, kRatios, boneMotion)) detail.look[detail.lookCount++] = append(level.indices, level.error);
    report += "; do cieni";
    const MeshData shape = shapeOnly(mesh);
    detail.shape[detail.shapeCount++] = append(optimizeVertexCache(shape.indices, shape.vertices.size()), 0.0f);
    for (const SimplifiedLevel& level : simplifyMesh(shape, kRatios, boneMotion)) detail.shape[detail.shapeCount++] = append(level.indices, level.error);
    const std::chrono::duration<double, std::milli> ms = std::chrono::steady_clock::now() - start;
    LOG_INFO("Siatka {}: trójkąty {}{} w {:.0f} ms (w tle); wierzchołków na trójkąt {:.2f} -> {:.2f}", name,
             mesh.indices.size() / 3, report, ms.count(), missesBefore, missesAfter);
    return out;
}

void MeshManager::loadDetailedMesh(const std::string& name, const MeshData& meshData, std::span<const Vec3> boneMotion) {
    loadMesh(name, meshData);
    const std::shared_ptr<GpuMesh>& mesh = meshes_[name];
    mesh->closed = isClosedMesh(meshData);
    // Mała siatka i tak kosztuje mało (sprawdzone na lesie 08_game: bez zysku także przy tysiącach roślin).
    constexpr size_t kMinTriangles = 2000;
    if (meshData.indices.size() / 3 < kMinTriangles) return;
    detailJobs_.push_back({mesh, std::async(std::launch::async, &MeshManager::buildDetailedIndices, name, meshData,
                                           std::vector<Vec3>(boneMotion.begin(), boneMotion.end()))});
}

// Gotowe wyniki z tła: nowy bufor indeksów w miejsce starego. Siatki usuniętej albo zmienionej w międzyczasie już nie dotyczą.
void MeshManager::adoptDetailedIndices() {
    std::erase_if(detailJobs_, [this](DetailJob& job) {
        if (job.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        DetailedIndices ready;
        try {
            ready = job.result.get();
        } catch (const std::exception& e) {   // np. brak pamięci: zostaje pełna siatka
            LOG_WARN("Uproszczona siatka nie powstała: {}", e.what());
            return true;
        }
        const std::shared_ptr<GpuMesh> mesh = job.mesh.lock();
        if (!mesh || !mesh->indexBuffer) return true;
        retire(std::move(mesh->indexBuffer));
        mesh->indexBuffer = createStaticBuffer(ready.indices.data(), sizeof(uint32_t) * ready.indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        mesh->detail = ready.detail;
        return true;
    });
}

// Nowe dane siatki zmienianej w trakcie gry (pamięć hosta - bez kopii do VRAM). Nie piszemy do bufora, który może
// czytać klatka w locie: dane idą do innego bufora z puli, a stary czeka na wartość timeline (retire).
void MeshManager::updateMesh(const std::string& name, const MeshData& meshData) {
    auto it = meshes_.find(name);
    if (it == meshes_.end()) return;

    auto& gpuMesh = it->second;
    // Siatka zmieniana co klatkę (tkanina, fale) - granice też: inaczej odrzucanie poza kadrem i test zasłonięcia
    // patrzyłyby na kształt z loadMesh i obiekt znikałby, wychodząc poza stare pudełko.
    computeMeshBounds(*gpuMesh, meshData);

    // Nie nadpisujemy bufora, z którego mogą czytać klatki w locie — zapis idzie do innego
    // bufora, a obecny wraca do puli po potwierdzeniu zakończenia przez timeline.
    VkDeviceSize vSize = sizeof(Vertex) * meshData.vertices.size();
    if (vSize > 0) {
        const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | rtUsage_;
        const VkDeviceSize capacity = gpuMesh->vertexBuffer ? std::max(vSize, gpuMesh->vertexBuffer->size()) : vSize;
        auto next = acquireBuffer(capacity, usage);
        next->upload(meshData.vertices.data(), vSize);
        retire(std::move(gpuMesh->vertexBuffer));
        gpuMesh->vertexBuffer = std::move(next);
    }

    if (!meshData.indices.empty()) {
        VkDeviceSize iSize = sizeof(uint32_t) * meshData.indices.size();
        const VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | rtUsage_;
        const VkDeviceSize capacity = gpuMesh->indexBuffer ? std::max(iSize, gpuMesh->indexBuffer->size()) : iSize;
        auto next = acquireBuffer(capacity, usage);
        next->upload(meshData.indices.data(), iSize);
        retire(std::move(gpuMesh->indexBuffer));
        gpuMesh->indexBuffer = std::move(next);
        gpuMesh->indexCount = static_cast<uint32_t>(meshData.indices.size());
        // Uproszczone wersje (także te jeszcze liczone w tle) były ze starego kształtu.
        for (DetailJob& job : detailJobs_) if (job.mesh.lock() == gpuMesh) job.mesh.reset();
        gpuMesh->detail = {};
        gpuMesh->closed = false;
    }
}

void MeshManager::removeMesh(const std::string& name) {
    auto it = meshes_.find(name);
    if (it == meshes_.end()) return;
    if (it->second) {
        retire(std::move(it->second->vertexBuffer));
        retire(std::move(it->second->indexBuffer));
        retire(std::move(it->second->instanceBuffer));
    }
    meshes_.erase(it);
}

// Usuwa wszystkie siatki o nazwie zaczynającej się od prefiksu (np. siatki jednego świata gry) - bufory idą do
// kolejki retirement, nie są niszczone od razu.
void MeshManager::removeMeshesWithPrefix(const std::string& prefix) {
    for (auto it = meshes_.begin(); it != meshes_.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) {
            if (it->second) {
                retire(std::move(it->second->vertexBuffer));
                retire(std::move(it->second->indexBuffer));
                retire(std::move(it->second->instanceBuffer));
            }
            it = meshes_.erase(it);
        } else {
            ++it;
        }
    }
}

// Siatka GPU po nazwie (nullptr - nie ma takiej).
std::shared_ptr<GpuMesh> MeshManager::getMesh(const std::string& name) {
    auto it = meshes_.find(name);
    return it != meshes_.end() ? it->second : nullptr;
}

// Siatka GPU po nazwie bez kopii shared_ptr (nullptr - nie ma takiej).
const GpuMesh* MeshManager::findMesh(const std::string& name) const {
    auto it = meshes_.find(name);
    return it != meshes_.end() ? it->second.get() : nullptr;
}

std::optional<MeshHandle> MeshManager::handle(const std::string& name) const {
    if (!assetRegistry_) {
        return std::nullopt;
    }
    return assetRegistry_->meshHandle(name);
}

// Bufor instancji siatki (np. cząsteczki, sprite'y): `size` bajtów danych na wszystkie instancje, wypełniany co klatkę.
void MeshManager::loadInstanceBuffer(const std::string& name, VkDeviceSize size) {
    auto it = meshes_.find(name);
    if (it == meshes_.end()) return;

    auto& gpuMesh = it->second;
    retire(std::move(gpuMesh->instanceBuffer));
    gpuMesh->instanceBuffer = acquireBuffer(size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
}

// Nowe dane instancji: zapis do świeżego bufora z puli (stary do retirement), liczba instancji do narysowania.
void MeshManager::updateInstanceBuffer(const std::string& name, const void* data, VkDeviceSize size, uint32_t instanceCount) {
    auto it = meshes_.find(name);
    if (it == meshes_.end()) return;

    auto& gpuMesh = it->second;
    if (!gpuMesh->instanceBuffer) return;

    // Cząsteczki/sprite'y aktualizują instancje co klatkę — tak jak w updateMesh piszemy
    // do innego bufora o tej samej pojemności, a obecny odkładamy do zakończenia jego zgłoszeń.
    if (data && size > 0) {
        auto next = acquireBuffer(gpuMesh->instanceBuffer->size(), gpuMesh->instanceBuffer->usage());
        next->upload(data, size);
        retire(std::move(gpuMesh->instanceBuffer));
        gpuMesh->instanceBuffer = std::move(next);
    }
    gpuMesh->instanceCount = instanceCount;
}

} // namespace engine3d
