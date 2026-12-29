#include "roe_vulkan_backend.h"
#include "roe_swapchain_selection.h"
#include "roe_triangle_frag_spv.h"
#include "roe_triangle_vert_spv.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <vector>

// SPIR-V is embedded at build time (cmake/EmbedSpirv.cmake) so the
// distributed binary renders without shader files or the build folder.
static_assert(kRoetriangle_vertSpv[0] == 0x07230203u, "embedded vertex SPIR-V magic");
static_assert(kRoetriangle_fragSpv[0] == 0x07230203u, "embedded fragment SPIR-V magic");

namespace roe {
namespace sel = swapchain_selection;
static_assert(sel::kFormatB8G8R8A8Srgb == VK_FORMAT_B8G8R8A8_SRGB);
static_assert(sel::kFormatR8G8B8A8Srgb == VK_FORMAT_R8G8B8A8_SRGB);
static_assert(sel::kFormatB8G8R8A8Unorm == VK_FORMAT_B8G8R8A8_UNORM);
static_assert(sel::kFormatR8G8B8A8Unorm == VK_FORMAT_R8G8B8A8_UNORM);
static_assert(sel::kColorSpaceSrgbNonlinear == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
static_assert(sel::kPresentFifo == VK_PRESENT_MODE_FIFO_KHR);
static_assert(sel::kPresentMailbox == VK_PRESENT_MODE_MAILBOX_KHR);
static_assert(sel::kPresentImmediate == VK_PRESENT_MODE_IMMEDIATE_KHR);
static_assert(sel::kPresentFifoRelaxed == VK_PRESENT_MODE_FIFO_RELAXED_KHR);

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
    VkPipeline overlay_pipeline = VK_NULL_HANDLE; // 2D sprites: no depth test, alpha blend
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
    // Presentation (window surface) state. Empty in off-screen-only mode.
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkQueue present_queue = VK_NULL_HANDLE;
    std::uint32_t present_family = 0;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchain_format = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchain_extent{0, 0};
    std::uint32_t desired_width = 0, desired_height = 0;
    bool swapchain_dirty = false;
    VkRenderPass present_render_pass = VK_NULL_HANDLE;
    VkPipeline present_pipeline = VK_NULL_HANDLE;
    VkPipeline present_overlay_pipeline = VK_NULL_HANDLE;
    std::vector<VkImage> swapchain_images;
    std::vector<VkImageView> swapchain_views;
    std::vector<VkFramebuffer> swapchain_framebuffers;
    std::vector<VkImage> present_depth_images;
    std::vector<VkDeviceMemory> present_depth_memory;
    std::vector<VkImageView> present_depth_views;
    std::vector<VkSemaphore> render_finished; // one per swapchain image
    static constexpr std::uint32_t kFramesInFlight = 2;
    VkCommandBuffer frame_commands[kFramesInFlight]{};
    VkSemaphore image_available[kFramesInFlight]{};
    VkFence frame_fences[kFramesInFlight]{};
    std::uint32_t frame_index = 0;
    static constexpr std::uint32_t kMaxTextures = 256;
    struct TextureSlot {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
        std::uint32_t width = 0, height = 0, generation = 1;
        bool alive = false;
    };
    VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool = VK_NULL_HANDLE;
    VkSampler texture_sampler = VK_NULL_HANDLE;
    std::vector<TextureSlot> textures;
    std::vector<std::uint32_t> free_textures;
    TextureHandle default_white_texture{};
    std::vector<MeshSlot> meshes;
    std::vector<std::uint32_t> free_meshes;

    std::uint32_t FindMemoryType(std::uint32_t bits, VkMemoryPropertyFlags flags) const noexcept {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &properties);
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & flags) == flags) return i;
        return UINT32_MAX;
    }

    bool CreateInstance(const char* const* extensions, std::uint32_t extension_count) noexcept;
    bool InitializeDevice(VkSurfaceKHR surface) noexcept;
    TextureHandle CreateTextureInternal(const std::uint8_t* rgba_pixels, std::uint32_t w,
                                        std::uint32_t h) noexcept;
    VkDescriptorSet ResolveTextureDescriptor(TextureHandle handle) const noexcept {
        const TextureHandle target = handle.IsValid() ? handle : default_white_texture;
        if (!target.IsValid() || target.index >= textures.size()) return VK_NULL_HANDLE;
        const auto& slot = textures[target.index];
        if (!slot.alive || slot.generation != target.generation) return VK_NULL_HANDLE;
        return slot.descriptor_set;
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

    bool CreateDescriptorResources() noexcept {
        VkDescriptorSetLayoutBinding binding{};
        binding.binding = 0;
        binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        binding.descriptorCount = 1;
        binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo set_info{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        set_info.bindingCount = 1;
        set_info.pBindings = &binding;
        if (vkCreateDescriptorSetLayout(device, &set_info, nullptr, &descriptor_set_layout) !=
            VK_SUCCESS)
            return false;

        VkDescriptorPoolSize pool_size{};
        pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pool_size.descriptorCount = kMaxTextures;
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = kMaxTextures;
        pool_info.poolSizeCount = 1;
        pool_info.pPoolSizes = &pool_size;
        if (vkCreateDescriptorPool(device, &pool_info, nullptr, &descriptor_pool) != VK_SUCCESS)
            return false;

        VkSamplerCreateInfo sampler_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sampler_info.magFilter = VK_FILTER_LINEAR;
        sampler_info.minFilter = VK_FILTER_LINEAR;
        sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.anisotropyEnable = VK_FALSE;
        sampler_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        sampler_info.unnormalizedCoordinates = VK_FALSE;
        sampler_info.compareEnable = VK_FALSE;
        sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        return vkCreateSampler(device, &sampler_info, nullptr, &texture_sampler) == VK_SUCCESS;
    }

    bool CreatePipelineLayout() noexcept {
        VkPushConstantRange draw_range{};
        draw_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        draw_range.offset = 0;
        draw_range.size = sizeof(float) * 24; // mat4 mvp (64B) + vec4 baseColor (16B) + vec4 tonemapParams (16B) = 96B <= 128B
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &descriptor_set_layout;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &draw_range;
        return vkCreatePipelineLayout(device, &layout_info, nullptr, &pipeline_layout) == VK_SUCCESS;
    }

    // One pipeline per color format / final layout pair: the off-screen
    // target (R8G8B8A8, LOAD, stays COLOR_ATTACHMENT) and the swapchain
    // (surface format, CLEAR, ends in PRESENT_SRC). Same shaders and vertex
    // layout, so meshes and push constants are shared between both modes.
    // overlay == false: depth-tested 3D pass. overlay == true: 2D sprite pass
    // with depth test/write disabled and straight alpha blending, so the draw
    // list order (back-to-front sprite order) decides what appears on top.
    bool CreateGraphicsPipeline(VkFormat color_format, VkAttachmentLoadOp load_op,
                                VkImageLayout initial_layout, VkImageLayout final_layout,
                                VkRenderPass& out_render_pass,
                                VkPipeline& out_pipeline, bool overlay = false,
                                bool create_render_pass = true) noexcept {
        VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module_info.codeSize = sizeof(kRoetriangle_vertSpv);
        module_info.pCode = kRoetriangle_vertSpv;
        VkShaderModule vertex_module = VK_NULL_HANDLE, fragment_module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &module_info, nullptr, &vertex_module) != VK_SUCCESS) return false;
        module_info.codeSize = sizeof(kRoetriangle_fragSpv);
        module_info.pCode = kRoetriangle_fragSpv;
        if (vkCreateShaderModule(device, &module_info, nullptr, &fragment_module) != VK_SUCCESS) {
            vkDestroyShaderModule(device, vertex_module, nullptr); return false;
        }

        VkAttachmentDescription attachments[2]{};
        attachments[0].format = color_format;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = load_op;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = initial_layout;
        attachments[0].finalLayout = final_layout;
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
        // The overlay pipeline reuses the render pass made for the main
        // pipeline; only one call per render pass creates it.
        bool ok = !create_render_pass ||
                  vkCreateRenderPass(device, &pass_info, nullptr, &out_render_pass) == VK_SUCCESS;

        VkPipelineShaderStageCreateInfo stages[2]{};
        for (auto& stage : stages) stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkVertexInputBindingDescription binding{0, sizeof(MeshVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attributes[3]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, sizeof(float) * 3},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, sizeof(float) * 6}
        };
        VkPipelineVertexInputStateCreateInfo vertex_input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &binding;
        vertex_input.vertexAttributeDescriptionCount = 3;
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
        depth_state.depthTestEnable = overlay ? VK_FALSE : VK_TRUE;
        depth_state.depthWriteEnable = overlay ? VK_FALSE : VK_TRUE;
        depth_state.depthCompareOp = VK_COMPARE_OP_LESS;
        depth_state.depthBoundsTestEnable = VK_FALSE;
        depth_state.stencilTestEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        if (overlay) {
            blend_attachment.blendEnable = VK_TRUE;
            blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
            blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blend_attachment;
        const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamic_states;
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
        pipeline_info.renderPass = out_render_pass;
        pipeline_info.subpass = 0;
        if (ok) ok = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &out_pipeline) == VK_SUCCESS;
        vkDestroyShaderModule(device, fragment_module, nullptr);
        vkDestroyShaderModule(device, vertex_module, nullptr);
        return ok;
    }

    void DestroySwapchain() noexcept {
        if (device) {
            for (auto fb : swapchain_framebuffers) if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            for (auto view : present_depth_views) if (view) vkDestroyImageView(device, view, nullptr);
            for (auto image : present_depth_images) if (image) vkDestroyImage(device, image, nullptr);
            for (auto memory : present_depth_memory) if (memory) vkFreeMemory(device, memory, nullptr);
            for (auto view : swapchain_views) if (view) vkDestroyImageView(device, view, nullptr);
            for (auto sem : render_finished) if (sem) vkDestroySemaphore(device, sem, nullptr);
            if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
        }
        swapchain = VK_NULL_HANDLE;
        swapchain_images.clear(); swapchain_views.clear(); swapchain_framebuffers.clear();
        present_depth_images.clear(); present_depth_memory.clear(); present_depth_views.clear();
        render_finished.clear();
        swapchain_extent = {0, 0};
    }

    bool CreateSwapchain() noexcept {
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, surface, &caps) != VK_SUCCESS)
            return false;
        std::uint32_t format_count = 0, mode_count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, nullptr);
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &mode_count, nullptr);
        if (format_count == 0 || mode_count == 0) return false;
        std::vector<VkSurfaceFormatKHR> formats(format_count);
        std::vector<VkPresentModeKHR> modes(mode_count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, formats.data());
        vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &mode_count, modes.data());
        std::vector<sel::SurfaceFormat> plain_formats(format_count);
        for (std::uint32_t i = 0; i < format_count; ++i)
            plain_formats[i] = {static_cast<std::uint32_t>(formats[i].format),
                                static_cast<std::uint32_t>(formats[i].colorSpace)};
        const auto chosen = sel::ChooseSurfaceFormat(plain_formats.data(), format_count);
        std::vector<std::uint32_t> plain_modes(mode_count);
        for (std::uint32_t i = 0; i < mode_count; ++i)
            plain_modes[i] = static_cast<std::uint32_t>(modes[i]);
        const auto present_mode = static_cast<VkPresentModeKHR>(
            sel::ChoosePresentMode(plain_modes.data(), mode_count));
        const auto extent = sel::ChooseExtent(
            {caps.currentExtent.width, caps.currentExtent.height},
            {caps.minImageExtent.width, caps.minImageExtent.height},
            {caps.maxImageExtent.width, caps.maxImageExtent.height},
            {desired_width, desired_height});
        if (extent.width == 0 || extent.height == 0) return false; // minimized

        // The render pass/pipeline depend on the surface format; rebuild
        // them if a recreated swapchain ever changes format.
        const auto format = static_cast<VkFormat>(chosen.format);
        if (format != swapchain_format || !present_render_pass) {
            if (device) vkDeviceWaitIdle(device);
            DestroySwapchain(); // framebuffers reference the old render pass
            if (present_pipeline) vkDestroyPipeline(device, present_pipeline, nullptr);
            if (present_overlay_pipeline) vkDestroyPipeline(device, present_overlay_pipeline, nullptr);
            if (present_render_pass) vkDestroyRenderPass(device, present_render_pass, nullptr);
            present_pipeline = VK_NULL_HANDLE; present_overlay_pipeline = VK_NULL_HANDLE;
            present_render_pass = VK_NULL_HANDLE;
            if (!CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        present_render_pass, present_pipeline) ||
                !CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        present_render_pass, present_overlay_pipeline, true,
                                        false))
                return false;
            swapchain_format = format;
        }

        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface;
        info.minImageCount = sel::ChooseImageCount(caps.minImageCount, caps.maxImageCount);
        info.imageFormat = format;
        info.imageColorSpace = static_cast<VkColorSpaceKHR>(chosen.color_space);
        info.imageExtent = {extent.width, extent.height};
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        const std::uint32_t families[] = {queue_family, present_family};
        if (queue_family != present_family) {
            info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            info.queueFamilyIndexCount = 2;
            info.pQueueFamilyIndices = families;
        } else {
            info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }
        info.preTransform = caps.currentTransform;
        info.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
        info.presentMode = present_mode;
        info.clipped = VK_TRUE;
        info.oldSwapchain = swapchain;
        VkSwapchainKHR new_swapchain = VK_NULL_HANDLE;
        if (vkCreateSwapchainKHR(device, &info, nullptr, &new_swapchain) != VK_SUCCESS)
            return false;
        // Old swapchain resources are released only after its replacement
        // exists; DestroySwapchain would also destroy the handle we just
        // retired, so clear the member first and destroy it explicitly.
        VkSwapchainKHR old_swapchain = swapchain;
        swapchain = VK_NULL_HANDLE;
        DestroySwapchain();
        if (old_swapchain) vkDestroySwapchainKHR(device, old_swapchain, nullptr);
        swapchain = new_swapchain;
        swapchain_extent = {extent.width, extent.height};

        std::uint32_t image_count = 0;
        if (vkGetSwapchainImagesKHR(device, swapchain, &image_count, nullptr) != VK_SUCCESS ||
            image_count == 0) { DestroySwapchain(); return false; }
        swapchain_images.resize(image_count);
        if (vkGetSwapchainImagesKHR(device, swapchain, &image_count, swapchain_images.data()) != VK_SUCCESS) {
            DestroySwapchain(); return false;
        }
        swapchain_views.assign(image_count, VK_NULL_HANDLE);
        swapchain_framebuffers.assign(image_count, VK_NULL_HANDLE);
        present_depth_images.assign(image_count, VK_NULL_HANDLE);
        present_depth_memory.assign(image_count, VK_NULL_HANDLE);
        present_depth_views.assign(image_count, VK_NULL_HANDLE);
        render_finished.assign(image_count, VK_NULL_HANDLE);
        for (std::uint32_t i = 0; i < image_count; ++i) {
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image = swapchain_images[i];
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = format;
            view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            view.subresourceRange.levelCount = 1;
            view.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device, &view, nullptr, &swapchain_views[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            // One depth image per swapchain image: frames in flight never
            // share a depth attachment.
            VkImageCreateInfo depth{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            depth.imageType = VK_IMAGE_TYPE_2D;
            depth.format = depth_format;
            depth.extent = {extent.width, extent.height, 1};
            depth.mipLevels = 1; depth.arrayLayers = 1;
            depth.samples = VK_SAMPLE_COUNT_1_BIT;
            depth.tiling = VK_IMAGE_TILING_OPTIMAL;
            depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
            depth.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(device, &depth, nullptr, &present_depth_images[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkMemoryRequirements req{};
            vkGetImageMemoryRequirements(device, present_depth_images[i], &req);
            auto type = FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (type == UINT32_MAX) type = FindMemoryType(req.memoryTypeBits, 0);
            if (type == UINT32_MAX) { DestroySwapchain(); return false; }
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = req.size; alloc.memoryTypeIndex = type;
            if (vkAllocateMemory(device, &alloc, nullptr, &present_depth_memory[i]) != VK_SUCCESS ||
                vkBindImageMemory(device, present_depth_images[i], present_depth_memory[i], 0) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageViewCreateInfo depth_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            depth_view.image = present_depth_images[i];
            depth_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            depth_view.format = depth_format;
            depth_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            depth_view.subresourceRange.levelCount = 1;
            depth_view.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device, &depth_view, nullptr, &present_depth_views[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageView attachments[] = {swapchain_views[i], present_depth_views[i]};
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass = present_render_pass;
            fb.attachmentCount = 2; fb.pAttachments = attachments;
            fb.width = extent.width; fb.height = extent.height; fb.layers = 1;
            if (vkCreateFramebuffer(device, &fb, nullptr, &swapchain_framebuffers[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            if (vkCreateSemaphore(device, &sem, nullptr, &render_finished[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
        }
        swapchain_dirty = false;
        return true;
    }

    bool CreateFrameSync() noexcept {
        VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        alloc.commandPool = command_pool;
        alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc.commandBufferCount = kFramesInFlight;
        if (vkAllocateCommandBuffers(device, &alloc, frame_commands) != VK_SUCCESS) return false;
        for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
            VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (vkCreateSemaphore(device, &sem, nullptr, &image_available[i]) != VK_SUCCESS ||
                vkCreateFence(device, &fence, nullptr, &frame_fences[i]) != VK_SUCCESS)
                return false;
        }
        return true;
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
        DestroySwapchain();
        if (device) {
            for (std::uint32_t i = 0; i < kFramesInFlight; ++i) {
                if (image_available[i]) vkDestroySemaphore(device, image_available[i], nullptr);
                if (frame_fences[i]) vkDestroyFence(device, frame_fences[i], nullptr);
                image_available[i] = VK_NULL_HANDLE; frame_fences[i] = VK_NULL_HANDLE;
                frame_commands[i] = VK_NULL_HANDLE; // freed with the command pool
            }
            if (present_pipeline) vkDestroyPipeline(device, present_pipeline, nullptr);
            if (present_overlay_pipeline) vkDestroyPipeline(device, present_overlay_pipeline, nullptr);
            if (present_render_pass) vkDestroyRenderPass(device, present_render_pass, nullptr);
        }
        present_pipeline = VK_NULL_HANDLE; present_overlay_pipeline = VK_NULL_HANDLE;
        present_render_pass = VK_NULL_HANDLE;
        swapchain_format = VK_FORMAT_UNDEFINED;
        if (surface && instance) vkDestroySurfaceKHR(instance, surface, nullptr);
        surface = VK_NULL_HANDLE; present_queue = VK_NULL_HANDLE;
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
        if (device) {
            for (auto& tex : textures) {
                if (tex.view) vkDestroyImageView(device, tex.view, nullptr);
                if (tex.image) vkDestroyImage(device, tex.image, nullptr);
                if (tex.memory) vkFreeMemory(device, tex.memory, nullptr);
            }
        }
        textures.clear(); free_textures.clear(); default_white_texture = {};
        if (device && pipeline) vkDestroyPipeline(device, pipeline, nullptr);
        if (device && overlay_pipeline) vkDestroyPipeline(device, overlay_pipeline, nullptr);
        if (device && pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        if (device && descriptor_pool) vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
        if (device && texture_sampler) vkDestroySampler(device, texture_sampler, nullptr);
        if (device && descriptor_set_layout)
            vkDestroyDescriptorSetLayout(device, descriptor_set_layout, nullptr);
        if (device && render_pass) vkDestroyRenderPass(device, render_pass, nullptr);
        if (device && command_pool) vkDestroyCommandPool(device, command_pool, nullptr);
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE; physical_device = VK_NULL_HANDLE;
        device = VK_NULL_HANDLE; queue = VK_NULL_HANDLE; command_pool = VK_NULL_HANDLE;
        pipeline = VK_NULL_HANDLE; overlay_pipeline = VK_NULL_HANDLE;
        pipeline_layout = VK_NULL_HANDLE; render_pass = VK_NULL_HANDLE;
        descriptor_pool = VK_NULL_HANDLE; texture_sampler = VK_NULL_HANDLE;
        descriptor_set_layout = VK_NULL_HANDLE;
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
void MultiplyMat4(const float* a, const float* b, float* out) noexcept {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
    }
}
struct DrawPushConstants { float mvp[16]; float base_color[4]; float tonemap_params[4]; };
static_assert(sizeof(DrawPushConstants) == 96);
// Fills the tonemap push constants for one draw. Overlay (2D sprite/text)
// draws always pass through so their authored colors stay exact.
void FillTonemapParams(const TonemapSettings& settings, bool overlay2d,
                       float (&params)[4]) noexcept {
    const bool active = !overlay2d && settings.mode == TonemapMode::Aces;
    params[0] = active ? settings.exposure : 1.0f;
    params[1] = active ? 1.0f : 0.0f;
    params[2] = 0.0f;
    params[3] = 0.0f;
}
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
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    std::uint32_t index_count = 0;
    DrawPushConstants constants{};
    VkPipeline pipeline = VK_NULL_HANDLE;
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
    VkPipeline bound_pipeline = c.pipeline;
    for (const auto& draw : *c.draws) {
        if (draw.pipeline != bound_pipeline) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
            bound_pipeline = draw.pipeline;
        }
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.layout, 0, 1,
                                &draw.descriptor_set, 0, nullptr);
        vkCmdPushConstants(command, c.layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(DrawPushConstants), &draw.constants);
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

// Creates the instance (optionally with windowing extensions). Device
// selection is separate because presentation needs a surface first.
bool VulkanBackend::Impl::CreateInstance(const char* const* extensions,
                           std::uint32_t extension_count) noexcept {
    auto& s = *this;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Real Omni Engine"; app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.pEngineName = "Real Omni Engine"; app.engineVersion = VK_MAKE_API_VERSION(0, 0, 4, 0);
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance_info.pApplicationInfo = &app;
    instance_info.enabledExtensionCount = extension_count;
    instance_info.ppEnabledExtensionNames = extensions;
    return vkCreateInstance(&instance_info, nullptr, &s.instance) == VK_SUCCESS;
}

// Picks a Vulkan 1.2 graphics device; when a surface is given it must also
// present to it and support VK_KHR_swapchain. Creates the logical device,
// command pool, shared pipeline layout, and the off-screen pipeline.
bool VulkanBackend::Impl::InitializeDevice(VkSurfaceKHR surface) noexcept {
    auto& s = *this;
    std::uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(s.instance, &count, nullptr) != VK_SUCCESS || count == 0) return false;
    std::vector<VkPhysicalDevice> devices(count);
    if (vkEnumeratePhysicalDevices(s.instance, &count, devices.data()) != VK_SUCCESS) return false;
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
        if (surface) {
            std::uint32_t ext_count = 0;
            vkEnumerateDeviceExtensionProperties(candidate, nullptr, &ext_count, nullptr);
            std::vector<VkExtensionProperties> exts(ext_count);
            vkEnumerateDeviceExtensionProperties(candidate, nullptr, &ext_count, exts.data());
            bool has_swapchain = false;
            for (const auto& ext : exts)
                if (std::strcmp(ext.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0)
                    has_swapchain = true;
            if (!has_swapchain) continue;
            std::uint32_t format_count = 0, mode_count = 0;
            vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &format_count, nullptr);
            vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &mode_count, nullptr);
            if (format_count == 0 || mode_count == 0) continue;
        }
        std::uint32_t family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &family_count, families.data());
        std::uint32_t graphics = UINT32_MAX, present = UINT32_MAX;
        for (std::uint32_t i = 0; i < family_count; ++i) {
            if (!families[i].queueCount) continue;
            if (graphics == UINT32_MAX && (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                graphics = i;
            if (surface && present == UINT32_MAX) {
                VkBool32 supported = VK_FALSE;
                if (vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface, &supported) == VK_SUCCESS &&
                    supported) present = i;
            }
        }
        // Prefer one family for both: exclusive sharing, no queue transfers.
        if (surface && graphics != UINT32_MAX) {
            VkBool32 supported = VK_FALSE;
            if (vkGetPhysicalDeviceSurfaceSupportKHR(candidate, graphics, surface, &supported) == VK_SUCCESS &&
                supported) present = graphics;
        }
        if (graphics == UINT32_MAX || (surface && present == UINT32_MAX)) continue;
        s.physical_device = candidate;
        s.queue_family = graphics;
        s.present_family = surface ? present : graphics;
        std::strncpy(s.device_name, properties.deviceName, sizeof(s.device_name) - 1);
        break;
    }
    if (!s.physical_device) return false;
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_infos[2]{};
    for (auto& info : queue_infos) {
        info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        info.queueCount = 1; info.pQueuePriorities = &priority;
    }
    queue_infos[0].queueFamilyIndex = s.queue_family;
    std::uint32_t queue_info_count = 1;
    if (surface && s.present_family != s.queue_family) {
        queue_infos[1].queueFamilyIndex = s.present_family;
        queue_info_count = 2;
    }
    const char* device_extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = queue_info_count;
    device_info.pQueueCreateInfos = queue_infos;
    if (surface) {
        device_info.enabledExtensionCount = 1;
        device_info.ppEnabledExtensionNames = device_extensions;
    }
    if (vkCreateDevice(s.physical_device, &device_info, nullptr, &s.device) != VK_SUCCESS) return false;
    vkGetDeviceQueue(s.device, s.queue_family, 0, &s.queue);
    vkGetDeviceQueue(s.device, s.present_family, 0, &s.present_queue);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = s.queue_family;
    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(s.device, &pool, nullptr, &s.command_pool) != VK_SUCCESS ||
        !s.CreateDescriptorResources() ||
        !s.CreatePipelineLayout() ||
        !s.CreateGraphicsPipeline(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_LOAD,
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                  s.render_pass, s.pipeline) ||
        !s.CreateGraphicsPipeline(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_LOAD,
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                  VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                  s.render_pass, s.overlay_pipeline, true, false))
        return false;
    static constexpr std::uint8_t kWhitePixel[4] = {255, 255, 255, 255};
    s.default_white_texture = s.CreateTextureInternal(kWhitePixel, 1, 1);
    if (!s.default_white_texture.IsValid()) return false;
    s.initialized = true;
    return true;
}
bool VulkanBackend::Initialize() noexcept {
    if (IsInitialized()) return true;
    if (impl_ && impl_->instance) return false; // presentation setup in progress
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    auto& s = *impl_;
    if (!s.CreateInstance(nullptr, 0) || !s.InitializeDevice(VK_NULL_HANDLE)) {
        s.Destroy(); return false;
    }
    return true;
}

bool VulkanBackend::CreatePresentationInstance(const char* const* extensions,
                                               std::uint32_t extension_count) noexcept {
    if (IsInitialized() || (impl_ && impl_->instance)) return false;
    if (extension_count > 0 && !extensions) return false;
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    if (!impl_->CreateInstance(extensions, extension_count)) {
        impl_->Destroy(); return false;
    }
    return true;
}

std::uintptr_t VulkanBackend::PresentationInstanceHandle() const noexcept {
    return impl_ ? reinterpret_cast<std::uintptr_t>(impl_->instance) : 0;
}

bool VulkanBackend::AttachPresentationSurface(std::uintptr_t surface_handle,
                                              std::uint32_t width,
                                              std::uint32_t height) noexcept {
    if (!impl_ || !impl_->instance || IsInitialized() || surface_handle == 0) return false;
    auto& s = *impl_;
    s.surface = reinterpret_cast<VkSurfaceKHR>(surface_handle);
    s.desired_width = width; s.desired_height = height;
    if (!s.InitializeDevice(s.surface) || !s.CreateFrameSync() ||
        !s.CreateSwapchain()) {
        s.Destroy(); return false;
    }
    return true;
}

bool VulkanBackend::HasPresentation() const noexcept {
    return IsInitialized() && impl_->surface != VK_NULL_HANDLE;
}

void VulkanBackend::ResizePresentation(std::uint32_t width, std::uint32_t height) noexcept {
    if (!impl_) return;
    if (impl_->desired_width != width || impl_->desired_height != height) {
        impl_->desired_width = width;
        impl_->desired_height = height;
        impl_->swapchain_dirty = true;
    }
}

std::uint32_t VulkanBackend::PresentationWidth() const noexcept {
    return HasPresentation() ? impl_->swapchain_extent.width : 0;
}
std::uint32_t VulkanBackend::PresentationHeight() const noexcept {
    return HasPresentation() ? impl_->swapchain_extent.height : 0;
}

PresentResult VulkanBackend::PresentMeshes(const MeshDraw* draws, std::uint32_t draw_count,
                                           const float* view_projection,
                                           float clear_r, float clear_g,
                                           float clear_b) noexcept {
    // Zero draws is a valid empty scene: present the clear color only.
    if (!HasPresentation() || (draw_count > 0 && !draws) || !view_projection ||
        !valid_color(clear_r) || !valid_color(clear_g) || !valid_color(clear_b))
        return PresentResult::Failed;
    auto& s = *impl_;
    if (s.desired_width == 0 || s.desired_height == 0) return PresentResult::NeedsRecreate;
    if (s.swapchain_dirty || !s.swapchain) {
        vkDeviceWaitIdle(s.device);
        if (!s.CreateSwapchain()) return PresentResult::NeedsRecreate;
    }
    // Validate draws before touching synchronization primitives.
    struct Item {
        VkBuffer vertex, index;
        VkDescriptorSet descriptor_set;
        std::uint32_t index_count;
        DrawPushConstants constants;
        VkPipeline pipeline;
    };
    std::vector<Item> items;
    try {
        items.reserve(draw_count);
        for (std::size_t m = 0; m < 16; ++m)
            if (!std::isfinite(view_projection[m])) return PresentResult::Failed;
        for (std::uint32_t i = 0; i < draw_count; ++i) {
            if (!draws[i].mesh.IsValid() || draws[i].mesh.index >= s.meshes.size())
                return PresentResult::Failed;
            const auto& slot = s.meshes[draws[i].mesh.index];
            if (!slot.alive || slot.generation != draws[i].mesh.generation || slot.index_count == 0)
                return PresentResult::Failed;
            const VkDescriptorSet descriptor = s.ResolveTextureDescriptor(draws[i].texture);
            if (!descriptor) return PresentResult::Failed;
            for (std::size_t m = 0; m < 16; ++m)
                if (!std::isfinite(draws[i].model[m])) return PresentResult::Failed;
            for (std::size_t c = 0; c < 4; ++c)
                if (!valid_color(draws[i].base_color[c])) return PresentResult::Failed;
            Item item{slot.vertex_buffer, slot.index_buffer, descriptor, slot.index_count, {},
                      draws[i].overlay2d ? s.present_overlay_pipeline : s.present_pipeline};
            MultiplyMat4(view_projection, draws[i].model.data(), item.constants.mvp);
            for (std::size_t c = 0; c < 4; ++c)
                item.constants.base_color[c] = draws[i].base_color[c];
            FillTonemapParams(tonemap_settings_, draws[i].overlay2d,
                              item.constants.tonemap_params);
            items.push_back(item);
        }
    } catch (...) { return PresentResult::Failed; }

    const std::uint32_t frame = s.frame_index;
    if (vkWaitForFences(s.device, 1, &s.frame_fences[frame], VK_TRUE, UINT64_MAX) != VK_SUCCESS)
        return PresentResult::Failed;
    std::uint32_t image_index = 0;
    VkResult acquired = vkAcquireNextImageKHR(s.device, s.swapchain, UINT64_MAX,
                                              s.image_available[frame], VK_NULL_HANDLE,
                                              &image_index);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        s.swapchain_dirty = true;
        return PresentResult::NeedsRecreate;
    }
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) return PresentResult::Failed;
    if (vkResetFences(s.device, 1, &s.frame_fences[frame]) != VK_SUCCESS)
        return PresentResult::Failed;

    VkCommandBuffer command = s.frame_commands[frame];
    vkResetCommandBuffer(command, 0);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) return PresentResult::Failed;
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = s.present_render_pass;
    pass.framebuffer = s.swapchain_framebuffers[image_index];
    pass.renderArea.extent = s.swapchain_extent;
    VkClearValue clear_values[2]{};
    clear_values[0].color = {{clear_r, clear_g, clear_b, 1.0f}};
    clear_values[1].depthStencil = {1.0f, 0};
    pass.clearValueCount = 2;
    pass.pClearValues = clear_values;
    vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0.0f, 0.0f, static_cast<float>(s.swapchain_extent.width),
                        static_cast<float>(s.swapchain_extent.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, s.swapchain_extent};
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.present_pipeline);
    VkPipeline bound_present_pipeline = s.present_pipeline;
    for (const auto& item : items) {
        if (item.pipeline != bound_present_pipeline) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, item.pipeline);
            bound_present_pipeline = item.pipeline;
        }
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline_layout, 0, 1,
                                &item.descriptor_set, 0, nullptr);
        vkCmdPushConstants(command, s.pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(DrawPushConstants), &item.constants);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(command, 0, 1, &item.vertex, &offset);
        vkCmdBindIndexBuffer(command, item.index, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(command, item.index_count, 1, 0, 0, 0);
    }
    vkCmdEndRenderPass(command);
    if (vkEndCommandBuffer(command) != VK_SUCCESS) return PresentResult::Failed;

    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &s.image_available[frame];
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &s.render_finished[image_index];
    if (vkQueueSubmit(s.queue, 1, &submit, s.frame_fences[frame]) != VK_SUCCESS)
        return PresentResult::Failed;

    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &s.render_finished[image_index];
    present.swapchainCount = 1;
    present.pSwapchains = &s.swapchain;
    present.pImageIndices = &image_index;
    const VkResult presented = vkQueuePresentKHR(s.present_queue, &present);
    s.frame_index = (frame + 1) % Impl::kFramesInFlight;
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR ||
        acquired == VK_SUBOPTIMAL_KHR) {
        s.swapchain_dirty = true; // recreated before the next frame
        return presented == VK_ERROR_OUT_OF_DATE_KHR ? PresentResult::NeedsRecreate
                                                      : PresentResult::Presented;
    }
    return presented == VK_SUCCESS ? PresentResult::Presented : PresentResult::Failed;
}

void VulkanBackend::Shutdown() noexcept { if (impl_) { impl_->Destroy(); delete impl_; impl_ = nullptr; } }
bool VulkanBackend::IsInitialized() const noexcept { return impl_ && impl_->initialized; }
const char* VulkanBackend::DeviceName() const noexcept { return IsInitialized() ? impl_->device_name : ""; }
bool VulkanBackend::SetTonemapSettings(const TonemapSettings& settings) noexcept {
    if (!IsValidTonemapSettings(settings)) return false;
    tonemap_settings_ = settings;
    return true;
}
TonemapSettings VulkanBackend::GetTonemapSettings() const noexcept { return tonemap_settings_; }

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
            !valid_color(vertices[i].g) || !valid_color(vertices[i].b) ||
            !std::isfinite(vertices[i].u) || !std::isfinite(vertices[i].v)) return {};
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

TextureHandle VulkanBackend::Impl::CreateTextureInternal(const std::uint8_t* rgba_pixels,
                                                         std::uint32_t w,
                                                         std::uint32_t h) noexcept {
    constexpr std::uint32_t kMaxDim = 8192;
    constexpr std::uint64_t kMaxBytes = 256ull * 1024ull * 1024ull;
    if (!device || !descriptor_pool || !descriptor_set_layout || !texture_sampler ||
        !rgba_pixels || w == 0 || h == 0 || w > kMaxDim || h > kMaxDim)
        return {};
    const std::uint64_t byte_size = static_cast<std::uint64_t>(w) * h * 4ull;
    if (byte_size > kMaxBytes) return {};
    if (free_textures.empty() && textures.size() >= kMaxTextures) return {};

    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    VkImage tex_image = VK_NULL_HANDLE;
    VkDeviceMemory tex_memory = VK_NULL_HANDLE;
    VkImageView tex_view = VK_NULL_HANDLE;
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;

    auto cleanup_failure = [&]() noexcept {
        if (descriptor_set) vkFreeDescriptorSets(device, descriptor_pool, 1, &descriptor_set);
        if (tex_view) vkDestroyImageView(device, tex_view, nullptr);
        if (tex_image) vkDestroyImage(device, tex_image, nullptr);
        if (tex_memory) vkFreeMemory(device, tex_memory, nullptr);
        if (staging) vkDestroyBuffer(device, staging, nullptr);
        if (staging_memory) vkFreeMemory(device, staging_memory, nullptr);
    };

    VkBufferCreateInfo buf_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buf_info.size = static_cast<VkDeviceSize>(byte_size);
    buf_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buf_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device, &buf_info, nullptr, &staging) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }
    VkMemoryRequirements buf_req{};
    vkGetBufferMemoryRequirements(device, staging, &buf_req);
    const auto staging_type = FindMemoryType(
        buf_req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (staging_type == UINT32_MAX) { cleanup_failure(); return {}; }
    VkMemoryAllocateInfo buf_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    buf_alloc.allocationSize = buf_req.size;
    buf_alloc.memoryTypeIndex = staging_type;
    if (vkAllocateMemory(device, &buf_alloc, nullptr, &staging_memory) != VK_SUCCESS ||
        vkBindBufferMemory(device, staging, staging_memory, 0) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }
    void* mapped = nullptr;
    if (vkMapMemory(device, staging_memory, 0, static_cast<VkDeviceSize>(byte_size), 0, &mapped) !=
        VK_SUCCESS) {
        cleanup_failure(); return {};
    }
    std::memcpy(mapped, rgba_pixels, static_cast<std::size_t>(byte_size));
    vkUnmapMemory(device, staging_memory);

    VkImageCreateInfo img_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    img_info.imageType = VK_IMAGE_TYPE_2D;
    img_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    img_info.extent = {w, h, 1};
    img_info.mipLevels = 1;
    img_info.arrayLayers = 1;
    img_info.samples = VK_SAMPLE_COUNT_1_BIT;
    img_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    img_info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    img_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    img_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(device, &img_info, nullptr, &tex_image) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }
    VkMemoryRequirements img_req{};
    vkGetImageMemoryRequirements(device, tex_image, &img_req);
    auto img_type = FindMemoryType(img_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (img_type == UINT32_MAX) img_type = FindMemoryType(img_req.memoryTypeBits, 0);
    if (img_type == UINT32_MAX) { cleanup_failure(); return {}; }
    VkMemoryAllocateInfo img_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    img_alloc.allocationSize = img_req.size;
    img_alloc.memoryTypeIndex = img_type;
    if (vkAllocateMemory(device, &img_alloc, nullptr, &tex_memory) != VK_SUCCESS ||
        vkBindImageMemory(device, tex_image, tex_memory, 0) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }

    struct UploadContext {
        VkBuffer staging;
        VkImage image;
        std::uint32_t width, height;
    } ctx{staging, tex_image, w, h};
    auto record = [](VkCommandBuffer cmd, void* opaque) {
        const auto& u = *static_cast<UploadContext*>(opaque);
        VkImageSubresourceRange range{};
        range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        range.levelCount = 1;
        range.layerCount = 1;

        VkImageMemoryBarrier to_dst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        to_dst.srcAccessMask = 0;
        to_dst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_dst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        to_dst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_dst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_dst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_dst.image = u.image;
        to_dst.subresourceRange = range;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &to_dst);

        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {u.width, u.height, 1};
        vkCmdCopyBufferToImage(cmd, u.staging, u.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &region);

        VkImageMemoryBarrier to_read{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        to_read.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_read.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        to_read.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        to_read.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_read.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_read.image = u.image;
        to_read.subresourceRange = range;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &to_read);
    };
    const bool uploaded = Submit(record, &ctx);
    vkDestroyBuffer(device, staging, nullptr);
    vkFreeMemory(device, staging_memory, nullptr);
    staging = VK_NULL_HANDLE;
    staging_memory = VK_NULL_HANDLE;
    if (!uploaded) { cleanup_failure(); return {}; }

    VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view_info.image = tex_image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device, &view_info, nullptr, &tex_view) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }

    VkDescriptorSetAllocateInfo ds_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ds_alloc.descriptorPool = descriptor_pool;
    ds_alloc.descriptorSetCount = 1;
    ds_alloc.pSetLayouts = &descriptor_set_layout;
    if (vkAllocateDescriptorSets(device, &ds_alloc, &descriptor_set) != VK_SUCCESS) {
        cleanup_failure(); return {};
    }
    VkDescriptorImageInfo desc_image{};
    desc_image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    desc_image.imageView = tex_view;
    desc_image.sampler = texture_sampler;
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = descriptor_set;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &desc_image;
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

    std::uint32_t slot_index = 0;
    if (!free_textures.empty()) {
        slot_index = free_textures.back();
        free_textures.pop_back();
    } else {
        slot_index = static_cast<std::uint32_t>(textures.size());
        try { textures.emplace_back(); }
        catch (...) { cleanup_failure(); return {}; }
    }
    auto& slot = textures[slot_index];
    slot.image = tex_image;
    slot.memory = tex_memory;
    slot.view = tex_view;
    slot.descriptor_set = descriptor_set;
    slot.width = w;
    slot.height = h;
    slot.alive = true;
    return {slot_index, slot.generation};
}

TextureHandle VulkanBackend::CreateTexture(const std::uint8_t* rgba_pixels, std::uint32_t width,
                                           std::uint32_t height) noexcept {
    if (!IsInitialized()) return {};
    return impl_->CreateTextureInternal(rgba_pixels, width, height);
}

bool VulkanBackend::DestroyTexture(TextureHandle texture) noexcept {
    if (!IsInitialized() || !texture.IsValid()) return false;
    auto& s = *impl_;
    if (texture.index >= s.textures.size()) return false;
    // Never allow callers to destroy the internal fallback texture.
    if (texture.index == s.default_white_texture.index &&
        texture.generation == s.default_white_texture.generation)
        return false;
    auto& slot = s.textures[texture.index];
    if (!slot.alive || slot.generation != texture.generation) return false;
    if (vkDeviceWaitIdle(s.device) != VK_SUCCESS) return false;
    if (slot.descriptor_set) vkFreeDescriptorSets(s.device, s.descriptor_pool, 1, &slot.descriptor_set);
    if (slot.view) vkDestroyImageView(s.device, slot.view, nullptr);
    if (slot.image) vkDestroyImage(s.device, slot.image, nullptr);
    if (slot.memory) vkFreeMemory(s.device, slot.memory, nullptr);
    slot.descriptor_set = VK_NULL_HANDLE;
    slot.view = VK_NULL_HANDLE;
    slot.image = VK_NULL_HANDLE;
    slot.memory = VK_NULL_HANDLE;
    slot.width = slot.height = 0;
    slot.alive = false;
    ++slot.generation;
    if (slot.generation == 0) ++slot.generation;
    s.free_textures.push_back(texture.index);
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

    for (std::size_t i = 0; i < 16; ++i)
        if (!std::isfinite(view_projection[i])) return false;

    auto& s = *impl_;
    std::vector<BatchDrawItem> batch;
    try {
        batch.reserve(draw_count);
        for (std::uint32_t i = 0; i < draw_count; ++i) {
            if (!draws[i].mesh.IsValid() || draws[i].mesh.index >= s.meshes.size()) return false;
            const auto& slot = s.meshes[draws[i].mesh.index];
            if (!slot.alive || slot.generation != draws[i].mesh.generation ||
                slot.index_count == 0) return false;
            const VkDescriptorSet descriptor = s.ResolveTextureDescriptor(draws[i].texture);
            if (!descriptor) return false;
            for (std::size_t m = 0; m < 16; ++m)
                if (!std::isfinite(draws[i].model[m])) return false;
            for (std::size_t c = 0; c < 4; ++c)
                if (!valid_color(draws[i].base_color[c])) return false;
            BatchDrawItem item{};
            item.vertex_buffer = slot.vertex_buffer;
            item.index_buffer = slot.index_buffer;
            item.descriptor_set = descriptor;
            item.index_count = slot.index_count;
            item.pipeline = draws[i].overlay2d ? s.overlay_pipeline : s.pipeline;
            MultiplyMat4(view_projection, draws[i].model.data(), item.constants.mvp);
            for (std::size_t c = 0; c < 4; ++c)
                item.constants.base_color[c] = draws[i].base_color[c];
            FillTonemapParams(tonemap_settings_, draws[i].overlay2d,
                              item.constants.tonemap_params);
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
        {vertices[0].x, vertices[0].y, 0.0f, vertices[0].r, vertices[0].g, vertices[0].b, 0.0f, 0.0f},
        {vertices[1].x, vertices[1].y, 0.0f, vertices[1].r, vertices[1].g, vertices[1].b, 0.0f, 0.0f},
        {vertices[2].x, vertices[2].y, 0.0f, vertices[2].r, vertices[2].g, vertices[2].b, 0.0f, 0.0f}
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
