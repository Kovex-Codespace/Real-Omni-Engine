// Windows/Linux half of the editor-embedded native viewport: a native
// child window inside the editor window, exactly over the web
// viewport rectangle, presented by the Vulkan swapchain path. This is
// embedding, not a linked second window and not a copied frame: the
// engine presents into the editor pane, with the same scene draws
// (meshes, textures, imported models, text, selection/gizmo overlay)
// and the same Recommended quality order as the standalone viewport
// (contact shadow -> GTAO -> volumetric fog -> bloom -> ACES).
//
// Pointer events pass through the child window (WM_NCHITTEST ->
// HTTRANSPARENT on Windows, an empty X11 input shape on Linux) so the
// web view underneath keeps receiving orbit/selection/drag events
// while the native picture covers the pane. Linux/Wayland hosts fail
// Attach with a named reason until a subsurface embedding lands; the
// editor then keeps the labeled Three.js preview.
//
// The scene draw list is backend-neutral (MetalMeshDraw shape); this
// file uploads it to VulkanBackend once per scene generation and
// reuses the handles on camera-only frames. Overlay draws (selection
// outline/gizmo, rebuilt per frame) upload through a small
// content-keyed cache: their geometry is a unit cube and an arrow
// head, so the cache stays at two meshes.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#elif defined(__linux__)
#include <X11/Xlib.h>
#ifdef ROE_EMBEDDED_HAS_XSHAPE
#include <X11/extensions/shape.h>
#endif
#define VK_USE_PLATFORM_XLIB_KHR
#endif
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "roe_embedded_viewport_internal.h"
#include "roe_pbr.h"
#include "roe_post_process.h"
#include "roe_runtime_config.h"
#include "roe_tonemap.h"
#include "roe_vulkan_backend.h"

namespace roe::embedded_detail {
namespace {

bool Fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}

struct VulkanState {
    VulkanBackend backend;
#if defined(_WIN32)
    HWND child = nullptr;
#elif defined(__linux__)
    Display* display = nullptr;  // host-owned, never closed here
    Window child = 0;
#endif
    // Uploaded scene draws for one scene generation.
    std::uint64_t generation = 0;
    bool has_generation = false;
    std::vector<MeshDraw> scene_draws;
    std::vector<MeshHandle> scene_meshes;
    std::vector<TextureHandle> scene_textures;
    // Overlay geometry cache, keyed by content hash.
    std::unordered_map<std::uint64_t, MeshHandle> overlay_meshes;
};

VulkanState* State(EmbeddedViewportAccess::Impl& impl) {
    return static_cast<VulkanState*>(impl.platform_state);
}

void PixelRect(const EmbeddedViewportRect& rect, double scale, int& x,
               int& y, std::uint32_t& width, std::uint32_t& height) {
    x = static_cast<int>(std::lround(rect.x * scale));
    y = static_cast<int>(std::lround(rect.y * scale));
    width = static_cast<std::uint32_t>(
        std::max(1L, std::lround(rect.width * scale)));
    height = static_cast<std::uint32_t>(
        std::max(1L, std::lround(rect.height * scale)));
}

void ClearSceneUploads(VulkanState& state) {
    for (const MeshHandle mesh : state.scene_meshes)
        state.backend.DestroyMesh(mesh);
    for (const TextureHandle texture : state.scene_textures)
        state.backend.DestroyTexture(texture);
    state.scene_meshes.clear();
    state.scene_textures.clear();
    state.scene_draws.clear();
    state.has_generation = false;
}

MeshHandle UploadGeometry(VulkanState& state, const MetalMeshDraw& draw) {
    std::vector<MeshVertex> vertices;
    vertices.reserve(draw.vertex_count);
    for (std::uint32_t i = 0; i < draw.vertex_count; ++i) {
        const MetalMeshVertex& source = draw.vertices[i];
        vertices.push_back(MeshVertex{source.x, source.y, source.z, source.r,
                                      source.g, source.b, source.u,
                                      source.v});
    }
    return state.backend.CreateMesh(vertices.data(), draw.vertex_count,
                                    draw.indices, draw.index_count);
}

std::uint64_t HashBytes(const void* data, std::size_t size,
                        std::uint64_t hash) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

MeshHandle OverlayMesh(VulkanState& state, const MetalMeshDraw& draw) {
    std::uint64_t hash = 1469598103934665603ull;
    hash = HashBytes(draw.vertices,
                     draw.vertex_count * sizeof(MetalMeshVertex), hash);
    if (draw.indices)
        hash = HashBytes(draw.indices, draw.index_count * sizeof(std::uint32_t),
                         hash);
    const auto cached = state.overlay_meshes.find(hash);
    if (cached != state.overlay_meshes.end()) return cached->second;
    const MeshHandle mesh = UploadGeometry(state, draw);
    if (mesh.IsValid()) state.overlay_meshes.emplace(hash, mesh);
    return mesh;
}

MeshDraw ConvertDraw(const MetalMeshDraw& source, MeshHandle mesh,
                     TextureHandle texture) {
    MeshDraw draw;
    draw.mesh = mesh;
    draw.model = source.model;
    draw.base_color = source.base_color;
    draw.metallic = source.metallic;
    draw.roughness = source.roughness;
    draw.texture = texture;
    draw.overlay2d = source.overlay2d;
    return draw;
}

bool RebuildSceneUploads(VulkanState& state, const MetalMeshDraw* draws,
                         std::uint32_t scene_draw_count,
                         std::uint64_t generation, std::string* error) {
    ClearSceneUploads(state);
    // Dedupe shared geometry/textures by borrowed pointer: the scene
    // draw list shares primitives and textures across draws.
    std::unordered_map<const void*, MeshHandle> meshes;
    std::unordered_map<const void*, TextureHandle> textures;
    for (std::uint32_t i = 0; i < scene_draw_count; ++i) {
        const MetalMeshDraw& source = draws[i];
        MeshHandle mesh{};
        const auto cached_mesh = meshes.find(source.vertices);
        if (cached_mesh != meshes.end()) {
            mesh = cached_mesh->second;
        } else {
            mesh = UploadGeometry(state, source);
            if (!mesh.IsValid()) {
                ClearSceneUploads(state);
                return Fail(error,
                            "embedded Vulkan viewport: mesh upload failed");
            }
            meshes.emplace(source.vertices, mesh);
            state.scene_meshes.push_back(mesh);
        }
        TextureHandle texture{};
        if (source.texture_rgba && source.texture_width > 0 &&
            source.texture_height > 0) {
            const auto cached_texture = textures.find(source.texture_rgba);
            if (cached_texture != textures.end()) {
                texture = cached_texture->second;
            } else {
                texture = state.backend.CreateTexture(
                    source.texture_rgba, source.texture_width,
                    source.texture_height);
                if (texture.IsValid()) {
                    textures.emplace(source.texture_rgba, texture);
                    state.scene_textures.push_back(texture);
                }
                // A failed texture upload keeps the flat color, like
                // the standalone viewport; it never kills the pane.
            }
        }
        state.scene_draws.push_back(ConvertDraw(source, mesh, texture));
    }
    state.generation = generation;
    state.has_generation = true;
    return true;
}

bool AttachSurface(VulkanState& state, VkSurfaceKHR surface,
                   std::uint32_t width, std::uint32_t height,
                   std::string* error) {
    if (!state.backend.AttachPresentationSurface(
            reinterpret_cast<std::uintptr_t>(surface), width, height)) {
        return Fail(error,
                    "embedded Vulkan viewport: no graphics+present device "
                    "for the editor pane surface");
    }
    // Recommended tier, matching the Metal pane and the standalone
    // Vulkan viewport: full PBR, contact/GTAO/fog/bloom, ACES.
    PbrSettings pbr;
    pbr.mode = PbrMode::Full;
    state.backend.SetPbrSettings(pbr);
    state.backend.SetTonemapSettings(DefaultTonemapSettings(false));
    std::string post_error;
    state.backend.SetPostProcessSettings(
        DefaultPostProcessSettings(RuntimeProfile::Recommended),
        &post_error);
    return true;
}

#if defined(_WIN32)

LRESULT CALLBACK ChildWindowProc(HWND window, UINT message, WPARAM w_param,
                                 LPARAM l_param) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    if (message == WM_ERASEBKGND) return 1;
    return DefWindowProcW(window, message, w_param, l_param);
}

bool CreateChildWindow(VulkanState& state, const EmbeddedHost& host,
                       const EmbeddedViewportRect& rect, double scale,
                       std::uint32_t& width, std::uint32_t& height,
                       std::string* error) {
    if (host.kind != EmbeddedHostKind::Win32Window)
        return Fail(error, "embedded viewport: host is not an HWND");
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    static const wchar_t* kClassName = L"RoeEmbeddedViewportChild";
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = ChildWindowProc;
    window_class.hInstance = instance;
    window_class.lpszClassName = kClassName;
    RegisterClassExW(&window_class);  // already-registered is fine
    int x = 0, y = 0;
    PixelRect(rect, scale, x, y, width, height);
    state.child = CreateWindowExW(
        0, kClassName, nullptr,
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, x, y,
        static_cast<int>(width), static_cast<int>(height),
        static_cast<HWND>(host.a), nullptr, instance, nullptr);
    if (!state.child)
        return Fail(error,
                    "embedded Vulkan viewport: child window creation "
                    "failed");
    return true;
}

bool CreateSurface(VulkanState& state, std::uint32_t width,
                   std::uint32_t height, std::string* error) {
    const char* extensions[] = {"VK_KHR_surface", "VK_KHR_win32_surface"};
    if (!state.backend.CreatePresentationInstance(extensions, 2))
        return Fail(error,
                    "embedded Vulkan viewport: Vulkan instance creation "
                    "failed (driver/SDK missing?)");
    const auto instance = reinterpret_cast<VkInstance>(
        state.backend.PresentationInstanceHandle());
    const auto create_surface =
        reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
            vkGetInstanceProcAddr(instance, "vkCreateWin32SurfaceKHR"));
    if (!create_surface)
        return Fail(error,
                    "embedded Vulkan viewport: VK_KHR_win32_surface is "
                    "not available");
    VkWin32SurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    info.hinstance = GetModuleHandleW(nullptr);
    info.hwnd = state.child;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (create_surface(instance, &info, nullptr, &surface) != VK_SUCCESS)
        return Fail(error,
                    "embedded Vulkan viewport: Win32 surface creation "
                    "failed");
    return AttachSurface(state, surface, width, height, error);
}

void MoveChildWindow(VulkanState& state, const EmbeddedViewportRect& rect,
                     double scale, std::uint32_t& width,
                     std::uint32_t& height) {
    int x = 0, y = 0;
    PixelRect(rect, scale, x, y, width, height);
    SetWindowPos(state.child, HWND_TOP, x, y, static_cast<int>(width),
                 static_cast<int>(height),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void DestroyChildWindow(VulkanState& state) noexcept {
    if (state.child) DestroyWindow(state.child);
    state.child = nullptr;
}

#elif defined(__linux__)

bool CreateChildWindow(VulkanState& state, const EmbeddedHost& host,
                       const EmbeddedViewportRect& rect, double scale,
                       std::uint32_t& width, std::uint32_t& height,
                       std::string* error) {
    if (host.kind == EmbeddedHostKind::WaylandSurface) {
        return Fail(error,
                    "embedded native viewport does not support Wayland "
                    "yet; run the editor under X11/XWayland or keep the "
                    "Three.js preview");
    }
    if (host.kind != EmbeddedHostKind::XlibWindow || !host.b)
        return Fail(error, "embedded viewport: host is not an X11 window");
    state.display = static_cast<Display*>(host.a);
    const Window parent =
        static_cast<Window>(reinterpret_cast<std::uintptr_t>(host.b));
    int x = 0, y = 0;
    PixelRect(rect, scale, x, y, width, height);
    state.child = XCreateSimpleWindow(
        state.display, parent, x, y, width, height, 0, 0, 0);
    if (!state.child)
        return Fail(error,
                    "embedded Vulkan viewport: X11 child window "
                    "creation failed");
#ifdef ROE_EMBEDDED_HAS_XSHAPE
    // Empty input shape: pointer events fall through to the web view.
    XShapeCombineRectangles(state.display, state.child, ShapeInput, 0, 0,
                            nullptr, 0, ShapeSet, Unsorted);
#endif
    XMapWindow(state.display, state.child);
    XRaiseWindow(state.display, state.child);
    XFlush(state.display);
    return true;
}

bool CreateSurface(VulkanState& state, std::uint32_t width,
                   std::uint32_t height, std::string* error) {
    const char* extensions[] = {"VK_KHR_surface", "VK_KHR_xlib_surface"};
    if (!state.backend.CreatePresentationInstance(extensions, 2))
        return Fail(error,
                    "embedded Vulkan viewport: Vulkan instance creation "
                    "failed (driver/SDK missing?)");
    const auto instance = reinterpret_cast<VkInstance>(
        state.backend.PresentationInstanceHandle());
    const auto create_surface =
        reinterpret_cast<PFN_vkCreateXlibSurfaceKHR>(
            vkGetInstanceProcAddr(instance, "vkCreateXlibSurfaceKHR"));
    if (!create_surface)
        return Fail(error,
                    "embedded Vulkan viewport: VK_KHR_xlib_surface is "
                    "not available");
    VkXlibSurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    info.dpy = state.display;
    info.window = state.child;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if (create_surface(instance, &info, nullptr, &surface) != VK_SUCCESS)
        return Fail(error,
                    "embedded Vulkan viewport: Xlib surface creation "
                    "failed");
    return AttachSurface(state, surface, width, height, error);
}

void MoveChildWindow(VulkanState& state, const EmbeddedViewportRect& rect,
                     double scale, std::uint32_t& width,
                     std::uint32_t& height) {
    int x = 0, y = 0;
    PixelRect(rect, scale, x, y, width, height);
    XMoveResizeWindow(state.display, state.child, x, y, width, height);
    XRaiseWindow(state.display, state.child);
    XFlush(state.display);
}

void DestroyChildWindow(VulkanState& state) noexcept {
    if (state.display && state.child) {
        XDestroyWindow(state.display, state.child);
        XFlush(state.display);
    }
    state.child = 0;
    state.display = nullptr;
}

#endif

} // namespace

bool AttachChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedHost& host,
                     const EmbeddedViewportRect& rect, double scale_factor,
                     std::string* error) {
    auto state = std::make_unique<VulkanState>();
    std::uint32_t width = 0, height = 0;
    if (!CreateChildWindow(*state, host, rect, scale_factor, width, height,
                           error))
        return false;
    if (!CreateSurface(*state, width, height, error)) {
        state->backend.Shutdown();
        DestroyChildWindow(*state);
        return false;
    }
    impl.platform_state = state.release();
    impl.width = width;
    impl.height = height;
    impl.backend_name = "Native Vulkan";
    return true;
}

bool ResizeChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedViewportRect& rect, double scale_factor,
                     std::string* error) {
    VulkanState* state = State(impl);
    if (!state) return Fail(error, "embedded viewport is not attached");
    std::uint32_t width = 0, height = 0;
    MoveChildWindow(*state, rect, scale_factor, width, height);
    state->backend.ResizePresentation(width, height);
    impl.width = width;
    impl.height = height;
    return true;
}

void DetachChildView(EmbeddedViewportAccess::Impl& impl) noexcept {
    VulkanState* state = State(impl);
    if (!state) return;
    ClearSceneUploads(*state);
    for (const auto& entry : state->overlay_meshes)
        state->backend.DestroyMesh(entry.second);
    state->overlay_meshes.clear();
    // Backend first (it owns the surface/swapchain), then the child
    // window it presented into.
    state->backend.Shutdown();
    DestroyChildWindow(*state);
    delete state;
    impl.platform_state = nullptr;
}

bool PresentDraws(EmbeddedViewportAccess::Impl& impl, MetalColor clear,
                  const MetalMeshDraw* draws,
                  std::uint32_t scene_draw_count, std::uint32_t draw_count,
                  const std::array<float, 16>& view_projection,
                  const std::array<float, 3>&, std::string* error) {
    VulkanState* state = State(impl);
    if (!state) return Fail(error, "embedded viewport is not attached");
    if (!state->has_generation ||
        state->generation != impl.scene_generation) {
        if (!RebuildSceneUploads(*state, draws, scene_draw_count,
                                 impl.scene_generation, error))
            return false;
    }
    std::vector<MeshDraw> all_draws = state->scene_draws;
    for (std::uint32_t i = scene_draw_count; i < draw_count; ++i) {
        const MeshHandle mesh = OverlayMesh(*state, draws[i]);
        if (mesh.IsValid())
            all_draws.push_back(ConvertDraw(draws[i], mesh, TextureHandle{}));
    }
    const PresentResult result = state->backend.PresentMeshes(
        all_draws.data(), static_cast<std::uint32_t>(all_draws.size()),
        view_projection.data(), clear.r, clear.g, clear.b);
    if (result == PresentResult::Failed)
        return Fail(error, "embedded Vulkan viewport: presentation failed");
    // NeedsRecreate (resize/minimized) is transient: the swapchain
    // rebuilds before the next frame. Reporting success keeps the
    // editor from marking the native pane permanently failed over a
    // window drag.
    return true;
}

} // namespace roe::embedded_detail
