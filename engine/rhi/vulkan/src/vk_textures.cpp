#include "vk_textures.h"

#include <array>
#include <stdexcept>

namespace eng::rhi::vk {
namespace {

constexpr uint32_t kMaxTextures = 1024;

VkImageView createView(const Context& context, VkImage image, VkFormat format, VkImageViewType type,
                       const VkImageSubresourceRange& range) {
    VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    info.image = image;
    info.viewType = type;
    info.format = format;
    info.subresourceRange = range;
    VkImageView view = VK_NULL_HANDLE;
    check(vkCreateImageView(context.device, &info, nullptr, &view), "vkCreateImageView");
    return view;
}

VkImageCreateInfo pictureInfo(Extent2D size, uint32_t mips, VkFormat format) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = mips;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return info;
}

} // namespace

VkFormat toVulkan(Format format, VkFormat screen) {
    switch (format) {
    case Format::Screen: return screen;
    case Format::ScreenValues: return screen == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
    case Format::Hdr: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::Mask: return VK_FORMAT_R8_UNORM;
    }
    return screen;
}

TextureTable::TextureTable(const Context& context) : context_(context) {
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.compareEnable = VK_TRUE;
    sampler.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL; // iluminado se não estiver atrás do mapa
    check(vkCreateSampler(context_.device, &sampler, nullptr, &shadowSampler_), "vkCreateSampler");

    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.anisotropyEnable = VK_TRUE;
    sampler.maxAnisotropy = 8; // o Vulkan garante pelo menos 16
    sampler.compareEnable = VK_FALSE;
    check(vkCreateSampler(context_.device, &sampler, nullptr, &colorSampler_), "vkCreateSampler");

    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.anisotropyEnable = VK_FALSE;
    check(vkCreateSampler(context_.device, &sampler, nullptr, &clampSampler_), "vkCreateSampler");

    std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kMaxTextures, VK_SHADER_STAGE_ALL_GRAPHICS, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_ALL_GRAPHICS, &shadowSampler_};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_ALL_GRAPHICS, &colorSampler_};
    bindings[3] = {3, VK_DESCRIPTOR_TYPE_SAMPLER, 1, VK_SHADER_STAGE_ALL_GRAPHICS, &clampSampler_};
    constexpr std::array<VkDescriptorBindingFlags, 4> bindingFlags{
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT, 0, 0, 0};

    VkDescriptorSetLayoutBindingFlagsCreateInfo flags{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    flags.bindingCount = static_cast<uint32_t>(bindingFlags.size());
    flags.pBindingFlags = bindingFlags.data();
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.pNext = &flags;
    layout.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layout.bindingCount = static_cast<uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    check(vkCreateDescriptorSetLayout(context_.device, &layout, nullptr, &layout_), "vkCreateDescriptorSetLayout");

    constexpr std::array<VkDescriptorPoolSize, 2> sizes{
        {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kMaxTextures}, {VK_DESCRIPTOR_TYPE_SAMPLER, 3}}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    pool.maxSets = 1;
    pool.poolSizeCount = static_cast<uint32_t>(sizes.size());
    pool.pPoolSizes = sizes.data();
    check(vkCreateDescriptorPool(context_.device, &pool, nullptr, &pool_), "vkCreateDescriptorPool");

    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = pool_;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &layout_;
    check(vkAllocateDescriptorSets(context_.device, &allocate, &set_), "vkAllocateDescriptorSets");
}

TextureTable::~TextureTable() {
    for (const Texture& texture : textures_) release(texture);
    vkDestroyDescriptorPool(context_.device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device, layout_, nullptr);
    vkDestroySampler(context_.device, shadowSampler_, nullptr);
    vkDestroySampler(context_.device, colorSampler_, nullptr);
    vkDestroySampler(context_.device, clampSampler_, nullptr);
}

TextureHandle TextureTable::createDepthTarget(Extent2D size, uint32_t layers, uint32_t samples) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.format = kDepthFormat;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = layers;
    info.samples = static_cast<VkSampleCountFlagBits>(samples);
    info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const TextureHandle handle = create(info, VK_IMAGE_ASPECT_DEPTH_BIT);
    addAttachments(handle, kDepthFormat, layers);
    return handle;
}

TextureHandle TextureTable::createColorTarget(Extent2D size, VkFormat format, uint32_t samples) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.format = format;
    info.extent = {size.width, size.height, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = static_cast<VkSampleCountFlagBits>(samples);
    info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const TextureHandle handle = create(info, VK_IMAGE_ASPECT_COLOR_BIT);
    addAttachments(handle, format, 1);
    return handle;
}

void TextureTable::addAttachments(TextureHandle handle, VkFormat format, uint32_t layers) {
    Texture& texture = get(handle);
    for (uint32_t layer = 0; layer < layers; ++layer)
        texture.attachments.push_back(createView(context_, texture.image, format, VK_IMAGE_VIEW_TYPE_2D,
                                                 {texture.aspect, 0, 1, layer, 1}));
}

TextureHandle TextureTable::createColor(Extent2D size, uint32_t mips, bool srgb) {
    VkImageCreateInfo info = pictureInfo(size, mips, srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM);
    info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // cada versão reduzida vem da anterior
    return create(info, VK_IMAGE_ASPECT_COLOR_BIT);
}

TextureHandle TextureTable::createPacked(Extent2D size, uint32_t mips) {
    return create(pictureInfo(size, mips, VK_FORMAT_BC7_SRGB_BLOCK), VK_IMAGE_ASPECT_COLOR_BIT);
}

TextureHandle TextureTable::create(const VkImageCreateInfo& description, VkImageAspectFlags aspect) {
    if (free_.empty()) {
        if (textures_.size() == kMaxTextures) throw std::runtime_error("limite de texturas atingido");
        free_.push_back(static_cast<uint32_t>(textures_.size()));
        textures_.emplace_back();
    }
    const TextureHandle handle{free_.back()};
    free_.pop_back();
    Texture& texture = textures_[handle.id];
    texture.extent = {description.extent.width, description.extent.height};
    texture.aspect = aspect;

    VkImageCreateInfo info = description;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateImage(context_.device, &info, nullptr, &texture.image), "vkCreateImage");

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(context_.device, texture.image, &requirements);
    texture.memory = allocateMemory(context_, requirements, MemoryKind::Gpu, false);
    check(vkBindImageMemory(context_.device, texture.image, texture.memory, 0), "vkBindImageMemory");

    if (info.samples != VK_SAMPLE_COUNT_1_BIT) return handle; // fora da tabela dos shaders

    // Sempre como lista de camadas, para o shader usar uma declaração só.
    texture.sampled = createView(context_, texture.image, info.format, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
                                 {aspect, 0, info.mipLevels, 0, info.arrayLayers});

    const VkDescriptorImageInfo image{VK_NULL_HANDLE, texture.sampled, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = set_;
    write.dstBinding = 0;
    write.dstArrayElement = handle.id;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(context_.device, 1, &write, 0, nullptr);
    return handle;
}

void TextureTable::destroy(TextureHandle handle) {
    release(get(handle));
    get(handle) = {};
    free_.push_back(handle.id);
}

void TextureTable::release(const Texture& texture) {
    for (const VkImageView view : texture.attachments) vkDestroyImageView(context_.device, view, nullptr);
    vkDestroyImageView(context_.device, texture.sampled, nullptr);
    vkDestroyImage(context_.device, texture.image, nullptr);
    vkFreeMemory(context_.device, texture.memory, nullptr);
}

} // namespace eng::rhi::vk
