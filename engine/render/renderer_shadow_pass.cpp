#include <algorithm>
#include <limits>
#include <cstdlib>
#include "render/renderer_impl.h"
#include "render/shader_path.h"

#include <functional>

#include <filesystem>

namespace engine3d {

// Mapy cieni: 4 kaskady słońca (warstwy 0-3) i atlas 2x2 świateł lokalnych (warstwa 4).
void Renderer::RendererImpl::recordShadowPass(VkCommandBuffer cmd, const RenderScene& scene) {
    // Tablica map cieni (5 warstw): z odczytu w shaderze (poprzednia klatka) na cel rysowania głębokości.
    vk::imageBarrier(cmd, {.image = shadowMapImage_.handle(),
                           .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                           .srcAccess = VK_ACCESS_2_NONE,
                           .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
                           .layerCount = kShadowLayerCount});

    sortShadowDraws(scene);

    // Culling list casterów jest niezależny dla każdej kaskady/światła - liczymy go równolegle,
    // a potem nagrywamy komendy w ustalonej kolejności (Vulkan recording zostaje na jednym wątku).
    {
    PROFILE_SCOPE("cienie.culling");
    shadowCullTaskCount_ = 0;
    if (sunLightIndex_ >= 0) {
        for (uint32_t cascade = 0; cascade < sunCascades_.count(); ++cascade) {
            // Daleka kaskada użyta ponownie: jej warstwa zostaje z poprzedniej klatki.
            if (sunCascades_.reused(cascade)) continue;
            ShadowCullTask& task = shadowCullTasks_[shadowCullTaskCount_++];
            task.lightViewProj = &sunCascades_.matrix(cascade);
            task.receivers = &sunCascades_.receivers(cascade);
            task.cullCenter = {};
            task.cullRadius = 0.0f;
            task.sun = true;
            task.extraMargin = sunCascades_.reuseMargin(cascade);
            task.depthSlack = sunCascades_.reuseDepthSlack(cascade);
            task.layer = cascade;
            task.atlasSlot = -1;
            task.resolution = shadowViewResolution(-1, -1);
        }
    }
    for (uint32_t slot = 0; slot < kLocalShadowSlots; ++slot) {
        if (!localShadowSlots_.slots()[slot].used) continue;
        const LightData& l = storedLights_[localShadowSlots_.slots()[slot].lightIndex];
        const Vec3 pos{l.position[0], l.position[1], l.position[2]};
        const bool point = static_cast<int>(l.direction[3]) == 2;
        // Reflektor: jeden widok (stożek). Punktowe: 6 ścian kostki - cień we wszystkie strony, także poziomo
        // od nisko położonego ognia (jeden widok w dół obejmował tylko małe koło pod światłem).
        const uint32_t faces = point ? kPointShadowFaces : 1u;
        for (uint32_t face = 0; face < faces; ++face) {
            ShadowCullTask& task = shadowCullTasks_[shadowCullTaskCount_++];
            if (point) {
                pointFaceViewProj_[slot][face] = pointShadowFaceMatrix(pos, face, l.params[2] * kLightReachFactor);
                task.lightViewProj = &pointFaceViewProj_[slot][face];
            } else {
                task.lightViewProj = &l.lightViewProj[0];
            }
            task.receivers = nullptr;
            task.cullCenter = pos;
            task.cullRadius = l.params[2] * kLightReachFactor;
            task.sun = false;
            task.layer = kLocalShadowLayer;
            task.extraMargin = 0.0f;
            task.depthSlack = 0.0f;
            task.atlasSlot = static_cast<int>(slot);
            task.cubeFace = point ? static_cast<int>(face) : -1;
            task.resolution = shadowViewResolution(task.atlasSlot, task.cubeFace);
        }
    }

    auto cullRange = [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) cullShadowCasters(shadowCullTasks_[i]);
    };
    if (jobSystem_ && shadowCullTaskCount_ > 1) jobSystem_->parallelFor(shadowCullTaskCount_, cullRange, 1);
    else cullRange(0, shadowCullTaskCount_);

    }

    {
    PROFILE_SCOPE("cienie.nagrywanie");
    shadowDrawCalls_ = 0;
    shadowTriangles_ = 0;
    // 1. Kaskady słońca - każda w osobnej warstwie.
    for (size_t i = 0; i < shadowCullTaskCount_; ++i) {
        const ShadowCullTask& task = shadowCullTasks_[i];
        if (!task.sun) continue;
        beginShadowLayer(cmd, task.layer);
        setShadowViewport(cmd, -1);
        drawShadowCasterList(cmd, task);
        vkCmdEndRendering(cmd);
    }

    // 2. Światła lokalne - wszystkie w jednej warstwie-atlasie, każde w swojej ćwiartce.
    bool localLayerOpen = false;
    for (size_t i = 0; i < shadowCullTaskCount_; ++i) {
        const ShadowCullTask& task = shadowCullTasks_[i];
        if (task.sun) continue;
        if (!localLayerOpen) {
            beginShadowLayer(cmd, kLocalShadowLayer);
            localLayerOpen = true;
        }
        setShadowViewport(cmd, task.atlasSlot, task.cubeFace);
        drawShadowCasterList(cmd, task);
    }
    if (localLayerOpen) vkCmdEndRendering(cmd);
    Profiler::get().count("rysowania cieni", static_cast<double>(shadowDrawCalls_));
    Profiler::get().count("trójkąty cieni", static_cast<double>(shadowTriangles_));
    }

    // Mapy cieni gotowe: zapisy głębokości widoczne dla odczytu w shaderze oświetlenia i w compute
    // (promienie słońca w mgle wolumetrycznej - IRenderFeature::afterShadows).
    vk::imageBarrier(cmd, {.image = shadowMapImage_.handle(),
                           .oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                           .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           .srcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                           .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                           .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
                           .layerCount = kShadowLayerCount});
}

// Kolejność rysowania cieni: raz na klatkę sortujemy paczki po rodzaju potoku (teren teselowany, zwykłe,
// animowane, przemieszczenie) i siatce - wtedy w każdej z 8 warstw (4 kaskady + 4 światła) kolejne paczki mają ten
// sam potok i bufory, a DrawBindCache pomija powtórne bindowanie, a drawShadowCasterList łączy je w serie instancji.
// Głębokość nie jest sortowana: shader cienia jest prawie pusty, więc kolejność od przodu niewiele daje. Przy okazji
// liczymy raz środek i połowę rozmiaru granic (AABB) każdej paczki - test "czy paczka trafia w mapę cieni" robimy
// potem dla wszystkich warstw bez przeliczania.
// Klucz 48-bitowy (6 przejść radix sortu): [47-46] rodzaj  [45] test alfy (osobny potok)  [44-16] skrót pary buforów (wierzchołki, indeksy)
// [15-0] tekstura albedo
// (seria instancji cieni wymaga tej samej tekstury - próg alfy liści). Radix sort (core/radix_sort.h) zamiast
// std::sort z porównaniem, które przy każdym kroku sięgało do paczki przez wskaźnik. Zbieżność skrótów dwóch
// siatek tylko przeplata ich paczki (drawShadowCasterList porównuje bufory przed połączeniem w serię).
void Renderer::RendererImpl::sortShadowDraws(const RenderScene& scene) {
    PROFILE_SCOPE("cienie.sortowanie");
    scene.gatherShadowPackets(shadowPacketPtrs_);
    shadowUnsorted_.clear();
    shadowUnsorted_.reserve(shadowPacketPtrs_.size());
    shadowSortKeys_.clear();
    shadowSortKeys_.reserve(shadowPacketPtrs_.size());
    for (const RenderPacket* p : shadowPacketPtrs_) {
        ShadowDraw d;
        d.packet = p;
        if (p->heightmapEnabled() && terrainShadowPipeline_ && tessellationEnabled_ && p->indexBuffer != VK_NULL_HANDLE) {
            d.kind = ShadowDrawKind::TessellatedTerrain;
        } else if (p->boneBuffer != VK_NULL_HANDLE) {
            d.kind = ShadowDrawKind::Skinned;
        } else if (p->tessellated && displacementShadowPipeline_ && tessellationEnabled_ &&
                   p->indexBuffer != VK_NULL_HANDLE) {
            d.kind = ShadowDrawKind::Displaced;   // relief z teselacji rzuca prawdziwy cień
        }
        d.alphaCutoff = shadowAlphaCutoff(*p);
        if (p->hasBounds) {
            d.center = (p->boundsMin + p->boundsMax) * 0.5f;
            d.extent = (p->boundsMax - p->boundsMin) * 0.5f;
        }
        uint64_t buffers = (reinterpret_cast<uintptr_t>(p->vertexBuffer) * 0x9E3779B97F4A7C15ull) ^
                           (reinterpret_cast<uintptr_t>(p->indexBuffer) * 0xC2B2AE3D27D4EB4Full);
        buffers >>= 35;   // 29 najstarszych (najlepiej wymieszanych) bitów
        const uint64_t key = (static_cast<uint64_t>(d.kind) << 46) | (static_cast<uint64_t>(d.alphaCutoff > 0.0f) << 45) | (buffers << 16) | (p->diffuseTextureIndex & 0xFFFFu);
        shadowSortKeys_.push_back({key, static_cast<uint32_t>(shadowUnsorted_.size())});
        shadowUnsorted_.push_back(d);
    }
    radixSort(shadowSortKeys_, sortScratch_);
    shadowOrder_.clear();
    shadowOrder_.reserve(shadowSortKeys_.size());
    for (const SortKey64& k : shadowSortKeys_) shadowOrder_.push_back(shadowUnsorted_[k.index]);
}

namespace {

// Czy granice paczki mogą trafić w mapę cieni widoku lightViewProj (x/y w [-1, 1] przestrzeni światła).
// Głębokości nie sprawdzamy: obiekt przed płaszczyzną światła i tak rzuca cień (depthClamp).
bool shadowBoundsVisible(const RenderPacket& packet, const Vec3& center, const Vec3& extent, const Matrix4& lightViewProj) {
    if (!packet.hasBounds) return true;
    const auto& m = lightViewProj.values;
    const bool ortho = m[3] == 0.0f && m[7] == 0.0f && m[11] == 0.0f;
    if (ortho) {
        // Rzut ortogonalny (kaskady słońca): w = 1 dla każdego punktu, więc granice pudełka w przestrzeni
        // światła liczy się wprost ze środka i połowy rozmiaru: |M| * extent (zamiast 8 narożników).
        const float x = m[0] * center.x + m[4] * center.y + m[8] * center.z + m[12];
        const float y = m[1] * center.x + m[5] * center.y + m[9] * center.z + m[13];
        const float ex = std::abs(m[0]) * extent.x + std::abs(m[4]) * extent.y + std::abs(m[8]) * extent.z;
        const float ey = std::abs(m[1]) * extent.x + std::abs(m[5]) * extent.y + std::abs(m[9]) * extent.z;
        const float w = m[15];
        return !(x - ex > w || x + ex < -w || y - ey > w || y + ey < -w);
    }
    // Perspektywa (reflektor, światło punktowe): 8 narożników, każdy z własnym w. Niewidoczne, gdy wszystkie
    // narożniki leżą po tej samej stronie jednej krawędzi kadru.
    int outL = 0, outR = 0, outB = 0, outT = 0, behind = 0;
    for (int c = 0; c < 8; ++c) {
        const Vec3 corner{(c & 1) ? packet.boundsMax.x : packet.boundsMin.x,
                          (c & 2) ? packet.boundsMax.y : packet.boundsMin.y,
                          (c & 4) ? packet.boundsMax.z : packet.boundsMin.z};
        const float x = m[0] * corner.x + m[4] * corner.y + m[8] * corner.z + m[12];
        const float y = m[1] * corner.x + m[5] * corner.y + m[9] * corner.z + m[13];
        const float w = m[3] * corner.x + m[7] * corner.y + m[11] * corner.z + m[15];
        if (w <= 0.0f) {   // za "okiem" światła lokalnego - położenia w kadrze nie da się ocenić
            ++behind;
            continue;
        }
        outL += (x < -w) ? 1 : 0;
        outR += (x > w) ? 1 : 0;
        outB += (y < -w) ? 1 : 0;
        outT += (y > w) ? 1 : 0;
    }
    return !(behind == 8 || outL == 8 || outR == 8 || outB == 8 || outT == 8);
}

// Zapas wokół obszaru odbiorców (w tekselach mapy cieni): filtr PCF i przesunięcie wzdłuż normalnej czytają
// mapę cieni trochę obok rzutu samego punktu.
constexpr float kReceiverMarginTexels = 16.0f;

} // namespace

// Wypełnia listę casterów widocznych w jednej kaskadzie/świetle (może działać równolegle).
void Renderer::RendererImpl::cullShadowCasters(ShadowCullTask& task) {
    task.draws.clear();
    if (!task.lightViewProj) return;
    const float cullR2 = (task.cullRadius + 30.0f) * (task.cullRadius + 30.0f);
    const float receiverMargin = kReceiverMarginTexels * 2.0f / static_cast<float>(kShadowMapSize) + task.extraMargin;
    for (const ShadowDraw& draw : shadowOrder_) {
        const RenderPacket& packet = *draw.packet;
        if (task.cullRadius > 0.0f) {
            const Vec3 p{packet.transform.values[12], packet.transform.values[13], packet.transform.values[14]};
            const Vec3 d = p - task.cullCenter;
            if (dot(d, d) > cullR2) continue;
        }
        if (!shadowBoundsVisible(packet, draw.center, draw.extent, *task.lightViewProj)) continue;
        if (task.receivers && packet.hasBounds && !shadowReachesReceivers(draw.center, draw.extent, *task.lightViewProj, *task.receivers,
                                                      receiverMargin, task.depthSlack)) {
            continue;
        }
        // Dziury z alfy potrzebują UV - siatka jak na ekran; pełnym obiektom wystarcza sam kształt.
        const DetailUse use = draw.alphaCutoff > 0.0f ? DetailUse::Look : DetailUse::Shape;
        task.draws.push_back({&draw, detailRange(packet, use, meshDetailPixels_, *task.lightViewProj, task.resolution, task.resolution)});
    }
    // Obiekty jednej siatki leżą już obok siebie; układamy je jeszcze wersjami, żeby każda wersja była jedną serią instancji.
    const auto sameMesh = [](const ShadowCullTask::Caster& a, const ShadowCullTask::Caster& b) {
        const RenderPacket &p = *a.draw->packet, &q = *b.draw->packet;
        return p.vertexBuffer == q.vertexBuffer && p.indexBuffer == q.indexBuffer && p.diffuseTextureIndex == q.diffuseTextureIndex;
    };
    for (auto begin = task.draws.begin(); begin != task.draws.end();) {
        auto end = begin + 1;
        bool mixed = false;
        for (; end != task.draws.end() && sameMesh(*begin, *end); ++end) mixed |= end->range != begin->range;
        if (mixed) std::stable_sort(begin, end, [](const auto& a, const auto& b) { return a.range.first < b.range.first; });
        begin = end;
    }
}

// Czy o kształcie obiektu w mapach cieni i w BVH decyduje alfa (jak odrzucanie w G-Buffera: alfa tekstury x alfa
// koloru materiału < Material::alphaCutoff): przezroczyste, materiał z alfą koloru
// poniżej 1 i tekstura z przezroczystymi tekselami (sprawdzana przy wczytaniu - textureHasAlpha_). Reszta jest pełna -
// bez odczytu tekstury w shaderze cieni i bez wołania shadera przy trafieniu promienia (szybciej).
bool Renderer::RendererImpl::alphaTested(const RenderPacket& p) const {
    if (!p.material) return false;
    if (p.material->isTransparent() || p.materialColor[3] < 1.0f) return true;
    return p.diffuseTextureIndex < textureHasAlpha_.size() && textureHasAlpha_[p.diffuseTextureIndex] != 0;
}

// Próg alfy w mapie cieni: obiekty z dziurami z alfy (alphaTested - liście, impostory, kraty z tekstury) nie rzucają
// cienia tam, gdzie tekstura jest przezroczysta - ten sam próg co G-Buffer (Material::alphaCutoff), przezroczyste
// materiały 0,5. Reszta bez odczytu tekstury (0 - shader cieni pomija próbkowanie).
float Renderer::RendererImpl::shadowAlphaCutoff(const RenderPacket& p) const {
    if (!alphaTested(p)) return 0.0f;
    return p.material->isTransparent() ? 0.5f : p.material->getAlphaCutoff();
}

// Nagrywa rysowanie casterów jednej mapy cieni (kaskady albo ćwiartki atlasu) - sama głębokość, z instancingiem serii.
void Renderer::RendererImpl::drawShadowCasterList(VkCommandBuffer cmd, const ShadowCullTask& task) {
    if (!task.lightViewProj) return;
    DrawBindCache bound;
    // Instancing: kolejne zwykłe siatki z tymi samymi buforami i tą samą teksturą albedo (lista jest posortowana
    // po siatce - sortShadowDraws) rysujemy jednym poleceniem, macierze idą do bufora instancji klatki.
    const auto& draws = task.draws;
    for (size_t i = 0; i < draws.size();) {
        const ShadowDraw& first = *draws[i].draw;
        const RenderPacket& a = *first.packet;
        size_t end = i + 1;
        if (instancingEnabled_ && first.kind == ShadowDrawKind::Mesh && a.indexBuffer != VK_NULL_HANDLE) {
            while (end < draws.size() && draws[end].draw->kind == ShadowDrawKind::Mesh) {
                const RenderPacket& b = *draws[end].draw->packet;
                if (b.vertexBuffer != a.vertexBuffer || b.indexBuffer != a.indexBuffer || draws[end].range != draws[i].range ||
                    b.diffuseTextureIndex != a.diffuseTextureIndex || draws[end].draw->alphaCutoff != first.alphaCutoff) break;
                ++end;
            }
        }
        uint32_t base = 0;
        GpuInstanceData* out = end - i > 1 ? allocateInstances(static_cast<uint32_t>(end - i), base) : nullptr;
        if (out) {
            // Mapa cieni nie robi przejścia LOD (lodFade = 0) - liczy się tylko macierz.
            for (size_t k = i; k < end; ++k) *out++ = GpuInstanceData{draws[k].draw->packet->transform};
            drawShadowCaster(cmd, bound, first, draws[i].range, *task.lightViewProj, task.sun, base, static_cast<uint32_t>(end - i));
        } else {
            for (size_t k = i; k < end; ++k) drawShadowCaster(cmd, bound, *draws[k].draw, draws[k].range, *task.lightViewProj, task.sun);
        }
        shadowTriangles_ += static_cast<uint64_t>(draws[i].range.count / 3) * (end - i);
        shadowDrawCalls_ += out ? 1u : static_cast<uint32_t>(end - i);
        i = end;
    }
}

// instanceCount > 0: jedno polecenie dla instanceCount kopii siatki, macierze w buforze instancji od instanceBase.
void Renderer::RendererImpl::drawShadowCaster(VkCommandBuffer cmd, DrawBindCache& bound, const ShadowDraw& draw,
                                              IndexRange range, const Matrix4& lightViewProj, bool sun, uint32_t instanceBase,
                                              uint32_t instanceCount) {
    const RenderPacket& packet = *draw.packet;
    VkDescriptorSet globalSet = descriptorSets_[currentFrame_];

    // Teren teselowany: cień z tej samej geometrii co na ekranie (teselacja + mapa wysokości).
    if (draw.kind == ShadowDrawKind::TessellatedTerrain) {
        bound.bindGlobalSet(cmd, terrainShadowPipelineLayout_, globalSet);
        bound.bindPipeline(cmd, sun ? terrainShadowSunPipeline_ : terrainShadowPipeline_);
        bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
        bound.bindIndexBuffer(cmd, packet.indexBuffer);
        TerrainShadowPushConstants push{};
        push.model = packet.transform;
        push.lightViewProj = lightViewProj;
        push.heightmapTextureSet = packet.terrain->heightmapTextureIndex;
        push.scaleY = packet.terrain->scaleY;
        push.tessellationFactor = packet.tessellationFactor;
        push.tessellationEdgePixels = packet.tessellationEdgePixels;
        push.layerWorldSize = packet.terrain->layerWorldSize;
        vkCmdPushConstants(cmd, terrainShadowPipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
                               VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(push), &push);
        vkCmdDrawIndexed(cmd, packet.indexCount, 1, 0, 0, 0);
        return;
    }

    // Materiał z przemieszczeniem: ta sama teselacja i ten sam relief co na ekranie (displacement_shadow.slang).
    if (draw.kind == ShadowDrawKind::Displaced) {
        bound.bindGlobalSet(cmd, displacementShadowPipelineLayout_, globalSet);
        bound.bindPipeline(cmd, sun ? displacementShadowSunPipeline_ : displacementShadowPipeline_);
        bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
        bound.bindIndexBuffer(cmd, packet.indexBuffer);
        DisplacementShadowPushConstants push{};
        push.model = packet.transform;
        push.lightViewProj = lightViewProj;
        push.materialIndex = packet.materialIndex;   // wysokość, teselacja i UV - z rekordu materiału
        vkCmdPushConstants(cmd, displacementShadowPipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
                               VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(push), &push);
        vkCmdDrawIndexed(cmd, packet.indexCount, 1, 0, 0, 0);
        return;
    }

    // Zwykłe i animowane siatki (animowane mają set 1 z macierzami kości - push descriptor - i drugi bufor wierzchołków).
    const bool skinned = draw.kind == ShadowDrawKind::Skinned;
    const VkPipelineLayout layout = skinned ? shadowSkinnedPipelineLayout_ : shadowPipelineLayout_;
    const ShadowPipelines& pipelines = skinned ? shadowSkinned_ : shadowMesh_;
    const bool cutout = draw.alphaCutoff > 0.0f;
    bound.bindGlobalSet(cmd, layout, globalSet);
    bound.bindPipeline(cmd, sun ? (cutout ? pipelines.sunCutout : pipelines.sun) : (cutout ? pipelines.localCutout : pipelines.local));
    if (skinned) pushBoneMatrices(cmd, layout, packet);

    bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
    if (packet.skinVertexBuffer != VK_NULL_HANDLE) bound.bindVertexBuffer(cmd, 1, packet.skinVertexBuffer);
    if (packet.indexBuffer == VK_NULL_HANDLE) return;
    bound.bindIndexBuffer(cmd, packet.indexBuffer);

    ShadowPushConstants push{};
    push.model = packet.transform;
    push.lightViewProj = lightViewProj;
    push.alphaCutoff = draw.alphaCutoff;
    push.baseColorTextureSet = packet.diffuseTextureIndex;
    push.instanceBase = instanceBase;
    push.useInstances = instanceCount > 0 ? 1u : 0u;
    push.impostorCards = packet.shaderParams.impostorCards ? 1u : 0u;
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDrawIndexed(cmd, range.count, std::max(instanceCount, 1u), range.first, 0, 0);
}

// Rozpoczyna rysowanie do jednej warstwy tablicy cieni (z wyczyszczeniem całej warstwy).
void Renderer::RendererImpl::beginShadowLayer(VkCommandBuffer cmd, uint32_t layer) {
    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = shadowMapLayerViews_[layer];
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {1.0f, 0};

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, {kShadowMapSize, kShadowMapSize}};
    info.layerCount = 1;
    info.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &info);
}

// Bok obszaru rysowania widoku cieni w tekselach: cała warstwa, ćwiartka atlasu albo jej kafelek 3x2 (ściana kostki).
float Renderer::RendererImpl::shadowViewResolution(int atlasSlot, int cubeFace) {
    const float size = static_cast<float>(kShadowMapSize) * (atlasSlot >= 0 ? 0.5f : 1.0f);
    return cubeFace >= 0 ? size / 3.0f : size;
}

// Obszar rysowania: cała warstwa (słońce, atlasSlot < 0) albo ćwiartka atlasu (światło lokalne).
void Renderer::RendererImpl::setShadowViewport(VkCommandBuffer cmd, int atlasSlot, int cubeFace) {
    const float size = shadowViewResolution(atlasSlot, cubeFace);
    float x = 0.0f, y = 0.0f;
    if (atlasSlot >= 0) {
        const float quarter = shadowViewResolution(atlasSlot, -1);
        x = static_cast<float>(atlasSlot % 2) * quarter;
        y = static_cast<float>(atlasSlot / 2) * quarter;
    }
    if (cubeFace >= 0) {
        // Ściana kostki: kafelek 3x2 w ćwiartce (ten sam układ co w projectShadow, shared/shadows/shadow_projection.slang).
        x += static_cast<float>(cubeFace % 3) * size;
        y += static_cast<float>(cubeFace / 3) * size;
    }
    const VkViewport viewport{x, y, size, size, 0.0f, 1.0f};
    const VkRect2D scissor{{static_cast<int32_t>(x), static_cast<int32_t>(y)},
                           {static_cast<uint32_t>(size), static_cast<uint32_t>(size)}};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

/**
 * Wybiera światła rzucające cień w tej klatce i wpisuje do ich danych, gdzie leży ich mapa (position.w - warstwa, -1 - bez
 * cienia):
 *  - pierwsze światło kierunkowe (słońce) -> kaskady w warstwach 0..kShadowCascades-1 (sunLightIndex_),
 *  - światła lokalne z castShadows -> ćwiartki atlasu; wybór i płynne przejścia: LocalShadowSlots (local_shadows.h).
 * Przy cieniach RT światła lokalne nie dostają ćwiartek: ich cień liczy promień do światła, więc rysowanie atlasu byłoby
 * pracą na darmo (08_game: ok. 0,7 ms GPU). Wyjątek: w kadrze są obiekty forward (szkło, przezroczyste) - nie mają piksela
 * w masce cieni RT, więc potrzebują zwykłej mapy. Kaskady słońca zostają zawsze - czyta je mgła wolumetryczna.
 */
void Renderer::RendererImpl::assignShadowSlots(const Vec3& cameraPos) {
    const auto now = std::chrono::steady_clock::now();
    // Pierwsza klatka / zatrzymanie w debugerze - najwyżej 0,1 s, bez skoku.
    const float dt = std::clamp(std::chrono::duration<float>(now - lastShadowAssign_).count(), 0.0f, 0.1f);
    lastShadowAssign_ = now;
    for (uint32_t i = 0; i < storedLightCount_; ++i) storedLights_[i].position[3] = -1.0f;
    sunLightIndex_ = -1;
    if (!shadowsEnabled()) {
        localShadowSlots_.clear();
        return;
    }

    // Światła kierunkowe są pierwsze na liście (setLights). Słońce pod horyzontem nie rzuca cieni - mapa "od spodu"
    // dawałaby w nocy bezsensowne cienie terenu.
    if (storedLightCount_ > 0 && static_cast<int>(storedLights_[0].direction[3]) == 1) {
        LightData& sun = storedLights_[0];
        if (!sunHorizon_ || sun.direction[1] >= -0.02f) {
            sunLightIndex_ = 0;
            sun.position[3] = 0.0f;
            sun.params[2] = sunHorizon_ ? 1.0f : 0.0f;   // shader: cienie gasną przy horyzoncie (kosmos: nie)
            sun.params[3] = static_cast<float>(sunCascades_.count());
        }
    }

    if (rtShadowsActive() && !forwardShadedInView_) {
        localShadowSlots_.clear();
        return;
    }
    const Vec3 focus = shadowFocusSet_ ? shadowFocus_ : cameraPos;
    localShadowLights_.clear();
    for (uint32_t i = 0; i < storedLightCount_; ++i) {
        const LightData& l = storedLights_[i];
        const float reach = l.params[2] * kLightReachFactor;
        if (static_cast<int>(l.direction[3]) == 1 || reach <= 0.0f || !storedLightShadows_[i]) continue;
        const Vec3 pos{l.position[0], l.position[1], l.position[2]};
        localShadowLights_.push_back({.lightIndex = i, .id = storedLightIds_[i], .priority = storedLightPriority_[i],
                                      .distance = length(pos - focus) - reach, .reach = reach,
                                      .visible = length(pos - cameraPos) - reach <= sunCascades_.reach()});
    }
    localShadowSlots_.update(localShadowLights_, activeLocalShadowSlots_, dt);

    // Warstwa atlasu, numer ćwiartki i siła cienia (lightViewProj[1] świateł lokalnych jest wolna - shadow_pcf.slang).
    for (uint32_t s = 0; s < kLocalShadowSlots; ++s) {
        const LocalShadowSlots::Slot& slot = localShadowSlots_.slots()[s];
        if (!slot.used) continue;
        LightData& l = storedLights_[slot.lightIndex];
        l.position[3] = static_cast<float>(kLocalShadowLayer);
        l.params[3] = static_cast<float>(s);
        l.lightViewProj[1].values[0] = slot.strength;
    }
}

// Macierze map cieni tej klatki: kaskady słońca i widoki reflektorów (ściany świateł punktowych liczy recordShadowPass, a
// w shaderze wybór ściany).
void Renderer::RendererImpl::updateShadowMatrices(const RenderView& view, const Matrix4& invViewProj) {
    sunCascades_.beginFrame(view, cameraFrustumCorners(invViewProj));
    if (sunLightIndex_ >= 0) {
        LightData& sun = storedLights_[sunLightIndex_];
        sunCascades_.aim({sun.direction[0], sun.direction[1], sun.direction[2]});
        for (uint32_t c = 0; c < sunCascades_.count(); ++c) sun.lightViewProj[c] = sunCascades_.matrix(c);
        // Dwie dalekie kaskady odświeżają się na zmianę, więc liczy się udział wszystkich, a nie jedna wybrana.
        uint32_t reused = 0;
        for (uint32_t c = 0; c < sunCascades_.count(); ++c) reused += sunCascades_.reused(c) ? 1u : 0u;
        Profiler::get().count("kaskady z poprzedniej klatki (procent)", 100.0 * reused / std::max(sunCascades_.count(), 1u));
    } else {
        sunCascades_.skip();
    }
    for (const LocalShadowSlots::Slot& slot : localShadowSlots_.slots()) {
        if (!slot.used) continue;
        LightData& l = storedLights_[slot.lightIndex];
        if (static_cast<int>(l.direction[3]) != 3) continue;
        l.lightViewProj[0] = spotShadowMatrix({l.position[0], l.position[1], l.position[2]},
                                              {l.direction[0], l.direction[1], l.direction[2]}, l.params[1],
                                              l.params[2] * kLightReachFactor);
    }
}

// Obszary cieni tej klatki dla ekstrakcji następnej: odrzuci nimi komórki obiektów, które nie mogą rzucić cienia w kadr.
void Renderer::RendererImpl::updateShadowCullVolumes(const RenderView& view) {
    ShadowCullVolumes& volumes = shadowCullVolumes_;
    volumes.valid = true;
    volumes.shadowsEnabled = shadowsEnabled();
    // Geometria poza kadrem do BVH: w zasięgu cieni słońca (gra dopasowuje go do swojej skali), ENGINE_RT_REACH wygrywa.
    static const std::optional<double> rtReach = env::number("ENGINE_RT_REACH");
    volumes.rayTracingReach = rtAnyActive() ? static_cast<float>(rtReach.value_or(sunCascades_.reach())) : 0.0f;
    volumes.cameraView = view.view;
    volumes.sunCascades.clear();
    volumes.sunReceivers.clear();
    volumes.localLights.clear();
    if (sunLightIndex_ >= 0) {
        for (uint32_t c = 0; c < sunCascades_.count(); ++c) {
            // Świeża macierz także dla kaskady użytej ponownie - następne rysowanie będzie z nowego widoku.
            volumes.sunCascades.push_back(sunCascades_.freshMatrix(c));
            volumes.sunReceivers.push_back(sunCascades_.receivers(c));
        }
    }
    for (const LocalShadowSlots::Slot& slot : localShadowSlots_.slots()) {
        if (!slot.used) continue;
        const LightData& l = storedLights_[slot.lightIndex];
        volumes.localLights.push_back({{l.position[0], l.position[1], l.position[2]}, l.params[2] * kLightReachFactor});
    }
}

// Tablica map cieni (warstwy: kaskady słońca + atlas świateł lokalnych), format D32, widoki na całość i na warstwy,
// sampler z porównaniem głębokości (sprzętowy PCF).
void Renderer::RendererImpl::createShadowResources() {
    VkDevice device = vulkanContext_->device();

    shadowMapImage_ = VulkanImage::create2D(vulkanContext_, kShadowMapSize, kShadowMapSize, 1,
        VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        kShadowLayerCount);
    shadowMapView_ = shadowMapImage_.createView(VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    shadowMapImage_.setName("mapa cieni (kaskady + atlas świateł)");

    // Pamięć jest rezerwowana na maksimum (preset High); niższe presety po prostu nie rysują części warstw.
    LOG_INFO("Mapy cieni: {} warstw {}x{} (D32) = {} MB VRAM (maks. kaskad słońca: {}, atlas świateł lokalnych: {} x {}^2)",
             kShadowLayerCount, kShadowMapSize, kShadowMapSize,
             static_cast<uint64_t>(kShadowLayerCount) * kShadowMapSize * kShadowMapSize * 4 / (1024 * 1024),
             kShadowCascades, kLocalShadowSlots, kShadowMapSize / 2);
    shadowMapLayerViews_.resize(kShadowLayerCount);
    for (uint32_t i = 0; i < kShadowLayerCount; i++) {
        shadowMapLayerViews_[i] = shadowMapImage_.createView(VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_VIEW_TYPE_2D, i, 1);
    }

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    samplerInfo.compareEnable = VK_TRUE;
    samplerInfo.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.maxLod = 1.0f;
    VkSampler shadowSampler = VK_NULL_HANDLE;
    vkCreateSampler(device, &samplerInfo, nullptr, &shadowSampler);
    shadowSampler_ = VulkanSampler(vulkanContext_, shadowSampler);

    registerTextureInBindless("shadow_map", shadowMapView_, shadowSampler_.handle());

    // Binding 2 setu 0: mapa cieni z samplerem porównującym (poza tablicą bindless).
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        writeBindlessImage(static_cast<uint32_t>(i), 0, shadowMapView_, shadowSampler_.handle(),
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 2);
    }

    transitionShadowMapLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

// Jednorazowa zmiana układu całej tablicy map cieni (przy tworzeniu zasobów).
void Renderer::RendererImpl::transitionShadowMapLayout(VkImageLayout newLayout) {
    VkCommandBuffer cmd = beginSingleTimeCommands();

    // Przejście całej tablicy map cieni; pełna bariera - wołane tylko przy tworzeniu zasobów.
    vk::imageBarrier(cmd, {.image = shadowMapImage_.handle(),
                           .oldLayout = shadowMapLayout_,
                           .newLayout = newLayout,
                           .srcStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, .srcAccess = VK_ACCESS_2_MEMORY_WRITE_BIT,
                           .dstStage = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                           .dstAccess = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                           .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
                           .layerCount = kShadowLayerCount});
    endSingleTimeCommands(cmd);
    shadowMapLayout_ = newLayout;
}

// Wspólne ustawienia potoków map cieni: tylko głębokość (D32, bez celów koloru) i przesunięcie głębokości
// przeciw "shadow acne". Każdy potok ma dwa warianty: światła lokalne i słońce.
// Słońce (rzut ortograficzny) dostaje depthClamp - obiekty przed bliską płaszczyzną kaskady (np. wzgórze daleko
// w stronę słońca) są dociskane do niej, zamiast znikać z mapy cieni. W rzucie perspektywicznym (światła lokalne)
// depthClamp wyłącza obcinanie geometrii za "okiem" światła i psuje mapę - stąd osobny wariant.
void Renderer::RendererImpl::buildShadowPipelinePair(vk::GraphicsPipelineBuilder& builder, VkPipelineLayout layout,
                                                     VkPipeline& localPipeline, VkPipeline& sunPipeline,
                                                     const std::string& name) {
    VkDevice device = vulkanContext_->device();
    builder.depthBias(1.25f, 1.75f).depthFormat(VK_FORMAT_D32_SFLOAT);
    localPipeline = builder.depthClamp(false).build(device, layout, name);
    sunPipeline = builder.depthClamp(vulkanContext_->isDepthClampSupported()).build(device, layout, name + "_sun");
}

/**
 * Potok map cieni dla terenu teselowanego (shader terrain_shadow): ta sama teselacja i wysokość z mapy
 * co teren na ekranie, więc cień powstaje z widocznej geometrii. Tworzony tylko, gdy GPU obsługuje teselację.
 */
void Renderer::RendererImpl::createTerrainShadowPipeline() {
    if (!vulkanContext_->isTessellationSupported()) return;
    VkDevice device = vulkanContext_->device();
    const std::string dir = shaderPath("terrain_shadow/terrain_shadow.");
    for (const char* ext : {"vert.spv", "tesc.spv", "tese.spv", "frag.spv"}) {
        if (!std::filesystem::exists(dir + ext)) {
            LOG_WARN("Brak shaderów terrain_shadow - cienie terenu z siatki CPU");
            return;
        }
    }
    const vk::ShaderModule vert(device, dir + "vert.spv");
    const vk::ShaderModule hull(device, dir + "tesc.spv");
    const vk::ShaderModule domain(device, dir + "tese.spv");
    const vk::ShaderModule frag(device, dir + "frag.spv");

    terrainShadowPipelineLayout_ = vk::createPipelineLayout(
        device, {descriptorSetLayout_}, sizeof(TerrainShadowPushConstants),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        "terrain_shadow");
    vk::GraphicsPipelineBuilder builder;
    builder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, hull, "hullMain")
        .shader(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, domain, "domainMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, "fragmentMain")
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .patches(3)
        .cull(VK_CULL_MODE_NONE);   // teren to "skorupa" - cień rzucają obie strony
    buildShadowPipelinePair(builder, terrainShadowPipelineLayout_, terrainShadowPipeline_, terrainShadowSunPipeline_,
                            "terrain_shadow");
}

/**
 * Potok map cieni dla materiałów z przemieszczeniem (shader displacement_shadow): ta sama teselacja i ten sam relief
 * z mapy wysokości co obraz (shared/object/displacement.slang). Tylko gdy GPU obsługuje teselację.
 */
void Renderer::RendererImpl::createDisplacementShadowPipeline() {
    if (!vulkanContext_->isTessellationSupported()) return;
    VkDevice device = vulkanContext_->device();
    const std::string dir = shaderPath("displacement_shadow/displacement_shadow.");
    for (const char* ext : {"vert.spv", "tesc.spv", "tese.spv", "frag.spv"}) {
        if (!std::filesystem::exists(dir + ext)) {
            LOG_WARN("Brak shaderów displacement_shadow - przemieszczone materiały rzucają cień płaskiej siatki");
            return;
        }
    }
    const vk::ShaderModule vert(device, dir + "vert.spv");
    const vk::ShaderModule hull(device, dir + "tesc.spv");
    const vk::ShaderModule domain(device, dir + "tese.spv");
    const vk::ShaderModule frag(device, dir + "frag.spv");

    displacementShadowPipelineLayout_ = vk::createPipelineLayout(
        device, {descriptorSetLayout_}, sizeof(DisplacementShadowPushConstants),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        "displacement_shadow");
    vk::GraphicsPipelineBuilder builder;
    builder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, hull, "hullMain")
        .shader(VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, domain, "domainMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, "fragmentMain")
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .patches(3);
    buildShadowPipelinePair(builder, displacementShadowPipelineLayout_, displacementShadowPipeline_,
                            displacementShadowSunPipeline_, "displacement_shadow");
}

// Potoki cieni zwykłych siatek: tylko głębokość (bez koloru), depth bias przeciw "shadow acne". Shader pikseli mają tylko
// obiekty z dziurami z alfy: `discard` w shaderze - nawet niewykonany - każe karcie czekać z zapisem głębokości na jego wynik.
void Renderer::RendererImpl::createShadowPipeline() {
    VkDevice device = vulkanContext_->device();
    const vk::ShaderModule vert(device, shaderPath("shadow_depth/shadow_depth.vert.spv"));
    const vk::ShaderModule frag(device, shaderPath("shadow_depth/shadow_depth.frag.spv"));

    shadowPipelineLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_}, sizeof(ShadowPushConstants),
                                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "shadow");
    vk::GraphicsPipelineBuilder builder;
    // Tylko atrybuty czytane przez vertex shader (cienie: pozycja + UV dla alpha-testu).
    builder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()));
    buildShadowPipelinePair(builder, shadowPipelineLayout_, shadowMesh_.local, shadowMesh_.sun, "shadow");
    builder.shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, "fragmentMain");
    buildShadowPipelinePair(builder, shadowPipelineLayout_, shadowMesh_.localCutout, shadowMesh_.sunCutout, "shadow_cutout");
}

// Potok cieni postaci animowanych (skinning jak w G-Bufferze, set 1 = macierze kości).
void Renderer::RendererImpl::createShadowSkinnedPipeline() {
    VkDevice device = vulkanContext_->device();
    const vk::ShaderModule vert(device, shaderPath("shadow_depth_skinned/shadow_depth_skinned.vert.spv"));
    const vk::ShaderModule frag(device, shaderPath("shadow_depth_skinned/shadow_depth_skinned.frag.spv"));

    shadowSkinnedPipelineLayout_ = vk::createPipelineLayout(
        device, {descriptorSetLayout_, boneDescriptorSetLayout_}, sizeof(ShadowPushConstants),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "shadow_skinned");
    vk::GraphicsPipelineBuilder builder;
    builder.shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .vertexInput(SkinVertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), SkinVertex::attributeDescriptions()));
    buildShadowPipelinePair(builder, shadowSkinnedPipelineLayout_, shadowSkinned_.local, shadowSkinned_.sun, "shadow_skinned");
    builder.shader(VK_SHADER_STAGE_FRAGMENT_BIT, frag, "fragmentMain");
    buildShadowPipelinePair(builder, shadowSkinnedPipelineLayout_, shadowSkinned_.localCutout, shadowSkinned_.sunCutout,
                            "shadow_skinned_cutout");
}

} // namespace engine3d
