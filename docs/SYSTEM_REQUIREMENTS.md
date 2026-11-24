# System Requirements

These are the target hardware requirements for the runtime. They do not imply that every renderer feature is already implemented.

## Minimum — Fast Test (Omni-GI OFF)

- CPU: 4 cores / 8 threads; Core i5-8400 or Ryzen 5 2600 class
- System RAM: 8 GB
- GPU: Vulkan 1.2 or DirectX 12; 4 GB VRAM
- Storage: 10 GB free space; SSD recommended
- Profile: \`RuntimeProfile::FastTest\`
- Omni-GI: always disabled in this profile

Fast Test is the compatibility baseline. New systems must offer a reduced-cost path and must not require Omni-GI.

## Recommended — Omni-GI ON

- CPU: 6–8 cores or better; Core i5-12400, Ryzen 5 5600, Apple M2 or newer class
- System RAM: 16 GB
- GPU: Vulkan 1.3 or DirectX 12 Ultimate; 6–8 GB VRAM
- Storage: NVMe SSD target
- Profile: \`RuntimeProfile::Recommended\`
- Omni-GI: enabled only after profile and hardware checks pass

## Runtime policy

- Fast Test never enables Omni-GI, even when requested by the caller.
- Recommended mode validates CPU cores/threads, RAM, VRAM, and selected graphics API.
- Hardware probing belongs to platform/renderer code. The current profile API consumes detected capability values; it does not probe the device itself.
- Unsupported hardware must not silently be reported as supported.

## Performance design rules

- Keep scene/entity data independent of graphics API objects.
- Make expensive visual features optional and independently switchable.
- Avoid mandatory high-memory caches or background compilation in Fast Test.
- Prefer streaming and bounded resource caches for asset loading.
- Use quality tiers for shadows, post-processing, and lighting.
