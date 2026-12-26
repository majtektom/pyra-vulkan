#include "render/renderer_impl.h"
#include "core/env.h"
#include "render/backend/vulkan_resources.h"

namespace engine3d {

namespace {

// Czy format jest skompresowany blokowo (BC1-BC7, bloki 4x4 pikseli) - takich tekstur GPU nie przeskaluje do mipmap,
// muszą przyjść z gotowymi poziomami z pliku.
bool isBlockCompressedFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_BC1_RGB_UNORM_BLOCK: case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
        case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
        case VK_FORMAT_BC2_UNORM_BLOCK: case VK_FORMAT_BC2_SRGB_BLOCK:
        case VK_FORMAT_BC3_UNORM_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK:
        case VK_FORMAT_BC4_UNORM_BLOCK: case VK_FORMAT_BC4_SNORM_BLOCK:
        case VK_FORMAT_BC5_UNORM_BLOCK: case VK_FORMAT_BC5_SNORM_BLOCK:
        case VK_FORMAT_BC6H_UFLOAT_BLOCK: case VK_FORMAT_BC6H_SFLOAT_BLOCK:
        case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK:
            return true;
        default:
            return false;
    }
}

// Czy tekstura ma przezroczyste miejsca (alfa wyraźnie poniżej 1) - wtedy G-Buffer wycina w niej dziury progiem
// alfy materiału, więc mapy cieni i BVH śledzenia promieni też muszą ją testować (alphaTested). RGBA 8 bit -
// sprawdzamy alfę poziomu 0 (raz przy wczytaniu); formaty blokowe z alfą (BC2, BC3, BC7, BC1 RGBA) - zakładamy, że tak.
bool hasTransparentTexels(const TextureUploadData& data) {
    switch (data.format) {
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: {
            const size_t texels = std::min<size_t>(static_cast<size_t>(data.width) * data.height, data.pixelBytes.size() / 4);
            for (size_t i = 0; i < texels; ++i)
                if (data.pixelBytes[i * 4 + 3] < 250) return true;
            return false;
        }
        case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
        case VK_FORMAT_BC2_UNORM_BLOCK: case VK_FORMAT_BC2_SRGB_BLOCK:
        case VK_FORMAT_BC3_UNORM_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK:
        case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK:
            return true;
        default:
            return false;
    }
}

}  // namespace

// Tekstura z pliku (BMP/TGA/DDS/KTX2/PNG/JPG - wybór wg rozszerzenia w TextureAssetLoader) wysłana na GPU.
TextureHandle Renderer::RendererImpl::loadTexture(const std::string& name, const std::string& path, bool mirroredRepeat, bool disableAlpha) {
    TextureUploadData uploadData = TextureAssetLoader::load(path, vulkanContext_->physicalDevice());
    return uploadTexture(name, uploadData, mirroredRepeat, disableAlpha);
}

// Tekstura jednokanałowa z tablicy float (wartości 0..255) - mapy wysokości, maski warstw terenu.
TextureHandle Renderer::RendererImpl::loadTextureFromMemory(const std::string& name, const std::vector<float>& data, uint32_t width, uint32_t height, bool mirroredRepeat) {
    // Dane 0..255 (mapa wysokości, maski) -> 16-bit UNORM z zaokrągleniem. Wcześniej było 8 bit z obcięciem:
    // teren przesuwany na GPU leżał w "schodkach" do 1 jednostki mapy niżej niż siatka CPU, która rzuca cienie
    // - siatka cieni wystawała ponad widoczny teren i rzucała pasy cieni wzdłuż schodków.
    TextureUploadData uploadData{};
    uploadData.width = width;
    uploadData.height = height;
    uploadData.mipLevels = 1;   // pełny łańcuch mipmap wygeneruje uploadTexture
    uploadData.format = VK_FORMAT_R16_UNORM;
    uploadData.pixelBytes.resize(static_cast<size_t>(width) * height * 2);
    for (uint32_t i = 0; i < width * height; ++i) {
        const float val = std::clamp(data[i], 0.0f, 255.0f);
        const auto v = static_cast<uint16_t>(std::lround(val / 255.0f * 65535.0f));
        uploadData.pixelBytes[i * 2] = static_cast<uint8_t>(v & 0xFF);
        uploadData.pixelBytes[i * 2 + 1] = static_cast<uint8_t>(v >> 8);
    }
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {width, height, 1};
    uploadData.copyRegions.push_back(region);
    return uploadTexture(name, uploadData, mirroredRepeat, false);
}

// Tekstura z pikseli RGBA 8 bit w pamięci (np. obraz osadzony w glTF).
TextureHandle Renderer::RendererImpl::loadTextureFromRgba8(const std::string& name, std::vector<uint8_t> pixels,
                                                          uint32_t width, uint32_t height, bool mirroredRepeat, bool disableAlpha) {
    TextureUploadData uploadData = TextureAssetLoader::fromRgbaPixels(width, height, std::move(pixels));
    return uploadTexture(name, uploadData, mirroredRepeat, disableAlpha);
}

// Tekstura z gotowymi mipmapami (np. impostor - alfa poziomów dobrana na CPU): poziomy jeden za drugim w buforze
// pośrednim, każdy kopiowany do swojego poziomu obrazu; GPU niczego nie uśrednia.
TextureHandle Renderer::RendererImpl::loadTextureFromRgba8Mips(const std::string& name,
                                                              const std::vector<std::vector<uint8_t>>& levels,
                                                              uint32_t width, uint32_t height) {
    TextureUploadData data;
    data.width = width;
    data.height = height;
    data.format = VK_FORMAT_R8G8B8A8_UNORM;
    data.generateMipmaps = false;
    data.mipLevels = static_cast<uint32_t>(levels.size());
    uint32_t w = width, h = height;
    for (uint32_t level = 0; level < data.mipLevels; ++level) {
        VkBufferImageCopy region{};
        region.bufferOffset = data.pixelBytes.size();
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
        region.imageExtent = {w, h, 1};
        data.copyRegions.push_back(region);
        data.pixelBytes.insert(data.pixelBytes.end(), levels[level].begin(), levels[level].end());
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return uploadTexture(name, data, false, false);
}

// Wspólna część wczytywania tekstur (z pliku i z pamięci): obraz GPU, wgranie pikseli przez bufor pośredni,
// mipmapy (gotowe z pliku DDS albo generowane blitami), widok, sampler i miejsce w tablicy bindless.
TextureHandle Renderer::RendererImpl::uploadTexture(const std::string& name, TextureUploadData& uploadData,
                                                    bool mirroredRepeat, bool disableAlpha) {
    VkDevice device = vulkanContext_->device();
    // Plik bez gotowych mipmap (PNG, BMP, dane z pamięci) - pełny łańcuch liczymy na GPU.
    bool needsMipmapGen = uploadData.generateMipmaps && (uploadData.mipLevels <= 1);
    if (needsMipmapGen && isBlockCompressedFormat(uploadData.format)) {
        // vkCmdBlitImage nie obsługuje formatów skompresowanych - zostajemy przy poziomie 0.
        LOG_WARN("Tekstura {}: brak mipmap dla skompresowanego formatu - używam tylko poziomu 0", name);
        uploadData.mipLevels = 1;
        needsMipmapGen = false;
    }
    if (needsMipmapGen) {
        uint32_t maxDim = std::max(uploadData.width, uploadData.height);
        uploadData.mipLevels = 1;
        while (maxDim > 1) { maxDim /= 2; uploadData.mipLevels++; }
    }

    TextureResources tex;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (needsMipmapGen) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    tex.image = VulkanImage::create2D(vulkanContext_, uploadData.width, uploadData.height,
        uploadData.mipLevels, uploadData.format, usage);
    tex.image.setName(name);

    vk::transitionImageLayout(device, vulkanContext_->commandPool(), vulkanContext_->graphicsQueue(),
                              tex.image.handle(), uploadData.format,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              uploadData.mipLevels);

    const VkDeviceSize dataSize = uploadData.pixelBytes.size();
    VulkanBuffer staging(vulkanContext_, dataSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    staging.upload(uploadData.pixelBytes.data(), dataSize);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    vkCmdCopyBufferToImage(cmd, staging.handle(), tex.image.handle(),
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<uint32_t>(uploadData.copyRegions.size()),
                           uploadData.copyRegions.data());

    if (needsMipmapGen) vk::generateMipmaps(cmd, tex.image.handle(), uploadData.width, uploadData.height, uploadData.mipLevels);

    endSingleTimeCommands(cmd);

    if (!needsMipmapGen)
        vk::transitionImageLayout(device, vulkanContext_->commandPool(), vulkanContext_->graphicsQueue(),
                                  tex.image.handle(), uploadData.format,
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  uploadData.mipLevels);

    if (disableAlpha) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = tex.image.handle();
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = uploadData.format;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = uploadData.mipLevels;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        viewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
        viewInfo.components.a = VK_COMPONENT_SWIZZLE_ONE;

        tex.imageView = tex.image.createView(viewInfo);
    } else {
        tex.imageView = tex.image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    }
    tex.sampler = vk::createSampler(device, vulkanContext_->physicalDevice(), uploadData.mipLevels,
                    textureFilter_, mirroredRepeat ? AddressMode::MirroredRepeat : AddressMode::Repeat);
    tex.samplerOwner = VulkanSampler(vulkanContext_, tex.sampler);
    tex.mipLevels = uploadData.mipLevels;
    tex.addressMode = mirroredRepeat ? AddressMode::MirroredRepeat : AddressMode::Repeat;
    // Nowa tekstura jest w pełni gotowa. Błąd jej tworzenia pozostawia starą wersję przy życiu.
    if (auto old = textures_.find(name); old != textures_.end())
        retireTexture(getTextureIndex(name), std::move(old->second.image), std::move(old->second.samplerOwner));
    textures_[name] = std::move(tex);
    const auto& uploaded = textures_.at(name);
    registerTextureInBindless(name, uploaded.imageView, uploaded.sampler);
    textureHasAlpha_[textureNameToIndex_[name]] = !disableAlpha && hasTransparentTexels(uploadData);
    LOG_INFO("Wczytano teksturę: {} (indeks {}, poziomów mip: {})", name, textureNameToIndex_[name], uploadData.mipLevels);

    if (assetRegistry_) {
        return assetRegistry_->registerTexture(name);
    }
    return {};
}

// Daje teksturze numer w tablicy bindless i wpisuje ją do setów wszystkich klatek. Ponowne użycie nazwy (podmiana
// tekstury) - zapis odkładamy dla klatek, które mogą jeszcze czytać stary deskryptor.
void Renderer::RendererImpl::registerTextureInBindless(const std::string& name, VkImageView imageView, VkSampler sampler,
                                                      VkImageLayout layout) {
    const bool reused = textureNameToIndex_.find(name) != textureNameToIndex_.end();
    const uint32_t index = ensureBindlessIndex(name);
    textureHasAlpha_[index] = 0;   // obraz dodatku / nowa tekstura - uploadTexture ustawi po sprawdzeniu pikseli

    if (assetRegistry_) {
        const auto handle = assetRegistry_->registerTexture(name);
        if (handle.isValid()) {
            if (handle.value >= textureHandleToIndex_.size()) {
                textureHandleToIndex_.resize(handle.value + 1, 0);
            }
            textureHandleToIndex_[handle.value] = index;
        }
    }

    if (reused) {
        // Ten element tablicy mogą czytać klatki w locie - podmiana w secie klatki dopiero, gdy ta klatka skończy.
        queueDescriptorWrite(index, imageView, sampler, layout);
        return;
    }
    // Nowy element: żadna klatka w locie go nie czyta (UPDATE_UNUSED_WHILE_PENDING) - zapis od razu.
    for (uint32_t i = 0; i < kMaxFrames; i++) {
        writeBindlessImage(static_cast<uint32_t>(i), index, imageView, sampler, layout);
    }
}

// Numer w tablicy bindless dla nazwy - istniejący albo kolejny wolny (limit kMaxBindlessTextures - wyjątek).
uint32_t Renderer::RendererImpl::ensureBindlessIndex(const std::string& name) {
    auto it = textureNameToIndex_.find(name);
    if (it != textureNameToIndex_.end()) return it->second;
    if (nextTextureIndex_ >= static_cast<uint32_t>(kMaxBindlessTextures)) {
        throw std::runtime_error("przekroczono limit tekstur bindless (" +
                                 std::to_string(kMaxBindlessTextures) + "): " + name);
    }
    const uint32_t index = nextTextureIndex_++;
    textureNameToIndex_[name] = index;
    return index;
}

// Wpisuje obraz + sampler pod danym numerem tablicy bindless w secie jednej klatki.
void Renderer::RendererImpl::writeBindlessImage(uint32_t frameIndex, uint32_t index, VkImageView view, VkSampler sampler,
                                                VkImageLayout layout, uint32_t binding) {
    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = layout;
    imageInfo.imageView = view;
    imageInfo.sampler = sampler;

    const VkWriteDescriptorSet write = vk::imageWrite(binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo,
                                                     descriptorSets_[frameIndex], index);
    vkUpdateDescriptorSets(vulkanContext_->device(), 1, &write, 0, nullptr);
}

// Filtrowanie tekstur (dwuliniowe, trójliniowe, anizotropowe) - nowe samplery dla wszystkich tekstur.
void Renderer::RendererImpl::setTextureFilter(TextureFilter filter) {
    if (textureFilter_ == filter) return;
    textureFilter_ = filter;
    VkDevice device = vulkanContext_->device();
    // Nowe samplery od razu; stare używają jeszcze klatki w locie - trafiają do kolejki niszczenia, a deskryptory
    // każdej klatki podmieniamy, gdy ta klatka skończy (bez vkDeviceWaitIdle - bez zacięcia przy zmianie filtra).
    for (auto& [name, tex] : textures_) {
        VulkanSampler next(vulkanContext_, vk::createSampler(device, vulkanContext_->physicalDevice(), tex.mipLevels, filter, tex.addressMode));
        retireTexture(getTextureIndex(name), VulkanImage{}, std::move(tex.samplerOwner));
        tex.samplerOwner = std::move(next);
        tex.sampler = tex.samplerOwner.handle();
        queueDescriptorWrite(getTextureIndex(name), tex.imageView, tex.sampler);
    }
    // Wspólny sampler shaderów (globalSampler) należy do domyślnej tekstury, której nie ma w textures_.
    VulkanSampler shared(vulkanContext_, vk::createSampler(device, vulkanContext_->physicalDevice(), vk::kAllMipLevels, filter, AddressMode::Repeat));
    retireTexture(getTextureIndex("default"), VulkanImage{}, std::move(defaultTex_.samplerOwner));
    defaultTex_.samplerOwner = std::move(shared);
    defaultTex_.sampler = defaultTex_.samplerOwner.handle();
    queueDescriptorWrite(getTextureIndex("default"), defaultTex_.view, defaultTex_.sampler, vk::hostCopyLayout());
}

// Zasób tekstury do zniszczenia, gdy skończą wszystkie klatki, które mogły go używać.
void Renderer::RendererImpl::retireTexture(uint32_t descriptorIndex, VulkanImage&& image, VulkanSampler&& sampler) {
    // Najpierw miejsce w kolejce; dopiero potem przekazanie własności zasobu nadal używanego przez GPU.
    retiredTextures_.reserve(retiredTextures_.size() + 1);
    retiredTextures_.push_back({std::move(image), std::move(sampler), descriptorIndex,
        vk::ResourceRetirement::withDescriptors(vulkanContext_->graphicsTimeline().submittedValue(), kMaxFrames)});
}

// Podmiana elementu tablicy bindless: w secie każdej klatki osobno, na początku jej nagrywania (applyDescriptorWrites).
void Renderer::RendererImpl::queueDescriptorWrite(uint32_t index, VkImageView view, VkSampler sampler,
                                                  VkImageLayout layout) {
    for (auto& p : pendingDescriptorWrites_) {
        if (p.index == index) {   // nowsza podmiana tego samego elementu zastępuje starszą
            p.view = view;
            p.sampler = sampler;
            p.layout = layout;
            p.done.fill(false);
            return;
        }
    }
    pendingDescriptorWrites_.push_back({index, view, sampler, layout, {}});
}

// Podmieniamy wszystkie wolne sety, również gdy okno jest zminimalizowane.
// Każda generacja zasobu śledzi własne zaległe odwołania, więc częste podmiany
// tego samego indeksu nie resetują postępu zwalniania starszych generacji.
void Renderer::RendererImpl::applyDescriptorWrites() {
    if (pendingDescriptorWrites_.empty() && retiredTextures_.empty()) return;
    VkDevice device = vulkanContext_->device();
    const uint64_t completed = vulkanContext_->graphicsTimeline().completedValue();
    for (auto& p : pendingDescriptorWrites_) {
        for (uint32_t slot = 0; slot < kMaxFrames; ++slot) {
            if (p.done[slot] || timelineCounters_[slot] > completed) continue;
            VkDescriptorImageInfo imageInfo{};
            imageInfo.imageLayout = p.layout;
            imageInfo.imageView = p.view;
            imageInfo.sampler = p.sampler;
            const VkWriteDescriptorSet write = vk::imageWrite(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo,
                                                             descriptorSets_[slot], p.index);
            vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
            p.done[slot] = true;
            for (auto& retired : retiredTextures_) {
                if (retired.descriptorIndex == p.index) retired.retirement.descriptorReplaced(slot);
            }
        }
    }
    std::erase_if(pendingDescriptorWrites_, [](const PendingDescriptorWrite& p) {
        return std::all_of(p.done.begin(), p.done.end(), [](bool done) { return done; });
    });
    std::erase_if(retiredTextures_, [&](const RetiredTexture& r) {
        return r.retirement.ready(completed);
    });
}

// Numer bindless po uchwycie tekstury; 0 (biała domyślna), gdy uchwyt nieznany.
uint32_t Renderer::RendererImpl::getTextureIndex(TextureHandle handle) const {
    if (!handle.isValid()) {
        return 0;
    }
    if (handle.value < textureHandleToIndex_.size()) {
        return textureHandleToIndex_[handle.value];
    }
    return 0;
}

// Ustala, którym przebiegiem idzie paczka (G-Buffer, G-Buffer potokiem materiału, forward) i tłumaczy nazwy tekstur
// materiału na numery bindless. Wołane równolegle dla wielu paczek - nie zmienia wspólnego stanu.
void Renderer::RendererImpl::prepareRenderPacket(RenderPacket& packet) {
    packet.forwardOpaquePass = false;
    packet.gbufferMaterialPass = false;
    const bool wantsLayeredForward = packet.layerBlendEnabled();
    if (materialManager_) {
        if (const Material* materialData = materialManager_->get(packet.materialHandle)) {
            const std::string& shaderProgram = materialData->shaderProgram;
            const bool usesCustomOpaqueShader =
                !shaderProgram.empty() &&
                shaderProgram != "default" &&
                shaderProgram != "gbuffer" &&
                shaderProgram != "gbuffer_skinned";
            // Meszek / rozpraszanie / opalizacja / anizotropia (MaterialShaderParams::forwardShading) - pełny shader forward.
            if (packet.shaderParams.forwardShading && materialData->blendMode == BlendMode::Disabled &&
                !MaterialCompiler::writesGBuffer(shaderProgram)) {
                packet.forwardOpaquePass = true;
            } else if ((usesCustomOpaqueShader || wantsLayeredForward) && materialData->blendMode == BlendMode::Disabled) {
                // Własny shader piszący G-Buffer (teren) - przebieg G-Buffer; inny - przebieg forward.
                if (MaterialCompiler::writesGBuffer(shaderProgram)) {
                    packet.gbufferMaterialPass = true;
                } else {
                    packet.forwardOpaquePass = true;
                }
            }
        }
    }

    auto indexOr = [this](TextureHandle handle, uint32_t fallback) {
        return handle.isValid() ? getTextureIndex(handle) : fallback;
    };
    packet.diffuseTextureIndex = indexOr(packet.diffuseTextureHandle, defaultDiffuseIndex_);

    if (packet.normalTextureHandle.isValid()) {
        packet.normalTextureIndex = getTextureIndex(packet.normalTextureHandle);
    } else {
        packet.normalTextureIndex = defaultNormalIndex_;
        packet.bumpIntensity = 0.0f;
    }

    packet.metallicRoughnessTextureIndex = indexOr(packet.metallicRoughnessTextureHandle, defaultOrmIndex_);
    packet.occlusionTextureIndex = indexOr(packet.occlusionTextureHandle, defaultDiffuseIndex_);
    packet.emissiveTextureIndex = indexOr(packet.emissiveTextureHandle, defaultEmissiveIndex_);
    // Paralaksa tylko z mapą wysokości (bez niej shader pomija cały przebieg - głębokość 0).
    packet.heightTextureIndex = indexOr(packet.heightTextureHandle, defaultDiffuseIndex_);
    if (!packet.heightTextureHandle.isValid()) packet.parallaxDepth = 0.0f;

    packet.windTime = windTime_;
    packet.windStrength = windStrength_;
    // Indeksy tekstur terenu (packet.terrain) ustala resolveTerrainSurfaces - raz na teren, nie na paczkę.
    // Skrót materiału liczymy tutaj, bo ta funkcja biegnie równolegle na wątkach ekstrakcji - na jednym wątku
    // renderera zostaje potem tylko szukanie skrótu w mapie (assignMaterialRecords).
    packet.materialHash = materialBatchHash(packet);
}

// Indeksy bindless warstw i mapy wysokości terenu. Wywoływane na początku render(), na jednym wątku - paczki
// jednego terenu dzielą TerrainSurface, więc prepareRenderPacket (równolegle w wątkach) nie może jej zmieniać.
void Renderer::RendererImpl::resolveTerrainSurface(TerrainSurface& t) const {
    t.layerCount = std::min(t.layerCount, kMaxTerrainLayers);
    for (uint32_t i = 0; i < kMaxTerrainLayers; ++i) {
        t.layerTextureIndices[i] = defaultDiffuseIndex_;
        t.layerMaskIndices[i] = defaultMaskIndex_;
    }
    if (t.layerBlendEnabled) {
        for (uint32_t i = 0; i < t.layerCount; ++i) {
            if (t.layerTextureHandles[i].isValid()) t.layerTextureIndices[i] = getTextureIndex(t.layerTextureHandles[i]);
            if (i > 0 && t.layerMaskHandles[i].isValid()) t.layerMaskIndices[i] = getTextureIndex(t.layerMaskHandles[i]);
        }
    }
    t.heightmapTextureIndex = t.heightmapTextureHandle.isValid() ? getTextureIndex(t.heightmapTextureHandle) : 0;
}

// Numery tekstur warstw terenu - raz na teren (wspólny TerrainSurface wielu paczek), jeden wątek.
void Renderer::RendererImpl::resolveTerrainSurfaces(const RenderScene& scene) {
    const TerrainSurface* last = nullptr;   // kolejne paczki zwykle mają ten sam teren
    scene.forEachPacket([&](const RenderPacket& p) {
        if (!p.terrain || p.terrain.get() == last) return;
        last = p.terrain.get();
        resolveTerrainSurface(*p.terrain);
    });
}

// Rekordy materiałów: paczki o tym samym skrócie materiału dostają jeden rekord w buforze materiałów klatki,
// a jego numer (materialIndex) idzie potem w push constants. Kolejne paczki zwykle mają ten sam materiał co
// poprzednia (części jednego modelu, las z jednego modelu), więc najpierw porównujemy z ostatnim skrótem.
// Pełny bufor (ponad kMaxMaterialsPerFrame różnych materiałów) - kolejne dostają rekord 0 i ostrzeżenie w logu.
void Renderer::RendererImpl::assignMaterialRecords(RenderScene& scene) {
    auto* records = static_cast<GpuMaterialData*>(materialBuffers_[currentFrame_]->map());
    materialRecordIndex_.clear();
    materialsUsed_ = 0;
    uint64_t lastHash = 0;
    uint32_t lastIndex = 0;
    bool haveLast = false;
    scene.forEachList([&](std::vector<RenderPacket>& list) {
        for (RenderPacket& packet : list) {
            // Paczka spoza ekstrakcji (bez prepareRenderPacket) - skrót liczymy tu.
            if (packet.materialHash == 0) packet.materialHash = materialBatchHash(packet);
            if (haveLast && packet.materialHash == lastHash) {
                packet.materialIndex = lastIndex;
                continue;
            }
            auto [it, inserted] = materialRecordIndex_.try_emplace(packet.materialHash, 0u);
            if (inserted) {
                if (materialsUsed_ < kMaxMaterialsPerFrame && records) {
                    it->second = materialsUsed_;
                    records[materialsUsed_++] = makeGpuMaterial(packet);
                } else if (!materialOverflowWarned_) {
                    materialOverflowWarned_ = true;
                    LOG_WARN("Bufor materiałów pełny ({} różnych materiałów w klatce) - nadmiarowe dostają rekord 0",
                             kMaxMaterialsPerFrame);
                }
            }
            packet.materialIndex = it->second;
            lastHash = packet.materialHash;
            lastIndex = it->second;
            haveLast = true;
        }
    });
    Profiler::get().count("rekordy materiałów", static_cast<double>(materialsUsed_));
}

// Widok obrazu i sampler tekstury po nazwie (dla dodatków, które podpinają ją same).
bool Renderer::RendererImpl::getTextureInfo(const std::string& name, VkImageView& v, VkSampler& s) const {
    auto it = textures_.find(name);
    if (it == textures_.end()) return false;
    v = it->second.imageView;
    s = it->second.sampler;
    return v != VK_NULL_HANDLE && s != VK_NULL_HANDLE;
}

// To samo po uchwycie (uchwyt -> nazwa przez rejestr zasobów).
bool Renderer::RendererImpl::getTextureInfo(TextureHandle handle, VkImageView& v, VkSampler& s) const {
    if (!handle.isValid() || !assetRegistry_) {
        return false;
    }

    const auto name = assetRegistry_->textureName(handle);
    if (!name.has_value()) {
        return false;
    }

    return getTextureInfo(*name, v, s);
}

// Tekstura 1x1 w jednym kolorze (domyślne: biała, płaska normalna, ORM, czarna). Piksel trafia do obrazu
// z CPU (hostImageCopy, Vulkan 1.4) - bez bufora pośredniego i bez bufora poleceń.
Renderer::RendererImpl::SolidTexture Renderer::RendererImpl::createSolidTexture(const uint8_t rgba[4], VkSampler sampler) {
    VkDevice device = vulkanContext_->device();
    SolidTexture t;
    t.samplerOwner = VulkanSampler(vulkanContext_, sampler);
    t.image = VulkanImage::create2D(vulkanContext_, 1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_HOST_TRANSFER_BIT);
    vk::hostTransitionToCopyLayout(device, t.image.handle());
    vk::hostCopyToImage(device, t.image.handle(), rgba, 1, 1);
    t.view = t.image.createView(VK_IMAGE_ASPECT_COLOR_BIT);
    t.sampler = sampler;
    return t;
}

void Renderer::RendererImpl::destroySolidTexture(SolidTexture& t) {
    t = {};
}

// Tekstury 1x1 używane, gdy materiał nie ma swojej: biała (kolor), płaska normalna, ORM (bez zasłonięcia, szorstka,
// niemetaliczna), czarna.
void Renderer::RendererImpl::createDefaultTextures() {
    // ENGINE_ANISOTROPY=1|2|4|8|16 - porównanie kosztu i ostrości tekstur widzianych z ukosa.
    if (const auto level = env::integer("ENGINE_ANISOTROPY")) {
        textureFilter_ = *level >= 16 ? TextureFilter::Anisotropic16x : *level >= 8 ? TextureFilter::Anisotropic8x
                       : *level >= 4  ? TextureFilter::Anisotropic4x  : *level >= 2 ? TextureFilter::Anisotropic2x
                                                                                   : TextureFilter::Trilinear;
    }
    VkDevice device = vulkanContext_->device();
    const uint8_t white[4] = {255, 255, 255, 255};
    const uint8_t flatNormal[4] = {128, 128, 255, 255};   // normalna (0,0,1) w przestrzeni stycznej
    // R=occlusion 1, G=roughness 1, B=metallic 1: shader mnoży kanał przez Material::roughnessFactor/metallicFactor
    // (jak glTF), więc bez tekstury ORM liczą się same współczynniki. Dawniej B=0 - metallicFactor bez tekstury nic
    // nie dawał i chrom czy złoto z samych liczb wyglądały jak plastik.
    const uint8_t orm[4] = {255, 255, 255, 255};
    const uint8_t black[4] = {0, 0, 0, 0};
    // Sampler elementu 0 czyta w shaderach WSZYSTKIE tekstury tablicy bindless (globalSampler w bindless.slang), więc nie
    // może być ograniczony do jedynego poziomu tej tekstury 1x1 - daleki teren i liście migotałyby bez mipmap.
    defaultTex_ = createSolidTexture(white, vk::createSampler(device, vulkanContext_->physicalDevice(), vk::kAllMipLevels,
                                                              textureFilter_, AddressMode::Repeat));
    defaultNormalTex_ = createSolidTexture(flatNormal, vk::createClampSampler(device));
    defaultOrmTex_ = createSolidTexture(orm, vk::createClampSampler(device));
    defaultBlackTex_ = createSolidTexture(black, vk::createClampSampler(device));

    const VkImageLayout layout = vk::hostCopyLayout();
    registerTextureInBindless("default", defaultTex_.view, defaultTex_.sampler, layout);
    registerTextureInBindless("default_normal", defaultNormalTex_.view, defaultNormalTex_.sampler, layout);
    registerTextureInBindless("default_orm", defaultOrmTex_.view, defaultOrmTex_.sampler, layout);
    registerTextureInBindless("default_black", defaultBlackTex_.view, defaultBlackTex_.sampler, layout);
    // Shadery znają te numery na pamięć (sampleOrSolid w shared/frame/bindless.slang) i nie czytają takich tekstur wcale.
    if (getTextureIndex("default") != 0 || getTextureIndex("default_normal") != 1 || getTextureIndex("default_orm") != 2 ||
        getTextureIndex("default_black") != 3) {
        throw std::runtime_error("tekstury domyślne muszą być pierwszymi czterema w tablicy bindless");
    }
}

} // namespace engine3d
