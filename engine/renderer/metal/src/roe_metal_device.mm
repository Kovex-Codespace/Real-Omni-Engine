// Native Metal device probe (Apple platforms only, v0.8 foundation).
// This is real Metal, not a translation layer: it creates the system
// default MTLDevice and reads its properties. Rendering through Metal
// (command queue, pipelines, CAMetalLayer presentation) is the next
// slice; nothing here claims a frame has been drawn.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include "roe_metal.h"

namespace roe {

MetalDeviceInfo ProbeMetalDevice() {
    MetalDeviceInfo info{};
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) {
            return info;  // e.g. a VM without a Metal-capable GPU
        }
        info.available = true;
        const char* name = [[device name] UTF8String];
        info.name = name != nullptr ? name : "";
        info.unified_memory = [device hasUnifiedMemory];
        info.max_buffer_length =
            static_cast<std::uint64_t>([device maxBufferLength]);
    }
    return info;
}

} // namespace roe
