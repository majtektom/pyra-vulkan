// ray_tracer_scene.cpp - scena dla śledzenia promieni: struktury przyspieszające (BVH) budowane na GPU.
//
// Co klatkę (RayTracer::buildScene, przed cieniami):
//   1. obiekty sceny = osobna lista RT z ekstrakcji (RenderScene::gatherRayTracingPackets - niezależna od cieni),
//   2. każda siatka dostaje BLAS (drzewo jej trójkątów) - raz; postać z kośćmi: skinning compute (rt/rt_skin.slang)
//      i BLAS dopasowywany co klatkę (osobny na klatkę w locie, bo poprzednią mogą jeszcze czytać promienie),
//   3. TLAS - lista obiektów (BLAS + macierz świata) - osobny na klatkę w locie, od nowa, gdy lista się zmieniła
//      (nieruchoma scena: poprzedni TLAS tego slotu jest nadal dobry),
//   4. RtInstanceData - dla shaderów: gdzie są wierzchołki obiektu i jaki ma materiał (barwa trafienia, test alfy).
// Siatkę zmienioną albo usuniętą zgłasza MeshManager (forgetBuffer) - jej BLAS idzie do kolejki wycofanych i znika,
// gdy GPU skończy klatki, które mogły go używać (wartość timeline). Przebiegi czytające TLAS: ray_tracer_passes.cpp.
#include "render/ray_tracer.h"

#include "core/types.h"
#include "profiling/profiler.h"
#include "render/render_pass.h"
#include "render/render_types.h"
#include "render/vulkan_util.h"

#include <algorithm>
#include <cstring>

namespace engine3d {

namespace {

// Adres bufora w pamięci GPU z samego uchwytu (paczka trzyma VkBuffer, nie VulkanBuffer).
VkDeviceAddress bufferAddress(VkDevice device, VkBuffer buffer) {
    VkBufferDeviceAddressInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
    info.buffer = buffer;
    return vkGetBufferDeviceAddress(device, &info);
}

VkDeviceSize alignUp(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

// Opis trójkątów siatki dla budowy BLAS: pozycje z bufora wierzchołków (pierwsze 3 liczby struct Vertex) i indeksy.
VkAccelerationStructureGeometryKHR triangleGeometry(VkDeviceAddress vertices, uint32_t vertexCount, VkDeviceAddress indices) {
    VkAccelerationStructureGeometryKHR g{};
    g.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    // Bez OPAQUE - o przezroczystości (test alfy liści) decyduje flaga instancji w TLAS.
    g.flags = 0;
    auto& t = g.geometry.triangles;
    t.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    t.vertexData.deviceAddress = vertices;
    t.vertexStride = sizeof(Vertex);
    t.maxVertex = vertexCount > 0 ? vertexCount - 1 : 0;
    t.indexType = VK_INDEX_TYPE_UINT32;
    t.indexData.deviceAddress = indices;
    return g;
}

// Informacja o budowie jednej struktury (BLAS z jednej geometrii albo TLAS).
VkAccelerationStructureBuildGeometryInfoKHR buildInfo(VkAccelerationStructureTypeKHR type,
                                                      VkBuildAccelerationStructureFlagsKHR flags,
                                                      const VkAccelerationStructureGeometryKHR* geometry) {
    VkAccelerationStructureBuildGeometryInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR;
    info.type = type;
    info.flags = flags;
    info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    info.geometryCount = 1;
    info.pGeometries = geometry;
    return info;
}

// Opis buforu (cały) dla push descriptors.
VkDescriptorBufferInfo wholeBuffer(VkBuffer buffer) { return {buffer, 0, VK_WHOLE_SIZE}; }

}  // namespace

// Bufor siatki przestał do niej należeć (updateMesh, nadpisanie, usunięcie) - BVH zbudowane z niego są nieaktualne,
// a ten sam VkBuffer może wrócić z innymi danymi. GPU może jeszcze śledzić promienie w starym BVH - do kolejki.
void RayTracer::forgetBuffer(VkBuffer buffer) {
    if (!pipelinesReady_ || buffer == VK_NULL_HANDLE) return;
    const uint64_t value = context_->graphicsTimeline().submittedValue() + 1;
    for (auto it = blas_.begin(); it != blas_.end();) {
        if (it->first.vertexBuffer == buffer || it->first.indexBuffer == buffer) {
            retired_.push_back({value, std::move(it->second.accel), nullptr});
            it = blas_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = skinned_.begin(); it != skinned_.end();) {
        if (it->first.vertexBuffer == buffer) {
            for (uint32_t f = 0; f < kFrames; ++f)
                retired_.push_back({value, std::move(it->second.accel[f]), std::move(it->second.vertices[f])});
            it = skinned_.erase(it);
        } else {
            ++it;
        }
    }
}

// Niszczy wycofane struktury i bufory, których GPU już nie czyta (timeline minął ich wartość).
void RayTracer::collectRetired() {
    if (retired_.empty()) return;
    const uint64_t done = context_->graphicsTimeline().completedValue();
    VkDevice device = context_->device();
    std::erase_if(retired_, [&](Retired& r) {
        if (r.timelineValue > done) return false;
        r.accel.destroy(device, fn_);
        r.buffer.reset();
        return true;
    });
}

// BVH sceny tej klatki. Nagrywane przed cieniami - budowa na GPU idzie równolegle z resztą przygotowań, a przebiegi
// RT po G-Bufferze dostają gotowy TLAS.
void RayTracer::buildScene(VkCommandBuffer cmd, uint32_t frame, const RenderScene& scene, bool needed,
                           AlphaTestQuery alphaTested) {
    sceneBuilt_ = false;
    collectRetired();
    if (!needed || !pipelinesReady_) return;
    VkDevice device = context_->device();
    const uint32_t f = frame;
    const uint64_t retireValue = context_->graphicsTimeline().submittedValue() + 1;
    ++frameCounter_;

    scene.gatherRayTracingPackets(packets_);   // osobna lista - niezależna od cieni (RenderScene)
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    std::vector<RtInstanceData> instanceData;
    instances.reserve(packets_.size());
    instanceData.reserve(packets_.size());
    // Budowy BLAS tej klatki: geometrie muszą mieć stałe adresy (wskaźniki w infos) - rezerwujemy z góry.
    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    std::vector<VkDeviceSize> scratchSizes;
    geometries.reserve(packets_.size());
    infos.reserve(packets_.size());
    ranges.reserve(packets_.size());
    bool skinned = false;
    uint32_t skinnedCount = 0;
    const VkDeviceSize scratchAlign = context_->accelerationScratchAlignment();

    // BLAS z geometrii: rozmiary od sterownika, struktura, wpis do budowy w tej klatce. update - dopasowanie
    // istniejącej struktury do nowych pozycji wierzchołków (te same trójkąty, flagi jak przy budowie).
    auto addBlasBuild = [&](vk::AccelerationStructure& accel, const VkAccelerationStructureGeometryKHR& geometry,
                            uint32_t triangles, VkBuildAccelerationStructureFlagsKHR flags, bool update = false) {
        geometries.push_back(geometry);
        VkAccelerationStructureBuildGeometryInfoKHR info =
            buildInfo(VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, flags, &geometries.back());
        if (update) {
            VkAccelerationStructureBuildSizesInfoKHR sizes{};
            sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
            fn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
            info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR;
            info.srcAccelerationStructure = accel.handle;   // dopasowanie w miejscu
            info.dstAccelerationStructure = accel.handle;
            infos.push_back(info);
            ranges.push_back({triangles, 0, 0, 0});
            scratchSizes.push_back(alignUp(std::max<VkDeviceSize>(sizes.updateScratchSize, 1), scratchAlign));
            return;
        }
        VkAccelerationStructureBuildSizesInfoKHR sizes{};
        sizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
        fn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
        if (accel.handle && accel.size < sizes.accelerationStructureSize) {
            retired_.push_back({retireValue, std::move(accel), nullptr});   // za mała (postać z większą siatką)
            accel = {};
        }
        if (!accel.handle)
            accel.create(context_, fn_, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sizes.accelerationStructureSize);
        info.dstAccelerationStructure = accel.handle;
        infos.push_back(info);
        ranges.push_back({triangles, 0, 0, 0});
        scratchSizes.push_back(alignUp(sizes.buildScratchSize, scratchAlign));
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skinPipeline_);
    for (const RenderPacket* p : packets_) {
        if (p->vertexBuffer == VK_NULL_HANDLE || p->indexBuffer == VK_NULL_HANDLE || p->indexCount < 3 ||
            p->vertexCount == 0 || p->instanceBuffer != VK_NULL_HANDLE)
            continue;
        const uint32_t triangles = p->indexCount / 3;
        const VkDeviceAddress indexAddress = bufferAddress(device, p->indexBuffer);
        VkDeviceAddress blasAddress = 0;
        VkDeviceAddress vertexAddress = 0;
        if (p->boneBuffer != VK_NULL_HANDLE && p->skinVertexBuffer != VK_NULL_HANDLE) {
            // Postać z kośćmi: wierzchołki w bieżącej pozie do bufora tej klatki, BVH od nowa.
            Skinned& s = skinned_[SkinKey{p->vertexBuffer, p->boneBuffer, p->boneOffset}];
            s.lastUsedFrame = frameCounter_;
            const VkDeviceSize bytes = VkDeviceSize{p->vertexCount} * sizeof(Vertex);
            if (!s.vertices[f] || s.vertices[f]->size() < bytes) {
                if (s.vertices[f]) retired_.push_back({retireValue, {}, std::move(s.vertices[f])});
                s.vertices[f] = std::make_unique<VulkanBuffer>(
                    context_, bytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            }
            const VkDescriptorBufferInfo src = wholeBuffer(p->vertexBuffer);
            const VkDescriptorBufferInfo skin = wholeBuffer(p->skinVertexBuffer);
            const VkDescriptorBufferInfo bones{p->boneBuffer, p->boneOffset, p->boneRange};
            const VkDescriptorBufferInfo dst = wholeBuffer(s.vertices[f]->handle());
            const VkWriteDescriptorSet writes[4] = {vk::bufferWrite(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &src),
                                                    vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &skin),
                                                    vk::bufferWrite(2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, &bones),
                                                    vk::bufferWrite(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &dst)};
            vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, skinLayout_, 0, 4, writes);
            const uint32_t push[4] = {p->vertexCount, 0, 0, 0};
            vkCmdPushConstants(cmd, skinLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
            vkCmdDispatch(cmd, (p->vertexCount + 63) / 64, 1, 1);
            skinned = true;
            ++skinnedCount;
            vertexAddress = s.vertices[f]->deviceAddress();
            // Ta sama siatka co przy ostatniej pełnej budowie i niedawno budowana - wystarczy dopasowanie (refit).
            const bool update = s.accel[f].handle && s.builtVertexCount[f] == p->vertexCount &&
                                s.updatesSinceBuild[f] < kSkinRebuildInterval;
            if (update) {
                ++s.updatesSinceBuild[f];
            } else {
                s.builtVertexCount[f] = p->vertexCount;
                s.updatesSinceBuild[f] = 0;
            }
            addBlasBuild(s.accel[f], triangleGeometry(vertexAddress, p->vertexCount, indexAddress), triangles,
                         VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR |
                             VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR, update);
            blasAddress = s.accel[f].address;
        } else {
            // Zwykła siatka: BLAS raz (wspólny dla wszystkich obiektów z tą siatką).
            auto [it, inserted] = blas_.try_emplace(BlasKey{p->vertexBuffer, p->indexBuffer, p->indexCount});
            Blas& blas = it->second;
            if (inserted) {
                blas.vertexAddress = bufferAddress(device, p->vertexBuffer);
                blas.indexAddress = indexAddress;
                addBlasBuild(blas.accel, triangleGeometry(blas.vertexAddress, p->vertexCount, indexAddress), triangles,
                             VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
            }
            vertexAddress = blas.vertexAddress;
            blasAddress = blas.accel.address;
        }

        // Obiekt w TLAS: macierz 3 x 4 (wiersze) z macierzy obiektu (kolumnowej: values[kolumna * 4 + wiersz]).
        VkAccelerationStructureInstanceKHR inst{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c) inst.transform.matrix[r][c] = p->transform.values[c * 4 + r];
        inst.instanceCustomIndex = static_cast<uint32_t>(instanceData.size());
        inst.mask = 0xFF;
        inst.instanceShaderBindingTableRecordOffset = 0;
        // Obiekty z dziurami z alfy tekstury (liście, kraty - alphaTested, ta sama reguła co mapy cieni), a teren w BVH
        // jest rzadszy niż na ekranie - o ich trafieniach decyduje shader (acceptCandidate w rt_common.slang); reszta
        // jest pełna (szybciej). Przezroczyste (szkło, hologram) zatrzymują promień z szansą równą swojej alfie
        // (bit 2) - częściowy cień i częściowe zasłonięcie w odbiciach i oświetleniu RT zamiast pełnej bryły.
        const bool alphaTest = alphaTested && alphaTested(*p);
        const bool transparent = p->material && p->material->isTransparent();
        const bool shaderDecides = alphaTest || p->terrain != nullptr;
        inst.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR |
                     (shaderDecides ? VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR);
        inst.accelerationStructureReference = blasAddress;
        instances.push_back(inst);
        instanceData.push_back({vertexAddress, indexAddress, p->materialIndex,
                                (alphaTest ? 1u : 0u) | (p->terrain ? 2u : 0u) | (transparent ? 4u : 0u), 0, 0});
    }

    // Postacie nieużywane od kilku klatek (zniknęły ze sceny) - ich bufory i BVH do kolejki wycofanych.
    for (auto it = skinned_.begin(); it != skinned_.end();) {
        if (frameCounter_ - it->second.lastUsedFrame > 2 * kFrames) {
            for (uint32_t s = 0; s < kFrames; ++s)
                retired_.push_back({retireValue, std::move(it->second.accel[s]), std::move(it->second.vertices[s])});
            it = skinned_.erase(it);
        } else {
            ++it;
        }
    }

    // Bufory tej klatki: instancje TLAS i opisy obiektów (pamięć hosta - CPU pisze, GPU czyta przy budowie i w shaderach).
    const uint32_t count = static_cast<uint32_t>(instances.size());
    const VkDeviceSize instanceBytes = std::max<VkDeviceSize>(1, count) * sizeof(VkAccelerationStructureInstanceKHR);
    if (!tlasInstances_[f] || tlasInstances_[f]->size() < instanceBytes) {
        if (tlasInstances_[f]) retired_.push_back({retireValue, {}, std::move(tlasInstances_[f])});
        if (instanceData_[f]) retired_.push_back({retireValue, {}, std::move(instanceData_[f])});
        const VkDeviceSize capacity = std::max<VkDeviceSize>(1024, count + count / 2);
        tlasInstances_[f] = std::make_unique<VulkanBuffer>(
            context_, capacity * sizeof(VkAccelerationStructureInstanceKHR),
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        instanceData_[f] = std::make_unique<VulkanBuffer>(
            context_, capacity * sizeof(RtInstanceData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        tlasInstances_[f]->setName("RT instancje TLAS");
        instanceData_[f]->setName("RT obiekty");
    }
    if (count > 0) {
        tlasInstances_[f]->upload(instances.data(), count * sizeof(VkAccelerationStructureInstanceKHR));
        instanceData_[f]->upload(instanceData.data(), count * sizeof(RtInstanceData));
    }
    Profiler::get().count("RT obiekty", static_cast<double>(count));
    Profiler::get().count("RT nowe BLAS", static_cast<double>(infos.size() - skinnedCount));
    Profiler::get().count("RT postacie (dopasowanie BLAS)", static_cast<double>(skinnedCount));

    // Ta sama lista obiektów co w TLAS tego slotu i żadnego nowego BLAS - struktura jest aktualna, budowa zbędna (dane
    // obiektów dla shaderów poszły wyżej - numery materiałów zmieniają się co klatkę). Nowy albo dopasowany BLAS może
    // mieć adres poprzedniego, więc lista wygląda tak samo, a treść nie - wtedy budują się od nowa wszystkie sloty.
    if (!infos.empty()) {
        for (TlasContent& content : tlasContent_) content.valid = false;
    }
    TlasContent& content = tlasContent_[f];
    if (content.valid && content.instances.size() == instances.size() &&
        (count == 0 || std::memcmp(content.instances.data(), instances.data(), count * sizeof(instances[0])) == 0)) {
        sceneBuilt_ = true;
        return;
    }
    content.instances = std::move(instances);
    content.valid = true;

    // TLAS: rozmiary dla tej liczby obiektów (struktura rośnie z zapasem).
    VkAccelerationStructureGeometryKHR tlasGeometry{};
    tlasGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    tlasGeometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tlasGeometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tlasGeometry.geometry.instances.data.deviceAddress = tlasInstances_[f]->deviceAddress();
    VkAccelerationStructureBuildGeometryInfoKHR tlasInfo = buildInfo(
        VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, &tlasGeometry);
    VkAccelerationStructureBuildSizesInfoKHR tlasSizes{};
    tlasSizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    fn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &tlasInfo, &count, &tlasSizes);
    if (!tlas_[f].handle || tlas_[f].size < tlasSizes.accelerationStructureSize) {
        if (tlas_[f].handle) retired_.push_back({retireValue, std::move(tlas_[f]), nullptr});
        tlas_[f] = {};
        tlas_[f].create(context_, fn_, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                          tlasSizes.accelerationStructureSize + tlasSizes.accelerationStructureSize / 2);
    }
    tlasInfo.dstAccelerationStructure = tlas_[f].handle;

    // Bufor roboczy (scratch): kawałek na każdą budowę BLAS, potem TLAS.
    VkDeviceSize scratchTotal = alignUp(tlasSizes.buildScratchSize, scratchAlign);
    for (VkDeviceSize s : scratchSizes) scratchTotal += s;
    if (!scratch_[f] || scratch_[f]->size() < scratchTotal) {
        if (scratch_[f]) retired_.push_back({retireValue, {}, std::move(scratch_[f])});
        scratch_[f] = std::make_unique<VulkanBuffer>(
            context_, scratchTotal + scratchTotal / 2,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, scratchAlign);
        scratch_[f]->setName("RT scratch");
    }
    const VkDeviceAddress scratch = scratch_[f]->deviceAddress();
    VkDeviceSize offset = 0;
    for (size_t i = 0; i < infos.size(); ++i) {
        infos[i].scratchData.deviceAddress = scratch + offset;
        offset += scratchSizes[i];
    }
    tlasInfo.scratchData.deviceAddress = scratch + offset;

    // Skinning compute -> budowa BLAS postaci czyta jego wierzchołki.
    if (skinned) {
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_ACCESS_2_SHADER_READ_BIT);
    }
    // Poprzednie użycie bufora roboczego i struktur tego slotu (sprzed kFrames klatek) - przed nowym zapisem.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                      VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
    if (!infos.empty()) {
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> rangePtrs(ranges.size());
        for (size_t i = 0; i < ranges.size(); ++i) rangePtrs[i] = &ranges[i];
        fn_.cmdBuild(cmd, static_cast<uint32_t>(infos.size()), infos.data(), rangePtrs.data());
        // BLAS gotowe, zanim TLAS je przeczyta.
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                          VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                          VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                          VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
    }
    const VkAccelerationStructureBuildRangeInfoKHR tlasRange{count, 0, 0, 0};
    const VkAccelerationStructureBuildRangeInfoKHR* tlasRangePtr = &tlasRange;
    fn_.cmdBuild(cmd, 1, &tlasInfo, &tlasRangePtr);
    // TLAS (i wierzchołki postaci po skinningu) gotowe dla promieni: w compute (cienie, oświetlenie, odbicia RT)
    // i w shaderze pikseli wody (bindScene).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    sceneBuilt_ = true;
}

}  // namespace engine3d
