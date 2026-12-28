#pragma once
#include "vk_context.h"

#include <vector>

namespace eng::rhi::vk {

// Imagens que se alternam na tela.
class Swapchain {
public:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkImageView values = VK_NULL_HANDLE; // a mesma imagem, sem a conversão de luz; só com Context::screenValues
        VkSemaphore rendered = VK_NULL_HANDLE; // sinaliza que pode ser apresentada
    };

    Swapchain(Context& context, bool vsync);
    ~Swapchain();
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    void setVsync(bool on); // vale a partir do próximo recreate()

    // Refaz as imagens no tamanho da janela. Devolve false se ela está minimizada.
    bool recreate(Extent2D size);

    VkSwapchainKHR handle() const { return handle_; }
    VkFormat format() const { return format_.format; }
    VkExtent2D extent() const { return extent_; }
    const Image& image(uint32_t index) const { return images_[index]; }

private:
    void destroyImages();

    Context& context_;
    VkSurfaceFormatKHR format_{};
    VkPresentModeKHR presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainKHR handle_ = VK_NULL_HANDLE;
    VkExtent2D extent_{};
    std::vector<Image> images_;
};

} // namespace eng::rhi::vk
