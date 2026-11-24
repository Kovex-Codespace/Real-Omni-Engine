#include "roe_renderer.h"

#include <cmath>
#include <stdexcept>

namespace roe {
namespace {
bool ValidDesc(const RenderResourceDesc& d) noexcept {
    if (d.kind == RenderResourceKind::Buffer) return d.byte_size > 0;
    return d.width > 0 && d.height > 0 && d.format != TextureFormat::Unknown;
}
bool ValidColor(float v) noexcept { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; }
}

RenderResourceHandle RenderResourceRegistry::Create(const RenderResourceDesc& desc) {
    if (!ValidDesc(desc)) throw std::invalid_argument("Invalid render resource description");
    std::uint32_t index;
    if (!free_.empty()) { index = free_.back(); free_.pop_back(); }
    else {
        if (slots_.size() >= static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
            throw std::length_error("Render resource capacity exhausted");
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }
    auto& slot = slots_[index];
    slot.alive = true; slot.desc = desc; ++alive_count_;
    return {index, slot.generation, desc.kind};
}

bool RenderResourceRegistry::Destroy(RenderResourceHandle handle) {
    if (!IsAlive(handle)) return false;
    auto& slot = slots_[handle.index];
    slot.alive = false; slot.desc = {};
    ++slot.generation; if (slot.generation == 0) ++slot.generation;
    free_.push_back(handle.index); --alive_count_;
    return true;
}

bool RenderResourceRegistry::IsAlive(RenderResourceHandle handle) const noexcept {
    return handle.IsValid() && handle.index < slots_.size() &&
           slots_[handle.index].alive && slots_[handle.index].generation == handle.generation &&
           slots_[handle.index].desc.kind == handle.kind;
}

const RenderResourceDesc* RenderResourceRegistry::GetDesc(RenderResourceHandle handle) const noexcept {
    return IsAlive(handle) ? &slots_[handle.index].desc : nullptr;
}

void RenderResourceRegistry::Clear() {
    free_.clear();
    for (std::uint32_t i = 0; i < slots_.size(); ++i) {
        auto& slot = slots_[i];
        if (slot.alive) {
            slot.alive = false; slot.desc = {};
            ++slot.generation; if (slot.generation == 0) ++slot.generation;
        }
        free_.push_back(i);
    }
    alive_count_ = 0;
}

bool RenderCommandList::Begin() noexcept {
    if (recording_) return false;
    commands_.clear(); recording_ = true; return true;
}

bool RenderCommandList::ClearColor(float r, float g, float b, float a) {
    if (!recording_ || !ValidColor(r) || !ValidColor(g) || !ValidColor(b) || !ValidColor(a)) return false;
    RenderCommand command{}; command.type = RenderCommandType::ClearColor;
    command.color = {r, g, b, a}; commands_.push_back(command); return true;
}

bool RenderCommandList::Draw(const RenderResourceRegistry& resources, RenderResourceHandle vertex_buffer,
                             std::uint32_t vertex_count, std::uint32_t first_vertex) {
    if (!recording_ || vertex_count == 0 || !resources.IsAlive(vertex_buffer) ||
        vertex_buffer.kind != RenderResourceKind::Buffer) return false;
    RenderCommand command{}; command.type = RenderCommandType::Draw;
    command.vertex_buffer = vertex_buffer; command.vertex_count = vertex_count;
    command.first_vertex = first_vertex; commands_.push_back(command); return true;
}

bool RenderCommandList::End() noexcept {
    if (!recording_) return false;
    recording_ = false; return true;
}

void RenderCommandList::Reset() noexcept { commands_.clear(); recording_ = false; }

} // namespace roe
