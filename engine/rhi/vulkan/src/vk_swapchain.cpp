#include "vk_swapchain.h"

#include "vk_textures.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace eng::rhi::vk {
namespace {

VkSurfaceFormatKHR chooseFormat(const Context& context) {
    uint32_t count = 0;
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu, context.surface, &count, nullptr),
          "vkGetPhysicalDeviceSurfaceFormatsKHR");
    std::vector<VkSurfaceFormatKHR> formats(count);
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(context.gpu, context.surface, &count, formats.data()),
          "vkGetPhysicalDeviceSurfaceFormatsKHR");
    for (const auto& format : formats) {
        const bool srgb = format.format == VK_FORMAT_B8G8R8A8_SRGB || format.format == VK_FORMAT_R8G8B8A8_SRGB;
        if (srgb && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return format;
    }
    throw std::runtime_error("a tela não oferece formato sRGB de 8 bits");
}

VkPresentModeKHR choosePresentMode(const Context& context, bool vsync) {
    if (vsync) return VK_PRESENT_MODE_FIFO_KHR; // sempre disponível
    uint32_t count = 0;
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(context.gpu, context.surface, &count, nullptr),
          "vkGetPhysicalDeviceSurfacePresentModesKHR");
    std::vector<VkPresentModeKHR> modes(count);
    check(vkGetPhysicalDeviceSurfacePresentModesKHR(context.gpu, context.surface, &count, modes.data()),
          "vkGetPhysicalDeviceSurfacePresentModesKHR");
    for (const auto wanted : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR})
        if (std::ranges::find(modes, wanted) != modes.end()) return wanted;
    return VK_PRESENT_MODE_FIFO_KHR;
}

} // namespace

Swapchain::Swapchain(Context& context, bool vsync)
    : context_(context), format_(chooseFormat(context)), presentMode_(choosePresentMode(context, vsync)) {}

Swapchain::~Swapchain() {
    destroyImages();
    vkDestroySwapchainKHR(context_.device, handle_, nullptr);
}

void Swapchain::setVsync(bool on) { presentMode_ = choosePresentMode(context_, on); }

bool Swapchain::recreate(Extent2D size) {
    VkSurfaceCapabilitiesKHR caps{};
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.gpu, context_.surface, &caps),
          "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) { // o sistema deixa a escolha para nós
        extent.width = std::clamp(size.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(size.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (extent.width == 0 || extent.height == 0) return false;

    context_.checkWork(vkDeviceWaitIdle(context_.device), "vkDeviceWaitIdle");
    destroyImages();

    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount != 0) count = std::min(count, caps.maxImageCount);

    const VkSwapchainKHR old = handle_;
    VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = context_.surface;
    info.minImageCount = count;
    info.imageFormat = format_.format;
    info.imageColorSpace = format_.colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = presentMode_;
    info.clipped = VK_TRUE;
    info.oldSwapchain = old;
    const std::array formats{format_.format, toVulkan(Format::ScreenValues, format_.format)};
    VkImageFormatListCreateInfo list{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
    list.viewFormatCount = static_cast<uint32_t>(formats.size());
    list.pViewFormats = formats.data();
    if (context_.screenValues) {
        info.flags = VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
        info.pNext = &list;
    }
    VkSwapchainKHR created = VK_NULL_HANDLE;
    check(vkCreateSwapchainKHR(context_.device, &info, nullptr, &created), "vkCreateSwapchainKHR");
    vkDestroySwapchainKHR(context_.device, old, nullptr);
    handle_ = created;
    extent_ = extent;

    check(vkGetSwapchainImagesKHR(context_.device, handle_, &count, nullptr), "vkGetSwapchainImagesKHR");
    std::vector<VkImage> handles(count);
    check(vkGetSwapchainImagesKHR(context_.device, handle_, &count, handles.data()), "vkGetSwapchainImagesKHR");

    images_.resize(count);
    for (uint32_t i = 0; i < count; ++i) {
        images_[i].image = handles[i];

        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = handles[i];
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = format_.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        check(vkCreateImageView(context_.device, &view, nullptr, &images_[i].view), "vkCreateImageView");
        view.format = formats[1];
        if (context_.screenValues) check(vkCreateImageView(context_.device, &view, nullptr, &images_[i].values), "vkCreateImageView");

        const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        check(vkCreateSemaphore(context_.device, &semaphore, nullptr, &images_[i].rendered), "vkCreateSemaphore");
    }
    return true;
}

void Swapchain::destroyImages() {
    for (const Image& image : images_) {
        vkDestroySemaphore(context_.device, image.rendered, nullptr);
        vkDestroyImageView(context_.device, image.view, nullptr);
        vkDestroyImageView(context_.device, image.values, nullptr);
    }
    images_.clear();
}

} // namespace eng::rhi::vk
