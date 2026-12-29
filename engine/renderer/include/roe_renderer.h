#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace roe {

enum class RenderBackend : std::uint8_t { Vulkan, DirectX12, Metal };
enum class RenderResourceKind : std::uint8_t { Buffer, Texture };
enum class TextureFormat : std::uint8_t { Unknown, R8, RGBA8, BGRA8, RGBA16F, Depth32F };

struct RenderResourceHandle {
    std::uint32_t index = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t generation = 0;
    RenderResourceKind kind = RenderResourceKind::Buffer;
    constexpr bool IsValid() const noexcept {
        return index != std::numeric_limits<std::uint32_t>::max() && generation != 0;
    }
    friend constexpr bool operator==(RenderResourceHandle a, RenderResourceHandle b) noexcept {
        return a.index == b.index && a.generation == b.generation && a.kind == b.kind;
    }
};

struct RenderResourceDesc {
    RenderResourceKind kind = RenderResourceKind::Buffer;
    std::uint64_t byte_size = 0;
    std::uint32_t width = 0, height = 0;
    TextureFormat format = TextureFormat::Unknown;
    static constexpr RenderResourceDesc Buffer(std::uint64_t bytes) noexcept {
        RenderResourceDesc d{}; d.kind = RenderResourceKind::Buffer; d.byte_size = bytes; return d;
    }
    static constexpr RenderResourceDesc Texture2D(std::uint32_t w, std::uint32_t h, TextureFormat f) noexcept {
        RenderResourceDesc d{}; d.kind = RenderResourceKind::Texture;
        d.width = w; d.height = h; d.format = f; return d;
    }
};

class RenderResourceRegistry {
public:
    RenderResourceHandle Create(const RenderResourceDesc& desc);
    bool Destroy(RenderResourceHandle handle);
    bool IsAlive(RenderResourceHandle handle) const noexcept;
    const RenderResourceDesc* GetDesc(RenderResourceHandle handle) const noexcept;
    std::size_t Size() const noexcept { return alive_count_; }
    void Clear();
private:
    struct Slot { std::uint32_t generation = 1; bool alive = false; RenderResourceDesc desc{}; };
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_;
    std::size_t alive_count_ = 0;
};

enum class RenderCommandType : std::uint8_t { ClearColor, Draw };
struct RenderCommand {
    RenderCommandType type = RenderCommandType::ClearColor;
    std::array<float, 4> color{};
    RenderResourceHandle vertex_buffer{};
    std::uint32_t first_vertex = 0, vertex_count = 0;
};

class RenderCommandList {
public:
    bool Begin() noexcept;
    bool ClearColor(float r, float g, float b, float a = 1.0f);
    bool Draw(const RenderResourceRegistry& resources, RenderResourceHandle vertex_buffer,
              std::uint32_t vertex_count, std::uint32_t first_vertex = 0);
    bool End() noexcept;
    void Reset() noexcept;
    bool IsRecording() const noexcept { return recording_; }
    const std::vector<RenderCommand>& Commands() const noexcept { return commands_; }
private:
    bool recording_ = false;
    std::vector<RenderCommand> commands_;
};

} // namespace roe
