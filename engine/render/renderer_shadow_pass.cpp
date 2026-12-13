#include <algorithm>
#include <limits>
#include <cstdlib>
#include "render/renderer_impl.h"

#include <functional>

#include <filesystem>

namespace engine3d {

Matrix4 pointShadowFaceMatrix(const Vec3& pos, int face, float range);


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
    for (const ShadowCaster& caster : shadowCasters_) {
        if (caster.atlasSlot >= 0) continue;
        const LightData& l = storedLights_[caster.lightIndex];
        for (uint32_t cascade = 0; cascade < caster.cascadeCount && shadowCullTaskCount_ < shadowCullTasks_.size(); ++cascade) {
            // Najdalsza kaskada użyta ponownie (reuseFarCascade): jej warstwa zostaje z poprzedniej klatki.
            if (cascade + 1 == caster.cascadeCount && farCascadeReused_[caster.lightIndex]) continue;
            ShadowCullTask& task = shadowCullTasks_[shadowCullTaskCount_++];
            task.lightViewProj = &l.lightViewProj[cascade];
            // ENGINE_SHADOW_RECEIVER_CULL=0 - tylko kwadrat kaskady (porównania).
            static const bool receiverCull = [] {
                const char* v = std::getenv("ENGINE_SHADOW_RECEIVER_CULL");
                return !(v && v[0] == '0');
            }();
            task.receivers = receiverCull ? &cascadeReceivers_[caster.lightIndex][cascade] : nullptr;
            task.cullCenter = {};
            task.cullRadius = 0.0f;
            task.sun = true;
            // Daleka kaskada rysowana z myślą o ponownym użyciu (reuseFarCascade) - casterzy z większym zapasem.
            task.extraMargin = cascade + 1 == caster.cascadeCount && farCascade_[caster.lightIndex].valid
                                   ? kFarCascadeReuseMargin : 0.0f;
            task.depthSlack = task.extraMargin > 0.0f ? farCascadeDepthSlack(l.lightViewProj[cascade]) : 0.0f;
            task.layer = caster.layer + cascade;
            task.atlasSlot = -1;
        }
    }
    for (const ShadowCaster& caster : shadowCasters_) {
        if (caster.atlasSlot < 0) continue;
        const LightData& l = storedLights_[caster.lightIndex];
        const Vec3 pos{l.position[0], l.position[1], l.position[2]};
        const bool point = static_cast<int>(l.direction[3]) == 2;
        // Reflektor: jeden widok (stożek). Punktowe: 6 ścian kostki - cień we wszystkie strony, także poziomo
        // od nisko położonego ognia (jeden widok w dół obejmował tylko małe koło pod światłem).
        const int faces = point ? static_cast<int>(kPointShadowFaces) : 1;
        for (int face = 0; face < faces && shadowCullTaskCount_ < shadowCullTasks_.size(); ++face) {
            ShadowCullTask& task = shadowCullTasks_[shadowCullTaskCount_++];
            if (point) {
                pointFaceViewProj_[caster.atlasSlot][face] = pointShadowFaceMatrix(pos, face, l.params[2] * kLightReachFactor);
                task.lightViewProj = &pointFaceViewProj_[caster.atlasSlot][face];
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
            task.atlasSlot = caster.atlasSlot;
            task.cubeFace = point ? face : -1;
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
// Klucz 48-bitowy (6 przejść radix sortu): [47-46] rodzaj  [45-16] skrót pary buforów (wierzchołki, indeksy)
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
        if (p->hasBounds) {
            d.center = (p->boundsMin + p->boundsMax) * 0.5f;
            d.extent = (p->boundsMax - p->boundsMin) * 0.5f;
        }
        uint64_t buffers = (reinterpret_cast<uintptr_t>(p->vertexBuffer) * 0x9E3779B97F4A7C15ull) ^
                           (reinterpret_cast<uintptr_t>(p->indexBuffer) * 0xC2B2AE3D27D4EB4Full);
        buffers >>= 34;   // 30 najstarszych (najlepiej wymieszanych) bitów
        const uint64_t key = (static_cast<uint64_t>(d.kind) << 46) | (buffers << 16) | (p->diffuseTextureIndex & 0xFFFFu);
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
    int outL = 0, outR = 0, outB = 0, outT = 0;
    for (int c = 0; c < 8; ++c) {
        const Vec3 corner{(c & 1) ? packet.boundsMax.x : packet.boundsMin.x,
                          (c & 2) ? packet.boundsMax.y : packet.boundsMin.y,
                          (c & 4) ? packet.boundsMax.z : packet.boundsMin.z};
        const float x = m[0] * corner.x + m[4] * corner.y + m[8] * corner.z + m[12];
        const float y = m[1] * corner.x + m[5] * corner.y + m[9] * corner.z + m[13];
        const float w = m[3] * corner.x + m[7] * corner.y + m[11] * corner.z + m[15];
        if (w <= 0.0f) continue;   // za "okiem" światła lokalnego - nie oceniamy
        outL += (x < -w) ? 1 : 0;
        outR += (x > w) ? 1 : 0;
        outB += (y < -w) ? 1 : 0;
        outT += (y > w) ? 1 : 0;
    }
    return !(outL == 8 || outR == 8 || outB == 8 || outT == 8);
}

// Zapas wokół obszaru odbiorców (w tekselach mapy cieni): filtr PCF i przesunięcie wzdłuż normalnej czytają
// mapę cieni trochę obok rzutu samego punktu.
constexpr float kReceiverMarginTexels = 16.0f;

} // namespace

// Obszar odbiorców kaskady: 8 narożników wycinka widoku [tNear, tFar] (narożniki bliskiej i dalekiej płaszczyzny
// kamery przycięte do zasięgu cieni) rzucone na płaszczyznę mapy cieni -> otoczka wypukła (łańcuch monotoniczny).
void Renderer::RendererImpl::buildCascadeReceivers(CascadeReceivers& out, const std::array<Vec3, 8>& frustumCorners,
                                                   float tNear, float tFar, const Matrix4& lightViewProj,
                                                   const Vec3& towardLight) const {
    out.count = 0;
    out.towardLight = normalize(towardLight);
    out.minLightDistance = std::numeric_limits<float>::max();
    std::array<std::pair<float, float>, 8> pts{};
    const auto& m = lightViewProj.values;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 2; ++j) {
            const Vec3 p = lerp(frustumCorners[i], frustumCorners[i + 4], j == 0 ? tNear : tFar);
            pts[i * 2 + j] = {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]};
            out.minLightDistance = std::min(out.minLightDistance, dot(p, out.towardLight));
        }
    }
    std::sort(pts.begin(), pts.end());
    std::array<std::pair<float, float>, 16> hull{};
    int k = 0;
    auto turn = [](const std::pair<float, float>& o, const std::pair<float, float>& a, const std::pair<float, float>& b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    for (int i = 0; i < 8; ++i) {   // dolna część
        while (k >= 2 && turn(hull[k - 2], hull[k - 1], pts[i]) <= 0.0f) --k;
        hull[k++] = pts[i];
    }
    for (int i = 6, lower = k + 1; i >= 0; --i) {   // górna część
        while (k >= lower && turn(hull[k - 2], hull[k - 1], pts[i]) <= 0.0f) --k;
        hull[k++] = pts[i];
    }
    const int count = k - 1;   // ostatni punkt = pierwszy
    if (count < 3 || count > 8) return;
    for (int i = 0; i < count; ++i) {
        out.hull[2 * i] = hull[i].first;
        out.hull[2 * i + 1] = hull[i].second;
    }
    out.count = count;
}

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
        task.draws.push_back(&draw);
    }
}

// Czy o kształcie obiektu w mapach cieni i w BVH decyduje alfa (jak odrzucanie w G-Buffera: alfa tekstury x alfa
// koloru materiału < Material::alphaCutoff): przezroczyste, dwustronne (liście, kartki), materiał z alfą koloru
// poniżej 1 i tekstura z przezroczystymi tekselami (sprawdzana przy wczytaniu - textureHasAlpha_). Reszta jest pełna -
// bez odczytu tekstury w shaderze cieni i bez wołania shadera przy trafieniu promienia (szybciej).
bool Renderer::RendererImpl::alphaTested(const RenderPacket& p) const {
    if (!p.material) return false;
    if (p.material->isTransparent() || p.doubleSided || p.materialColor[3] < 1.0f) return true;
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
    auto alphaCutoff = [this](const RenderPacket& p) { return shadowAlphaCutoff(p); };
    const auto& draws = task.draws;
    for (size_t i = 0; i < draws.size();) {
        const RenderPacket& a = *draws[i]->packet;
        size_t end = i + 1;
        if (instancingEnabled_ && draws[i]->kind == ShadowDrawKind::Mesh && a.indexBuffer != VK_NULL_HANDLE) {
            const float cutoffA = alphaCutoff(a);
            while (end < draws.size() && draws[end]->kind == ShadowDrawKind::Mesh) {
                const RenderPacket& b = *draws[end]->packet;
                if (b.vertexBuffer != a.vertexBuffer || b.indexBuffer != a.indexBuffer || b.indexCount != a.indexCount ||
                    b.diffuseTextureIndex != a.diffuseTextureIndex || alphaCutoff(b) != cutoffA) break;
                ++end;
            }
        }
        uint32_t base = 0;
        GpuInstanceData* out = end - i > 1 ? allocateInstances(static_cast<uint32_t>(end - i), base) : nullptr;
        if (out) {
            // Mapa cieni nie robi przejścia LOD (lodFade = 0) - liczy się tylko macierz.
            for (size_t k = i; k < end; ++k) *out++ = GpuInstanceData{draws[k]->packet->transform};
            drawShadowCaster(cmd, bound, *draws[i], *task.lightViewProj, task.sun, base, static_cast<uint32_t>(end - i));
        } else {
            for (size_t k = i; k < end; ++k) drawShadowCaster(cmd, bound, *draws[k], *task.lightViewProj, task.sun);
        }
        shadowDrawCalls_ += out ? 1u : static_cast<uint32_t>(end - i);
        i = end;
    }
}

// instanceCount > 0: jedno polecenie dla instanceCount kopii siatki, macierze w buforze instancji od instanceBase.
void Renderer::RendererImpl::drawShadowCaster(VkCommandBuffer cmd, DrawBindCache& bound, const ShadowDraw& draw,
                                              const Matrix4& lightViewProj, bool sun, uint32_t instanceBase,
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
    VkPipeline pipeline = skinned ? shadowSkinnedPipeline_ : shadowPipeline_;
    VkPipeline sunPipeline = skinned ? shadowSkinnedSunPipeline_ : shadowSunPipeline_;
    bound.bindGlobalSet(cmd, layout, globalSet);
    bound.bindPipeline(cmd, sun && sunPipeline ? sunPipeline : pipeline);
    if (skinned) pushBoneMatrices(cmd, layout, packet);

    bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
    if (packet.skinVertexBuffer != VK_NULL_HANDLE) bound.bindVertexBuffer(cmd, 1, packet.skinVertexBuffer);
    if (packet.indexBuffer == VK_NULL_HANDLE) return;
    bound.bindIndexBuffer(cmd, packet.indexBuffer);

    ShadowPushConstants push{};
    push.model = packet.transform;
    push.lightViewProj = lightViewProj;
    push.alphaCutoff = shadowAlphaCutoff(packet);
    push.baseColorTextureSet = packet.diffuseTextureIndex;
    push.instanceBase = instanceBase;
    push.useInstances = instanceCount > 0 ? 1u : 0u;
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDrawIndexed(cmd, packet.indexCount, std::max(instanceCount, 1u), 0, 0, 0);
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

// Ściana kostki cieni światła punktowego: widok z pozycji światła wzdłuż osi (+X, -X, +Y, -Y, +Z, -Z),
// kąt 90 stopni, zasięg = zasięg światła. Ten sam wybór osi i wektora "góra" liczy shader (shadow_pcf.slang).
Matrix4 pointShadowFaceMatrix(const Vec3& pos, int face, float range) {
    static const Vec3 forward[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    static const Vec3 up[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
    const Matrix4 view = lookAt(pos, pos + forward[face], up[face]);
    const Matrix4 proj = perspective(radians(90.0f), 1.0f, kPointShadowNear, std::max(range, kPointShadowNear + 1.0f));
    return multiply(proj, view);
}

// Obszar rysowania: cała warstwa (słońce, atlasSlot < 0) albo ćwiartka atlasu (światło lokalne).
void Renderer::RendererImpl::setShadowViewport(VkCommandBuffer cmd, int atlasSlot, int cubeFace) {
    float x = 0.0f, y = 0.0f, size = static_cast<float>(kShadowMapSize);
    if (atlasSlot >= 0) {
        size *= 0.5f;
        x = static_cast<float>(atlasSlot % 2) * size;
        y = static_cast<float>(atlasSlot / 2) * size;
    }
    if (cubeFace >= 0) {
        // Ściana kostki: kafelek 3x2 w ćwiartce (ten sam układ co w shared/shadow_pcf.slang).
        size /= 3.0f;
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
 * Podział kaskad (Practical Split Scheme): mieszanka podziału logarytmicznego (gęstsze kaskady
 * blisko kamery) i równomiernego, sterowana lambda. Kaskady obejmują głębokości widoku
 * [start, koniec], gdzie start = max(near kamery, dirShadowStart_) - kamera RTS widzi teren
 * dopiero z pewnej odległości, więc nie marnujemy rozdzielczości na pustą przestrzeń.
 * Wynik: dirShadowSplitDepths_[i] = dalsza granica kaskady i (głębokość w przestrzeni widoku).
 */
void Renderer::RendererImpl::computeCascadeSplits(float nearDepth, float startDepth, float farDepth) {
    const float start = std::max(nearDepth, std::min(startDepth, farDepth - 1.0f));
    const float end = std::max(start + 1.0f, farDepth);
    dirShadowSplitStart_ = start;
    const uint32_t count = std::max(1u, activeShadowCascades_);
    for (uint32_t i = 0; i < count; ++i) {
        const float p = static_cast<float>(i + 1) / static_cast<float>(count);
        const float logSplit = std::max(start, 0.1f) * std::pow(end / std::max(start, 0.1f), p);
        const float uniformSplit = start + (end - start) * p;
        dirShadowSplitDepths_[i] = dirShadowLambda_ * logSplit + (1.0f - dirShadowLambda_) * uniformSplit;
    }
    dirShadowSplitDepths_[count - 1] = end;
}

/**
 * Zakres głębokości (w przestrzeni widoku), w którym kamera widzi geometrię: z granic paczek
 * nieprzezroczystych (siatki, węzły terenu), które mogą być w kadrze. Pozwala rozłożyć kaskady cieni
 * tam, gdzie coś jest - np. kamera wysoko nad terenem nie marnuje kaskad na pusty odcinek między sobą
 * a ziemią, a oddalenie kamery nie "wypycha" terenu poza zasięg cieni.
 */
void Renderer::RendererImpl::updateVisibleDepthRange(const RenderScene& scene, const RenderView& v) {
    visDepthValid_ = false;
    const float sx = std::abs(v.projection.values[0]), sy = std::abs(v.projection.values[5]);
    float mn = 1e30f, mx = 0.0f;
    for (const auto& p : scene.getOpaquePackets()) {
        if (!p.hasBounds) continue;
        float dmin = 1e30f, dmax = -1e30f;
        bool behind = false;
        int outL = 0, outR = 0, outT = 0, outB = 0;
        for (int i = 0; i < 8; ++i) {
            const Vec3 c{(i & 1) ? p.boundsMax.x : p.boundsMin.x, (i & 2) ? p.boundsMax.y : p.boundsMin.y,
                         (i & 4) ? p.boundsMax.z : p.boundsMin.z};
            const Vec3 vp = transformPoint(v.view, c);
            const float d = -vp.z;   // głębokość przed kamerą
            dmin = std::min(dmin, d);
            dmax = std::max(dmax, d);
            if (d <= 0.01f) {
                behind = true;
                continue;
            }
            outR += (vp.x * sx > d) ? 1 : 0;
            outL += (-vp.x * sx > d) ? 1 : 0;
            outT += (vp.y * sy > d) ? 1 : 0;
            outB += (-vp.y * sy > d) ? 1 : 0;
        }
        if (dmax <= 0.0f) continue;   // cały za kamerą
        if (!behind && (outR == 8 || outL == 8 || outT == 8 || outB == 8)) continue;   // poza kadrem
        mn = std::min(mn, std::max(dmin, 0.0f));
        mx = std::max(mx, dmax);
    }
    if (mx > 0.0f) {
        // Wygładzanie w czasie: zakres zmienia się skokowo, gdy węzły terenu wchodzą w kadr lub zmieniają LOD -
        // bez wygładzania kaskady (a z nimi ostrość cieni) przeskakiwałyby. Przy dużej zmianie (teleport kamery,
        // nowa scena) przyjmujemy wartość od razu.
        const bool jump = !visDepthSmoothed_ || std::abs(mn - visMinDepth_) > 0.5f * std::max(visMinDepth_, 50.0f) ||
                          std::abs(mx - visMaxDepth_) > 0.5f * std::max(visMaxDepth_, 50.0f);
        const float k = jump ? 1.0f : 0.08f;
        visMinDepth_ += (mn - visMinDepth_) * k;
        visMaxDepth_ += (mx - visMaxDepth_) * k;
        visDepthSmoothed_ = true;
        visDepthValid_ = true;
    }
}

/**
 * Wybiera światła rzucające cień w tej klatce i przydziela im miejsce w tablicy map cieni:
 *  - pierwsze światło kierunkowe (słońce) -> kaskady w warstwach 0..kShadowCascades-1,
 *  - światła lokalne z castShadows (reflektor, punktowe), których zasięg sięga w obszar cieni: do
 *    kLocalShadowSlots o najwyższym priorytecie, a przy równym - najbliższych punktowi skupienia (bohater gry,
 *    setShadowFocus; bez niego kamera) -> ćwiartki atlasu w warstwie kLocalShadowLayer.
 * Miejsca są stałe między klatkami: światło, które traci miejsce, wygasza cień przez kShadowFadeSeconds i dopiero
 * wtedy oddaje ćwiartkę następnemu, który swój cień rozjaśnia (siła w lightViewProj[1][0][0] - dla świateł
 * lokalnych ta macierz jest wolna; shader: localShadowStrength). Pozostałe światła świecą bez cienia (position.w = -1).
 * Przy cieniach RT (rtShadowsActive) światła lokalne nie dostają ćwiartek atlasu: ich cień liczy promień do światła,
 * więc rysowanie atlasu byłoby pracą na darmo (08_game: ok. 0,7 ms GPU). Kaskady słońca zostają - czyta je mgła
 * wolumetryczna. Bez atlasu obiekty przezroczyste (forward) dostają od świateł lokalnych światło bez cienia.
 */
void Renderer::RendererImpl::assignShadowSlots(const Vec3& cameraPos) {
    shadowCasters_.clear();
    const auto now = std::chrono::steady_clock::now();
    float dt = std::chrono::duration<float>(now - lastShadowAssign_).count();
    lastShadowAssign_ = now;
    dt = std::clamp(dt, 0.0f, 0.1f);   // pierwsza klatka / zatrzymanie w debugerze - bez skoku
    if (!shadowsEnabled()) {
        // Cienie wyłączone: żadne światło nie ma warstwy w mapie cieni (shader i tak sprawdza shadowsEnabled).
        for (uint32_t i = 0; i < storedLightCount_; ++i) storedLights_[i].position[3] = -1.0f;
        for (auto& slot : localShadowSlots_) slot = {};
        return;
    }
    const Vec3 focus = shadowFocusSet_ ? shadowFocus_ : cameraPos;
    auto& candidates = shadowCandidates_;
    candidates.clear();
    bool sunAssigned = false;
    for (uint32_t i = 0; i < storedLightCount_; ++i) {
        LightData& l = storedLights_[i];
        l.position[3] = -1.0f;
        const int type = static_cast<int>(l.direction[3]);
        if (type == 1) {
            if (!sunAssigned) {
                sunAssigned = true;
                // Słońce pod horyzontem (kierunek do światła skierowany w dół) nie rzuca cieni -
                // mapa cieni "od spodu" dawałaby bezsensowne cienie terenu w nocy.
                const float len = std::sqrt(l.direction[0] * l.direction[0] + l.direction[1] * l.direction[1] +
                                            l.direction[2] * l.direction[2]);
                if (sunHorizon_ && len > 1e-4f && l.direction[1] / len < -0.02f) continue;
                l.position[3] = 0.0f;
                l.params[2] = sunHorizon_ ? 1.0f : 0.0f;   // shader: cienie gasną przy horyzoncie (kosmos: nie)
                l.params[3] = static_cast<float>(activeShadowCascades_);
                shadowCasters_.push_back({i, 0u, activeShadowCascades_, -1});
            }
            continue;
        }
        const float range = l.params[2] * kLightReachFactor;   // dokąd sięga światło i jego cień
        if (range <= 0.0f || !storedLightShadows_[i]) continue;   // drobne światła bez cienia (castShadows)
        const Vec3 pos{l.position[0], l.position[1], l.position[2]};
        if (length(pos - cameraPos) - range > dirShadowHalfSize_) continue;   // za daleko od kamery - cienia nie widać
        float score = length(pos - focus) - range;
        for (const auto& slot : localShadowSlots_)
            if (slot.used && slot.id == storedLightIds_[i]) score -= range * kShadowKeepBonus;
        candidates.push_back({i, storedLightPriority_[i], score});
    }

    // Cienie RT: atlas niepotrzebny - od razu zwalniamy ćwiartki (bez wygaszania - promienie dają cień od tej klatki).
    // Wyjątek: w kadrze są obiekty cieniowane forward (szkło, przezroczyste) - nie mają piksela w masce cieni RT,
    // więc światła lokalne rzucają na nie cień zwykłą mapą (powierzchnie deferred i tak biorą cień z promieni).
    if (rtShadowsActive() && !forwardShadedInView_) {
        for (auto& slot : localShadowSlots_) slot = {};
        return;
    }

    // Chciane: activeLocalShadowSlots_ najważniejszych (priorytet, potem odległość) - częściowe sortowanie.
    const size_t take = std::min<size_t>(candidates.size(), activeLocalShadowSlots_);
    std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(take), candidates.end(),
                      [](const ShadowCandidate& a, const ShadowCandidate& b) {
                          return a.priority != b.priority ? a.priority > b.priority : a.score < b.score;
                      });
    auto lightIndexOf = [&](uint64_t id) -> int {
        for (uint32_t i = 0; i < storedLightCount_; ++i)
            if (storedLightIds_[i] == id) return static_cast<int>(i);
        return -1;
    };
    auto wanted = [&](uint64_t id) {
        for (size_t k = 0; k < take; ++k)
            if (storedLightIds_[candidates[k].light] == id) return true;
        return false;
    };
    const float step = dt / kShadowFadeSeconds;
    // 1. Zajęte miejsca: chciane rozjaśniają cień, pozostałe go wygaszają i po wygaszeniu zwalniają ćwiartkę.
    for (uint32_t s = 0; s < kLocalShadowSlots; ++s) {
        LocalShadowSlot& slot = localShadowSlots_[s];
        if (!slot.used) continue;
        const int index = lightIndexOf(slot.id);
        if (index < 0 || s >= activeLocalShadowSlots_ || !storedLightShadows_[index]) {
            slot = {};   // światło zniknęło ze sceny albo mniej miejsc (preset) - bez wygaszania
            continue;
        }
        slot.fade = wanted(slot.id) ? std::min(1.0f, slot.fade + step) : slot.fade - step;
        if (slot.fade <= 0.0f) slot = {};
    }
    // 2. Chciane bez miejsca dostają wolną ćwiartkę (jeśli żadna nie jest wolna - czekają, aż któraś wygaśnie).
    for (size_t k = 0; k < take; ++k) {
        const uint64_t id = storedLightIds_[candidates[k].light];
        bool has = false;
        for (const auto& slot : localShadowSlots_) has = has || (slot.used && slot.id == id);
        if (has) continue;
        for (uint32_t s = 0; s < activeLocalShadowSlots_; ++s) {
            if (localShadowSlots_[s].used) continue;
            localShadowSlots_[s] = {id, std::min(1.0f, step), true};
            break;
        }
    }
    // 3. Wpis do danych świateł: warstwa atlasu, numer ćwiartki i siła cienia.
    for (uint32_t s = 0; s < activeLocalShadowSlots_; ++s) {
        const LocalShadowSlot& slot = localShadowSlots_[s];
        if (!slot.used) continue;
        const int index = lightIndexOf(slot.id);
        if (index < 0) continue;
        LightData& l = storedLights_[index];
        l.position[3] = static_cast<float>(kLocalShadowLayer);
        l.params[3] = static_cast<float>(s);
        l.lightViewProj[1].values[0] = slot.fade;
        shadowCasters_.push_back({static_cast<uint32_t>(index), kLocalShadowLayer, 1u, static_cast<int>(s)});
    }
}

// 8 narożników bryły widzenia kamery w świecie: narożniki sześcianu NDC (-1..1, głębokość 0..1) przemnożone przez
// odwrotność macierzy widok-rzut (i podzielone przez w).
std::array<Vec3, 8> Renderer::RendererImpl::buildCameraFrustumCorners(const Matrix4& invViewProj) {
    std::array<Vec3, 8> corners{};
    size_t index = 0;
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                const Vec3 ndc = {
                    x == 0 ? -1.0f : 1.0f,
                    y == 0 ? -1.0f : 1.0f,
                    z == 0 ? 0.0f : 1.0f
                };
                corners[index++] = projectPoint(invViewProj, ndc);
            }
        }
    }
    return corners;
}

// Tablica map cieni (warstwy: kaskady słońca + atlas świateł lokalnych), format D32, widoki na całość i na warstwy,
// sampler z porównaniem głębokości (sprzętowy PCF).
void Renderer::RendererImpl::createShadowResources() {
    VkDevice device = vulkanContext_->device();
    VkPhysicalDevice pd = vulkanContext_->physicalDevice();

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
    for (int i = 0; i < kMaxFrames; i++) {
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
    const std::string dir = "bin/assets/shaders/terrain_shadow/terrain_shadow.";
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
 * z mapy wysokości co obraz (shared/displacement.slang). Tylko gdy GPU obsługuje teselację.
 */
void Renderer::RendererImpl::createDisplacementShadowPipeline() {
    if (!vulkanContext_->isTessellationSupported()) return;
    VkDevice device = vulkanContext_->device();
    const std::string dir = "bin/assets/shaders/displacement_shadow/displacement_shadow.";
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

// Potok cieni: tylko głębokość (bez koloru), depth bias przeciw "shadow acne", fragment shader tylko do alpha-testu liści.
void Renderer::RendererImpl::createShadowPipeline() {
    VkDevice device = vulkanContext_->device();
    const vk::ShaderModule vert(device, "bin/assets/shaders/shadow_depth/shadow_depth.vert.spv");
    const vk::ShaderModule frag(device, "bin/assets/shaders/shadow_depth/shadow_depth.frag.spv");

    shadowPipelineLayout_ = vk::createPipelineLayout(device, {descriptorSetLayout_}, sizeof(ShadowPushConstants),
                                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "shadow");
    vk::GraphicsPipelineBuilder builder;
    // Tylko atrybuty czytane przez vertex shader (cienie: pozycja + UV dla alpha-testu).
    builder.shaders(vert, frag)
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()));
    buildShadowPipelinePair(builder, shadowPipelineLayout_, shadowPipeline_, shadowSunPipeline_, "shadow");
}

// Potok cieni postaci animowanych (skinning jak w G-Bufferze, set 1 = macierze kości).
void Renderer::RendererImpl::createShadowSkinnedPipeline() {
    VkDevice device = vulkanContext_->device();
    const vk::ShaderModule vert(device, "bin/assets/shaders/shadow_depth_skinned/shadow_depth_skinned.vert.spv");
    const vk::ShaderModule frag(device, "bin/assets/shaders/shadow_depth_skinned/shadow_depth_skinned.frag.spv");

    shadowSkinnedPipelineLayout_ = vk::createPipelineLayout(
        device, {descriptorSetLayout_, boneDescriptorSetLayout_}, sizeof(ShadowPushConstants),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, "shadow_skinned");
    vk::GraphicsPipelineBuilder builder;
    builder.shaders(vert, frag)
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .vertexInput(SkinVertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), SkinVertex::attributeDescriptions()));
    buildShadowPipelinePair(builder, shadowSkinnedPipelineLayout_, shadowSkinnedPipeline_, shadowSkinnedSunPipeline_,
                            "shadow_skinned");
}

} // namespace engine3d
