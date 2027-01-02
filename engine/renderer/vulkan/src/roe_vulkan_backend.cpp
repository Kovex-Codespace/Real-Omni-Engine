#include "roe_vulkan_backend.h"
#include "roe_omni_gi_screen.h"
#include "roe_swapchain_selection.h"
#include "roe_triangle_frag_spv.h"
#include "roe_triangle_vert_spv.h"
#include "roe_fullscreen_vert_spv.h"
#include "roe_bloom_composite_frag_spv.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <type_traits>
#include <vector>

// SPIR-V is embedded at build time (cmake/EmbedSpirv.cmake) so the
// distributed binary renders without shader files or the build folder.
static_assert(kRoetriangle_vertSpv[0] == 0x07230203u, "embedded vertex SPIR-V magic");
static_assert(kRoetriangle_fragSpv[0] == 0x07230203u, "embedded fragment SPIR-V magic");
static_assert(kRoefullscreen_vertSpv[0] == 0x07230203u, "embedded fullscreen SPIR-V magic");
static_assert(kRoebloom_composite_fragSpv[0] == 0x07230203u, "embedded bloom SPIR-V magic");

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

namespace {
void InvertMat4(const float* in, float* out) noexcept;
} // namespace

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
    // v0.8 post-processing: bloom composite pass and height fog uniforms.
    PostProcessSettings post_settings{};
    // Omni-GI probe layer (CPU-measured, uploaded for the composite).
    OmniGiSettings omni_settings{};
    std::vector<OmniGiProbe> omni_probes;
    // Automatic loop: when enabled, each draw submission rebuilds the
    // analytic GI scene from the draws and refreshes omni_probes.
    OmniGiAutoSystem omni_auto;
    bool omni_auto_enabled = false;
    OmniGiAutoStats omni_auto_stats{};
    VkBuffer omni_probe_buffer = VK_NULL_HANDLE;
    VkDeviceMemory omni_probe_memory = VK_NULL_HANDLE;
    void* omni_probe_mapped = nullptr;
    VkBuffer omni_grid_buffer = VK_NULL_HANDLE;
    VkDeviceMemory omni_grid_memory = VK_NULL_HANDLE;
    void* omni_grid_mapped = nullptr;
    bool omni_probes_dirty = true;
    std::uint32_t omni_packed_count = 0;
    OmniGiVec3 omni_grid_origin{0.0f, 0.0f, 0.0f};
    float omni_grid_cell_size = 3.0f;
    std::array<std::uint32_t, 3> omni_grid_dims{0, 0, 0};
    bool OmniGiEnabled() const noexcept {
        return omni_settings.quality != OmniGiQuality::Off &&
               !omni_probes.empty();
    }
    void UploadOmniGiProbes() noexcept {
        if (!omni_probes_dirty || !omni_probe_mapped || !omni_grid_mapped)
            return;
        OmniGiPackedProbes packed;
        try {
            // Probes packed in grid-cell order; the shader checks 27
            // neighbouring cells per pixel instead of scanning the
            // whole field, so the Recommended cap could rise to 128
            // under the same ray budget. Frame cost is unmeasured.
            const std::size_t cap =
                OmniGiScreenProbeCap(omni_settings.quality);
            const float radius = OmniGiInfluenceRadius(omni_settings);
            packed = PackOmniGiProbesWithGrid(omni_probes, cap, radius);
        } catch (...) {
            return; // keep previous upload; retry next frame
        }
        omni_packed_count = static_cast<std::uint32_t>(packed.probes.size());
        omni_grid_origin = packed.origin;
        omni_grid_cell_size = packed.cell_size;
        omni_grid_dims = packed.dims;
        if (!packed.probes.empty())
            std::memcpy(omni_probe_mapped, packed.probes.data(),
                        packed.probes.size() * sizeof(OmniGiGpuProbe));
        std::memset(omni_grid_mapped, 0,
                    sizeof(std::uint32_t) * 2 * 4096);
        if (!packed.cells.empty())
            std::memcpy(omni_grid_mapped, packed.cells.data(),
                        std::min<std::size_t>(packed.cells.size(), 4096) *
                            sizeof(std::uint32_t) * 2);
        omni_probes_dirty = false;
    }
    // Automatic loop frame: rebuild the GI scene from this frame's
    // draws (sampled exact triangles per mesh, bounding box for
    // bounds/culling and as cap fallback; albedo = base color times
    // vertex color; overlay sprites excluded), measure
    // under budget and stage the probes for upload. Invalid draws
    // skip the update entirely; the caller's own validation then
    // rejects the frame exactly as before. Allocation failure keeps
    // the previous probes and retries next frame.
    void UpdateOmniGiAuto(const MeshDraw* draws, std::uint32_t draw_count,
                          const PbrSettings& pbr,
                          const float* view_projection = nullptr) noexcept {
        if (!omni_auto_enabled) return;
        // Camera focus from the inverse view-projection: unproject
        // the screen center at near and far depth. Visible probes
        // then win the update budget; unseen ones go coarse.
        if (view_projection) {
            float inv[16];
            InvertMat4(view_projection, inv);
            auto unproject = [&inv](float z, OmniGiVec3& out) {
                const float w = inv[3 * 4 + 3] * 1.0f + inv[2 * 4 + 3] * z;
                if (std::abs(w) < 1e-8f) return false;
                for (int axis = 0; axis < 3; ++axis)
                    out[axis] = (inv[2 * 4 + axis] * z + inv[3 * 4 + axis]) / w;
                return std::isfinite(out[0]) && std::isfinite(out[1]) &&
                       std::isfinite(out[2]);
            };
            OmniGiVec3 near_point{}, far_point{};
            if (unproject(0.0f, near_point) && unproject(1.0f, far_point)) {
                OmniGiViewFocus focus{};
                focus.position = near_point;
                for (int axis = 0; axis < 3; ++axis)
                    focus.forward[axis] = far_point[axis] - near_point[axis];
                focus.valid = true;
                omni_auto.SetViewFocus(focus);
            }
        }
        try {
            OmniGiAutoScene scene;
            scene.directional_direction = pbr.light_direction;
            scene.directional_intensity = pbr.light_intensity;
            scene.ambient = kPbrAmbientIntensity;
            scene.environment = {clear_color[0], clear_color[1],
                                 clear_color[2]};
            for (std::uint32_t i = 0; i < draw_count; ++i) {
                const MeshDraw& draw = draws[i];
                if (!draw.mesh.IsValid() || draw.mesh.index >= meshes.size())
                    return;
                const MeshSlot& slot = meshes[draw.mesh.index];
                if (!slot.alive || slot.generation != draw.mesh.generation)
                    return;
                for (std::size_t m = 0; m < 16; ++m)
                    if (!std::isfinite(draw.model[m])) return;
                if (draw.overlay2d) continue;
                if (scene.boxes.size() >= kOmniGiAutoMaxBoxes) continue;
                // Exact triangles when the whole sampled subset fits
                // the scene cap; otherwise the bounding box answers
                // (never both, which would double-occlude).
                const bool use_triangles =
                    !slot.gi_triangles.empty() &&
                    scene.triangles.size() + slot.gi_triangles.size() <=
                        kOmniGiAutoMaxTriangles;
                if (use_triangles) {
                    for (const auto& local_tri : slot.gi_triangles) {
                        OmniGiAutoTriangle tri{};
                        for (int corner = 0; corner < 3; ++corner) {
                            const auto& local = local_tri.vertices[corner];
                            for (int axis = 0; axis < 3; ++axis)
                                tri.vertices[corner][axis] =
                                    draw.model[axis] * local[0] +
                                    draw.model[4 + axis] * local[1] +
                                    draw.model[8 + axis] * local[2] +
                                    draw.model[12 + axis];
                        }
                        for (int c = 0; c < 3; ++c)
                            tri.albedo[c] =
                                std::clamp(draw.base_color[c], 0.0f, 1.0f) *
                                local_tri.color[c];
                        scene.triangles.push_back(tri);
                    }
                }
                OmniGiAutoBox box;
                box.occludes = !use_triangles;
                bool first = true;
                for (int corner = 0; corner < 8; ++corner) {
                    const std::array<float, 3> local{
                        (corner & 1) ? slot.bounds_max[0] : slot.bounds_min[0],
                        (corner & 2) ? slot.bounds_max[1] : slot.bounds_min[1],
                        (corner & 4) ? slot.bounds_max[2] : slot.bounds_min[2]};
                    // Column-major model matrix, translation at 12..14.
                    std::array<float, 3> world{};
                    for (int axis = 0; axis < 3; ++axis)
                        world[axis] = draw.model[axis] * local[0] +
                                      draw.model[4 + axis] * local[1] +
                                      draw.model[8 + axis] * local[2] +
                                      draw.model[12 + axis];
                    if (first) {
                        box.min = world;
                        box.max = world;
                        first = false;
                    } else {
                        for (int axis = 0; axis < 3; ++axis) {
                            box.min[axis] =
                                std::min(box.min[axis], world[axis]);
                            box.max[axis] =
                                std::max(box.max[axis], world[axis]);
                        }
                    }
                }
                for (int c = 0; c < 3; ++c)
                    box.albedo[c] = std::clamp(draw.base_color[c], 0.0f, 1.0f) *
                                    slot.average_color[c];
                scene.boxes.push_back(box);
            }
            omni_auto_stats = omni_auto.Frame(scene);
            omni_settings = omni_auto.settings();
            omni_probes.assign(omni_auto.probes().begin(),
                               omni_auto.probes().end());
            omni_probes_dirty = true;
        } catch (...) {
            return;
        }
    }
    std::array<float, 4> clear_color{0.0f, 0.0f, 0.0f, 1.0f};
    VkDescriptorSetLayout post_ubo_layout = VK_NULL_HANDLE;
    VkDescriptorSet post_ubo_set = VK_NULL_HANDLE;
    VkBuffer post_ubo_buffer = VK_NULL_HANDLE;
    VkDeviceMemory post_ubo_memory = VK_NULL_HANDLE;
    void* post_ubo_mapped = nullptr;
    VkPipelineLayout post_pipeline_layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout composite_set_layout = VK_NULL_HANDLE;
    VkSampler depth_sampler = VK_NULL_HANDLE;
    VkRenderPass bloom_scene_render_pass = VK_NULL_HANDLE;
    VkPipeline bloom_scene_pipeline = VK_NULL_HANDLE;
    VkImage bloom_scene_image = VK_NULL_HANDLE;
    VkDeviceMemory bloom_scene_memory = VK_NULL_HANDLE;
    VkImageView bloom_scene_view = VK_NULL_HANDLE;
    // Material albedo (second scene attachment) for the Omni-GI
    // composite: rgb = true albedo, a = 1 drawn / 0 cleared.
    VkImage bloom_albedo_image = VK_NULL_HANDLE;
    VkDeviceMemory bloom_albedo_memory = VK_NULL_HANDLE;
    VkImageView bloom_albedo_view = VK_NULL_HANDLE;
    VkFramebuffer bloom_scene_framebuffer = VK_NULL_HANDLE;
    VkRenderPass bloom_composite_render_pass = VK_NULL_HANDLE;
    VkPipeline bloom_composite_pipeline = VK_NULL_HANDLE;
    VkFramebuffer bloom_composite_framebuffer = VK_NULL_HANDLE;
    // 2D overlay (sprites/HUD) drawn AFTER the composite pass, loading the
    // composited image, so fog/bloom/ACES never touch authored 2D colors.
    VkRenderPass overlay_after_composite_render_pass = VK_NULL_HANDLE;
    VkPipeline overlay_after_composite_pipeline = VK_NULL_HANDLE;
    VkFramebuffer overlay_after_composite_framebuffer = VK_NULL_HANDLE;
    VkDescriptorSet bloom_scene_descriptor = VK_NULL_HANDLE;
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
        // Local bounds + average vertex color, kept for the Omni-GI
        // automatic scene, plus a stride-sampled subset of the real
        // triangles (at most 1024 per mesh) so GI occlusion/bounce
        // follows concave and rotated detail instead of the bounding
        // box. The box remains for bounds/culling and as fallback
        // when the scene triangle cap is full.
        std::array<float, 3> bounds_min{0.0f, 0.0f, 0.0f};
        std::array<float, 3> bounds_max{0.0f, 0.0f, 0.0f};
        std::array<float, 3> average_color{1.0f, 1.0f, 1.0f};
        struct GiTriangle {
            std::array<std::array<float, 3>, 3> vertices{};
            std::array<float, 3> color{1.0f, 1.0f, 1.0f};
        };
        std::vector<GiTriangle> gi_triangles;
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
    VkRenderPass present_scene_render_pass = VK_NULL_HANDLE;
    VkPipeline present_scene_pipeline = VK_NULL_HANDLE;
    VkRenderPass present_composite_render_pass = VK_NULL_HANDLE;
    VkPipeline present_composite_pipeline = VK_NULL_HANDLE;
    VkRenderPass present_overlay_after_composite_render_pass = VK_NULL_HANDLE;
    VkPipeline present_overlay_after_composite_pipeline = VK_NULL_HANDLE;
    std::vector<VkImage> present_scene_images;
    std::vector<VkDeviceMemory> present_scene_memory;
    std::vector<VkImageView> present_scene_views;
    std::vector<VkImage> present_albedo_images;
    std::vector<VkDeviceMemory> present_albedo_memory;
    std::vector<VkImageView> present_albedo_views;
    std::vector<VkFramebuffer> present_scene_framebuffers;
    std::vector<VkFramebuffer> present_composite_framebuffers;
    std::vector<VkFramebuffer> present_overlay_after_composite_framebuffers;
    std::vector<VkDescriptorSet> present_scene_descriptors;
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

        // Set 1 holds per-frame post-process uniforms (inverse view-projection
        // for world-space height fog and the fog parameters).
        VkDescriptorSetLayoutBinding post_binding{};
        post_binding.binding = 0;
        post_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        post_binding.descriptorCount = 1;
        post_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo post_set_info{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        post_set_info.bindingCount = 1;
        post_set_info.pBindings = &post_binding;
        if (vkCreateDescriptorSetLayout(device, &post_set_info, nullptr, &post_ubo_layout) !=
            VK_SUCCESS)
            return false;

        // Composite pass layout: binding 0 scene color, binding 1 scene
        // depth, binding 2 post-process uniforms (volumetric fog),
        // binding 3 Omni-GI probes (storage buffer, CPU-measured),
        // binding 4 Omni-GI probe grid cell table, binding 5 material
        // albedo (second scene attachment, for exact Omni-GI bounce).
        VkDescriptorSetLayoutBinding composite_bindings[6]{};
        for (int i = 0; i < 2; ++i) {
            composite_bindings[i].binding = static_cast<std::uint32_t>(i);
            composite_bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            composite_bindings[i].descriptorCount = 1;
            composite_bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        composite_bindings[2].binding = 2;
        composite_bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        composite_bindings[2].descriptorCount = 1;
        composite_bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        composite_bindings[3].binding = 3;
        composite_bindings[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        composite_bindings[3].descriptorCount = 1;
        composite_bindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        composite_bindings[4].binding = 4;
        composite_bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        composite_bindings[4].descriptorCount = 1;
        composite_bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        composite_bindings[5].binding = 5;
        composite_bindings[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        composite_bindings[5].descriptorCount = 1;
        composite_bindings[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo composite_set_info{
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        composite_set_info.bindingCount = 6;
        composite_set_info.pBindings = composite_bindings;
        if (vkCreateDescriptorSetLayout(device, &composite_set_info, nullptr,
                                        &composite_set_layout) != VK_SUCCESS)
            return false;

        VkDescriptorPoolSize pool_sizes[3]{};
        pool_sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pool_sizes[0].descriptorCount = kMaxTextures + 64;
        pool_sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        // Scene-pass post set plus one composite set per swapchain image
        // and the offscreen composite set, all sharing the post UBO.
        pool_sizes[1].descriptorCount = 64;
        pool_sizes[2].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        pool_sizes[2].descriptorCount = 64;
        VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = kMaxTextures + 64;
        pool_info.poolSizeCount = 3;
        pool_info.pPoolSizes = pool_sizes;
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
        if (vkCreateSampler(device, &sampler_info, nullptr, &texture_sampler) != VK_SUCCESS)
            return false;
        // Depth sampling uses nearest filtering so arbitrary formats never need
        // linear depth filtering support.
        VkSamplerCreateInfo depth_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        depth_info.magFilter = VK_FILTER_NEAREST;
        depth_info.minFilter = VK_FILTER_NEAREST;
        depth_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        depth_info.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
        depth_info.unnormalizedCoordinates = VK_FALSE;
        depth_info.compareEnable = VK_FALSE;
        depth_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        return vkCreateSampler(device, &depth_info, nullptr, &depth_sampler) == VK_SUCCESS;
    }

    bool CreatePipelineLayout() noexcept {
        VkPushConstantRange draw_range{};
        draw_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        draw_range.offset = 0;
        draw_range.size = sizeof(float) * 32; // mvp (64B) + baseColor (16B) + tonemapParams (16B) + fogScale (4B) + PBR (28B) = 128B, the guaranteed limit
        const VkDescriptorSetLayout set_layouts[2] = {descriptor_set_layout, post_ubo_layout};
        VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout_info.setLayoutCount = 2;
        layout_info.pSetLayouts = set_layouts;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &draw_range;
        if (vkCreatePipelineLayout(device, &layout_info, nullptr, &pipeline_layout) != VK_SUCCESS)
            return false;
        // Full-screen bloom composite layout: set 0 is the sampled scene image,
        // push constants hold bloom vec4 (intensity, threshold, radiusPx,
        // enabled) plus tonemap vec4 (exposure, mode, 0, 0): ACES runs here,
        // after fog and bloom, as the final output stage.
        VkPushConstantRange bloom_range{};
        bloom_range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bloom_range.offset = 0;
        bloom_range.size = sizeof(float) * 32;
        VkPipelineLayoutCreateInfo post_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        post_info.setLayoutCount = 1;
        post_info.pSetLayouts = &composite_set_layout;
        post_info.pushConstantRangeCount = 1;
        post_info.pPushConstantRanges = &bloom_range;
        return vkCreatePipelineLayout(device, &post_info, nullptr, &post_pipeline_layout) ==
               VK_SUCCESS;
    }

    bool CreatePostResources() noexcept {
        constexpr VkDeviceSize kUniformSize = sizeof(float) * 60; // invVP(16) + fog(8) + volumetric fog(20) + omni-gi(16)
        VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        buffer_info.size = kUniformSize;
        buffer_info.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &buffer_info, nullptr, &post_ubo_buffer) != VK_SUCCESS)
            return false;
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device, post_ubo_buffer, &req);
        const auto type = FindMemoryType(
            req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type == UINT32_MAX) return false;
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = type;
        if (vkAllocateMemory(device, &alloc, nullptr, &post_ubo_memory) != VK_SUCCESS ||
            vkBindBufferMemory(device, post_ubo_buffer, post_ubo_memory, 0) != VK_SUCCESS)
            return false;
        if (vkMapMemory(device, post_ubo_memory, 0, kUniformSize, 0, &post_ubo_mapped) !=
            VK_SUCCESS)
            return false;
        std::memset(post_ubo_mapped, 0, static_cast<std::size_t>(kUniformSize));
        VkDescriptorSetAllocateInfo set_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        set_alloc.descriptorPool = descriptor_pool;
        set_alloc.descriptorSetCount = 1;
        set_alloc.pSetLayouts = &post_ubo_layout;
        if (vkAllocateDescriptorSets(device, &set_alloc, &post_ubo_set) != VK_SUCCESS)
            return false;
        VkDescriptorBufferInfo buffer_info_desc{post_ubo_buffer, 0, kUniformSize};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = post_ubo_set;
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo = &buffer_info_desc;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
        // Omni-GI probe storage buffer, host-visible so CPU measurements
        // upload with a memcpy. Sized for the screen cap, not the field.
        constexpr VkDeviceSize kProbeSize =
            sizeof(OmniGiGpuProbe) * kOmniGiMaxScreenProbes;
        VkBufferCreateInfo probe_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        probe_info.size = kProbeSize;
        probe_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        probe_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &probe_info, nullptr, &omni_probe_buffer) !=
            VK_SUCCESS)
            return false;
        VkMemoryRequirements probe_req{};
        vkGetBufferMemoryRequirements(device, omni_probe_buffer, &probe_req);
        const auto probe_type = FindMemoryType(
            probe_req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (probe_type == UINT32_MAX) return false;
        VkMemoryAllocateInfo probe_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        probe_alloc.allocationSize = probe_req.size;
        probe_alloc.memoryTypeIndex = probe_type;
        if (vkAllocateMemory(device, &probe_alloc, nullptr,
                             &omni_probe_memory) != VK_SUCCESS ||
            vkBindBufferMemory(device, omni_probe_buffer, omni_probe_memory,
                               0) != VK_SUCCESS)
            return false;
        if (vkMapMemory(device, omni_probe_memory, 0, kProbeSize, 0,
                        &omni_probe_mapped) != VK_SUCCESS)
            return false;
        std::memset(omni_probe_mapped, 0, static_cast<std::size_t>(kProbeSize));
        // Omni-GI probe grid cell table: 16^3 cells of (start, count).
        constexpr VkDeviceSize kGridSize = sizeof(std::uint32_t) * 2 * 4096;
        VkBufferCreateInfo grid_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        grid_info.size = kGridSize;
        grid_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        grid_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(device, &grid_info, nullptr, &omni_grid_buffer) !=
            VK_SUCCESS)
            return false;
        VkMemoryRequirements grid_req{};
        vkGetBufferMemoryRequirements(device, omni_grid_buffer, &grid_req);
        const auto grid_type = FindMemoryType(
            grid_req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (grid_type == UINT32_MAX) return false;
        VkMemoryAllocateInfo grid_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        grid_alloc.allocationSize = grid_req.size;
        grid_alloc.memoryTypeIndex = grid_type;
        if (vkAllocateMemory(device, &grid_alloc, nullptr,
                             &omni_grid_memory) != VK_SUCCESS ||
            vkBindBufferMemory(device, omni_grid_buffer, omni_grid_memory,
                               0) != VK_SUCCESS)
            return false;
        if (vkMapMemory(device, omni_grid_memory, 0, kGridSize, 0,
                        &omni_grid_mapped) != VK_SUCCESS)
            return false;
        std::memset(omni_grid_mapped, 0, static_cast<std::size_t>(kGridSize));
        omni_probes_dirty = true;
        return true;
    }

    void UpdatePostUniforms(const float* view_projection) noexcept;

    bool CreatePostPipeline(VkFormat color_format, VkAttachmentLoadOp load_op,
                            VkImageLayout initial_layout, VkImageLayout final_layout,
                            VkRenderPass& out_render_pass, VkPipeline& out_pipeline) noexcept {
        VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        module_info.codeSize = sizeof(kRoefullscreen_vertSpv);
        module_info.pCode = kRoefullscreen_vertSpv;
        VkShaderModule vertex_module = VK_NULL_HANDLE, fragment_module = VK_NULL_HANDLE;
        if (vkCreateShaderModule(device, &module_info, nullptr, &vertex_module) != VK_SUCCESS)
            return false;
        module_info.codeSize = sizeof(kRoebloom_composite_fragSpv);
        module_info.pCode = kRoebloom_composite_fragSpv;
        if (vkCreateShaderModule(device, &module_info, nullptr, &fragment_module) != VK_SUCCESS) {
            vkDestroyShaderModule(device, vertex_module, nullptr);
            return false;
        }
        VkAttachmentDescription attachment{};
        attachment.format = color_format;
        attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        attachment.loadOp = load_op;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachment.initialLayout = initial_layout;
        attachment.finalLayout = final_layout;
        VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color_ref;
        VkSubpassDependency dependencies[2]{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        pass_info.attachmentCount = 1;
        pass_info.pAttachments = &attachment;
        pass_info.subpassCount = 1;
        pass_info.pSubpasses = &subpass;
        pass_info.dependencyCount = 2;
        pass_info.pDependencies = dependencies;
        bool ok = vkCreateRenderPass(device, &pass_info, nullptr, &out_render_pass) == VK_SUCCESS;
        VkPipelineShaderStageCreateInfo stages[2]{};
        for (auto& stage : stages) stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vertex_input{
            VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly{
            VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{
            VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{
            VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisample{
            VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend_attachment{};
        blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blend{
            VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &blend_attachment;
        const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{
            VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamic_states;
        if (ok) {
            VkGraphicsPipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            pipeline_info.stageCount = 2;
            pipeline_info.pStages = stages;
            pipeline_info.pVertexInputState = &vertex_input;
            pipeline_info.pInputAssemblyState = &assembly;
            pipeline_info.pViewportState = &viewport;
            pipeline_info.pRasterizationState = &raster;
            pipeline_info.pMultisampleState = &multisample;
            pipeline_info.pColorBlendState = &blend;
            pipeline_info.pDynamicState = &dynamic;
            pipeline_info.layout = post_pipeline_layout;
            pipeline_info.renderPass = out_render_pass;
            pipeline_info.subpass = 0;
            ok = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                           &out_pipeline) == VK_SUCCESS;
        }
        vkDestroyShaderModule(device, fragment_module, nullptr);
        vkDestroyShaderModule(device, vertex_module, nullptr);
        return ok;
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
                                bool create_render_pass = true,
                                bool albedo_attachment = false) noexcept {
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

        // With albedo_attachment the scene pass writes material albedo
        // as a second color attachment (index 1, depth moves to 2)
        // for the Omni-GI composite; other passes keep color+depth
        // and the shader's albedo output is discarded there.
        VkAttachmentDescription attachments[3]{};
        attachments[0].format = color_format;
        attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[0].loadOp = load_op;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[0].initialLayout = initial_layout;
        attachments[0].finalLayout = final_layout;
        const std::uint32_t depth_index = albedo_attachment ? 2u : 1u;
        if (albedo_attachment) {
            attachments[1].format = VK_FORMAT_R8G8B8A8_UNORM;
            attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
            attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachments[1].finalLayout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        auto& depth_attachment = attachments[depth_index];
        depth_attachment.format = depth_format;
        depth_attachment.samples = VK_SAMPLE_COUNT_1_BIT;
        depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depth_attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        const bool depth_readable =
            final_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        depth_attachment.storeOp = depth_readable
            ? VK_ATTACHMENT_STORE_OP_STORE
            : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth_attachment.finalLayout = depth_readable
            ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
            : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference color_refs[2] = {
            {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
            {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
        VkAttachmentReference depth_ref{
            depth_index, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = albedo_attachment ? 2u : 1u;
        subpass.pColorAttachments = color_refs;
        subpass.pDepthStencilAttachment = &depth_ref;
        VkSubpassDependency dependencies[2]{};
        dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[0].dstSubpass = 0;
        dependencies[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependencies[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        // Composite scene passes end in SHADER_READ_ONLY_OPTIMAL so the
        // composite shader can sample scene color and depth; make both writes
        // visible to the fragment shader.
        dependencies[1].srcSubpass = 0;
        dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        pass_info.attachmentCount = albedo_attachment ? 3u : 2u;
        pass_info.pAttachments = attachments;
        pass_info.subpassCount = 1;
        pass_info.pSubpasses = &subpass;
        pass_info.dependencyCount =
            final_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ? 2u : 1u;
        pass_info.pDependencies = dependencies;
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
        VkPipelineColorBlendAttachmentState blend_attachments[2] = {
            blend_attachment, blend_attachment};
        if (albedo_attachment) blend_attachments[1].blendEnable = VK_FALSE;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = albedo_attachment ? 2u : 1u;
        blend.pAttachments = blend_attachments;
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
            for (auto fb : present_composite_framebuffers) if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            for (auto fb : present_overlay_after_composite_framebuffers) if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            for (auto fb : present_scene_framebuffers) if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            for (auto fb : swapchain_framebuffers) if (fb) vkDestroyFramebuffer(device, fb, nullptr);
            for (auto view : present_depth_views) if (view) vkDestroyImageView(device, view, nullptr);
            for (auto image : present_depth_images) if (image) vkDestroyImage(device, image, nullptr);
            for (auto memory : present_depth_memory) if (memory) vkFreeMemory(device, memory, nullptr);
            for (auto view : present_scene_views) if (view) vkDestroyImageView(device, view, nullptr);
            for (auto image : present_scene_images) if (image) vkDestroyImage(device, image, nullptr);
            for (auto memory : present_scene_memory) if (memory) vkFreeMemory(device, memory, nullptr);
            for (auto view : present_albedo_views) if (view) vkDestroyImageView(device, view, nullptr);
            for (auto image : present_albedo_images) if (image) vkDestroyImage(device, image, nullptr);
            for (auto memory : present_albedo_memory) if (memory) vkFreeMemory(device, memory, nullptr);
            for (auto view : swapchain_views) if (view) vkDestroyImageView(device, view, nullptr);
            if (descriptor_pool) {
                for (auto set : present_scene_descriptors)
                    if (set) vkFreeDescriptorSets(device, descriptor_pool, 1, &set);
            }
            for (auto sem : render_finished) if (sem) vkDestroySemaphore(device, sem, nullptr);
            if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
        }
        swapchain = VK_NULL_HANDLE;
        swapchain_images.clear(); swapchain_views.clear(); swapchain_framebuffers.clear();
        present_depth_images.clear(); present_depth_memory.clear(); present_depth_views.clear();
        present_scene_images.clear(); present_scene_memory.clear(); present_scene_views.clear();
        present_albedo_images.clear(); present_albedo_memory.clear(); present_albedo_views.clear();
        present_scene_framebuffers.clear(); present_composite_framebuffers.clear();
        present_overlay_after_composite_framebuffers.clear();
        present_scene_descriptors.clear();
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
            if (present_scene_pipeline) vkDestroyPipeline(device, present_scene_pipeline, nullptr);
            if (present_scene_render_pass) vkDestroyRenderPass(device, present_scene_render_pass, nullptr);
            if (present_composite_pipeline) vkDestroyPipeline(device, present_composite_pipeline, nullptr);
            if (present_composite_render_pass) vkDestroyRenderPass(device, present_composite_render_pass, nullptr);
            if (present_overlay_after_composite_pipeline) vkDestroyPipeline(device, present_overlay_after_composite_pipeline, nullptr);
            if (present_overlay_after_composite_render_pass) vkDestroyRenderPass(device, present_overlay_after_composite_render_pass, nullptr);
            present_pipeline = VK_NULL_HANDLE; present_overlay_pipeline = VK_NULL_HANDLE;
            present_render_pass = VK_NULL_HANDLE;
            present_scene_render_pass = VK_NULL_HANDLE;
            present_composite_pipeline = VK_NULL_HANDLE; present_composite_render_pass = VK_NULL_HANDLE;
            present_overlay_after_composite_pipeline = VK_NULL_HANDLE;
            present_overlay_after_composite_render_pass = VK_NULL_HANDLE;
            if (!CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        present_render_pass, present_pipeline) ||
                !CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        present_render_pass, present_overlay_pipeline, true,
                                        false) ||
                !CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        present_scene_render_pass, present_scene_pipeline,
                                        false, true, true) ||
                !CreatePostPipeline(format, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                    VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                    present_composite_render_pass, present_composite_pipeline) ||
                // Overlay after composite: LOAD the composited swapchain
                // image (already PRESENT_SRC) and present it again.
                !CreateGraphicsPipeline(format, VK_ATTACHMENT_LOAD_OP_LOAD,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                        present_overlay_after_composite_render_pass,
                                        present_overlay_after_composite_pipeline, true))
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
        present_scene_images.assign(image_count, VK_NULL_HANDLE);
        present_scene_memory.assign(image_count, VK_NULL_HANDLE);
        present_scene_views.assign(image_count, VK_NULL_HANDLE);
        present_albedo_images.assign(image_count, VK_NULL_HANDLE);
        present_albedo_memory.assign(image_count, VK_NULL_HANDLE);
        present_albedo_views.assign(image_count, VK_NULL_HANDLE);
        present_scene_framebuffers.assign(image_count, VK_NULL_HANDLE);
        present_composite_framebuffers.assign(image_count, VK_NULL_HANDLE);
        present_overlay_after_composite_framebuffers.assign(image_count, VK_NULL_HANDLE);
        present_scene_descriptors.assign(image_count, VK_NULL_HANDLE);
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
            depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                          VK_IMAGE_USAGE_SAMPLED_BIT;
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
            // Intermediate scene color for the bloom composite pass.
            VkImageCreateInfo scene{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            scene.imageType = VK_IMAGE_TYPE_2D;
            scene.format = format;
            scene.extent = {extent.width, extent.height, 1};
            scene.mipLevels = 1; scene.arrayLayers = 1;
            scene.samples = VK_SAMPLE_COUNT_1_BIT;
            scene.tiling = VK_IMAGE_TILING_OPTIMAL;
            scene.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            scene.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            scene.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(device, &scene, nullptr, &present_scene_images[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkMemoryRequirements scene_req{};
            vkGetImageMemoryRequirements(device, present_scene_images[i], &scene_req);
            auto scene_type = FindMemoryType(scene_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (scene_type == UINT32_MAX) scene_type = FindMemoryType(scene_req.memoryTypeBits, 0);
            if (scene_type == UINT32_MAX) { DestroySwapchain(); return false; }
            VkMemoryAllocateInfo scene_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            scene_alloc.allocationSize = scene_req.size; scene_alloc.memoryTypeIndex = scene_type;
            if (vkAllocateMemory(device, &scene_alloc, nullptr, &present_scene_memory[i]) != VK_SUCCESS ||
                vkBindImageMemory(device, present_scene_images[i], present_scene_memory[i], 0) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageViewCreateInfo scene_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            scene_view.image = present_scene_images[i];
            scene_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            scene_view.format = format;
            scene_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            scene_view.subresourceRange.levelCount = 1;
            scene_view.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device, &scene_view, nullptr, &present_scene_views[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            // Material albedo image (Omni-GI composite, binding 5).
            VkImageCreateInfo albedo = scene;
            albedo.format = VK_FORMAT_R8G8B8A8_UNORM;
            if (vkCreateImage(device, &albedo, nullptr, &present_albedo_images[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkMemoryRequirements albedo_req{};
            vkGetImageMemoryRequirements(device, present_albedo_images[i], &albedo_req);
            auto albedo_type = FindMemoryType(albedo_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (albedo_type == UINT32_MAX) albedo_type = FindMemoryType(albedo_req.memoryTypeBits, 0);
            if (albedo_type == UINT32_MAX) { DestroySwapchain(); return false; }
            VkMemoryAllocateInfo albedo_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            albedo_alloc.allocationSize = albedo_req.size; albedo_alloc.memoryTypeIndex = albedo_type;
            if (vkAllocateMemory(device, &albedo_alloc, nullptr, &present_albedo_memory[i]) != VK_SUCCESS ||
                vkBindImageMemory(device, present_albedo_images[i], present_albedo_memory[i], 0) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageViewCreateInfo albedo_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            albedo_view.image = present_albedo_images[i];
            albedo_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            albedo_view.format = VK_FORMAT_R8G8B8A8_UNORM;
            albedo_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            albedo_view.subresourceRange.levelCount = 1;
            albedo_view.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device, &albedo_view, nullptr, &present_albedo_views[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageView scene_attachments[] = {present_scene_views[i],
                                               present_albedo_views[i],
                                               present_depth_views[i]};
            VkFramebufferCreateInfo scene_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            scene_fb.renderPass = present_scene_render_pass;
            scene_fb.attachmentCount = 3; scene_fb.pAttachments = scene_attachments;
            scene_fb.width = extent.width; scene_fb.height = extent.height; scene_fb.layers = 1;
            if (vkCreateFramebuffer(device, &scene_fb, nullptr, &present_scene_framebuffers[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageView composite_attachments[] = {swapchain_views[i]};
            VkFramebufferCreateInfo composite_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            composite_fb.renderPass = present_composite_render_pass;
            composite_fb.attachmentCount = 1; composite_fb.pAttachments = composite_attachments;
            composite_fb.width = extent.width; composite_fb.height = extent.height; composite_fb.layers = 1;
            if (vkCreateFramebuffer(device, &composite_fb, nullptr, &present_composite_framebuffers[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkImageView overlay_attachments[] = {swapchain_views[i], present_depth_views[i]};
            VkFramebufferCreateInfo overlay_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            overlay_fb.renderPass = present_overlay_after_composite_render_pass;
            overlay_fb.attachmentCount = 2; overlay_fb.pAttachments = overlay_attachments;
            overlay_fb.width = extent.width; overlay_fb.height = extent.height; overlay_fb.layers = 1;
            if (vkCreateFramebuffer(device, &overlay_fb, nullptr,
                                    &present_overlay_after_composite_framebuffers[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkDescriptorSetAllocateInfo scene_set_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            scene_set_alloc.descriptorPool = descriptor_pool;
            scene_set_alloc.descriptorSetCount = 1;
            scene_set_alloc.pSetLayouts = &composite_set_layout;
            if (vkAllocateDescriptorSets(device, &scene_set_alloc, &present_scene_descriptors[i]) != VK_SUCCESS) {
                DestroySwapchain(); return false;
            }
            VkDescriptorImageInfo scene_image_info{};
            scene_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            scene_image_info.imageView = present_scene_views[i];
            scene_image_info.sampler = texture_sampler;
            VkDescriptorImageInfo depth_image_info{};
            depth_image_info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            depth_image_info.imageView = present_depth_views[i];
            depth_image_info.sampler = depth_sampler;
            VkDescriptorBufferInfo vol_buffer_info{
                post_ubo_buffer, 0, sizeof(float) * 60};
            VkDescriptorBufferInfo probe_buffer_info{
                omni_probe_buffer, 0,
                sizeof(OmniGiGpuProbe) * kOmniGiMaxScreenProbes};
            VkDescriptorBufferInfo grid_buffer_info{
                omni_grid_buffer, 0, sizeof(std::uint32_t) * 2 * 4096};
            VkDescriptorImageInfo albedo_image_info{};
            albedo_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            albedo_image_info.imageView = present_albedo_views[i];
            albedo_image_info.sampler = texture_sampler;
            VkWriteDescriptorSet scene_writes[6]{};
            for (int b = 0; b < 6; ++b)
                scene_writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            scene_writes[0].dstSet = present_scene_descriptors[i];
            scene_writes[0].dstBinding = 0;
            scene_writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            scene_writes[0].descriptorCount = 1;
            scene_writes[0].pImageInfo = &scene_image_info;
            scene_writes[1].dstSet = present_scene_descriptors[i];
            scene_writes[1].dstBinding = 1;
            scene_writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            scene_writes[1].descriptorCount = 1;
            scene_writes[1].pImageInfo = &depth_image_info;
            scene_writes[2].dstSet = present_scene_descriptors[i];
            scene_writes[2].dstBinding = 2;
            scene_writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            scene_writes[2].descriptorCount = 1;
            scene_writes[2].pBufferInfo = &vol_buffer_info;
            scene_writes[3].dstSet = present_scene_descriptors[i];
            scene_writes[3].dstBinding = 3;
            scene_writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            scene_writes[3].descriptorCount = 1;
            scene_writes[3].pBufferInfo = &probe_buffer_info;
            scene_writes[4].dstSet = present_scene_descriptors[i];
            scene_writes[4].dstBinding = 4;
            scene_writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            scene_writes[4].descriptorCount = 1;
            scene_writes[4].pBufferInfo = &grid_buffer_info;
            scene_writes[5].dstSet = present_scene_descriptors[i];
            scene_writes[5].dstBinding = 5;
            scene_writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            scene_writes[5].descriptorCount = 1;
            scene_writes[5].pImageInfo = &albedo_image_info;
            vkUpdateDescriptorSets(device, 6, scene_writes, 0, nullptr);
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
            if (bloom_composite_framebuffer) vkDestroyFramebuffer(device, bloom_composite_framebuffer, nullptr);
            if (overlay_after_composite_framebuffer) vkDestroyFramebuffer(device, overlay_after_composite_framebuffer, nullptr);
            if (bloom_scene_framebuffer) vkDestroyFramebuffer(device, bloom_scene_framebuffer, nullptr);
            if (framebuffer) vkDestroyFramebuffer(device, framebuffer, nullptr);
            if (bloom_scene_view) vkDestroyImageView(device, bloom_scene_view, nullptr);
            if (bloom_scene_image) vkDestroyImage(device, bloom_scene_image, nullptr);
            if (bloom_scene_memory) vkFreeMemory(device, bloom_scene_memory, nullptr);
            if (bloom_albedo_view) vkDestroyImageView(device, bloom_albedo_view, nullptr);
            if (bloom_albedo_image) vkDestroyImage(device, bloom_albedo_image, nullptr);
            if (bloom_albedo_memory) vkFreeMemory(device, bloom_albedo_memory, nullptr);
            if (depth_view) vkDestroyImageView(device, depth_view, nullptr);
            if (depth_image) vkDestroyImage(device, depth_image, nullptr);
            if (depth_memory) vkFreeMemory(device, depth_memory, nullptr);
            if (image_view) vkDestroyImageView(device, image_view, nullptr);
            if (readback_buffer) vkDestroyBuffer(device, readback_buffer, nullptr);
            if (readback_memory) vkFreeMemory(device, readback_memory, nullptr);
            if (image) vkDestroyImage(device, image, nullptr);
            if (image_memory) vkFreeMemory(device, image_memory, nullptr);
            if (descriptor_pool && bloom_scene_descriptor)
                vkFreeDescriptorSets(device, descriptor_pool, 1, &bloom_scene_descriptor);
        }
        framebuffer = VK_NULL_HANDLE; image_view = VK_NULL_HANDLE;
        depth_view = VK_NULL_HANDLE; depth_image = VK_NULL_HANDLE; depth_memory = VK_NULL_HANDLE;
        readback_buffer = VK_NULL_HANDLE; readback_memory = VK_NULL_HANDLE;
        image = VK_NULL_HANDLE; image_memory = VK_NULL_HANDLE;
        bloom_scene_framebuffer = VK_NULL_HANDLE; bloom_composite_framebuffer = VK_NULL_HANDLE;
        overlay_after_composite_framebuffer = VK_NULL_HANDLE;
        bloom_scene_view = VK_NULL_HANDLE; bloom_scene_image = VK_NULL_HANDLE;
        bloom_scene_memory = VK_NULL_HANDLE; bloom_scene_descriptor = VK_NULL_HANDLE;
        bloom_albedo_view = VK_NULL_HANDLE; bloom_albedo_image = VK_NULL_HANDLE;
        bloom_albedo_memory = VK_NULL_HANDLE;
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
            if (present_scene_pipeline) vkDestroyPipeline(device, present_scene_pipeline, nullptr);
            if (present_scene_render_pass) vkDestroyRenderPass(device, present_scene_render_pass, nullptr);
            if (present_composite_pipeline) vkDestroyPipeline(device, present_composite_pipeline, nullptr);
            if (present_composite_render_pass) vkDestroyRenderPass(device, present_composite_render_pass, nullptr);
            if (present_overlay_after_composite_pipeline) vkDestroyPipeline(device, present_overlay_after_composite_pipeline, nullptr);
            if (present_overlay_after_composite_render_pass) vkDestroyRenderPass(device, present_overlay_after_composite_render_pass, nullptr);
            if (bloom_scene_pipeline) vkDestroyPipeline(device, bloom_scene_pipeline, nullptr);
            if (bloom_scene_render_pass) vkDestroyRenderPass(device, bloom_scene_render_pass, nullptr);
            if (bloom_composite_pipeline) vkDestroyPipeline(device, bloom_composite_pipeline, nullptr);
            if (bloom_composite_render_pass) vkDestroyRenderPass(device, bloom_composite_render_pass, nullptr);
            if (overlay_after_composite_pipeline) vkDestroyPipeline(device, overlay_after_composite_pipeline, nullptr);
            if (overlay_after_composite_render_pass) vkDestroyRenderPass(device, overlay_after_composite_render_pass, nullptr);
        }
        present_pipeline = VK_NULL_HANDLE; present_overlay_pipeline = VK_NULL_HANDLE;
        present_render_pass = VK_NULL_HANDLE;
        present_scene_render_pass = VK_NULL_HANDLE;
        present_composite_pipeline = VK_NULL_HANDLE; present_composite_render_pass = VK_NULL_HANDLE;
        present_overlay_after_composite_pipeline = VK_NULL_HANDLE;
        present_overlay_after_composite_render_pass = VK_NULL_HANDLE;
        bloom_scene_render_pass = VK_NULL_HANDLE;
        bloom_composite_pipeline = VK_NULL_HANDLE; bloom_composite_render_pass = VK_NULL_HANDLE;
        overlay_after_composite_pipeline = VK_NULL_HANDLE;
        overlay_after_composite_render_pass = VK_NULL_HANDLE;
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
        if (device && post_pipeline_layout) vkDestroyPipelineLayout(device, post_pipeline_layout, nullptr);
        if (device && pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        if (device && descriptor_pool) vkDestroyDescriptorPool(device, descriptor_pool, nullptr);
        if (device && omni_probe_buffer) vkDestroyBuffer(device, omni_probe_buffer, nullptr);
        if (device && omni_probe_memory) vkFreeMemory(device, omni_probe_memory, nullptr);
        omni_probe_buffer = VK_NULL_HANDLE; omni_probe_memory = VK_NULL_HANDLE;
        omni_probe_mapped = nullptr;
        if (device && omni_grid_buffer) vkDestroyBuffer(device, omni_grid_buffer, nullptr);
        if (device && omni_grid_memory) vkFreeMemory(device, omni_grid_memory, nullptr);
        omni_grid_buffer = VK_NULL_HANDLE; omni_grid_memory = VK_NULL_HANDLE;
        omni_grid_mapped = nullptr;
        if (device && post_ubo_buffer) vkDestroyBuffer(device, post_ubo_buffer, nullptr);
        if (device && post_ubo_memory) vkFreeMemory(device, post_ubo_memory, nullptr);
        post_ubo_buffer = VK_NULL_HANDLE; post_ubo_memory = VK_NULL_HANDLE;
        post_ubo_mapped = nullptr; post_ubo_set = VK_NULL_HANDLE;
        if (device && texture_sampler) vkDestroySampler(device, texture_sampler, nullptr);
        if (device && depth_sampler) vkDestroySampler(device, depth_sampler, nullptr);
        depth_sampler = VK_NULL_HANDLE;
        if (device && post_ubo_layout)
            vkDestroyDescriptorSetLayout(device, post_ubo_layout, nullptr);
        if (device && composite_set_layout)
            vkDestroyDescriptorSetLayout(device, composite_set_layout, nullptr);
        composite_set_layout = VK_NULL_HANDLE;
        if (device && descriptor_set_layout)
            vkDestroyDescriptorSetLayout(device, descriptor_set_layout, nullptr);
        if (device && render_pass) vkDestroyRenderPass(device, render_pass, nullptr);
        if (device && command_pool) vkDestroyCommandPool(device, command_pool, nullptr);
        if (device) vkDestroyDevice(device, nullptr);
        post_ubo_layout = VK_NULL_HANDLE; post_pipeline_layout = VK_NULL_HANDLE;
        descriptor_pool = VK_NULL_HANDLE;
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
// Column-major 4x4 inverse via Gauss-Jordan elimination. Falls back to the
// identity for singular or non-finite matrices so a bad matrix cannot poison
// the post-process uniform buffer.
void InvertMat4(const float* in, float* out) noexcept {
    double aug[4][8]{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            if (!std::isfinite(in[c * 4 + r])) {
                for (int i = 0; i < 16; ++i) out[i] = (i % 5 == 0) ? 1.0f : 0.0f;
                return;
            }
            aug[r][c] = static_cast<double>(in[c * 4 + r]);
            aug[r][4 + c] = (r == c) ? 1.0 : 0.0;
        }
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 4; ++r)
            if (std::fabs(aug[r][col]) > std::fabs(aug[pivot][col])) pivot = r;
        if (std::fabs(aug[pivot][col]) < 1e-12) {
            for (int i = 0; i < 16; ++i) out[i] = (i % 5 == 0) ? 1.0f : 0.0f;
            return;
        }
        if (pivot != col)
            for (int c = 0; c < 8; ++c) std::swap(aug[col][c], aug[pivot][c]);
        const double divisor = aug[col][col];
        for (int c = 0; c < 8; ++c) aug[col][c] /= divisor;
        for (int r = 0; r < 4; ++r) {
            if (r == col) continue;
            const double factor = aug[r][col];
            if (factor == 0.0) continue;
            for (int c = 0; c < 8; ++c) aug[r][c] -= factor * aug[col][c];
        }
    }
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            out[c * 4 + r] = std::isfinite(aug[r][4 + c])
                                 ? static_cast<float>(aug[r][4 + c]) : 0.0f;
}
struct PostProcessUniforms {
    float inv_view_projection[16];
    float fog_color_density[4];
    float fog_params[4];
    float vol_color_density[4];
    float vol_params[4];
    float vol_light[4];
    float vol_misc[4];
    float vol_shadow[4];
    float omni_params[4];  // strength*tier, enabled, leak softness, count
    float omni_params2[4]; // influence radius, probe spacing, 0, 0
    float omni_grid_origin[4]; // xyz origin, w cell size
    float omni_grid_dims[4];   // xyz dims in cells, 0
};
static_assert(sizeof(PostProcessUniforms) == sizeof(float) * 60);
struct CompositePushConstants {
    float params[4];
    float tonemap_params[4];
    float gtao[4];
    float contact[4];
    float inv_view_projection[16];
};
static_assert(sizeof(CompositePushConstants) == 128);
struct DrawPushConstants { float mvp[16]; float base_color[4]; float tonemap_params[4];
    float fog_scale;
    // PBR (v0.8), matching triangle.frag: mode 0 = off, 1 = cheap, 2 = GGX.
    float pbr_metallic, pbr_roughness, pbr_mode, pbr_light_intensity;
    float pbr_light_dir[3]; };
static_assert(sizeof(DrawPushConstants) == 128);
// Fills the PBR push constants for one draw. Overlay (2D sprite/text)
// draws always pass through flat so their authored colors stay exact,
// matching the tonemap/fog treatment. The light direction is normalized
// here so the shader can use it as-is.
void FillPbrParams(const PbrSettings& settings, const MeshDraw& draw,
                   DrawPushConstants& constants) noexcept {
    constants.pbr_metallic = draw.metallic;
    constants.pbr_roughness = draw.roughness;
    constants.pbr_mode = draw.overlay2d ? 0.0f
        : settings.mode == PbrMode::Cheap ? 1.0f
        : settings.mode == PbrMode::Full ? 2.0f : 0.0f;
    constants.pbr_light_intensity = settings.light_intensity;
    const auto& dir = settings.light_direction;
    const float length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] +
                                   dir[2] * dir[2]);
    const float scale = length > 0.0f ? 1.0f / length : 0.0f;
    for (int c = 0; c < 3; ++c) constants.pbr_light_dir[c] = dir[c] * scale;
}
// Fills the tonemap push constants for one scene draw. Overlay (2D
// sprite/text) draws always pass through so their authored colors stay
// exact. When bloom is enabled the scene pass also passes through:
// ACES then runs once in the bloom composite pass
// (contact -> GTAO -> fog -> bloom -> ACES),
// never twice.
void FillTonemapParams(const TonemapSettings& settings, bool overlay2d,
                       bool composite_enabled, float (&params)[4]) noexcept {
    const bool active = !overlay2d && !composite_enabled &&
                        settings.mode == TonemapMode::Aces; // composite_enabled means composite pass
    params[0] = active ? settings.exposure : 1.0f;
    params[1] = active ? 1.0f : 0.0f;
    params[2] = 0.0f;
    params[3] = 0.0f;
}
// Tonemap push constants for the bloom composite pass: the final stage.
void FillCompositeTonemapParams(const TonemapSettings& settings,
                                float (&params)[4]) noexcept {
    const bool active = settings.mode == TonemapMode::Aces;
    params[0] = active ? settings.exposure : 1.0f;
    params[1] = active ? 1.0f : 0.0f;
    params[2] = 0.0f;
    params[3] = 0.0f;
}

// Fills the full composite push constant block: bloom, ACES, GTAO, contact
// shadows and the inverse view-projection used to rebuild world positions
// from the scene depth buffer. Order in the shader is contact shadow -> GTAO
// -> volumetric fog -> bloom -> ACES, with height fog already applied in
// the scene pass when explicitly enabled.
void FillCompositeConstants(const PostProcessSettings& post,
                            const TonemapSettings& tonemap,
                            const float* view_projection,
                            CompositePushConstants& out) noexcept {
    out.params[0] = post.bloom.intensity;
    out.params[1] = post.bloom.threshold;
    out.params[2] = post.bloom.radius;
    out.params[3] = post.bloom.enabled ? 1.0f : 0.0f;
    FillCompositeTonemapParams(tonemap, out.tonemap_params);
    out.gtao[0] = post.gtao.radius;
    out.gtao[1] = post.gtao.intensity;
    out.gtao[2] = post.gtao.bias;
    out.gtao[3] = post.gtao.enabled ? static_cast<float>(post.gtao.samples) : 0.0f;
    out.contact[0] = post.contact_shadow.strength;
    out.contact[1] = post.contact_shadow.length;
    out.contact[2] = post.contact_shadow.thickness;
    out.contact[3] = post.contact_shadow.enabled ? 1.0f : 0.0f;
    InvertMat4(view_projection, out.inv_view_projection);
}

bool HasCompositeEffects(const PostProcessSettings& post,
                         bool omni_gi_enabled = false) noexcept {
    return post.bloom.enabled || post.gtao.enabled || post.contact_shadow.enabled ||
           post.volumetric_fog.enabled || omni_gi_enabled;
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
    bool overlay2d = false;
};
struct BatchDrawContext {
    VkImage image;
    VkFramebuffer framebuffer;
    VkPipeline pipeline;
    VkPipelineLayout layout;
    VkRenderPass render_pass;
    std::uint32_t width, height;
    const std::vector<BatchDrawItem>* draws;
    VkDescriptorSet post_descriptor_set;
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
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.layout, 1, 1,
                            &c.post_descriptor_set, 0, nullptr);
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

// Off-screen bloom path: render the scene into an intermediate color image,
// then composite that image with a screen-space bloom glow into the target.
struct OffscreenBloomContext {
    VkImage target_image;
    VkImage scene_image;
    VkFramebuffer scene_framebuffer;
    VkFramebuffer composite_framebuffer;
    VkRenderPass scene_render_pass;
    VkRenderPass composite_render_pass;
    VkPipeline scene_pipeline;
    VkPipeline composite_pipeline;
    VkFramebuffer overlay_framebuffer;
    VkRenderPass overlay_render_pass;
    VkPipeline overlay_pipeline;
    VkPipelineLayout layout;
    VkPipelineLayout post_layout;
    VkDescriptorSet scene_descriptor;
    VkDescriptorSet post_descriptor_set;
    std::uint32_t width, height;
    const std::vector<BatchDrawItem>* draws;
    VkClearColorValue clear;
    CompositePushConstants composite{};
};
void record_bloom_offscreen(VkCommandBuffer command, void* opaque) {
    const auto& c = *static_cast<OffscreenBloomContext*>(opaque);
    VkViewport viewport{0.0f, 0.0f, static_cast<float>(c.width),
                        static_cast<float>(c.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, {c.width, c.height}};

    // Scene pass into the intermediate color image.
    VkRenderPassBeginInfo scene_pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    scene_pass.renderPass = c.scene_render_pass;
    scene_pass.framebuffer = c.scene_framebuffer;
    scene_pass.renderArea.extent = {c.width, c.height};
    VkClearValue scene_clear[3]{};
    scene_clear[0].color = c.clear;
    scene_clear[1].color = {{0.0f, 0.0f, 0.0f, 0.0f}}; // no albedo drawn
    scene_clear[2].depthStencil = {1.0f, 0};
    scene_pass.clearValueCount = 3;
    scene_pass.pClearValues = scene_clear;
    vkCmdBeginRenderPass(command, &scene_pass, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.scene_pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.layout, 1, 1,
                            &c.post_descriptor_set, 0, nullptr);
    VkPipeline bound = c.scene_pipeline;
    for (const auto& draw : *c.draws) {
        // 2D overlay draws wait until after the composite pass so fog,
        // bloom and ACES never touch sprites/HUD.
        if (draw.overlay2d) continue;
        if (draw.pipeline != bound) {
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
            bound = draw.pipeline;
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

    // Make the scene color visible to the composite fragment shader.
    VkImageMemoryBarrier to_sample{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_sample.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_sample.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    to_sample.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    to_sample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    to_sample.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_sample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    to_sample.image = c.scene_image;
    to_sample.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    to_sample.subresourceRange.levelCount = 1;
    to_sample.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &to_sample);

    // Composite bloom into the off-screen target image.
    VkRenderPassBeginInfo composite{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    composite.renderPass = c.composite_render_pass;
    composite.framebuffer = c.composite_framebuffer;
    composite.renderArea.extent = {c.width, c.height};
    vkCmdBeginRenderPass(command, &composite, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.composite_pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.post_layout, 0, 1,
                            &c.scene_descriptor, 0, nullptr);
    vkCmdPushConstants(command, c.post_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(CompositePushConstants), &c.composite);
    vkCmdDraw(command, 3, 1, 0, 0);
    vkCmdEndRenderPass(command);

    // 2D overlay after composite, loading the composited target image.
    bool has_overlay = false;
    for (const auto& draw : *c.draws) has_overlay = has_overlay || draw.overlay2d;
    if (!has_overlay) return;
    VkRenderPassBeginInfo overlay_pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    overlay_pass.renderPass = c.overlay_render_pass;
    overlay_pass.framebuffer = c.overlay_framebuffer;
    overlay_pass.renderArea.extent = {c.width, c.height};
    VkClearValue overlay_clear[2]{};
    overlay_clear[1].depthStencil = {1.0f, 0};
    overlay_pass.clearValueCount = 2;
    overlay_pass.pClearValues = overlay_clear;
    vkCmdBeginRenderPass(command, &overlay_pass, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.overlay_pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, c.layout, 1, 1,
                            &c.post_descriptor_set, 0, nullptr);
    for (const auto& draw : *c.draws) {
        if (!draw.overlay2d) continue;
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
}
}

void VulkanBackend::Impl::UpdatePostUniforms(const float* view_projection) noexcept {
    if (!post_ubo_mapped || !view_projection) return;
    PostProcessUniforms uniforms{};
    InvertMat4(view_projection, uniforms.inv_view_projection);
    const HeightFogSettings& fog = post_settings.height_fog;
    const float density = fog.enabled ? fog.density : 0.0f;
    uniforms.fog_color_density[0] = fog.color[0];
    uniforms.fog_color_density[1] = fog.color[1];
    uniforms.fog_color_density[2] = fog.color[2];
    uniforms.fog_color_density[3] = density;
    uniforms.fog_params[0] = fog.height_falloff;
    uniforms.fog_params[1] = fog.base_height;
    uniforms.fog_params[2] = fog.start_distance;
    uniforms.fog_params[3] = fog.max_opacity;
    const VolumetricFogSettings& vol = post_settings.volumetric_fog;
    uniforms.vol_color_density[0] = vol.color[0];
    uniforms.vol_color_density[1] = vol.color[1];
    uniforms.vol_color_density[2] = vol.color[2];
    uniforms.vol_color_density[3] = vol.enabled ? vol.density : 0.0f;
    uniforms.vol_params[0] = vol.height_falloff;
    uniforms.vol_params[1] = vol.base_height;
    uniforms.vol_params[2] = vol.anisotropy;
    uniforms.vol_params[3] = vol.intensity;
    const float light_length = std::sqrt(
        vol.light_direction[0] * vol.light_direction[0] +
        vol.light_direction[1] * vol.light_direction[1] +
        vol.light_direction[2] * vol.light_direction[2]);
    const float light_scale = light_length > 0.0f ? 1.0f / light_length : 0.0f;
    for (int i = 0; i < 3; ++i)
        uniforms.vol_light[i] = vol.light_direction[i] * light_scale;
    uniforms.vol_light[3] = vol.max_distance;
    uniforms.vol_misc[0] = static_cast<float>(vol.steps);
    uniforms.vol_misc[1] = vol.start_distance;
    uniforms.vol_misc[2] = vol.max_opacity;
    uniforms.vol_misc[3] = vol.enabled ? 1.0f : 0.0f;
    uniforms.vol_shadow[0] = vol.enabled ? vol.shadow_strength : 0.0f;
    uniforms.vol_shadow[1] = vol.shadow_length;
    uniforms.vol_shadow[2] = static_cast<float>(vol.shadow_steps);
    uniforms.vol_shadow[3] = vol.shadow_bias;
    UploadOmniGiProbes();
    const bool omni_enabled = OmniGiEnabled() && omni_packed_count > 0;
    uniforms.omni_params[0] = omni_settings.strength *
        OmniGiTierStrengthScale(omni_settings.quality);
    uniforms.omni_params[1] = omni_enabled ? 1.0f : 0.0f;
    uniforms.omni_params[2] = omni_settings.leak_softness;
    uniforms.omni_params[3] = static_cast<float>(omni_packed_count);
    uniforms.omni_params2[0] = OmniGiInfluenceRadius(omni_settings);
    uniforms.omni_params2[1] = omni_settings.probe_spacing;
    uniforms.omni_grid_origin[0] = omni_grid_origin[0];
    uniforms.omni_grid_origin[1] = omni_grid_origin[1];
    uniforms.omni_grid_origin[2] = omni_grid_origin[2];
    uniforms.omni_grid_origin[3] = omni_grid_cell_size;
    uniforms.omni_grid_dims[0] = static_cast<float>(omni_grid_dims[0]);
    uniforms.omni_grid_dims[1] = static_cast<float>(omni_grid_dims[1]);
    uniforms.omni_grid_dims[2] = static_cast<float>(omni_grid_dims[2]);
    uniforms.omni_grid_dims[3] = 0.0f;
    std::memcpy(post_ubo_mapped, &uniforms, sizeof(uniforms));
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
                                  s.render_pass, s.overlay_pipeline, true, false) ||
        !s.CreatePostResources() ||
        !s.CreateGraphicsPipeline(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                  VK_IMAGE_LAYOUT_UNDEFINED,
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                  s.bloom_scene_render_pass, s.bloom_scene_pipeline,
                                  false, true, true) ||
        !s.CreatePostPipeline(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                              VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              s.bloom_composite_render_pass, s.bloom_composite_pipeline) ||
        // Overlay after composite (off-screen): LOAD the composited target
        // (TRANSFER_SRC after the composite pass) and leave it TRANSFER_SRC.
        !s.CreateGraphicsPipeline(VK_FORMAT_R8G8B8A8_UNORM, VK_ATTACHMENT_LOAD_OP_LOAD,
                                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  s.overlay_after_composite_render_pass,
                                  s.overlay_after_composite_pipeline, true))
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
    s.UpdateOmniGiAuto(draws, draw_count, pbr_settings_, view_projection);
    const bool composite_enabled = HasCompositeEffects(s.post_settings, s.OmniGiEnabled());
    // Validate draws before touching synchronization primitives.
    struct Item {
        VkBuffer vertex, index;
        VkDescriptorSet descriptor_set;
        std::uint32_t index_count;
        DrawPushConstants constants;
        VkPipeline pipeline;
        bool overlay2d = false;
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
            if (!valid_color(draws[i].metallic) || !valid_color(draws[i].roughness))
                return PresentResult::Failed;
            const VkPipeline pipeline = draws[i].overlay2d
                ? (composite_enabled ? s.present_overlay_after_composite_pipeline
                                     : s.present_overlay_pipeline)
                : (composite_enabled ? s.present_scene_pipeline : s.present_pipeline);
            Item item{slot.vertex_buffer, slot.index_buffer, descriptor, slot.index_count, {},
                      pipeline, draws[i].overlay2d};
            MultiplyMat4(view_projection, draws[i].model.data(), item.constants.mvp);
            for (std::size_t c = 0; c < 4; ++c)
                item.constants.base_color[c] = draws[i].base_color[c];
            item.constants.fog_scale = draws[i].overlay2d ? 0.0f : 1.0f;
            FillTonemapParams(tonemap_settings_, draws[i].overlay2d, composite_enabled,
                              item.constants.tonemap_params);
            FillPbrParams(pbr_settings_, draws[i], item.constants);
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

    s.UpdatePostUniforms(view_projection);
    VkCommandBuffer command = s.frame_commands[frame];
    vkResetCommandBuffer(command, 0);
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    if (vkBeginCommandBuffer(command, &begin) != VK_SUCCESS) return PresentResult::Failed;
    VkViewport viewport{0.0f, 0.0f, static_cast<float>(s.swapchain_extent.width),
                        static_cast<float>(s.swapchain_extent.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, s.swapchain_extent};
    // Scene pass with composite has 3 attachments (color, albedo,
    // depth); direct/overlay passes have 2 (color, depth), so the
    // depth clear sits at a different index per pass.
    VkClearValue clear_values[3]{};
    clear_values[0].color = {{clear_r, clear_g, clear_b, 1.0f}};
    clear_values[1].color = {{0.0f, 0.0f, 0.0f, 0.0f}}; // no albedo drawn
    clear_values[2].depthStencil = {1.0f, 0};
    VkClearValue direct_clear[2]{};
    direct_clear[0].color = {{clear_r, clear_g, clear_b, 1.0f}};
    direct_clear[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass = composite_enabled ? s.present_scene_render_pass : s.present_render_pass;
    pass.framebuffer = composite_enabled ? s.present_scene_framebuffers[image_index]
                                     : s.swapchain_framebuffers[image_index];
    pass.renderArea.extent = s.swapchain_extent;
    pass.clearValueCount = composite_enabled ? 3u : 2u;
    pass.pClearValues = composite_enabled ? clear_values : direct_clear;
    vkCmdBeginRenderPass(command, &pass, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command, 0, 1, &viewport);
    vkCmdSetScissor(command, 0, 1, &scissor);
    const VkPipeline first_pipeline =
        composite_enabled ? s.present_scene_pipeline : s.present_pipeline;
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, first_pipeline);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.pipeline_layout, 1, 1,
                            &s.post_ubo_set, 0, nullptr);
    VkPipeline bound_present_pipeline = first_pipeline;
    for (const auto& item : items) {
        // With composite effects on, 2D overlay draws wait until after the
        // composite pass so fog/bloom/ACES never touch sprites/HUD.
        if (composite_enabled && item.overlay2d) continue;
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
    if (composite_enabled) {
        VkImageMemoryBarrier to_sample{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        to_sample.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        to_sample.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        to_sample.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_sample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        to_sample.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_sample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_sample.image = s.present_scene_images[image_index];
        to_sample.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        to_sample.subresourceRange.levelCount = 1;
        to_sample.subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr,
                             1, &to_sample);
        VkRenderPassBeginInfo composite{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        composite.renderPass = s.present_composite_render_pass;
        composite.framebuffer = s.present_composite_framebuffers[image_index];
        composite.renderArea.extent = s.swapchain_extent;
        composite.clearValueCount = 1;
        composite.pClearValues = clear_values;
        vkCmdBeginRenderPass(command, &composite, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(command, 0, 1, &viewport);
        vkCmdSetScissor(command, 0, 1, &scissor);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.present_composite_pipeline);
        vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, s.post_pipeline_layout, 0, 1,
                                &s.present_scene_descriptors[image_index], 0, nullptr);
        CompositePushConstants composite_constants{};
        FillCompositeConstants(s.post_settings, tonemap_settings_, view_projection,
                               composite_constants);
        vkCmdPushConstants(command, s.post_pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(CompositePushConstants), &composite_constants);
        vkCmdDraw(command, 3, 1, 0, 0);
        vkCmdEndRenderPass(command);
        bool has_overlay = false;
        for (const auto& item : items) has_overlay = has_overlay || item.overlay2d;
        if (has_overlay) {
            VkRenderPassBeginInfo overlay_pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            overlay_pass.renderPass = s.present_overlay_after_composite_render_pass;
            overlay_pass.framebuffer =
                s.present_overlay_after_composite_framebuffers[image_index];
            overlay_pass.renderArea.extent = s.swapchain_extent;
            overlay_pass.clearValueCount = 2;
            overlay_pass.pClearValues = direct_clear;
            vkCmdBeginRenderPass(command, &overlay_pass, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(command, 0, 1, &viewport);
            vkCmdSetScissor(command, 0, 1, &scissor);
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              s.present_overlay_after_composite_pipeline);
            vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    s.pipeline_layout, 1, 1, &s.post_ubo_set, 0, nullptr);
            for (const auto& item : items) {
                if (!item.overlay2d) continue;
                vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        s.pipeline_layout, 0, 1, &item.descriptor_set, 0,
                                        nullptr);
                vkCmdPushConstants(command, s.pipeline_layout,
                                   VK_SHADER_STAGE_VERTEX_BIT |
                                       VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(DrawPushConstants), &item.constants);
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(command, 0, 1, &item.vertex, &offset);
                vkCmdBindIndexBuffer(command, item.index, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(command, item.index_count, 1, 0, 0, 0);
            }
            vkCmdEndRenderPass(command);
        }
    }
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

bool VulkanBackend::SetPostProcessSettings(const PostProcessSettings& settings,
                                           std::string* error) noexcept {
    if (!ValidatePostProcessSettings(settings, error)) return false;
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) {
        if (error) *error = "out of memory while storing post-process settings";
        return false;
    }
    impl_->post_settings = settings;
    if (error) error->clear();
    return true;
}

const PostProcessSettings& VulkanBackend::GetPostProcessSettings() const noexcept {
    static const PostProcessSettings kDefault{};
    return impl_ ? impl_->post_settings : kDefault;
}

bool VulkanBackend::SetOmniGiProbes(const OmniGiSettings& settings,
                                    const OmniGiProbe* probes,
                                    std::size_t probe_count) noexcept {
    if (probe_count > 0 && !probes) return false;
    if (probe_count > 16384) return false;
    if (!std::isfinite(settings.strength) || settings.strength < 0.0f ||
        settings.strength > 4.0f || !std::isfinite(settings.probe_spacing) ||
        settings.probe_spacing <= 0.0f || settings.probe_spacing > 100.0f ||
        !std::isfinite(settings.leak_softness) ||
        settings.leak_softness < 0.0f)
        return false;
    for (std::size_t i = 0; i < probe_count; ++i) {
        for (int c = 0; c < 3; ++c) {
            if (!std::isfinite(probes[i].position[c]) ||
                !std::isfinite(probes[i].color[c]) ||
                probes[i].color[c] < 0.0f ||
                !std::isfinite(probes[i].wall_normal[c]))
                return false;
        }
        if (!std::isfinite(probes[i].wall_distance) ||
            probes[i].wall_distance < 0.0f ||
            !std::isfinite(probes[i].confidence))
            return false;
    }
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    try {
        impl_->omni_probes.assign(probes, probes + probe_count);
    } catch (...) {
        return false;
    }
    impl_->omni_settings = settings;
    impl_->omni_probes_dirty = true;
    // Manual probes take over from the automatic loop.
    impl_->omni_auto_enabled = false;
    impl_->omni_auto.Reset();
    impl_->omni_auto_stats = OmniGiAutoStats{};
    return true;
}

bool VulkanBackend::SetOmniGiAuto(const OmniGiSettings& settings) noexcept {
    if (!std::isfinite(settings.strength) || settings.strength < 0.0f ||
        settings.strength > 4.0f || !std::isfinite(settings.probe_spacing) ||
        settings.probe_spacing <= 0.0f || settings.probe_spacing > 100.0f ||
        !std::isfinite(settings.leak_softness) ||
        settings.leak_softness < 0.0f)
        return false;
    if (!impl_) impl_ = new (std::nothrow) Impl();
    if (!impl_) return false;
    impl_->omni_auto.Configure(settings);
    impl_->omni_auto_enabled =
        settings.quality != OmniGiQuality::Off;
    impl_->omni_settings = settings;
    // No stale probes under new settings: the next draw submission
    // fills the field, and Off stays bit-identical meanwhile.
    impl_->omni_probes.clear();
    impl_->omni_auto_stats = OmniGiAutoStats{};
    impl_->omni_probes_dirty = true;
    return true;
}

OmniGiAutoStats VulkanBackend::GetOmniGiAutoStats() const noexcept {
    return impl_ ? impl_->omni_auto_stats : OmniGiAutoStats{};
}

OmniGiSettings VulkanBackend::GetOmniGiSettings() const noexcept {
    return impl_ ? impl_->omni_settings : OmniGiSettings{};
}

bool VulkanBackend::SetTonemapSettings(const TonemapSettings& settings) noexcept {
    if (!IsValidTonemapSettings(settings)) return false;
    tonemap_settings_ = settings;
    return true;
}
TonemapSettings VulkanBackend::GetTonemapSettings() const noexcept { return tonemap_settings_; }

bool VulkanBackend::SetPbrSettings(const PbrSettings& settings) noexcept {
    if (!IsValidPbrSettings(settings)) return false;
    pbr_settings_ = settings;
    return true;
}
PbrSettings VulkanBackend::GetPbrSettings() const noexcept { return pbr_settings_; }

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
    depth_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                       VK_IMAGE_USAGE_SAMPLED_BIT;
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
    // Bloom intermediate scene color image, its framebuffer, the composite
    // framebuffer and the sampler descriptor that feeds the composite shader.
    VkImageCreateInfo scene_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    scene_info.imageType = VK_IMAGE_TYPE_2D;
    scene_info.format = VK_FORMAT_R8G8B8A8_UNORM;
    scene_info.extent = {width, height, 1};
    scene_info.mipLevels = 1;
    scene_info.arrayLayers = 1;
    scene_info.samples = VK_SAMPLE_COUNT_1_BIT;
    scene_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    scene_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    scene_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    scene_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(s.device, &scene_info, nullptr, &s.bloom_scene_image) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkMemoryRequirements scene_req{};
    vkGetImageMemoryRequirements(s.device, s.bloom_scene_image, &scene_req);
    auto scene_type = s.FindMemoryType(scene_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (scene_type == UINT32_MAX) scene_type = s.FindMemoryType(scene_req.memoryTypeBits, 0);
    if (scene_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo scene_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    scene_alloc.allocationSize = scene_req.size;
    scene_alloc.memoryTypeIndex = scene_type;
    if (vkAllocateMemory(s.device, &scene_alloc, nullptr, &s.bloom_scene_memory) != VK_SUCCESS ||
        vkBindImageMemory(s.device, s.bloom_scene_image, s.bloom_scene_memory, 0) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkImageViewCreateInfo scene_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    scene_view.image = s.bloom_scene_image;
    scene_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    scene_view.format = VK_FORMAT_R8G8B8A8_UNORM;
    scene_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    scene_view.subresourceRange.levelCount = 1;
    scene_view.subresourceRange.layerCount = 1;
    if (vkCreateImageView(s.device, &scene_view, nullptr, &s.bloom_scene_view) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    // Material albedo image (Omni-GI composite, binding 5), same
    // shape as the scene color image.
    if (vkCreateImage(s.device, &scene_info, nullptr, &s.bloom_albedo_image) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkMemoryRequirements albedo_req{};
    vkGetImageMemoryRequirements(s.device, s.bloom_albedo_image, &albedo_req);
    auto albedo_type = s.FindMemoryType(albedo_req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (albedo_type == UINT32_MAX) albedo_type = s.FindMemoryType(albedo_req.memoryTypeBits, 0);
    if (albedo_type == UINT32_MAX) { s.DestroyTarget(); return false; }
    VkMemoryAllocateInfo albedo_alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    albedo_alloc.allocationSize = albedo_req.size;
    albedo_alloc.memoryTypeIndex = albedo_type;
    if (vkAllocateMemory(s.device, &albedo_alloc, nullptr, &s.bloom_albedo_memory) != VK_SUCCESS ||
        vkBindImageMemory(s.device, s.bloom_albedo_image, s.bloom_albedo_memory, 0) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkImageViewCreateInfo albedo_view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    albedo_view.image = s.bloom_albedo_image;
    albedo_view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    albedo_view.format = VK_FORMAT_R8G8B8A8_UNORM;
    albedo_view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    albedo_view.subresourceRange.levelCount = 1;
    albedo_view.subresourceRange.layerCount = 1;
    if (vkCreateImageView(s.device, &albedo_view, nullptr, &s.bloom_albedo_view) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkImageView scene_attachments[] = {s.bloom_scene_view, s.bloom_albedo_view,
                                       s.depth_view};
    VkFramebufferCreateInfo scene_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    scene_fb.renderPass = s.bloom_scene_render_pass;
    scene_fb.attachmentCount = 3;
    scene_fb.pAttachments = scene_attachments;
    scene_fb.width = width;
    scene_fb.height = height;
    scene_fb.layers = 1;
    if (vkCreateFramebuffer(s.device, &scene_fb, nullptr, &s.bloom_scene_framebuffer) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkImageView composite_attachments[] = {s.image_view};
    VkFramebufferCreateInfo composite_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    composite_fb.renderPass = s.bloom_composite_render_pass;
    composite_fb.attachmentCount = 1;
    composite_fb.pAttachments = composite_attachments;
    composite_fb.width = width;
    composite_fb.height = height;
    composite_fb.layers = 1;
    if (vkCreateFramebuffer(s.device, &composite_fb, nullptr, &s.bloom_composite_framebuffer) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkImageView overlay_attachments[] = {s.image_view, s.depth_view};
    VkFramebufferCreateInfo overlay_fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    overlay_fb.renderPass = s.overlay_after_composite_render_pass;
    overlay_fb.attachmentCount = 2;
    overlay_fb.pAttachments = overlay_attachments;
    overlay_fb.width = width;
    overlay_fb.height = height;
    overlay_fb.layers = 1;
    if (vkCreateFramebuffer(s.device, &overlay_fb, nullptr,
                            &s.overlay_after_composite_framebuffer) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkDescriptorSetAllocateInfo scene_set_alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    scene_set_alloc.descriptorPool = s.descriptor_pool;
    scene_set_alloc.descriptorSetCount = 1;
    scene_set_alloc.pSetLayouts = &s.composite_set_layout;
    if (vkAllocateDescriptorSets(s.device, &scene_set_alloc, &s.bloom_scene_descriptor) != VK_SUCCESS) {
        s.DestroyTarget(); return false;
    }
    VkDescriptorImageInfo scene_image_info{};
    scene_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    scene_image_info.imageView = s.bloom_scene_view;
    scene_image_info.sampler = s.texture_sampler;
    VkDescriptorImageInfo depth_image_info{};
    depth_image_info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    depth_image_info.imageView = s.depth_view;
    depth_image_info.sampler = s.depth_sampler;
    VkDescriptorBufferInfo vol_buffer_info{s.post_ubo_buffer, 0,
                                           sizeof(float) * 60};
    VkDescriptorBufferInfo probe_buffer_info{
        s.omni_probe_buffer, 0,
        sizeof(OmniGiGpuProbe) * kOmniGiMaxScreenProbes};
    VkDescriptorBufferInfo grid_buffer_info{
        s.omni_grid_buffer, 0, sizeof(std::uint32_t) * 2 * 4096};
    VkDescriptorImageInfo albedo_image_info{};
    albedo_image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    albedo_image_info.imageView = s.bloom_albedo_view;
    albedo_image_info.sampler = s.texture_sampler;
    VkWriteDescriptorSet scene_writes[6]{};
    for (int b = 0; b < 6; ++b)
        scene_writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    scene_writes[0].dstSet = s.bloom_scene_descriptor;
    scene_writes[0].dstBinding = 0;
    scene_writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    scene_writes[0].descriptorCount = 1;
    scene_writes[0].pImageInfo = &scene_image_info;
    scene_writes[1].dstSet = s.bloom_scene_descriptor;
    scene_writes[1].dstBinding = 1;
    scene_writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    scene_writes[1].descriptorCount = 1;
    scene_writes[1].pImageInfo = &depth_image_info;
    scene_writes[2].dstSet = s.bloom_scene_descriptor;
    scene_writes[2].dstBinding = 2;
    scene_writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    scene_writes[2].descriptorCount = 1;
    scene_writes[2].pBufferInfo = &vol_buffer_info;
    scene_writes[3].dstSet = s.bloom_scene_descriptor;
    scene_writes[3].dstBinding = 3;
    scene_writes[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    scene_writes[3].descriptorCount = 1;
    scene_writes[3].pBufferInfo = &probe_buffer_info;
    scene_writes[4].dstSet = s.bloom_scene_descriptor;
    scene_writes[4].dstBinding = 4;
    scene_writes[4].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    scene_writes[4].descriptorCount = 1;
    scene_writes[4].pBufferInfo = &grid_buffer_info;
    scene_writes[5].dstSet = s.bloom_scene_descriptor;
    scene_writes[5].dstBinding = 5;
    scene_writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    scene_writes[5].descriptorCount = 1;
    scene_writes[5].pImageInfo = &albedo_image_info;
    vkUpdateDescriptorSets(s.device, 6, scene_writes, 0, nullptr);
    s.width = width; s.height = height;
    return true;
}

bool VulkanBackend::ClearOffscreenTarget(float r, float g, float b, float a) noexcept {
    if (!IsInitialized() || !impl_->image || !valid_color(r) || !valid_color(g) || !valid_color(b) || !valid_color(a)) return false;
    auto& s = *impl_;
    ClearContext context{s.image, s.image_layout, {{r, g, b, a}}};
    if (!s.Submit(record_clear, &context)) return false;
    s.clear_color = {r, g, b, a};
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
    slot.bounds_min = {vertices[0].x, vertices[0].y, vertices[0].z};
    slot.bounds_max = slot.bounds_min;
    std::array<double, 3> color_sum{0.0, 0.0, 0.0};
    for (std::uint32_t i = 0; i < vertex_count; ++i) {
        const std::array<float, 3> p{vertices[i].x, vertices[i].y, vertices[i].z};
        for (int axis = 0; axis < 3; ++axis) {
            slot.bounds_min[axis] = std::min(slot.bounds_min[axis], p[axis]);
            slot.bounds_max[axis] = std::max(slot.bounds_max[axis], p[axis]);
        }
        color_sum[0] += vertices[i].r;
        color_sum[1] += vertices[i].g;
        color_sum[2] += vertices[i].b;
    }
    for (int c = 0; c < 3; ++c)
        slot.average_color[c] =
            static_cast<float>(color_sum[c] / vertex_count);
    // Retain a stride-sampled triangle subset for Omni-GI exact
    // queries (cap 1024 per mesh; allocation failure just leaves the
    // bounding-box fallback in place).
    slot.gi_triangles.clear();
    try {
        const std::uint32_t triangle_count = index_count / 3;
        const std::uint32_t keep = std::min(triangle_count, 1024u);
        slot.gi_triangles.reserve(keep);
        for (std::uint32_t i = 0; i < keep; ++i) {
            const std::uint32_t tri_index =
                triangle_count <= keep
                    ? i
                    : static_cast<std::uint32_t>(
                          (static_cast<std::uint64_t>(i) * triangle_count) /
                          keep);
            std::remove_reference_t<decltype(slot)>::GiTriangle tri{};
            std::array<double, 3> tri_color{0.0, 0.0, 0.0};
            for (int corner = 0; corner < 3; ++corner) {
                const MeshVertex& v = vertices[indices[tri_index * 3 + corner]];
                tri.vertices[corner] = {v.x, v.y, v.z};
                tri_color[0] += v.r;
                tri_color[1] += v.g;
                tri_color[2] += v.b;
            }
            for (int c = 0; c < 3; ++c)
                tri.color[c] = static_cast<float>(tri_color[c] / 3.0);
            slot.gi_triangles.push_back(tri);
        }
    } catch (...) {
        slot.gi_triangles.clear();
    }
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
    slot.gi_triangles.clear();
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
    s.UpdateOmniGiAuto(draws, draw_count, pbr_settings_, view_projection);
    const bool composite_enabled = HasCompositeEffects(s.post_settings, s.OmniGiEnabled());
    if (composite_enabled && (!s.bloom_scene_framebuffer || !s.bloom_composite_framebuffer ||
                          !s.overlay_after_composite_framebuffer ||
                          !s.bloom_scene_descriptor))
        return false;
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
            if (!valid_color(draws[i].metallic) || !valid_color(draws[i].roughness))
                return false;
            BatchDrawItem item{};
            item.vertex_buffer = slot.vertex_buffer;
            item.index_buffer = slot.index_buffer;
            item.descriptor_set = descriptor;
            item.index_count = slot.index_count;
            item.overlay2d = draws[i].overlay2d;
            item.pipeline = draws[i].overlay2d
                ? (composite_enabled ? s.overlay_after_composite_pipeline
                                     : s.overlay_pipeline)
                : (composite_enabled ? s.bloom_scene_pipeline : s.pipeline);
            MultiplyMat4(view_projection, draws[i].model.data(), item.constants.mvp);
            for (std::size_t c = 0; c < 4; ++c)
                item.constants.base_color[c] = draws[i].base_color[c];
            item.constants.fog_scale = draws[i].overlay2d ? 0.0f : 1.0f;
            FillTonemapParams(tonemap_settings_, draws[i].overlay2d, composite_enabled,
                              item.constants.tonemap_params);
            FillPbrParams(pbr_settings_, draws[i], item.constants);
            batch.push_back(item);
        }
    } catch (...) {
        return false;
    }
    s.UpdatePostUniforms(view_projection);
    if (composite_enabled) {
        OffscreenBloomContext context{};
        context.target_image = s.image;
        context.scene_image = s.bloom_scene_image;
        context.scene_framebuffer = s.bloom_scene_framebuffer;
        context.composite_framebuffer = s.bloom_composite_framebuffer;
        context.scene_render_pass = s.bloom_scene_render_pass;
        context.composite_render_pass = s.bloom_composite_render_pass;
        context.scene_pipeline = s.bloom_scene_pipeline;
        context.composite_pipeline = s.bloom_composite_pipeline;
        context.overlay_framebuffer = s.overlay_after_composite_framebuffer;
        context.overlay_render_pass = s.overlay_after_composite_render_pass;
        context.overlay_pipeline = s.overlay_after_composite_pipeline;
        context.layout = s.pipeline_layout;
        context.post_layout = s.post_pipeline_layout;
        context.scene_descriptor = s.bloom_scene_descriptor;
        context.post_descriptor_set = s.post_ubo_set;
        context.width = s.width;
        context.height = s.height;
        context.draws = &batch;
        context.clear.float32[0] = s.clear_color[0];
        context.clear.float32[1] = s.clear_color[1];
        context.clear.float32[2] = s.clear_color[2];
        context.clear.float32[3] = s.clear_color[3];
        FillCompositeConstants(s.post_settings, tonemap_settings_, view_projection,
                               context.composite);
        const bool success = s.Submit(record_bloom_offscreen, &context);
        if (success) {
            s.image_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            s.has_contents = true;
        }
        return success;
    }

    BatchDrawContext context{s.image, s.framebuffer, s.pipeline, s.pipeline_layout,
                             s.render_pass, s.width, s.height, &batch, s.post_ubo_set};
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
