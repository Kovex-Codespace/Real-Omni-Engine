#include "roe_vulkan_backend.h"

#include <vulkan/vulkan.h>

#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace roe {

struct VulkanBackend::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkBuffer readback_buffer = VK_NULL_HANDLE;
    VkDeviceMemory readback_memory = VK_NULL_HANDLE;
    std::uint32_t width = 0, height = 0;
    bool initialized = false, has_clear = false;
    VkImageLayout image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    char device_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE]{};

    std::uint32_t FindMemoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const noexcept {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &properties);
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & flags) == flags) return i;
        return UINT32_MAX;
    }

    bool Submit(void (*record)(VkCommandBuffer, void*), void* context) noexcept {
        VkCommandBufferAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocation.commandPool = command_pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        VkCommandBuffer command = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(device, &allocation, &command) != VK_SUCCESS) return false;

        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        bool success = vkBeginCommandBuffer(command, &begin) == VK_SUCCESS;
        if (success) {
            record(command, context);
            success = vkEndCommandBuffer(command) == VK_SUCCESS;
        }
        if (success) {
            VkSubmitInfo submit{};
            submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &command;
            success = vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS;
            if (success) success = vkQueueWaitIdle(queue) == VK_SUCCESS;
        }
        vkFreeCommandBuffers(device, command_pool, 1, &command);
        return success;
    }

    void DestroyTarget() noexcept {
        if (device != VK_NULL_HANDLE) {
            if (readback_buffer) vkDestroyBuffer(device, readback_buffer, nullptr);
            if (readback_memory) vkFreeMemory(device, readback_memory, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (image_memory) vkFreeMemory(device, image_memory, nullptr);
        }
        readback_buffer = VK_NULL_HANDLE; readback_memory = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE; image_memory = VK_NULL_HANDLE;
        width = height = 0; has_clear = false; image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    void Destroy() noexcept {
        DestroyTarget();
        if (device && command_pool) vkDestroyCommandPool(device, command_pool, nullptr);
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE; physical_device = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE; queue = VK_NULL_HANDLE; command_pool = VK_NULL_HANDLE;
        initialized = false; device_name[0] = '\0';
    }
};

namespace {
bool valid_color(float value) noexcept {
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}
struct ClearContext { VkImage image; VkImageLayout old_layout; VkClearColorValue color; };
void record_clear(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<ClearContext*>(opaque);
    VkImageSubresourceRange range{};
    range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    range.levelCount = 1;
    range.layerCount = 1;

    VkImageMemoryBarrier to_clear{};
    to_clear.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    to_clear.srcAccessMask = c.old_layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_TRANSFER_READ_BIT;
    to_clear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_clear.oldLayout = c.old_layout;
    to_clear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_clear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_clear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_clear.image = c.image;
    to_clear.subresourceRange = range;
    const VkPipelineStageFlags source_stage =
        c.old_layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT;
    vkCmdPipelineBarrier(command, source_stage, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &to_clear);
    vkCmdClearColorImage(command, c.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c.color, 1, &range);

    VkImageMemoryBarrier to_read{};
    to_read.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    to_read.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_read.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to_read.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_read.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to_read.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_read.image = c.image;
    to_read.subresourceRange = range;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &to_read);
}
struct CopyContext { VkImage image; VkBuffer buffer; std::uint32_t width, height; };
void record_copy(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<CopyContext*>(opaque);
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {c.width, c.height, 1};
    vkCmdCopyImageToBuffer(command, c.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.buffer, 1, &region);

    VkBufferMemoryBarrier to_host{};
    to_host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    to_host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_host.buffer = c.buffer;
    to_host.offset = 0;
    to_host.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 1, &to_host, 0, nullptr);
}
}

VulkanBackend::~VulkanBackend() { Shutdown(); }

bool VulkanBackend::Initialize() noexcept {
    if (IsInitialized()) return true;
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    auto& s = *impl_;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Real Omni Engine";
    app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.pEngineName = "Real Omni Engine";
    app.engineVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app;
    if (vkCreateInstance(&instance_info, nullptr, &s.instance) != VK_SUCCESS) { s.Destroy(); return false; }

    std::uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(s.instance, &count, nullptr) != VK_SUCCESS || count == 0) {
        s.Destroy(); return false;
    }
    VkPhysicalDevice* devices = new (std::nothrow) VkPhysicalDevice[count];
    if (!devices) { s.Destroy(); return false; }
    if (vkEnumeratePhysicalDevices(s.instance, &count, devices) != VK_SUCCESS) {
        delete[] devices; s.Destroy(); return false;
    }
    for (std::uint32_t d = 0; d < count && !s.physical_device; ++d) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(devices[d], &properties);
        if (VK_VERSION_MAJOR(properties.apiVersion) < 1 ||
            (VK_VERSION_MAJOR(properties.apiVersion) == 1 && VK_VERSION_MINOR(properties.apiVersion) < 2)) continue;
        std::uint32_t family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, nullptr);
        VkQueueFamilyProperties* families = new (std::nothrow) VkQueueFamilyProperties[family_count];
        if (!families) continue;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &family_count, families);
        for (std::uint32_t f = 0; f < family_count; ++f) {
            if (families[f].queueCount && (families[f].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                s.physical_device = devices[d]; s.queue_family = f;
                std::strncpy(s.device_name, properties.deviceName, sizeof(s.device_name) - 1);
                break;
            }
        }
        delete[] families;
    }
    delete[] devices;
    if (!s.physical_device) { s.Destroy(); return false; }

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = s.queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info{};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    if (vkCreateDevice(s.physical_device, &device_info, nullptr, &s.device) != VK_SUCCESS) {
        s.Destroy(); return false;
    }
    vkGetDeviceQueue(s.device, s.queue_family, 0, &s.queue);
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.queueFamilyIndex = s.queue_family;
    pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(s.device, &pool_info, nullptr, &s.command_pool) != VK_SUCCESS) {
        s.Destroy(); return false;
    }
    s.initialized = true;
    return true;
}

void VulkanBackend::Shutdown() noexcept {
    if (impl_) { impl_->Destroy(); delete impl_; impl_ = nullptr; }
}
bool VulkanBackend::IsInitialized() const noexcept { return impl_ && impl_->initialized; }
const char* VulkanBackend::DeviceName() const noexcept { return IsInitialized() ? impl_->device_name : ""; }

bool VulkanBackend::CreateOffscreenTarget(std::uint32_t width, std::uint32_t height) noexcept {
    if (!IsInitialized() || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > std::numeric_limits<std::size_t>::max() / 4) return false;
    auto& s = *impl_;
    s.DestroyTarget();

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent = {width, height, 1};
    image_info.mipLevels = 1; image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(s.device, &image_info, nullptr, &s.image) != VK_SUCCESS) { s.DestroyTarget(); return false; }

    VkMemoryRequirements image_req{};
    vkGetImageMemoryRequirements(s.device, s.image, &image_req);
    std::uint32_t memory_type = s.FindMemoryType(image_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == UINT32_MAX) memory_type = s.FindMemoryType(image_req.memoryTypeBits, 0);
    if (memory_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo image_alloc{};
    image_alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    image_alloc.allocationSize = image_req.size;
    image_alloc.memoryTypeIndex = memory_type;
    if (vkAllocateMemory(s.device, &image_alloc, nullptr, &s.image_memory) != VK_SUCCESS ||
        vkBindImageMemory(s.device, s.image, s.image_memory, 0) != VK_SUCCESS) { s.DestroyTarget(); return false; }

    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = static_cast<VkDeviceSize>(width) * height * 4;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(s.device, &buffer_info, nullptr, &s.readback_buffer) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkMemoryRequirements buffer_req{};
    vkGetBufferMemoryRequirements(s.device, s.readback_buffer, &buffer_req);
    memory_type = s.FindMemoryType(buffer_req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (memory_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo buffer_alloc{};
    buffer_alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    buffer_alloc.allocationSize = buffer_req.size;
    buffer_alloc.memoryTypeIndex = memory_type;
    if (vkAllocateMemory(s.device, &buffer_alloc, nullptr, &s.readback_memory) != VK_SUCCESS ||
        vkBindBufferMemory(s.device, s.readback_buffer, s.readback_memory, 0) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    s.width = width; s.height = height;
    return true;
}

bool VulkanBackend::ClearOffscreenTarget(float r, float g, float b, float a) noexcept {
    if (!IsInitialized() || !impl_->image || !valid_color(r) || !valid_color(g) ||
        !valid_color(b) || !valid_color(a)) return false;
    auto& s = *impl_;
    ClearContext context{s.image, s.image_layout, {{r, g, b, a}}};
    if (!s.Submit(record_clear, &context)) return false;
    s.image_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    s.has_clear = true;
    return true;
}

bool VulkanBackend::ReadPixel(std::uint32_t x, std::uint32_t y, std::array<std::uint8_t, 4>& rgba) noexcept {
    if (!IsInitialized() || !impl_->has_clear || x >= impl_->width || y >= impl_->height) return false;
    auto& s = *impl_;
    CopyContext context{s.image, s.readback_buffer, s.width, s.height};
    if (!s.Submit(record_copy, &context)) return false;
    void* mapped = nullptr;
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(s.width) * s.height * 4;
    if (vkMapMemory(s.device, s.readback_memory, 0, bytes, 0, &mapped) != VK_SUCCESS) return false;
    const std::size_t offset = (static_cast<std::size_t>(y) * s.width + x) * 4;
    std::memcpy(rgba.data(), static_cast<const std::uint8_t*>(mapped) + offset, 4);
    vkUnmapMemory(s.device, s.readback_memory);
    return true;
}

std::uint32_t VulkanBackend::TargetWidth() const noexcept { return IsInitialized() ? impl_->width : 0; }
std::uint32_t VulkanBackend::TargetHeight() const noexcept { return IsInitialized() ? impl_->height : 0; }

} // namespace roe
