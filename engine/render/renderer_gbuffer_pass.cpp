#include "render/renderer_impl.h"
#include "render/ambient_occlusion.h"
#include "render/occlusion_culler.h"
#include "render/ray_tracer.h"
#include "render/shader_path.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <algorithm>
#include <functional>

namespace engine3d {

// G-Buffer: obiekty nieprzezroczyste zapisują albedo, normalne, materiał i pozycję (oświetlenie - deferred).
void Renderer::RendererImpl::recordGBufferPass(VkCommandBuffer cmd, const RenderScene& scene, const RenderView& view, uint32_t imageIndex) {
    Profiler::get().count("paczki nieprzezroczyste", static_cast<double>(scene.getOpaquePackets().size()));
    Profiler::get().count("paczki cieni", static_cast<double>(scene.shadowPacketCount()));

    beginGBufferRendering(cmd, imageIndex);
    sortGBufferDraws(scene, view);
    DrawBindCache bound;
    // Kolejne paczki tej samej siatki i materiału (drzewa jednego gatunku w pierścieniu odległości) idą jednym
    // poleceniem z instancjami; pozostałe - pojedynczo.
    uint32_t drawCalls = 0;
    for (size_t i = 0; i < gbufferOrder_.size();) {
        const size_t end = gbufferBatchEnd(i);
        if (end - i > 1) drawGBufferInstanced(cmd, bound, i, end);
        else drawGBufferPacket(cmd, bound, gbufferOrder_[i]);
        ++drawCalls;
        i = end;
    }
    vkCmdEndRendering(cmd);
    Profiler::get().count("pominięte bindowania G-Buffer", static_cast<double>(bound.skipped));
    Profiler::get().count("rysowania G-Buffer", static_cast<double>(drawCalls));

    // G-Buffer gotowy: zapisy rysowania widoczne dla odczytu w shaderze oświetlenia (głębia zostaje celem rysowania).
    vk::ImageBarrier toRead[kGBufferAttachments];
    for (int a = 0; a < kGBufferAttachments; a++) {
        toRead[a] = {.image = gbufferImages_[a][currentFrame_].handle(),
                     .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     // + compute: GTAO czyta pozycje i normalne (ambient_occlusion.cpp)
                     .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                     .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
    }
    vk::imageBarriers(cmd, toRead, kGBufferAttachments);
}

// Bariery i początek rysowania: 4 tekstury G-Buffera (czytane w poprzedniej klatce przez oświetlenie) stają się
// celem rysowania, a głębia swapchaina - z UNDEFINED (loadOp = CLEAR, stara zawartość niepotrzebna; obsługuje też
// pierwsze użycie obrazu po odtworzeniu swapchaina). Wszystko czyszczone: kolory do zera, głębia do 1.
void Renderer::RendererImpl::beginGBufferRendering(VkCommandBuffer cmd, uint32_t imageIndex) {
    vk::ImageBarrier toDraw[kGBufferAttachments + 1];
    for (int a = 0; a < kGBufferAttachments; a++) {
        toDraw[a] = {.image = gbufferImages_[a][currentFrame_].handle(),
                     .oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     // odczyty poprzedniej klatki slotu: deferred i GTAO (compute)
                     .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                     .srcAccess = VK_ACCESS_2_NONE,
                     .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT};
    }
    toDraw[kGBufferAttachments] = {.image = swapchain_->depthImage(imageIndex),
                                   .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                   .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                                   // + compute: poprzednia klatka tego obrazu czytała głębokość do kafli (occlusion_culler.cpp)
                                   .srcStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
                                               VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                   .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                   .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                                   .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                   .aspect = VK_IMAGE_ASPECT_DEPTH_BIT};
    vk::imageBarriers(cmd, toDraw, kGBufferAttachments + 1);

    VkRenderingAttachmentInfo colors[kGBufferAttachments] = {};
    for (int a = 0; a < kGBufferAttachments; a++) {
        colors[a].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colors[a].imageView = gbufferViews_[a][currentFrame_];
        colors[a].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colors[a].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colors[a].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colors[a].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
    }
    VkRenderingAttachmentInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depth.imageView = swapchain_->depthImageView(imageIndex);
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.clearValue.depthStencil = {1.0f, 0};

    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, sceneExtent()};
    info.layerCount = 1;
    info.colorAttachmentCount = kGBufferAttachments;
    info.pColorAttachments = colors;
    info.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &info);

    const VkViewport viewport = sceneViewport();
    const VkRect2D scissor = sceneScissor();
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

// Kolejność rysowania G-Buffera ma dwa cele:
//  1. mało zmian stanu - grupa potoku (zwykłe, animowane, teren z własnym materiałem), a w niej siatka;
//     DrawBindCache pomija wtedy powtórne vkCmdBindPipeline/DescriptorSets/buforów,
//  2. od przodu - bliższe najpierw, więc test głębokości (early-Z) odrzuca zasłonięte piksele dalszych
//     obiektów, zanim policzy się ich shader. Teren rysujemy na końcu: domy i drzewa zasłaniają spory jego
//     kawałek, a jego shader (teselacja, warstwy tekstur) jest najdroższy.
// Kompromis 1 i 2: odległość dzielimy na pierścienie po kGBufferRing jednostek; w pierścieniu paczki są
// pogrupowane po siatce (np. wszystkie drzewa jednego rodzaju) i materiale, dalej - po odległości.
// Wszystko to jest spakowane w JEDEN klucz 48-bitowy (od najstarszych bitów - najważniejsze):
//   [47-46] grupa  [45-40] numer potoku w klatce  [39-30] pierścień  [29-16] skrót (siatka i jej wersja, materiał)
//   [15-0] starsze bity odległości (bity dodatniego floata porównywane jako liczba dają ten sam porządek co float;
//   16 starszych bitów to ok. 1% dokładności - do kolejności "od przodu" w pierścieniu wystarczy)
// i sortowany pozycyjnie (radixSort, core/radix_sort.h): 6 przejść po bajcie, bez porównań.
// Skrót ma tylko 14 bitów: zbieżność dwóch różnych par (siatka, materiał) przeplata ich paczki w pierścieniu
// (gbufferBatchEnd i tak sprawdza siatkę i numer rekordu materiału) - mniej instancingu, ale obraz bez zmian.
// Przy okazji wybierana jest wersja siatki (uproszczona, gdy różnicy nie widać) - paczki różnych wersji nie łączą się w serię.
void Renderer::RendererImpl::sortGBufferDraws(const RenderScene& scene, const RenderView& view) {
    PROFILE_SCOPE("gbuffer.sortowanie");
    constexpr float kGBufferRing = 40.0f;
    constexpr float kMaxRing = 1023.0f;       // 10 bitów pierścienia = 41 km; dalej wszystko w ostatnim pierścieniu
    const auto& packets = scene.getOpaquePackets();
    gbufferUnsorted_.clear();
    gbufferUnsorted_.reserve(packets.size());
    gbufferSortKeys_.clear();
    gbufferSortKeys_.reserve(packets.size());
    // Pełne siatki pierwsze: zasłaniają (early-Z) droższe piksele liści i dwustronnych.
    gbufferPipelineSlots_.assign({gbufferOpaquePipeline_, gbufferPipeline_, gbufferDoubleSidedPipeline_});
    // Uchwyt potoku -> mały numer (kolejność pierwszego wystąpienia). Potoków jest kilka-kilkanaście,
    // więc wyszukiwanie liniowe jest szybsze niż mapa. Numer służy tylko do grupowania, nie do kolejności.
    auto pipelineSlot = [this](VkPipeline pipeline) -> uint64_t {
        for (size_t i = 0; i < gbufferPipelineSlots_.size(); ++i)
            if (gbufferPipelineSlots_[i] == pipeline) return i;
        gbufferPipelineSlots_.push_back(pipeline);
        return gbufferPipelineSlots_.size() - 1;
    };
    // Promienie trafiają w pełne siatki (BVH) - uproszczona powierzchnia na ekranie zasłaniałaby sama siebie.
    const float detailPixels = rtAnyActive() ? 0.0f : meshDetailPixels_;
    const Matrix4 viewProj = multiply(view.projection, view.view);
    const auto width = static_cast<float>(sceneExtent().width), height = static_cast<float>(sceneExtent().height);
    double triangles = 0.0;
    uint32_t occluded = 0;
    for (const auto& packet : packets) {
        if (packet.vertexBuffer == VK_NULL_HANDLE || packet.forwardOpaquePass) continue;
        if (packet.gbufferMaterialPass && !packet.material) continue;
        // Zasłonięte w ostatniej ukończonej klatce (hiz_occlusion.h) - nie do G-Buffera (cień rysuje osobny przebieg).
        if (occlusion_->occluded(packet)) { ++occluded; continue; }
        GBufferDraw d;
        d.packet = &packet;
        d.group = packet.gbufferMaterialPass ? 2 : (packet.boneBuffer != VK_NULL_HANDLE ? 1 : 0);
        d.pipeline = packet.gbufferMaterialPass ? packet.material->getPipeline().pipeline
                     : d.group == 1             ? (backFacesVisible(packet) ? gbufferSkinnedDoubleSidedPipeline_ : gbufferSkinnedPipeline_)
                                                : gbufferMeshPipeline(packet);
        d.vertexBuffer = packet.vertexBuffer;
        // Rekord materiału (ustalony w assignMaterialRecords) - ten sam numer = identyczny materiał.
        d.materialIndex = packet.materialIndex;
        d.range = detailRange(packet, DetailUse::Look, detailPixels, viewProj, width, height);
        triangles += d.range.count / 3;

        // distanceToCamera to kwadrat odległości.
        const float dist = std::max(packet.distanceToCamera, 0.0f);
        const uint64_t ring = static_cast<uint64_t>(std::min(std::sqrt(dist) / kGBufferRing, kMaxRing));
        uint64_t pair = (reinterpret_cast<uintptr_t>(d.vertexBuffer) ^ d.materialIndex ^ (static_cast<uint64_t>(d.range.first) << 32)) * 0x9E3779B97F4A7C15ull;
        pair = (pair >> 50) & 0x3FFF;   // najstarsze bity iloczynu są najlepiej wymieszane
        uint32_t distBits;
        std::memcpy(&distBits, &dist, sizeof(distBits));
        const uint64_t key = (static_cast<uint64_t>(d.group) << 46) | (std::min<uint64_t>(pipelineSlot(d.pipeline), 63) << 40) |
                             (ring << 30) | (pair << 16) | (distBits >> 16);
        gbufferSortKeys_.push_back({key, static_cast<uint32_t>(gbufferUnsorted_.size())});
        gbufferUnsorted_.push_back(d);
    }
    Profiler::get().count("zasłonięte (G-Buffer)", static_cast<double>(occluded));
    Profiler::get().count("trójkąty G-Buffer", triangles);

    radixSort(gbufferSortKeys_, sortScratch_);
    gbufferOrder_.clear();
    gbufferOrder_.reserve(gbufferSortKeys_.size());
    for (const SortKey64& k : gbufferSortKeys_) gbufferOrder_.push_back(gbufferUnsorted_[k.index]);
}

// Wspólne pudełko wszystkich nieprzezroczystych obiektów w kadrze (Renderer::visibleSceneBounds i UBO klatki). Obiekt bez
// granic albo pusty kadr - pudełko nieznane (nie puste, odwrócone).
void Renderer::RendererImpl::updateSceneBounds(const RenderScene& scene) {
    const auto& packets = scene.getOpaquePackets();
    bool any = false, unbounded = false;
    Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const RenderPacket& packet : packets) {
        if (packet.vertexBuffer == VK_NULL_HANDLE) continue;
        if (!packet.hasBounds) {
            unbounded = true;
            break;
        }
        any = true;
        const Vec3 &a = packet.boundsMin, &b = packet.boundsMax;
        lo = {std::min(lo.x, a.x), std::min(lo.y, a.y), std::min(lo.z, a.z)};
        hi = {std::max(hi.x, b.x), std::max(hi.y, b.y), std::max(hi.z, b.z)};
    }
    sceneBoundsKnown_ = any && !unbounded;
    sceneBoundsMin_ = lo;
    sceneBoundsMax_ = hi;
}

bool Renderer::visibleSceneBounds(Vec3& outMin, Vec3& outMax) const {
    return impl_->visibleSceneBounds(outMin, outMax);
}

// Seria do instancingu: zwykłe (nie animowane, bez własnego potoku materiału) paczki z tym samym potokiem,
// tymi samymi buforami siatki i identycznym materiałem (ten sam rekord materiału - RenderPacket::materialIndex). Sortowanie
// (sortGBufferDraws) układa je obok siebie.
size_t Renderer::RendererImpl::gbufferBatchEnd(size_t begin) const {
    const GBufferDraw& first = gbufferOrder_[begin];
    const RenderPacket& a = *first.packet;
    if (!instancingEnabled_ || first.group != 0 || a.indexBuffer == VK_NULL_HANDLE) return begin + 1;
    size_t end = begin + 1;
    for (; end < gbufferOrder_.size(); ++end) {
        const GBufferDraw& d = gbufferOrder_[end];
        // Najpierw tanie pola z tablicy (bez sięgania do paczki), potem bufor indeksów z paczki.
        if (d.group != 0 || d.pipeline != first.pipeline || d.vertexBuffer != first.vertexBuffer ||
            d.materialIndex != first.materialIndex || d.range != first.range) break;
        const RenderPacket& b = *d.packet;
        if (b.indexBuffer != a.indexBuffer || b.indexCount != a.indexCount) break;
    }
    return end;
}

// Jedno polecenie rysowania dla serii paczek: macierze do bufora instancji klatki, push constants z pierwszej
// paczki (useInstances = 1). Brak miejsca w buforze - rysujemy pojedynczo.
void Renderer::RendererImpl::drawGBufferInstanced(VkCommandBuffer cmd, DrawBindCache& bound, size_t begin, size_t end) {
    const uint32_t count = static_cast<uint32_t>(end - begin);
    uint32_t base = 0;
    GpuInstanceData* out = allocateInstances(count, base);
    if (!out) {
        for (size_t i = begin; i < end; ++i) drawGBufferPacket(cmd, bound, gbufferOrder_[i]);
        return;
    }
    // Macierz i przejście LOD każdego obiektu osobno - dzięki temu obiekty w trakcie przejścia (różne lodFade)
    // też łączą się w serię.
    for (size_t i = begin; i < end; ++i) {
        const RenderPacket& p = *gbufferOrder_[i].packet;
        *out++ = GpuInstanceData{p.transform, p.lodFade};
    }

    const RenderPacket& packet = *gbufferOrder_[begin].packet;
    bound.bindGlobalSet(cmd, gbufferPipelineLayout_, descriptorSets_[currentFrame_]);
    bound.bindPipeline(cmd, gbufferOrder_[begin].pipeline);
    bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
    bound.bindIndexBuffer(cmd, packet.indexBuffer);
    ObjectPushConstants push = makeObjectPush(packet);
    push.instanceBase = base;
    push.useInstances = 1;
    vkCmdPushConstants(cmd, gbufferPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    // firstInstance = 0: SV_InstanceID liczy się od zera, początek serii podaje instanceBase.
    const IndexRange range = gbufferOrder_[begin].range;
    vkCmdDrawIndexed(cmd, range.count, count, range.first, 0, 0);
}

// Potok zwykłej siatki. Pełny obiekt (bez dziur z alfy i nie w trakcie przejścia LOD) idzie potokiem bez discard:
// karta zapisuje głębokość przed shaderem pikseli, więc od razu zasłania to, co rysuje się za nim. Dwustronny - ten
// sam shader co z dziurami, bez odrzucania tylnych ścian (chyba że nie da się ich zobaczyć - backFacesVisible).
VkPipeline Renderer::RendererImpl::gbufferMeshPipeline(const RenderPacket& packet) const {
    if (backFacesVisible(packet)) return gbufferDoubleSidedPipeline_;
    return packet.lodFade == 0.0f && !alphaTested(packet) ? gbufferOpaquePipeline_ : gbufferPipeline_;
}

// Czy rysować tylne ściany: materiał dwustronny, a siatka jest otwarta (liść, kartka) albo widać przez dziury z alfy.
// Zamknięta bryła ich nie potrzebuje - a płaszcz z dwóch warstw tuż obok siebie przestaje przebijać podszewką.
bool Renderer::RendererImpl::backFacesVisible(const RenderPacket& packet) const {
    return packet.doubleSided && (!packet.closedMesh || alphaTested(packet));
}

// Rysuje jedną paczkę do G-Buffera właściwym potokiem: teren - potok swojego materiału, postać animowana - potok
// z kośćmi, reszta - zwykły (jedno- albo dwustronny).
void Renderer::RendererImpl::drawGBufferPacket(VkCommandBuffer cmd, DrawBindCache& bound, const GBufferDraw& draw) {
    const RenderPacket& packet = *draw.packet;
    VkDescriptorSet globalSet = descriptorSets_[currentFrame_];
    if (packet.gbufferMaterialPass) {
        // Teren (własny shader z teselacją) zapisuje G-Buffer swoim potokiem materiału.
        drawRenderPacket(cmd, packet, packet.material->getPipeline(), globalSet, bound);
        return;
    }

    // Zwykłe i animowane siatki (animowane: set 1 z macierzami kości - push descriptor - i drugi bufor wierzchołków).
    const bool skinned = packet.boneBuffer != VK_NULL_HANDLE;
    const VkPipelineLayout layout = skinned ? gbufferSkinnedPipelineLayout_ : gbufferPipelineLayout_;
    bound.bindGlobalSet(cmd, layout, globalSet);
    bound.bindPipeline(cmd, draw.pipeline);
    if (skinned) pushBoneMatrices(cmd, layout, packet);

    bound.bindVertexBuffer(cmd, 0, packet.vertexBuffer);
    if (packet.skinVertexBuffer != VK_NULL_HANDLE) bound.bindVertexBuffer(cmd, 1, packet.skinVertexBuffer);
    if (packet.indexBuffer == VK_NULL_HANDLE) return;
    bound.bindIndexBuffer(cmd, packet.indexBuffer);

    const ObjectPushConstants push = makeObjectPush(packet);   // układ: push_constants.h
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vkCmdDrawIndexed(cmd, draw.range.count, 1, draw.range.first, 0, 0);
}

// Cel 3 G-Buffera (głębokość + lakier) wpisany do setu bindless jednej klatki - dla dodatków (IRenderFeature::beforeLighting).
// Woła to kilka dodatków w klatce (niebo, mgła) - deskryptor wpisuje pierwszy, następne dostają gotowy numer.
uint32_t Renderer::RendererImpl::bindGBufferDepth(uint32_t frameIndex) {
    if (gbufferDepthBound_) return gbufferDepthIndex_;
    gbufferDepthBound_ = true;
    gbufferDepthIndex_ = Renderer::kNoGBufferDepth;
    if (!gbufferDepthFilterable_) return gbufferDepthIndex_;
    gbufferDepthIndex_ = ensureBindlessIndex("gbuffer_depth");
    writeBindlessImage(frameIndex, gbufferDepthIndex_, gbufferViews_[3][frameIndex], gbufferSampler_.handle(),
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return gbufferDepthIndex_;
}

// Niszczy obrazy G-Buffera (i zależne od rozdzielczości obrazy AO i RT) - przed zmianą rozmiaru okna i przy zamknięciu.
void Renderer::RendererImpl::cleanupGBuffer() {
    VkDevice device = vulkanContext_->device();
    ambientOcclusion_->destroyImages();
    rayTracer_->destroyImages();
    for (uint32_t f = 0; f < kMaxFrames; f++) {
        for (int a = 0; a < kGBufferAttachments; a++) {
            gbufferImages_[a][f].reset();
            gbufferViews_[a][f] = VK_NULL_HANDLE;
        }
    }
    gbufferSampler_.reset();
    vk::destroyPipeline(device, gbufferPipeline_, gbufferOpaquePipeline_);
    vk::destroyPipelineLayout(device, gbufferPipelineLayout_);
    vk::destroyPipeline(device, gbufferSkinnedPipeline_, gbufferSkinnedDoubleSidedPipeline_, gbufferDoubleSidedPipeline_);
    vk::destroyPipelineLayout(device, gbufferSkinnedPipelineLayout_);
    vk::destroyPipeline(device, deferredPipeline_, deferredRarePipeline_);
    vk::destroyPipelineLayout(device, deferredPipelineLayout_);
    vk::destroyDescriptorSetLayout(device, deferredDescriptorSetLayout_);
}

// Obrazy G-Buffera w rozdzielczości ekranu, osobne na każdą klatkę w locie (kolor, normalna, materiał, pozycja świata
// R32G32B32A32 - mniejsza precyzja dawała "shadow acne").
void Renderer::RendererImpl::createGBufferResources() {
    VkDevice device = vulkanContext_->device();
    VkFormatProperties depthFormat{};
    vkGetPhysicalDeviceFormatProperties(vulkanContext_->physicalDevice(), gbufferAttachmentFormat(3), &depthFormat);
    gbufferDepthFilterable_ = (depthFormat.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
    VkExtent2D ext = sceneExtent();

    gbufferSampler_ = VulkanSampler(vulkanContext_, vk::createClampSampler(device, VK_FILTER_NEAREST));   // piksel G-Buffera 1:1, bez mieszania

    for (uint32_t f = 0; f < kMaxFrames; f++) {
        for (int a = 0; a < kGBufferAttachments; a++) {
            gbufferImages_[a][f] = VulkanImage::create2D(vulkanContext_, ext.width, ext.height, 1,
                gbufferAttachmentFormat(a), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
            gbufferViews_[a][f] = gbufferImages_[a][f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
            static constexpr const char* kNames[] = {"G-Buffer 0 (albedo, metal)", "G-Buffer 1 (normalna, chropowatość)",
                                                     "G-Buffer 2 (AO, emisja)", "G-Buffer 3 (głębokość, lakier)"};
            gbufferImages_[a][f].setName(kNames[a]);

            vk::transitionImageLayout(device, vulkanContext_->commandPool(), vulkanContext_->graphicsQueue(),
                                      gbufferImages_[a][f].handle(), gbufferAttachmentFormat(a),
                                      VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1);
        }
    }

    createGBufferPipeline();
    createGBufferSkinnedPipeline();
    createDeferredPipeline();
    ambientOcclusion_->createImages(ext);
    rayTracer_->createImages(sceneExtent());
}

// Wspólne ustawienia potoków G-Buffera: 4 cele koloru (formaty z gbufferAttachmentFormat) bez mieszania,
// zwykły test i zapis głębokości, set 0 = dane klatki, set 1 = macierze kości, push constants materiału.
vk::GraphicsPipelineBuilder Renderer::RendererImpl::gbufferPipelineBase() const {
    vk::GraphicsPipelineBuilder builder;
    builder.polygonMode(wireframeEnabled_ ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL)
        .depthFormat(swapchain_->depthFormat());
    // Podgląd overdrawu: cel 1 (normalna) dodaje to, co wpisze packGBuffer (1 w tym trybie) - licznik fragmentów.
    const bool countOverdraw = debugView_ == RenderDebugView::Overdraw;
    for (int i = 0; i < kGBufferAttachments; i++) {
        builder.colorFormat(gbufferAttachmentFormat(i),
                            countOverdraw && i == 1 ? vk::BlendMode::Additive : vk::BlendMode::Opaque);
    }
    return builder;
}

// Układ potoku G-Buffera: set 0 = dane klatki (z buforem materiałów), set 1 = macierze kości; push constants obiektu.
VkPipelineLayout Renderer::RendererImpl::createGBufferPipelineLayout(const std::string& name) {
    return vk::createPipelineLayout(vulkanContext_->device(), {descriptorSetLayout_, boneDescriptorSetLayout_},
                                    sizeof(ObjectPushConstants), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, name);
}

// Potoki G-Buffera zwykłych siatek: jednostronny (odrzuca tylne ściany) i dwustronny (liście, tkaniny - Material::cullMode).
void Renderer::RendererImpl::createGBufferPipeline() {
    VkDevice device = vulkanContext_->device();
    const std::string shaderDir = shaderPath("gbuffer/");
    const vk::ShaderModule vert(device, shaderDir + "gbuffer.vert.spv");
    const vk::ShaderModule frag(device, shaderDir + "gbuffer.frag.spv");
    const vk::ShaderModule opaqueFrag(device, shaderDir + "gbuffer_opaque.frag.spv");

    gbufferPipelineLayout_ = createGBufferPipelineLayout("gbuffer");
    gbufferPipeline_ = gbufferPipelineBase()
        .shaders(vert, frag)
        // Tylko atrybuty czytane przez vertex shader.
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .build(device, gbufferPipelineLayout_, "gbuffer");
    // Pełne siatki: shader bez discard (fragmentOpaqueMain).
    gbufferOpaquePipeline_ = gbufferPipelineBase()
        .shader(VK_SHADER_STAGE_VERTEX_BIT, vert, "vertexMain")
        .shader(VK_SHADER_STAGE_FRAGMENT_BIT, opaqueFrag, "fragmentOpaqueMain")
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .build(device, gbufferPipelineLayout_, "gbuffer_opaque");
    // Wersja dla materiałów dwustronnych: obie strony trójkąta, shader odwraca normalną tylnej (SV_IsFrontFace).
    gbufferDoubleSidedPipeline_ = gbufferPipelineBase()
        .shaders(vert, frag)
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .cull(VK_CULL_MODE_NONE)
        .build(device, gbufferPipelineLayout_, "gbuffer_double_sided");
}

// Potok G-Buffera postaci animowanych: shader wierzchołków miesza do 4 macierzy kości (skinning) - drugi bufor
// wierzchołków z kośćmi i wagami (SkinVertex).
void Renderer::RendererImpl::createGBufferSkinnedPipeline() {
    VkDevice device = vulkanContext_->device();
    const std::string shaderDir = shaderPath("gbuffer_skinned/");
    const vk::ShaderModule vert(device, shaderDir + "gbuffer_skinned.vert.spv");
    const vk::ShaderModule frag(device, shaderDir + "gbuffer_skinned.frag.spv");

    gbufferSkinnedPipelineLayout_ = createGBufferPipelineLayout("gbuffer_skinned");
    auto build = [&](VkCullModeFlags cull, const char* name) {
        return gbufferPipelineBase()
            .shaders(vert, frag)
            .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
            .vertexInput(SkinVertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), SkinVertex::attributeDescriptions()))
            .cull(cull)
            .depthBias(1.0f, 1.0f)
            .build(device, gbufferSkinnedPipelineLayout_, name);
    };
    gbufferSkinnedPipeline_ = build(VK_CULL_MODE_BACK_BIT, "gbuffer_skinned");
    gbufferSkinnedDoubleSidedPipeline_ = build(VK_CULL_MODE_NONE, "gbuffer_skinned_double_sided");
}

} // namespace engine3d
