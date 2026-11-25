#include "roe_vulkan_backend.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <new>
#include <string>
#include <vector>

#ifndef ROE_SHADER_DIR
#define ROE_SHADER_DIR "."
#endif

namespace roe {

struct VulkanBackend::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical_device = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queue_family = 0;
    VkCommandPool command_pool = VK_NULL_HANDLE;
    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkImageView image_view = VK_NULL_HANDLE;
    VkImage depth_image = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkFormat depth_format = VK_FORMAT_D32_SFLOAT;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    VkBuffer readback_buffer = VK_NULL_HANDLE;
    VkDeviceMemory readback_memory = VK_NULL_HANDLE;
    std::uint32_t width = 0, height = 0;
    bool initialized = false, has_contents = false;
    VkImageLayout image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    char device_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE]{};
    struct MeshSlot {
        VkBuffer vertex_buffer = VK_NULL_HANDLE;
        VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
        VkBuffer index_buffer = VK_NULL_HANDLE;
        VkDeviceMemory index_memory = VK_NULL_HANDLE;
        std::uint32_t vertex_count = 0, index_count = 0, generation = 1;
        bool alive = false;
    };
    std::vector<MeshSlot> meshes;
    std::vector<std::uint32_t> free_meshes;

    std::uint32_t FindMemoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const noexcept {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &properties);
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & flags) == flags) return i;
        return UINT32_MAX;
    }

    bool Submit(void (*record)(VkCommandBuffer, void*), void* context) noexcept {
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = command_pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        VkCommandBuffer command = VK_NULL_HANDLE;
        if (vkAllocateCommandBuffers(device, &allocation, &command) != VK_SUCCESS) return false;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        bool success = vkBeginCommandBuffer(command, &begin) == VK_SUCCESS;
        if (success) {
            record(command, context);
            success = vkEndCommandBuffer(command) == VK_SUCCESS;
        }
        if (success) {
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &command;
            success = vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS;
            if (success) success = vkQueueWaitIdle(queue) == VK_SUCCESS;
        }
        vkFreeCommandBuffers(device, command_pool, 1, &command);
        return success;
    }

    bool CreateGraphicsPipeline() noexcept {
        const std::string dir = ROE_SHADER_DIR;
        auto load = [](const std::string& path) {
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!file) return std::vector<char>{};
            const auto size = file.tellg();
            if (size <= 0 || (static_cast<std::uint64_t>(size) % 4) != 0) return std::vector<char>{};
            std::vector<char> data(static_cast<std::size_t>(size));
            file.seekg(0);
            file.read(data.data(), size);
            if (!file) return std::vector<char>{};
            return data;
        };
        const auto vertex_code = load(dir + "/triangle.vert.spv");
        const auto fragment_code = load(dir + "/triangle.frag.spv");
        if (vertex_code.empty() || fragment_code.empty()) return false;

        VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module_info.codeSize = vertex_code.size();
        module_info.pCode = reinterpret_cast<const std::uint32_t*>(vertex_code.data());
        VkShaderModule vertex_module = VK_NULL_HANDLE, fragment_module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &module_info, nullptr, &vertex_module) != VK_SUCCESS) return false;
        module_info.codeSize = fragment_code.size();
        module_info.pCode = reinterpret_cast<const std::uint32_t*>(fragment_code.data());
        if (vkCreateShaderModule(device, &module_info, nullptr, &fragment_module) != VK_SUCCESS) {
            vkDestroyShaderModule(device, vertex_module, nullptr); return false;
        }

        VkAttachmentDescription attachments[2]{};
        attachments[0].format = VK_FORMAT_R8G8B8A8_UNORM;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachments[1].format = depth_format;
        attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depth_ref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_ref;
        subpass.pDepthStencilAttachment = &depth_ref;
        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        pass_info.attachmentCount = 2;
        pass_info.pAttachments = attachments;
        pass_info.subpassCount = 1;
        pass_info.pSubpasses = &subpass;
        pass_info.dependencyCount = 1;
        pass_info.pDependencies = &dependency;
        bool ok = vkCreateRenderPass(device, &pass_info, nullptr, &render_pass) == VK_SUCCESS;

        VkPipelineShaderStageCreateInfo stages[2]{};
        for (auto& stage : stages) stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{0, sizeof(MeshVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attributes[2]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, sizeof(float) * 3}
        };
        VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount = 2;
        vertex_input.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth_state{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth_state.depthTestEnable = VK_TRUE;
        depth_state.depthWriteEnable = VK_TRUE;
        depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
        depth_state.depthBoundsTestEnable = VK_FALSE;
        depth_state.stencilTestEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blend_attachment;
        const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamic_states;
        VkPushConstantRange transform_range{};
        transform_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        transform_range.offset = 0;
        transform_range.size = sizeof(float) * 32;
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &transform_range;
        if (ok) ok = vkCreatePipelineLayout(device, &layout_info, nullptr, &pipeline_layout) == VK_SUCCESS;
        VkGraphicsPipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline_info.stageCount = 2;
        pipeline_info.pStages = stages;
        pipeline_info.pVertexInputState = &vertex_input;
        pipeline_info.pInputAssemblyState = &assembly;
        pipeline_info.pViewportState = &viewport;
        pipeline_info.pRasterizationState = &raster;
        pipeline_info.pMultisampleState = &multisample;
        pipeline_info.pDepthStencilState = &depth_state;
        pipeline_info.pColorBlendState = &blend;
        pipeline_info.pDynamicState = &dynamic;
        pipeline_info.layout = pipeline_layout;
        pipeline_info.renderPass = render_pass;
        pipeline_info.subpass = 0;
        if (ok) ok = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline) == VK_SUCCESS;
        vkDestroyShaderModule(device, fragment_module, nullptr);
        vkDestroyShaderModule(device, vertex_module, nullptr);
        return ok;
    }

    void DestroyTarget() noexcept {
        if (device) {
            if (framebuffer) vkDestroyFramebuffer(device, framebuffer, nullptr);
            if (depth_view) vkDestroyImageView(device, depth_view, nullptr);
            if (depth_image) vkDestroyImage(device, depth_image, nullptr);
            if (depth_memory) vkFreeMemory(device, depth_memory, nullptr);
            if (image_view) vkDestroyImageView(device, image_view, nullptr);
            if (readback_buffer) vkDestroyBuffer(device, readback_buffer, nullptr);
            if (readback_memory) vkFreeMemory(device, readback_memory, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (image_memory) vkFreeMemory(device, image_memory, nullptr);
        }
        framebuffer = VK_NULL_HANDLE; image_view = VK_NULL_HANDLE;
        depth_view = VK_NULL_HANDLE; depth_image = VK_NULL_HANDLE; depth_memory = VK_NULL_HANDLE;
        readback_buffer = VK_NULL_HANDLE; readback_memory = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE; image_memory = VK_NULL_HANDLE;
        width = height = 0; has_contents = false; image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }

    void Destroy() noexcept {
        if (device) vkDeviceWaitIdle(device);
        DestroyTarget();
        if (device) {
            for (auto& mesh : meshes) {
                if (mesh.vertex_buffer) vkDestroyBuffer(device, mesh.vertex_buffer, nullptr);
                if (mesh.vertex_memory) vkFreeMemory(device, mesh.vertex_memory, nullptr);
                if (mesh.index_buffer) vkDestroyBuffer(device, mesh.index_buffer, nullptr);
                if (mesh.index_memory) vkFreeMemory(device, mesh.index_memory, nullptr);
            }
        }
        meshes.clear(); free_meshes.clear();
        if (device && pipeline) vkDestroyPipeline(device, pipeline, nullptr);
        if (device && pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        if (device && render_pass) vkDestroyRenderPass(device, render_pass, nullptr);
        if (device && command_pool) vkDestroyCommandPool(device, command_pool, nullptr);
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE; physical_device = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE; queue = VK_NULL_HANDLE; command_pool = VK_NULL_HANDLE;
        pipeline = VK_NULL_HANDLE; pipeline_layout = VK_NULL_HANDLE; render_pass = VK_NULL_HANDLE;
        initialized = false; device_name[0] = '\0';
    }
};

namespace {
bool valid_color(float v) noexcept { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; }
struct ClearContext { VkImage image; VkImageLayout old_layout; VkClearColorValue color; };
void record_clear(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<ClearContext*>(opaque);
    VkImageSubresourceRange range{};
    range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; range.levelCount = 1; range.layerCount = 1;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = c.old_layout == VK_IMAGE_LAYOUT_UNDEFINED ? 0 :
        (c.old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT);
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = c.old_layout; barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = c.image; barrier.subresourceRange = range;
    const VkPipelineStageFlags source = c.old_layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT :
        (c.old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdPipelineBarrier(command, source, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    vkCmdClearColorImage(command, c.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c.color, 1, &range);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
}
struct CopyContext { VkImage image; VkBuffer buffer; std::uint32_t width, height; };
void record_copy(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<CopyContext*>(opaque);
    VkBufferImageCopy region{};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = {c.width, c.height, 1};
    vkCmdCopyImageToBuffer(command, c.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, c.buffer, 1, &region);
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = c.buffer; barrier.offset = 0; barrier.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         0, nullptr, 1, &barrier, 0, nullptr);
}
struct DrawPushConstants { float view_projection[16]; float model[16]; };
struct DrawContext { VkImage image; VkFramebuffer framebuffer; VkPipeline pipeline; VkPipelineLayout layout;
    VkBuffer vertex_buffer; VkBuffer index_buffer; std::uint32_t index_count, width, height;
    DrawPushConstants transforms; };
void record_draw(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<DrawContext*>(opaque);
    VkImageMemoryBarrier to_color{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_color.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to_color.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_color.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to_color.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_color.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; to_color.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_color.image = c.image;
    to_color.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_color.subresourceRange.levelCount = 1; to_color.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &to_color);
}
struct BatchDrawItem {
    VkBuffer vertex_buffer = VK_NULL_HANDLE;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    std::uint32_t index_count = 0;
    DrawPushConstants transforms{};
};
struct BatchDrawContext {
    VkImage image;
    VkFramebuffer framebuffer;
    VkPipeline pipeline;
    VkPipelineLayout layout;
    VkRenderPass render_pass;
    std::uint32_t width, height;
    const std::vector<BatchDrawItem>* draws;
};
void record_batch(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<BatchDrawContext*>(opaque);
    DrawContext transition{c.image, c.framebuffer, c.pipeline, c.layout,
                           VK_NULL_HANDLE, VK_NULL_HANDLE, 0, c.width, c.height, {}};
    record_draw(command, &transition);
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = c.render_pass;
    pass.framebuffer = c.framebuffer;
    pass.renderArea.extent = {c.width, c.height};
    VkClearValue clear_values[2]{};
    clear_values[1].depthStencil = {1.0f, 0};
    pass.clearValueCount = 2;
    pass.pClearValues = clear_values;
    vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0.0f, 0.0f, static_cast<float>(c.width),
                        static_cast<float>(c.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, {c.width, c.height}};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.pipeline);
    for (const auto& draw : *c.draws) {
        vkCmdPushConstants(command, c.layout, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(DrawPushConstants), &draw.transforms);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(command, 0, 1, &draw.vertex_buffer, &offset);
        vkCmdBindIndexBuffer(command, draw.index_buffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(command, draw.index_count, 1, 0, 0, 0);
    }
    vkCmdEndRenderPass(command);
    VkImageMemoryBarrier to_read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_read.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_read.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    to_read.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    to_read.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    to_read.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_read.image = c.image;
    to_read.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_read.subresourceRange.levelCount = 1;
    to_read.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                         1, &to_read);
}
}

VulkanBackend::~VulkanBackend() { Shutdown(); }

bool VulkanBackend::Initialize() noexcept {
    if (IsInitialized()) return true;
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    auto& s = *impl_;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Real Omni Engine"; app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.pEngineName = "Real Omni Engine"; app.engineVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance_info.pApplicationInfo = &app;
    if (vkCreateInstance(&instance_info, nullptr, &s.instance) != VK_SUCCESS) { s.Destroy(); return false; }
    std::uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(s.instance, &count, nullptr) != VK_SUCCESS || count == 0) { s.Destroy(); return false; }
    std::vector<VkPhysicalDevice> devices(count);
    if (vkEnumeratePhysicalDevices(s.instance, &count, devices.data()) != VK_SUCCESS) { s.Destroy(); return false; }
    for (auto candidate : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(candidate, &properties);
        if (VK_VERSION_MAJOR(properties.apiVersion) < 1 ||
            (VK_VERSION_MAJOR(properties.apiVersion) == 1 && VK_VERSION_MINOR(properties.apiVersion) < 2)) continue;
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(candidate, VK_FORMAT_R8G8B8A8_UNORM, &format);
        if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) continue;
        VkFormatProperties depth_properties{};
        vkGetPhysicalDeviceFormatProperties(candidate, VK_FORMAT_D32_SFLOAT, &depth_properties);
        if (!(depth_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) continue;
        std::uint32_t family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, families.data());
        for (std::uint32_t i = 0; i < family_count; ++i) if (families[i].queueCount &&
            (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            s.physical_device = candidate; s.queue_family = i;
            std::strncpy(s.device_name, properties.deviceName, sizeof(s.device_name) - 1);
            break;
        }
        if (s.physical_device) break;
    }
    if (!s.physical_device) { s.Destroy(); return false; }
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = s.queue_family; queue_info.queueCount = 1; queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = 1; device_info.pQueueCreateInfos = &queue_info;
    if (vkCreateDevice(s.physical_device, &device_info, nullptr, &s.device) != VK_SUCCESS) { s.Destroy(); return false; }
    vkGetDeviceQueue(s.device, s.queue_family, 0, &s.queue);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = s.queue_family;
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(s.device, &pool, nullptr, &s.command_pool) != VK_SUCCESS ||
        !s.CreateGraphicsPipeline()) { s.Destroy(); return false; }
    s.initialized = true;
    return true;
}

void VulkanBackend::Shutdown() noexcept { if (impl_) { impl_->Destroy(); delete impl_; impl_ = nullptr; } }
bool VulkanBackend::IsInitialized() const noexcept { return impl_ && impl_->initialized; }
const char* VulkanBackend::DeviceName() const noexcept { return IsInitialized() ? impl_->device_name : ""; }

bool VulkanBackend::CreateOffscreenTarget(std::uint32_t width, std::uint32_t height) noexcept {
    if (!IsInitialized() || width == 0 || height == 0 ||
        static_cast<std::uint64_t>(width) * height > std::numeric_limits<std::size_t>::max() / 4) return false;
    auto& s = *impl_;
    s.DestroyTarget();
    VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image_info.imageType = VK_IMAGE_TYPE_2D; image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    image_info.extent = {width, height, 1}; image_info.mipLevels = 1; image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT; image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE; image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(s.device, &image_info, nullptr, &s.image) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkMemoryRequirements image_req{}; vkGetImageMemoryRequirements(s.device, s.image, &image_req);
    auto memory_type = s.FindMemoryType(image_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == UINT32_MAX) memory_type = s.FindMemoryType(image_req.memoryTypeBits, 0);
    if (memory_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo image_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    image_alloc.allocationSize = image_req.size; image_alloc.memoryTypeIndex = memory_type;
    if (vkAllocateMemory(s.device, &image_alloc, nullptr, &s.image_memory) != VK_SUCCESS ||
        vkBindImageMemory(s.device, s.image, s.image_memory, 0) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = s.image; view.viewType = VK_IMAGE_VIEW_TYPE_2D; view.format = VK_FORMAT_R8G8B8A8_UNORM;
    view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view.subresourceRange.levelCount = 1; view.subresourceRange.layerCount = 1;
    if (vkCreateImageView(s.device, &view, nullptr, &s.image_view) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkImageCreateInfo depth_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depth_info.imageType = VK_IMAGE_TYPE_2D;
    depth_info.format = s.depth_format;
    depth_info.extent = {width, height, 1};
    depth_info.mipLevels = 1;
    depth_info.arrayLayers = 1;
    depth_info.samples = VK_SAMPLE_COUNT_1_BIT;
    depth_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    depth_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    depth_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    depth_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(s.device, &depth_info, nullptr, &s.depth_image) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkMemoryRequirements depth_req{};
    vkGetImageMemoryRequirements(s.device, s.depth_image, &depth_req);
    memory_type = s.FindMemoryType(depth_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == UINT32_MAX) memory_type = s.FindMemoryType(depth_req.memoryTypeBits, 0);
    if (memory_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo depth_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    depth_alloc.allocationSize = depth_req.size;
    depth_alloc.memoryTypeIndex = memory_type;
    if (vkAllocateMemory(s.device, &depth_alloc, nullptr, &s.depth_memory) != VK_SUCCESS ||
        vkBindImageMemory(s.device, s.depth_image, s.depth_memory, 0) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkImageViewCreateInfo depth_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    depth_view.image = s.depth_image;
    depth_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    depth_view.format = s.depth_format;
    depth_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    depth_view.subresourceRange.levelCount = 1;
    depth_view.subresourceRange.layerCount = 1;
    if (vkCreateImageView(s.device, &depth_view, nullptr, &s.depth_view) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkImageView attachments[] = {s.image_view, s.depth_view};
    VkFramebufferCreateInfo framebuffer{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebuffer.renderPass = s.render_pass; framebuffer.attachmentCount = 2;
    framebuffer.pAttachments = attachments; framebuffer.width = width; framebuffer.height = height; framebuffer.layers = 1;
    if (vkCreateFramebuffer(s.device, &framebuffer, nullptr, &s.framebuffer) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = static_cast<VkDeviceSize>(width) * height * 4;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(s.device, &buffer, nullptr, &s.readback_buffer) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    VkMemoryRequirements buffer_req{}; vkGetBufferMemoryRequirements(s.device, s.readback_buffer, &buffer_req);
    memory_type = s.FindMemoryType(buffer_req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (memory_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo buffer_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    buffer_alloc.allocationSize = buffer_req.size; buffer_alloc.memoryTypeIndex = memory_type;
    if (vkAllocateMemory(s.device, &buffer_alloc, nullptr, &s.readback_memory) != VK_SUCCESS ||
        vkBindBufferMemory(s.device, s.readback_buffer, s.readback_memory, 0) != VK_SUCCESS) { s.DestroyTarget(); return false; }
    s.width = width; s.height = height;
    return true;
}

bool VulkanBackend::ClearOffscreenTarget(float r, float g, float b, float a) noexcept {
    if (!IsInitialized() || !impl_->image || !valid_color(r) || !valid_color(g) || !valid_color(b) || !valid_color(a)) return false;
    auto& s = *impl_;
    ClearContext context{s.image, s.image_layout, {{r, g, b, a}}};
    if (!s.Submit(record_clear, &context)) return false;
    s.image_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; s.has_contents = true;
    return true;
}

MeshHandle VulkanBackend::CreateMesh(const MeshVertex* vertices, std::uint32_t vertex_count,
                                      const std::uint32_t* indices, std::uint32_t index_count) noexcept {
    if (!IsInitialized() || !vertices || !indices || vertex_count == 0 || index_count == 0 ||
        index_count % 3 != 0 || vertex_count > UINT32_MAX / sizeof(MeshVertex) ||
        index_count > UINT32_MAX / sizeof(std::uint32_t)) return {};
    for (std::uint32_t i = 0; i < vertex_count; ++i)
        if (!std::isfinite(vertices[i].x) || !std::isfinite(vertices[i].y) ||
            !std::isfinite(vertices[i].z) || !valid_color(vertices[i].r) ||
            !valid_color(vertices[i].g) || !valid_color(vertices[i].b)) return {};
    for (std::uint32_t i = 0; i < index_count; ++i) if (indices[i] >= vertex_count) return {};

    auto& s = *impl_;
    struct GpuBuffer { VkBuffer buffer = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; };
    auto create_buffer = [&](VkDeviceSize size, VkBufferUsageFlags usage,
                             VkMemoryPropertyFlags properties, GpuBuffer& out) -> bool {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size; info.usage = usage; info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(s.device, &info, nullptr, &out.buffer) != VK_SUCCESS) return false;
        VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(s.device, out.buffer, &req);
        auto type = s.FindMemoryType(req.memoryTypeBits, properties);
        if (type == UINT32_MAX) return false;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size; alloc.memoryTypeIndex = type;
        if (vkAllocateMemory(s.device, &alloc, nullptr, &out.memory) != VK_SUCCESS ||
            vkBindBufferMemory(s.device, out.buffer, out.memory, 0) != VK_SUCCESS) return false;
        return true;
    };
    auto destroy_buffer = [&](GpuBuffer& b) {
        if (b.buffer) vkDestroyBuffer(s.device, b.buffer, nullptr);
        if (b.memory) vkFreeMemory(s.device, b.memory, nullptr);
        b = {};
    };
    auto upload = [&](const void* data, VkDeviceSize size, VkBufferUsageFlags final_usage,
                      GpuBuffer& destination) -> bool {
        GpuBuffer staging{};
        if (!create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
            destroy_buffer(staging); return false;
        }
        void* mapped = nullptr;
        if (vkMapMemory(s.device, staging.memory, 0, size, 0, &mapped) != VK_SUCCESS) {
            destroy_buffer(staging); return false;
        }
        std::memcpy(mapped, data, static_cast<std::size_t>(size));
        vkUnmapMemory(s.device, staging.memory);
        if (!create_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | final_usage,
                           VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, destination)) {
            destroy_buffer(staging); destroy_buffer(destination); return false;
        }
        // The transfer is submitted synchronously; the staging allocation can be released immediately.
        struct CopyContext { VkBuffer src, dst; VkDeviceSize size; VkBufferUsageFlags usage; } context{
            staging.buffer, destination.buffer, size, final_usage};
        auto record = [](VkCommandBuffer cmd, void* opaque) {
            const auto& x = *static_cast<CopyContext*>(opaque);
            VkBufferCopy region{0, 0, x.size};
            vkCmdCopyBuffer(cmd, x.src, x.dst, 1, &region);
            VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = (x.usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT)
                ? VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT : VK_ACCESS_INDEX_READ_BIT;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = x.dst; barrier.offset = 0; barrier.size = VK_WHOLE_SIZE;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                                 0, 0, nullptr, 1, &barrier, 0, nullptr);
        };
        const bool copied = s.Submit(record, &context);
        destroy_buffer(staging);
        if (!copied) { destroy_buffer(destination); return false; }
        return true;
    };

    GpuBuffer vertex_gpu{}, index_gpu{};
    const VkDeviceSize vertex_bytes = static_cast<VkDeviceSize>(vertex_count) * sizeof(MeshVertex);
    const VkDeviceSize index_bytes = static_cast<VkDeviceSize>(index_count) * sizeof(std::uint32_t);
    if (!upload(vertices, vertex_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertex_gpu) ||
        !upload(indices, index_bytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, index_gpu)) {
        destroy_buffer(vertex_gpu); destroy_buffer(index_gpu); return {};
    }

    std::uint32_t slot_index;
    if (!s.free_meshes.empty()) { slot_index = s.free_meshes.back(); s.free_meshes.pop_back(); }
    else {
        if (s.meshes.size() >= UINT32_MAX) { destroy_buffer(vertex_gpu); destroy_buffer(index_gpu); return {}; }
        slot_index = static_cast<std::uint32_t>(s.meshes.size());
        try { s.meshes.emplace_back(); }
        catch (...) { destroy_buffer(vertex_gpu); destroy_buffer(index_gpu); return {}; }
    }
    auto& slot = s.meshes[slot_index];
    slot.vertex_buffer = vertex_gpu.buffer; slot.vertex_memory = vertex_gpu.memory;
    slot.index_buffer = index_gpu.buffer; slot.index_memory = index_gpu.memory;
    slot.vertex_count = vertex_count; slot.index_count = index_count; slot.alive = true;
    return {slot_index, slot.generation};
}

bool VulkanBackend::DestroyMesh(MeshHandle mesh) noexcept {
    if (!IsInitialized() || !mesh.IsValid()) return false;
    auto& s = *impl_;
    if (mesh.index >= s.meshes.size()) return false;
    auto& slot = s.meshes[mesh.index];
    if (!slot.alive || slot.generation != mesh.generation) return false;
    if (vkDeviceWaitIdle(s.device) != VK_SUCCESS) return false;
    if (slot.vertex_buffer) vkDestroyBuffer(s.device, slot.vertex_buffer, nullptr);
    if (slot.vertex_memory) vkFreeMemory(s.device, slot.vertex_memory, nullptr);
    if (slot.index_buffer) vkDestroyBuffer(s.device, slot.index_buffer, nullptr);
    if (slot.index_memory) vkFreeMemory(s.device, slot.index_memory, nullptr);
    slot.vertex_buffer = slot.index_buffer = VK_NULL_HANDLE;
    slot.vertex_memory = slot.index_memory = VK_NULL_HANDLE;
    slot.vertex_count = slot.index_count = 0; slot.alive = false;
    ++slot.generation; if (slot.generation == 0) ++slot.generation;
    s.free_meshes.push_back(mesh.index);
    return true;
}

bool VulkanBackend::RenderIndexedMesh(MeshHandle mesh) noexcept {
    static constexpr float identity[16] = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    return RenderIndexedMesh(mesh, identity, identity);
}

bool VulkanBackend::RenderIndexedMesh(MeshHandle mesh, const float* view_projection,
                                      const float* model) noexcept {
    if (!model) return false;
    MeshDraw draw{};
    draw.mesh = mesh;
    for (std::size_t i = 0; i < 16; ++i) draw.model[i] = model[i];
    return RenderIndexedMeshes(&draw, 1, view_projection);
}

bool VulkanBackend::RenderIndexedMeshes(const MeshDraw* draws, std::uint32_t draw_count,
                                        const float* view_projection) noexcept {
    if (!IsInitialized() || !impl_->image || !impl_->framebuffer ||
        impl_->image_layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ||
        !draws || draw_count == 0 || !view_projection) return false;

    DrawPushConstants base{};
    for (std::size_t i = 0; i < 16; ++i) {
        if (!std::isfinite(view_projection[i])) return false;
        base.view_projection[i] = view_projection[i];
    }

    auto& s = *impl_;
    std::vector<BatchDrawItem> batch;
    try {
        batch.reserve(draw_count);
        for (std::uint32_t i = 0; i < draw_count; ++i) {
            if (!draws[i].mesh.IsValid() || draws[i].mesh.index >= s.meshes.size()) return false;
            const auto& slot = s.meshes[draws[i].mesh.index];
            if (!slot.alive || slot.generation != draws[i].mesh.generation ||
                slot.index_count == 0) return false;
            BatchDrawItem item{};
            item.vertex_buffer = slot.vertex_buffer;
            item.index_buffer = slot.index_buffer;
            item.index_count = slot.index_count;
            item.transforms = base;
            for (std::size_t m = 0; m < 16; ++m) {
                if (!std::isfinite(draws[i].model[m])) return false;
                item.transforms.model[m] = draws[i].model[m];
            }
            batch.push_back(item);
        }
    } catch (...) {
        return false;
    }

    BatchDrawContext context{s.image, s.framebuffer, s.pipeline, s.pipeline_layout,
                             s.render_pass, s.width, s.height, &batch};
    const bool success = s.Submit(record_batch, &context);
    if (success) s.has_contents = true;
    return success;
}

bool VulkanBackend::RenderTriangle(const std::array<TriangleVertex, 3>& vertices) noexcept {
    const MeshVertex mesh_vertices[3] = {
        {vertices[0].x, vertices[0].y, 0.0f, vertices[0].r, vertices[0].g, vertices[0].b},
        {vertices[1].x, vertices[1].y, 0.0f, vertices[1].r, vertices[1].g, vertices[1].b},
        {vertices[2].x, vertices[2].y, 0.0f, vertices[2].r, vertices[2].g, vertices[2].b}
    };
    const std::uint32_t indices[3] = {0, 1, 2};
    const auto mesh = CreateMesh(mesh_vertices, 3, indices, 3);
    if (!mesh.IsValid()) return false;
    const bool rendered = RenderIndexedMesh(mesh);
    const bool destroyed = DestroyMesh(mesh);
    return rendered && destroyed;
}

bool VulkanBackend::ReadPixel(std::uint32_t x, std::uint32_t y, std::array<std::uint8_t, 4>& rgba) noexcept {
    if (!IsInitialized() || !impl_->has_contents || x >= impl_->width || y >= impl_->height) return false;
    auto& s = *impl_;
    CopyContext context{s.image, s.readback_buffer, s.width, s.height};
    if (!s.Submit(record_copy, &context)) return false;
    void* mapped = nullptr;
    const VkDeviceSize bytes = static_cast<VkDeviceSize>(s.width) * s.height * 4;
    if (vkMapMemory(s.device, s.readback_memory, 0, bytes, 0, &mapped) != VK_SUCCESS) return false;
    const auto offset = (static_cast<std::size_t>(y) * s.width + x) * 4;
    std::memcpy(rgba.data(), static_cast<const std::uint8_t*>(mapped) + offset, 4);
    vkUnmapMemory(s.device, s.readback_memory);
    return true;
}

std::uint32_t VulkanBackend::TargetWidth() const noexcept { return IsInitialized() ? impl_->width : 0; }
std::uint32_t VulkanBackend::TargetHeight() const noexcept { return IsInitialized() ? impl_->height : 0; }

} // namespace roe
