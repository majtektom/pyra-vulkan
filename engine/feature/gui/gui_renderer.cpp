#include "feature/gui/gui_renderer.h"
#include "render/descriptor_layouts.h"
#include "render/pipeline_builder.h"
#include "render/vulkan_util.h"
#include <algorithm>
#include <stdexcept>

namespace engine3d {

// Potok GUI (shadery nakładki tekstu - ten sam format wierzchołka), sampler i biały obraz 1x1 dla prostokątów bez tekstury.
void GuiRenderer::init(std::shared_ptr<VulkanContext> context, VkFormat colorFormat, VkFormat depthFormat) {
    context_ = std::move(context);
    const VkDevice device = context_->device();
    device_ = device;

    // GUI używa shaderów nakładki tekstu (ten sam format wierzchołków).
    const std::string dir = "bin/assets/shaders/text_overlay/";
    const vk::ShaderModule vert(device, dir + "text.vert.spv");
    const vk::ShaderModule frag(device, dir + "text.frag.spv");

    // Set 0: jedna tekstura, podawana przy rysowaniu (push descriptors - bez puli i setów).
    textureSetLayout_ = createPushSamplerSetLayout(device, VK_SHADER_STAGE_FRAGMENT_BIT);

    // Okna leżą na różnych głębokościach (z) - test LEQUAL układa je jedno nad drugim.
    pipelineLayout_ = vk::createPipelineLayout(device, {textureSetLayout_}, 0, 0, "gui");
    pipeline_ = vk::GraphicsPipelineBuilder()
        .shaders(vert, frag)
        .vertexInput(GuiVertex::bindingDescription(), GuiVertex::attributeDescriptions())
        .cull(VK_CULL_MODE_NONE)
        .depth(true, true, VK_COMPARE_OP_LESS_OR_EQUAL)
        .colorFormat(colorFormat, vk::BlendMode::Alpha)
        .depthFormat(depthFormat)
        .build(device, pipelineLayout_, "gui");

    createWhiteTexture();
    ready_ = true;
}

// Biała tekstura 1x1 (prostokąty i tekst używają tego samego potoku co obrazki) - piksel kopiowany z CPU.
void GuiRenderer::createWhiteTexture() {
    const uint32_t white = 0xFFFFFFFF;
    whiteImage_ = VulkanImage::create2D(context_, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_HOST_TRANSFER_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    vk::hostTransitionToCopyLayout(device_, whiteImage_.handle());
    vk::hostCopyToImage(device_, whiteImage_.handle(), &white, 1, 1);
    whiteView_ = whiteImage_.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    sampler_ = VulkanSampler(context_, vk::createClampSampler(device_));
}

void GuiRenderer::addRect(float x, float y, float w, float h, std::array<float,4> color, float z) {
    const float depth = (z == kUseCurrentDepth) ? currentDepth_ : z;
    GuiVertex v;
    v.texCoord[0] = 0.5f;   // środek białej tekstury 1x1
    v.texCoord[1] = 0.5f;
    for (int i = 0; i < 4; ++i) v.color[i] = color[i];
    auto corner = [&](float px, float py) {
        v.pos[0] = px;
        v.pos[1] = py;
        v.pos[2] = depth;
        vertices_.push_back(v);
    };
    // Dwa trójkąty: (lewy-górny, prawy-górny, prawy-dolny) i (lewy-górny, prawy-dolny, lewy-dolny).
    corner(x, y);     corner(x + w, y);     corner(x + w, y + h);
    corner(x, y);     corner(x + w, y + h); corner(x, y + h);
}

void GuiRenderer::addText(const std::vector<GuiVertex>& verts) {
    vertices_.insert(vertices_.end(), verts.begin(), verts.end());
}

int GuiRenderer::createImage(uint32_t width, uint32_t height) {
    if (images_.size() >= kMaxGuiImages || width == 0 || height == 0) return -1;
    GuiImage img;
    img.width = width;
    img.height = height;
    img.data.assign(static_cast<size_t>(width) * height * 4, 0);
    for (uint32_t f = 0; f < kGuiMaxFrames; ++f) {
        // Obraz dla każdej klatki w locie; treść kopiowana z CPU prosto do obrazu (hostImageCopy), bez bufora pośredniego.
        img.image[f] = VulkanImage::create2D(context_, width, height, 1, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_HOST_TRANSFER_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        img.view[f] = img.image[f].createView(VK_IMAGE_ASPECT_COLOR_BIT);
        vk::hostTransitionToCopyLayout(device_, img.image[f].handle());
        vk::hostCopyToImage(device_, img.image[f].handle(), img.data.data(), width, height);   // start: czarny obraz
        img.uploaded[f] = img.version;
    }
    images_.push_back(std::move(img));
    return static_cast<int>(images_.size()) - 1;
}

// Nowe piksele obrazka GUI (ten sam rozmiar); wersja +1 - skopiowane na GPU przed rysowaniem klatki.
void GuiRenderer::updateImage(int id, const std::vector<uint8_t>& rgba) {
    if (id < 0 || id >= static_cast<int>(images_.size())) return;
    GuiImage& img = images_[static_cast<size_t>(id)];
    if (rgba.size() != img.data.size()) return;
    img.data = rgba;
    ++img.version;
}

void GuiRenderer::addImageTinted(int id, float x, float y, float w, float h, float z, std::array<float, 4> tint) {
    addImageUV(id, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, z, tint);
}

void GuiRenderer::addImageUV(int id, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
                             float z, std::array<float, 4> tint) {
    if (id < 0 || id >= static_cast<int>(images_.size())) return;
    auto& out = images_[static_cast<size_t>(id)].vertices;
    GuiVertex v;
    v.color[0] = tint[0];
    v.color[1] = tint[1];
    v.color[2] = tint[2];
    // znacznik dla shadera (text.slang): >= 1.5 = obrazek; (alfa - 1) to przezroczystość tekstury
    v.color[3] = 1.0f + std::clamp(tint[3], 0.0f, 1.0f);
    auto put = [&](float px, float py, float u, float t) {
        v.pos[0] = px; v.pos[1] = py; v.pos[2] = z;
        v.texCoord[0] = u; v.texCoord[1] = t;
        out.push_back(v);
    };
    put(x, y, u0, v0); put(x + w, y, u1, v0); put(x + w, y + h, u1, v1);
    put(x, y, u0, v0); put(x + w, y + h, u1, v1); put(x, y + h, u0, v1);
}

// Przed rysowaniem klatki (po osiągnięciu jej wartości timeline - GPU nie używa jej obrazów): zmienione obrazki kopiujemy z CPU.
void GuiRenderer::uploadImages(uint32_t frameIndex) {
    for (auto& img : images_) {
        if (img.uploaded[frameIndex] == img.version) continue;
        vk::hostCopyToImage(device_, img.image[frameIndex].handle(), img.data.data(), img.width, img.height);
        img.uploaded[frameIndex] = img.version;
    }
}

void GuiRenderer::build(uint32_t frameIndex) {
    // Obrazki dopisujemy za prostokątami w tym samym buforze wierzchołków; rysowane są z własną teksturą
    // (recordDrawCommands), więc zapamiętujemy, gdzie leży każdy z nich.
    rectVertexCount_ = static_cast<uint32_t>(vertices_.size());
    for (auto& img : images_) {
        img.first[frameIndex] = static_cast<uint32_t>(vertices_.size());
        img.count[frameIndex] = static_cast<uint32_t>(img.vertices.size());
        vertices_.insert(vertices_.end(), img.vertices.begin(), img.vertices.end());
        img.vertices.clear();
    }
    vertexCount_ = static_cast<uint32_t>(vertices_.size());
    if (vertexCount_ == 0) return;

    const VkDeviceSize size = sizeof(GuiVertex) * vertices_.size();
    ensureVertexBuffer(size, frameIndex);
    vertexBuffer_[frameIndex]->upload(vertices_.data(), size);
    vertices_.clear();
}

// Bufor rośnie tylko, gdy wierzchołków jest więcej niż kiedykolwiek wcześniej.
void GuiRenderer::ensureVertexBuffer(VkDeviceSize size, uint32_t frameIndex) {
    if (vertexBuffer_[frameIndex] && size <= vertexCapacity_[frameIndex]) return;
    vertexCapacity_[frameIndex] = size;
    vertexBuffer_[frameIndex] = std::make_unique<VulkanBuffer>(
        context_, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

// Nagrywa rysowanie GUI: najpierw wszystkie prostokąty i tekst jednym vkCmdDraw (biała tekstura), potem każdy obrazek
// swoją serią wierzchołków (jego tekstura jako push descriptor).
void GuiRenderer::recordDrawCommands(VkCommandBuffer cmd, uint32_t frameIndex) {
    if (vertexCount_ == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    const VkDeviceSize offset = 0;
    const VkBuffer vertexBuffer = vertexBuffer_[frameIndex]->handle();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer, &offset);

    // Prostokąty i tekst: biała tekstura.
    const VkDescriptorImageInfo white{sampler_.handle(), whiteView_, vk::hostCopyLayout()};
    vk::pushImageSamplers(cmd, pipelineLayout_, 0, &white, 1);
    if (rectVertexCount_ > 0) vkCmdDraw(cmd, rectVertexCount_, 1, 0, 0);

    // Obrazki: każdy ze swoją teksturą.
    for (auto& img : images_) {
        if (img.count[frameIndex] == 0) continue;
        const VkDescriptorImageInfo info{sampler_.handle(), img.view[frameIndex], vk::hostCopyLayout()};
        vk::pushImageSamplers(cmd, pipelineLayout_, 0, &info, 1);
        vkCmdDraw(cmd, img.count[frameIndex], 1, img.first[frameIndex], 0);
    }
}

// Zwalnia obrazki, bufory i potok.
void GuiRenderer::cleanup() {
    images_.clear();
    for (auto& buffer : vertexBuffer_) buffer.reset();
    sampler_.reset();
    whiteImage_.reset();
    whiteView_ = VK_NULL_HANDLE;
    if (pipeline_) { vkDestroyPipeline(device_, pipeline_, nullptr); pipeline_ = VK_NULL_HANDLE; }
    if (pipelineLayout_) { vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr); pipelineLayout_ = VK_NULL_HANDLE; }
    if (textureSetLayout_) { vkDestroyDescriptorSetLayout(device_, textureSetLayout_, nullptr); textureSetLayout_ = VK_NULL_HANDLE; }
    ready_ = false;
}

} // namespace engine3d
