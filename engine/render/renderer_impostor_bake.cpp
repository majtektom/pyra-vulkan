// Wypiekanie impostorów (render/impostor_bake.h, object/impostor.h): model narysowany z kilku kierunków do atlasu,
// odczytany z powrotem na CPU. Robione raz przy wczytywaniu gry - jednorazowy bufor poleceń, CPU czeka na GPU.
#include "render/impostor_bake.h"
#include "render/renderer_impl.h"
#include "render/shader_path.h"

namespace engine3d {

namespace {

// Blok push constants shadera impostor_bake.slang (ten sam układ).
struct BakePush {
    float origin[4];
    float right[4];
    float up[4];
    float toViewer[4];
    float color[4];
    float alphaCutoff;
    float pad[3];
};
static_assert(sizeof(BakePush) == 96, "BakePush musi odpowiadać blokowi w impostor_bake.slang");

constexpr VkFormat kBakeColorFormat = VK_FORMAT_R8G8B8A8_UNORM;   // jak tekstury z pamięci (loadTextureFromRgba8)
constexpr VkFormat kBakeDepthFormat = VK_FORMAT_D32_SFLOAT;

// Zapis Vec3 + czwarta składowa do tablicy float[4] (pola UBO mają wyrównanie vec4).
void setVec(float out[4], const Vec3& v, float w) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = w;
}

} // namespace

// Wypieka impostor: rysuje siatki modelu z wielu kierunków (request.views) do kafli jednego atlasu (kolumny x wiersze)
// - kolor i normalna. Daleki model zastępuje potem prostokąt z kaflem najbliższym kierunkowi patrzenia.
// Robione raz przy ładowaniu: osobny bufor poleceń, czekanie na wynik, wynik jako nowe tekstury.
bool Renderer::RendererImpl::bakeImpostor(const ImpostorBakeRequest& request, ImpostorBakeResult& result) {
    if (request.views.empty() || request.meshes.empty() || request.frameSize == 0 ||
        request.views.size() > size_t{request.columns} * request.rows) {
        LOG_WARN("Impostor: zła prośba o wypiekanie (widoki {}, siatki {})", request.views.size(), request.meshes.size());
        return false;
    }
    VkDevice device = vulkanContext_->device();
    const uint32_t width = request.columns * request.frameSize, height = request.rows * request.frameSize;

    // Cele rysowania: kolor, normalne i głębokość całego atlasu; kolor i normalne potem kopiujemy do bufora hosta.
    VulkanImage albedo = VulkanImage::create2D(vulkanContext_, width, height, 1, kBakeColorFormat,
                                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VulkanImage normal = VulkanImage::create2D(vulkanContext_, width, height, 1, kBakeColorFormat,
                                               VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VulkanImage depth = VulkanImage::create2D(vulkanContext_, width, height, 1, kBakeDepthFormat,
                                              VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    const VkImageView albedoView = albedo.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView normalView = normal.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView depthView = depth.createView(VK_IMAGE_ASPECT_DEPTH_BIT);

    // Potok: tekstura części jako push descriptor (set 0), reszta w push constants. Bez odrzucania tylnych ścian -
    // liście są dwustronne, a pień i tak zasłania głębokość.
    const vk::ShaderModule vert(device, shaderPath("impostor_bake/impostor_bake.vert.spv"));
    const vk::ShaderModule frag(device, shaderPath("impostor_bake/impostor_bake.frag.spv"));
    VkDescriptorSetLayout setLayout = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT);
    VkPipelineLayout layout = vk::createPipelineLayout(device, {setLayout}, sizeof(BakePush),
                                                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                                       "impostor_bake");
    vk::GraphicsPipelineBuilder builder;
    builder.shaders(vert, frag)
        .vertexInput(Vertex::bindingDescription(), vk::filterVertexAttributes(vert.code(), Vertex::attributeDescriptions()))
        .cull(VK_CULL_MODE_NONE)
        .colorFormat(kBakeColorFormat)
        .colorFormat(kBakeColorFormat)
        .depthFormat(kBakeDepthFormat);
    VkPipeline pipeline = builder.build(device, layout, "impostor_bake");

    // Siatki w buforach hosta - wypiekamy raz, szybkość odczytu przez GPU nie ma znaczenia.
    struct MeshBuffers {
        std::unique_ptr<VulkanBuffer> vertices, indices;
        uint32_t indexCount = 0;
        VkDescriptorImageInfo texture{};
    };
    std::vector<MeshBuffers> meshes;
    for (const ImpostorBakeMesh& m : request.meshes) {
        if (!m.mesh || m.mesh->indices.empty()) continue;
        MeshBuffers b;
        const VkDeviceSize vbytes = m.mesh->vertices.size() * sizeof(Vertex);
        const VkDeviceSize ibytes = m.mesh->indices.size() * sizeof(uint32_t);
        constexpr VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        b.vertices = std::make_unique<VulkanBuffer>(vulkanContext_, vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, host);
        b.vertices->upload(m.mesh->vertices.data(), vbytes);
        b.indices = std::make_unique<VulkanBuffer>(vulkanContext_, ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, host);
        b.indices->upload(m.mesh->indices.data(), ibytes);
        b.indexCount = static_cast<uint32_t>(m.mesh->indices.size());
        VkImageView view = defaultTex_.view;
        VkSampler ownSampler = VK_NULL_HANDLE;
        if (m.texture.isValid() && !getTextureInfo(m.texture, view, ownSampler)) view = defaultTex_.view;
        // Sampler jak w grze: tablica bindless czyta każdą teksturę samplerem elementu 0 (domyślnej). Z własnym samplerem
        // tekstury liście miałyby inne mipmapy, a po progu alfy - inną gęstość niż na modelu.
        b.texture = {defaultTex_.sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        meshes.push_back(std::move(b));
    }

    const VkDeviceSize bytes = VkDeviceSize{width} * height * 4;
    // Bufory do odczytu przez CPU - pamięć z cache (HOST_CACHED), inaczej kopiowanie pikseli trwa setki ms.
    constexpr VkMemoryPropertyFlags readback =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    VulkanBuffer albedoHost(vulkanContext_, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readback);
    VulkanBuffer normalHost(vulkanContext_, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readback);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    const vk::ImageBarrier toDraw[3] = {
        {.image = albedo.handle(), .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        {.image = normal.handle(), .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT},
        {.image = depth.handle(), .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         .dstStage = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .aspect = VK_IMAGE_ASPECT_DEPTH_BIT},
    };
    vk::imageBarriers(cmd, toDraw, 3);

    // Tło: kolor przezroczysty, normalna "do patrzącego" (płaska).
    VkRenderingAttachmentInfo colors[2] = {};
    const VkImageView colorViews[2] = {albedoView, normalView};
    for (int a = 0; a < 2; ++a) {
        colors[a].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colors[a].imageView = colorViews[a];
        colors[a].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colors[a].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colors[a].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    colors[0].clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
    colors[1].clearValue.color = {{0.5f, 0.5f, 1.0f, 0.0f}};
    VkRenderingAttachmentInfo depthAttachment{};
    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    depthAttachment.imageView = depthView;
    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    info.renderArea = {{0, 0}, {width, height}};
    info.layerCount = 1;
    info.colorAttachmentCount = 2;
    info.pColorAttachments = colors;
    info.pDepthAttachment = &depthAttachment;
    vkCmdBeginRendering(cmd, &info);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

    for (size_t v = 0; v < request.views.size(); ++v) {
        const ImpostorBakeView& view = request.views[v];
        // Klatka atlasu = viewport; klatki się nie nakładają, więc wspólny bufor głębokości wystarczy.
        const auto col = static_cast<int32_t>(v % request.columns), row = static_cast<int32_t>(v / request.columns);
        const auto size = static_cast<float>(request.frameSize);
        const VkViewport viewport{static_cast<float>(col) * size, static_cast<float>(row) * size, size, size, 0.0f, 1.0f};
        const VkRect2D scissor{{col * static_cast<int32_t>(request.frameSize), row * static_cast<int32_t>(request.frameSize)},
                               {request.frameSize, request.frameSize}};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        BakePush push{};
        setVec(push.origin, view.origin, 1.0f);
        setVec(push.right, view.right, 1.0f / view.halfRight);
        setVec(push.up, view.up, 1.0f / view.halfUp);
        setVec(push.toViewer, view.toViewer, 1.0f / view.halfDepth);
        size_t used = 0;
        for (size_t m = 0; m < request.meshes.size(); ++m) {
            const ImpostorBakeMesh& src = request.meshes[m];
            if (!src.mesh || src.mesh->indices.empty()) continue;
            const MeshBuffers& b = meshes[used++];
            for (int k = 0; k < 4; ++k) push.color[k] = src.color[k];
            push.alphaCutoff = src.alphaCutoff;
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            vk::pushImageSamplers(cmd, layout, 0, &b.texture, 1);
            const VkBuffer vb = b.vertices->handle();
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
            vkCmdBindIndexBuffer(cmd, b.indices->handle(), 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, b.indexCount, 1, 0, 0, 0);
        }
    }
    vkCmdEndRendering(cmd);

    // Kopia obu obrazów do pamięci hosta.
    const vk::ImageBarrier toCopy[2] = {
        {.image = albedo.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT},
        {.image = normal.handle(), .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
         .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT},
    };
    vk::imageBarriers(cmd, toCopy, 2);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyImageToBuffer(cmd, albedo.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, albedoHost.handle(), 1, &region);
    vkCmdCopyImageToBuffer(cmd, normal.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, normalHost.handle(), 1, &region);
    vk::memoryBarrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                      VK_ACCESS_2_HOST_READ_BIT);
    endSingleTimeCommands(cmd);   // wysyła i czeka na GPU

    result.width = width;
    result.height = height;
    const auto* a = static_cast<const uint8_t*>(albedoHost.map());
    result.albedo.assign(a, a + bytes);
    const auto* n = static_cast<const uint8_t*>(normalHost.map());
    result.normal.assign(n, n + bytes);

    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
    return true;
}

} // namespace engine3d
