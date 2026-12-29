#include "roe_tonemap.h"
#include "roe_vulkan_backend.h"
#include "roe_camera.h"
#include "roe_image.h"
#include "roe_scene_document.h"
#include "roe_sprite_renderer.h"
#include "roe_sprite_vulkan.h"

#include <unordered_map>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
void require(bool condition, const char* message) {
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; std::abort(); }
}

// Linear sampling at pixel (16,16) (center 16.5/64 -> u=0.2578, slightly past
// texel center 0.25 on a 2x2 texture) blends up to ~8/255 with neighbors.
bool near_u8(std::uint8_t a, std::uint8_t b, int tol = 10) {
    return std::abs(static_cast<int>(a) - static_cast<int>(b)) <= tol;
}

std::string rgba_str(const std::array<std::uint8_t, 4>& p) {
    return "(" + std::to_string(p[0]) + "," + std::to_string(p[1]) + "," +
           std::to_string(p[2]) + "," + std::to_string(p[3]) + ")";
}

void WriteU16LE(std::vector<std::uint8_t>& buf, std::size_t off, std::uint16_t v) {
    buf[off + 0] = static_cast<std::uint8_t>(v & 0xFF);
    buf[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}

void WriteU32LE(std::vector<std::uint8_t>& buf, std::size_t off, std::uint32_t v) {
    buf[off + 0] = static_cast<std::uint8_t>(v & 0xFF);
    buf[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
    buf[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
    buf[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
}

// Writes a 2x2 uncompressed 24-bit bottom-up BMP:
// top-left=cyan(0,255,255), top-right=magenta(255,0,255),
// bottom-left=yellow(255,255,0), bottom-right=black(0,0,0).
bool WriteSwatchBmp2x2(const std::filesystem::path& path) {
    const std::size_t row_stride = 8; // 2 * 3 = 6 padded to 4-byte multiple = 8
    std::vector<std::uint8_t> buf(54 + row_stride * 2, 0);
    buf[0] = 'B'; buf[1] = 'M';
    WriteU32LE(buf, 2, static_cast<std::uint32_t>(buf.size()));
    WriteU32LE(buf, 10, 54);
    WriteU32LE(buf, 14, 40);
    WriteU32LE(buf, 18, 2);
    WriteU32LE(buf, 22, 2);
    WriteU16LE(buf, 26, 1);
    WriteU16LE(buf, 28, 24);
    WriteU32LE(buf, 30, 0);
    // Row 0 in bottom-up BMP = bottom row (yellow, black) in BGR order
    buf[54 + 0] = 0;   buf[54 + 1] = 255; buf[54 + 2] = 255; // yellow
    buf[54 + 3] = 0;   buf[54 + 4] = 0;   buf[54 + 5] = 0;   // black
    // Row 1 in bottom-up BMP = top row (cyan, magenta) in BGR order
    buf[62 + 0] = 255; buf[62 + 1] = 255; buf[62 + 2] = 0;   // cyan
    buf[62 + 3] = 255; buf[62 + 4] = 0;   buf[62 + 5] = 255; // magenta
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return static_cast<bool>(out);
}
} // namespace

int main() {
    // Lightweight image decoder rejection checks (no GPU needed).
    {
        roe::ImageData img;
        std::string err;
        const std::uint8_t bad_magic[] = {'P', 'N', 'G', 0};
        require(!roe::DecodeImageBytes(bad_magic, sizeof(bad_magic), img, err),
                "unsupported image format rejected");
        const std::uint8_t trunc_ppm[] = {'P', '6', '\n', '2', ' ', '2', '\n', '2', '5', '5', '\n', 1, 2};
        require(!roe::DecodeImageBytes(trunc_ppm, sizeof(trunc_ppm), img, err),
                "truncated PPM rejected");
        const std::uint8_t trunc_bmp[] = {'B', 'M', 0, 0, 0, 0};
        require(!roe::DecodeImageBytes(trunc_bmp, sizeof(trunc_bmp), img, err),
                "truncated BMP rejected");
    }

    roe::VulkanBackend backend;
    if (!backend.Initialize()) {
        std::cout << "SKIP: no Vulkan 1.2 graphics device is available.\n";
        return 77;
    }
    require(backend.IsInitialized(), "Vulkan backend initialized");
    require(backend.DeviceName()[0] != '\0', "physical device name available");
    require(backend.CreateOffscreenTarget(64, 64), "create offscreen render target");
    // Post-process defaults keep GTAO/contact shadows off; invalid settings are
    // rejected and leave the previous settings active.
    {
        require(!backend.GetPostProcessSettings().gtao.enabled &&
                    !backend.GetPostProcessSettings().contact_shadow.enabled,
                "GTAO and contact shadows default off");
        roe::PostProcessSettings bad{};
        bad.gtao.enabled = true;
        bad.gtao.samples = 0;
        std::string error;
        require(!backend.SetPostProcessSettings(bad, &error) && !error.empty(),
                "invalid GTAO settings rejected by backend");
        require(!backend.GetPostProcessSettings().gtao.enabled,
                "rejected settings leave GTAO off");
        bad = {};
        bad.contact_shadow.enabled = true;
        bad.contact_shadow.direction = {0.0f, 0.0f, 0.0f};
        require(!backend.SetPostProcessSettings(bad, &error) && !error.empty(),
                "invalid contact shadow settings rejected by backend");
        require(!backend.GetPostProcessSettings().contact_shadow.enabled,
                "rejected settings leave contact shadows off");
    }
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear render target");
    std::array<std::uint8_t, 4> pixel{};
    require(backend.ReadPixel(0, 0, pixel), "read background pixel");
    require(pixel[3] == 255, "background alpha");

    const std::array<roe::TriangleVertex, 3> triangle{{
        {-0.8f, -0.8f, 1.0f, 0.0f, 0.0f},
        { 0.8f, -0.8f, 0.0f, 1.0f, 0.0f},
        { 0.0f,  0.8f, 0.0f, 0.0f, 1.0f}
    }};
    require(backend.RenderTriangle(triangle), "submit graphics pipeline triangle draw");
    require(backend.ReadPixel(32, 32, pixel), "read center pixel after triangle draw");
    require(pixel[0] > 10 && pixel[1] > 10 && pixel[2] > 10,
            "triangle center contains interpolated non-background color");
    require(backend.ReadPixel(0, 0, pixel), "read corner after triangle draw");
    require(pixel[0] >= 12 && pixel[0] <= 14 && pixel[1] >= 12 && pixel[1] <= 14 &&
            pixel[2] >= 12 && pixel[2] <= 14, "corner remains clear color");
    const roe::MeshVertex indexed_vertices[4] = {
        {-0.7f, -0.7f, 0.0f, 1.0f, 0.0f, 0.0f},
        { 0.7f, -0.7f, 0.0f, 0.0f, 1.0f, 0.0f},
        { 0.7f,  0.7f, 0.0f, 0.0f, 0.0f, 1.0f},
        {-0.7f,  0.7f, 0.0f, 1.0f, 1.0f, 0.0f}
    };
    const std::uint32_t indexed_indices[6] = {0, 1, 2, 2, 3, 0};
    const auto mesh = backend.CreateMesh(indexed_vertices, 4, indexed_indices, 6);
    require(mesh.IsValid(), "upload persistent indexed mesh to device-local GPU buffers");
    require(backend.RenderIndexedMesh(mesh), "draw indexed mesh with identity transforms");
    require(backend.ReadPixel(32, 32, pixel), "read indexed mesh center");
    require(pixel[0] > 10 || pixel[1] > 10 || pixel[2] > 10, "indexed mesh writes center pixel");

    roe::Camera camera;
    camera.position = {0.0f, 0.0f, 3.0f};
    camera.target = {0.0f, 0.0f, 0.0f};
    roe::Mat4 view{}, projection{};
    require(camera.ViewMatrix(view), "build camera view matrix");
    require(camera.ProjectionMatrix(1.0f, projection), "build camera projection matrix");
    const roe::Mat4 view_projection = projection * view;
    roe::Mat4 model = roe::Mat4::Identity();
    model.values[12] = 0.25f;
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear before transformed mesh");
    require(backend.RenderIndexedMesh(mesh, view_projection.values, model.values),
            "draw indexed mesh using camera and model matrices");
    require(backend.ReadPixel(37, 32, pixel), "read translated mesh pixel");
    require(pixel[0] > 20 || pixel[1] > 20 || pixel[2] > 20, "camera and model transforms move mesh into expected pixel");
    require(backend.ReadPixel(20, 32, pixel), "read pixel outside translated mesh");
    require(pixel[0] >= 12 && pixel[0] <= 14 && pixel[1] >= 12 && pixel[1] <= 14 &&
            pixel[2] >= 12 && pixel[2] <= 14, "translated mesh leaves original left area clear");
    // Two overlapping meshes are submitted in one pass. The nearer red mesh is
    // drawn first; the farther green mesh must fail the shared depth test.
    const roe::MeshVertex near_vertices[3] = {
        {-0.8f, -0.8f, 0.2f, 1.0f, 0.0f, 0.0f},
        { 0.8f, -0.8f, 0.2f, 1.0f, 0.0f, 0.0f},
        { 0.0f,  0.8f, 0.2f, 1.0f, 0.0f, 0.0f}
    };
    const roe::MeshVertex far_vertices[3] = {
        {-0.8f, -0.8f, 0.8f, 0.0f, 1.0f, 0.0f},
        { 0.8f, -0.8f, 0.8f, 0.0f, 1.0f, 0.0f},
        { 0.0f,  0.8f, 0.8f, 0.0f, 1.0f, 0.0f}
    };
    const std::uint32_t triangle_indices[3] = {0, 1, 2};
    const auto near_mesh = backend.CreateMesh(near_vertices, 3, triangle_indices, 3);
    const auto far_mesh = backend.CreateMesh(far_vertices, 3, triangle_indices, 3);
    require(near_mesh.IsValid() && far_mesh.IsValid(), "upload overlapping depth-test meshes");
    require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f), "clear before multi-mesh pass");
    const roe::MeshDraw draws[2] = {{near_mesh}, {far_mesh}};
    require(backend.RenderIndexedMeshes(draws, 2, roe::Mat4::Identity().values),
            "render multiple indexed meshes in one depth-tested pass");
    require(backend.ReadPixel(32, 32, pixel), "read overlapping mesh pixel");
    require(pixel[0] > pixel[1] && pixel[0] > 20,
            "shared depth buffer keeps nearer mesh when farther mesh is drawn later");
    require(backend.DestroyMesh(near_mesh) && backend.DestroyMesh(far_mesh),
            "release batched mesh resources");

    // Material test: compare color-only vs PPM texture vs color*texture vs
    // save/reload/instantiate/load BMP end-to-end.
    namespace fs = std::filesystem;
    const fs::path temp_dir = fs::temp_directory_path() / "roe-vulkan-material-tests";
    fs::remove_all(temp_dir);
    fs::create_directories(temp_dir / "Assets");

    const fs::path ppm_path = temp_dir / "Assets" / "checker.ppm";
    {
        // 2x2 P6: TL=red, TR=green, BL=blue, BR=white
        const std::uint8_t ppm_bytes[] = {
            'P', '6', '\n', '2', ' ', '2', '\n', '2', '5', '5', '\n',
            255, 0, 0,     0, 255, 0,
            0, 0, 255,     255, 255, 255
        };
        std::ofstream out(ppm_path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(ppm_bytes), sizeof(ppm_bytes));
        require(static_cast<bool>(out), "write 2x2 PPM texture");
    }
    const fs::path bmp_path = temp_dir / "Assets" / "swatch.bmp";
    require(WriteSwatchBmp2x2(bmp_path), "write 2x2 BMP texture");

    roe::ImageData ppm_img;
    std::string io_err;
    require(roe::LoadImageFile(ppm_path.string(), ppm_img, io_err) &&
                ppm_img.width == 2 && ppm_img.height == 2,
            "decode 2x2 PPM image");
    const auto ppm_tex = backend.CreateTexture(ppm_img.pixels.data(), ppm_img.width, ppm_img.height);
    require(ppm_tex.IsValid(), "upload PPM texture to Vulkan");

    // Full-screen white-vertex quad: Vulkan framebuffer y=0 is top (v=0).
    const roe::MeshVertex quad_vertices[4] = {
        {-1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f},
        { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f},
        { 1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f},
        {-1.0f,  1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 1.0f},
    };
    const auto quad = backend.CreateMesh(quad_vertices, 4, indexed_indices, 6);
    require(quad.IsValid(), "upload textured quad mesh");

    // 1) Color-only material (default 1x1 white fallback texture).
    roe::MeshDraw color_draw{};
    color_draw.mesh = quad;
    color_draw.base_color = {0.2f, 0.4f, 0.8f, 1.0f};
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before color-only draw");
    require(backend.RenderIndexedMeshes(&color_draw, 1, roe::Mat4::Identity().values),
            "render color-only quad");
    std::array<std::uint8_t, 4> c_tl{}, c_tr{}, c_bl{}, c_br{};
    require(backend.ReadPixel(16, 16, c_tl) && backend.ReadPixel(48, 16, c_tr) &&
                backend.ReadPixel(16, 48, c_bl) && backend.ReadPixel(48, 48, c_br),
            "read color-only quadrant pixels");
    std::cout << "Color-only (0.2,0.4,0.8,1.0): TL=" << rgba_str(c_tl)
              << " TR=" << rgba_str(c_tr) << " BL=" << rgba_str(c_bl)
              << " BR=" << rgba_str(c_br) << '\n';
    require(near_u8(c_tl[0], 51) && near_u8(c_tl[1], 102) && near_u8(c_tl[2], 204) &&
                near_u8(c_tr[0], 51) && near_u8(c_bl[2], 204) && near_u8(c_br[1], 102),
            "color-only quad writes uniform baseColor");

    // 1b) ACES tonemapping final stage: same quad, curve applied in shader.
    require(backend.GetTonemapSettings().mode == roe::TonemapMode::Off,
            "tonemapping defaults to off (passthrough)");
    require(!backend.SetTonemapSettings({roe::TonemapMode::Aces, 0.0f}),
            "invalid tonemap exposure rejected by backend");
    require(backend.SetTonemapSettings({roe::TonemapMode::Aces, 1.0f}),
            "enable ACES tonemapping");
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before ACES draw");
    require(backend.RenderIndexedMeshes(&color_draw, 1, roe::Mat4::Identity().values),
            "render ACES-tonemapped quad");
    std::array<std::uint8_t, 4> a_tl{};
    require(backend.ReadPixel(16, 16, a_tl), "read ACES quadrant pixel");
    const auto expected = roe::ApplyTonemap({0.2f, 0.4f, 0.8f},
                                            {roe::TonemapMode::Aces, 1.0f});
    std::cout << "ACES (0.2,0.4,0.8): TL=" << rgba_str(a_tl) << '\n';
    require(near_u8(a_tl[0], static_cast<int>(expected[0] * 255.0f + 0.5f)) &&
            near_u8(a_tl[1], static_cast<int>(expected[1] * 255.0f + 0.5f)) &&
            near_u8(a_tl[2], static_cast<int>(expected[2] * 255.0f + 0.5f)),
            "shader ACES output matches the CPU reference curve");
    // 2D overlay draws keep authored colors even with ACES enabled.
    roe::MeshDraw overlay_draw = color_draw;
    overlay_draw.overlay2d = true;
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before overlay draw");
    require(backend.RenderIndexedMeshes(&overlay_draw, 1, roe::Mat4::Identity().values),
            "render overlay quad with ACES enabled");
    std::array<std::uint8_t, 4> o_tl{};
    require(backend.ReadPixel(16, 16, o_tl), "read overlay quadrant pixel");
    require(near_u8(o_tl[0], 51) && near_u8(o_tl[1], 102) && near_u8(o_tl[2], 204),
            "overlay draw is not tonemapped");
    require(backend.SetTonemapSettings({roe::TonemapMode::Off, 1.0f}),
            "disable tonemapping again");

    // 2) PPM textured material (base_color = white).
    roe::MeshDraw tex_draw{};
    tex_draw.mesh = quad;
    tex_draw.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    tex_draw.texture = ppm_tex;
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before textured draw");
    require(backend.RenderIndexedMeshes(&tex_draw, 1, roe::Mat4::Identity().values),
            "render PPM-textured quad");
    std::array<std::uint8_t, 4> t_tl{}, t_tr{}, t_bl{}, t_br{};
    require(backend.ReadPixel(16, 16, t_tl) && backend.ReadPixel(48, 16, t_tr) &&
                backend.ReadPixel(16, 48, t_bl) && backend.ReadPixel(48, 48, t_br),
            "read textured quadrant pixels");
    std::cout << "PPM-textured (white tint): TL=" << rgba_str(t_tl)
              << " TR=" << rgba_str(t_tr) << " BL=" << rgba_str(t_bl)
              << " BR=" << rgba_str(t_br) << '\n';
    require(near_u8(t_tl[0], 255) && near_u8(t_tl[1], 0) && near_u8(t_tl[2], 0),
            "PPM top-left texel is red");
    require(near_u8(t_tr[0], 0) && near_u8(t_tr[1], 255) && near_u8(t_tr[2], 0),
            "PPM top-right texel is green");
    require(near_u8(t_bl[0], 0) && near_u8(t_bl[1], 0) && near_u8(t_bl[2], 255),
            "PPM bottom-left texel is blue");
    require(near_u8(t_br[0], 255) && near_u8(t_br[1], 255) && near_u8(t_br[2], 255),
            "PPM bottom-right texel is white");
    require(t_tl != c_tl && t_tr != c_tr && t_bl != c_bl && t_br != c_br,
            "textured output differs from color-only output across all quadrants");

    // 3) Color * texture modulation.
    tex_draw.base_color = {1.0f, 0.5f, 0.0f, 1.0f};
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before tinted texture draw");
    require(backend.RenderIndexedMeshes(&tex_draw, 1, roe::Mat4::Identity().values),
            "render tinted PPM-textured quad");
    std::array<std::uint8_t, 4> m_tl{}, m_tr{}, m_bl{}, m_br{};
    require(backend.ReadPixel(16, 16, m_tl) && backend.ReadPixel(48, 16, m_tr) &&
                backend.ReadPixel(16, 48, m_bl) && backend.ReadPixel(48, 48, m_br),
            "read modulated quadrant pixels");
    std::cout << "PPM-textured (1.0,0.5,0.0 tint): TL=" << rgba_str(m_tl)
              << " TR=" << rgba_str(m_tr) << " BL=" << rgba_str(m_bl)
              << " BR=" << rgba_str(m_br) << '\n';
    require(near_u8(m_tl[0], 255) && near_u8(m_tl[1], 0) && near_u8(m_tl[2], 0),
            "modulated red stays red");
    require(near_u8(m_tr[0], 0) && near_u8(m_tr[1], 128) && near_u8(m_tr[2], 0),
            "modulated green scales by 0.5");
    require(near_u8(m_bl[0], 0) && near_u8(m_bl[1], 0) && near_u8(m_bl[2], 0),
            "modulated blue multiplied by 0");
    require(near_u8(m_br[0], 255) && near_u8(m_br[1], 128) && near_u8(m_br[2], 0),
            "modulated white becomes tint color");

    // 4) End-to-end Scene save -> reload -> instantiate -> resolve BMP -> render.
    roe::SceneDocument doc;
    doc.version = 2;
    roe::SceneDocumentObject bmp_obj;
    bmp_obj.id = 1; bmp_obj.has_id = true; bmp_obj.name = "BmpQuad";
    bmp_obj.type = "Mesh"; bmp_obj.primitive_type = "plane";
    bmp_obj.has_material = true;
    bmp_obj.material.base_color = {1.0f, 1.0f, 1.0f, 1.0f};
    bmp_obj.material.base_color_texture = "Assets/swatch.bmp";
    doc.objects.push_back(bmp_obj);
    const fs::path scene_path = temp_dir / "material-scene.roe.scene.json";
    require(roe::SaveSceneDocumentFile(scene_path.string(), doc, io_err),
            "save BMP material scene");
    const auto reloaded = roe::LoadSceneDocumentFile(scene_path.string());
    require(reloaded.success && reloaded.document.objects.size() == 1,
            "reload BMP material scene");
    roe::Scene scene("BmpMaterialScene");
    const auto entities = roe::InstantiateSceneDocument(scene, reloaded.document, io_err);
    require(entities.size() == 1 && io_err.empty(), "instantiate BMP material scene");
    const auto* mat = entities[0].GetComponent<roe::Material>();
    require(mat != nullptr && mat->base_color_texture == "Assets/swatch.bmp",
            "Material component retained after save/reload");
    const auto tex_check = roe::ResolveTextureAssetPath(temp_dir.string(), mat->base_color_texture);
    require(tex_check.Ok(), "resolve BMP texture inside project");
    roe::ImageData bmp_img;
    require(roe::LoadImageFile(tex_check.resolved_path, bmp_img, io_err) &&
                bmp_img.width == 2 && bmp_img.height == 2,
            "decode 2x2 BMP image");
    const auto bmp_tex = backend.CreateTexture(bmp_img.pixels.data(), bmp_img.width, bmp_img.height);
    require(bmp_tex.IsValid(), "upload BMP texture to Vulkan");
    roe::MeshDraw bmp_draw{};
    bmp_draw.mesh = quad;
    bmp_draw.base_color = mat->base_color;
    bmp_draw.texture = bmp_tex;
    require(backend.ClearOffscreenTarget(0.0f, 0.0f, 0.0f, 1.0f), "clear before BMP draw");
    require(backend.RenderIndexedMeshes(&bmp_draw, 1, roe::Mat4::Identity().values),
            "render reloaded BMP-textured quad");
    std::array<std::uint8_t, 4> b_tl{}, b_tr{}, b_bl{}, b_br{};
    require(backend.ReadPixel(16, 16, b_tl) && backend.ReadPixel(48, 16, b_tr) &&
                backend.ReadPixel(16, 48, b_bl) && backend.ReadPixel(48, 48, b_br),
            "read BMP quadrant pixels");
    std::cout << "BMP-textured (reloaded scene): TL=" << rgba_str(b_tl)
              << " TR=" << rgba_str(b_tr) << " BL=" << rgba_str(b_bl)
              << " BR=" << rgba_str(b_br) << '\n';
    require(near_u8(b_tl[0], 0) && near_u8(b_tl[1], 255) && near_u8(b_tl[2], 255),
            "BMP top-left texel is cyan (bottom-up flip correct)");
    require(near_u8(b_tr[0], 255) && near_u8(b_tr[1], 0) && near_u8(b_tr[2], 255),
            "BMP top-right texel is magenta");
    require(near_u8(b_bl[0], 255) && near_u8(b_bl[1], 255) && near_u8(b_bl[2], 0),
            "BMP bottom-left texel is yellow");
    require(near_u8(b_br[0], 0) && near_u8(b_br[1], 0) && near_u8(b_br[2], 0),
            "BMP bottom-right texel is black");

    // 2D sprites through the existing indexed-mesh entry: sorted draw order
    // decides which overlapping sprite appears on top, and size/position map
    // the sprite texture onto the right pixels.
    {
        auto write_ppm = [&](const fs::path& path, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
            const std::uint8_t bytes[] = {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', r, g, b};
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
            return static_cast<bool>(out);
        };
        require(write_ppm(temp_dir / "Assets" / "red.ppm", 255, 0, 0) &&
                    write_ppm(temp_dir / "Assets" / "blue.ppm", 0, 0, 255),
                "write 2D sprite fixtures");
        const auto sprite_quad = roe::CreateSpriteQuadMesh(backend);
        require(sprite_quad.IsValid(), "create sprite quad mesh");
        std::unordered_map<std::string, roe::TextureHandle> sprite_textures;
        roe::Camera ortho;
        ortho.projection = roe::CameraProjection::Orthographic;
        ortho.orthographic_height = 2.0f;
        ortho.near_plane = 0.1f;
        ortho.far_plane = 100.0f;
        ortho.position = {0.0f, 0.0f, 10.0f};
        ortho.target = {0.0f, 0.0f, 0.0f};
        roe::Mat4 ortho_view{}, ortho_projection{};
        require(ortho.ViewMatrix(ortho_view) && ortho.ProjectionMatrix(1.0f, ortho_projection),
                "build 2D orthographic camera");
        const roe::Mat4 ortho_vp = ortho_projection * ortho_view;

        roe::Scene sprite_scene("SpritePixel");
        auto red = sprite_scene.CreateEntity("Red");
        auto blue = sprite_scene.CreateEntity("Blue");
        roe::Sprite2D red_sprite;
        red_sprite.texture = "Assets/red.ppm";
        red_sprite.width = 1.0f;
        red_sprite.height = 1.0f;
        red_sprite.sort_order = 1;
        roe::Sprite2D blue_sprite = red_sprite;
        blue_sprite.texture = "Assets/blue.ppm";
        blue_sprite.sort_order = 2;
        red.AddComponent<roe::Sprite2D>(red_sprite);
        blue.AddComponent<roe::Sprite2D>(blue_sprite);
        auto render_sprites_from_scene = [&]() {
            std::vector<roe::MeshDraw> sprite_draws;
            std::string sprite_error;
            require(roe::AppendSceneSpriteDraws(backend, sprite_scene.Entities(),
                                                temp_dir.string(), sprite_quad,
                                                sprite_textures, sprite_draws, nullptr,
                                                &sprite_error),
                    "append 2D sprite draws through the existing draw list");
            require(!sprite_draws.empty() && sprite_draws.back().overlay2d,
                    "sprite draws use the 2D overlay pipeline flag");
            require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f),
                    "clear before 2D sprite draw");
            require(backend.RenderIndexedMeshes(sprite_draws.data(),
                                                static_cast<std::uint32_t>(sprite_draws.size()),
                                                ortho_vp.values),
                    "render 2D sprites through RenderIndexedMeshes");
        };
        render_sprites_from_scene();
        std::array<std::uint8_t, 4> center{};
        require(backend.ReadPixel(32, 32, center), "read overlapping sprite pixel");
        require(center[2] > 200 && center[0] < 40,
                "higher sort_order sprite (blue) covers lower sort_order sprite (red)");
        // Swapping the order flips what is in front without moving anything.
        red.GetComponent<roe::Sprite2D>()->sort_order = 3;
        render_sprites_from_scene();
        require(backend.ReadPixel(32, 32, center), "read pixel after order swap");
        require(center[0] > 200 && center[2] < 40,
                "swapped sort_order puts red sprite in front");

        // Size and position: a 0.5x0.5 sprite centered at x=0.5 covers only
        // the right-middle pixels; the left side remains the clear color.
        roe::Scene placed_scene("SpritePlacement");
        auto placed = placed_scene.CreateEntity("Placed");
        placed.LocalTransform()->position = {0.5f, 0.0f, 0.0f};
        roe::Sprite2D placed_sprite;
        placed_sprite.texture = "Assets/red.ppm";
        placed_sprite.width = 0.5f;
        placed_sprite.height = 0.5f;
        placed_sprite.sort_order = 0;
        placed.AddComponent<roe::Sprite2D>(placed_sprite);
        std::vector<roe::MeshDraw> placed_draws;
        std::string placed_error;
        require(roe::AppendSceneSpriteDraws(backend, placed_scene.Entities(),
                                            temp_dir.string(), sprite_quad, sprite_textures,
                                            placed_draws, nullptr, &placed_error),
                "append placed sprite draw");
        require(backend.ClearOffscreenTarget(0.05f, 0.05f, 0.05f, 1.0f),
                "clear before placed sprite draw");
        require(backend.RenderIndexedMeshes(placed_draws.data(), 1, ortho_vp.values),
                "render placed 2D sprite");
        std::array<std::uint8_t, 4> inside{}, outside{};
        require(backend.ReadPixel(48, 32, inside) && backend.ReadPixel(16, 32, outside),
                "read placed sprite pixels");
        require(inside[0] > 200 && inside[2] < 40 &&
                    outside[0] >= 12 && outside[0] <= 14 && outside[2] >= 12 && outside[2] <= 14,
                "sprite size and position map onto the expected pixels");

        // A sprite pointing at a missing image fails the draw with an error.
        roe::Scene missing_scene("MissingSprite");
        auto missing = missing_scene.CreateEntity("Missing");
        roe::Sprite2D missing_sprite = red_sprite;
        missing_sprite.texture = "Assets/missing.png";
        missing.AddComponent<roe::Sprite2D>(missing_sprite);
        std::vector<roe::MeshDraw> missing_draws;
        std::string missing_error;
        require(!roe::AppendSceneSpriteDraws(backend, missing_scene.Entities(),
                                             temp_dir.string(), sprite_quad, sprite_textures,
                                             missing_draws, nullptr, &missing_error) &&
                    !missing_error.empty(),
                "missing sprite image is rejected before drawing");
        for (const auto& entry : sprite_textures) backend.DestroyTexture(entry.second);
        sprite_textures.clear();
        require(backend.DestroyMesh(sprite_quad), "destroy sprite quad mesh");
    }

    // Stale/invalid texture handle checks.
    require(!backend.DestroyTexture({ppm_tex.index, ppm_tex.generation + 1}),
            "stale texture handle rejected on destroy");
    require(backend.DestroyTexture(ppm_tex), "destroy PPM GPU texture");
    require(backend.DestroyTexture(bmp_tex), "destroy BMP GPU texture");
    roe::MeshDraw stale_draw{};
    stale_draw.mesh = quad;
    stale_draw.texture = ppm_tex;
    require(!backend.RenderIndexedMeshes(&stale_draw, 1, roe::Mat4::Identity().values),
            "destroyed texture handle rejected on draw");
    require(backend.DestroyMesh(quad), "destroy textured quad mesh");
    fs::remove_all(temp_dir);

    require(!backend.DestroyMesh({mesh.index, mesh.generation + 1}), "stale mesh handle rejected");
    require(backend.DestroyMesh(mesh), "destroy GPU mesh");
    require(!backend.RenderIndexedMesh(mesh), "destroyed GPU mesh cannot be drawn");
    const auto invalid_mesh = backend.CreateMesh(indexed_vertices, 4, indexed_indices, 5);
    require(!invalid_mesh.IsValid(), "non-triangle index count rejected");

    require(backend.CreateOffscreenTarget(16, 16), "resize target and recreate framebuffer");
    require(backend.ClearOffscreenTarget(0, 0, 0, 1), "clear resized target");
    require(backend.ReadPixel(8, 8, pixel), "read resized target");
    require(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0 && pixel[3] == 255,
            "resized target pixel contents");
    std::cout << "Vulkan graphics pipeline triangle test passed on: " << backend.DeviceName() << '\n';
}
