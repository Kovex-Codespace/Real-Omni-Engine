// Real Omni Engine native viewport: a real GLFW window presented by the
// engine's Vulkan swapchain path. This is the presentation surface the
// editor viewport will embed/launch; it is not an image preview and does
// not use Three.js. Run with --frames N to exit after N presented frames
// (smoke check on a real display).
#include "roe_camera.h"
#include "roe_vulkan_backend.h"

#include <vulkan/vulkan.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void OnFramebufferResize(GLFWwindow* window, int width, int height) {
    auto* backend = static_cast<roe::VulkanBackend*>(glfwGetWindowUserPointer(window));
    if (backend)
        backend->ResizePresentation(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                                    static_cast<std::uint32_t>(height < 0 ? 0 : height));
}

// Colored cube, 24 vertices so each face keeps its own color.
roe::MeshHandle CreateCube(roe::VulkanBackend& backend) {
    struct Face { float n[3]; float r, g, b; };
    const Face faces[6] = {
        {{0, 0, 1}, 0.90f, 0.30f, 0.25f},  {{0, 0, -1}, 0.25f, 0.55f, 0.90f},
        {{1, 0, 0}, 0.30f, 0.85f, 0.40f},  {{-1, 0, 0}, 0.95f, 0.75f, 0.25f},
        {{0, 1, 0}, 0.75f, 0.40f, 0.90f},  {{0, -1, 0}, 0.35f, 0.80f, 0.85f},
    };
    roe::MeshVertex vertices[24]{};
    std::uint32_t indices[36]{};
    for (int f = 0; f < 6; ++f) {
        const float* n = faces[f].n;
        // Two tangent axes perpendicular to the face normal.
        float u[3] = {n[1], n[2], n[0]};
        float v[3] = {n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2],
                      n[0] * u[1] - n[1] * u[0]};
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (int c = 0; c < 4; ++c) {
            auto& vertex = vertices[f * 4 + c];
            vertex.x = 0.5f * (n[0] + corners[c][0] * u[0] + corners[c][1] * v[0]);
            vertex.y = 0.5f * (n[1] + corners[c][0] * u[1] + corners[c][1] * v[1]);
            vertex.z = 0.5f * (n[2] + corners[c][0] * u[2] + corners[c][1] * v[2]);
            vertex.r = faces[f].r; vertex.g = faces[f].g; vertex.b = faces[f].b;
        }
        const std::uint32_t base = static_cast<std::uint32_t>(f * 4);
        const std::uint32_t quad[6] = {base, base + 1, base + 2, base, base + 2, base + 3};
        for (int i = 0; i < 6; ++i) indices[f * 6 + i] = quad[i];
    }
    return backend.CreateMesh(vertices, 24, indices, 36);
}

roe::MeshHandle CreateGround(roe::VulkanBackend& backend) {
    const roe::MeshVertex vertices[4] = {
        {-3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f},
        { 3.0f, -0.75f, -3.0f, 0.16f, 0.18f, 0.22f},
        { 3.0f, -0.75f,  3.0f, 0.20f, 0.22f, 0.27f},
        {-3.0f, -0.75f,  3.0f, 0.20f, 0.22f, 0.27f},
    };
    const std::uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    return backend.CreateMesh(vertices, 4, indices, 6);
}

std::array<float, 16> RotationY(float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1};
}

} // namespace

int main(int argc, char** argv) {
    long frame_limit = 0; // 0 = run until the window closes
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frame_limit = std::strtol(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("usage: roe_native_viewport [--frames N]\n");
            return 0;
        } else {
            std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "GLFW initialization failed (no display?)\n");
        return 1;
    }
    if (!glfwVulkanSupported()) {
        std::fprintf(stderr, "Vulkan is not supported on this machine\n");
        glfwTerminate();
        return 1;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(1280, 720, "Real Omni Engine — Native Viewport",
                                          nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "failed to create the GLFW window\n");
        glfwTerminate();
        return 1;
    }

    roe::VulkanBackend backend;
    std::uint32_t extension_count = 0;
    const char** extensions = glfwGetRequiredInstanceExtensions(&extension_count);
    if (!extensions || !backend.CreatePresentationInstance(extensions, extension_count)) {
        std::fprintf(stderr, "failed to create the Vulkan instance\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    const auto instance = reinterpret_cast<VkInstance>(backend.PresentationInstanceHandle());
    if (glfwCreateWindowSurface(instance, window, nullptr, &surface) != VK_SUCCESS) {
        std::fprintf(stderr, "failed to create the window surface\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    int fb_width = 0, fb_height = 0;
    glfwGetFramebufferSize(window, &fb_width, &fb_height);
    if (!backend.AttachPresentationSurface(
            reinterpret_cast<std::uintptr_t>(surface),
            static_cast<std::uint32_t>(fb_width), static_cast<std::uint32_t>(fb_height))) {
        std::fprintf(stderr, "failed to attach the surface (no graphics+present device?)\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }
    glfwSetWindowUserPointer(window, &backend);
    glfwSetFramebufferSizeCallback(window, OnFramebufferResize);
    std::printf("Real Omni Engine native viewport: %s, %ux%u\n", backend.DeviceName(),
                backend.PresentationWidth(), backend.PresentationHeight());

    const auto cube = CreateCube(backend);
    const auto ground = CreateGround(backend);
    if (!cube.IsValid() || !ground.IsValid()) {
        std::fprintf(stderr, "failed to upload viewport meshes\n");
        glfwDestroyWindow(window); glfwTerminate();
        return 1;
    }

    roe::Camera camera;
    camera.position = {0.0f, 1.6f, 4.2f};
    camera.target = {0.0f, 0.0f, 0.0f};
    long presented = 0;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        int width = 0, height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        backend.ResizePresentation(static_cast<std::uint32_t>(width < 0 ? 0 : width),
                                   static_cast<std::uint32_t>(height < 0 ? 0 : height));
        if (width == 0 || height == 0) { // minimized: wait instead of spinning
            glfwWaitEvents();
            continue;
        }
        roe::Mat4 view{}, projection{};
        if (!camera.ViewMatrix(view) ||
            !camera.ProjectionMatrix(static_cast<float>(width) / static_cast<float>(height),
                                     projection))
            break;
        const roe::Mat4 view_projection = projection * view;
        roe::MeshDraw draws[2]{};
        draws[0].mesh = ground;
        draws[1].mesh = cube;
        draws[1].model = RotationY(static_cast<float>(glfwGetTime()) * 0.6f);
        const auto result = backend.PresentMeshes(draws, 2, view_projection.values,
                                                  0.05f, 0.06f, 0.08f);
        if (result == roe::PresentResult::Failed) {
            std::fprintf(stderr, "presentation failed\n");
            glfwDestroyWindow(window); glfwTerminate();
            return 1;
        }
        if (result == roe::PresentResult::Presented) {
            ++presented;
            if (frame_limit > 0 && presented >= frame_limit) break;
        }
    }
    std::printf("presented %ld frame(s), closing\n", presented);
    backend.Shutdown(); // destroys swapchain and surface before the window
    glfwDestroyWindow(window);
    glfwTerminate();
    return presented > 0 || frame_limit == 0 ? 0 : 1;
}
