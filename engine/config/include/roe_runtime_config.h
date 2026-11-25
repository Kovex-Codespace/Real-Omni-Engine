#pragma once
#include <cstdint>
namespace roe {
enum class RuntimeProfile:std::uint8_t{FastTest,Recommended};
enum class GraphicsBackend:std::uint8_t{Vulkan,DirectX12};
struct HardwareCapabilities{
 std::uint32_t cpu_cores=0,cpu_threads=0,system_ram_gb=0,gpu_vram_gb=0,free_storage_gb=0,vulkan_major=0,vulkan_minor=0;
 bool directx12_supported=false,directx12_ultimate=false;
};
struct RuntimeRequirements{
 std::uint32_t minimum_cpu_cores,minimum_cpu_threads,minimum_ram_gb,minimum_vram_gb,minimum_storage_gb,vulkan_major,vulkan_minor;
 bool requires_dx12_ultimate;
};
struct RuntimeConfig{RuntimeProfile profile=RuntimeProfile::FastTest;GraphicsBackend backend=GraphicsBackend::Vulkan;bool omni_gi_enabled=false;};
struct RuntimeValidation{bool supported=false,omni_gi_available=false;};
constexpr RuntimeRequirements RequirementsFor(RuntimeProfile p) noexcept{
 return p==RuntimeProfile::Recommended?RuntimeRequirements{6,8,16,6,10,1,3,true}:RuntimeRequirements{4,8,8,4,10,1,2,false};
}
constexpr bool HasRequiredGraphicsApi(GraphicsBackend b,const HardwareCapabilities& h,const RuntimeRequirements& r) noexcept{
 if(b==GraphicsBackend::DirectX12)return h.directx12_supported&&(!r.requires_dx12_ultimate||h.directx12_ultimate);
 return h.vulkan_major>r.vulkan_major||(h.vulkan_major==r.vulkan_major&&h.vulkan_minor>=r.vulkan_minor);
}
constexpr RuntimeValidation ValidateRuntime(const RuntimeConfig& c,const HardwareCapabilities& h) noexcept{
 const auto r=RequirementsFor(c.profile);
 const bool cpu=h.cpu_cores>=r.minimum_cpu_cores&&h.cpu_threads>=r.minimum_cpu_threads;
 const bool memory=h.system_ram_gb>=r.minimum_ram_gb&&h.gpu_vram_gb>=r.minimum_vram_gb&&h.free_storage_gb>=r.minimum_storage_gb;
 const bool supported=cpu&&memory&&HasRequiredGraphicsApi(c.backend,h,r);
 return {supported,supported&&c.profile==RuntimeProfile::Recommended&&c.omni_gi_enabled};
}
} // namespace roe

namespace roe {
constexpr RuntimeConfig ResolveRuntimeConfig(RuntimeConfig requested,
                                              const HardwareCapabilities& hardware) noexcept {
    const RuntimeValidation validation = ValidateRuntime(requested, hardware);
    requested.omni_gi_enabled = validation.omni_gi_available;
    return requested;
}
} // namespace roe
