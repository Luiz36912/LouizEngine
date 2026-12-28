#pragma once
#include "vk_common.h"

#include <atomic>
#include <string>

namespace eng::rhi::vk {

// Instância, superfície, GPU escolhida, dispositivo lógico e fila.
class Context {
public:
    Context(const NativeWindow& window, bool validation);
    ~Context();
    Context(const Context&) = delete;
    Context& operator=(const Context&) = delete;

    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE; // gráficos + apresentação
    uint32_t queueFamily = 0;
    bool packedTextures = false; // lê BC7
    bool screenValues = false;   // VK_KHR_swapchain_mutable_format: a tela também aceita os números da imagem
    std::atomic<uint32_t> validationErrors{0};

    // Como check(), para o que espera ou envia trabalho: se a placa parou, explica o que o driver informou.
    void checkWork(VkResult result, const char* call) const;

private:
    void createInstance(bool validation);
    void selectGpu();
    void createDevice();
    std::string faultReport() const;

    VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
    bool faultReports_ = false; // VK_EXT_device_fault
};

} // namespace eng::rhi::vk
