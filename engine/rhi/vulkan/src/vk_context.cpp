#include "vk_context.h"

#include <engine/core/log.h>

#include <atomic>
#include <cstring>
#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace eng::rhi::vk {
namespace {

constexpr const char* kValidationLayer = "VK_LAYER_KHRONOS_validation";

VKAPI_ATTR VkBool32 VKAPI_CALL onValidationMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                   VkDebugUtilsMessageTypeFlagsEXT,
                                                   const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        static_cast<std::atomic<uint32_t>*>(user)->fetch_add(1, std::memory_order_relaxed);
        log::error("[vulkan] {}", data->pMessage);
    } else {
        log::warn("[vulkan] {}", data->pMessage);
    }
    return VK_FALSE;
}

bool validationAvailable() {
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, nullptr);
    std::vector<VkLayerProperties> layers(count);
    vkEnumerateInstanceLayerProperties(&count, layers.data());
    for (const auto& layer : layers)
        if (std::strcmp(layer.layerName, kValidationLayer) == 0) return true;
    return false;
}

bool hasExtension(VkPhysicalDevice gpu, const char* name) {
    uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> extensions(count);
    vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, extensions.data());
    for (const auto& extension : extensions)
        if (std::strcmp(extension.extensionName, name) == 0) return true;
    return false;
}

std::optional<uint32_t> findQueueFamily(VkPhysicalDevice gpu, VkSurfaceKHR surface) {
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
    for (uint32_t i = 0; i < count; ++i) {
        VkBool32 present = VK_FALSE;
        check(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present), "vkGetPhysicalDeviceSurfaceSupportKHR");
        if (present && (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) return i;
    }
    return std::nullopt;
}

// Recursos exigidos da GPU; usado tanto para consultar quanto para habilitar.
struct Features {
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceFeatures2 root{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};

    Features() {
        v12.pNext = &v13;
        v11.pNext = &v12;
        root.pNext = &v11;
    }
    Features(const Features&) = delete;
    Features& operator=(const Features&) = delete;

    bool supported() {
        bool all = true;
        forEachRequired([&](VkBool32& feature) { all = all && feature; });
        return all;
    }
    void enableRequired() {
        forEachRequired([](VkBool32& feature) { feature = VK_TRUE; });
    }

private:
    template <class F>
    void forEachRequired(F&& apply) {
        apply(v13.dynamicRendering);
        apply(v13.synchronization2);
        apply(v12.bufferDeviceAddress); // ponteiros nos shaders
        apply(v12.runtimeDescriptorArray); // texturas por índice
        apply(v12.descriptorBindingPartiallyBound);
        apply(v12.descriptorBindingSampledImageUpdateAfterBind);
        apply(v12.shaderSampledImageArrayNonUniformIndexing); // textura por instância
        apply(v11.shaderDrawParameters); // SV_VertexID e SV_InstanceID
        apply(root.features.depthClamp);
        apply(root.features.samplerAnisotropy);
        apply(root.features.shaderClipDistance); // várias vistas na mesma imagem
    }
};

const char* addressKind(VkDeviceFaultAddressTypeEXT type) {
    switch (type) {
    case VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT: return "leitura inválida";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT: return "escrita inválida";
    case VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT: return "execução inválida";
    default: return "instrução";
    }
}

int typeScore(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 2;
    default: return 1;
    }
}

} // namespace

Context::Context(const NativeWindow& window, bool validation) {
    createInstance(validation);
    surface = createSurface(instance, window);
    selectGpu();
    createDevice();
}

Context::~Context() {
    vkDestroyDevice(device, nullptr);
    vkDestroySurfaceKHR(instance, surface, nullptr);
    if (messenger_) {
        const auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        destroy(instance, messenger_, nullptr);
    }
    vkDestroyInstance(instance, nullptr);
}

void Context::createInstance(bool validation) {
    if (validation && !validationAvailable()) {
        log::warn("Validação do Vulkan pedida, mas não instalada; seguindo sem ela");
        validation = false;
    }

    std::vector<const char*> extensions = surfaceExtensions();
    if (validation) extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pEngineName = "Louiz Engine";
    app.apiVersion = VK_API_VERSION_1_3;

    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    info.enabledLayerCount = validation ? 1u : 0u;
    info.ppEnabledLayerNames = &kValidationLayer;
    check(vkCreateInstance(&info, nullptr, &instance), "vkCreateInstance");

    if (validation) {
        VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        debug.messageSeverity =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        debug.messageType =
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        debug.pfnUserCallback = onValidationMessage;
        debug.pUserData = &validationErrors;
        const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        check(create(instance, &debug, nullptr, &messenger_), "vkCreateDebugUtilsMessengerEXT");
        log::info("Validação do Vulkan ativa");
    }
}

void Context::selectGpu() {
    uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
    std::vector<VkPhysicalDevice> gpus(count);
    check(vkEnumeratePhysicalDevices(instance, &count, gpus.data()), "vkEnumeratePhysicalDevices");

    int bestScore = 0;
    VkPhysicalDeviceProperties best{};
    for (VkPhysicalDevice candidate : gpus) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        if (properties.apiVersion < VK_API_VERSION_1_3 || !hasExtension(candidate, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;

        Features features;
        vkGetPhysicalDeviceFeatures2(candidate, &features.root);
        const auto family = findQueueFamily(candidate, surface);
        if (!features.supported() || !family) continue;

        const int score = typeScore(properties.deviceType);
        if (score > bestScore) {
            bestScore = score;
            best = properties;
            gpu = candidate;
            queueFamily = *family;
        }
    }
    if (!gpu) throw std::runtime_error("nenhuma GPU compatível com Vulkan 1.3 encontrada");
    log::info("GPU: {} (Vulkan {}.{})", best.deviceName, VK_API_VERSION_MAJOR(best.apiVersion),
              VK_API_VERSION_MINOR(best.apiVersion));
}

void Context::createDevice() {
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queueInfo.queueFamilyIndex = queueFamily;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;

    Features features;
    features.enableRequired();
    VkPhysicalDeviceFeatures offered{};
    vkGetPhysicalDeviceFeatures(gpu, &offered);
    packedTextures = offered.textureCompressionBC; // opcional: sem isto, as texturas ocupam mais
    features.root.features.textureCompressionBC = offered.textureCompressionBC;
    std::vector<const char*> extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    screenValues = hasExtension(gpu, VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME); // opcional: sem isto, as misturas da tela são só em luz
    if (screenValues) extensions.push_back(VK_KHR_SWAPCHAIN_MUTABLE_FORMAT_EXTENSION_NAME);
    VkPhysicalDeviceFaultFeaturesEXT fault{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    if (hasExtension(gpu, VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &fault;
        vkGetPhysicalDeviceFeatures2(gpu, &query);
        faultReports_ = fault.deviceFault;
    }
    if (faultReports_) { // opcional: só explica uma falha
        extensions.push_back(VK_EXT_DEVICE_FAULT_EXTENSION_NAME);
        fault.deviceFaultVendorBinary = VK_FALSE;
        fault.pNext = features.root.pNext;
        features.root.pNext = &fault;
    }

    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    info.pNext = &features.root;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queueInfo;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    check(vkCreateDevice(gpu, &info, nullptr, &device), "vkCreateDevice");
    vkGetDeviceQueue(device, queueFamily, 0, &queue);
}

void Context::checkWork(VkResult result, const char* call) const {
    if (result != VK_ERROR_DEVICE_LOST) return check(result, call);
    throw std::runtime_error(std::format("a placa de vídeo parou e o driver a reiniciou ({}). O driver informou: {}", call, faultReport()));
}

std::string Context::faultReport() const {
    const std::string nothing = "nada";
    if (!faultReports_) return nothing;
    const auto read = reinterpret_cast<PFN_vkGetDeviceFaultInfoEXT>(vkGetDeviceProcAddr(device, "vkGetDeviceFaultInfoEXT"));
    VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    if (!read || read(device, &counts, nullptr) != VK_SUCCESS) return nothing;
    counts.vendorBinarySize = 0;
    std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
    std::vector<VkDeviceFaultVendorInfoEXT> vendor(counts.vendorInfoCount);
    VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    info.pAddressInfos = addresses.data();
    info.pVendorInfos = vendor.data();
    if (read(device, &counts, &info) < 0) return nothing;

    std::string text = info.description;
    for (const VkDeviceFaultAddressInfoEXT& address : addresses)
        text += std::format("; {} em {:#x}", addressKind(address.addressType), address.reportedAddress);
    for (const VkDeviceFaultVendorInfoEXT& detail : vendor)
        text += std::format("; {} ({:#x}, {:#x})", detail.description, detail.vendorFaultCode, detail.vendorFaultData);
    return text.empty() ? nothing : text;
}

} // namespace eng::rhi::vk
