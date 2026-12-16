// renderer_raytracing.cpp - scena dla śledzenia promieni: struktury przyspieszające (BVH) budowane na GPU.
//
// Co klatkę (recordRayTracingScene, przed cieniami):
//   1. obiekty sceny = paczki cieni (te same, które rzucają cień w mapach cieni; castShadows = false - pomijane),
//   2. każda siatka dostaje BLAS (drzewo jej trójkątów) - raz; postać z kośćmi: skinning compute (rt/rt_skin.slang)
//      i BLAS od nowa co klatkę (osobny na klatkę w locie, bo poprzednią mogą jeszcze czytać promienie),
//   3. TLAS - lista obiektów (BLAS + macierz świata) - od nowa co klatkę, osobny na klatkę w locie,
//   4. RtInstance - dla shaderów: gdzie są wierzchołki obiektu i jaki ma materiał (barwa trafienia, test alfy).
// Siatkę zmienioną albo usuniętą zgłasza MeshManager (forgetRayTracingBuffer) - jej BLAS idzie do kolejki
// wycofanych i znika, gdy GPU skończy klatki, które mogły go używać (wartość timeline).
// Przebiegi czytające TLAS (cienie RT, oświetlenie RT): renderer_rt_passes.cpp.
#include "render/renderer_impl.h"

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

// Potoki RT (raz przy starcie). Bez RT w karcie (albo ENGINE_RAYTRACING=0) nic nie tworzy - przełączniki w panelu
// są wtedy nieaktywne. ENGINE_RT_SHADOWS / ENGINE_RT_GI = 0|1 - włączenie od startu (porównania, zrzuty).
void Renderer::RendererImpl::createRayTracingResources() {
    if (const char* v = std::getenv("ENGINE_RT_SHADOWS")) rtShadowsEnabled_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_RT_SOFT_SHADOWS")) rtSoftShadows_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_RT_GI")) rtLightingEnabled_ = v[0] != '0';
    if (const char* v = std::getenv("ENGINE_RT_REFLECTIONS")) rtReflectionsEnabled_ = v[0] != '0';
    if (!vulkanContext_->rayQueryEnabled()) return;
    VkDevice device = vulkanContext_->device();
    if (!rtFn_.load(device)) {
        LOG_WARN("Śledzenie promieni: brak funkcji VK_KHR_acceleration_structure - RT wyłączone");
        return;
    }
    try {
        rtTraceSetLayout_ = createComputePushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,   // G-Buffer: tylko Load, bez samplera
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE});   // 8-9: tylko cienie RT (przeszkoda, promień rozmycia)
        rtSkinSetLayout_ = createComputePushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER});
        rtGiSetLayout_ = createComputePushSetLayout(device, {
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE});
        rtTraceLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_, rtTraceSetLayout_}, sizeof(RtPush),
                                                  VK_SHADER_STAGE_COMPUTE_BIT, "rt_trace");
        rtSkinLayout_ = vk::createPipelineLayout(device, {rtSkinSetLayout_}, 16, VK_SHADER_STAGE_COMPUTE_BIT, "rt_skin");
        rtGiLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_, rtGiSetLayout_}, sizeof(RtPush),
                                               VK_SHADER_STAGE_COMPUTE_BIT, "rt_gi");
        const std::string dir = "bin/assets/shaders/rt/";
        rtShadowPipeline_ = vk::createComputePipeline(device, rtTraceLayout_, dir + "rt_shadows.comp.spv", "mainShadows");
        rtShadowWindowPipeline_ = vk::createComputePipeline(device, rtTraceLayout_, dir + "rt_shadow_window.comp.spv",
                                                            "mainShadowWindow");
        rtShadowBlurPipeline_ = vk::createComputePipeline(device, rtTraceLayout_, dir + "rt_shadow_blur.comp.spv",
                                                          "mainShadowBlur");
        rtGiTracePipeline_ = vk::createComputePipeline(device, rtTraceLayout_, dir + "rt_gi_trace.comp.spv", "mainTrace");
        rtSkinPipeline_ = vk::createComputePipeline(device, rtSkinLayout_, dir + "rt_skin.comp.spv", "mainSkin");
        rtGiShadePipeline_ = vk::createComputePipeline(device, rtGiLayout_, dir + "rt_gi_shade.comp.spv", "mainShade");
        rtGiTemporalPipeline_ = vk::createComputePipeline(device, rtGiLayout_, dir + "rt_gi_temporal.comp.spv", "mainTemporal");
        rtGiFilterPipeline_ = vk::createComputePipeline(device, rtGiLayout_, dir + "rt_gi_filter.comp.spv", "mainFilter");
        rtReflectPipeline_ = vk::createComputePipeline(device, rtTraceLayout_, dir + "rt_reflect.comp.spv", "mainReflect");
        rtReflectTemporalPipeline_ = vk::createComputePipeline(device, rtGiLayout_, dir + "rt_reflect_temporal.comp.spv",
                                                               "mainReflectTemporal");
        rtReflectFilterPipeline_ = vk::createComputePipeline(device, rtGiLayout_, dir + "rt_reflect_filter.comp.spv",
                                                             "mainReflectFilter");
        rtPointSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_NEAREST));
        rtLinearSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_LINEAR));
        rtPipelinesReady_ = true;
        LOG_INFO("Śledzenie promieni gotowe (cienie RT: {}, oświetlenie RT: {}, odbicia RT: {})",
                 rtShadowsEnabled_ ? "tak" : "nie", rtLightingEnabled_ ? "tak" : "nie",
                 rtReflectionsEnabled_ ? "tak" : "nie");
    } catch (const std::exception& e) {
        LOG_WARN("Śledzenie promieni niedostępne: {}", e.what());
        destroyRayTracingResources();
    }
}

// Wszystko, co należy do RT: potoki, struktury, bufory. Wołane przy zamykaniu (GPU już bezczynne).
void Renderer::RendererImpl::destroyRayTracingResources() {
    VkDevice device = vulkanContext_->device();
    destroyRayTracingImages();
    for (auto& [key, blas] : rtBlas_) blas.accel.destroy(device, rtFn_);
    rtBlas_.clear();
    for (auto& [key, skin] : rtSkinned_) {
        for (int f = 0; f < kMaxFrames; ++f) skin.accel[f].destroy(device, rtFn_);
    }
    rtSkinned_.clear();
    for (auto& r : rtRetired_) r.accel.destroy(device, rtFn_);
    rtRetired_.clear();
    for (int f = 0; f < kMaxFrames; ++f) {
        rtTlas_[f].destroy(device, rtFn_);
        rtTlasInstances_[f].reset();
        rtInstanceData_[f].reset();
        rtScratch_[f].reset();
    }
    for (VkPipeline* p : {&rtShadowPipeline_, &rtShadowWindowPipeline_, &rtShadowBlurPipeline_, &rtGiTracePipeline_, &rtSkinPipeline_, &rtGiShadePipeline_,
                          &rtGiTemporalPipeline_, &rtGiFilterPipeline_, &rtReflectPipeline_,
                          &rtReflectTemporalPipeline_, &rtReflectFilterPipeline_}) {
        if (*p) vkDestroyPipeline(device, *p, nullptr);
        *p = VK_NULL_HANDLE;
    }
    for (VkPipelineLayout* l : {&rtTraceLayout_, &rtSkinLayout_, &rtGiLayout_}) {
        if (*l) vkDestroyPipelineLayout(device, *l, nullptr);
        *l = VK_NULL_HANDLE;
    }
    for (VkDescriptorSetLayout* l : {&rtTraceSetLayout_, &rtSkinSetLayout_, &rtGiSetLayout_}) {
        if (*l) vkDestroyDescriptorSetLayout(device, *l, nullptr);
        *l = VK_NULL_HANDLE;
    }
    rtPointSampler_.reset();
    rtLinearSampler_.reset();
    rtPipelinesReady_ = false;
}

// Bufor siatki przestał do niej należeć (updateMesh, nadpisanie, usunięcie) - BVH zbudowane z niego są nieaktualne,
// a ten sam VkBuffer może wrócić z innymi danymi. GPU może jeszcze śledzić promienie w starym BVH - do kolejki.
void Renderer::RendererImpl::forgetRayTracingBuffer(VkBuffer buffer) {
    if (!rtPipelinesReady_ || buffer == VK_NULL_HANDLE) return;
    const uint64_t value = vulkanContext_->graphicsTimeline().submittedValue() + 1;
    for (auto it = rtBlas_.begin(); it != rtBlas_.end();) {
        if (it->first.vertexBuffer == buffer || it->first.indexBuffer == buffer) {
            rtRetired_.push_back({value, std::move(it->second.accel), nullptr});
            it = rtBlas_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = rtSkinned_.begin(); it != rtSkinned_.end();) {
        if (it->first.vertexBuffer == buffer) {
            for (int f = 0; f < kMaxFrames; ++f)
                rtRetired_.push_back({value, std::move(it->second.accel[f]), std::move(it->second.vertices[f])});
            it = rtSkinned_.erase(it);
        } else {
            ++it;
        }
    }
}

// Niszczy wycofane struktury i bufory, których GPU już nie czyta (timeline minął ich wartość).
void Renderer::RendererImpl::collectRetiredRayTracing() {
    if (rtRetired_.empty()) return;
    const uint64_t done = vulkanContext_->graphicsTimeline().completedValue();
    VkDevice device = vulkanContext_->device();
    std::erase_if(rtRetired_, [&](RtRetired& r) {
        if (r.timelineValue > done) return false;
        r.accel.destroy(device, rtFn_);
        r.buffer.reset();
        return true;
    });
}

// BVH sceny tej klatki. Nagrywane przed cieniami - budowa na GPU idzie równolegle z resztą przygotowań, a przebiegi
// RT po G-Bufferze dostają gotowy TLAS.
void Renderer::RendererImpl::recordRayTracingScene(VkCommandBuffer cmd, const RenderScene& scene) {
    rtSceneBuilt_ = false;
    collectRetiredRayTracing();
    if (!rtAnyActive()) return;
    VkDevice device = vulkanContext_->device();
    const int f = currentFrame_;
    const uint64_t retireValue = vulkanContext_->graphicsTimeline().submittedValue() + 1;
    ++rtFrameCounter_;

    scene.gatherRayTracingPackets(rtPackets_);   // osobna lista - niezależna od cieni (RenderScene)
    std::vector<VkAccelerationStructureInstanceKHR> instances;
    std::vector<RtInstanceData> instanceData;
    instances.reserve(rtPackets_.size());
    instanceData.reserve(rtPackets_.size());
    // Budowy BLAS tej klatki: geometrie muszą mieć stałe adresy (wskaźniki w infos) - rezerwujemy z góry.
    std::vector<VkAccelerationStructureGeometryKHR> geometries;
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges;
    std::vector<VkDeviceSize> scratchSizes;
    geometries.reserve(rtPackets_.size());
    infos.reserve(rtPackets_.size());
    ranges.reserve(rtPackets_.size());
    bool skinned = false;
    uint32_t skinnedCount = 0;
    const VkDeviceSize scratchAlign = vulkanContext_->accelerationScratchAlignment();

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
            rtFn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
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
        rtFn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangles, &sizes);
        if (accel.handle && accel.size < sizes.accelerationStructureSize) {
            rtRetired_.push_back({retireValue, std::move(accel), nullptr});   // za mała (postać z większą siatką)
            accel = {};
        }
        if (!accel.handle)
            accel.create(vulkanContext_, rtFn_, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, sizes.accelerationStructureSize);
        info.dstAccelerationStructure = accel.handle;
        infos.push_back(info);
        ranges.push_back({triangles, 0, 0, 0});
        scratchSizes.push_back(alignUp(sizes.buildScratchSize, scratchAlign));
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtSkinPipeline_);
    for (const RenderPacket* p : rtPackets_) {
        if (p->vertexBuffer == VK_NULL_HANDLE || p->indexBuffer == VK_NULL_HANDLE || p->indexCount < 3 ||
            p->vertexCount == 0 || p->instanceBuffer != VK_NULL_HANDLE)
            continue;
        const uint32_t triangles = p->indexCount / 3;
        const VkDeviceAddress indexAddress = bufferAddress(device, p->indexBuffer);
        VkDeviceAddress blasAddress = 0;
        VkDeviceAddress vertexAddress = 0;
        if (p->boneBuffer != VK_NULL_HANDLE && p->skinVertexBuffer != VK_NULL_HANDLE) {
            // Postać z kośćmi: wierzchołki w bieżącej pozie do bufora tej klatki, BVH od nowa.
            RtSkinned& s = rtSkinned_[RtSkinKey{p->vertexBuffer, p->boneBuffer, p->boneOffset}];
            s.lastUsedFrame = rtFrameCounter_;
            const VkDeviceSize bytes = VkDeviceSize{p->vertexCount} * sizeof(Vertex);
            if (!s.vertices[f] || s.vertices[f]->size() < bytes) {
                if (s.vertices[f]) rtRetired_.push_back({retireValue, {}, std::move(s.vertices[f])});
                s.vertices[f] = std::make_unique<VulkanBuffer>(
                    vulkanContext_, bytes,
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                        VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            }
            const VkDescriptorBufferInfo src = wholeBuffer(p->vertexBuffer);
            const VkDescriptorBufferInfo skin = wholeBuffer(p->skinVertexBuffer);
            const VkDescriptorBufferInfo bones{p->boneBuffer, p->boneOffset, p->boneRange};
            const VkDescriptorBufferInfo dst = wholeBuffer(s.vertices[f]->handle());
            VkWriteDescriptorSet writes[4]{};
            const VkDescriptorBufferInfo* infosB[4] = {&src, &skin, &bones, &dst};
            for (uint32_t i = 0; i < 4; ++i) {
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstBinding = i;
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = infosB[i];
            }
            vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, rtSkinLayout_, 0, 4, writes);
            const uint32_t push[4] = {p->vertexCount, 0, 0, 0};
            vkCmdPushConstants(cmd, rtSkinLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), push);
            vkCmdDispatch(cmd, (p->vertexCount + 63) / 64, 1, 1);
            skinned = true;
            ++skinnedCount;
            vertexAddress = s.vertices[f]->deviceAddress();
            // Ta sama siatka co przy ostatniej pełnej budowie i niedawno budowana - wystarczy dopasowanie (refit).
            const bool update = s.accel[f].handle && s.builtVertexCount[f] == p->vertexCount &&
                                s.updatesSinceBuild[f] < kRtSkinRebuildInterval;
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
            auto [it, inserted] = rtBlas_.try_emplace(RtBlasKey{p->vertexBuffer, p->indexBuffer, p->indexCount});
            RtBlas& blas = it->second;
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
        const bool alphaTest = alphaTested(*p);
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
    for (auto it = rtSkinned_.begin(); it != rtSkinned_.end();) {
        if (rtFrameCounter_ - it->second.lastUsedFrame > 2 * kMaxFrames) {
            for (int s = 0; s < kMaxFrames; ++s)
                rtRetired_.push_back({retireValue, std::move(it->second.accel[s]), std::move(it->second.vertices[s])});
            it = rtSkinned_.erase(it);
        } else {
            ++it;
        }
    }

    // Bufory tej klatki: instancje TLAS i opisy obiektów (pamięć hosta - CPU pisze, GPU czyta przy budowie i w shaderach).
    const uint32_t count = static_cast<uint32_t>(instances.size());
    const VkDeviceSize instanceBytes = std::max<VkDeviceSize>(1, count) * sizeof(VkAccelerationStructureInstanceKHR);
    if (!rtTlasInstances_[f] || rtTlasInstances_[f]->size() < instanceBytes) {
        if (rtTlasInstances_[f]) rtRetired_.push_back({retireValue, {}, std::move(rtTlasInstances_[f])});
        if (rtInstanceData_[f]) rtRetired_.push_back({retireValue, {}, std::move(rtInstanceData_[f])});
        const VkDeviceSize capacity = std::max<VkDeviceSize>(1024, count + count / 2);
        rtTlasInstances_[f] = std::make_unique<VulkanBuffer>(
            vulkanContext_, capacity * sizeof(VkAccelerationStructureInstanceKHR),
            VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        rtInstanceData_[f] = std::make_unique<VulkanBuffer>(
            vulkanContext_, capacity * sizeof(RtInstanceData), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        rtTlasInstances_[f]->setName("RT instancje TLAS");
        rtInstanceData_[f]->setName("RT obiekty");
    }
    if (count > 0) {
        rtTlasInstances_[f]->upload(instances.data(), count * sizeof(VkAccelerationStructureInstanceKHR));
        rtInstanceData_[f]->upload(instanceData.data(), count * sizeof(RtInstanceData));
    }

    // TLAS: rozmiary dla tej liczby obiektów (struktura rośnie z zapasem).
    VkAccelerationStructureGeometryKHR tlasGeometry{};
    tlasGeometry.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    tlasGeometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tlasGeometry.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tlasGeometry.geometry.instances.data.deviceAddress = rtTlasInstances_[f]->deviceAddress();
    VkAccelerationStructureBuildGeometryInfoKHR tlasInfo = buildInfo(
        VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR, &tlasGeometry);
    VkAccelerationStructureBuildSizesInfoKHR tlasSizes{};
    tlasSizes.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR;
    rtFn_.getBuildSizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &tlasInfo, &count, &tlasSizes);
    if (!rtTlas_[f].handle || rtTlas_[f].size < tlasSizes.accelerationStructureSize) {
        if (rtTlas_[f].handle) rtRetired_.push_back({retireValue, std::move(rtTlas_[f]), nullptr});
        rtTlas_[f] = {};
        rtTlas_[f].create(vulkanContext_, rtFn_, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR,
                          tlasSizes.accelerationStructureSize + tlasSizes.accelerationStructureSize / 2);
    }
    tlasInfo.dstAccelerationStructure = rtTlas_[f].handle;

    // Bufor roboczy (scratch): kawałek na każdą budowę BLAS, potem TLAS.
    VkDeviceSize scratchTotal = alignUp(tlasSizes.buildScratchSize, scratchAlign);
    for (VkDeviceSize s : scratchSizes) scratchTotal += s;
    if (!rtScratch_[f] || rtScratch_[f]->size() < scratchTotal) {
        if (rtScratch_[f]) rtRetired_.push_back({retireValue, {}, std::move(rtScratch_[f])});
        rtScratch_[f] = std::make_unique<VulkanBuffer>(
            vulkanContext_, scratchTotal + scratchTotal / 2,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, scratchAlign);
        rtScratch_[f]->setName("RT scratch");
    }
    const VkDeviceAddress scratch = rtScratch_[f]->deviceAddress();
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
    // Poprzednie użycie bufora roboczego i struktur tego slotu (sprzed kMaxFrames klatek) - przed nowym zapisem.
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                      VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
    if (!infos.empty()) {
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> rangePtrs(ranges.size());
        for (size_t i = 0; i < ranges.size(); ++i) rangePtrs[i] = &ranges[i];
        rtFn_.cmdBuild(cmd, static_cast<uint32_t>(infos.size()), infos.data(), rangePtrs.data());
        // BLAS gotowe, zanim TLAS je przeczyta.
        vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                          VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
                          VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                          VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
    }
    const VkAccelerationStructureBuildRangeInfoKHR tlasRange{count, 0, 0, 0};
    const VkAccelerationStructureBuildRangeInfoKHR* tlasRangePtr = &tlasRange;
    rtFn_.cmdBuild(cmd, 1, &tlasInfo, &tlasRangePtr);
    // TLAS gotowy dla promieni w compute (cienie, oświetlenie RT).
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR);
    rtInstanceCount_ = count;
    rtSceneBuilt_ = true;
    Profiler::get().count("RT obiekty", static_cast<double>(count));
    Profiler::get().count("RT nowe BLAS", static_cast<double>(infos.size() - skinnedCount));
    Profiler::get().count("RT postacie (dopasowanie BLAS)", static_cast<double>(skinnedCount));
}

// --- Renderer (interfejs publiczny) ---
// Czy karta i sterownik mają śledzenie promieni (potoki RT gotowe) - bez tego przełączniki nic nie zmieniają.
bool Renderer::rayTracingSupported() const { return impl_->rayTracingAvailable(); }
// Oświetlenie RT zamiast nieba x GTAO (panel F6).
void Renderer::setRayTracedLighting(bool enabled) { impl_->setRayTracedLighting(enabled); }
bool Renderer::rayTracedLighting() const { return impl_->rayTracedLighting(); }
void Renderer::setRayTracedReflections(bool enabled) { impl_->setRayTracedReflections(enabled); }
bool Renderer::rayTracedReflections() const { return impl_->rayTracedReflections(); }
// Któryś przebieg RT włączony (i karta go ma) - ekstrakcja zbiera geometrię do BVH.
bool Renderer::rayTracingSceneNeeded() const { return impl_->rtAnyActive(); }
// Cienie RT zamiast map cieni (panel F6).
void Renderer::setRayTracedShadows(bool enabled) { impl_->setRayTracedShadows(enabled); }
bool Renderer::rayTracedShadows() const { return impl_->rayTracedShadows(); }
// Miękkie cienie RT (półcień z rozmiaru źródła światła) albo ostre - panel F6.
void Renderer::setRayTracedSoftShadows(bool enabled) { impl_->setRayTracedSoftShadows(enabled); }
bool Renderer::rayTracedSoftShadows() const { return impl_->rayTracedSoftShadows(); }
// Bufor siatki wycofany przez MeshManager - usuwa zbudowane z niego BVH.
void Renderer::forgetRayTracingBuffer(VkBuffer buffer) { impl_->forgetRayTracingBuffer(buffer); }

}  // namespace engine3d
