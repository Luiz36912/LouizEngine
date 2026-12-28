#pragma once
#include "vk_memory.h"

#include <engine/rhi/device.h>

#include <vector>

namespace eng::rhi::vk {

inline constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
VkFormat toVulkan(Format format, VkFormat screen);

struct Texture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView sampled = VK_NULL_HANDLE;  // todas as camadas
    std::vector<VkImageView> attachments; // uma por camada, só em destinos de desenho
    VkExtent2D extent{};
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_NONE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = VK_PIPELINE_STAGE_2_NONE; // último uso, para sincronizar
    VkAccessFlags2 access = VK_ACCESS_2_NONE;
};

// Todas as texturas num único conjunto de descritores, indexado pelo shader:
//   binding 0: texturas; amostradores 1: sombras, 2: cor repetida, 3: cor sem repetir.
class TextureTable {
public:
    explicit TextureTable(const Context& context);
    ~TextureTable();
    TextureTable(const TextureTable&) = delete;
    TextureTable& operator=(const TextureTable&) = delete;

    TextureHandle createDepthTarget(Extent2D size, uint32_t layers, uint32_t samples);
    TextureHandle createColorTarget(Extent2D size, VkFormat format, uint32_t samples);
    TextureHandle createColor(Extent2D size, uint32_t mips, bool srgb); // conteúdo indefinido
    TextureHandle createPacked(Extent2D size, uint32_t mips);           // idem
    void destroy(TextureHandle handle); // a GPU não pode mais estar usando
    Texture& get(TextureHandle handle) { return textures_.at(handle.id); }

    VkDescriptorSetLayout layout() const { return layout_; }
    VkDescriptorSet set() const { return set_; }

private:
    TextureHandle create(const VkImageCreateInfo& info, VkImageAspectFlags aspect);
    void addAttachments(TextureHandle handle, VkFormat format, uint32_t layers);
    void release(const Texture& texture);

    const Context& context_;
    VkSampler shadowSampler_ = VK_NULL_HANDLE;
    VkSampler colorSampler_ = VK_NULL_HANDLE;
    VkSampler clampSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
    std::vector<Texture> textures_{1}; // posição 0 = inválida
    std::vector<uint32_t> free_;
};

} // namespace eng::rhi::vk
