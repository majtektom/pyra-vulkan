// ray_tracer_passes.cpp - przebiegi śledzenia promieni po G-Bufferze (BVH sceny: ray_tracer_scene.cpp).
//
//   cienie RT     (rt/rt_shadows.slang):  maska widoczności świateł piksela - deferred używa jej zamiast map cieni;
//                  miękkie: półcień okna 4 x 4 (rt_shadow_window.slang) i rozmycie wg szerokości półcienia (rt_shadow_blur.slang),
//   oświetlenie RT (rt/rt_gi.slang + rt/rt_gi_denoise.slang): jeden promień na piksel w połowie rozdzielczości ->
//                  światło z jego kierunku -> średnia w czasie -> 4 rozmycia à-trous; deferred używa wyniku zamiast
//                  światła otoczenia (ambientLight x GTAO),
//   odbicia RT    (rt/rt_reflect.slang + rt/rt_reflect_denoise.slang): promień w kierunku odbicia (rozrzut GGX) ->
//                  średnia w czasie z przycięciem historii -> 2 rozmycia; deferred używa wyniku zamiast mapy nieba.
// Obrazy RT są wspólne dla wszystkich klatek w locie (kolejka wykonuje klatki po kolei) - bariery pamięci między
// krokami porządkują zapis i odczyt, także względem poprzedniej klatki (deferred czytał ten sam obraz).
// Każdy przebieg kończy się barierą "compute -> odczyt w shaderze pikseli"; wynik do bindless wpisuje renderer.
#include "render/ray_tracer.h"

#include "render/vulkan_util.h"

namespace engine3d {

namespace {

// Zapis compute z poprzednich kroków (i poprzedniej klatki) widoczny dla odczytu i nowego zapisu w compute.
void computeToCompute(VkCommandBuffer cmd) {
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                          VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
}

// Zapis compute widoczny dla następnego kroku compute (kroki miękkich cieni na tych samych deskryptorach).
void computeWriteToRead(VkCommandBuffer cmd) {
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

// Wynik przebiegu gotowy dla deferred (odczyt w shaderze pikseli).
void computeToFragment(VkCommandBuffer cmd) {
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

// Liczba grup 8 x 8 pokrywających obraz.
uint32_t groupsFor(uint32_t pixels) { return (pixels + 7) / 8; }

}  // namespace

// Przebieg promieni (ray query, layout traceLayout_): wspólne wejścia wszystkich - TLAS (binding 0), dane instancji
// (1), normalna i głębokość G-Buffera (2, 3) - i obrazy wyjściowe przebiegu pod kolejnymi bindingami od 4. Wiąże potok,
// deskryptory i push constants i uruchamia siatkę groupsX x groupsY grup. Po powrocie deskryptory zostają związane -
// następne potoki z tym samym layoutem (kroki miękkich cieni) wystarczy związać i uruchomić.
// dispatchOut (opcjonalny) - bufor, do którego przebieg wpisuje rozmiar następnych kroków (binding 10).
void RayTracer::traceRays(const RtFrameInputs& in, VkPipeline pipeline, const RtPush& push,
                          std::initializer_list<VkImageView> outputs, uint32_t groupsX, uint32_t groupsY,
                          VkBuffer dispatchOut) {
    constexpr uint32_t kMaxOutputs = 6;
    VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
    asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfo.accelerationStructureCount = 1;
    asInfo.pAccelerationStructures = &tlas_[in.frame].handle;
    const VkDescriptorBufferInfo instances{instanceData_[in.frame]->handle(), 0, VK_WHOLE_SIZE};
    const VkDescriptorImageInfo normal{VK_NULL_HANDLE, in.gbufferNormal, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo depth{VK_NULL_HANDLE, in.gbufferDepth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo outInfos[kMaxOutputs]{};
    VkWriteDescriptorSet writes[5 + kMaxOutputs] = {
        vk::accelerationStructureWrite(0, &asInfo),
        vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &instances),
        vk::imageWrite(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &normal),
        vk::imageWrite(3, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &depth)};
    uint32_t count = 4;
    for (VkImageView view : outputs) {
        if (count - 4 == kMaxOutputs) break;
        outInfos[count - 4] = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
        writes[count] = vk::imageWrite(count, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outInfos[count - 4]);
        ++count;
    }
    const VkDescriptorBufferInfo dispatchInfo{dispatchOut, 0, VK_WHOLE_SIZE};
    if (dispatchOut != VK_NULL_HANDLE)
        writes[count++] = vk::bufferWrite(4 + kMaxOutputs, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &dispatchInfo);
    computeToCompute(in.cmd);   // obrazy czytał deferred poprzedniej klatki / poprzedni krok
    vkCmdBindPipeline(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, traceLayout_, 0, 1, &in.frameSet, 0, nullptr);
    vk::pushDescriptorSet(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, traceLayout_, 1, count, writes);
    vkCmdPushConstants(in.cmd, traceLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(in.cmd, groupsX, groupsY, 1);
}

// Scena RT (TLAS i opisy obiektów) w secie 1 potoku graficznego innego modułu - jego shader pikseli sam śle promienie.
bool RayTracer::bindScene(VkCommandBuffer cmd, VkPipelineLayout layout, uint32_t frame) const {
    if (!pipelinesReady_ || !sceneBuilt_) return false;
    VkWriteDescriptorSetAccelerationStructureKHR asInfo{};
    asInfo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR;
    asInfo.accelerationStructureCount = 1;
    asInfo.pAccelerationStructures = &tlas_[frame].handle;
    const VkDescriptorBufferInfo instances{instanceData_[frame]->handle(), 0, VK_WHOLE_SIZE};
    const VkWriteDescriptorSet writes[] = {vk::accelerationStructureWrite(0, &asInfo),
                                           vk::bufferWrite(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, &instances)};
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 1, 2, writes);
    return true;
}

// Jeden krok odszumiania oświetlenia/odbić RT (layout denoiseLayout_, set klatki już związany): obrazy do odczytu
// (binding -> widok) i obraz do zapisu, bariera po poprzednim kroku, potok i siatka grup. Tablice na stosie zamiast
// wektorów - krok idzie kilka razy na klatkę. indirect (opcjonalny) - liczba grup z bufora GPU zamiast groupsX x groupsY.
void RayTracer::runDenoiseStep(VkCommandBuffer cmd, VkPipeline pipeline, const RtPush& push,
                               std::initializer_list<ImageBinding> reads, ImageBinding output, uint32_t groupsX,
                               uint32_t groupsY, VkBuffer indirect) {
    constexpr uint32_t kMaxImages = 9;
    VkDescriptorImageInfo infos[kMaxImages]{};
    VkWriteDescriptorSet writes[kMaxImages]{};
    uint32_t count = 0;
    for (const ImageBinding& read : reads) {
        if (count + 1 == kMaxImages) break;   // ostatnie miejsce na wynik
        infos[count] = {VK_NULL_HANDLE, read.view, VK_IMAGE_LAYOUT_GENERAL};
        writes[count] = vk::imageWrite(read.binding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &infos[count]);
        ++count;
    }
    infos[count] = {VK_NULL_HANDLE, output.view, VK_IMAGE_LAYOUT_GENERAL};
    writes[count] = vk::imageWrite(output.binding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &infos[count]);
    ++count;
    computeToCompute(cmd);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vk::pushDescriptorSet(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, denoiseLayout_, 1, count, writes);
    vkCmdPushConstants(cmd, denoiseLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    if (indirect != VK_NULL_HANDLE) vkCmdDispatchIndirect(cmd, indirect, 0);
    else vkCmdDispatch(cmd, groupsX, groupsY, 1);
}

// Maska cieni RT (pełna rozdzielczość) - deferred czyta ją zamiast map cieni (rt_lighting.slang); miękkie cienie
// dokładają półcień po rozmyciu (penumbraView).
bool RayTracer::recordShadows(const RtFrameInputs& in) {
    if (!pipelinesReady_ || !sceneBuilt_ || !view(kShadowMask)) return false;
    prepareImages(in.cmd);
    RtPush push{};
    fillPush(push, in, in.screen.width, in.screen.height);
    const uint32_t groupsX = groupsFor(push.outWidth), groupsY = groupsFor(push.outHeight);

    // Wyjścia (binding 4..9): maska, półcień, rozmycie, kafelki, przeszkoda, promień rozmycia - kroki 2 i 3 (niżej)
    // używają tych samych deskryptorów, zmienia się tylko potok.
    traceRays(in, shadowPipeline_, push,
              {view(kShadowMask), view(kShadowWindow), view(kShadowBlur), view(kShadowTiles), view(kShadowOccluder),
               view(kShadowRadius)},
              groupsX, groupsY);
    if (softShadows_) {
        // Miękkie cienie: drugi krok czyta maski sąsiadów (zapisane wyżej) i liczy półcień świateł piksela.
        {
            auto timing = in.profiler->scope(in.cmd, in.frame, "RT: półcień");
            computeWriteToRead(in.cmd);
            vkCmdBindPipeline(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, shadowWindowPipeline_);
            vkCmdDispatch(in.cmd, groupsX, groupsY, 1);
        }
        // Rozmycie półcienia (promień 1-3 px wg szerokości półcienia; wygładza 16 poziomów okna 4 x 4) - wynik czyta deferred.
        auto timing = in.profiler->scope(in.cmd, in.frame, "RT: rozmycie półcienia");
        computeWriteToRead(in.cmd);
        vkCmdBindPipeline(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, shadowBlurPipeline_);
        vkCmdDispatch(in.cmd, groupsX, groupsY, 1);
    }
    computeToFragment(in.cmd);
    return true;
}

// Oświetlenie RT: promienie -> światło -> średnia w czasie -> rozmycie; wynik w lightingView().
bool RayTracer::recordLighting(const RtFrameInputs& in) {
    if (!pipelinesReady_ || !sceneBuilt_ || !view(kRadiance)) return false;
    prepareImages(in.cmd);
    const uint32_t cur = static_cast<uint32_t>(frameCounter_ & 1u);
    const uint32_t prev = cur ^ 1u;
    const uint32_t groupsX = groupsFor(halfWidth_), groupsY = groupsFor(halfHeight_);

    RtPush push{};
    fillPush(push, in, halfWidth_, halfHeight_);
    // 1. Promienie: co trafił promień z każdego piksela (ray query) - barwa, normalna, świecenie trafienia + geometria.
    traceRays(in, giTracePipeline_, push, {view(kHits, 0), view(kHits, 1), view(kHits, 2), view(kGeometry, cur)},
              groupsX, groupsY);

    // Kroki odszumiania (rt_gi_denoise.slang) - te same push constants, wynik pod bindingiem 3 albo 8.
    vkCmdBindDescriptorSets(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, denoiseLayout_, 0, 1, &in.frameSet, 0, nullptr);
    auto run = [&](VkPipeline pipeline, std::initializer_list<ImageBinding> reads, uint32_t outBinding, VkImageView out) {
        runDenoiseStep(in.cmd, pipeline, push, reads, {outBinding, out}, groupsX, groupsY);
    };
    // 2. Światło z kierunku promienia.
    run(giShadePipeline_, {{0, view(kHits, 0)}, {1, view(kHits, 1)}, {2, view(kHits, 2)}}, 3, view(kRadiance));
    // 3. Średnia w czasie (poprzednia klatka: geometria i historia z drugiego obrazu pary).
    run(giTemporalPipeline_, {{4, view(kGeometry, cur)}, {5, view(kGeometry, prev)}, {6, view(kRadiance)},
                              {7, view(kHistory, prev)}}, 8, view(kHistory, cur));
    // 4. Rozmycie à-trous: odstęp 1, 2, 4, 8 (zasięg ok. 60 pikseli obrazu GI - plamy szumu od rzadkich trafień
    // w małe źródła światła, jak okno czy lampa, są duże) - historia -> pośrednie na zmianę -> wynik. Piąty przebieg
    // (odstęp 16) prawie nic nie poprawiał, a kosztował ok. 0,1 ms (rzadkie odczyty gorzej trafiają w pamięć podręczną).
    constexpr uint32_t kFilterPasses = 4;
    VkImageView source = view(kHistory, cur);
    for (uint32_t i = 0; i < kFilterPasses; ++i) {
        push.filterStep = 1u << i;
        const VkImageView target = i + 1 == kFilterPasses ? view(kFilter, 2) : view(kFilter, i % 2);
        run(giFilterPipeline_, {{4, view(kGeometry, cur)}, {6, source}}, 8, target);
        source = target;
    }
    computeToFragment(in.cmd);
    giHistoryValid_ = true;   // prevViewProj_ ustawia endFrame po wszystkich przebiegach RT
    return true;
}

// Odbicia RT: promienie odbicia -> średnia w czasie -> 2 rozmycia; wynik w reflectionsView() (deferred,
// environmentSpecular). Obrazy geometrii i historii na zmianę (bieżąca / poprzednia klatka), jak w oświetleniu RT.
bool RayTracer::recordReflections(const RtFrameInputs& in) {
    if (!pipelinesReady_ || !sceneBuilt_ || !view(kReflectRaw)) return false;
    prepareImages(in.cmd);
    const uint32_t cur = static_cast<uint32_t>(frameCounter_ & 1u);
    const uint32_t prev = cur ^ 1u;
    const uint32_t groupsX = groupsFor(halfWidth_), groupsY = groupsFor(halfHeight_);

    RtPush push{};
    fillPush(push, in, halfWidth_, halfHeight_);
    push.historyValid = reflectHistoryValid_ ? 1u : 0u;
    // Rozmiar odszumiania: na początek zero grup (z = 0); promienie wpiszą z = 1, gdy jakiś piksel ich potrzebuje.
    VkBuffer dispatch = reflectDispatch_->handle();
    const VkDispatchIndirectCommand empty{groupsX, groupsY, 0};
    vk::memoryBarrier(in.cmd, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                      VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdUpdateBuffer(in.cmd, dispatch, 0, sizeof(empty), &empty);
    vk::memoryBarrier(in.cmd, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    // 1. Promienie odbicia (ray query) - te same zasoby co promienie oświetlenia RT. Piksele bez promienia od razu
    // dostają puste wyniki (historia i obraz końcowy), więc kroki 2-3 można pominąć, gdy żaden piksel nie ma odbicia.
    traceRays(in, reflectPipeline_, push,
              {view(kReflectRaw), view(kReflectGeometry, cur), view(kReflectHistory, cur), view(kReflectFilter, 1)},
              groupsX, groupsY, dispatch);
    vk::memoryBarrier(in.cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);

    // Kroki odszumiania (rt_reflect_denoise.slang): obrazy do odczytu (binding -> widok) i obraz do zapisu (binding 8).
    vkCmdBindDescriptorSets(in.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, denoiseLayout_, 0, 1, &in.frameSet, 0, nullptr);
    auto run = [&](VkPipeline pipeline, std::initializer_list<ImageBinding> reads, VkImageView out) {
        runDenoiseStep(in.cmd, pipeline, push, reads, {8, out}, groupsX, groupsY, dispatch);
    };
    // 2. Średnia w czasie (poprzednia klatka: geometria i historia z drugiego obrazu pary).
    run(reflectTemporalPipeline_, {{4, view(kReflectGeometry, cur)}, {5, view(kReflectGeometry, prev)},
                                   {6, view(kReflectRaw)}, {7, view(kReflectHistory, prev)}},
        view(kReflectHistory, cur));
    // 3. Rozmycie: odstęp 1, potem 2; ostatni przebieg zapisuje wynik przemnożony przez wagę (pad0 = 1).
    push.filterStep = 1;
    push.pad0 = 0;
    run(reflectFilterPipeline_, {{0, view(kReflectRaw)}, {4, view(kReflectGeometry, cur)}, {6, view(kReflectHistory, cur)}},
        view(kReflectFilter, 0));
    push.filterStep = 2;
    push.pad0 = 1;
    run(reflectFilterPipeline_, {{0, view(kReflectRaw)}, {4, view(kReflectGeometry, cur)}, {6, view(kReflectFilter, 0)}},
        view(kReflectFilter, 1));
    computeToFragment(in.cmd);
    reflectHistoryValid_ = true;
    return true;
}

}  // namespace engine3d
